#!/bin/sh -e
# Build and run the libFuzzer harness (requires clang). Usage: tools/fuzz.sh [seconds] [extra libFuzzer args...]
# Self-contained: seed corpus and XML dictionary are embedded below and written to fuzz_work/ (gitignored).
# Seed layout: byte 0 = harness config (bit0 validation, bit1 no text events), byte 1 = chunking rng seed.

SECS="${1:-60}"
[ $# -gt 0 ] && shift

CXX="${CXX:-clang++}"
DIR="fuzz_work"
mkdir -p "$DIR/corpus" "$DIR/seeds"

printf '\003@<?xml version="1.0"?><r a="x>y" b="&amp;&#x1F600;"><!-- c -->t<![CDATA[a]]>b]]><c/></r >' > "$DIR/seeds/s1"
printf '\000\007<!DOCTYPE note>\n<r xmlns:h="urn:x"><h:a k='"'"'v'"'"'/>AT&amp;T &auml;</r>\n' > "$DIR/seeds/s2"
printf '\001c<?xml version="1.0" encoding="UTF-8" ?><a><b c="1" d="2">x</b><!--w--><e/></a>' > "$DIR/seeds/s3"
printf '\002\025<r>plain &lt;text&gt; &#65;&#x42; more</r>' > "$DIR/seeds/s4"

cat > "$DIR/xml.dict" <<'EOF'
"<?xml "
"?>"
"<!--"
"-->"
"<![CDATA["
"]]>"
"<!DOCTYPE"
"&amp;"
"&lt;"
"&gt;"
"&apos;"
"&quot;"
"&#x"
"&#"
"</"
"/>"
"=\""
"='"
"xmlns"
EOF

$CXX -std=c++20 -g -O1 -fsanitize=fuzzer,address,undefined -Iinclude \
	tests/FuzzSpeedyXml.cpp src/SpeedyXml.cpp -o "$DIR/fuzz"

"$DIR/fuzz" -max_total_time="$SECS" -dict="$DIR/xml.dict" -artifact_prefix="$DIR/" \
	"$DIR/corpus" "$DIR/seeds" "$@"
