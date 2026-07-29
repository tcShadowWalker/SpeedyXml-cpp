#pragma once
// SpeedyXmlDispatcher - declarative document-schema layer on top of the SpeedyXml streaming parser.
// Copyright (c) 2025-2026 Jan-Philip Stecker. BSD-3-Clause license; see ./LICENSE
// SPDX-License-Identifier: BSD-3-Clause
//
 /*Concept
 -------
 You describe the expected element structure ONCE with XmlSchemaBuilder and compile it into an
 immutable XmlSchema: every node gets a tag name, up to three member-function callbacks on your
 handler class, and behaviour flags. A node may be placed under multiple parents and cycles are
 allowed - the structure is a general directed graph, which covers recursive documents. Several
 alternative document roots may be declared. The compiled schema is read-only: one instance can
 drive any number of parser instances concurrently.

 XmlDispatcher is a plain XmlParserInterface: plug it into an XmlStreamParser like any other
 handler. It tracks the nesting position within the schema and dispatches the schema's callbacks
 on your handler object. Callbacks only fire for elements that appear where the schema says they
 may appear; anything else is skipped as a whole subtree by cheap depth counting - no callbacks,
 no per-tag string compares inside.

 Text handling is opt-in per node, in one of two modes. collectText() - the normal case -
 accumulates the node's character data in a dispatcher-owned buffer, entity-decodes it and hands
 it to onClose as one string. onText instead streams the node's character data through to the
 handler chunk by chunk, entity-decoded but accumulating nothing - for huge text content. If the
 dispatcher is attached to the stream parser (see attach()), it switches text events off everywhere
 else - free speed.
*/

#include "SpeedyXml.h"
#include <cstdint>

namespace SpeedyXml {

template<class Handler> class XmlSchema;
template<class Handler> class XmlSchemaBuilder;
template<class Handler> class XmlDispatcher;
class XmlNodeContext;
namespace detail { class DispatcherCore; }

/// Thrown by XmlSchemaBuilder/compile for inconsistent node descriptions (duplicate tag under one parent, ...).
class XmlSchemaDefError : public std::logic_error {
public: using std::logic_error::logic_error;
};

/// What to do with a child element that appears where the schema describes no node for it.
enum class UnknownChildren : std::uint8_t {
	Skip, ///< silently skip the element including its whole subtree
	Error, ///< fail the parse: XmlDispatcher::failed() becomes true
};

/// Global options for a schema, passed to XmlSchemaBuilder. Per-node flags override where noted.
struct XmlSchemaOptions {
	/// Policy for undescribed children; per-node override via strictChildren()/allowUnknownChildren().
	UnknownChildren unknownChildren = UnknownChildren::Skip;
};

/// Per-node behaviour flags
enum class NodeFlags : std::uint8_t {
	None = 0,
	/// Accumulate this node's character data (decoded) and expose it via XmlNodeContext::text() in onClose.
	CollectText = 1U << 0,
	/// With CollectText: strip leading/trailing whitespace before handing the text to onClose.
	TrimText = 1U << 1,
	/// Undescribed children below this node are an error, overriding XmlSchemaOptions::unknownChildren.
	StrictChildren = 1U << 2,
	/// Undescribed children below this node are skipped, overriding XmlSchemaOptions::unknownChildren.
	AllowUnknownChildren = 1U << 3,
	/// Ignore the whole subtree below this node (own callbacks still fire). Handy to mute noisy branches.
	SkipChildren = 1U << 4,
};
constexpr NodeFlags operator| (NodeFlags a, NodeFlags b) {
	return NodeFlags(std::uint8_t(a) | std::uint8_t(b));
}
constexpr bool hasFlag (NodeFlags set, NodeFlags f) {
	return std::uint8_t(set) & std::uint8_t(f);
}

/// Called on the element's opening tag (attributes available) resp. closing tag (collected text available).
template<class Handler> using NodeCallback = void (Handler::*)(XmlNodeContext &);
/// Streaming alternative to collectText for huge text content. Chunks arrive entity-decoded; chunk boundaries
/// are arbitrary except that they never split an entity. CDATA content (insideCData == true) is verbatim by definition.
template<class Handler> using NodeTextStreamCallback = void (Handler::*)(XmlNodeContext &, std::string_view chunk, bool insideCData);

/**
 * @brief Everything a callback may want to know about the element it is being called for.
 * Also queryable between callbacks via XmlDispatcher::current().
 * Deliberately non-template: handler headers can take XmlNodeContext& with only a forward declaration.
 * @note Lifetime of all views ends with the callback (same contract as the stream parser).
 */
class XmlNodeContext {
public:
	std::string_view tagName() const { return tag; }
	int depth() const { return nDepth; } ///< nesting depth within the schema, root == 0.

