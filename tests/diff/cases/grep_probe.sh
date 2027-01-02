mkdir -p g && printf 'the needle here\nplain line\n' > g/a.txt
grep -rn needle g
grep -n needle g/a.txt
