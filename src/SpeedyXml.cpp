// SpeedyXml - ultra-fast streaming xml parser.
// Copyright (c) 2025-2026 Jan-Philip Stecker. BSD-3-Clause license; see ./LICENSE
// SPDX-License-Identifier: BSD-3-Clause

#include "SpeedyXml/SpeedyXml.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <charconv>
#include <algorithm>
#include <bit>
#include <stdexcept>
#include <istream>
#include <iostream>

namespace SpeedyXml {

static const inline std::string_view wspace = " \t\r\n";
inline bool _isSpace(int c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

/// Longest decodable character/entity reference. Text chunks are never split inside a reference of up to
/// this length (see rawTextData); an '&' further from a slice boundary cannot start a decodable reference.
static constexpr std::size_t maxEntityRefLen = sizeof("&#x10FFFF;") - 1;

/// Find the end of a tag name: the first byte <= 0x20. Name characters are all > 0x20 (UTF-8 bytes >= 0x80 included).
/// SWAR, 8 bytes per step; ~4x faster than a per-byte loop for typical names. May read up to `end` (the tag's '>').
static inline const char *findNameEnd (const char *p, const char *end)
{
	for (; p + 8 <= end; p += 8) {
		uint64_t v;
		memcpy(&v, p, 8);
		const uint64_t t = (v & 0x7f7f7f7f7f7f7f7fULL) + 0x5f5f5f5f5f5f5f5fULL; // High bit set where low7(byte) > 0x20
		if (const uint64_t m = ~(t | v) & 0x8080808080808080ULL) // High bit marks bytes <= 0x20
			return p + (std::countr_zero(m) >> 3); // Little-endian (see static_assert in decodeXmlChars)
	}
	for (; p != end && (unsigned char)*p > 0x20; ++p) {}
	return p;
}

XmlStreamParser::XmlStreamParser(XmlParserInterface *p) : cb(p) {
	attrs.resize(50);
	lastBuffer.reserve(1024);
	reset();
}

void XmlStreamParser::reset() {
	s = XmlHeader;
	fireTextEvent = true;
	curPos = 0;
	tmpPosOff = 0;
	pendingQuote = 0;
	trailingText = false;
	lastBuffer.clear();
	tmpBuf.clear();
	errMsg = nullptr;
	if (flags & FL_HAS_VALIDATION) // Keep the installed validation layer, but clear its state.
		resetValidationLayer();
}

bool XmlStreamParser::feedInput (const char * const data, int nBytes)
{
	assert (nBytes >= 1);
	const char *c = data, *ce = data + nBytes;
	tmpPosOff = 0;

	if (s == InText && !lastBuffer.empty()) { // Complete or reject the entity reference cut by the last slice boundary.
		for (;;) {
			const char ch = *c;
			if (ch == '<' || _isSpace(ch))
				break; // A reference contains neither markup nor whitespace: the held bytes are plain text.
			lastBuffer.push_back(ch);
			++c;
			if (ch == ';' || lastBuffer.size() >= maxEntityRefLen)
				break; // Complete - or too long to be a decodable reference.
			if (c == ce)
				goto _needMore; // Tiny slice, still undecided: keep holding.
		}
		textEvent(lastBuffer, false);
		lastBuffer.clear();
	}

_start:
	if (s == InText) {}
	else if (s == InOpenTag) {
		goto _SearchOpeningTag_Close;
	}
	else if (s == InComment) {
		if (!scanTerminator<'-', '-'>(c, ce, [](std::string_view) {})) // Comment content is discarded.
			goto _needMore;
		s = InText;
	}
	else if (s == InCData) {
		if (!scanTerminator<']', ']'>(c, ce, [this](std::string_view v) { if (!v.empty()) textEvent(v, true); }))
			goto _needMore;
		s = InText;
	}
	else if (s == XmlHeader) {
		c = handleXmlHeader(c, ce);
		if (!c) {
			if (errMsg)
				return false;
			goto _needMore; // Header incomplete.
		}
		lastBuffer.clear();
		assert(c >= data && c <= ce);
		s = InText;
	}
	
	{
		auto *endText = (const char *)memchr(c, '<', ce - c);
		if (endText == nullptr) { // Text continues in the next slice: deliver this part right away.
			if (c != ce) {
				const char *flushEnd = ce;
				if (fireTextEvent) {
					// Hold back a reference the slice boundary may have cut, so a chunk never ends inside one
					// (see rawTextData). Only the last maxEntityRefLen-1 bytes can start a still-decodable one.
					const char *const scanLow = (ce - c) < (std::ptrdiff_t)maxEntityRefLen ? c : ce - (maxEntityRefLen - 1);
					for (const char *p = ce - 1; p >= scanLow; --p) {
						if (*p == ';' || _isSpace(*p))
							break;
						if (*p == '&') {
							flushEnd = p;
							break;
						}
					}
				}
				if (flushEnd != c)
					textEvent(std::string_view(c, flushEnd), false);
				if (flushEnd != ce) { // The held bytes start with '&': non-whitespace, trailing until more arrives.
					lastBuffer.assign(flushEnd, ce); // Empty in InText until here; resolved at the next feedInput.
					trailingText = true; // Invalid if the document ends without another tag; see isValidEndOfDocument.
				}
				else if (!trailingText && std::string_view(c, ce).find_first_not_of(wspace) != std::string_view::npos)
					trailingText = true;
			}
			goto _needMore;
		}
		if (endText > c)
			textEvent(std::string_view(c, endText), false);
		trailingText = false; // Text followed by '<' is not trailing; whatever follows determines validity.
		// Have opening tag.
		c = endText;
		// goes next to _SearchOpeningTag_Close
	}
	_SearchOpeningTag_Close:
	{
		const char *scanFrom = c;
		if (pendingQuote) { // Last '>' was inside this quoted attribute value; the real tag end comes after its closing quote.
			auto *q = (const char *)memchr(c, pendingQuote, ce - c);
			if (!q) { // Value continues in the next chunk.
				lastBuffer.append(c, ce);
				s = InOpenTag;
				goto _needMore;
			}
			pendingQuote = 0;
			scanFrom = q + 1;
		}
		auto *endTag = (const char *)memchr(scanFrom, '>', ce - scanFrom);
		if (endTag == nullptr) { // Opening tag across buffer boundary.
			if (lastBuffer.empty()) { // First buffered slice.
				if ( (ce - c) >= 4 && strncmp(c, "<!--", 4) == 0 ) {
					s = InComment;
					c += 4;
					goto _start; // The comment scanner consumes the rest of the slice.
				} else if ( (ce - c) >= 9 && strncmp(c, "<![CDATA[", 9) == 0 ) {
					s = InCData;
					c += 9;
					goto _start; // The CDATA scanner streams the rest of the slice.
				}
			}
			lastBuffer.append(c, ce);
			s = InOpenTag;
			goto _needMore;
		}
		tmpPosOff = c - data;
		if (!lastBuffer.empty()) { // Had tag across buffer boundary. Need to copy current remainder.

			lastBuffer.append(c, endTag+1);
			if (s = handleTag(lastBuffer.data(), lastBuffer.data() + lastBuffer.size() - 1); s == Invalid)
				return false;
			if (s != InOpenTag) // InOpenTag: that '>' was inside a quoted attribute value; keep collecting this tag.
				lastBuffer.clear();
		}
		else {
			if (c[1] == '/') // Closing tags are ~half of all tags: skip the general handleTag dispatch.
				s = handleCloseTag(c, endTag);
			else if (s = handleTag(c, endTag); s == Invalid)
				return false;
			if (s == InOpenTag) // That '>' was inside a quoted attribute value; keep collecting this tag.
				lastBuffer.append(c, endTag+1);
		}
		c = endTag + 1;
		goto _start; // Parsed OpeningTag; we're back to another Text. (Or still in this tag, if s == InOpenTag.)
	}
	// Only reachable via goto.
	_needMore: // Slice consumed without completing the current section; buffered state carries over to the next call.
	curPos += nBytes;
	tmpPosOff = 0;
	if (lastBuffer.size() > maxBufSize)
		return malformedXml("Buffered document section exceeds the configured maximum (see setMaxBufferSize)");
	return true;
}

// Scan for the 3-byte section terminator {t0, t1, '>'} ("-->" or "]]>"), which may span slice boundaries.
// Content is streamed out through flush() as it is scanned (several calls per section are possible); only up
// to 2 bytes of a potential partial terminator are retained in lastBuffer between calls.
// Returns true with c one past the terminator, or false when the slice is exhausted first.
template<char t0, char t1, class Flush>
bool XmlStreamParser::scanTerminator (const char *&c, const char *ce, Flush &&flush)
{
	for(;;) {
		auto *start = c, *x = (const char *)memchr(c, '>', ce - c);
		if (!x) { // No '>' left: emit pending content, but retain the last 2 bytes — they may start the terminator.
			if (const std::size_t sliceLen = ce - c; lastBuffer.size() + sliceLen > 2) {
				const std::size_t flushFromBuf = std::min(lastBuffer.size(), lastBuffer.size() + sliceLen - 2);
				flush(std::string_view(lastBuffer.data(), flushFromBuf));
				const char *keepFrom = ce - std::min<std::size_t>(2, sliceLen);
				flush(std::string_view(c, keepFrom));
				lastBuffer.erase(0, flushFromBuf);
				lastBuffer.append(keepFrom, ce);
			} else
				lastBuffer.append(c, ce);
			return false;
		}
		c = x+1;
		// Have closing '>' in x.
		if (x - start >= 3) {
			if (x[-2] == t0 && x[-1] == t1) { // Terminator, completely inside this slice.
				flush(std::string_view(lastBuffer.data(), lastBuffer.size()));
				flush(std::string_view(start, &x[-2]));
				lastBuffer.clear();
				return true;
			}
			// A '>' inside the section: everything pending is plain content.
			flush(std::string_view(lastBuffer.data(), lastBuffer.size()));
			flush(std::string_view(start, x+1));
			lastBuffer.clear();
		} else {
			lastBuffer.append(start, x+1); // The terminator might span the slice boundary.
			if (const std::size_t bs = lastBuffer.size(); bs >= 3 && lastBuffer[bs-3] == t0 && lastBuffer[bs-2] == t1) {
				flush(std::string_view(lastBuffer.data(), bs - 3)); // lastBuffer[bs-1] is the terminator's '>'.
				lastBuffer.clear();
				return true;
			}
			else if (const std::size_t bs2 = lastBuffer.size(); bs2 > 2) { // Plain content: emit all but the last 2 bytes.
				flush(std::string_view(lastBuffer.data(), bs2 - 2));
				lastBuffer.erase(0, bs2 - 2);
			}
		}
		// Still inside the section. Search for the next '>'.
	}
}

bool XmlStreamParser::readStream(std::istream &is)
{
	char buf[16 * 4096];
	for(;;) {
		is.read(buf, sizeof(buf));
		
		const std::streamsize r = is.gcount();
		
		if (r == 0) {
			if (is.bad())
				return false;
			break;
		}
		if (!feedInput(buf, r))
			return false;
	}
	return isValidEndOfDocument();
}

const char *XmlStreamParser::handleXmlHeader (const char *headStart, const char *end)
{
	static constexpr std::string_view hdrEnd = "?>";
	if (lastBuffer.size() > 0) { // Already inside XmlHeader
		lastBuffer.append(headStart, end);
		const char *lb = lastBuffer.data(), *le = lb + lastBuffer.size();
		const char *x = std::search(lb, le, hdrEnd.begin(), hdrEnd.end());
		if (x != le)
			return end - (le - (x + 2));
		if (lastBuffer.size() >= 1024) {
			malformedXml("Did not find end of XmlHeader");
		}
		return nullptr;
	}
	else if ((end - headStart) >= 6 && strncmp(headStart, "<?xml ", 6) == 0) { // If we have an Xml header, it must be at the first byte.
		const char *x = std::search(headStart, end, hdrEnd.begin(), hdrEnd.end());
		if (x != end) // Had Valid header inside first buffer chunk. (Normal case)
			return x + 2;
		if (lastBuffer.size() + (end - headStart) >= 1024) {
			malformedXml("Did not find end of XmlHeader");
			return nullptr;
		}
		lastBuffer.append(headStart, end);
		return nullptr;
	}
	return headStart;
}

std::optional<std::string_view> XmlStreamParser::decodeXmlChars (std::string_view in, std::string *buffer) {
	
	const char *sc = in.data(), *end = in.end();

	static_assert(std::endian::native == std::endian::little, "Entity matching constants below assume little-endian byte order");
	static const uint32_t
		S_lt = ((';' << 16) + ('t' << 8) + ('l' << 0) /* +1byte */), // &lt;
		S_gt = ((';' << 16) + ('t' << 8) + ('g' << 0) /* +1byte */), // &gt;
		S_amp = ((';' << 24) + ('p' << 16) + ('m' << 8) + ('a' << 0)), // &amp;
		S_apos = (('s' << 24) + ('o' << 16) + ('p' << 8) + ('a' << 0)), // &apos;
		S_quot = (('t' << 24) + ('o' << 16) + ('u' << 8) + ('q' << 0)) // &quot;
	;
	
	const char *n = (const char *)memchr(sc, '&', end - sc);
	if (!n) { // No escaping necessary
		return in;
	}
	std::string &o = *buffer;
	std::size_t startCopyPos = o.size();
	goto have_first;
	
	for(;;) {
		n = (const char *)memchr(sc, '&', end - sc);
		if (!n) {
			o.append(sc, end);
			break;
		}
	have_first:
		o.append(sc, n);
		const std::size_t avail = end - (n + 1); // The '&' may sit close to the end of input; never read past it.
		uint32_t v = 0;
		memcpy(&v, n+1, std::min<std::size_t>(avail, 4)); // Zero-padded: a truncated entity cannot match any constant.
		if ((v & 0x00FFFFFF) == S_lt) { o.push_back('<'); sc = n+4; }
		else if ((v & 0x00FFFFFF) == S_gt) { o.push_back('>'); sc = n+4; }
		else if (v == S_amp) { o.push_back('&'); sc = n+5; }
		else if (v == S_apos && avail >= 5 && n[5] == ';') { o.push_back('\''); sc = n+6; }
		else if (v == S_quot && avail >= 5 && n[5] == ';') { o.push_back('"'); sc = n+6; }
		else if (avail >= 2 && n[1] == '#') {
			std::from_chars_result res;
			uint32_t c;
			if (n[2] == 'x') { // Hex: &#xhhhh;
				res = std::from_chars(&n[3], end, c, 16);
			} else { // Decimal: &#nnnn;
				res = std::from_chars(&n[2], end, c, 10);
			}
			if (res.ptr == end || *res.ptr != ';' || res.ec != std::errc()) { return {}; }
			if (c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF)) { return {}; } // Beyond Unicode range, or UTF-16 surrogate.
			if (c <= 0x0000007F) {
				o.push_back(c);
			} else if (c <= 0x000007FF) {
				o.push_back( (c >> 6) | 0xc0);
				o.push_back( (c & 0x3f) | 0x80);
			} else if (c <= 0x0000FFFF) {
				o.push_back( (c >> 12) | 0xe0);
				o.push_back( ((c >> 6) & 0x3f) | 0x80);
				o.push_back( (c & 0x3f) | 0x80);

			} else { // c <= 0x0010FFFF
				o.push_back( (c >> 18) | 0xf0);
				o.push_back( ((c >> 12) & 0x3f) | 0x80);
				o.push_back( ((c >> 6) & 0x3f) | 0x80);
				o.push_back( (c & 0x3f) | 0x80);
			}

			sc = res.ptr + 1;
		} else {
			// Unknown entity, e.g. one declared in a DTD we don't read (dblp uses &auml; etc.), or a bare '&'.
			// Pass it through unchanged; the client can resolve it. Only broken numeric references (above) fail.
			o.push_back('&');
			sc = n + 1;
		}
	}
	return std::string_view(&o[startCopyPos], o.size() - startCopyPos);
}

bool XmlStreamParser::parseAttributes(const char *c, const char *end, int *nAttrs) {
	// Decoded values append to tmpBuf and views into it are stored until the openTag callback.
	// Decoding never expands, so reserving the raw size up front guarantees no reallocation invalidates earlier views.
	if (tmpBuf.capacity() < tmpBuf.size() + (end - c))
		tmpBuf.reserve(tmpBuf.size() + (end - c) * 2 + 20);
	XmlAttribute at;
	while(true) {
		for(;; ++c) { // Skip spaces.
			if (c  == end) { return true; }
			if (_isSpace(*c)) { continue; }
			break;
		}
		if (*c == '=' || *c == '&' || *c == '<')
			return malformedXml("Bad opening tag: Unexpected character in attribute list");
		
		const char *partStart = c;
		const char *atKeyEnd = (const char *)memchr(partStart, '=', end - partStart);
		
		if (!atKeyEnd) { return malformedXml("Bad attribute key: Expected Equal sign"); }
		c = atKeyEnd+1;
		
		for(--atKeyEnd; _isSpace(*atKeyEnd); --atKeyEnd) {} // Skip spaces after Attr key
		at.key = std::string_view(partStart, atKeyEnd+1);
		
		for(;; ++c) { // Skip spaces until attribute value
			if (c  == end) { return malformedXml("Bad opening tag attribute value start"); }
			if (_isSpace(*c)) { continue; }
			break;
		}
		const char attribOpenQuote = *c;
		if (attribOpenQuote != '"' && attribOpenQuote != '\'') { return malformedXml("Bad attribute value: Expected quotation mark"); }
		partStart = ++c;
		
		c = (const char *)memchr(partStart, attribOpenQuote, end - partStart);
		if (!c) {
			// No closing quote in this tag slice: the '>' that ended the slice sits inside this value ('>' is
			// legal there). Signal the caller to keep scanning; a truly unterminated quote runs into end-of-document.
			pendingQuote = attribOpenQuote;
			return false;
		}
		
		at.value = std::string_view(partStart, c);
		
		const char *haveSpecialChar = (const char *)memchr(at.value.data(), '&', at.value.size());
		if (haveSpecialChar) {
			auto res = decodeXmlCharsInternalBuffer(at.value);
			if(!res) return malformedXml("Bad attribute value: Invalid encoded content");
			at.value = *res;
		}
		
		if (*nAttrs >= attrs.size()) { attrs.resize(attrs.size() * 2); }
		attrs[ (*nAttrs)++ ] = at;
		++c;
	}
}

inline XmlStreamParser::S XmlStreamParser::handleCloseTag (const char *openTagStart, const char *end)
{
	const char *e = end;
	while (e > openTagStart + 2 && _isSpace(e[-1])) --e; // '</name >' is valid xml
	cb->closeTag(std::string_view(&openTagStart[2], e));
	return InText;
}

XmlStreamParser::S XmlStreamParser::handleTag (const char *openTagStart, const char *end)
{
	assert(*openTagStart == '<');
	assert(*end == '>');
	
	if (openTagStart[1] == '/') { // Closing tag
		return handleCloseTag(openTagStart, end);
	} else if (openTagStart[1] == '!') { // Comment, CDATA or markup declaration
		if ((end-openTagStart) >= 6 && memcmp(openTagStart, "<!--", 4) == 0
			&& memcmp(end - 2, "-->", 3) == 0) {
			return InText; // Valid comment tag, start from end in one buf chunk. comment end. text starts.
		}
		else if ((end-openTagStart) >= 9 && memcmp(openTagStart, "<![CDATA[", 9) == 0) { // New CDATA

			if (memcmp(end - 2, "]]>", 3) == 0) { // End of CDATA
				textEvent(std::string_view(openTagStart+9, end-2), true);
				return InText;
			} else { // We have a '>' in a CDATA.
				textEvent(std::string_view(openTagStart+9, end+1), true);
				return InCData;
			}
		}
		else if ((end-openTagStart) >= 4 && memcmp(openTagStart, "<!--", 4) == 0) { // Comment containing '>'; keep scanning for '-->'
			lastBuffer.append(end-2, end); // last 1 or 2 bytes might be '-' or '--'
			return InComment;
		}
		// Other markup declaration, e.g. <!DOCTYPE. Skip it.
		if (memchr(openTagStart, '[', end - openTagStart)) {
			malformedXml("DOCTYPE with internal subset is not supported");
			return Invalid;
		}
		return InText;
	} else if (openTagStart[1] == '?') { // Xml processing instruction.
		return InText;
	}
	const bool isShortTag = (end[-1] == '/');
	if(isShortTag)
		--end;
	auto *tagNameE = findNameEnd(openTagStart + 1, end); // Returns end when there is no whitespace, i.e. no attributes.
	int numAttrs = 0;
	if (tagNameE != end && !parseAttributes(tagNameE, end, &numAttrs)) {
		if (pendingQuote) { // Not the real tag end; retry with more input.
			tmpBuf.clear(); // Drop decodes of this aborted attempt; the retry decodes everything again.
			return InOpenTag;
		}
		return Invalid;
	}
	//
	const std::string_view tagName(openTagStart+1, tagNameE);
	cb->openTag(tagName, std::span(&attrs[0], numAttrs));
	tmpBuf.clear();
	
	if (isShortTag)
		cb->closeTag(tagName);
	return InText;
}

//

std::size_t XmlStreamParser::getCurrentBytePosition() const {
	return curPos + tmpPosOff;
}

// Additional optional layers

class XmlStreamParser::ValidationLayer : public SpeedyXml::XmlParserInterface {
public:
	void openTag (std::string_view tagName, std::span<const XmlAttribute> attribs) override {
		if (++nDepth >= nesting.capacity()) // We rely on reserve(maxDepth) having reserved exactly maxDepth; nesting never outgrows it.
			throw XmlValidationException("Xml document validation: Max allowed nesting depth exceeded");
		nesting.push_back(tagName.size());
		nameBuf.append(tagName);
		
		next->openTag(tagName, attribs);
	}
	void closeTag (std::string_view tagName) override {
		--nDepth;
		if (nesting.size() == 0)
			throw XmlValidationException("Bad Xml Document nesting: More tags closed than open");
		std::string_view exp {&nameBuf[nameBuf.size() - nesting.back()], nesting.back()};
		if (exp != tagName)
			throw XmlValidationException("Bad Xml Document nesting CloseTag: Expected " + std::string(exp) + " was "+ std::string(tagName));
		nameBuf.resize(nameBuf.size() - nesting.back());
		nesting.pop_back();
		
		next->closeTag(tagName);
	}
	void rawTextData (std::string_view data, bool insideCData) override {
		next->rawTextData(data, insideCData);
	}
	
