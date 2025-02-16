#include <iostream>
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include <stdint.h>
#include <string>
#include <vector>
#include <span>

// Measured: 0.3 seconds for 235 MB Xml.

struct XmlAttribute {
	std::string_view key, value;
};

class XmlParserInterface {
public:
	virtual void openTag (std::string_view tagName, std::span<const XmlAttribute> attribs) {}
	virtual void closeTag (std::string_view tagName) {}
	virtual void textData (std::string_view data) {}
};

class XmlStreamParser {
public:
	XmlStreamParser(XmlParserInterface *p) :cb(p) {
		attrs.resize(50);
		lastBuffer.reserve(1024);
	}
	
	/**
	 * @brief Feed input bytes to parser. Must be called repeatedly.
	 * @param nBytes must be >= 1
	 * @pre all calls except the last to feedInput must have nBytes >= 64
	 * @return false if the document is not valid xml.
	 */
	bool feedInput (const char *data, int nBytes);
	
	bool isValidEndOfDocument() const;
	
	const char *getError() const { return errMsg; }
	std::size_t getParseBytePos() const { return curPos; }
	
private:
	enum S {
		XmlHeader,
		InText,
		InOpenTag,
		InComment,
	};
	S s = XmlHeader;
	std::size_t curPos = 0;
	std::string lastBuffer;
	std::string tmpBuf;
	std::vector<XmlAttribute> attrs;
	
	XmlParserInterface * const cb = nullptr;
	const char *errMsg = nullptr;
	
	bool malformedXml (const char *err) {
		this->errMsg = err;
		return false;
	}
	
	bool handleTag (const char *openTagStart, const char *end);
	bool parseAttributes(const char *c, const char *end, int *nAttrs);
	const char *handleXmlHeader (const char *headStart, const char *end);
	std::string_view handleXmlSpecialChars(std::string_view in);
};

bool XmlStreamParser::isValidEndOfDocument() const {
	if (s != InText)
		return false;
	for(const char *c = lastBuffer.data(), *ce = c + lastBuffer.size(); c < ce; ++c) {
		if (*c != ' ' && *c != '\n')
			return false; // Trailing data
	}
	return true;
}

bool XmlStreamParser::feedInput (const char *data, int nBytes)
{
	assert (nBytes >= 1);
	const char *c = data, *ce = data + nBytes;
	
	if (s == InText) {}
	else if (s == InOpenTag) {
		goto _SearchOpeningTag_Close;
	}
	else if (s == InComment) {
		for(;;) {
			auto *x = (const char *)memchr(c, '>', ce - c);
			if (!x) {
				lastBuffer.clear(); // Might already have '--' in buffer. But it's not end of comment.
				if (ce[-1] == '-') // Append last 2 bytes. Might be '--', just before the final '>'
					lastBuffer.append(std::max(ce - 2, c), ce);
				return true;
			}
			// Have closing '>' in x.
			if (x - c >= 3 && strncmp(&x[-2], "-->", 3) == 0) { // End of comment; In new buffer slice
				s = InText;
				break;
			}
			else if (x - c < 3) {
				lastBuffer.append(c, x+1);
				if (lastBuffer.compare("-->") == 0) { // End of comment; Crossed buffer boundary
					lastBuffer.clear();
					s = InText;
					break;
				}
			}
			// Still in comment. Search for next '>'.
			c = x+1;
		}
	}
	else if (s == XmlHeader) {
		c = handleXmlHeader(c, ce);
		if (!c) { return false; }
		s = InText;
	}
	
	_Parse_Text:
	{
		auto *endText = (const char *)memchr(c, '<', ce - c);
		if (endText == nullptr) { // InText crosses buffer boundary
			lastBuffer.append(c, ce);
			curPos += nBytes;
			return true;
		}
		if (!lastBuffer.empty()) { // Text crossed buffer boundary.
			lastBuffer.append(c, endText);
			if (!lastBuffer.empty()) {
				cb->textData(lastBuffer);
				lastBuffer.clear();
			}
		} else {
			if (endText > c)
				cb->textData(std::string_view(c, endText));
		}
		// Have opening tag.
		c = endText;
		// goes next to _SearchOpeningTag_Close
	}
	_SearchOpeningTag_Close:
	{
		auto *endTag = (const char *)memchr(c, '>', ce - c);
		if (endTag == nullptr) { // Opening tag across buffer boundary.
			if (lastBuffer.empty()) { // First buffered slice.
				if ( (ce - c) >= 3 && strncmp(c, "<--", 3) == 0 ) {
					s = InComment;
					curPos += nBytes;
					if (ce[-1] == '-' && ce - c >= 5) // Append last 2 bytes. Might be '--', just before the final '>'
						lastBuffer.append(ce - 2, ce);
					return true;
				}
			}
			lastBuffer.append(c, ce);
			s = InOpenTag;
			curPos += nBytes;
			return true;
		}
		if (!lastBuffer.empty()) { // Had tag across buffer boundary. Need to copy current remainder.
			
			lastBuffer.append(c, endTag+1);
			if (!handleTag(lastBuffer.data(), lastBuffer.data() + lastBuffer.size() - 1))
				return false;
			lastBuffer.clear();
		}
		else {
			if (!handleTag(c, endTag))
				return false;
		}
		c = endTag + 1;
		s = InText;
		goto _Parse_Text; // Parsed OpeningTag; we're back to another Text.
	}
	return true;
}

