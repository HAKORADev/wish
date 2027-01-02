set -- -a -b val -c tail file
while getopts ":ab:c" o; do
    echo "[$o:$OPTARG]"
done
echo "rest:$1"
set -- -x -y
while getopts "xy" o; do
    echo "{$o}"
done
set -- -zq
while getopts ":z" o; do
    echo "<$o>"
done
