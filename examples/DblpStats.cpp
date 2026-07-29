// Example for the SpeedyXmlDispatcher layer: statistics over a dblp.xml bibliography.
// SPDX-License-Identifier: BSD-3-Clause
//
// dblp (https://dblp.org) is one of the public benchmark documents; fetch it with
//   tools/public_bench.sh dblp        -> bench_data/dblp.xml
// and run   dblp_stats bench_data/dblp.xml    - or run without arguments to parse a small embedded sample.
//
// The schema showcases the layer's features on a real format:
//  - multi-parent nodes: every publication kind (article, inproceedings, book, phdthesis) shares the
//    SAME author/title/year field nodes - declared once, placed under each parent
//  - collectText: field text is accumulated and entity-decoded, delivered in one piece to onClose
//  - attributes in onOpen (the record's dblp key)
//  - schema-driven filtering: everything not described (ee, url, pages, cite, ...) is skipped for free
//
// Note on real dblp.xml: it declares ISO entities like &auml; in its DTD. SpeedyXml does not read DTDs
// and passes unknown named entities through unchanged; numeric references (&#228;) are decoded.

#include "SpeedyXml/SpeedyXmlDispatcher.h"
#include <charconv>
#include <fstream>
#include <iostream>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <algorithm>

using SpeedyXml::XmlNodeContext;

class DblpStats {
public:
	void beginRecord (XmlNodeContext &ctx) {
		++records;
		auto it = perKind.find(ctx.tagName());
		if (it == perKind.end())
			it = perKind.emplace(std::string(ctx.tagName()), 0).first;
		++it->second;
		authorsThisRecord = 0;
		currentKey.clear();
		for (const auto &a : ctx.attributes())
			if (a.key == "key")
				currentKey = a.value;
	}
	void endRecord (XmlNodeContext &) {
		if (authorsThisRecord > maxCoauthors) {
			maxCoauthors = authorsThisRecord;
			maxCoauthorsKey = currentKey;
		}
	}
	void onAuthor (XmlNodeContext &ctx) {
		++pubsPerAuthor[std::string(ctx.text())];
		++authorsThisRecord;
	}
	void onTitle (XmlNodeContext &ctx) {
		if (ctx.text().size() > longestTitle.size())
			longestTitle = ctx.text();
	}
	void onYear (XmlNodeContext &ctx) {
		int y = 0;
		const auto r = std::from_chars(ctx.text().begin(), ctx.text().end(), y);
		if (r.ec != std::errc() || y == 0)
			return;
		minYear = std::min(minYear, y);
		maxYear = std::max(maxYear, y);
	}
	void onVenue (XmlNodeContext &ctx) {
		venues.emplace(ctx.text());
	}

	void report (std::ostream &os) const {
		os << records << " records";
		for (const auto &[kind, n] : perKind)
			os << "\n  " << kind << ": " << n;
		os << "\nyears: " << minYear << " - " << maxYear;
		os << "\ndistinct venues: " << venues.size();
		os << "\nmost coauthors on one record: " << maxCoauthors << " (" << maxCoauthorsKey << ")";
		os << "\nlongest title (" << longestTitle.size() << " chars): " << longestTitle;

		std::vector<std::pair<std::string_view, long>> top(pubsPerAuthor.begin(), pubsPerAuthor.end());
		const std::size_t n = std::min<std::size_t>(5, top.size());
		std::partial_sort(top.begin(), top.begin() + n, top.end(), [](auto &a, auto &b) { return a.second > b.second; });
		os << "\n" << pubsPerAuthor.size() << " distinct authors, top " << n << ":";
		for (std::size_t i = 0; i < n; ++i)
			os << "\n  " << top[i].second << "  " << top[i].first;
		os << "\n";
	}

private:
	long records = 0;
	std::map<std::string, long, std::less<>> perKind;
	std::unordered_map<std::string, long> pubsPerAuthor;
	std::unordered_set<std::string> venues;
	std::string currentKey, maxCoauthorsKey, longestTitle;
	int authorsThisRecord = 0, maxCoauthors = 0;
	int minYear = 9999, maxYear = 0;
};

