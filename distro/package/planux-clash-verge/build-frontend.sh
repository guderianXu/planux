#!/usr/bin/env bash
set -euo pipefail

node_version=$(awk '$1 == "nodejs" {print $2}' .tool-versions)
pnpm_version=$(awk '$1 == "pnpm" {print $2}' .tool-versions)
test -n "$node_version"
test -n "$pnpm_version"
runner=(npm exec --yes --package="node@$node_version" --package="pnpm@$pnpm_version" --)
HUSKY=0 "${runner[@]}" pnpm install --frozen-lockfile
"${runner[@]}" pnpm run web:build
