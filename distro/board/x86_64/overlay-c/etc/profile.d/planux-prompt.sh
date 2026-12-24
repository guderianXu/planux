# Keep the path dynamic and leave custom prompts and non-interactive jobs alone.
case $- in
    *i*)
        if [ -n "${BASH_VERSION-}" ]; then
            case ${PS1-} in
                '\s-\v\$ '|''|'$ '|'# ') PS1='\u@\h:\w\$ ' ;;
            esac
        else
            case ${PS1-} in
                '$ '|'# ') PS1='${PWD} '"$PS1" ;;
            esac
        fi
        ;;
esac
