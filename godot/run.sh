#!/bin/sh
# Runs the Godot build with its user data kept inside the project.
#
# Godot writes settings, logs and shader caches to $XDG_DATA_HOME/godot. On a
# sandboxed checkout that directory is not writable, and the failure surfaces as
# "Could not create directory" followed by a scene that mysteriously will not
# load. Pointing the XDG dirs at a folder beside the project keeps the whole
# thing self-contained and disposable.
here=$(cd "$(dirname "$0")" && pwd)
export XDG_DATA_HOME="$here/.godothome/data"
export XDG_CONFIG_HOME="$here/.godothome/config"
export XDG_CACHE_HOME="$here/.godothome/cache"
export HF_META_PATH="$here/.godothome/hulkfall.save"
exec "$here/godot" --path "$here" "$@"
