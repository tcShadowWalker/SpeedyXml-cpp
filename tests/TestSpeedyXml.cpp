#include "SpeedyXml/SpeedyXml.h"
#include <iostream>
#include <string>
#include <vector>
#include <functional>
#include <stdexcept>
#include <numeric>
#include <algorithm>

class TestException : public std::exception {
	std::string _msg;

public:
	explicit TestException(std::string p_msg) : _msg(std::move(p_msg)) {}

	TestException& appendLine (std::string_view p_msg) {
		this->_msg.append("\n\t↪ ");
		this->_msg.append(p_msg);
		return *this;
	}

	const char* what() const noexcept override {
		return _msg.c_str();
	}
};

// --- Test Harness ---
int total_tests = 0;
int failed_tests = 0;

// A simple assertion macro
#define ASSERT(condition) \
	if (!(condition)) { \
		throw TestException("Assertion failed: " #condition " at line " + std::to_string(__LINE__)); \
	}

// Overload for comparing string-like things
template<typename T, typename U>
void assert_eq_str(const T& a, const U& b, const char* cond_a, const char* cond_b, int line) {
	if (!(a == b)) {
		std::string err = "Assertion failed: ";
		err += cond_a;
		err += " == ";
		err += cond_b;
		err += " (\"";
		err += std::string(a);
		err += "\" vs \"";
		err += std::string(b);
		err += "\") at line " + std::to_string(line);
		throw TestException(err);
	}
}
#define ASSERT_EQ_STR(a, b) assert_eq_str(a, b, #a, #b, __LINE__)

void test(const std::string& name, std::function<void()> test_func) {
	const char *COLOR_RESET = "\033[0m", *COLOR_GREEN = "\033[1;32m", *COLOR_RED = "\033[1;31m";
	total_tests++;
	try {
		test_func();
		std::cout << COLOR_GREEN << "✅ [  OK  ] " << COLOR_RESET << name << std::endl;
	} catch (const std::exception& e) {
		failed_tests++;
		std::cout << COLOR_RED << "❌ [ FAIL ] " << COLOR_RESET << name << ": " << e.what() << std::endl;
	} catch (...) {
		failed_tests++;
		std::cout << COLOR_RED << "❌ [ FAIL ] " << COLOR_RESET << name << ": Unknown exception" << std::endl;
	}
}

// --- Test Callback and Helpers ---

struct TestEvent {
	enum Type { OPEN, CLOSE, TEXT };
	Type type;
	std::string name_or_text;
	std::vector<std::pair<std::string, std::string>> attrs;
	bool is_cdata = false;

	bool operator==(const TestEvent& other) const {
		return type == other.type &&
			   name_or_text == other.name_or_text &&
			   attrs == other.attrs &&
			   is_cdata == other.is_cdata;
	}
};

class TestCallback : public SpeedyXml::XmlParserInterface {
public:
	std::vector<TestEvent> events;
	std::string decoding_buffer;

	void openTag(std::string_view tagName, std::span<const SpeedyXml::XmlAttribute> attribs) override {
		TestEvent ev{TestEvent::OPEN, std::string(tagName)};
		for (const auto& attr : attribs) {
			ev.attrs.emplace_back(std::string(attr.key), std::string(attr.value));
		}
		// Sort attributes for stable comparison
		std::sort(ev.attrs.begin(), ev.attrs.end());
		events.push_back(std::move(ev));
	}

	void closeTag(std::string_view tagName) override {
		events.push_back({TestEvent::CLOSE, std::string(tagName)});
	}

	void rawTextData(std::string_view data, bool insideCData) override {
		// Merge split deliveries first: one node may arrive in several calls, some of them pure whitespace.
		if (!events.empty() && events.back().type == TestEvent::TEXT && events.back().is_cdata == insideCData) {
			events.back().name_or_text.append(data);
			return;
		}
		// Ignore standalone whitespace-only text (between tags) for simpler tests
		if (data.find_first_not_of(" \t\r\n") == std::string_view::npos) {
			return;
		}
		events.push_back({TestEvent::TEXT, std::string(data), {}, insideCData});
	}
};

// Helper to run a parse test with various chunk sizes to stress buffer boundaries
void _run_parse_test_impl(const std::string& xml, const std::vector<TestEvent>& expected_events, bool expect_success = true) {
	// Test 1: All at once
	{
		TestCallback cb;
		SpeedyXml::XmlStreamParser p(&cb);
		bool success = p.feedInput(xml.data(), xml.size());
		if (expect_success) {
			if (!success)
				std::cout << p.getError() << "\n";
			ASSERT(success && "Parsing failed unexpectedly");
			ASSERT(p.isValidEndOfDocument() && "End of document is not valid");
			if (!(cb.events == expected_events)) {
				 for(const auto &e : cb.events) {
					std::cout << e.type << ": " << e.name_or_text << "\n";
				}
			}
			ASSERT(cb.events == expected_events);
		} else {
			ASSERT(!success || !p.isValidEndOfDocument());
			return;
		}
	}

	// Test 2: Various chunk sizes, starting at 1: the parser must be chunk-size independent.
	for (size_t chunk_size = 1; chunk_size < xml.size() + 2; ++chunk_size) {
		//std::cout << "STRT Chunk " << chunk_size << "\n";
		TestCallback cb;
		SpeedyXml::XmlStreamParser p(&cb);
		for (size_t i = 0; i < xml.size(); i += chunk_size) {
			size_t len = std::min(chunk_size, xml.size() - i);
			if (!p.feedInput(xml.data() + i, len)) {
				throw TestException("Parsing failed for chunk size " + std::to_string(chunk_size));
			}
		}
		if (!p.isValidEndOfDocument()) {
			throw TestException("End of document invalid for chunk size " + std::to_string(chunk_size));
		}
		if (cb.events != expected_events) {
			for(const auto &e : cb.events) {
				std::cout << e.type << ": " << e.name_or_text << "\n";
			}
			throw TestException("Event mismatch for chunk size " + std::to_string(chunk_size));
		}
	}
}

// Helper to run a parse test with various chunk sizes to stress buffer boundaries
void run_parse_test(const std::string& xml, const std::vector<TestEvent>& expected_events, bool expect_success = true) {
	try {
		_run_parse_test_impl(xml, expected_events, expect_success);
	} catch (TestException& e) {
		e.appendLine("Msg was '" + xml + "'");
		throw;
	}
}

// --- Test Cases ---

void test_simple_tags() {
	run_parse_test("<r/>", {{TestEvent::OPEN, "r"}, {TestEvent::CLOSE, "r"}});
	run_parse_test("<r></r>", {{TestEvent::OPEN, "r"}, {TestEvent::CLOSE, "r"}});
	run_parse_test("<root><child/></root>", {{TestEvent::OPEN, "root"}, {TestEvent::OPEN, "child"}, {TestEvent::CLOSE, "child"}, {TestEvent::CLOSE, "root"}});
}

void test_attributes() {
	run_parse_test(R"(<r a="1" b="2"/>)", {{TestEvent::OPEN, "r", {{"a", "1"}, {"b", "2"}}}, {TestEvent::CLOSE, "r"}});
	run_parse_test(R"(<r b="2"   a="1" />)", {{TestEvent::OPEN, "r", {{"a", "1"}, {"b", "2"}}}, {TestEvent::CLOSE, "r"}});

	// Two decoded attributes: the second decode must not invalidate the first one's view (tmpBuf reallocation)
	std::string big(200, 'x');
	run_parse_test("<r a=\"&amp;\" b=\"" + big + "&lt;\"/>", {{TestEvent::OPEN, "r", {{"a", "&"}, {"b", big + "<"}}}, {TestEvent::CLOSE, "r"}});

	// Unescaped '>' is legal inside quoted attribute values
	run_parse_test(R"(<r a="x>y"/>)", {{TestEvent::OPEN, "r", {{"a", "x>y"}}}, {TestEvent::CLOSE, "r"}});
	run_parse_test(R"(<r a=">>>" b="1>2"><c d='>'/></r>)", {{TestEvent::OPEN, "r", {{"a", ">>>"}, {"b", "1>2"}}},
		{TestEvent::OPEN, "c", {{"d", ">"}}}, {TestEvent::CLOSE, "c"}, {TestEvent::CLOSE, "r"}});
	run_parse_test(R"(<r a="&lt;x>y" b="z"/>)", {{TestEvent::OPEN, "r", {{"a", "<x>y"}, {"b", "z"}}}, {TestEvent::CLOSE, "r"}});
}

void test_text_and_cdata() {
	run_parse_test("<r>hello</r>", {{TestEvent::OPEN, "r"}, {TestEvent::TEXT, "hello"}, {TestEvent::CLOSE, "r"}});
	run_parse_test("<r><![CDATA[<world>]]></r>", {{TestEvent::OPEN, "r"}, {TestEvent::TEXT, "<world>", {}, true}, {TestEvent::CLOSE, "r"}});
	run_parse_test("<r><![CDATA[one]]>two<![CDATA[three]]></r>", {{TestEvent::OPEN, "r"}, {TestEvent::TEXT, "one", {}, true}, {TestEvent::TEXT, "two"}, {TestEvent::TEXT, "three", {}, true}, {TestEvent::CLOSE, "r"}});
}

void test_comments() {
	run_parse_test("<!-- comment --><r/>", {{TestEvent::OPEN, "r"}, {TestEvent::CLOSE, "r"}});
	run_parse_test("<r><!-- comment --></r>", {{TestEvent::OPEN, "r"}, {TestEvent::CLOSE, "r"}});
	// The test callback merges consecutive text nodes if no other events (like open/close tag) occur between them.
	// The parser emits text("a"), skips the comment, then emits text("b"), which the test callback merges.
	run_parse_test("<r>a<!---->b</r>", {{TestEvent::OPEN, "r"}, {TestEvent::TEXT, "ab"}, {TestEvent::CLOSE, "r"}});
}

void test_edge_cases() {
	// Self-closing tag with whitespace before the slash. Using single quotes.
	run_parse_test("<r a='1' />", {{TestEvent::OPEN, "r", {{"a", "1"}}}, {TestEvent::CLOSE, "r"}});

	// XML Declaration, with and without space before '?>'
	run_parse_test(R"(<?xml version="1.0" encoding="UTF-8" ?><root/>)", {{TestEvent::OPEN, "root"}, {TestEvent::CLOSE, "root"}});
	run_parse_test(R"(<?xml version="1.0"?><root/>)", {{TestEvent::OPEN, "root"}, {TestEvent::CLOSE, "root"}});

	// Whitespace before '>' in a closing tag
	run_parse_test("<r>x</r >", {{TestEvent::OPEN, "r"}, {TestEvent::TEXT, "x"}, {TestEvent::CLOSE, "r"}});

	// Trailing whitespace after the root element is valid
	run_parse_test("<r/>\n  \n", {{TestEvent::OPEN, "r"}, {TestEvent::CLOSE, "r"}});

	// Empty comment and CDATA
	run_parse_test("<r><!----><![CDATA[]]></r>", {{TestEvent::OPEN, "r"}, {TestEvent::CLOSE, "r"}});

	// CDATA containing comment-like structures
	run_parse_test("<r><![CDATA[<!-- not a comment -->]]></r>", {{TestEvent::OPEN, "r"}, {TestEvent::TEXT, "<!-- not a comment -->", {}, true}, {TestEvent::CLOSE, "r"}});

	// CDATA containing a partial end marker
	run_parse_test("<r><![CDATA[one]>two]]></r>", {{TestEvent::OPEN, "r"}, {TestEvent::TEXT, "one]>two", {}, true}, {TestEvent::CLOSE, "r"}});

	// Comment containing tag-like structures
	run_parse_test("<r><!-- <ignore/> --></r>", {{TestEvent::OPEN, "r"}, {TestEvent::CLOSE, "r"}});
}

void test_max_buffer_size() {
	TestCallback cb;
	SpeedyXml::XmlStreamParser p(&cb);
	p.setMaxBufferSize(8);
	// Only tags are buffered (text/CDATA stream through), so the limit applies to a tag spanning slices.
	std::string xml = R"(<r long_attribute="0123456789"/>)";
	bool ok = p.feedInput(xml.data(), 4); // "<r l" buffers 4 tag bytes: fine
	ASSERT(ok);
	ok = p.feedInput(xml.data() + 4, 12); // 16 buffered tag bytes now: over the limit
	ASSERT(!ok);
	ASSERT(std::string_view(p.getError()).find("maximum") != std::string_view::npos);

	// A long text node must NOT be limited: it is streamed, not buffered.
	p.reset();
	p.setMaxBufferSize(8);
	std::string xml2 = "<r>0123456789abcdef</r>";
	for (size_t i = 0; i < xml2.size(); i += 4)
		ASSERT(p.feedInput(xml2.data() + i, std::min<size_t>(4, xml2.size() - i)));
	ASSERT(p.isValidEndOfDocument());
}

void test_doctype() {
	run_parse_test("<!DOCTYPE note>\n<r/>", {{TestEvent::OPEN, "r"}, {TestEvent::CLOSE, "r"}});
	// Internal subsets are unsupported and must fail loudly instead of silently swallowing the document.
	run_parse_test(R"(<!DOCTYPE x [<!ENTITY a "b">]><r/>)", {}, false);
}

void test_processing_instruction() {
	// Processing Instruction (should be ignored by this parser)
	run_parse_test(R"(<root><?pi-target content?></root>)", {{TestEvent::OPEN, "root"}, {TestEvent::CLOSE, "root"}});
}

void test_mixed_content_and_unicode() {
	// Mixed content with multiple nested tags and text nodes
	run_parse_test("<p>text1<b>bold</b>text2<i>italic</i>text3</p>", {{TestEvent::OPEN, "p"},
		{TestEvent::TEXT, "text1"}, {TestEvent::OPEN, "b"}, {TestEvent::TEXT, "bold"}, {TestEvent::CLOSE, "b"},
		{TestEvent::TEXT, "text2"}, {TestEvent::OPEN, "i"}, {TestEvent::TEXT, "italic"}, {TestEvent::CLOSE, "i"},
		{TestEvent::TEXT, "text3"}, {TestEvent::CLOSE, "p"}});

	// High-codepoint unicode entity: U+1F600 GRINNING FACE -> UTF-8: F0 9F 98 80
	const char* grinning_face = "\xF0\x9F\x98\x80";
	run_parse_test(R"(<r val="&#x1F600;"/>)", {{TestEvent::OPEN, "r", {{"val", grinning_face}}}, {TestEvent::CLOSE, "r"}});

	// Deeply nested structure
	std::string deep_xml;
	std::vector<TestEvent> deep_events;
	const int depth = 30; // Keep depth reasonable to not slow down tests too much
	for (int i = 0; i < depth; ++i) { deep_xml += "<d>"; deep_events.push_back({TestEvent::OPEN, "d"}); }
	deep_xml += "text"; deep_events.push_back({TestEvent::TEXT, "text"});
	for (int i = 0; i < depth; ++i) { deep_xml += "</d>"; deep_events.push_back({TestEvent::CLOSE, "d"}); }
	run_parse_test(deep_xml, deep_events);
}

void test_entity_decoding() {
	run_parse_test(R"(<trivial a="X &lt; Y &gt; Z" />)", {{TestEvent::OPEN, "trivial", {{"a", "X < Y > Z"}}}, {TestEvent::CLOSE, "trivial"}});
	run_parse_test(R"(<r a="&lt;&gt;&amp;&quot;&apos;" t="&#65;&#x42;"/>)", {{TestEvent::OPEN, "r", {{"a", "<>&\"'"}, {"t", "AB"}}}, {TestEvent::CLOSE, "r"}});
	// Note: Text nodes are not decoded by the parser, only attributes. This is a valid design choice.
	run_parse_test(R"(<r>AT&amp;T</r>)", {{TestEvent::OPEN, "r"}, {TestEvent::TEXT, "AT&amp;T"}, {TestEvent::CLOSE, "r"}});
	// Unknown entities (e.g. declared in a DTD we don't read, like &auml;) pass through unchanged
	run_parse_test(R"(<r a="Sch&auml;uble &amp; Co"/>)", {{TestEvent::OPEN, "r", {{"a", "Sch&auml;uble & Co"}}}, {TestEvent::CLOSE, "r"}});
}

void test_malformed_xml() {
	run_parse_test("<r", {}, false);
	run_parse_test("<r a='v", {}, false);
	run_parse_test("<r a=v>", {}, false);
	run_parse_test("<r>text", {}, false);
	run_parse_test(R"(<r a="&#xZZ;"/>)", {}, false); // malformed numeric reference
	run_parse_test("<r>trailing", {}, false);
	run_parse_test("<r/>junk", {}, false); // non-whitespace data after the root element
	run_parse_test(R"(<r a=">)", {}, false); // unterminated attribute value containing '>'
}

void test_validation_layer() {
	TestCallback cb;
	SpeedyXml::XmlStreamParser p(&cb);
	p.enableValidation_TagNesting();

	std::string valid_xml = "<r><c/></r>";
	ASSERT(p.feedInput(valid_xml.data(), valid_xml.size()));
	ASSERT(p.isValidEndOfDocument());

	p.reset();
	p.enableValidation_TagNesting();
	std::string invalid_xml = "<r><c></r>";
	bool did_throw = false;
	try {
		p.feedInput(invalid_xml.data(), invalid_xml.size());
	} catch (const SpeedyXml::XmlValidationException &e) {
		did_throw = true;
		ASSERT_EQ_STR(std::string(e.what()), "Bad Xml Document nesting CloseTag: Expected c was r");
	}
	ASSERT(did_throw);

	// reset() keeps the validation layer but clears its state: an aborted document must not leak into the next one.
	p.reset();
	std::string partial = "<r><c>";
	ASSERT(p.feedInput(partial.data(), partial.size()));
	p.reset();
	ASSERT(p.feedInput(valid_xml.data(), valid_xml.size()));
	ASSERT(p.isValidEndOfDocument());
}

void test_text_chunk_entity_guarantee() {
	// Text chunks must never end inside a decodable reference, regardless of how the input is sliced:
	// decoding every non-CDATA chunk independently must work and yield the same total content.
	class ChunkDecodeCallback : public SpeedyXml::XmlParserInterface {
	public:
		std::string decodedText;
		bool decodeFailed = false;
		void rawTextData(std::string_view data, bool insideCData) override {
			if (insideCData) {
				decodedText.append(data);
				return;
			}
			std::string buf;
			auto res = SpeedyXml::XmlStreamParser::decodeXmlChars(data, &buf);
			if (!res) { decodeFailed = true; return; }
			decodedText.append(*res);
		}
	};

	const std::string xml = "<r>A&amp;B &#x10FFFF;<![CDATA[&amp;]]>&lt;tail&gt; &quot;q&apos; XY &"
		" Z<b>&#65;</b>end</r>";
	const std::string expected = "A&B \xF4\x8F\xBF\xBF&amp;<tail> \"q' XY & ZAend";
	for (size_t chunk = 1; chunk <= xml.size() + 1; ++chunk) {
		ChunkDecodeCallback cb;
		SpeedyXml::XmlStreamParser p(&cb);
		for (size_t i = 0; i < xml.size(); i += chunk)
			ASSERT(p.feedInput(xml.data() + i, std::min(chunk, xml.size() - i)));
		ASSERT(p.isValidEndOfDocument());
		ASSERT(!cb.decodeFailed);
		if (cb.decodedText != expected)
			throw TestException("Decoded text mismatch for chunk size " + std::to_string(chunk) + ": '" + cb.decodedText + "'");
	}

	// A reference cut by the end of the document is trailing non-whitespace text: invalid, even though
	// the delivered part of the trailing text (" ") is pure whitespace and the "&am" is still held back.
	{
		ChunkDecodeCallback cb;
		SpeedyXml::XmlStreamParser p(&cb);
		const std::string bad = "<r/> &am";
		ASSERT(p.feedInput(bad.data(), bad.size()));
		ASSERT(!p.isValidEndOfDocument());
	}
}

void test_decode_function() {
	std::string buf;
	std::optional<std::string_view> res;

	buf.clear();
	res = SpeedyXml::XmlStreamParser::decodeXmlChars("hello", &buf);
	ASSERT(res.has_value() && *res == "hello" && buf.empty());

	buf.clear();
	res = SpeedyXml::XmlStreamParser::decodeXmlChars("&lt;test&gt;", &buf);
	ASSERT(res.has_value() && *res == "<test>" && buf == "<test>");

	buf.clear();
	res = SpeedyXml::XmlStreamParser::decodeXmlChars("&#65;&#x42;", &buf);
	ASSERT(res.has_value() && *res == "AB" && buf == "AB");

	buf.clear();
	res = SpeedyXml::XmlStreamParser::decodeXmlChars("&bogus;", &buf); // unknown entity: passed through
	ASSERT(res.has_value() && *res == "&bogus;");
	
	buf.clear();
	res = SpeedyXml::XmlStreamParser::decodeXmlChars("&#65", &buf);
	ASSERT(!res.has_value());

	buf.clear();
	res = SpeedyXml::XmlStreamParser::decodeXmlChars("abc&", &buf); // '&' at the very end: must not read out of bounds
	ASSERT(res.has_value() && *res == "abc&");

	buf.clear();
	res = SpeedyXml::XmlStreamParser::decodeXmlChars("&#x7F;&#x7FF;&#xFFFF;", &buf); // UTF-8 length boundaries; no overlong encodings
	ASSERT(res.has_value() && *res == "\x7F\xDF\xBF\xEF\xBF\xBF");

	buf.clear();
	ASSERT(!SpeedyXml::XmlStreamParser::decodeXmlChars("&#xD800;", &buf).has_value()); // UTF-16 surrogate
	buf.clear();
	ASSERT(!SpeedyXml::XmlStreamParser::decodeXmlChars("&#x110000;", &buf).has_value()); // beyond U+10FFFF
}

int main(int, char**) {
	test("Simple Tags", test_simple_tags);
	test("Attributes", test_attributes);
	test("Text and CDATA", test_text_and_cdata);
	test("Comments", test_comments);
	test("Edge Cases", test_edge_cases);
	test("Mixed Content and Unicode", test_mixed_content_and_unicode);
	test("Entity Decoding in Attributes", test_entity_decoding);
	test("Malformed XML", test_malformed_xml);
	test("Validation Layer", test_validation_layer);
	test("Standalone Decode Function", test_decode_function);
	test("Text Chunk Entity Guarantee", test_text_chunk_entity_guarantee);
	test("Xml Processing Instructions",  test_processing_instruction);
	test("Doctype", test_doctype);
	test("Max Buffer Size", test_max_buffer_size);

	if (failed_tests > 0) {
		std::cout << "\n" << failed_tests << " of " << total_tests << " tests failed.\n";
		return 1;
	}
	std::cout << "\nAll " << total_tests << " tests passed.\n";
	return 0;
}