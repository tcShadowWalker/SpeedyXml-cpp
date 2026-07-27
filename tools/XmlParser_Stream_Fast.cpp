#include <iostream>
#include <string.h>
#include <format>
#include "SpeedyXml/SpeedyXml.h"

// Measured: 0.3 seconds for 235 MB Xml.

class PrintCallbacks : public SpeedyXml::XmlParserInterface {
public:
	void openTag (std::string_view tagName, std::span<const XmlAttribute> attribs) override {
		++nDepth;
		std::cout << "Open " << tagName << "; " << attribs.size() << " attribs: ";
		for(const auto &a : attribs) {
			std::cout << a.key << "=" << a.value << ", ";
		}
		std::cout << "\n";
		if (!fullDoc.empty()) {
			std::cout << "| " << std::string_view(&fullDoc[ p->getCurrentBytePosition() ], tagName.size() + 3) << "\n";
		}
	}
	void closeTag (std::string_view tagName) override {
		--nDepth;
		std::cout << "Close " << tagName << "\n";
		
		if (!fullDoc.empty()) {
			std::cout << "| " << std::string_view(&fullDoc[ p->getCurrentBytePosition() ], tagName.size() + 2) << "\n";
		}
	}
	void rawTextData (std::string_view data, bool insideCData) override {
		if (data.find_first_not_of(" \t\n") == data.npos)
			return;
		char c = insideCData ? 'C' : 'N';
		std::cout << std::format("Data({}): '{}'\n", c, data);
	}
	
	bool isValidDocument() const { return nDepth == 0; }
	
	std::string_view fullDoc;
	const SpeedyXml::XmlStreamParser *p;
private:
	int nDepth = 0;
};

class DummyCb : public SpeedyXml::XmlParserInterface {};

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
	
	std::string fullDoc;
	{
		if (fseek(f, 0, SEEK_END) != 0) {
			fprintf(stderr, "Failed to set file offset to end\n");
			return 1;
		}
		fullDoc.resize(ftell(f));
		if (fseek(f, 0, SEEK_SET) != 0) {
			fprintf(stderr, "Failed to reset file offset\n");
			return 1;
		}
		if (fread(fullDoc.data(), 1, fullDoc.size(), f) != fullDoc.size()) {
			fprintf(stderr, "Failed to read entire doc into memory\n");
			return 1;
		}
		if (fseek(f, 0, SEEK_SET) != 0) {
			fprintf(stderr, "Failed to reset file offset\n");
			return 1;
		}
		printCb.fullDoc = fullDoc;
	}
	
	auto *cb = haveOut ? (SpeedyXml::XmlParserInterface*)&printCb : (SpeedyXml::XmlParserInterface*)&dummyCb;
	
	SpeedyXml::XmlStreamParser p (cb);
	p.enableValidation_TagNesting();
	
	printCb.p = &p;
	
	int exit_code = 0;
	for(;;) {
		char buf[16 * 4096];
		int r = fread(buf, 1, sizeof(buf), f);
		if (r == 0) {
			if (!feof(f)) {
				std::cerr << "Failed to read from file.\n";
				exit_code = 2;
			}
			break;
		}
		//std::cerr << "Next buf: " << r << ". s: " << p.getState() << ": " << p._getBuf() << "\n";
		if (!p.feedInput(buf, r)) {
			std::cerr << "Failed to parse; Err=" << p.getError() << "; pos=" << p.getCurrentBytePosition() << "\n";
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