const char *XmlStreamParser::handleXmlHeader (const char *headStart, const char *end)
{
	if (strncmp(headStart, "<?xml ", 6) == 0) { // If we have an Xml header, it must be at the first byte.
		const char *x = (const char*)memmem(headStart, end - headStart, " ?>", 3);
		if (!x) {
			malformedXml("Did not find end of XmlHeader");
			return nullptr;
		}
		return x + 3;
	}
	return headStart;
}

std::string_view XmlStreamParser::handleXmlSpecialChars(std::string_view in)
{
	std::string &o = tmpBuf;
	std::size_t startCopyPos = o.size();
	const char *sc = in.data(), *end = in.end();
	
	static const uint32_t
		S_lt = ((';' << 16) + ('t' << 8) + ('l' << 0) /* +1byte */), // &lt;
		S_gt = ((';' << 16) + ('t' << 8) + ('g' << 0) /* +1byte */), // &gt;
		S_amp = ((';' << 24) + ('p' << 16) + ('m' << 8) + ('a' << 0)), // &amp;
		S_apos = (('s' << 24) + ('o' << 16) + ('p' << 8) + ('a' << 0)), // &apos;
		S_quot = (('t' << 24) + ('o' << 16) + ('u' << 8) + ('q' << 0)) // &quot;
	;
	
	for(;;) {
		const char *n = (const char *)memchr(sc, '&', end - sc);
		if (!n) {
			o.append(sc, end);
			break;
		}
		o.append(sc, n);
		uint32_t v;
		memcpy(&v, n+1, 4);
		if ((v & 0x00FFFFFF) == S_lt) { o.push_back('<'); sc = n+4; }
		else if ((v & 0x00FFFFFF) == S_gt) { o.push_back('>'); sc = n+4; }
		else if (v == S_amp) { o.push_back('&'); sc = n+5; }
		else if (v == S_apos && n[5] == ';') { o.push_back('\''); sc = n+6; }
		else if (v == S_quot && n[5] == ';') { o.push_back('"'); sc = n+6; }
		else {
			// TODO: &#xhhhh;
			// TODO: &#nnnn;
			// TODO: Invalid.
			sc = n+1; // FIXME
		}
	}
	return std::string_view(&o[startCopyPos], o.size() - startCopyPos);
}

bool XmlStreamParser::parseAttributes(const char *c, const char *end, int *nAttrs) {
	XmlAttribute at;
	while(true) {
		for(;; ++c) { // Skip spaces.
			if (c  == end) { return true; }
			if (*c == ' ') { continue; }
			break;
		}
		if (*c == '=' || *c == '&' || *c == '<')
			return malformedXml("Bad opening tag: Unexpected character in attribute list");
		
		const char *partStart = c;
		const char *atKeyEnd = (const char *)memchr(partStart, '=', end - partStart);
		
		if (!atKeyEnd) { return malformedXml("Bad attribute key: Expected Equal sign"); }
		c = atKeyEnd+1;
		
		for(--atKeyEnd; *atKeyEnd == ' '; --atKeyEnd) {} // Skip spaces after Attr key
		at.key = std::string_view(partStart, atKeyEnd+1);
		
		for(;; ++c) { // Skip spaces until attribute value
			if (c  == end) { return malformedXml("Bad opening tag attribute value start"); }
			if (*c == ' ') { continue; }
			break;
		}
		if (*c != '"') { return malformedXml("Bad attribute value: Expected quotation mark"); }
		partStart = ++c;
		
		c = (const char *)memchr(partStart, '"', end - partStart);
		if (!c) { return malformedXml("Bad attribute value: Expected quotation mark at end"); }
		
		at.value = std::string_view(partStart, c);
		
		const char *haveSpecialChar = (const char *)memchr(at.value.data(), '&', at.value.size());
		if (haveSpecialChar) {
			at.value = handleXmlSpecialChars(at.value);
		}
		
		if (*nAttrs >= attrs.size()) { attrs.resize(attrs.size() * 2); }
		attrs[ (*nAttrs)++ ] = at;
		++c;
	}
}

