#!/usr/bin/env bash
# Create a FAT16 SD card image for the OSCA emulator (no root needed).
#
#   tools/mksdimg.sh [-s SIZE_MB] [-f] IMAGE [SOURCE_DIR]
#
#   -s SIZE_MB   image size in MB (default 128; FAT16 needs 16..2047)
#   -f           "superfloppy": no partition table, the FAT16 volume starts at sector 0
#   SOURCE_DIR   directory tree to copy onto the card (e.g. the V6Z80P SD card files)
#
# The partition starts at sector 2048 (FLOS needs it within the first 65536 sectors).
# File and directory names are upper-cased and must fit 8.3 (FLOS has no long names).
#
# Needs: truncate, sfdisk (util-linux), mkfs.fat (dosfstools), mtools.
set -euo pipefail

size_mb=128
superfloppy=0
while getopts "s:fh" opt; do
    case $opt in
        s) size_mb=$OPTARG ;;
        f) superfloppy=1 ;;
        *) sed -n '2,13p' "$0"; exit 2 ;;
    esac
done
shift $((OPTIND - 1))
[ $# -ge 1 ] || { sed -n '2,13p' "$0"; exit 2; }
img=$1
src=${2:-}

for t in truncate mkfs.fat mcopy mmd; do
    command -v $t >/dev/null || { echo "error: $t not found (install util-linux, dosfstools, mtools)"; exit 1; }
done
if [ "$size_mb" -lt 16 ] || [ "$size_mb" -gt 2047 ]; then
    echo "error: size must be 16..2047 MB for FAT16"; exit 1
fi
[ -e "$img" ] && { echo "error: $img already exists"; exit 1; }

truncate -s "${size_mb}M" "$img"
if [ $superfloppy = 1 ]; then
    offset=0
    mkfs.fat -F 16 -n OSCA "$img" >/dev/null
else
    command -v sfdisk >/dev/null || { echo "error: sfdisk not found"; exit 1; }
    offset=2048
    echo "start=$offset, type=06, bootable" | sfdisk -q "$img"
    secs=$(( size_mb * 2048 - offset ))
    mkfs.fat -F 16 -n OSCA --offset $offset "$img" $(( secs / 2 )) >/dev/null
fi
target="$img@@$(( offset * 512 ))"
export MTOOLS_SKIP_CHECK=1 MTOOLS_NO_VFAT=1

if [ -n "$src" ]; then
    [ -d "$src" ] || { echo "error: $src is not a directory"; exit 1; }
    upper() { tr '[:lower:]' '[:upper:]' <<<"$1"; }

    while IFS= read -r -d '' p; do
        rel=${p#"$src"/}
        dest=$(upper "$rel")
        base=${dest##*/}
        name=${base%%.*}; ext=""
        [[ $base == *.* ]] && ext=${base#*.}
        if [ ${#name} -gt 8 ] || [ ${#ext} -gt 3 ] || [[ $ext == *.* ]]; then
            echo "warning: '$rel' is not an 8.3 name - mtools will shorten it" >&2

        fi
        if [ -d "$p" ]; then
            mmd -i "$target" "::/$dest"
        else
            mcopy -i "$target" -m "$p" "::/$dest"
        fi
    done < <(find "$src" -mindepth 1 \( -type d -o -type f \) -print0 | sort -z)
fi

echo "created $img (${size_mb} MB, FAT16$([ $superfloppy = 1 ] && echo ', superfloppy' || echo ", partition at sector $offset"))"
