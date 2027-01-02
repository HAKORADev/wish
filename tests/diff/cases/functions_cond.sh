greet() { echo "hi $1"; }
greet there
if [ -f no_such_file ]; then echo found; else echo missing; fi
[[ 1 -lt 2 ]] && echo lt-ok
test -d . && echo dir-ok
i=0
while [ $i -lt 3 ]; do echo "t$i"; i=$((i+1)); done
