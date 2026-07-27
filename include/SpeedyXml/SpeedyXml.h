#pragma once
#include <string>
#include <vector>
#include <span>
#include <optional>
#include <iosfwd>

namespace SpeedyXml {

struct XmlAttribute {
	/// xml-attribute key and value. entities have already been xml-decoded.
	std::string_view key, value;
};

/**
 * @brief Callbacks called from the parser for the client to handle the parsed xml.
 * @note The lifetime of every passed parameter is ONLY valid during the lifetime of the callback.
 */
class XmlParserInterface {
public:
	using XmlAttribute = ::SpeedyXml::XmlAttribute;
	
	/**
	 * @brief notify about Opening xml-tag.
	 * @param attribs attribute list of this xml-tag. attributes are xml-decoded.
	 */
	virtual void openTag (std::string_view tagName, std::span<const XmlAttribute> attribs) {}
	virtual void closeTag (std::string_view tagName) {}
	/**
	 * @brief Text data between opening or closing tag
	 * @param insideCData We are inside a CDATA section.
	 * If false, the text data is NOT decoded. @ref decodeXmlChars must be called if the text is of interest to the client.
	 */
	virtual void textData (std::string_view data, bool insideCData) {}
};

class XmlStreamParser {
public:
	XmlStreamParser(XmlParserInterface *p);
	XmlStreamParser(const XmlStreamParser &) = delete; // cb may own a heap-allocated validation layer
	XmlStreamParser &operator=(const XmlStreamParser &) = delete;
	~XmlStreamParser();
	
	/**
	 * @brief Feed input bytes to parser. Must be called repeatedly.
	 * @param nBytes must be >= 1
	 * @pre all calls except the last to feedInput must have nBytes >= 64
	 * The parser is optimized for larger chunks to minimize overhead at buffer boundaries.
	 * @return false if the document is not valid xml.
	 */
	bool feedInput (const char *data, int nBytes);
	
	/**
	 * @brief Read from standard stream until EOF
	 * @return false if the document is not valid xml.
	 */
	bool readStream(std::istream &is);
	
	/// @brief Check whether Xml document was valid. Call after @ref readStream or after the last slice to @ref feedInput.
	bool isValidEndOfDocument() const;
	
	const char *getError() const { return errMsg; }
	
	/**
	 * @brief Toggle whether to fire @ref XmlParserInterface::textData events. Default is true.
	 * Can be explicitly switched on/off between openTag/closeTag to only fire for tags where text is of interest to the client.
	 */
	void setEnableTextEvent(bool enable) {
		fireTextEvent = enable;
	}
	
	/**
	 * @brief Decode special xml entities like &amp; or &x1234;
	 * @param rawIn xml-string containing potentially encoded attributes
	 * @param buffer non-null string buffer used for storage if decoding is necessary. NOTE: Will be appended to. Caller must clear if desired.
	 * @return a view of the decoded string. If no decoding was needed, it returns `rawIn`.
	 * Optional will be unset when the input data contains characters that cannot be incoded in xml. 
	 */
	static std::optional<std::string_view> decodeXmlChars (std::string_view rawIn, std::string *buffer);
	
	/**
	 * @brief Version of @ref decodeXmlChars using an internal buffer for decoding.
	 * @return Lifetime of returned string-view ends when this method is called again or any other non-cost method of this object.
	 */
	std::optional<std::string_view> decodeXmlCharsInternalBuffer (std::string_view in) {
		return decodeXmlChars(in, &tmpBuf);
	}
	
	/**
	 * @brief Reset parsing state for another document.
	 */
	void reset();
	
	/**
	 * @brief Enable or Disable validation of tag hierarchy.
	 * Validation will throw an exception when it encounters incorrectly nested tags.
	 * @note It's still necessary to call isValidEndOfDocument at the end.
	 * @param maxDepth maximum allowed nesting depth
	 */
	void enableValidation_TagNesting (int maxDepth = 64);
	
	/// @return byte position from start within current document.
	std::size_t getCurrentBytePosition() const;
private:
	enum S : unsigned char {
		Invalid,
		XmlHeader,
		InText,
		InOpenTag,
		InComment,
		InCData,
	};
	S s;
	enum Flags : unsigned char {
		FL_HAS_VALIDATION = 1U << 0,
	};
	unsigned char flags = 0; // Not cleared by reset(): an installed validation layer survives it.
	char pendingQuote = 0; // Set when the tag-end scan cut inside this quoted attribute value; the real '>' comes after its closing quote.
	bool fireTextEvent;
	unsigned tmpPosOff;
	std::size_t curPos;
	std::string lastBuffer;
	std::string tmpBuf;
	std::vector<XmlAttribute> attrs;
	
	XmlParserInterface *cb = nullptr;
	const char *errMsg = nullptr;
	
	struct ValidationLayer;
	
	bool malformedXml (const char *err) {
		this->errMsg = err;
		return false;
	}
	
	S handleTag (const char *openTagStart, const char *end);
	void resetValidationLayer();
	bool parseAttributes(const char *c, const char *end, int *nAttrs);
	const char *handleXmlHeader (const char *headStart, const char *end);
	
	void textEvent (std::string_view data, bool insideCData) {
		if (fireTextEvent)
			cb->textData(data, insideCData);
	}
};


}
