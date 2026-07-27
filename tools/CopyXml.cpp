#include "SpeedyXml/SpeedyXml.h"
#include <fstream>
#include <errno.h>
#include <string.h>
#include <iostream>

void escapeXmlString(std::string_view _src, std::string *target )
{
	for(const char *c = _src.data(), *_e = c + _src.size(); c != _e; ++c )
	{
		switch( *c ) {
		case '&':  target->append( "&amp;" ); break;
		case '\"': target->append( "&quot;" ); break;
		case '\'': target->append( "&apos;" ); break;
		case '<':  target->append( "&lt;" ); break;
		case '>':  target->append( "&gt;" ); break;
		default:   target->append( 1, *c ); break;
		}
	}
}

class CopyXml : public SpeedyXml::XmlParserInterface {
public:
	void openTag (std::string_view tagName, std::span<const XmlAttribute> attribs) override;
	void closeTag (std::string_view tagName) override;
	void rawTextData (std::string_view data, bool insideCData) override;
	
	bool isValidDocument() const { return nDepth == 0; }
	
	const SpeedyXml::XmlStreamParser *p;
	
	CopyXml(std::ostream &o) : o(o) {}
private:
	int nDepth = 0;
	std::ostream &o;
	std::string buf;
};

void CopyXml::openTag (std::string_view tagName, std::span<const XmlAttribute> attribs) {
	++nDepth;
	o << '<' << tagName << ' ';
	buf.clear();
	for(const auto &a : attribs) {
		buf += a.key;
		buf.append("=\"");
		escapeXmlString(a.value, &buf);
		buf.append("\" ");
		
	}
	o << buf;
	o << ">\n";
}
void CopyXml::closeTag (std::string_view tagName) {
	--nDepth;
	o << "</" << tagName << '>';
}
void CopyXml::rawTextData (std::string_view data, bool insideCData) {
	if (!insideCData) {
		o << data;
	} else {
		buf.clear();
		escapeXmlString(data, &buf);
		o << buf;
	}
}

int main (int argc, const char **argv)
{
	const char *fn = nullptr;
	
	for(int i = 1; i < argc; ++i) {
		const char *a = argv[i];
		if (a[0] != '-')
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
	
	std::ifstream ifs (fn, std::ios::in | std::ios::binary);
	if (!ifs.good()) {
		fprintf(stderr, "Could not open file '%s': %s\n", fn, strerror(errno));
		return 1;
	}
	
	CopyXml cb(std::cout);
	
	SpeedyXml::XmlStreamParser parser (&cb);
	
	if (!parser.readStream(ifs)) {
		fprintf(stderr, "Bad document end\n");
		return 2;
	}
	if (!cb.isValidDocument()) {
		fprintf(stderr, "Bad nesting in xml document\n");
		return 3;
	}
	
	std::cout << '\n';
}
