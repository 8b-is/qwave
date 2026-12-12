# syntax=docker/dockerfile:1.7
# Qwave Sovereign Linux 4K GPU Container — Single Multi-Arch Dockerfile (linux/amd64 + linux/arm64)
#
# Targets:
#   --target slim   : Ultra-tight 4K GPU browser + AI Control (MCP/HTTP/CDP) + Video + PDF + Markdown + pure-Rust TeX/CSV/Image
#   --target studio : (Default) Adds headless LibreOffice (DOCX/XLSX/PPTX/ODT/ODS/ODP/RTF), Pandoc, and offline LaTeX (pdflatex)
#
# Build (native arch):
#   docker build -f container/Dockerfile -t qwave:studio .
# Build (multi-arch amd64 + arm64):
#   docker buildx build --platform linux/amd64,linux/arm64 -f container/Dockerfile -t qwave:studio .

# ── Stage 1: Zero-Dependency Rust Sovereign Core (`qwave` + `libqwave_core.a`) ──
FROM rust:slim-trixie AS rust-builder
WORKDIR /src

# Copy only the minimal files required for compiling core/ (including embedded KaTeX/Mermaid assets)
COPY core/ /src/core/
COPY docs/favicon.svg /src/docs/favicon.svg
COPY README.md /src/README.md
COPY Packages/QwaveKit/Sources/BrowserCore/Resources/markdown/ \
     /src/Packages/QwaveKit/Sources/BrowserCore/Resources/markdown/

WORKDIR /src/core
RUN cargo build --release --lib --bin qwave --bin qwave-inspect && \
    strip target/release/qwave target/release/qwave-inspect

