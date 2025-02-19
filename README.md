= SpeedyXml =

Ultra-fast streaming Xml-parser.
Does not keep data in-memory, SAX-like model.

Features:
- Extremely fast; 3 times faster than the next-fastest parser (pugixml), 10 times faster than the next-fastest streaming parser (expat)
- Simple, Sax-like Push model
- Does not keep data in-memory
- Mostly zero-copy. Some bytes are copied when xml-tags span across input-buffer boundaries.
- Very little dynamic memory allocation; memory consumption is constant.
- Resolves character references (like &#xa9; or &amp;)
- Support for CDATA sections (<![CDATA[ ... ]]>)

That should be enough to handle the vast majority of xml-files out there.
However, SpeedyXml does not support some rarely-used features of xml.

Limitations:
- Only supports UTF-8 encoded files
- No support for documents using multiple xml-namespaces
- No support for xml entity-references (<!ENTITY )
- Not a validating parser: It will not detect all invalid xml documents as being invalid. Some validation can be optionally enabled.
- No Xml processing instructions (like XSLT)
