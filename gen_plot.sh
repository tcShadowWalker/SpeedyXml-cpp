#!/bin/sh
gnuplot -e "set terminal svg size 600,400 font 'Arial,14'; \
	set output 'bench.svg'; set style data histograms; set style fill solid; \
	set object 1 rectangle from screen 0,0 to screen 1,1 fillcolor rgb 'white' behind; \
	set ylabel 'Parsing time(sec) (lower is better)'; set yrange [0:*]; plot 'bench.results' using 2:xtic(1) title '250 MiB xml';"
