#!/bin/sh
# watch-errors.sh — следить за ошибками запущенной игры, пока она идёт.
#
#   godot/tools/watch-errors.sh [секунд]
#
# Зачем. Ошибка в GDScript не останавливает игру: останавливается *этот файл*,
# узел остаётся голым Node2D, и прогон продолжается, печатая по ошибке на кадр.
# Так сломанный draw_layer.gd целый вечер рисовал сцену без мира — корабли
# летали, снапшот был верный, а на экране не было ничего, — и заметить это
# можно было только одним способом: прочитать лог запущенной игры. Этот скрипт
# читает его за вас.
#
# Что смотрит:
#   * лог Godot ($XDG_DATA_HOME/.../logs/godot.log) — SCRIPT ERROR, Parse Error,
#     ERROR, утечки объектов, всё, что игра печатает сама;
#   * журнал ядра (journalctl -k) — drm, virtio, gpu hang, OOM: то, что бывает
#     при зависании картинки и не попадает в лог игры;
#   * раз в пять секунд — состояние машины: загрузка, память, отвечает ли
#     композитор. Это чтобы в момент зависания было видно, что именно встало.
#
# Всё пишется с sync, поэтому переживает выключение машины: файл
# .tmp/watch-errors.log можно читать после перезапуска.
#
# Выход по Ctrl+C или по таймауту (по умолчанию 1800 секунд).

set -u

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
SECS=${1:-1800}
OUT="$ROOT/.tmp/watch-errors.log"
LOGDIR="$ROOT/godot/.godothome/data/godot/app_userdata/Hulkfall/logs"
LOG="$LOGDIR/godot.log"

mkdir -p "$ROOT/.tmp"
: > "$OUT"
say() { printf '%s %s\n' "$(date +%H:%M:%S)" "$*" >> "$OUT"; sync "$OUT" 2>/dev/null; }

say "watch: старт, смотрю $LOG и журнал ядра, лимит ${SECS}s"

# ── лог игры ────────────────────────────────────────────────────────────────
# tail -F, потому что файл создаётся при старте сессии и Godot дописывает его
# по ходу; если игра ещё не запущена, tail просто ждёт.
(
  tail -n 0 -F "$LOG" 2>/dev/null | while IFS= read -r line; do
    case "$line" in
      *"SCRIPT ERROR"*|*"Parse Error"*|*"ERROR:"*|*"WARNING:"*|*"leaked"*|*"hulkfall:"*)
        printf '%s [игра] %s\n' "$(date +%H:%M:%S)" "$line" >> "$OUT"
        sync "$OUT" 2>/dev/null
        ;;
    esac
  done
) &
game_tail=$!

# ── журнал ядра ─────────────────────────────────────────────────────────────
(
  journalctl -k -f -n 0 -q 2>/dev/null | while IFS= read -r line; do
    case "$line" in
      *drm*|*virtio*|*gpu*|*GPU*|*hang*|*reset*|*oom*|*OOM*|*"out of memory"*)
        printf '%s [ядро] %s\n' "$(date +%H:%M:%S)" "$line" >> "$OUT"
        sync "$OUT" 2>/dev/null
        ;;
    esac
  done
) &
kern_tail=$!

# ── состояние машины ────────────────────────────────────────────────────────
# Одна строка в пять секунд: загрузка, доступная память, отвечает ли
# композитор, и сколько потоков у Godot. В момент зависания именно эти четыре
# числа отвечают на вопрос «кто встал» — и отвечают после перезапуска, потому
# что файл синхронизируется на каждой строке.
i=0
while [ "$i" -lt "$SECS" ]; do
  load=$(cut -d' ' -f1 /proc/loadavg)
  mem=$(awk '/MemAvailable/ {printf "%dM", $2/1024}' /proc/meminfo)
  if timeout 3 hyprctl -j monitors >/dev/null 2>&1; then desk=ok; else desk=FAIL; fi
  say "watch: load $load mem $mem композитор $desk"
  i=$((i + 5))
  sleep 5
done

kill "$game_tail" "$kern_tail" 2>/dev/null
say "watch: конец"
echo "hulkfall: наблюдение закончено, лог в $OUT"
