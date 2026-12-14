#!/usr/bin/env bash
# Export just the vendored Firefox tree, including uncommitted edits.
set -euo pipefail
exec </dev/null
unset GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE
archive=$(realpath -m "$2")
cd "$1"
if [[ ! -f mach || ! -f browser/config/version_display.txt || ! -f toolkit/content/license.html ]]; then
    echo 'Incomplete Firefox checkout in 3rdparty/firefox.' >&2
    exit 1
fi
prefix=$(git rev-parse --show-prefix)
[[ $prefix == 3rdparty/firefox/ ]] || { echo 'Expected Firefox in the Planux repository.' >&2; exit 1; }
cd "$(git rev-parse --show-toplevel)"
scratch=$(mktemp -d "$(git rev-parse --absolute-git-dir)/planux-firefox.XXXXXXXX")
trap 'rm -rf -- "$scratch"; rm -f -- "$archive.tmp.$$"' EXIT
cp "$(git rev-parse --git-path index)" "$scratch/index"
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
if [[ -n $("$git_cmd" ls-files --unmerged -- "$prefix") ]]; then
    echo 'Resolve merge conflicts in 3rdparty/firefox before building.' >&2
    exit 1
fi
"$git_cmd" -c core.longpaths=true add -A -- "$prefix"
tree=$("$git_cmd" write-tree --prefix="$prefix")
# Reuse the multi-gigabyte archive until the browser source changes.
if [[ ! -s $archive || ! -f $archive.tree || $(<"$archive.tree") != "$tree" ]]; then
    # Archiving a subtree skips Planux's root .gitattributes.
    "$git_cmd" -c core.autocrlf=false -c core.eol=lf archive --format=tar "$tree" > "$archive.tmp.$$"
    rm -f -- "$archive.tree"
    mv -f -- "$archive.tmp.$$" "$archive"
    printf '%s\n' "$tree" > "$archive.tree"
fi
printf '%s\n' "$tree"
