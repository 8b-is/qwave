# Qwave Sovereign Linux 4K GPU Container (`amd64` + `arm64`)

A tight, multi-stage Linux container running **Qwave** (zero-dependency Rust sovereign core + multi-tab Qt6 WebEngine browser) with **4K (`3840×2160`) GPU-accelerated rendering**, **complete AI agent control** (MCP HTTP + MCP stdio + Native REST Control API + Chrome DevTools Protocol + Set-of-Marks vision + CLI), and **first-class rendering/extraction** for **Video, Audio, PDF, Markdown, TeX/LaTeX, Office files (`.docx`/`.xlsx`/`.pptx`/`.odt`/`.ods`/`.odp`/`.rtf`/`.csv`), E-books, and 4K Images**.

---

## Architecture

```text
                        ┌──────────────────────────────────────────────────────┐
  AI Agent / Human      │       Qwave Linux Container (amd64 & arm64)          │
  ──────────────────    │                                                      │
  MCP HTTP / Stdio ────▶│ :42123  qwave (Rust sovereign core, zero-dep)        │
  (POST /mcp or --mcp)  │         • Markdown + offline KaTeX + Mermaid + WebGL │
                        │         • Pure-Rust TeX + offline pdflatex PDF       │
  REST Control API ────▶│         • PDF (PDFium + Poppler) + RFC 9110 Range    │
  (curl / qwave-ctl)    │         • Office (LibreOffice headless PDF + Pandoc) │
                        │         • 4K Video (206 Range + FFmpeg WebM fallback)│
  Playwright / CDP ────▶│                                                      │
  (:9222 DevTools)      │ :42124  qwave-qt (Multi-Tab Qt6 WebEngine 6.8.2)     │
                        │         • Native Qt Mouse/Key/Scroll/DOM/Set-of-Marks│
  Live 4K Viewer   ────▶│         • Native 4K PNG/JPEG Capture + printToPdf    │
  (:6080 noVNC / X11)   │         • Rust C ABI egress gate (`qw_egress_permits`)│
                        │                                                      │
                        │ Display : 4K Virtual (3840×2160 Xvfb + Openbox + VNC)│
                        │           OR Host X11 / Wayland passthrough          │
                        │ GPU     : NVIDIA CDI (Vulkan/EGL) · /dev/dri (Mesa)  │
                        │           · Automatic CPU/SwiftShader fallback       │
                        └──────────────────────────────────────────────────────┘
```

## Why `debian:trixie-slim` (Multi-Stage) for `amd64` + `arm64` + Tight VMs?

- **One identical `Dockerfile` for `linux/amd64` AND `linux/arm64`:** Official Arch Linux Docker images are `amd64`-only, whereas `debian:trixie-slim` (~30 MB compressed base) ships the exact same Qt 6.8.2 WebEngine, Mesa 25 Vulkan/VA-API, FFmpeg 7.1, Poppler 25, headless `libreoffice-*-nogui` 26.8, Pandoc, and TeX Live packages natively on **both** `amd64` and `arm64`.
- **Real GPU acceleration across every vendor:** Because the runtime is glibc-based (unlike Alpine musl), **NVIDIA Container Toolkit CDI (`nvidia.com/gpu=all`, RTX / A6000 / Jetson)** works out of the box alongside **Intel / AMD / Apple Silicon VirGL / Raspberry Pi 5 / Mali / Adreno** via `/dev/dri`.
- **Two tight build targets:**
  - `studio` (**default**): Everything included (Browser + AI Control + Video + PDF + Markdown + TeX/LaTeX `pdflatex` + headless LibreOffice + Pandoc). Zero Rust/C++ compilers or LibreOffice desktop GUI packages remain in the runtime image.
  - `slim`: Ultra-tight build without LibreOffice or TeX Live (still includes full 4K GPU browser, AI control, Video, PDF, Markdown, pure-Rust TeX/KaTeX, CSV, and 4K Images).
- **Runs cleanly inside tight Alpine/minimal Linux VMs** (Docker, Podman, containerd/nerdctl, AyeOS Companion VM, Lima, OrbStack, QEMU/KVM) on both x86_64 and ARM64 hosts.

---

## Quick Start

```bash
# 1. Build the default 'studio' image (or use 'build-slim' for the ultra-tight profile)
./container/qwave-container build

# 2. Launch at 4K (3840x2160) — auto-detects NVIDIA GPU, /dev/dri, or CPU fallback
./container/qwave-container up /path/to/your/documents

# 3. Check health, tools, and live GPU WebGL renderer
./container/qwave-container status
./container/qwave-container ctl gpu

# 4. Watch live 4K screen in your browser (optional — disable with QWAVE_VNC=0)
#    http://127.0.0.1:6080/vnc.html?resize=scale

# 5. Or attach directly to your Linux host's native 4K X11/Wayland monitor
xhost +local:docker
./container/qwave-container up-desktop /path/to/your/documents
```