	/// Attribute list of the opening tag, already xml-decoded. Only populated during onOpen.
	std::span<const XmlAttribute> attributes() const { return attribs; }

	/// Character data of this node, accumulated across chunks in a dispatcher-owned buffer and entity-decoded.
	/// Only populated during onClose and only for collectText() nodes; the view dies with the callback.
	std::string_view text() const { return textData; }

	/// Callable from onOpen: skip everything below this element for this occurrence only (dynamic NodeFlags::SkipChildren).
	void skipChildren() { skipReq = true; }
	/// Stop dispatching: all further events are ignored, XmlDispatcher::failed() becomes true with @p reason.
	void abort (std::string_view reason);

	/// The stream parser given to XmlDispatcher::attach, or nullptr (e.g. for byte positions in error messages).
	XmlStreamParser *streamParser() const { return attachedParser; }

private:
	friend class detail::DispatcherCore;
	XmlNodeContext() = default;

	detail::DispatcherCore *disp = nullptr;
	XmlStreamParser *attachedParser = nullptr;
	std::string_view tag;
	std::string_view textData;
	std::span<const XmlAttribute> attribs;
	int nDepth = -1;
	bool skipReq = false;
};

namespace detail {

struct SchemaNodeCore {
	std::uint32_t tagOff, tagLen;
	std::uint32_t childBegin, childEnd; // range in SchemaCore::children, sorted by child tag
	UnknownChildren unknownChildren; // resolved per-node policy: global option + flag overrides
	bool collectText, trimText, hasTextCb, skipChildren;
};

/// Handler-independent part of a compiled schema: the node graph as flat index-based tables.
struct SchemaCore {
	std::string names; // all tag names, concatenated
	std::vector<SchemaNodeCore> nodes; // [0] is the virtual super-root; its children are the document roots
	std::vector<std::uint32_t> children;

	std::string_view tagOf (std::uint32_t node) const {
		return {names.data() + nodes[node].tagOff, nodes[node].tagLen};
	}
	/// Binary search among @p parent's children. @return node index, or -1 if there is no such child.
	std::int32_t findChild (std::uint32_t parent, std::string_view tag) const;
};

/// Builder-side node view; input to compileSchemaCore, which holds the Handler-independent compile logic.
struct BuildNode {
	std::string_view tag;
	NodeFlags flags;
	bool hasTextCb;
	std::span<const std::uint32_t> children;
};
SchemaCore compileSchemaCore (std::span<const BuildNode> nodes, const XmlSchemaOptions &options);

template<class Handler>
struct NodeCallbacks {
	NodeCallback<Handler> open = nullptr;
	NodeCallback<Handler> close = nullptr;
	NodeTextStreamCallback<Handler> text = nullptr;
};

/// Handler-independent dispatch state machine; XmlDispatcher wraps it and adds the callback invocation.
class DispatcherCore {
public:
	explicit DispatcherCore (const SchemaCore *schema);
	void attach (XmlStreamParser *parser);
	void reset();
	const char *error() const { return failedFlag ? errMsg.c_str() : nullptr; }
	void fail (std::string_view reason);

	/// @return node to fire onOpen for (frame pushed, ctx populated), or 0 when skipped/unmatched/failed.
	std::uint32_t beginOpen (std::string_view tag, std::span<const XmlAttribute> attribs);
	void endOpen(); ///< must follow a non-zero beginOpen, after the callback ran
	/// @return node to fire onClose for (ctx text populated), or 0. A non-zero return requires endClose after the callback.
	std::uint32_t beginClose (std::string_view tag);
	void endClose();
	/// Accumulates decoded text for collectText nodes. For onText nodes rewrites @p data to the decoded
	/// chunk and returns the node whose streaming callback shall fire; 0 otherwise.
	std::uint32_t onRawText (std::string_view &data, bool insideCData);

