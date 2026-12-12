#!/usr/bin/env bash
# qwave-entrypoint — Sovereign 4K GPU Display, Document Studio, AI Control & CDP Orchestrator
set -euo pipefail

export HOME="${HOME:-/home/qwave}"
export XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/tmp/qwave-runtime}"
export XDG_CACHE_HOME="${XDG_CACHE_HOME:-/data/cache}"
mkdir -p "$XDG_RUNTIME_DIR" "$XDG_CACHE_HOME" \
         "${QWAVE_PROFILE_DIR:-/data/profile}" \
         "${QWAVE_DOWNLOAD_DIR:-/data/downloads}" \
         /data/mem8
chmod 700 "$XDG_RUNTIME_DIR"

QWAVE_DISPLAY_MODE="${QWAVE_DISPLAY_MODE:-virtual}"
QWAVE_GPU_MODE="${QWAVE_GPU_MODE:-auto}"
QWAVE_WIDTH="${QWAVE_WIDTH:-3840}"
QWAVE_HEIGHT="${QWAVE_HEIGHT:-2160}"
QWAVE_DEPTH="${QWAVE_DEPTH:-24}"
QWAVE_CDP_PORT="${QWAVE_CDP_PORT:-9223}"
QWAVE_CDP_EXPOSE="${QWAVE_CDP_EXPOSE:-1}"
QWAVE_VNC="${QWAVE_VNC:-1}"
QWAVE_STUDIO_BIND="${QWAVE_BIND:-0.0.0.0:42123}"
QWAVE_CONTROL_BIND="${QWAVE_CONTROL_BIND:-0.0.0.0:42124}"

PIDS=()
cleanup() {
  for pid in "${PIDS[@]:-}"; do
    kill "$pid" 2>/dev/null || true
  done
  wait 2>/dev/null || true
}
trap cleanup EXIT INT TERM

log() {
  printf '[qwave-container] %s\n' "$*" >&2
}

# ── 1. Auto-detect GPU hardware (NVIDIA CDI vs Intel/AMD/ARM Mesa DRI vs Software) ──
detect_gpu_mode() {
  if [ "$QWAVE_GPU_MODE" != "auto" ]; then
    printf '%s' "$QWAVE_GPU_MODE"
    return
  fi
  if [ -e /dev/nvidia0 ] && command -v nvidia-smi >/dev/null 2>&1; then
    printf 'nvidia'
  elif [ -e /dev/dri/renderD128 ] || [ -e /dev/dri/card0 ] || [ -e /dev/dri/card1 ]; then
    printf 'dri'
  else
    printf 'software'
  fi
}

RESOLVED_GPU="$(detect_gpu_mode)"
export QWAVE_GPU_MODE="$RESOLVED_GPU"
log "arch=$(uname -m) display_mode=${QWAVE_DISPLAY_MODE} screen=${QWAVE_WIDTH}x${QWAVE_HEIGHT} gpu=${RESOLVED_GPU}"

# ── 2. Assemble Chromium / Qt6 WebEngine GPU + 4K + CDP flags ──
if [ -z "${QTWEBENGINE_CHROMIUM_FLAGS:-}" ]; then
  FLAGS="--enable-webgl --ignore-gpu-blocklist --autoplay-policy=no-user-gesture-required"
  FLAGS="$FLAGS --enable-features=WebAuthentication,WebAuthenticationConditionalUI,WebAuthenticationPasskeyUpgrade"
  if [ "${QWAVE_NO_SANDBOX:-1}" = "1" ]; then
    FLAGS="$FLAGS --no-sandbox --disable-dev-shm-usage"
  fi
  case "$RESOLVED_GPU" in
    nvidia|dri|vulkan)
      # Align Qt6 Quick RHI (Vulkan) with Chromium ANGLE Vulkan so hardware WebGL2,
      # GPU rasterization, and hardware video decode run on the real GPU (NVIDIA RTX/A6000/Jetson
      # OR Intel/AMD/ARM64 Mesa Vulkan) with zero texture-interop errors even over headless 4K Xvfb!
      export QSG_RHI_BACKEND="${QSG_RHI_BACKEND:-vulkan}"
      FLAGS="$FLAGS --use-gl=angle --use-angle=vulkan --enable-features=Vulkan --enable-gpu-rasterization --enable-accelerated-video-decode"
      ;;
    gl)
      export QSG_RHI_BACKEND="${QSG_RHI_BACKEND:-opengl}"
      FLAGS="$FLAGS --use-gl=desktop --enable-gpu-rasterization --enable-accelerated-video-decode"
      ;;
    *)
      # Clean CPU software fallback (works inside any tight Alpine VM or CI runner without a GPU)
      FLAGS="$FLAGS --disable-gpu --disable-gpu-compositing --enable-unsafe-swiftshader"
      export LIBGL_ALWAYS_SOFTWARE=1
      ;;
  esac
  if [ "${QWAVE_CDP_PORT}" != "0" ] && [ -n "${QWAVE_CDP_PORT}" ]; then
    FLAGS="$FLAGS --remote-debugging-port=${QWAVE_CDP_PORT} --remote-allow-origins=*"
  fi
  export QTWEBENGINE_CHROMIUM_FLAGS="$FLAGS"
fi

# ── 3. Start D-Bus session bus (prevents Qt/Chromium D-Bus warnings & enables clipboard/portals) ──
if [ -z "${DBUS_SESSION_BUS_ADDRESS:-}" ] && command -v dbus-launch >/dev/null 2>&1; then
  eval "$(dbus-launch --sh-syntax)"
  export DBUS_SESSION_BUS_ADDRESS
