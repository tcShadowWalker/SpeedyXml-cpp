// Tests for SpeedyXmlDispatcher, the declarative schema layer.
#include "SpeedyXml/SpeedyXmlDispatcher.h"
#include <iostream>
#include <string>
#include <vector>
#include <functional>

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

#define ASSERT(condition) \
	if (!(condition)) { \
		throw TestException("Assertion failed: " #condition " at line " + std::to_string(__LINE__)); \
	}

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

// --- Test handler ---

using Ctx = SpeedyXml::XmlNodeContext;

struct H;
using Disp = SpeedyXml::XmlDispatcher<H>;
using Builder = SpeedyXml::XmlSchemaBuilder<H>;
using Schema = SpeedyXml::XmlSchema<H>;

struct H {
	std::vector<std::string> log;
	const Disp *disp = nullptr; // set by runCase for path()
	std::string streamed;
	bool streamWasCData = false, haveStream = false;

	void open (Ctx &c) {
		std::string s = "open " + std::string(c.tagName()) + "@" + std::to_string(c.depth());
		for (const auto &a : c.attributes())
			s += " " + std::string(a.key) + "=" + std::string(a.value);
		log.push_back(s);
	}
	void close (Ctx &c) { log.push_back("close " + std::string(c.tagName())); }
	void text (Ctx &c) { log.push_back("text " + std::string(c.tagName()) + " '" + std::string(c.text()) + "'"); }

	// onText streaming: accumulate manually with markers at CDATA-mode switches; chunk-size independent.
	void stream (Ctx &, std::string_view chunk, bool insideCData) {
		if (!haveStream || streamWasCData != insideCData) {
			streamed += insideCData ? "[CD]" : "[TX]";
			streamWasCData = insideCData;
			haveStream = true;
		}
		streamed += chunk;
	}
	void closeStream (Ctx &c) {
		log.push_back("streamed " + std::string(c.tagName()) + " '" + streamed + "'");
		streamed.clear();
		haveStream = false;
	}

	void openSkipMaybe (Ctx &c) { // dynamic skipChildren, driven by the document
		open(c);
		for (const auto &a : c.attributes())
			if (a.key == "skip" && a.value == "1")
				c.skipChildren();
	}
	void openAbort (Ctx &c) { c.abort("aborted by handler"); }
	void path (Ctx &) {
		std::string s = "path";
		for (const std::string_view t : disp->currentPath())
			s += "/" + std::string(t);
		log.push_back(s);
	}
};

// Run one document against a schema for every chunk size and with/without attach(); results must be identical.
void runCase (const Schema &schema, std::string_view xml, const std::vector<std::string> &expectedLog,
	bool expectOk = true, std::string_view errContains = {})
{
	for (int attach = 0; attach <= 1; ++attach) {
		for (std::size_t chunk = 1; chunk <= xml.size() + 1; ++chunk) {
			H h;
			Disp disp(schema, h);
			h.disp = &disp;
			SpeedyXml::XmlStreamParser p(&disp);
			if (attach)
				disp.attach(&p);
			bool feedOk = true;
			for (std::size_t i = 0; i < xml.size() && feedOk; i += chunk)
				feedOk = p.feedInput(xml.data() + i, int(std::min(chunk, xml.size() - i)));
			const bool ok = feedOk && p.isValidEndOfDocument() && !disp.failed();
			const auto describe = [&] { return " (chunk size " + std::to_string(chunk) + ", attach " + std::to_string(attach) + ")"; };
			if (ok != expectOk) {
				throw TestException(std::string("Expected ") + (expectOk ? "success" : "failure") + describe()
					+ (disp.getError() ? std::string(": ") + disp.getError() : ""));
			}
			if (!errContains.empty()) {
				const char *err = disp.getError();
				if (!err || std::string_view(err).find(errContains) == std::string_view::npos)
					throw TestException("Error message '" + std::string(err ? err : "(null)") + "' misses '" + std::string(errContains) + "'" + describe());
			}
			if (h.log != expectedLog) {
				std::string got = "Event mismatch" + describe() + ", got:";
				for (const std::string &l : h.log)
					got += "\n\t" + l;
				throw TestException(got).appendLine("Doc was '" + std::string(xml) + "'");
			}
		}
	}
}

// --- Test cases ---

void test_basic_dispatch() {
	Builder b;
	auto root = b.root("Root").onOpen(&H::open).onClose(&H::close);
	root.child("A").onOpen(&H::open).onClose(&H::close);
	auto bn = root.child("B").onOpen(&H::open); // no onClose: silence is fine
	bn.child("C").onOpen(&H::open).onClose(&H::close);
	const Schema schema = std::move(b).compile();

	runCase(schema, "<Root x='1'><A/><B><C y='2' z='3'/></B></Root>",
		{"open Root@0 x=1", "open A@1", "close A", "open B@1", "open C@2 y=2 z=3", "close C", "close Root"});
	// Same node may appear repeatedly
	runCase(schema, "<Root><A/><A/></Root>",
		{"open Root@0", "open A@1", "close A", "open A@1", "close A", "close Root"});
}

void test_collect_text() {
	Builder b;
	auto root = b.root("r");
	root.child("t").collectText().onClose(&H::text);
	root.child("u").collectText(false).onClose(&H::text); // untrimmed
	const Schema schema = std::move(b).compile();

	runCase(schema, "<r><t>A&amp;B</t></r>", {"text t 'A&B'"});
	runCase(schema, "<r><t>  hi &lt;there&gt; </t></r>", {"text t 'hi <there>'"});
	runCase(schema, "<r><t>a<![CDATA[<raw>&amp;]]>b&#65;</t></r>", {"text t 'a<raw>&amp;bA'"}); // CDATA verbatim, text decoded
	runCase(schema, "<r><t/></r>", {"text t ''"});
	runCase(schema, "<r><t></t></r>", {"text t ''"});
	runCase(schema, "<r><u> x </u></r>", {"text u ' x '"});
	// Malformed character reference in collected text fails the parse
	runCase(schema, "<r><t>&#xZZ;</t></r>", {}, false, "Invalid encoded content");
}

void test_nested_collect_text() {
	Builder b;
	auto p = b.root("p").collectText().onClose(&H::text);
	p.child("q").collectText().onClose(&H::text);
	const Schema schema = std::move(b).compile();

	// Parent text interleaved around a child that collects its own text
	runCase(schema, "<p> 1 <q>2</q> 3 </p>", {"text q '2'", "text p '1  3'"});
}

void test_unknown_children_skip() {
	Builder b; // default: UnknownChildren::Skip
	auto root = b.root("r").onOpen(&H::open).onClose(&H::close);
	root.child("a").onOpen(&H::open).onClose(&H::close);
	const Schema schema = std::move(b).compile();

	// The whole unknown subtree is skipped, including elements that would match elsewhere
	runCase(schema, "<r><zzz><a/><q><a/></q>text</zzz><a/></r>",
		{"open r@0", "open a@1", "close a", "close r"});
	// The root element always has to match
	runCase(schema, "<x/>", {}, false, "matches no schema root");
}

void test_unknown_children_error() {
	Builder b({.unknownChildren = SpeedyXml::UnknownChildren::Error});
	auto root = b.root("r").onOpen(&H::open);
	root.child("a").onOpen(&H::open);
	const Schema schema = std::move(b).compile();

	runCase(schema, "<r><a/></r>", {"open r@0", "open a@1"});
	runCase(schema, "<r><zzz/></r>", {"open r@0"}, false, "Unknown element <zzz> under <r>");
}

void test_unknown_children_overrides() {
	{ // Global Error, one node opts out
		Builder b({.unknownChildren = SpeedyXml::UnknownChildren::Error});
		auto root = b.root("r");
		root.child("lax").allowUnknownChildren().onClose(&H::close);
		const Schema schema = std::move(b).compile();
		runCase(schema, "<r><lax><zzz/></lax></r>", {"close lax"});
		runCase(schema, "<r><zzz/></r>", {}, false, "Unknown element");
	}
	{ // Global Skip, one node opts in
		Builder b;
		auto root = b.root("r").onClose(&H::close);
		root.child("strict").strictChildren();
		const Schema schema = std::move(b).compile();
		runCase(schema, "<r><zzz/></r>", {"close r"});
		runCase(schema, "<r><strict><zzz/></strict></r>", {}, false, "Unknown element <zzz> under <strict>");
	}
}

void test_multi_parent_and_recursion() {
	Builder b;
	auto root = b.root("r");
	auto a = root.child("a");
	auto bb = root.child("b");
	auto item = a.child("item").onOpen(&H::open).onClose(&H::close);
	item.child(item); // recursion: item under itself
	bb.child(item); // multi-parent: same item under a second parent
	const Schema schema = std::move(b).compile();

	runCase(schema, "<r><a><item><item/></item></a><b><item/></b></r>",
		{"open item@2", "open item@3", "close item", "close item", "open item@2", "close item"});
}

void test_multiple_roots() {
	Builder b;
	b.root("alpha").onOpen(&H::open);
	b.root("beta").onOpen(&H::open);
	const Schema schema = std::move(b).compile();

	runCase(schema, "<alpha/>", {"open alpha@0"});
	runCase(schema, "<beta/>", {"open beta@0"});
	runCase(schema, "<gamma/>", {}, false, "matches no schema root");
}

void test_stream_text() {
	Builder b;
	b.root("r").child("s").onText(&H::stream).onClose(&H::closeStream);
	const Schema schema = std::move(b).compile();

	// Chunks arrive entity-decoded; CDATA content verbatim (mode switches marked by the handler)
	runCase(schema, "<r><s>ab&amp;c<![CDATA[<x>]]>tail</s></r>",
		{"streamed s '[TX]ab&c[CD]<x>[TX]tail'"});
	// Entity at the very end of the text, and the longest decodable reference
	runCase(schema, "<r><s>x&amp;</s></r>", {"streamed s '[TX]x&'"});
	runCase(schema, "<r><s>&#x10FFFF;</s></r>", {"streamed s '[TX]\xF4\x8F\xBF\xBF'"});
	// Bare '&' and unknown entities pass through unchanged, like everywhere else
	runCase(schema, "<r><s>a&b</s></r>", {"streamed s '[TX]a&b'"});
	runCase(schema, "<r><s>A &auml; B</s></r>", {"streamed s '[TX]A &auml; B'"});
	// Malformed character reference fails the parse
	runCase(schema, "<r><s>&#xZZ;</s></r>", {}, false, "Invalid encoded content");
}

void test_stream_text_mixed_children() {
	Builder b;
	auto s = b.root("r").child("s").onText(&H::stream).onClose(&H::closeStream);
	s.child("c").onOpen(&H::open);
	const Schema schema = std::move(b).compile();

	// Text interleaved with a child element; entity right before the child tag
	runCase(schema, "<r><s>a&amp;<c/>b</s></r>", {"open c@2", "streamed s '[TX]a&b'"});
}

void test_skip_children() {
	{ // Static NodeFlags::SkipChildren
		Builder b;
		auto n = b.root("r").child("n").skipChildren().onOpen(&H::open).onClose(&H::close);
		n.child("c").onOpen(&H::open);
		const Schema schema = std::move(b).compile();
		runCase(schema, "<r><n><c/></n></r>", {"open n@1", "close n"});
	}
	{ // Dynamic, per occurrence via XmlNodeContext::skipChildren
		Builder b;
		auto m = b.root("r").child("m").onOpen(&H::openSkipMaybe).onClose(&H::close);
		m.child("k").onOpen(&H::open);
		const Schema schema = std::move(b).compile();
		runCase(schema, "<r><m skip='1'><k/></m><m><k/></m></r>",
			{"open m@1 skip=1", "close m", "open m@1", "open k@2", "close m"});
	}
}

void test_abort() {
	Builder b;
	auto root = b.root("r").onOpen(&H::open);
	root.child("x").onOpen(&H::openAbort);
	root.child("y").onOpen(&H::open);
	const Schema schema = std::move(b).compile();

	runCase(schema, "<r><x/><y/></r>", {"open r@0"}, false, "aborted by handler");
}

void test_mismatched_close() {
	Builder b;
	b.root("r").onOpen(&H::open).child("a").onOpen(&H::open);
	const Schema schema = std::move(b).compile();

	runCase(schema, "<r><a></b></r>", {"open r@0", "open a@1"}, false, "Mismatched closing tag");
}

void test_current_path() {
	Builder b;
	b.root("r").child("s").child("d").onOpen(&H::path);
	const Schema schema = std::move(b).compile();

	runCase(schema, "<r><s><d/></s></r>", {"path/r/s/d"});
}

void test_reset_and_shared_schema() {
	Builder b;
	auto root = b.root("r").onOpen(&H::open);
	root.child("t").collectText().onClose(&H::text);
	const Schema schema = std::move(b).compile();

	// One schema, two concurrent dispatchers
	H h1, h2;
	Disp d1(schema, h1), d2(schema, h2);
	SpeedyXml::XmlStreamParser p1(&d1), p2(&d2);
	d1.attach(&p1);
	d2.attach(&p2);
	const std::string doc1 = "<r><t>one</t></r>", doc2 = "<r><t>two</t></r>";
	ASSERT(p1.feedInput(doc1.data(), int(doc1.size())));
	ASSERT(p2.feedInput(doc2.data(), int(doc2.size())));
	ASSERT(p1.isValidEndOfDocument() && !d1.failed());
	ASSERT(p2.isValidEndOfDocument() && !d2.failed());
	ASSERT((h1.log == std::vector<std::string>{"open r@0", "text t 'one'"}));
	ASSERT((h2.log == std::vector<std::string>{"open r@0", "text t 'two'"}));

	// reset() clears dispatch state for the next document
	p1.reset();
	d1.reset();
	ASSERT(p1.feedInput(doc2.data(), int(doc2.size())));
	ASSERT(p1.isValidEndOfDocument() && !d1.failed());
	ASSERT((h1.log == std::vector<std::string>{"open r@0", "text t 'one'", "open r@0", "text t 'two'"}));
}

void test_schema_definition_errors() {
	{ // Duplicate child tag under one parent
		Builder b;
		auto root = b.root("r");
		root.child("a");
		bool didThrow = false;
		try { root.child("a"); } catch (const SpeedyXml::XmlSchemaDefError &) { didThrow = true; }
		ASSERT(didThrow);
	}
	{ // collectText and onText are mutually exclusive
		Builder b;
		b.root("r").child("t").collectText().onText(&H::stream);
		bool didThrow = false;
		try { std::move(b).compile(); } catch (const SpeedyXml::XmlSchemaDefError &) { didThrow = true; }
		ASSERT(didThrow);
	}
	{ // No root
		Builder b;
		bool didThrow = false;
		try { std::move(b).compile(); } catch (const SpeedyXml::XmlSchemaDefError &) { didThrow = true; }
		ASSERT(didThrow);
	}
	{ // StrictChildren and AllowUnknownChildren are mutually exclusive
		Builder b;
		b.root("r", SpeedyXml::NodeFlags::StrictChildren | SpeedyXml::NodeFlags::AllowUnknownChildren);
		bool didThrow = false;
		try { std::move(b).compile(); } catch (const SpeedyXml::XmlSchemaDefError &) { didThrow = true; }
		ASSERT(didThrow);
	}
}

int main(int, char**) {
	test("Basic Dispatch", test_basic_dispatch);
	test("Collect Text", test_collect_text);
	test("Nested Collect Text", test_nested_collect_text);
	test("Unknown Children: Skip", test_unknown_children_skip);
	test("Unknown Children: Error", test_unknown_children_error);
	test("Unknown Children: Per-Node Overrides", test_unknown_children_overrides);
	test("Multi-Parent and Recursion", test_multi_parent_and_recursion);
	test("Multiple Roots", test_multiple_roots);
	test("Streaming Text (onText)", test_stream_text);
	test("Streaming Text with Child Elements", test_stream_text_mixed_children);
	test("Skip Children (static + dynamic)", test_skip_children);
	test("Abort", test_abort);
	test("Mismatched Closing Tag", test_mismatched_close);
	test("Current Path", test_current_path);
	test("Reset and Shared Schema", test_reset_and_shared_schema);
	test("Schema Definition Errors", test_schema_definition_errors);

	if (failed_tests > 0) {
		std::cout << "\n" << failed_tests << " of " << total_tests << " tests failed.\n";
		return 1;
	}
	std::cout << "\nAll " << total_tests << " tests passed.\n";
	return 0;
}
