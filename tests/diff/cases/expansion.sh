x=hello
echo "$x world"
echo ${x:1:3}
echo "${x:0:1}"
a=(one two three)
echo "${a[@]:1:2}"
echo ${#a[@]}
echo $((6*7))
echo "$(echo nested)$(echo subs)"
set -- p q r
echo "${@:1:2}"
