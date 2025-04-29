#pragma once
#include <string>
#include <vector>
#include <span>
#include <optional>
#include <iosfwd>

namespace SpeedyXml {

struct XmlAttribute {
	std::string_view key, value;
};

class XmlParserInterface {
public:
	using XmlAttribute = ::SpeedyXml::XmlAttribute;
	
	virtual void openTag (std::string_view tagName, std::span<const XmlAttribute> attribs) {}
	virtual void closeTag (std::string_view tagName) {}
	virtual void textData (std::string_view data, bool insideCData) {}
};

class XmlStreamParser {
public:
	XmlStreamParser(XmlParserInterface *p);
	~XmlStreamParser();
	
	/**
	 * @brief Feed input bytes to parser. Must be called repeatedly.
	 * @param nBytes must be >= 1
	 * @pre all calls except the last to feedInput must have nBytes >= 64
	 * @return false if the document is not valid xml.
	 */
	bool feedInput (const char *data, int nBytes);
	
	/**
	 * @brief Standard stream until EOF
	 * @return false if the document is not valid xml.
	 */
	bool readStream(std::istream &is);
	
	bool isValidEndOfDocument() const;
	
	const char *getError() const { return errMsg; }
	
	/**
	 * @brief Toggle whether to fire @ref XmlParserInterface::textData events
	 */
	void setEnableTextEvent(bool enable) {
		fireTextEvent = enable;
	}
	
	/**
	 * @brief Decode special xml chars like &amp; or &x1234;
	 * @param rawIn xml-string containing potentially encoded attributes
	 * @param buffer temporary storage. NOTE: Will be appended to. Caller must clear.
	 * If null, an internal buffer is used.
	 * @return decoded string. If rawIn does not contain any special entities, returns rawIn.
	 */
	static std::optional<std::string_view> decodeXmlChars (std::string_view rawIn, std::string *buffer);
	
	std::optional<std::string_view> decodeXmlCharsInternalBuffer (std::string_view in) {
		return decodeXmlChars(in, &tmpBuf);
	}
	
	void reset();
	
	/**
	 * @brief Enable or Disable validation of tag hierarchy.
	 * @param maxDepth maximum allowed nesting depth
	 */
	void enableValidation_TagNesting (int maxDepth = 64);
	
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
	unsigned char flags;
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
	bool parseAttributes(const char *c, const char *end, int *nAttrs);
	const char *handleXmlHeader (const char *headStart, const char *end);
	
	void textEvent (std::string_view data, bool insideCData) {
		if (fireTextEvent)
			cb->textData(data, insideCData);
	}
};


}
