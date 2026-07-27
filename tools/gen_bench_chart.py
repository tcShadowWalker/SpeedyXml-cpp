#!/usr/bin/env python3
# Generate the README benchmark charts (light + dark SVG) from bench tool output.
#
# Input lines on stdin, one per parser run, optionally prefixed with a dataset name (public_bench.sh format):
#   "Expat 3.5854 sec; file-size: 234.933 MiB"
#   "dblp: SpeedyXml 0.166848 sec; file-size: 127.661 MiB"
# One dataset  -> horizontal emphasis bar chart (SpeedyXml highlighted).
# Multiple     -> grouped columns, one group per dataset, one column per parser.
# Repeated runs of the same dataset+parser keep the best (minimum) time.
#
# Usage:
#   ./build/bench doc.xml | tools/gen_bench_chart.py -o assets/bench
#   tools/gen_bench_chart.py -o assets/bench-datasets < bench_public.results

import argparse, re, sys

SERIES = ["SpeedyXml", "PugiXml", "RapidXml", "Expat", "LibXml2"] # Fixed order: in-group position and palette slot
MODEL = {"SpeedyXml": "streaming", "Expat": "streaming", "LibXml2": "streaming",
         "PugiXml": "DOM", "RapidXml": "DOM, in-situ"}

# Colors validated against GitHub's README surfaces (#ffffff / #0d1117) with the dataviz palette validator.
THEME = {
	"light": {"cat": ["#2a78d6", "#1baf7a", "#eda100", "#008300", "#4a3aa7"], "accent": "#2a78d6", "dim": "#949288",
	          "text": "#1f1e1d", "text2": "#52514e", "muted": "#6f6e67", "grid": "#e9e8e4"},
	"dark": {"cat": ["#3987e5", "#199e70", "#c98500", "#008300", "#9085e9"], "accent": "#3987e5", "dim": "#8b8a84",
	         "text": "#e6e5e0", "text2": "#c3c2b7", "muted": "#8f8e85", "grid": "#26262b"},
}
FONT = "-apple-system, 'Segoe UI', Roboto, Helvetica, Arial, sans-serif"

LINE_RX = re.compile(r"(?:([\w.@-]+):\s*)?([A-Za-z0-9_]+) ([0-9.]+) sec; file-size: ([0-9.]+) MiB")


def parse_results(stream):
	groups = {} # dataset -> {"size": MiB, "secs": {parser: best seconds}}
	for line in stream:
		m = LINE_RX.search(line)
		if not m:
			continue
		ds, parser, secs, size = m.group(1) or "", m.group(2), float(m.group(3)), float(m.group(4))
		g = groups.setdefault(ds, {"size": size, "secs": {}})
		g["secs"][parser] = min(secs, g["secs"].get(parser, secs))
	return sorted(groups.items(), key=lambda kv: kv[1]["size"]) # Small documents first


def series_of(groups):
	known = {p for _, g in groups for p in g["secs"]}
	return [p for p in SERIES if p in known] + sorted(known - set(SERIES))


def bar_path(x, y, w, h, r, vertical):
	if vertical: # Flat baseline (bottom), rounded top data-end.
		return (f"M {x} {y + h} V {y + r} Q {x} {y} {x + r} {y} H {x + w - r} "
		        f"Q {x + w} {y} {x + w} {y + r} V {y + h} Z")
	return (f"M {x} {y} H {x + w - r} Q {x + w} {y} {x + w} {y + r} V {y + h - r} "
	        f"Q {x + w} {y + h} {x + w - r} {y + h} H {x} Z")