	XmlNodeContext ctx;
	std::vector<std::string_view> path; // tags of the open schema nodes, root first; views into schema->names
	bool failedFlag = false;

private:
	struct Frame {
		std::uint32_t nodeIdx;
		std::uint32_t textStart; // collectedText size when this node opened
		bool skipChildren;
	};

	void syncCtx();
	void gateTextEvents();
	void finalizeText (const Frame &f);

	const SchemaCore *schema;
	XmlStreamParser *attached = nullptr;
	std::uint32_t skipDepth = 0; // > 0: we are this deep inside a skipped subtree
	std::vector<Frame> stack;
	std::string collectedText; // stacked, already decoded text of the open collectText nodes
	std::string streamBuf; // decode scratch for one onText chunk
	std::string errMsg;
};

}

/**
 * @brief Handle to a node under construction; returned by XmlSchemaBuilder::root and child().
 * Copyable value type, only valid while its builder lives. All callbacks are optional.
 */
template<class Handler>
class XmlSchemaNode {
public:
	/// Add a new child element under this node. @throws XmlSchemaDefError if @p tag already exists under this node.
	XmlSchemaNode child (std::string_view tag);

	/**
	 * @brief Place an existing node (with its callbacks and children) under this node as well.
	 * This is how a node gets multiple parents. Cycles are allowed and describe recursive documents;
	 * a node may even be placed under itself. @return @p existing, for chaining.
	 * @throws XmlSchemaDefError if a child with the same tag already exists under this node.
	 */
	XmlSchemaNode child (XmlSchemaNode existing);

	XmlSchemaNode &onOpen (NodeCallback<Handler> fn);
	XmlSchemaNode &onClose (NodeCallback<Handler> fn);
	/// Streaming text mode: forward decoded chunks as they arrive, accumulate nothing.
	/// Mutually exclusive with collectText; compile() throws if a node has both.
	XmlSchemaNode &onText (NodeTextStreamCallback<Handler> fn);
	/// Accumulating text mode: decode into a dispatcher-owned buffer, delivered via XmlNodeContext::text() in onClose.
	XmlSchemaNode &collectText (bool trim = true);
	XmlSchemaNode &strictChildren(); ///< NodeFlags::StrictChildren
	XmlSchemaNode &allowUnknownChildren(); ///< NodeFlags::AllowUnknownChildren
	XmlSchemaNode &skipChildren(); ///< NodeFlags::SkipChildren

private:
	friend class XmlSchemaBuilder<Handler>;
	XmlSchemaNode (XmlSchemaBuilder<Handler> *b, std::uint32_t idx) : builder(b), nodeIndex(idx) {}

	XmlSchemaBuilder<Handler> *builder;
	std::uint32_t nodeIndex;
};

/// Incremental construction of an XmlSchema; nesting is structural via XmlSchemaNode::child.
template<class Handler>
class XmlSchemaBuilder {
public:
	explicit XmlSchemaBuilder (XmlSchemaOptions options = {}) : options(options) {
		nodes.emplace_back(); // node 0: the virtual super-root; its children are the document roots
	}
	XmlSchemaBuilder(const XmlSchemaBuilder &) = delete;
	XmlSchemaBuilder &operator= (const XmlSchemaBuilder &) = delete;

	/// Define a document root element. May be called multiple times to permit alternative roots;
	/// the document's actual root element must then match one of them.
	XmlSchemaNode<Handler> root (std::string_view tag, NodeFlags flags = NodeFlags::None) {
		XmlSchemaNode<Handler> n = addNode(0, tag);
		nodes[n.nodeIndex].flags = flags;
		return n;
	}

	/// Validate and freeze into an immutable schema. The builder is spent afterwards.
	/// @throws XmlSchemaDefError if no root was defined or a node has both collectText and onText.
	XmlSchema<Handler> compile() &&;

private:
	friend class XmlSchemaNode<Handler>;