fi

# ── 4. Start Display Server (Virtual 4K Xvfb + Openbox + Optional VNC/noVNC, OR Host X11/Wayland) ──
case "$QWAVE_DISPLAY_MODE" in
  virtual)
    export DISPLAY=:99
    export QT_QPA_PLATFORM="${QT_QPA_PLATFORM:-xcb}"
    rm -f /tmp/.X99-lock /tmp/.X11-unix/X99
    Xvfb :99 -screen 0 "${QWAVE_WIDTH}x${QWAVE_HEIGHT}x${QWAVE_DEPTH}" \
      -dpi "${QWAVE_DPI:-96}" +extension GLX +extension RANDR +render -noreset &
    PIDS+=($!)

    for _ in $(seq 1 40); do
      if [ -S /tmp/.X11-unix/X99 ]; then break; fi
      sleep 0.1
    done

    # Minimal window manager so resize, fullscreen, dialogs & multi-window work cleanly at 4K
    openbox >/tmp/openbox.log 2>&1 &
    PIDS+=($!)
    sleep 0.2

    if [ "$QWAVE_VNC" = "1" ]; then
      VNC_AUTH=(-nopw)
      if [ -n "${QWAVE_VNC_PASSWORD:-}" ]; then
        mkdir -p "$HOME/.vnc"
        x11vnc -storepasswd "$QWAVE_VNC_PASSWORD" "$HOME/.vnc/passwd" >/dev/null 2>&1
        VNC_AUTH=(-rfbauth "$HOME/.vnc/passwd")
      fi
      x11vnc -display :99 -forever -shared -rfbport 5900 "${VNC_AUTH[@]}" -quiet >/tmp/x11vnc.log 2>&1 &
      PIDS+=($!)
      websockify --web /usr/share/novnc 6080 127.0.0.1:5900 >/tmp/novnc.log 2>&1 &
      PIDS+=($!)
      log "4K virtual display ready on :99 (${QWAVE_WIDTH}x${QWAVE_HEIGHT}) · noVNC http://0.0.0.0:6080/vnc.html?resize=scale"
    else
      log "4K virtual display ready on :99 (${QWAVE_WIDTH}x${QWAVE_HEIGHT}) · headless (VNC disabled)"
    fi
    ;;
  wayland)
    export QT_QPA_PLATFORM="${QT_QPA_PLATFORM:-wayland}"
    log "attaching to host Wayland display (${WAYLAND_DISPLAY:-wayland-0})"
    ;;
  x11)
    export QT_QPA_PLATFORM="${QT_QPA_PLATFORM:-xcb}"
    log "attaching to host X11 display (${DISPLAY:-:0})"
    ;;
  *)
    log "unknown QWAVE_DISPLAY_MODE=${QWAVE_DISPLAY_MODE}; falling back to virtual"
    export DISPLAY=:99
    export QT_QPA_PLATFORM=xcb
    Xvfb :99 -screen 0 "${QWAVE_WIDTH}x${QWAVE_HEIGHT}x${QWAVE_DEPTH}" +extension GLX +extension RANDR +render -noreset &
    PIDS+=($!)
    sleep 0.5
    ;;
esac

# ── 5. Start Qwave Rust Sovereign Studio + Streamable HTTP MCP Server (:42123) ──
INITIAL_DOC="${QWAVE_INITIAL_DOC:-${QWAVE_DEFAULT_FILE:-/usr/share/qwave/README.md}}"
if [ ! -e "$INITIAL_DOC" ]; then
  INITIAL_DOC="/workspace"
fi

export QWAVE_BIND="$QWAVE_STUDIO_BIND"
export QWAVE_STUDIO_MANAGED=1
/usr/local/bin/qwave --server-only "$INITIAL_DOC" >/tmp/qwave-studio.log 2>&1 &
STUDIO_PID=$!
PIDS+=($STUDIO_PID)

for _ in $(seq 1 50); do
  if curl -fsS http://127.0.0.1:42123/api/health >/dev/null 2>&1; then
    break
  fi
  sleep 0.1
done
log "qwave studio & HTTP MCP ready on ${QWAVE_STUDIO_BIND} (POST /mcp, GET /api/health)"

# ── 6. Optional CDP Bridge (:9222 -> loopback :9223) for Playwright / Puppeteer / DevTools ──
if [ "$QWAVE_CDP_EXPOSE" = "1" ] && [ "${QWAVE_CDP_PORT}" != "0" ]; then
  socat TCP-LISTEN:9222,bind=0.0.0.0,fork,reuseaddr "TCP:127.0.0.1:${QWAVE_CDP_PORT}" >/tmp/cdp-socat.log 2>&1 &
  PIDS+=($!)
  log "CDP DevTools bridge listening on 0.0.0.0:9222 -> 127.0.0.1:${QWAVE_CDP_PORT}"
fi

# ── 7. Launch Qwave Qt6 4K GPU Browser + Embedded AI Agent Control Server (:42124) ──
START_URL="${QWAVE_START_URL:-http://127.0.0.1:42123/view?path=${INITIAL_DOC}}"
export QWAVE_CONTROL_BIND
export QWAVE_WIDTH
export QWAVE_HEIGHT

log "launching qwave-qt -> ${START_URL} (control API: ${QWAVE_CONTROL_BIND})"
/usr/local/bin/qwave-qt "$START_URL" &
BROWSER_PID=$!
PIDS+=($BROWSER_PID)

# Wait for browser process; if user passed a custom command, exec it instead
if [ "$#" -gt 0 ]; then
  exec "$@"
fi

wait "$BROWSER_PID"