### Multi-Arch Build (`linux/amd64` + `linux/arm64`)

```bash
# Build both architectures from the single Dockerfile using Docker Buildx
QWAVE_PUSH_TAG=ghcr.io/8b-is/qwave:studio ./container/qwave-container build-multiarch
```

---

## Complete AI Agent Control Planes

Every control plane drives the **exact same live 4K Qwave browser session**:

### 1. MCP (Model Context Protocol) — Streamable HTTP & Stdio

- **Streamable HTTP endpoint:** `POST http://127.0.0.1:42123/mcp`
- **Stdio bridge:** `./container/qwave-container mcp` (wraps `docker exec -i qwave-sovereign /usr/local/bin/qwave --mcp`)

Example MCP client config (Antigravity / Claude Code / Codex / OpenCode):

```json
{
  "mcpServers": {
    "qwave-4k": {
      "command": "/path/to/qwave/container/qwave-container",
      "args": ["mcp"]
    }
  }
}
```

Or via Streamable HTTP:

```json
{
  "mcpServers": {
    "qwave-4k-http": {
      "url": "http://127.0.0.1:42123/mcp"
    }
  }
}
```

**Browser, 4K Screen, Media & Document MCP Tools:**

| Tool | Capability |
|---|---|
| `browser_state` | Live active tab, all tabs, 4K viewport/window geometry, zoom %, GPU mode, CDP port, downloads & console counts |
| `browser_tabs` | `list`, `new` (URL or local file), `select`, `close` |
| `browser_navigate` | Navigate to any web URL, search query, or local document (`.md`/`.tex`/`.pdf`/`.docx`/`.xlsx`/`.pptx`/`.mp4`/etc.), or `back`/`forward`/`reload`/`stop` |
| `browser_viewport` | Resize window (`4k`, `1440p`, `1080p`, `portrait-4k`, or custom `width`×`height`), integer `zoom_pct`, `fullscreen`, `chrome_visible` |
| `browser_screenshot` | Native 4K PNG capture (`page` or `window`, optional Set-of-Marks `annotate_marks: true`, optional `save_path`) — returns a **native MCP `image` content block** |
| `browser_dom` | Structured DOM: URL, title, readable text, headings, `<video>`/`<audio>` state, and numbered **Set-of-Marks** elements with integer `(x, y, w, h)` bounding boxes |
| `browser_interact` | Genuine Qt input events & DOM actions: `click` (by `mark_id`, CSS `selector`, `text`, or integer `x`/`y`), `move`, `type`, `key` (incl. shortcuts like `Ctrl+L`, `PageDown`), `scroll`, `wait` |
| `browser_eval` | Evaluate arbitrary JavaScript in any tab and return typed JSON |
| `browser_media` | Control HTML5 `<video>`/`<audio>`: `status`, `play`, `pause`, `toggle`, `seek` (`seek_ms`), `mute`, `unmute`, `volume` (`volume_pct`), `rate` (`rate_pct`), `fullscreen` |
| `browser_print_pdf` | Export current page/document via Chromium/QtWebEngine `printToPdf` |
| `browser_console` | Read (and optionally clear) captured JS console logs and errors |
| `browser_egress` | Query Rust sovereign core Category-A egress allowlist (`qw_egress_permits`) |
| `extract_document` | Extract structured Markdown, plain text, metadata & preview URLs from any supported document |
| `convert_document` | Convert between `pdf`, `html`, `md`, `txt`, `csv`, `png` via LibreOffice / Pandoc / `pdflatex` / Poppler / `qwave_core` |
| `+ MEM|8 & Studio` | `show_markdown`, `surf`, `store_wave`, `recall_waves`, `anchor`, `salience`, `speak`, `listen`, `room_status`, `nomad_mesh`, `agy_omni_k9` |

### 2. Native REST API (`:42124`, also proxied on `:42123/api/agent/*`)

```bash
# Open a document or website at full 4K and capture an annotated Set-of-Marks screenshot
curl -s -X POST http://127.0.0.1:42124/api/agent/navigate \
  -H 'Content-Type: application/json' \
  -d '{"path":"/workspace/paper.tex","wait_ms":5000}'

curl -s -X POST http://127.0.0.1:42124/api/agent/screenshot \
  -H 'Content-Type: application/json' \
  -d '{"scope":"window","annotate_marks":true}' -o shot_4k.png
```

