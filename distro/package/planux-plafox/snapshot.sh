#!/usr/bin/env bash
# Export the Plafox submodule's working tree without changing its index.
set -euo pipefail
exec </dev/null
unset GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE
archive=$(realpath -m "$2")
pkg=$(cd "$(dirname "$0")" && pwd)
previous=${3:-}
if [[ ! -e $1/.git || ! -f $1/mach || ! -f $1/browser/branding/plafox/moz.build ||
      ! -f $1/browser/config/version_display.txt || ! -f $1/toolkit/content/license.html ]]; then
    echo 'Initialize Plafox: git submodule update --init -- 3rdparty/plafox' >&2
    exit 1
fi
cd "$1"
[[ -z $(git rev-parse --show-prefix) ]] || { echo 'Expected a Plafox repository root.' >&2; exit 1; }
scratch=$(mktemp -d "$(git rev-parse --absolute-git-dir)/planux-plafox.XXXXXXXX")
trap 'rm -rf -- "$scratch"; rm -f -- "$archive.tmp.$$"' EXIT
# Git uses the index timestamp to recheck same-size edits made during staging.
cp --preserve=timestamps "$(git rev-parse --git-path index)" "$scratch/index"
mkdir "$scratch/objects"
export GIT_ALTERNATE_OBJECT_DIRECTORIES="$(git rev-parse --path-format=absolute --git-path objects)"
export GIT_INDEX_FILE="$scratch/index" GIT_OBJECT_DIRECTORY="$scratch/objects"

# Use native Git on Windows drives to avoid one WSL round trip per file.
git_cmd=git
windows_git=${PLANUX_WINDOWS_GIT:-$(command -v git.exe || true)}
if [[ $PWD == /mnt/[a-z]/* && -x $windows_git && -n ${WSL_INTEROP:-} ]]; then
    git_cmd=$windows_git
    export WSLENV="GIT_INDEX_FILE/p:GIT_OBJECT_DIRECTORY/p:GIT_ALTERNATE_OBJECT_DIRECTORIES/p${WSLENV:+:$WSLENV}"
fi
if [[ -n $("$git_cmd" ls-files --unmerged) ]]; then
    echo 'Resolve merge conflicts in 3rdparty/plafox before building.' >&2
    exit 1
fi
"$git_cmd" -c core.longpaths=true add -A -- .
tree=$("$git_cmd" write-tree)
# The optional third argument is the tree actually extracted in the build directory.
if [[ -n $previous && $previous == "$tree" ]]; then
    echo "cached $tree"
    exit 0
fi
if [[ $# -ge 3 ]]; then
    "$git_cmd" ls-tree -rz "$tree" > "$archive.next"
    if [[ -n $previous && -f $archive.files && -f $archive.base && $(<"$archive.base") == "$previous" ]]; then
        mode=$(python3 "$pkg/changes.py" "$archive.files" "$archive.next" "$scratch/paths")
        if [[ -n $mode ]]; then
            mapfile -d '' -t paths < "$scratch/paths"
            "$git_cmd" -c core.autocrlf=false -c core.eol=lf --literal-pathspecs archive \
                --format=tar "$tree" -- "${paths[@]}" > "$archive.delta"
            echo "$mode $tree"
            exit 0
        fi
    fi
fi
# Reuse the multi-gigabyte archive until the browser source changes.
if [[ ! -s $archive || ! -f $archive.tree || $(<"$archive.tree") != "$tree" ]]; then
    "$git_cmd" -c core.autocrlf=false -c core.eol=lf archive --format=tar "$tree" > "$archive.tmp.$$"
    rm -f -- "$archive.tree"
    mv -f -- "$archive.tmp.$$" "$archive"
    printf '%s\n' "$tree" > "$archive.tree"
fi
if [[ $# -ge 3 ]]; then
    echo "full $tree"
else
    printf '%s\n' "$tree"
fi
