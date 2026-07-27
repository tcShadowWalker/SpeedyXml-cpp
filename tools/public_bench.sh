#!/bin/sh -e
# Download publicly available XML benchmark documents (only if not already present) and run the bench tool on them.
#
# Usage:  ./public_bench.sh [dataset ...]
#   Datasets: nasa treebank swissprot dblp psd7003 wikipedia stackexchange osm   (default: all)
#
# Environment:
#   DATA_DIR    where the documents are stored (default: ./bench_data)
#   BENCH       bench binary (default: ./build/bench; built automatically when missing)
#   OSM_REGION  Geofabrik region for the osm dataset (default: europe/luxembourg)
#
# Document shapes: nasa/treebank/swissprot/dblp/psd7003 are the classic UW XML repository files (small to
# 683 MiB, citable in comparisons); wikipedia is text-heavy (~1 GiB); stackexchange and osm are
# attribute-heavy, the latter sized by OSM_REGION.

DATA_DIR="${DATA_DIR:-bench_data}"
BENCH="${BENCH:-build/bench}"
OSM_REGION="${OSM_REGION:-europe/luxembourg}"
RESULTS="${DATA_DIR}/bench_public.results"
UW=http://aiweb.cs.washington.edu/research/projects/xmltk/xmldata/data

mkdir -p "$DATA_DIR"

if [ ! -x "$BENCH" ]; then
	echo "== bench tool not found at $BENCH; building it (external parsers are optional; runs whatever is installed)"
	cmake -S . -B "$(dirname "$BENCH")" -DCMAKE_BUILD_TYPE=Release -DBUILD_BENCHMARK=ON
	cmake --build "$(dirname "$BENCH")" -j "$(nproc)" --target bench
fi

# download <url> <output-file>: fetch to a temp name first, so an aborted download doesn't look complete.
download() {
	echo "== downloading $1"
	curl -L --fail --progress-bar -o "$2.part" "$1"
	mv "$2.part" "$2"
}

# fetch <xml-name> <url>: download and decompress by extension, unless $DATA_DIR/<xml-name> already exists.
fetch() {
	file="$DATA_DIR/$1"
	[ -f "$file" ] && return 0
	case "$2" in
	*.gz)
		download "$2" "$file.gz"
		gunzip "$file.gz" ;;
	*.bz2)
		download "$2" "$file.bz2"
		bunzip2 "$file.bz2" ;;
	*)
		download "$2" "$file" ;;
	esac
}

# prepare <dataset>: make the document available; sets $file, or fails to skip the dataset.
prepare() {
	file=""
	case "$1" in
	nasa)      fetch nasa.xml "$UW/nasa/nasa.xml.gz" ;;
	treebank)  fetch treebank.xml "$UW/treebank/treebank_e.xml.gz" ;;
	swissprot) fetch SwissProt.xml "$UW/SwissProt/SwissProt.xml.gz" ;;
	dblp)      fetch dblp.xml "$UW/dblp/dblp.xml.gz" ;; # 2002 snapshot; the current dblp.org dump exceeds 1 GiB
	psd7003)   fetch psd7003.xml "$UW/pir/psd7003.xml.gz" ;;
	wikipedia) # Text-heavy. The part-1 file name can change between dump runs; check dumps.wikimedia.org on 404.
		fetch wikipedia.xml "https://dumps.wikimedia.org/enwiki/latest/enwiki-latest-pages-articles1.xml-p1p41242.bz2" ;;
	stackexchange) # Attribute-heavy rows, entity-encoded html inside attribute values.
		file="$DATA_DIR/stackexchange-posts.xml"
		if [ ! -f "$file" ]; then
			command -v 7z >/dev/null || { echo "!! skipping stackexchange: 7z is not installed"; return 1; }
			download "https://archive.org/download/stackexchange/astronomy.stackexchange.com.7z" "$DATA_DIR/se.7z"
			7z e -y -o"$DATA_DIR" "$DATA_DIR/se.7z" Posts.xml > /dev/null
			mv "$DATA_DIR/Posts.xml" "$file"
			rm "$DATA_DIR/se.7z"
		fi
		return 0 ;;
	osm) # Attribute-heavy. Geofabrik only serves PBF nowadays; osmium converts it to OSM XML.
		file="$DATA_DIR/osm.xml"
		if [ ! -f "$file" ]; then
			command -v osmium >/dev/null || { echo "!! skipping osm: osmium is not installed"; return 1; }
			download "https://download.geofabrik.de/$OSM_REGION-latest.osm.pbf" "$DATA_DIR/osm.pbf"
			osmium cat "$DATA_DIR/osm.pbf" --output-format=osm -o "$file"
			rm "$DATA_DIR/osm.pbf"
		fi
		return 0 ;;
	*)
		echo "!! unknown dataset: $1"
		return 1 ;;
	esac
}

[ $# -gt 0 ] && SETS="$*" || SETS="nasa treebank swissprot dblp psd7003 wikipedia stackexchange osm"

echo "### $(date -u '+%Y-%m-%d %H:%M') $(uname -mo)" > "$RESULTS" # Fresh file per invocation
for ds in $SETS; do
	prepare "$ds" || continue
	echo "== benchmarking $ds ($file)"
	"$BENCH" "$file" | sed "s/^/$ds: /" | tee -a "$RESULTS"
done
echo "== results in $RESULTS"

if command -v python3 > /dev/null; then
	python3 "$(dirname "$0")/gen_bench_chart.py" --relative -o assets/bench-datasets < "$RESULTS"
else
	echo "== python3 not found; render the README chart with: tools/gen_bench_chart.py -o assets/bench-datasets < $RESULTS"
fi