	bool isValidDocument() const { return nDepth == 0; }

	void reset() {
		nDepth = 0;
		nameBuf.clear();
		nesting.clear();
	}

	ValidationLayer (int maxDepth, XmlParserInterface * n) : next(n) {
		nameBuf.reserve(maxDepth * 32);
		nesting.reserve(maxDepth);
	}
private:
	XmlParserInterface *next;
	int nDepth = 0;
	std::string nameBuf;
	std::vector<uint32_t /*tagNameLen*/> nesting;
};

void XmlStreamParser::resetValidationLayer() { // Out-of-line: reset() sits above the ValidationLayer definition.
	((ValidationLayer*)cb)->reset();
}

void XmlStreamParser::enableValidation_TagNesting (int maxDepth) {
	if (flags & FL_HAS_VALIDATION) return;
	this->cb = new ValidationLayer{maxDepth, this->cb};
	flags |= FL_HAS_VALIDATION;
}

bool XmlStreamParser::isValidEndOfDocument() const {
	if (s != InText)
		return false;
	if (trailingText) // Non-whitespace text after the last tag.
		return false;
	if (flags & FL_HAS_VALIDATION) {
		if (!((ValidationLayer*)this->cb)->isValidDocument())
			return false;
	}
	return true;
}



XmlStreamParser::~XmlStreamParser() {
	if (flags & FL_HAS_VALIDATION) {
		delete (ValidationLayer*)this->cb;
	}
}

}
