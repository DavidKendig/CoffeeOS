# CoffeeOS's shell prompt, and the terminal commands it has always had.
export LANG=${LANG:-en_US.UTF-8}
case ":$PATH:" in *":$HOME/.local/bin:"*) ;; *) PATH=$HOME/.local/bin:$PATH ;; esac
case $- in *i*) ;; *) return 0 2>/dev/null ;; esac
[ -n "$BASH_VERSION" ] || return 0
PS1='\u@\h:\w\$ '
alias ls='ls --color=auto' grep='grep --color=auto'
open() { coffeeos open "${@:-.}"; }
edit() { "${EDITOR:-nano}" "$@"; }
run() { (coffeeos "$@" &); }
apps() { coffeeos apps; }
motd() { cat /etc/motd; }
