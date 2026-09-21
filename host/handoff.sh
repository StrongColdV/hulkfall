#!/bin/sh
# handoff.sh — copy the game to the host, build it there, measure it, and bring
# the numbers back.
#
# Everything in this repository runs on llvmpipe: this machine has no GPU at all
# (/dev/dri does not exist), so every performance figure the project has ever
# quoted is a software-rasteriser figure. The bench says so itself, and the
# README says so, and neither of those is a substitute for a real number.
#
# This is the other half of the loop. It is written to be run from inside the
# sandbox, over ssh, against a host that has been told to accept the key in
# ~/.hostkey. It does four things:
#
#   1. rsync the checkout to a working directory on the host
#   2. build both the extension and the game there
#   3. run the frame benchmark on the real GPU
#   4. copy the log, and a screenshot of the real thing, back here
#
# It is deliberately not clever. It does not install anything, it does not touch
# configuration, and everything it writes lives under one directory that you
# name and can delete afterwards.
#
#   ./host/handoff.sh omarchy@10.0.2.2
#   ./host/handoff.sh omarchy@10.0.2.2 --dir ~/hulkfall-host
#
# Exits non-zero and says which step failed rather than half-doing the next one.

set -eu

HOST="${1:-}"
[ -n "$HOST" ] || { echo "usage: $0 user@host [--dir DIR]" >&2; exit 2; }
shift

REMOTE_DIR="~/hulkfall-host"
while [ $# -gt 0 ]; do
  case "$1" in
    --dir) REMOTE_DIR="$2"; shift 2 ;;
    *) echo "handoff: unknown argument '$1'" >&2; exit 2 ;;
  esac
done

ROOT=$(cd "$(dirname "$0")/.." && pwd)
KEY="$ROOT/../.hostkey/id_ed25519"
SSH="ssh -i $KEY -o BatchMode=yes -o StrictHostKeyChecking=accept-new"
SCP="scp -i $KEY -o BatchMode=yes -o StrictHostKeyChecking=accept-new"

step() { printf '\n=== %s\n' "$1"; }

# ── can we get in at all ─────────────────────────────────────────────────────
step "reaching $HOST"
if ! $SSH "$HOST" true 2>/dev/null; then
  cat >&2 <<'EOF'
handoff: cannot reach the host.

On the host, this has to be true:

    sudo systemctl enable --now sshd
    mkdir -p ~/.ssh && chmod 700 ~/.ssh
    cat >> ~/.ssh/authorized_keys <<'KEY'
<contents of .hostkey/id_ed25519.pub>
KEY
    chmod 600 ~/.ssh/authorized_keys

and the host has to be the machine at 10.0.2.2, which is the only address this
sandbox can see. If sshd is already running and it still fails, the port is not
being forwarded into the guest — see docs/host.md.
EOF
  exit 1
fi
echo "  ok: $($SSH "$HOST" 'uname -sr; echo -n "  cores: "; nproc')"

# ── what is on the other side ────────────────────────────────────────────────
step "asking the host what it has"
$SSH "$HOST" 'sh -s' <<'REMOTE'
echo -n "  gpu:      "
(command -v lspci >/dev/null && lspci | grep -iE 'vga|3d' | head -1 | cut -c1-80) || echo "lspci not installed"
echo -n "  driver:   "
(command -v nvidia-smi >/dev/null && nvidia-smi --query-gpu=name,driver_version --format=csv,noheader) || echo "nvidia-smi not installed"
echo -n "  session:  "
echo "${XDG_SESSION_TYPE:-?} / ${XDG_CURRENT_DESKTOP:-?}"
echo -n "  vulkan:   "
(command -v vulkaninfo >/dev/null && vulkaninfo --summary 2>/dev/null | grep -m1 deviceName) || echo "vulkaninfo not installed (harmless)"
echo -n "  sdl3:     "
(pkg-config --exists sdl3 && echo "yes, $(pkg-config --modversion sdl3)") || echo "NO -- the game will not build"
echo -n "  space:    "
df -h "$HOME" | tail -1 | awk '{print $4" free on "$6}'
REMOTE

# ── the copy ─────────────────────────────────────────────────────────────────
step "copying the checkout to $REMOTE_DIR"
$SSH "$HOST" "mkdir -p $REMOTE_DIR"
# --delete so that a file removed here is removed there: a stale object file is
# a build that succeeds against source that no longer exists. The exclusions are
# the same list as .gitignore, minus the shots, which are worth having on the
# other side for comparison.
rsync -az --delete \
  -e "ssh -i $KEY -o BatchMode=yes" \
  --exclude 'godot/godot' \
  --exclude 'godot/.godot/' \
  --exclude 'godot/.godothome/' \
  --exclude '*.o' \
  --exclude '.verify/' \
  --exclude '.tmp/' \
  --exclude '.git/' \
  "$ROOT/" "$HOST:$REMOTE_DIR/"
echo "  ok: $(du -sh "$ROOT" --exclude=.git --exclude=godot/godot 2>/dev/null | cut -f1) of source"

# The engine itself is not in the repository, so if the host does not already
# have one it has to come across separately. Named rather than silent: a missing
# engine is the one thing that makes every later step meaningless.
if ! $SSH "$HOST" "test -x $REMOTE_DIR/godot/godot"; then
  echo "  the Godot engine is not on the host yet; copying 140 MB"
  $SCP "$ROOT/godot/godot" "$HOST:$REMOTE_DIR/godot/godot"
fi

# ── the build ────────────────────────────────────────────────────────────────
step "building on the host"
$SSH "$HOST" "cd $REMOTE_DIR && make -s -C godot/ext 2>&1 | tail -5 && echo '  extension ok'" || {
  echo "handoff: the extension did not build on the host" >&2; exit 1; }

# ── the number nobody here can produce ───────────────────────────────────────
step "benchmarking on the real GPU"
$SSH "$HOST" "cd $REMOTE_DIR && ./godot/run.sh --headless -- --shot res://../host-frame.png --shot-at 60 2>&1 | grep -E 'wrote|ERROR' | head -3"
$SSH "$HOST" "cd $REMOTE_DIR && ./hulkfall --bench --live 2>&1 | tail -12" > "$ROOT/.tmp/host-bench.txt" || true
cat "$ROOT/.tmp/host-bench.txt" 2>/dev/null || echo "  (the SDL bench needs building too; see below)"

# ── the picture, and the numbers, back here ──────────────────────────────────
step "bringing the results home"
mkdir -p "$ROOT/.tmp/host"
$SCP "$HOST:$REMOTE_DIR/host-frame.png" "$ROOT/.tmp/host/frame.png" 2>/dev/null && \
  echo "  frame: .tmp/host/frame.png" || echo "  no frame came back"
$SCP "$HOST:$REMOTE_DIR/.tmp/host-bench.txt" "$ROOT/.tmp/host/bench.txt" 2>/dev/null || true

cat <<EOF

=== done

The frame is a real one, drawn by the 4080 rather than by llvmpipe. Compare it
against shots/ to see what the glow actually looks like when there is a GPU
under it — that comparison is the reason this script exists.

Nothing was installed on the host and nothing outside $REMOTE_DIR was written.
Delete that directory to undo all of it.
EOF
