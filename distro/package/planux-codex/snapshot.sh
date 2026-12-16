#!/usr/bin/env bash
# Export the working tree, including local edits, without staging them in Codex.
set -euo pipefail
exec </dev/null
archive=$2
if [[ ! -e $1/.git || ! -f $1/codex-rs/cli/src/main.rs ]]; then
    echo 'Initialize Codex CLI: git submodule update --init --recursive -- 3rdparty/plaagent' >&2
    exit 1
fi
archive=$(realpath -m "$archive")
cd "$1"
unset GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE
objects=$(git rev-parse --path-format=absolute --git-path objects)
scratch=$(mktemp -d "$(git rev-parse --absolute-git-dir)/planux-source.XXXXXXXX")
trap 'rm -rf -- "$scratch"; rm -f -- "$archive.tmp.$$"' EXIT
mkdir "$scratch/objects"
index=$(git rev-parse --git-path index)
cp "$index" "$scratch/index"
export GIT_INDEX_FILE="$scratch/index" GIT_OBJECT_DIRECTORY="$scratch/objects"
export GIT_ALTERNATE_OBJECT_DIRECTORIES="$objects"

# Git for Windows avoids thousands of cross-filesystem reads on WSL mounts.
# The Linux Git path also works when Windows interop is unavailable.
git_cmd=git
windows_git=${PLANUX_WINDOWS_GIT:-$(command -v git.exe || true)}
if [[ $PWD == /mnt/[a-z]/* && -x $windows_git && -n ${WSL_INTEROP:-} ]]; then
    git_cmd=$windows_git
    export WSLENV="GIT_INDEX_FILE/p:GIT_OBJECT_DIRECTORY/p:GIT_ALTERNATE_OBJECT_DIRECTORIES/p${WSLENV:+:$WSLENV}"
fi
if [[ -n $("$git_cmd" ls-files --unmerged) ]]; then
    echo 'Resolve merge conflicts in 3rdparty/plaagent/3rdparty/codex before building.' >&2
    exit 1
fi
"$git_cmd" -c core.autocrlf=input add -A -- .
tree=$("$git_cmd" write-tree)
# Avoid Windows/WSL clock skew and keep repeated exports reproducible.
timestamp=$(git log -1 --format=%ct HEAD)
"$git_cmd" -c core.autocrlf=input archive --format=tar --mtime="@$timestamp" "$tree" > "$archive.tmp.$$"
mv -f -- "$archive.tmp.$$" "$archive"
printf '%s\n' "$tree"
