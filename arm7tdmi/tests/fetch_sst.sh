#!/bin/sh
# Downloads the SingleStepTests ARM7TDMI v1 test files (MIT, about 880 MB)
# into tests/data/v1. They are not committed; see ../README.md.
set -e
here=$(cd "$(dirname "$0")" && pwd)
dest="$here/data/v1"
mkdir -p "$dest"
api=https://api.github.com/repos/SingleStepTests/ARM7TDMI/contents/v1
curl -fsSL -H 'User-Agent: arm7tdmi-tests' "$api" |
  grep -o '"download_url": *"[^"]*\.json\.bin"' |
  sed 's/.*"\(http[^"]*\)"/\1/' |
  while read -r url; do
    name=$(basename "$url")
    if [ -s "$dest/$name" ]; then continue; fi
    echo "fetching $name"
    curl -fsSL -o "$dest/$name" "$url"
  done
echo "done: files in $dest"
