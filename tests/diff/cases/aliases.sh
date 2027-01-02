alias ll='ls -l'
alias g='grep -n'
type ll
printf 'alpha\nbeta\n' | g alp
alias
unalias g
type g 2>/dev/null
unalias -a
type ll 2>/dev/null
exit 0
