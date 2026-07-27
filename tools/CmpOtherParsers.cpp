#include <iostream>
#include <fstream>
#include <time.h>
#include <sys/time.h>

#include "SpeedyXml/SpeedyXml.h"
#include <string.h>
#include <vector>
#ifdef HAVE_EXPAT
#include "expat.h"
#endif
#ifdef HAVE_RAPIDXML
#include "rapidxml/rapidxml.hpp"
#endif
#ifdef HAVE_PUGIXML
#include "pugixml.hpp"
#endif
#ifdef HAVE_LIBXML2
#include <libxml/parser.h>
#endif

// clang++ -O3 -o cmp CmpOtherParsers.cpp -lexpat
// /usr/bin/time -v ./cmp xml/large.xml
// Measured: 3 seconds for 235 MB Xml. Expat.

constexpr const unsigned BUFF_SIZE = 1 * 1024 * 1024;

#ifdef HAVE_EXPAT
bool useRawExpat (const char *filename)
{
	std::ifstream istr (filename, std::ios::in | std::ios::binary);
	if (!istr.good()) {
		std::cerr << "Failed to open file: " << filename << "\n";
		return false;
	}
	auto m_pParser = XML_ParserCreate(NULL);
	const char *encoding = nullptr;
	XML_ParserReset(m_pParser, encoding);
	XML_SetUserData(m_pParser, nullptr);
	auto xmlStartElement = [] (void* pUserData, const char* pszName, const char** ppAttribs) {
		
	};
	auto xmlEndElement = [] (void* pUserData, const char* pszName) {
		
	};
	XML_SetElementHandler(m_pParser, xmlStartElement, xmlEndElement);

	bool bSuccess = true;
	for(bool done = false; !done; ) {
		char *xmlBuf = (char*)XML_GetBuffer(m_pParser, BUFF_SIZE);
		
		istr.read(xmlBuf, BUFF_SIZE);
		auto lBytesRead = istr.gcount();
		
		done = /*lBytesRead < BUFF_SIZE || */ istr.eof();
		if (XML_Parse(m_pParser, xmlBuf, static_cast<int>(lBytesRead), done) == XML_STATUS_ERROR) {
			//if (!(m_bParserStopped && m_strLastError.empty())) {
				//ParseError();
				bSuccess = false;
			//}
			done = true;
		}
	}
	if (!bSuccess)
		std::cerr << XML_ErrorString(XML_GetErrorCode(m_pParser)) << "\n";
	return bSuccess;
}
#endif

#ifdef HAVE_LIBXML2
// No-op SAX2 callbacks, mirroring the no-op element handlers registered for expat.
static void lx2StartElementNs (void *, const xmlChar *, const xmlChar *, const xmlChar *, int, const xmlChar **, int, int, const xmlChar **) {}
static void lx2EndElementNs (void *, const xmlChar *, const xmlChar *, const xmlChar *) {}
static void lx2SilentError (void *, const char *, ...) {}

bool useLibXml2 (const char *filename)
{
	std::ifstream istr (filename, std::ios::in | std::ios::binary);
	if (!istr.good()) {
		std::cerr << "Failed to open file: " << filename << "\n";
		return false;
	}
	xmlSAXHandler sax = {};
	sax.initialized = XML_SAX2_MAGIC;
	sax.startElementNs = &lx2StartElementNs;
	sax.endElementNs = &lx2EndElementNs;
	sax.error = &lx2SilentError;
	sax.warning = &lx2SilentError;

	xmlParserCtxtPtr ctxt = xmlCreatePushParserCtxt(&sax, nullptr, nullptr, 0, filename);
	if (!ctxt)
		return false;

	bool ok = true;
	for (bool done = false; !done; ) {
		char buf[BUFF_SIZE];
		istr.read(buf, sizeof(buf));
		const auto lBytesRead = istr.gcount();
		done = istr.eof();
		if (xmlParseChunk(ctxt, buf, static_cast<int>(lBytesRead), done ? 1 : 0) != 0) {
			ok = false;
			break;
		}
	}
	ok = ok && ctxt->wellFormed;
	xmlFreeParserCtxt(ctxt);
	return ok;
}
#endif

