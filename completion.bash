# bash completion for dwm-wallpaper (/usr/local/bin/dwm-wallpaper)
#
# Pictures, GIFs and videos are completed after desktop, set, login, lock, all
# and preview login|lock.
# A bare name also matches the files in ~/wallpapers, from any folder, and is
# replaced by their full path.

# Files in folder $1 (with prefix $2 in the result) whose name starts with $3.
_comp_cmd_dwm_wallpaper__pictures() {
    local folder=$1 prefix=$2 start=${3,,} file name
    for file in "$folder"/*; do
        [[ -f $file ]] || continue
        name=${file##*/}
        [[ ${name,,} == "$start"* ]] || continue
        case ${name,,} in
            *.png | *.jpg | *.jpeg | *.webp | *.bmp | *.tif | *.tiff | *.avif | *.jxl | \
                *.gif | *.mp4 | *.mkv | *.webm | *.mov | *.avi | *.m4v)
                COMPREPLY+=("$prefix$name")
                ;;
        esac
    done
}

_comp_cmd_dwm_wallpaper() {
    local cur prev words cword was_split comp_args
    _comp_initialize -s -- "$@" || return

    local actions='desktop login lock all blur dim preview undo status black stop start set'
    local blur='0 2 4 6 10 20' dim='0 20 40 55 70 85'

    case $prev in
        --blur | --dim)
            compopt -o nosort
            [[ $prev == --blur ]] && _comp_compgen -- -W "$blur" || _comp_compgen -- -W "$dim"
            return
            ;;
        --fit)
            _comp_compgen -- -W 'fill contain'
            return
            ;;
    esac

    # The action, whether its argument is already there, and the options left.
    local i action= argument= screen= used=' '
    for ((i = 1; i < cword; i++)); do
        case ${words[i]} in
            --blur | --dim | --fit)
                used+="${words[i]} "
                ((i++))
                ;;
            --powersave | --no-powersave)
                used+="--powersave --no-powersave "
                ;;
            -*) ;;
            *)
                if [[ ! $action ]]; then
                    action=${words[i]}
                elif [[ $action == preview && ! $screen ]]; then
                    screen=${words[i]}
                else
                    argument=${words[i]}
                fi
                ;;
        esac
    done

    local option options=
    case $action in
        login | lock | preview) options='--blur --dim --fit' ;;
        all) options='--blur --dim --fit --powersave --no-powersave' ;;
        desktop | set) options='--fit --powersave --no-powersave' ;;
    esac
    for option in $options; do
        [[ $used == *" $option "* ]] && options=${options/$option/}
    done

    if [[ $cur == -* ]]; then
        _comp_compgen -- -W "$options --help"
        return
    fi
    if [[ $action == preview && ! $screen ]]; then
        _comp_compgen -- -W 'login lock'
        return
    fi

    case $action in
        '')
            compopt -o nosort
            _comp_compgen -- -W "$actions"
            ;;
        blur | dim)
            [[ $argument ]] && return
            compopt -o nosort
            _comp_compgen -- -W "${!action}"
            ;;
        desktop | set | login | lock | all | preview)
            if [[ $argument ]]; then
                _comp_compgen -- -W "$options"
                return
            fi
            if [[ $cur != */* && $cur != '~'* ]]; then
                # What was typed, without its quoting.
                local typed=$cur
                case $typed in
                    \"* | \'*) typed=${typed:1} ;;
                    *) typed=${typed//\\/} ;;
                esac
                _comp_cmd_dwm_wallpaper__pictures . '' "$typed"
                [[ $PWD -ef $HOME/wallpapers ]] ||
                    _comp_cmd_dwm_wallpaper__pictures "$HOME/wallpapers" "$HOME/wallpapers/" "$typed"
                if ((${#COMPREPLY[@]})); then
                    compopt -o filenames
                    return
                fi
            fi
            _comp_compgen_filedir \
                '@(png|jp?(e)g|webp|bmp|tif?(f)|avif|jxl|gif|mp4|mkv|webm|mov|avi|m4v)'
            ;;
    esac
} &&
    complete -F _comp_cmd_dwm_wallpaper dwm-wallpaper