	struct BNode {
		std::string tag;
		NodeFlags flags = NodeFlags::None;
		detail::NodeCallbacks<Handler> callbacks;
		std::vector<std::uint32_t> children; // insertion order; compile sorts a flat copy by tag
	};

	XmlSchemaNode<Handler> addNode (std::uint32_t parent, std::string_view tag) {
		checkNewChild(parent, tag);
		nodes.push_back(BNode{std::string(tag)});
		nodes[parent].children.push_back(std::uint32_t(nodes.size() - 1));
		return XmlSchemaNode<Handler>(this, std::uint32_t(nodes.size() - 1));
	}
	void linkChild (std::uint32_t parent, std::uint32_t child) {
		checkNewChild(parent, nodes[child].tag);
		nodes[parent].children.push_back(child);
	}
	void checkNewChild (std::uint32_t parent, std::string_view tag) {
		for (const std::uint32_t c : nodes[parent].children)
			if (nodes[c].tag == tag)
				throw XmlSchemaDefError("Duplicate child <" + std::string(tag) + "> under <" + nodes[parent].tag + ">");
	}
	void addFlags (std::uint32_t node, NodeFlags f) { nodes[node].flags = nodes[node].flags | f; }
	detail::NodeCallbacks<Handler> &callbacksOf (std::uint32_t node) { return nodes[node].callbacks; }

	std::vector<BNode> nodes;
	XmlSchemaOptions options;
};

template<class Handler>
inline XmlSchemaNode<Handler> XmlSchemaNode<Handler>::child (std::string_view tag) {
	return builder->addNode(nodeIndex, tag);
}
template<class Handler>
inline XmlSchemaNode<Handler> XmlSchemaNode<Handler>::child (XmlSchemaNode existing) {
	builder->linkChild(nodeIndex, existing.nodeIndex);
	return existing;
}
template<class Handler>
inline XmlSchemaNode<Handler> &XmlSchemaNode<Handler>::onOpen (NodeCallback<Handler> fn) {
	builder->callbacksOf(nodeIndex).open = fn;
	return *this;
}
template<class Handler>
inline XmlSchemaNode<Handler> &XmlSchemaNode<Handler>::onClose (NodeCallback<Handler> fn) {
	builder->callbacksOf(nodeIndex).close = fn;
	return *this;
}
template<class Handler>
inline XmlSchemaNode<Handler> &XmlSchemaNode<Handler>::onText (NodeTextStreamCallback<Handler> fn) {
	builder->callbacksOf(nodeIndex).text = fn;
	return *this;
}
template<class Handler>
inline XmlSchemaNode<Handler> &XmlSchemaNode<Handler>::collectText (bool trim) {
	builder->addFlags(nodeIndex, trim ? NodeFlags::CollectText | NodeFlags::TrimText : NodeFlags::CollectText);
	return *this;
}
template<class Handler>
inline XmlSchemaNode<Handler> &XmlSchemaNode<Handler>::strictChildren() {
	builder->addFlags(nodeIndex, NodeFlags::StrictChildren);
	return *this;
}
template<class Handler>
inline XmlSchemaNode<Handler> &XmlSchemaNode<Handler>::allowUnknownChildren() {
	builder->addFlags(nodeIndex, NodeFlags::AllowUnknownChildren);
	return *this;
}
template<class Handler>
inline XmlSchemaNode<Handler> &XmlSchemaNode<Handler>::skipChildren() {
	builder->addFlags(nodeIndex, NodeFlags::SkipChildren);
	return *this;
}

/**
 * @brief Immutable description of the expected element structure; created by XmlSchemaBuilder::compile.
 * Shareable by any number of dispatchers on any number of threads.
 *
 * The same tag name may appear under different parents with different callbacks, and the same node
 * may sit under several parents; identity of a node is where it was created in the builder.
 * Shared nodes are stored once and referenced by index. Children of each node are stored sorted by
 * tag name, so the dispatcher's per-tag lookup is a binary search over a small range.
 */
template<class Handler>
class XmlSchema {
public:
	XmlSchema(XmlSchema &&) noexcept = default;
	XmlSchema(const XmlSchema &) = delete;
	XmlSchema &operator= (const XmlSchema &) = delete;

private:
	friend class XmlSchemaBuilder<Handler>;
	friend class XmlDispatcher<Handler>;
	XmlSchema (detail::SchemaCore &&core, std::vector<detail::NodeCallbacks<Handler>> &&callbacks)
		: core(std::move(core)), callbacks(std::move(callbacks)) {}