#ifdef HAVE_PUGIXML
bool usePugiXml (const char *filename)
{
	pugi::xml_document doc;
	pugi::xml_parse_result result = doc.load_file( filename );
	if (!result)
		return false;
	return true;
}
#endif

bool useSpeedyXml (const char *filename)
{
	FILE *f = fopen(filename, "rb");
	if (!f)
		throw std::runtime_error("Failed to open file: " + std::string(filename));
	
	class DummyCb : public SpeedyXml::XmlParserInterface {};
	DummyCb dummyCb;
	
	SpeedyXml::XmlStreamParser p (&dummyCb);
	for(;;) {
		char buf[BUFF_SIZE];
		int r = fread(buf, 1, sizeof(buf), f);
		if (r == 0) {
			if (!feof(f)) {
				return false;
			}
			break;
		}
		if (!p.feedInput(buf, r)) {
			return false;
		}
	}
	if (!p.isValidEndOfDocument()) {
		return false;
	}
	return true;
}

#ifdef HAVE_RAPIDXML
bool useRapidXml (const char *filename)
{
	FILE *f = fopen(filename, "rb");
	if (!f)
		throw std::runtime_error("Failed to open file: " + std::string(filename));
	if (fseek(f, 0, SEEK_END) != 0)
		throw std::runtime_error("Failed to determine file size");
	const std::size_t fs = ftell(f);
	if (fseek(f, 0, SEEK_SET) != 0)
		throw std::runtime_error("Failed to reset file-ptr");
	char *memory = (char*)malloc(fs + 1);
	if (!memory)
		throw std::runtime_error("Failed to allocate memory for RapidXml");
	if (fread(memory, 1, fs, f) != fs)
		throw std::runtime_error("Failed to read data into memory for RapidXml");
	memory[fs] = '\0';
	
	rapidxml::xml_document<> doc;
	try {
		doc.parse<0>( memory );    // 0 means default parse flags
	} catch (const std::exception &e) {
		return false;
	}
	return true;
}
#endif

int main (int argc, const char **argv)
{
	const char *filename = nullptr;
	for (int i = 1; i < argc; ++i) {
		filename = argv[i];
	}
	if (!filename) {
		std::cerr << "usage: bench <file.xml>\n";
		return 1;
	}

	struct ParserImpl {
		const char *name;
		bool (*pfn) (const char *fn);
	};
	std::vector<ParserImpl> parsers; // Whatever was available at build time (see CMakeLists), plus SpeedyXml.
#ifdef HAVE_EXPAT
	parsers.push_back(ParserImpl{"Expat", &useRawExpat});
#endif
#ifdef HAVE_LIBXML2
	parsers.push_back(ParserImpl{"LibXml2", &useLibXml2});
#endif
#ifdef HAVE_PUGIXML
	parsers.push_back(ParserImpl{"PugiXml", &usePugiXml});
#endif
#ifdef HAVE_RAPIDXML
	parsers.push_back(ParserImpl{"RapidXml", &useRapidXml});
#endif
	parsers.push_back(ParserImpl{"SpeedyXml", &useSpeedyXml});
	
	double fileSize = [filename] () {
		FILE *f = fopen(filename, "rb");
		if (!f)
			throw std::runtime_error("Failed to open file: " + std::string(filename));
		if (fseek(f, 0, SEEK_END) != 0)
			throw std::runtime_error("Failed to determine file size");
		return ftell(f);
	}() / 1024.0 / 1024.0;
	
	int exit_code = 0;
	for(const ParserImpl &p : parsers)
	{
		struct timeval starttime, endtime;
		gettimeofday(&starttime, NULL);
		
		if(!p.pfn(filename)) {
			std::cerr << "Parser failed: " << p.name << "\n";
			exit_code = 1;
		}
		
		gettimeofday(&endtime, NULL);
		
		double tt = endtime.tv_sec-starttime.tv_sec + 
                                ((double)(endtime.tv_usec-starttime.tv_usec) / 1000000);
		std::cout << p.name << " " << tt << " sec; file-size: " << fileSize << " MiB\n";
	}
	
	return exit_code;
}
