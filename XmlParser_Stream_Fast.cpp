#include <iostream>
#include <stdio.h>
#include <string>
#include <vector>
#include <span>

struct XmlAttribute {
	std::string_view key, value;
};

class ParserInterface {
public:
	void openTag (std::string_view tagName, std::span<const XmlAttribute> attribs) {}
	void closeTag (std::string_view tagName) {}
	void charData (std::string_view data) {}
};

class XmlStreamParser {
public:
	void feedInput (const char *data, int nBytes);
	
private:
	enum S {
		XmlHeader,
		InText,
		InOpenTag_Name,
		InOpenTag_Attribute_Key_Begin,
		InOpenTag_Attribute_Value,
		InCloseTag,
	};
	S s = InText; // TODO XmlHeader
	std::string curTagName;
	std::vector<XmlAttribute> attrs;
	struct {
		std::string attribKey;
	} bc;
	
	ParserInterface *cb = nullptr;
	const char *errMsg = nullptr;
	
	void malformedXml (const char *err) {
		this->errMsg = err;
	}
};

void XmlStreamParser::feedInput (const char *data, int nBytes)
{
	const char *c = data, *ce = data + nBytes;
NextIter:
	for(; c < ce; ++c) {
		switch (s) {
		case XmlHeader:
			// TODO
			break;
		case InOpenTag_Name: { // Can only happen at start of function.
			const char *tagStart = c;
			for(; c < ce; ++c) {
				if (*c == ' ') {
					curTagName.append(tagStart, c);
					s = InOpenTag_Attribute_Key_Begin;
					++c;
					goto NextIter;
				}
				else if  (*c == '>') {
					curTagName.append(tagStart, c);
					cb->openTag(curTagName, {});
					curTagName.clear();
					s = InText;
					++c;
					goto NextIter;
				}
				// else: tag-character
			}
			// reached end of buffer.
			curTagName.append(tagStart, c);
			s = InOpenTag_Name;
			return;
		}
		case InText: {
			if (*c == '<') {
				++c;
				s = InOpenTag_Name;
			}
			break;
		}
		case InOpenTag_Attribute_Key_Begin: {
			const char *start = c;
			for(;; ++c) {
				if (c == ce) {
					bc.attribKey.append(start, c);
					return;
				} else if (*c == ' ') { continue;
				} else if (*c == '=') {
					
					s = InOpenTag_Attribute_Value;
					break;
				} else if (*c == '>') {
					return malformedXml("Expected '=' for attribute assignment");
				}
			}
		}
		case InOpenTag_Attribute_Value: {
			cb->openTag(curTagName, attrs);
			curTagName.clear();
			attrs.clear();
		}
			//attrs
		//case InCloseTag:
		}
	}
}

int main (int argc, const char **argv)
{
	const char *fn = argv[1];
	FILE *f = fopen(fn, "r");
	if (!f) {
		fprintf(stderr, "Failed to open file: %s\n", fn);
		return 1;
	}
	
	XmlStreamParser p;
	for(; !feof(f) ;) {
		char buf[4096];
		int r = fread(buf, 1, sizeof(buf), f);
		p.feedInput(buf, r);
	}
	
	fclose(f);
}
