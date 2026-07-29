// SpeedyXmlDispatcher - declarative document-schema layer on top of the SpeedyXml streaming parser.
// Copyright (c) 2025-2026 Jan-Philip Stecker. BSD-3-Clause license; see ./LICENSE
// SPDX-License-Identifier: BSD-3-Clause

#include "SpeedyXml/SpeedyXmlDispatcher.h"
#include <algorithm>

namespace SpeedyXml {

static inline bool _isSpace (char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

void XmlNodeContext::abort (std::string_view reason) {
	disp->fail(reason);
}

namespace detail {

std::int32_t SchemaCore::findChild (std::uint32_t parent, std::string_view tag) const
{
	const std::uint32_t *lo = children.data() + nodes[parent].childBegin;
	const std::uint32_t *hi = children.data() + nodes[parent].childEnd;
	while (lo < hi) {
		const std::uint32_t *mid = lo + (hi - lo) / 2;
		const int c = tagOf(*mid).compare(tag);
		if (c == 0)
			return std::int32_t(*mid);
		if (c < 0)
			lo = mid + 1;
		else
			hi = mid;
	}
	return -1;
}

SchemaCore compileSchemaCore (std::span<const BuildNode> in, const XmlSchemaOptions &options)
{
	if (in[0].children.empty())
		throw XmlSchemaDefError("Schema has no root node");
	SchemaCore core;
	core.nodes.resize(in.size());
	std::size_t nChildren = 0, nameBytes = 0;
	for (const BuildNode &b : in) {
		nChildren += b.children.size();
		nameBytes += b.tag.size();
	}
	core.children.reserve(nChildren);
	core.names.reserve(nameBytes);

	for (std::size_t i = 0; i < in.size(); ++i) {
		const BuildNode &b = in[i];
		SchemaNodeCore &n = core.nodes[i];
		const bool strict = hasFlag(b.flags, NodeFlags::StrictChildren);
		const bool lax = hasFlag(b.flags, NodeFlags::AllowUnknownChildren);
		if (strict && lax)
			throw XmlSchemaDefError("Node <" + std::string(b.tag) + ">: StrictChildren and AllowUnknownChildren are mutually exclusive");
		n.collectText = hasFlag(b.flags, NodeFlags::CollectText);
		n.trimText = hasFlag(b.flags, NodeFlags::TrimText);
		n.hasTextCb = b.hasTextCb;
		if (n.collectText && n.hasTextCb)
			throw XmlSchemaDefError("Node <" + std::string(b.tag) + ">: collectText and onText are mutually exclusive");
		n.skipChildren = hasFlag(b.flags, NodeFlags::SkipChildren);
		if (i == 0) // Virtual super-root: a document root matching no declared root always fails the parse.
			n.unknownChildren = UnknownChildren::Error;
		else
			n.unknownChildren = strict ? UnknownChildren::Error : lax ? UnknownChildren::Skip : options.unknownChildren;
		n.tagOff = std::uint32_t(core.names.size());
		n.tagLen = std::uint32_t(b.tag.size());
		core.names.append(b.tag);
	}
	for (std::size_t i = 0; i < in.size(); ++i) { // Second pass: all tag names exist now, children can sort by them.
		SchemaNodeCore &n = core.nodes[i];
		n.childBegin = std::uint32_t(core.children.size());
		core.children.insert(core.children.end(), in[i].children.begin(), in[i].children.end());
		n.childEnd = std::uint32_t(core.children.size());
		std::sort(core.children.begin() + n.childBegin, core.children.begin() + n.childEnd,
			[&core](std::uint32_t a, std::uint32_t b) { return core.tagOf(a) < core.tagOf(b); });
	}
	return core;
}

DispatcherCore::DispatcherCore (const SchemaCore *schema) : schema(schema)
{
	ctx.disp = this;
	stack.reserve(32);
	path.reserve(32);
	reset();
}

void DispatcherCore::attach (XmlStreamParser *parser)
{
	attached = parser;
	ctx.attachedParser = parser;
	gateTextEvents();
}

void DispatcherCore::reset()
{
	stack.clear();
	stack.push_back(Frame{0, 0, false});
	path.clear();
	collectedText.clear();
	streamBuf.clear();
	errMsg.clear();
	skipDepth = 0;
	failedFlag = false;
	syncCtx();
	gateTextEvents();
}

void DispatcherCore::fail (std::string_view reason)
{
	failedFlag = true;
	errMsg.assign(reason);
	gateTextEvents();
}

void DispatcherCore::syncCtx() // Point ctx at the innermost open node; between callbacks this backs current().
{
	ctx.tag = schema->tagOf(stack.back().nodeIdx);
	ctx.nDepth = int(stack.size()) - 2; // -1 while only the super-root is open
	ctx.textData = {};
	ctx.attribs = {};
	ctx.skipReq = false;
}

void DispatcherCore::gateTextEvents()
{
	if (!attached)
		return;
	bool want = false;
	if (!failedFlag && skipDepth == 0) {
		const SchemaNodeCore &n = schema->nodes[stack.back().nodeIdx];
		want = n.collectText || n.hasTextCb;
	}
	attached->setEnableTextEvent(want);
}

std::uint32_t DispatcherCore::beginOpen (std::string_view tag, std::span<const XmlAttribute> attribs)
{
	if (failedFlag)
		return 0;
	if (skipDepth) {
		++skipDepth;
		return 0;
	}
	const Frame &top = stack.back();
	if (top.skipChildren) {
		skipDepth = 1;
		gateTextEvents();
		return 0;
	}
	const std::int32_t child = schema->findChild(top.nodeIdx, tag);
	if (child < 0) {
		if (schema->nodes[top.nodeIdx].unknownChildren == UnknownChildren::Error) {
			fail(stack.size() == 1 ? "Root element <" + std::string(tag) + "> matches no schema root"
				: "Unknown element <" + std::string(tag) + "> under <" + std::string(schema->tagOf(top.nodeIdx)) + ">");
		} else {
			skipDepth = 1;
			gateTextEvents();
		}
		return 0;
	}
	stack.push_back(Frame{std::uint32_t(child), std::uint32_t(collectedText.size()), schema->nodes[child].skipChildren});
	path.push_back(schema->tagOf(std::uint32_t(child)));
	syncCtx();
	ctx.attribs = attribs;
	gateTextEvents();
	return std::uint32_t(child);
}

void DispatcherCore::endOpen()
{
	ctx.attribs = {};
	if (ctx.skipReq) {
		ctx.skipReq = false;
		stack.back().skipChildren = true;
	}
}

std::uint32_t DispatcherCore::beginClose (std::string_view tag)
{
	if (failedFlag)
		return 0;
	if (skipDepth) {
		if (--skipDepth == 0)
			gateTextEvents();
		return 0;
	}
	if (stack.size() <= 1) {
		fail("Unbalanced closing tag </" + std::string(tag) + ">");
		return 0;
	}
	const Frame &f = stack.back();
	if (schema->tagOf(f.nodeIdx) != tag) { // Inherent nesting check for schema nodes; skipped subtrees rely on counting.
		fail("Mismatched closing tag </" + std::string(tag) + ">, expected </" + std::string(schema->tagOf(f.nodeIdx)) + ">");
		return 0;
	}
	syncCtx(); // Children in between pointed ctx elsewhere.
	if (schema->nodes[f.nodeIdx].collectText)
		finalizeText(f);
	return f.nodeIdx;
}

void DispatcherCore::endClose()
{
	const Frame &f = stack.back();
	collectedText.resize(f.textStart);
	stack.pop_back();
	path.pop_back();
	syncCtx();
	gateTextEvents();
}

// The stream parser guarantees that a chunk never ends inside a decodable reference, so each chunk
// decodes independently - straight into collectedText for collectText nodes, or via streamBuf for onText.
std::uint32_t DispatcherCore::onRawText (std::string_view &data, bool insideCData)
{
	if (failedFlag || skipDepth)
		return 0;
	const Frame &f = stack.back();
	const SchemaNodeCore &n = schema->nodes[f.nodeIdx];
	if (n.collectText) {
		if (insideCData)
			collectedText.append(data);
		else {
			const auto v = XmlStreamParser::decodeXmlChars(data, &collectedText);
			if (!v)
				fail("Bad text content: Invalid encoded content in <" + std::string(schema->tagOf(f.nodeIdx)) + ">");
			else if (v->data() == data.data()) // Nothing needed decoding: decodeXmlChars returned the input without appending.
				collectedText.append(data);
		}
		return 0;
	}
	if (!n.hasTextCb)
		return 0;
	if (!insideCData) { // CDATA content is verbatim by definition; everything else is decoded before delivery.
		streamBuf.clear();
		const auto v = XmlStreamParser::decodeXmlChars(data, &streamBuf);
		if (!v) {
			fail("Bad text content: Invalid encoded content in <" + std::string(schema->tagOf(f.nodeIdx)) + ">");
			return 0;
		}
		data = *v;
	}
	return f.nodeIdx;
}

void DispatcherCore::finalizeText (const Frame &f)
{
	std::string_view out(collectedText.data() + f.textStart, collectedText.size() - f.textStart);
	if (schema->nodes[f.nodeIdx].trimText) {
		while (!out.empty() && _isSpace(out.front()))
			out.remove_prefix(1);
		while (!out.empty() && _isSpace(out.back()))
			out.remove_suffix(1);
	}
	ctx.textData = out;
}

}
}
