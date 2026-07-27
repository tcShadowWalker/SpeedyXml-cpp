# SpeedyXml

Ultra-fast streaming Xml-parser for C++20.
Does not keep data in-memory, SAX-like push model.

## Benchmark

Parsing a 235 MiB real-world Xml document, single core:

| Parser        | Model            | Time       | Relative  |
|---------------|------------------|-----------:|----------:|
| **SpeedyXml** | streaming        | **0.34 s** | 1.0×      |
| pugixml       | DOM              | 1.00 s     | 2.9×      |
| RapidXml      | DOM (in-situ)    | 1.29 s     | 3.7×      |
| libxml2       | streaming (SAX2) | 1.53 s     | 4.4×      |
| Expat         | streaming        | 4.38 s     | 12.7×     |

That is ~680 MiB/s. Note that pugixml and RapidXml build a DOM and need the whole document in memory;<br/>
libxml2 and Expat are the comparable streaming parsers.

Reproduce with `cmake -DBUILD_BENCHMARK=ON` (requires expat, pugixml, rapidxml; libxml2 optional)
and `./bench <file.xml>`.

The picture holds across publicly available documents of different shapes (fetch and rerun with [`./tools/public_bench.sh`](./tools/public_bench.sh)):

<picture>
	<source media="(prefers-color-scheme: dark)" srcset="assets/bench-datasets-dark.svg">
	<img alt="Grouped bar chart over 8 public datasets: no other parser reaches half of SpeedyXml's throughput on any document" src="assets/bench-datasets-light.svg">
</picture>

## Features

- Extremely fast; *3 times faster* than the next-fastest parser (pugixml), **4.4 times faster** than the next-fastest streaming parser (libxml2), 12.7 times faster than expat
- Simple, Sax-like Push model
- Does not keep data in-memory: text and CDATA content is streamed out as it is scanned
- Mostly zero-copy: callbacks receive views into the caller's input buffer. Some bytes are copied when xml-tags span across input-buffer boundaries.
- Little dynamic memory allocation; memory consumption is constant.
- Resolves character references (like `&#xa9;` or `&amp;`) in attribute values; `decodeXmlChars` is available for text content
- Support for CDATA sections (`<![CDATA[ ... ]]>`), comments, `<!DOCTYPE>` (skipped), processing instructions (skipped)
- Optional tag-nesting validation layer (`enableValidation_TagNesting`, throws `XmlValidationException`)

That should be enough to handle the vast majority of xml-files out there.
However, SpeedyXml does not support some rarely-used features of xml.

Limitations:

- Only supports UTF-8 encoded files
- No support for xml entity-references (`<!ENTITY`); a `<!DOCTYPE` with an internal subset is rejected. Entities declared in an external DTD (like `&auml;` in dblp.xml) are passed through undecoded.
- Not a validating parser: It will not detect all invalid xml documents as being invalid. Some validation can be optionally enabled.
- Xml processing instructions are skipped, not reported
- No namespace resolution: `xmlns` attributes and prefixed names (`ns:tag`) are passed through verbatim for the client to resolve

## Usage

```cpp
#include <SpeedyXml/SpeedyXml.h>

class MyHandler : public SpeedyXml::XmlParserInterface {
	void openTag (std::string_view name, std::span<const XmlAttribute> attribs) override {
		// attribute values arrive entity-decoded
	}
	void closeTag (std::string_view name) override {}
	void rawTextData (std::string_view data, bool insideCData) override {
		// streamed: may be called multiple times per text node; entities NOT decoded (see decodeXmlChars)
	}
};

MyHandler handler;
SpeedyXml::XmlStreamParser parser {&handler};

std::ifstream file {"doc.xml", std::ios::binary};
if (!parser.readStream(file))
	std::cerr << "Bad xml: " << (parser.getError() ? parser.getError() : "unexpected end") << "\n";
```

Or push arbitrary slices yourself with `parser.feedInput(data, n)` (large slices, e.g. 1 MiB, give the best performance) and check `parser.isValidEndOfDocument()` at the end.

## Building

CMake (`add_subdirectory` + link `SpeedyXml`), or simply vendor the two files:
`include/SpeedyXml/SpeedyXml.h` and `src/SpeedyXml.cpp`. Requires C++20 and a little-endian machine.

Run the test suite with `cmake -B build && cmake --build build && ./build/tests/run_tests`, or just `./ci.sh`.

## License

BSD-3-Clause, see [LICENSE](LICENSE).
