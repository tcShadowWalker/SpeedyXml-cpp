// libFuzzer harness for SpeedyXml. Build and run with tools/fuzz.sh.
// SPDX-License-Identifier: BSD-3-Clause
#include "SpeedyXml/SpeedyXml.h"
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace {

// Reads every byte of every view the parser hands out, so ASAN catches views into freed or reallocated memory.
class TouchingCb : public SpeedyXml::XmlParserInterface {
public:
	std::string sink;
	void openTag (std::string_view t, std::span<const XmlAttribute> at) override {
		sink.assign(t);
		for (const auto &a : at) {
			sink.assign(a.key);
			sink.assign(a.value);
		}
	}
	void closeTag (std::string_view t) override { sink.assign(t); }
	void rawTextData (std::string_view d, bool) override { sink.assign(d); }
};

}

extern "C" int LLVMFuzzerTestOneInput (const uint8_t *data, size_t size)
{
	if (size < 2)
		return 0;
	const uint8_t cfg = data[0];
	uint32_t rng = data[1] + 1;
	data += 2;
	size -= 2;

	TouchingCb cb;
	SpeedyXml::XmlStreamParser p(&cb);
	p.setMaxBufferSize(1 << 16);
	if (cfg & 1)
		p.enableValidation_TagNesting(16);
	if (cfg & 2)
		p.setEnableTextEvent(false);

	try {
		std::size_t pos = 0;
		while (pos < size) {
			rng = rng * 1103515245u + 12345u;
			std::size_t chunk = 1 + (rng >> 16) % 97; // 1..97 bytes; boundary-heavy on purpose
			if (chunk > size - pos)
				chunk = size - pos;
			// Feed from an exactly-sized heap buffer: any read past the slice end lands in an ASAN redzone.
			std::vector<char> slice(data + pos, data + pos + chunk);
			if (!p.feedInput(slice.data(), (int)chunk))
				break;
			pos += chunk;
		}
		p.isValidEndOfDocument();
	} catch (const SpeedyXml::XmlValidationException &) {
		// Expected for badly nested documents when validation is enabled.
	}

	// The public decode API, on an exactly-sized buffer as well.
	if (size) {
		std::vector<char> raw(data, data + size);
		std::string buf;
		SpeedyXml::XmlStreamParser::decodeXmlChars(std::string_view(raw.data(), size), &buf);
	}
	return 0;
}