static SpeedyXml::XmlSchema<DblpStats> buildSchema()
{
	SpeedyXml::XmlSchemaBuilder<DblpStats> b;
	auto root = b.root("dblp");

	// Declare the field nodes once, under the first publication kind ...
	auto article = root.child("article").onOpen(&DblpStats::beginRecord).onClose(&DblpStats::endRecord);
	auto author = article.child("author").collectText().onClose(&DblpStats::onAuthor);
	auto title = article.child("title").collectText().onClose(&DblpStats::onTitle);
	auto year = article.child("year").collectText().onClose(&DblpStats::onYear);
	article.child("journal").collectText().onClose(&DblpStats::onVenue);

	// ... and place the same nodes under every other kind (multi-parent).
	auto inproc = root.child("inproceedings").onOpen(&DblpStats::beginRecord).onClose(&DblpStats::endRecord);
	auto book = root.child("book").onOpen(&DblpStats::beginRecord).onClose(&DblpStats::endRecord);
	auto phd = root.child("phdthesis").onOpen(&DblpStats::beginRecord).onClose(&DblpStats::endRecord);
	for (auto kind : {inproc, book, phd}) {
		kind.child(author);
		kind.child(title);
		kind.child(year);
	}
	inproc.child("booktitle").collectText().onClose(&DblpStats::onVenue); // same callback, different node than journal

	return std::move(b).compile();
}

static const char sampleXml[] = R"(<?xml version="1.0" encoding="UTF-8"?>
<dblp>
 <article mdate="2002-01-03" key="journals/ibmrd/Codd71" publtype="informal">
  <author>E. F. Codd</author>
  <title>Further Normalization of the Data Base Relational Model.</title>
  <journal>IBM Research Report, San Jose, California</journal>
  <year>1971</year>
  <ee>db/labs/ibm/RJ909.html</ee>
 </article>
 <inproceedings key="conf/vldb/Gray81">
  <author>Jim Gray</author>
  <title>The Transaction Concept: Virtues &amp; Limitations</title>
  <booktitle>VLDB</booktitle>
  <year>1981</year>
  <pages>144-154</pages>
 </inproceedings>
 <inproceedings key="conf/sosp/GrayL77">
  <author>Jim Gray</author>
  <author>Butler W. Lampson</author>
  <title>Notes on Data Base Operating Systems (r&#233;sum&#233;)</title>
  <booktitle>SOSP</booktitle>
  <year>1977</year>
 </inproceedings>
 <book key="books/aw/Knuth73">
  <author>Donald E. Knuth</author>
  <title>The Art of Computer Programming, Volume III: Sorting and Searching</title>
  <year>1973</year>
 </book>
 <phdthesis key="phd/Gray69">
  <author>Jim Gray</author>
  <title>Precedence Parsers, Pushdown Automata and Context Free Grammars</title>
  <year>1969</year>
 </phdthesis>
</dblp>
)";

int main (int argc, char **argv)
{
	static const SpeedyXml::XmlSchema schema = buildSchema(); // build once; shareable by many dispatchers

	DblpStats stats;
	SpeedyXml::XmlDispatcher dispatcher(schema, stats);
	SpeedyXml::XmlStreamParser parser(&dispatcher);
	dispatcher.attach(&parser); // text events only fire inside the collectText fields

	bool ok;
	if (argc > 1) {
		std::ifstream file(argv[1], std::ios::binary);
		if (!file) {
			std::cerr << "cannot open " << argv[1] << "\n";
			return 1;
		}
		ok = parser.readStream(file);
	} else {
		std::cout << "(no file given - parsing the embedded sample; a real one: tools/public_bench.sh dblp)\n";
		ok = parser.feedInput(sampleXml, sizeof(sampleXml) - 1) && parser.isValidEndOfDocument();
	}

	if (!ok || dispatcher.failed()) {
		const char *err = dispatcher.failed() ? dispatcher.getError() : parser.getError();
		std::cerr << "parse failed at byte " << parser.getCurrentBytePosition() << ": " << (err ? err : "invalid document") << "\n";
		return 1;
	}
	stats.report(std::cout);
	return 0;
}