	detail::SchemaCore core;
	std::vector<detail::NodeCallbacks<Handler>> callbacks;
};

template<class Handler>
XmlSchema<Handler> XmlSchemaBuilder<Handler>::compile() && {
	std::vector<detail::BuildNode> build;
	build.reserve(nodes.size());
	std::vector<detail::NodeCallbacks<Handler>> callbacks;
	callbacks.reserve(nodes.size());
	for (const BNode &n : nodes) {
		build.push_back(detail::BuildNode{n.tag, n.flags, n.callbacks.text != nullptr, n.children});
		callbacks.push_back(n.callbacks);
	}
	return XmlSchema<Handler>(detail::compileSchemaCore(build, options), std::move(callbacks));
}

/**
 * @brief XmlParserInterface implementation that routes events through an XmlSchema onto a handler object.
 * Plug it into an XmlStreamParser (or anything else speaking XmlParserInterface).
 *
 * Behaviour:
 *  - The document's root element must match one of the schema's roots, otherwise failed() becomes true.
 *  - An element that is no schema-child of the current node is skipped including its whole subtree,
 *    or fails the parse - per XmlSchemaOptions::unknownChildren and the per-node overrides.
 *    Nothing fires inside skipped subtrees.
 *  - A closing tag not matching the innermost open schema node fails the parse. Inside skipped
 *    subtrees only open/close counting is done; enable the stream parser's nesting validation
 *    for full protection against malformed documents.
 *  - After an unknown-child violation or XmlNodeContext::abort, all further events are ignored;
 *    poll failed() after (or during) feeding.
 *  - When attach()ed to the stream parser, text events are toggled per element, so only
 *    collectText/onText nodes cost anything.
 */
template<class Handler>
class XmlDispatcher final : public XmlParserInterface {
public:
	/// @param schema and @param handler must outlive the dispatcher.
	XmlDispatcher (const XmlSchema<Handler> &schema, Handler &handler)
		: core(&schema.core), callbacks(schema.callbacks.data()), handler(&handler) {}
	XmlDispatcher(const XmlDispatcher &) = delete;
	XmlDispatcher &operator= (const XmlDispatcher &) = delete;

	/// Optional: tell the dispatcher which stream parser feeds it. Enables the text-event gating
	/// optimization and XmlNodeContext::streamParser. Purely an optimization hook - never required.
	void attach (XmlStreamParser *parser) { core.attach(parser); }

	/// True after a schema violation (unknown child, wrong root, mismatched close) or XmlNodeContext::abort.
	bool failed() const { return core.failedFlag; }
	const char *getError() const { return core.error(); }

	/// Reset dispatch state for the next document; schema, handler and attachment stay.
	void reset() { core.reset(); }

	/// Context of the innermost open schema node ("where are we"). Empty tagName / depth -1 before the root opens.
	const XmlNodeContext &current() const { return core.ctx; }
	/// Tag names of all open schema nodes from root to current - the current path in the document.
	std::span<const std::string_view> currentPath() const { return core.path; }

	// XmlParserInterface
	void openTag (std::string_view tagName, std::span<const XmlAttribute> attribs) override {
		if (const std::uint32_t n = core.beginOpen(tagName, attribs)) {
			if (const auto fn = callbacks[n].open)
				(handler->*fn)(core.ctx);
			core.endOpen();
		}
	}
	void closeTag (std::string_view tagName) override {
		if (const std::uint32_t n = core.beginClose(tagName)) {
			if (const auto fn = callbacks[n].close)
				(handler->*fn)(core.ctx);
			core.endClose();
		}
	}
	void rawTextData (std::string_view data, bool insideCData) override {
		if (const std::uint32_t n = core.onRawText(data, insideCData))
			(handler->*(callbacks[n].text))(core.ctx, data, insideCData);
	}

private:
	detail::DispatcherCore core;
	const detail::NodeCallbacks<Handler> *callbacks;
	Handler *handler;
};

}
