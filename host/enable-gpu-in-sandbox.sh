#!/bin/sh
# enable-gpu-in-sandbox.sh — let the agent open the GPU.
#
# Why this exists. DSH runs every command the agent issues inside a bubblewrap
# container whose sandbox arguments are hard-coded:
#
#     bwrap --ro-bind / / --dev /dev --unshare-pid --proc /proc \
#           --die-with-parent --tmpfs /tmp --bind <workspace> <workspace>
#
# `--dev /dev` mounts a fresh, minimal /dev. It has no /dev/dri, so the agent
# cannot open the render node and cannot render at all. Everything visual then
# goes the long way round: the agent writes .render/request, a person keeps
# host/render-queue.sh running outside the sandbox, and the result comes back
# through .render/done. That works, and it puts a human in the middle of every
# visual check — which is the thing this script removes.
#
# There is no setting for this. The arguments are built in
# dsh-sandbox-local/lib/index.js, so this patches that function to bind the
# render node through. Verified to be the bwrap backend on this machine: the
# provider picks either bwrap or a Landlock launcher, never both, and the
# process here is bwrap. If that ever changes to the Landlock backend, this
# patch does nothing and the grants in landlockProfileArgs() need /dev/dri in
# their readWrite list instead.
#
#   host/enable-gpu-in-sandbox.sh --check    report what would change
#   host/enable-gpu-in-sandbox.sh            patch it
#
# DSH MUST BE RESTARTED afterwards. The module is read once when the process
# starts, so a running session keeps the old sandbox however many times you
# patch the file.
#
# This edits an installed npm package. A DSH update will overwrite it, and the
# symptom will be silent: renders start failing with "no PNG" rather than
# anything that says "the GPU went away".
set -u

CHECK=0
[ "${1:-}" = "--check" ] && CHECK=1

MODULE=$(find /home/omarchy/.local/share/mise/installs/node \
  -path '*dsh-sandbox-local/lib/index.js' 2>/dev/null | head -1)

if [ -z "$MODULE" ]; then
  echo "enable-gpu: could not find dsh-sandbox-local/lib/index.js" >&2
  exit 1
fi

echo "enable-gpu: sandbox module is $MODULE"

if grep -q -- '--dev-bind' "$MODULE"; then
  echo "enable-gpu: already patched — /dev/dri is bound through"
  exit 0
fi

# The anchor. Asserted rather than assumed: a patch applied to the wrong place
# in a sandbox profile is a sandbox that either does nothing or does something
# unexpected, and both are worse than not patching.
ANCHOR='		"--dev",
		"/dev",'
if [ "$(grep -c -- '--dev",' "$MODULE")" -lt 1 ]; then
  echo "enable-gpu: the bwrap argument list is not the shape this expects" >&2
  exit 1
fi

if [ "$CHECK" = 1 ]; then
  echo "enable-gpu: would insert after:"
  printf '%s\n' "$ANCHOR"
  echo "enable-gpu: --check only, nothing written"
  exit 0
fi

cp "$MODULE" "$MODULE.before-gpu-passthrough"

python3 - "$MODULE" <<'PY'
import sys
p = sys.argv[1]
s = open(p, encoding="utf-8").read()
anchor = '\t\t"--dev",\n\t\t"/dev",\n'
add = '\t\t"--dev-bind",\n\t\t"/dev/dri",\n\t\t"/dev/dri",\n'
n = s.count(anchor)
if n != 1:
    sys.exit(f"enable-gpu: anchor appears {n} times, refusing to guess")
open(p, "w", encoding="utf-8").write(s.replace(anchor, anchor + add))
print("enable-gpu: patched")
PY

echo "enable-gpu: backup is $MODULE.before-gpu-passthrough"
echo "enable-gpu: now RESTART DSH — the sandbox arguments are read once at startup"