### 3. CLI (`qwave-ctl`)

```bash
./container/qwave-ctl state
./container/qwave-ctl viewport 4k --zoom 100
./container/qwave-ctl open /workspace/report.docx
./container/qwave-ctl dom
./container/qwave-ctl screenshot /tmp/report_4k.png --marks
./container/qwave-ctl click --mark 3
./container/qwave-ctl media play
./container/qwave-ctl convert /workspace/paper.tex pdf /workspace/paper.pdf
```

### 4. Chrome DevTools Protocol (`:9222`)

Playwright, Puppeteer, or any CDP agent can attach directly to `http://127.0.0.1:9222`:

```python
from playwright.sync_api import sync_playwright
with sync_playwright() as p:
    browser = p.chromium.connect_over_cdp("http://127.0.0.1:9222")
    page = browser.contexts[0].pages[0]
    print(page.title())
```

---

## Supported File Formats

| Category | Extensions | 4K Visual Rendering | AI Extraction / Conversion |
|---|---|---|---|
| **Markdown** | `.md`, `.markdown`, `.mdx`, `.txt` | Pure-Rust Sovereign compiler + offline KaTeX + Mermaid + WebGL | Direct text + TOC + HTML/PDF export |
| **TeX / LaTeX** | `.tex`, `.ltx`, `.latex`, `.bib`, `.sty`, `.cls` | Dual-mode: instant pure-Rust KaTeX reflow **AND** offline `pdflatex` PDF dock (`/api/tex/pdf`) | Pure-Rust macro/math parser + PDF/HTML/PNG export |
| **PDF** | `.pdf` | Native PDFium 4K Split/Original viewer + RFC 9110 `206` Range streaming | Poppler (`pdftotext`/`pdfinfo`/`pdftoppm`) + pure-Rust fallback |
| **Office Docs** | `.docx`, `.doc`, `.odt`, `.rtf`, `.ott` | Headless LibreOffice -> cached PDFium 4K Split/Original viewer (`/api/office/pdf`) | Pandoc GFM + Poppler text + PDF/HTML/MD/PNG conversion |
| **Spreadsheets** | `.xlsx`, `.xls`, `.ods`, `.csv`, `.tsv` | LibreOffice PDF preview + pure-Rust RFC 4180 Markdown table renderer | Structured table Markdown + CSV/PDF conversion |
| **Presentations** | `.pptx`, `.ppt`, `.odp`, `.ppsx` | Headless LibreOffice slide deck PDFium 4K viewer | Slide-by-slide Poppler text extraction + PDF/PNG export |
| **Video (4K)** | `.mp4`, `.mkv`, `.webm`, `.mov`, `.avi`, `.m4v`, `.ts`, `.ogv` | HTML5 `<video>` with streaming `206 Partial Content` + automatic FFmpeg WebM fallback (`/api/media/stream`) | `ffprobe` streams/metadata + `browser_media` play/seek/rate control |
| **Audio** | `.wav`, `.mp3`, `.flac`, `.ogg`, `.opus`, `.m4a`, `.aac`, `.8a` | Native `<audio>` + Qwave PhoeniX 768 kHz studio dock | `ffprobe` + PhoeniX sound telemetry |
| **Images (4K+)** | `.png`, `.jpg`, `.jpeg`, `.webp`, `.avif`, `.gif`, `.svg`, `.bmp`, `.tiff` | Full-resolution darkroom image studio + pure-Rust header dimension sniffer | Exact `(w, h)` metadata + direct `/asset` serving |
| **E-Books & Code** | `.epub`, `.json`, `.yaml`, `.toml`, `.xml`, `.rs`, `.py`, `.ts`, `.cpp`, directories | Pandoc e-book reader / line-numbered syntax view / directory atlas | Full text extraction |

---

## Security Posture

- **Loopback-bound by default:** `docker-compose.yml` publishes ports on `127.0.0.1` (`QWAVE_HOST_BIND=127.0.0.1`).
- **Optional Bearer Auth:** Set `QWAVE_API_TOKEN` and `QWAVE_CONTROL_TOKEN` before exposing ports beyond localhost.
- **Optional VNC Auth / Disable:** Set `QWAVE_VNC_PASSWORD=<secret>` or disable VNC completely with `QWAVE_VNC=0`.
- **Non-root Runtime:** Runs as UID `1000` (`qwave`), never root.
- **Sovereign Core Egress Gate:** `libqwave_core.a` (`qw_egress_permits`) is statically linked into `qwave-qt` and queryable at `/api/agent/egress` and via MCP `browser_egress`.