# ── Stage 2: Native Qt6 WebEngine Browser + Embedded AI Agent Control Plane ──
FROM debian:trixie-slim AS qt-builder
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      g++ make pkg-config \
      qt6-base-dev qt6-webengine-dev && \
    rm -rf /var/lib/apt/lists/*

WORKDIR /src
COPY core/include/ /src/core/include/
COPY qt/ /src/qt/
COPY --from=rust-builder /src/core/target/release/libqwave_core.a /src/core/target/release/libqwave_core.a

WORKDIR /src/qt
RUN make RUST_STATICLIB=/src/core/target/release/libqwave_core.a && \
    strip qwave-qt

# ── Stage 3: Tight Multi-Arch OS Base (`slim-base`, cached independently of app binaries) ──
FROM debian:trixie-slim AS slim-base
ENV DEBIAN_FRONTEND=noninteractive

# Core Qt6 WebEngine + GPU (GLVND/Vulkan/Mesa/VA-API) + 4K Virtual Display + VNC/noVNC + Media/PDF + X11 Agent Tools
RUN apt-get update && apt-get install -y --no-install-recommends \
      ca-certificates curl tini socat dbus-x11 procps python3 \
      libqt6webenginewidgets6 libqt6webenginecore6 libqt6widgets6 \
      libqt6network6 libqt6opengl6 libqt6gui6 libqt6core6t64 \
      libqt6printsupport6 libqt6webchannel6 \
      qt6-qpa-plugins qt6-wayland \
      libegl1 libgl1 libgles2 libglx0 libvulkan1 \
      libegl-mesa0 libgl1-mesa-dri mesa-vulkan-drivers mesa-va-drivers \
      mesa-utils vulkan-tools \
      xvfb openbox x11vnc websockify novnc xdotool xclip \
      ffmpeg poppler-utils \
      libasound2t64 libpulse0 pipewire-audio-client-libraries \
      fonts-dejavu-core fonts-liberation fonts-jetbrains-mono \
      fonts-noto-core fonts-noto-color-emoji && \
    if [ "$(dpkg --print-architecture)" = "amd64" ]; then \
      apt-get install -y --no-install-recommends intel-media-va-driver || true; \
    fi && \
    apt-get clean && \
    rm -rf /var/lib/apt/lists/* /usr/share/doc/* /usr/share/man/* /usr/share/info/*

# Non-root sovereign runtime user (UID 1000, in video/render/audio groups for GPU & audio passthrough)
RUN groupadd -g 1000 qwave && \
    useradd -m -u 1000 -g 1000 -G video,audio -s /bin/bash qwave && \
    (getent group render >/dev/null || groupadd -r render) && \
    usermod -aG render qwave && \
    mkdir -p /workspace /data/profile /data/mem8 /data/downloads /data/cache /usr/share/qwave /tmp/.X11-unix && \
    chmod 1777 /tmp/.X11-unix && \
    chown -R qwave:qwave /workspace /data /usr/share/qwave

ENV HOME=/home/qwave \
    LANG=C.UTF-8 \
    LC_ALL=C.UTF-8 \
    XDG_CACHE_HOME=/data/cache \
    XDG_DATA_HOME=/data \
    QWAVE_BIN=/usr/local/bin/qwave \
    QWAVE_ICON_PATH=/usr/share/qwave/favicon.svg \
    QWAVE_DEFAULT_FILE=/usr/share/qwave/README.md \
    QWAVE_PROFILE_DIR=/data/profile \
    QWAVE_DOWNLOAD_DIR=/data/downloads \
    QWAVE_STUDIO_URL=http://127.0.0.1:42123 \
    QWAVE_CONTROL_URL=http://127.0.0.1:42124 \
    QWAVE_BIND=0.0.0.0:42123 \
    QWAVE_CONTROL_BIND=0.0.0.0:42124 \
    QWAVE_DISPLAY_MODE=virtual \
    QWAVE_GPU_MODE=auto \
    QWAVE_WIDTH=3840 \
    QWAVE_HEIGHT=2160 \
    QWAVE_ZOOM_PCT=100 \
    QWAVE_CDP_PORT=9223 \
    QWAVE_CDP_EXPOSE=1 \
    QWAVE_VNC=1 \
    QWAVE_NO_SANDBOX=1 \
    NVIDIA_VISIBLE_DEVICES=all \
    NVIDIA_DRIVER_CAPABILITIES=all

WORKDIR /workspace

# 42123: Qwave Studio + Streamable HTTP MCP (/mcp) + Document API
# 42124: Native Qt6 AI Agent Control REST API
# 9222 : Chrome DevTools Protocol (CDP)
# 6080 : noVNC live 4K web viewer
# 5900 : Raw VNC
EXPOSE 42123 42124 9222 6080 5900

HEALTHCHECK --interval=10s --timeout=5s --start-period=15s --retries=6 \
  CMD curl -fsS http://127.0.0.1:42123/api/health >/dev/null && curl -fsS http://127.0.0.1:42124/api/agent/health >/dev/null

ENTRYPOINT ["/usr/bin/tini", "--", "/usr/local/bin/qwave-entrypoint"]

# ── Target `slim`: Ultra-Tight 4K GPU Browser + AI Control + Video + PDF + Markdown + pure-Rust TeX ──
FROM slim-base AS slim
COPY --from=rust-builder /src/core/target/release/qwave /usr/local/bin/qwave
COPY --from=rust-builder /src/core/target/release/qwave-inspect /usr/local/bin/qwave-inspect
COPY --from=qt-builder /src/qt/qwave-qt /usr/local/bin/qwave-qt
COPY docs/favicon.svg /usr/share/qwave/favicon.svg
COPY README.md /usr/share/qwave/README.md
COPY container/entrypoint.sh /usr/local/bin/qwave-entrypoint
COPY container/qwave-ctl /usr/local/bin/qwave-ctl
RUN chmod 755 /usr/local/bin/qwave /usr/local/bin/qwave-inspect /usr/local/bin/qwave-qt \
              /usr/local/bin/qwave-entrypoint /usr/local/bin/qwave-ctl
USER qwave

# ── Stage 4: Complete Document Studio Base (`studio-base`, cached independently of app binaries) ──
# Adds headless LibreOffice (DOCX/DOC/ODT/RTF/XLSX/XLS/ODS/PPTX/PPT/ODP),
# Pandoc (EPUB/DOCX/RST/Org -> GFM), and offline LaTeX (pdflatex + math/science).
FROM slim-base AS studio-base
ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y --no-install-recommends \
      libreoffice-writer-nogui \
      libreoffice-calc-nogui \
      libreoffice-impress-nogui \
      pandoc \
      texlive-latex-base \
      texlive-latex-recommended \
      texlive-fonts-recommended \
      texlive-science && \
    apt-get clean && \
    rm -rf /var/lib/apt/lists/* /usr/share/doc/* /usr/share/man/* /usr/share/info/*

# ── Target `studio` (Default): Complete 4K GPU Sovereign Browser + All-Format Studio ──
FROM studio-base AS studio
COPY --from=rust-builder /src/core/target/release/qwave /usr/local/bin/qwave
COPY --from=rust-builder /src/core/target/release/qwave-inspect /usr/local/bin/qwave-inspect
COPY --from=qt-builder /src/qt/qwave-qt /usr/local/bin/qwave-qt
COPY docs/favicon.svg /usr/share/qwave/favicon.svg
COPY README.md /usr/share/qwave/README.md
COPY container/entrypoint.sh /usr/local/bin/qwave-entrypoint
COPY container/qwave-ctl /usr/local/bin/qwave-ctl
RUN chmod 755 /usr/local/bin/qwave /usr/local/bin/qwave-inspect /usr/local/bin/qwave-qt \
              /usr/local/bin/qwave-entrypoint /usr/local/bin/qwave-ctl
USER qwave