def nice_ceil(v):
	for step in (1, 2, 5, 10, 25, 50, 100, 200, 250, 500, 1000):
		if v <= step * 5:
			return step * -(-int(v) // step), step # Round up to a clean multiple
	return v, v / 4


def render_single(groups, mode, title, note):
	t = THEME[mode]
	rows = sorted(((p, s, groups[0][1]["size"] / s) for p, s in groups[0][1]["secs"].items()), key=lambda r: -r[2])
	width, name_x, bar_x, bar_end = 880, 24, 170, 700
	row_h, bar_h, top = 54, 20, 92
	height = top + row_h * len(rows) + 10
	fastest = rows[0][2]

	svg = [f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {width} {height}" width="{width}" height="{height}" '
	       f'font-family="{FONT}" role="img" aria-label="{title}">']
	svg.append(f'<text x="{name_x}" y="34" font-size="17" font-weight="600" fill="{t["text"]}">{title}</text>')
	svg.append(f'<text x="{name_x}" y="56" font-size="12.5" fill="{t["text2"]}">{note} &#183; MiB/s, longer is faster</text>')

	for i, (name, secs, mibs) in enumerate(rows):
		y = top + i * row_h
		w = max(6.0, (bar_end - bar_x) * mibs / fastest)
		accent = i == 0
		weight = "600" if accent else "400"
		svg.append(f'<text x="{name_x}" y="{y + bar_h / 2 - 1}" font-size="13.5" font-weight="{weight}" fill="{t["text"]}">{name}</text>')
		svg.append(f'<text x="{name_x}" y="{y + bar_h / 2 + 14}" font-size="10.5" fill="{t["muted"]}">{MODEL.get(name, "")}</text>')
		svg.append(f'<path d="{bar_path(bar_x, y, w, bar_h, 4, False)}" fill="{t["accent"] if accent else t["dim"]}"/>')
		extra = f"{secs:.2f} s" if accent else f"{secs:.2f} s &#183; {fastest / mibs:.1f}&#215; slower"
		svg.append(f'<text x="{bar_x + w + 10}" y="{y + bar_h / 2 + 4.5}" font-size="12.5" font-weight="{weight}" fill="{t["text"]}">'
		           f'{mibs:.0f} MiB/s<tspan dx="16" font-size="11.5" font-weight="400" fill="{t["muted"]}">{extra}</tspan></text>')

	svg.append("</svg>")
	return "\n".join(svg) + "\n"


def render_grouped(groups, mode, title, note, relative):
	t = THEME[mode]
	series = series_of(groups)
	width, height = 880, 430
	left, right, top, bottom = 24, 16, 96, 54
	plot_w, plot_h = width - left - right, height - top - bottom
	base_y = top + plot_h

	tput = {(ds, p): g["size"] / s for ds, g in groups for p, s in g["secs"].items()}
	if relative: # Index each group to a common base, so documents of very different speed stay comparable.
		base = {ds: (tput[(ds, "Expat")] if "Expat" in g["secs"] else min(tput[(ds, p)] for p in g["secs"]))
		        for ds, g in groups}
		tput = {(ds, p): v / base[ds] for (ds, p), v in tput.items()}
	y_max, step = nice_ceil(max(tput.values()) * 1.08)
	scale = plot_h / y_max
	unit = "speedup over Expat" if relative else "MiB/s"

	svg = [f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {width} {height}" width="{width}" height="{height}" '
	       f'font-family="{FONT}" role="img" aria-label="{title}">']
	svg.append(f'<text x="24" y="34" font-size="17" font-weight="600" fill="{t["text"]}">{title}</text>')
	svg.append(f'<text x="24" y="56" font-size="12.5" fill="{t["text2"]}">{note} &#183; {unit}, higher is better</text>')

	x = width - right # Legend, right-aligned in the title area
	for p in reversed(series):
		x -= len(p) * 7 + 14
		svg.append(f'<rect x="{x}" y="26" width="10" height="10" rx="2" fill="{t["cat"][series.index(p) % len(t["cat"])]}"/>')
		svg.append(f'<text x="{x + 14}" y="35" font-size="11.5" fill="{t["text2"]}">{p}</text>')
		x -= 16

	# Every column carries its value, so no y-axis is needed; just a baseline.
	svg.append(f'<line x1="{left}" y1="{base_y}" x2="{width - right}" y2="{base_y}" stroke="{t["grid"]}" stroke-width="1"/>')

	slot = plot_w / len(groups)
	bar_w = min(30.0, (slot * 0.7 - 2 * (len(series) - 1)) / len(series))
	for gi, (ds, g) in enumerate(groups):
		gx = left + gi * slot + (slot - (bar_w * len(series) + 2 * (len(series) - 1))) / 2
		cx = left + gi * slot + slot / 2
		for si, p in enumerate(series):
			if p not in g["secs"]:
				continue
			mibs = tput[(ds, p)]
			h = max(2.0, mibs * scale)
			bx = gx + si * (bar_w + 2) # 2px surface gap between adjacent bars
			svg.append(f'<path d="{bar_path(bx, base_y - h, bar_w, h, 4, True)}" fill="{t["cat"][si % len(t["cat"])]}"/>')
			weight, ink = ("600", t["text2"]) if si == 0 else ("400", t["muted"])
			# The unit is in the subtitle; only the subject series carries it, keeping neighbor labels collision-free.
			label = (f"{mibs:.1f}&#215;" if si == 0 else f"{mibs:.1f}") if relative else f"{mibs:,.0f}"
			svg.append(f'<text x="{bx + bar_w / 2}" y="{base_y - h - 6}" font-size="10" font-weight="{weight}" '
			           f'fill="{ink}" text-anchor="middle">{label}</text>')
		svg.append(f'<text x="{cx}" y="{base_y + 20}" font-size="12.5" fill="{t["text"]}" text-anchor="middle">{ds}</text>')
		svg.append(f'<text x="{cx}" y="{base_y + 36}" font-size="10.5" fill="{t["muted"]}" text-anchor="middle">{g["size"]:,.0f} MiB</text>')

	svg.append("</svg>")
	return "\n".join(svg) + "\n"


def main():
	ap = argparse.ArgumentParser()
	ap.add_argument("-o", "--out", default="assets/bench")
	ap.add_argument("--title", default=None)
	ap.add_argument("--note", default=None)
	ap.add_argument("--relative", action="store_true",
	                help="grouped chart: plot per-document speedup over Expat instead of absolute MiB/s")
	args = ap.parse_args()

	groups = parse_results(sys.stdin)
	if not groups:
		sys.exit("no benchmark lines found on stdin (expected: '[dataset:] Name 1.23 sec; file-size: 45.6 MiB')")
	grouped = len(groups) > 1
	title = args.title or ("Relative parse speed by document" if grouped and args.relative
	                       else "Parse throughput by document" if grouped else "Parse throughput")
	if args.note is not None:
		note = args.note
	elif grouped:
		note = "public datasets, best of the fed runs (see public_bench.sh)"
	else: # Derive from the input: dataset name (when prefixed) and document size.
		ds, g = groups[0]
		note = (f"{ds}, " if ds else "") + f"{g['size']:,.0f} MiB xml document"
	for mode in ("light", "dark"):
		path = f"{args.out}-{mode}.svg"
		with open(path, "w") as f:
			f.write(render_grouped(groups, mode, title, note, args.relative) if grouped
			        else render_single(groups, mode, title, note))
		print(f"wrote {path}")


if __name__ == "__main__":
	main()