bool XmlStreamParser::handleTag (const char *openTagStart, const char *end)
{
	assert(*openTagStart == '<');
	assert(*end == '>');
	
	if (openTagStart[1] == '/') { // Closing tag
		cb->closeTag(std::string_view(&openTagStart[2], end));
		return true;
	} else if (openTagStart[1] == '!') { // Comment.
		if ((end-openTagStart) >= 6 && memcmp(openTagStart, "<!--", 4) == 0
			&& memcmp(end - 2, "-->", 3) == 0)
			return true; // Valid comment tag.
		return malformedXml("Invalid comment tag");
	}
	const bool isShortTag = (end[-1] == '/');
	if(isShortTag)
		--end;
	auto *tagNameE = (const char *)memchr(openTagStart, ' ', end - openTagStart);
	int numAttrs = 0;
	if (tagNameE) { // Parse attributes
		if (!parseAttributes(tagNameE, end, &numAttrs))
			return false;
	} else
		tagNameE = end;
	//
	const std::string_view tagName(openTagStart+1, tagNameE);
	cb->openTag(tagName, std::span(&attrs[0], numAttrs));
	tmpBuf.clear();
	
	if (isShortTag)
		cb->closeTag(tagName);
	return true;
}

class PrintCallbacks : public XmlParserInterface {
public:
	void openTag (std::string_view tagName, std::span<const XmlAttribute> attribs) override {
		++nDepth;
		std::cout << "Open " << tagName << "; " << attribs.size() << " attribs: ";
		for(const auto &a : attribs) {
			std::cout << a.key << "=" << a.value << ", ";
		}
		std::cout << "\n";
	}
	void closeTag (std::string_view tagName) override {
		--nDepth;
		std::cout << "Close " << tagName << "\n";
	}
	void textData (std::string_view data) override {}
	
	bool isValidDocument() const { return nDepth == 0; }
private:
	int nDepth = 0;
};

class DummyCb : public XmlParserInterface {};

int main (int argc, const char **argv)
{
	const char *fn = nullptr;
	bool haveOut = true;
	
	for(int i = 1; i < argc; ++i) {
		const char *a = argv[i];
		if (strcmp(a, "--no-out") == 0) {
			haveOut = false;
		}
		else if (a[0] != '-')
			fn = a;
		else {
			fprintf(stderr, "Bad cmdline param: %s\n", a);
			return 1;
		}
	}
	if (!fn) {
		fprintf(stderr, "Missing filename\n");
		return 1;
	}
	
	FILE *f = fopen(fn, "r");
	if (!f) {
		fprintf(stderr, "Failed to open file: %s\n", fn);
		return 1;
	}
	
	PrintCallbacks printCb;
	DummyCb dummyCb;
	XmlParserInterface *cb = haveOut ? (XmlParserInterface*)&printCb : (XmlParserInterface*)&dummyCb;
	
	XmlStreamParser p (cb);
	int exit_code = 0;
	for(;;) {
		char buf[4 * 4096];
		int r = fread(buf, 1, sizeof(buf), f);
		if (r == 0) {
			if (!feof(f)) {
				std::cerr << "Failed to read from file.\n";
				exit_code = 2;
			}
			break;
		}
		if (!p.feedInput(buf, r)) {
			std::cerr << "Failed to parse; Err=" << p.getError() << "; pos=" << p.getParseBytePos() << "\n";
			return 2;
		}
	}
	if (!p.isValidEndOfDocument()) {
		std::cerr << "Bad document end\n";
		return 2;
	}
	if (!printCb.isValidDocument()) {
		std::cerr << "Bad nesting in document xml\n";
		return 3;
	}
	
	fclose(f);
	return exit_code;
}
