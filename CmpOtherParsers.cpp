#include <iostream>
#include <fstream>
#include <time.h>
#include <sys/time.h>

#include "SpeedyXml/SpeedyXml.h"
#include "expat.h"
#include "rapidxml/rapidxml.hpp"
#include "pugixml.hpp"

// clang++ -O3 -o cmp CmpOtherParsers.cpp -lexpat
// /usr/bin/time -v ./cmp xml/large.xml
// Measured: 3 seconds for 235 MB Xml. Expat.

constexpr const unsigned BUFF_SIZE = 1 * 1024 * 1024;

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

bool usePugiXml (const char *filename)
{
	pugi::xml_document doc;
	pugi::xml_parse_result result = doc.load_file( filename );
	if (!result)
		return false;
	return true;
}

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

int main (int argc, const char **argv)
{
	const char *filename = argv[1];
	
	struct ParserImpl {
		const char *name;
		bool (*pfn) (const char *fn);
	};
	const ParserImpl parsers[] = {
		ParserImpl{"Expat", &useRawExpat},
		ParserImpl{"PugiXml", &usePugiXml},
		ParserImpl{"RapidXml", &useRapidXml},
		ParserImpl{"SpeedyXml", &useSpeedyXml},
	};
	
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
