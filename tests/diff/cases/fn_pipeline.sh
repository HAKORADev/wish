greet() { echo "hello $1"; }
greet world
echo pipe | greet stage
greet file > out.txt
cat out.txt
two() { echo "$1" | tr a-z A-Z; }
printf 'quiet\n' | two
fn() { for w in "$@"; do echo "w:$w"; done; }
fn x "y z"
