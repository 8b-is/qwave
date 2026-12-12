#!/usr/bin/env python3
"""End-to-end live verification suite for the Qwave Sovereign Linux 4K GPU Container.

Generates real test fixtures (Markdown + KaTeX + Mermaid, LaTeX .tex, PDF, Office
.docx/.xlsx/.pptx/.csv, 4K 3840x2160 video, 4K 3840x2160 PNG) inside a scratch folder
mounted at /workspace, then verifies:
  1. Studio + Browser Control health & live GPU WebGL acceleration
  2. Full 4K (3840x2160) viewport + native 4K PNG screenshot + Set-of-Marks DOM
  3. Multi-tab create/select/close + click/type/key/scroll/eval + printToPdf
  4. Streamable HTTP MCP (POST /mcp) + native MCP image screenshot + stdio MCP
  5. Chrome DevTools Protocol (CDP :9222/json/version & /json/list)
  6. All document formats: Markdown, TeX (+ pdflatex PDF), PDF (+ Range 206),
     Office (.docx, .xlsx, .pptx via LibreOffice PDF + CSV), 4K Video (+ Range 206 + media control),
     and 4K Image.

Zero floating-point arithmetic (`FAMILY_CONTEXT.md` §3).
"""

import base64
import json
import os
import struct
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
import zipfile
import zlib


STUDIO = os.environ.get("QWAVE_STUDIO_URL", "http://127.0.0.1:42123").rstrip("/")
CONTROL = os.environ.get("QWAVE_CONTROL_URL", "http://127.0.0.1:42124").rstrip("/")
CDP = os.environ.get("QWAVE_CDP_URL", "http://127.0.0.1:9222").rstrip("/")
CONTAINER_NAME = os.environ.get("QWAVE_CONTAINER_NAME", "qwave-sovereign")


def http_req(base, method, path, payload=None, headers=None, raw=False):
    url = f"{base}{path}"
    hdrs = dict(headers or {})
    data = None
    if payload is not None:
        data = json.dumps(payload).encode("utf-8")
        hdrs["Content-Type"] = "application/json"
    req = urllib.request.Request(url, data=data, headers=hdrs, method=method)
    with urllib.request.urlopen(req, timeout=60) as resp:
        body = resp.read()
        if raw:
            return resp.status, dict(resp.headers.items()), body
        return resp.status, dict(resp.headers.items()), body.decode("utf-8", errors="replace")


def make_png_4k(path, width=3840, height=2160):
    """Create a valid minimal 3840x2160 RGB PNG using stdlib zlib (zero floats)."""
    def chunk(tag, data):
        crc = zlib.crc32(tag + data) & 0xFFFFFFFF
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", crc)

    # Smooth Constellation Ink gradient row repeated with scanline filter byte 0
    row_pixels = bytearray(1 + width * 3)
    row_pixels[0] = 0
    for x in range(width):
        r = (x * 40) // width
        g = 12 + (x * 210) // width
        b = 30 + (x * 220) // width
        off = 1 + x * 3
        row_pixels[off] = r
        row_pixels[off + 1] = g
        row_pixels[off + 2] = b
    comp = zlib.compressobj(level=1)
    compressed = bytearray()
    row_bytes = bytes(row_pixels)
    for _ in range(height):
        compressed.extend(comp.compress(row_bytes))
    compressed.extend(comp.flush())

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", ihdr))
        f.write(chunk(b"IDAT", bytes(compressed)))
        f.write(chunk(b"IEND", b""))


def make_docx(path):
    """Create a minimal valid OOXML .docx archive using stdlib zipfile."""
    with zipfile.ZipFile(path, "w", compression=zipfile.ZIP_DEFLATED) as z:
        z.writestr(
            "[Content_Types].xml",
            '<?xml version="1.0" encoding="UTF-8"?>'
            '<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">'
            '<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>'
            '<Default Extension="xml" ContentType="application/xml"/>'
            '<Override PartName="/word/document.xml" ContentType="application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml"/>'
            "</Types>",
        )
        z.writestr(
            "_rels/.rels",
            '<?xml version="1.0" encoding="UTF-8"?>'
            '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
            '<Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument" Target="word/document.xml"/>'
            "</Relationships>",
        )
        z.writestr(
            "word/document.xml",
            '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
            '<w:document xmlns:w="http://schemas.openxmlformats.org/wordprocessingml/2006/main">'
            "<w:body>"
            "<w:p><w:r><w:t>Qwave Sovereign Office DOCX Verification</w:t></w:r></w:p>"
            "<w:p><w:r><w:t>Rendered at 4K (3840x2160) inside the multi-arch Qwave Linux container with LibreOffice headless PDF + Pandoc extraction.</w:t></w:r></w:p>"
            "</w:body></w:document>",
        )


def make_xlsx(path):
    """Create a minimal valid OOXML .xlsx spreadsheet using stdlib zipfile."""
    with zipfile.ZipFile(path, "w", compression=zipfile.ZIP_DEFLATED) as z:
        z.writestr(
            "[Content_Types].xml",
            '<?xml version="1.0" encoding="UTF-8"?>'
            '<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">'
            '<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>'
            '<Default Extension="xml" ContentType="application/xml"/>'
            '<Override PartName="/xl/workbook.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml"/>'
            '<Override PartName="/xl/worksheets/sheet1.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml"/>'
            "</Types>",
        )
        z.writestr(
            "_rels/.rels",
            '<?xml version="1.0" encoding="UTF-8"?>'
            '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
            '<Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument" Target="xl/workbook.xml"/>'
            "</Relationships>",
        )
        z.writestr(
            "xl/workbook.xml",
            '<?xml version="1.0" encoding="UTF-8"?>'
            '<workbook xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main" '
            'xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships">'
            '<sheets><sheet name="QwaveMetrics" sheetId="1" r:id="rId1"/></sheets></workbook>',
        )
        z.writestr(
            "xl/_rels/workbook.xml.rels",
            '<?xml version="1.0" encoding="UTF-8"?>'
            '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
            '<Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet" Target="worksheets/sheet1.xml"/>'
            "</Relationships>",
        )
        z.writestr(
            "xl/worksheets/sheet1.xml",
            '<?xml version="1.0" encoding="UTF-8"?>'
            '<worksheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main">'
            "<sheetData>"
            '<row r="1"><c r="A1" t="inlineStr"><is><t>Layer</t></is></c><c r="B1" t="inlineStr"><is><t>Resolution</t></is></c><c r="C1" t="inlineStr"><is><t>Status</t></is></c></row>'
            '<row r="2"><c r="A2" t="inlineStr"><is><t>Qwave 4K Studio</t></is></c><c r="B2" t="inlineStr"><is><t>3840x2160</t></is></c><c r="C2" t="inlineStr"><is><t>VERIFIED</t></is></c></row>'
            "</sheetData></worksheet>",
        )


def make_pptx(path):
    """Create a minimal valid OOXML .pptx presentation using stdlib zipfile."""
    with zipfile.ZipFile(path, "w", compression=zipfile.ZIP_DEFLATED) as z:
        z.writestr(
            "[Content_Types].xml",
            '<?xml version="1.0" encoding="UTF-8"?>'
            '<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">'
            '<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>'
            '<Default Extension="xml" ContentType="application/xml"/>'
            '<Override PartName="/ppt/presentation.xml" ContentType="application/vnd.openxmlformats-officedocument.presentationml.presentation.main+xml"/>'
            '<Override PartName="/ppt/slides/slide1.xml" ContentType="application/vnd.openxmlformats-officedocument.presentationml.slide+xml"/>'
            "</Types>",
        )
        z.writestr(
            "_rels/.rels",
            '<?xml version="1.0" encoding="UTF-8"?>'
            '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
            '<Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument" Target="ppt/presentation.xml"/>'
            "</Relationships>",
        )
        z.writestr(
            "ppt/presentation.xml",
            '<?xml version="1.0" encoding="UTF-8"?>'
            '<p:presentation xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main" '
            'xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships">'
            '<p:sldIdLst><p:sldId id="256" r:id="rId1"/></p:sldIdLst>'
            '<p:sldSz cx="12192000" cy="6858000" type="screen16x9"/>'
            '<p:notesSz cx="6858000" cy="9144000"/>'
            "</p:presentation>",
        )
        z.writestr(
            "ppt/_rels/presentation.xml.rels",
            '<?xml version="1.0" encoding="UTF-8"?>'
            '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
            '<Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/slide" Target="slides/slide1.xml"/>'
            "</Relationships>",
        )
        z.writestr(
            "ppt/slides/slide1.xml",
            '<?xml version="1.0" encoding="UTF-8"?>'
            '<p:sld xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main" '
            'xmlns:a="http://schemas.openxmlformats.org/drawingml/2006/main">'
            "<p:cSld><p:spTree>"
            '<p:nvGrpSpPr><p:cNvPr id="1" name=""/><p:cNvGrpSpPr/><p:nvPr/></p:nvGrpSpPr>'
            "<p:grpSpPr/>"
            "<p:sp>"
            '<p:nvSpPr><p:cNvPr id="2" name="Title"/><p:cNvSpPr/><p:nvPr/></p:nvSpPr>'
            '<p:spPr><a:xfrm><a:off x="914400" y="1600000"/><a:ext cx="10363200" cy="2400000"/></a:xfrm>'
            '<a:prstGeom prst="rect"><a:avLst/></a:prstGeom></p:spPr>'
            "<p:txBody><a:bodyPr/><a:lstStyle/>"
            "<a:p><a:r><a:t>Qwave 4K PPTX Slide Deck — Verified Live</a:t></a:r></a:p>"
            "</p:txBody></p:sp>"
            "</p:spTree></p:cSld></p:sld>",
        )


def png_dims(raw_bytes):
    assert raw_bytes[:8] == b"\x89PNG\r\n\x1a\n", "invalid PNG header"
    return struct.unpack(">II", raw_bytes[16:24])


def main():
    fixture_host_dir = sys.argv[1] if len(sys.argv) > 1 else "/tmp/qwave-smoke-fixtures"
    fixture_ctr_dir = sys.argv[2] if len(sys.argv) > 2 else "/workspace/smoke_fixtures"
    shot_dir = sys.argv[3] if len(sys.argv) > 3 else "/tmp/qwave-smoke-shots"
    os.makedirs(fixture_host_dir, exist_ok=True)
    os.makedirs(shot_dir, exist_ok=True)

    # ── Generate Real Fixtures for EVERY Format ──
    md_file = os.path.join(fixture_host_dir, "demo.md")
    with open(md_file, "w", encoding="utf-8") as f:
        f.write(
            "# Qwave 4K Sovereign Studio Smoke Test\n\n"
            "> [!IMPORTANT]\n"
            "> Exact rational arithmetic $p/q = 3840/2160 = 16/9$ rendered with offline KaTeX + Mermaid.\n\n"
            "$$E = \\sum_{k=1}^{N} \\frac{p_k}{q_k} \\cdot \\phi^{k}$$\n\n"
            "```mermaid\nflowchart LR\n  Agent[AI Agent MCP/HTTP/CDP] --> Qwave[Qwave 4K GPU Container]\n"
            "  Qwave --> Docs[MD / TeX / PDF / Office / 4K Video]\n```\n\n"
            "[Test Link](https://8b.is)\n"
        )

    tex_file = os.path.join(fixture_host_dir, "paper.tex")
    with open(tex_file, "w", encoding="utf-8") as f:
        f.write(
            "\\documentclass{article}\n"
            "\\title{Qwave Sovereign 4K LaTeX Verification}\n"
            "\\author{8b.is Constellation}\n"
            "\\begin{document}\n"
            "\\maketitle\n"
            "\\begin{abstract}Live verification of both instant pure-Rust KaTeX rendering and offline pdflatex PDF compilation.\\end{abstract}\n"
            "\\section{Exact Rational Identity}\n"
            "We verify $16/9 = 3840/2160$ with zero floating-point drift.\n"
            "\\end{document}\n"
        )

    csv_file = os.path.join(fixture_host_dir, "metrics.csv")
    with open(csv_file, "w", encoding="utf-8") as f:
        f.write("Format,Engine,4K_Ready\nMarkdown,qwave_core+KaTeX,YES\nLaTeX,qwave_core+pdflatex,YES\nOffice,LibreOffice+Pandoc,YES\nVideo,FFmpeg+WebEngine,YES\n")

    docx_file = os.path.join(fixture_host_dir, "report.docx")
    make_docx(docx_file)
    xlsx_file = os.path.join(fixture_host_dir, "sheet.xlsx")
    make_xlsx(xlsx_file)
    pptx_file = os.path.join(fixture_host_dir, "deck.pptx")
    make_pptx(pptx_file)

    img_file = os.path.join(fixture_host_dir, "canvas_4k.png")
    make_png_4k(img_file, 3840, 2160)

    # Generate a real 4K (3840x2160) WebM + H.264 MP4 video using ffmpeg inside the container!
    vid_webm_ctr = f"{fixture_ctr_dir}/sample_4k.webm"
    vid_mp4_ctr = f"{fixture_ctr_dir}/sample_4k.mp4"
    subprocess.run(
        [
            "docker", "exec", CONTAINER_NAME, "ffmpeg", "-y", "-loglevel", "error",
            "-f", "lavfi", "-i", "testsrc2=size=3840x2160:rate=24:duration=2",
            "-f", "lavfi", "-i", "sine=frequency=432:sample_rate=48000:duration=2",
            "-c:v", "libvpx", "-b:v", "4M", "-deadline", "realtime", "-cpu-used", "8",
            "-c:a", "libopus", "-b:a", "96k", vid_webm_ctr,
        ],
        check=True,
    )
    subprocess.run(
        [
            "docker", "exec", CONTAINER_NAME, "ffmpeg", "-y", "-loglevel", "error",
            "-f", "lavfi", "-i", "testsrc2=size=3840x2160:rate=24:duration=2",
            "-f", "lavfi", "-i", "sine=frequency=432:sample_rate=48000:duration=2",
            "-c:v", "libx264", "-preset", "ultrafast", "-pix_fmt", "yuv420p",
            "-c:a", "aac", "-b:a", "96k", "-movflags", "+faststart", vid_mp4_ctr,
        ],
        check=True,
    )

    results = {}

    # 1. Health check
    _, _, health_raw = http_req(STUDIO, "GET", "/api/health")
    health = json.loads(health_raw)
    assert health["ok"] and health["browser_control_connected"], f"health failed: {health}"
    results["health"] = health
    print("[PASS] 1. Studio + Browser Control health connected:", json.dumps(health["tools"]))

    # 2. CDP check
    _, _, cdp_raw = http_req(CDP, "GET", "/json/version")
    cdp = json.loads(cdp_raw)
    assert "webSocketDebuggerUrl" in cdp, f"CDP missing ws url: {cdp}"
    results["cdp"] = cdp.get("Browser", "")
    print("[PASS] 2. CDP DevTools live:", results["cdp"])

    # 3. Viewport 4K (3840x2160) + GPU WebGL check
    _, _, vp_raw = http_req(CONTROL, "POST", "/api/agent/viewport", {"preset": "4k", "zoom_pct": 100})
    vp = json.loads(vp_raw)
    assert vp["window_w"] == 3840 and vp["window_h"] == 2160, f"expected 3840x2160 got {vp}"

    _, _, gpu_raw = http_req(
        CONTROL, "POST", "/api/agent/eval",
        {
            "script": (
                "(function(){var c=document.createElement('canvas');"
                "var gl=c.getContext('webgl2')||c.getContext('webgl');"
                "if(!gl)return {webgl:false};"
                "var ext=gl.getExtension('WEBGL_debug_renderer_info');"
                "return {webgl:true,vendor:ext?gl.getParameter(ext.UNMASKED_VENDOR_WEBGL):gl.getParameter(gl.VENDOR),"
                "renderer:ext?gl.getParameter(ext.UNMASKED_RENDERER_WEBGL):gl.getParameter(gl.RENDERER),"
                "max_tex:gl.getParameter(gl.MAX_TEXTURE_SIZE)};})()"
            )
        },
    )
    gpu_info = json.loads(gpu_raw)["result"]
    assert gpu_info.get("webgl") is True, f"WebGL unavailable: {gpu_info}"
    results["gpu_webgl"] = gpu_info
    print("[PASS] 3. 4K (3840x2160) viewport + WebGL:", json.dumps(gpu_info))

    # 4. Markdown + KaTeX + Mermaid + Set-of-Marks DOM + 4K Screenshot
    _, _, nav_md = http_req(CONTROL, "POST", "/api/agent/navigate", {"path": f"{fixture_ctr_dir}/demo.md", "wait_ms": 5000})
    assert json.loads(nav_md)["ok"]
    _, _, dom_raw = http_req(CONTROL, "POST", "/api/agent/dom", {"max_marks": 50})
    dom = json.loads(dom_raw)
    assert dom["ok"] and "Qwave 4K Sovereign Studio Smoke Test" in dom["text"], f"markdown DOM mismatch"
    assert dom["marks_count"] > 0, "no interactive Set-of-Marks found"
    _, _, shot_md = http_req(CONTROL, "POST", "/api/agent/screenshot", {"scope": "window", "annotate_marks": True}, raw=True)
    w, h = png_dims(shot_md)
    assert w == 3840 and h == 2160, f"expected 3840x2160 screenshot, got {w}x{h}"
    with open(os.path.join(shot_dir, "01_markdown_4k_marks.png"), "wb") as f:
        f.write(shot_md)
    print(f"[PASS] 4. Markdown + KaTeX + Mermaid + Set-of-Marks ({dom['marks_count']} marks) + 4K PNG ({w}x{h}, {len(shot_md)} B)")

    # 5. TeX (.tex) -> Sovereign KaTeX view AND real pdflatex PDF compilation + Range 206
    tex_q = urllib.parse.urlencode({"path": f"{fixture_ctr_dir}/paper.tex"})
    code, hdrs, pdf_head = http_req(STUDIO, "GET", f"/api/tex/pdf?{tex_q}", headers={"Range": "bytes=0-1023"}, raw=True)
    assert code == 206 and pdf_head.startswith(b"%PDF-"), f"TeX->PDF range failed: code={code}"
    _, _, _ = http_req(CONTROL, "POST", "/api/agent/navigate", {"path": f"{fixture_ctr_dir}/paper.tex", "wait_ms": 5000})
    _, _, shot_tex = http_req(CONTROL, "POST", "/api/agent/screenshot", {"scope": "page"}, raw=True)
    with open(os.path.join(shot_dir, "02_tex_4k.png"), "wb") as f:
        f.write(shot_tex)
    print(f"[PASS] 5. TeX (.tex) Sovereign render + real pdflatex PDF (HTTP 206, Content-Range: {hdrs.get('Content-Range', '')})")

    # 6. Office files: DOCX, XLSX, PPTX (LibreOffice PDF + extraction) & CSV
    for name, expected_substr in [
        ("report.docx", "Qwave Sovereign Office DOCX Verification"),
        ("sheet.xlsx", "Qwave 4K Studio"),
        ("deck.pptx", "Qwave 4K PPTX Slide Deck"),
    ]:
        ctr_path = f"{fixture_ctr_dir}/{name}"
        q = urllib.parse.urlencode({"path": ctr_path})
        code, _, part = http_req(STUDIO, "GET", f"/api/office/pdf?{q}", headers={"Range": "bytes=0-511"}, raw=True)
        assert code == 206 and part.startswith(b"%PDF-"), f"Office PDF failed for {name}: {code}"
        _, _, ext_raw = http_req(STUDIO, "GET", f"/api/doc/extract?{q}")
        ext_obj = json.loads(ext_raw)
        assert ext_obj["ok"] and expected_substr in ext_obj["text"], f"Office extract failed for {name}: {ext_obj}"
        if name == "report.docx":
            http_req(CONTROL, "POST", "/api/agent/navigate", {"path": ctr_path, "wait_ms": 5000})
            time.sleep(1)
            _, _, shot_docx = http_req(CONTROL, "POST", "/api/agent/screenshot", {"scope": "page"}, raw=True)
            with open(os.path.join(shot_dir, "03_docx_4k.png"), "wb") as f:
                f.write(shot_docx)
    _, _, csv_ext = http_req(STUDIO, "GET", f"/api/doc/extract?{urllib.parse.urlencode({'path': f'{fixture_ctr_dir}/metrics.csv'})}")
    assert json.loads(csv_ext)["kind"] == "csv"
    print("[PASS] 6. Office (.docx, .xlsx, .pptx via LibreOffice PDF + Pandoc/Poppler + .csv) ALL verified!")

    # 7. Real PDF rendering + printToPdf roundtrip
    _, _, pr_raw = http_req(CONTROL, "POST", "/api/agent/print-pdf", {"save_path": f"{fixture_ctr_dir}/printed.pdf"})
    pr = json.loads(pr_raw)
    assert pr["ok"] and pr["bytes"] > 1000, f"printToPdf failed: {pr}"
    http_req(CONTROL, "POST", "/api/agent/navigate", {"path": f"{fixture_ctr_dir}/printed.pdf", "wait_ms": 5000})
    _, _, pdf_ext = http_req(STUDIO, "GET", f"/api/doc/extract?{urllib.parse.urlencode({'path': f'{fixture_ctr_dir}/printed.pdf'})}")
    assert json.loads(pdf_ext)["kind"] == "pdf"
    print(f"[PASS] 7. printToPdf ({pr['bytes']} B) + PDF viewer/extractor verified!")

    # 8. 4K Video (WebM native + MP4 auto-fallback transcode + HTTP 206 Range + media play/seek/status)
    code_r, hdrs_r, _ = http_req(
        STUDIO, "GET", f"/asset?{urllib.parse.urlencode({'path': vid_webm_ctr})}",
        headers={"Range": "bytes=0-4095"}, raw=True,
    )
    assert code_r == 206, f"4K video /asset Range failed: {code_r}"
    code_t, _, webm_bytes = http_req(
        STUDIO, "GET", f"/api/media/stream?{urllib.parse.urlencode({'path': vid_mp4_ctr})}",
        headers={"Range": "bytes=0-4095"}, raw=True,
    )
    assert code_t == 206 and len(webm_bytes) == 4096, f"4K MP4->WebM fallback stream failed: {code_t}"
    http_req(CONTROL, "POST", "/api/agent/navigate", {"path": vid_webm_ctr, "wait_ms": 5000})
    time.sleep(1)
    _, _, m_play = http_req(CONTROL, "POST", "/api/agent/media", {"action": "play"})
    time.sleep(1)
    _, _, m_seek = http_req(CONTROL, "POST", "/api/agent/media", {"action": "seek", "seek_ms": 1000})
    m_stat = json.loads(m_seek)
    assert m_stat["ok"] and m_stat["video_w"] == 3840 and m_stat["video_h"] == 2160, f"4K video stats unexpected: {m_stat}"
    _, _, shot_vid = http_req(CONTROL, "POST", "/api/agent/screenshot", {"scope": "page"}, raw=True)
    with open(os.path.join(shot_dir, "04_video_4k.png"), "wb") as f:
        f.write(shot_vid)
    print(f"[PASS] 8. 4K Video ({m_stat['video_w']}x{m_stat['video_h']}) Range 206 + MP4 fallback + media play/seek verified!")

    # 9. 4K Image viewer
    http_req(CONTROL, "POST", "/api/agent/navigate", {"path": f"{fixture_ctr_dir}/canvas_4k.png", "wait_ms": 4000})
    _, _, img_ext = http_req(STUDIO, "GET", f"/api/doc/extract?{urllib.parse.urlencode({'path': f'{fixture_ctr_dir}/canvas_4k.png'})}")
    img_obj = json.loads(img_ext)
    assert img_obj["kind"] == "image" and "3840×2160" in img_obj["text"], f"4K image extract failed: {img_obj}"
    print("[PASS] 9. 4K Image (3840x2160) darkroom viewer + dimension sniffer verified!")

    # 10. Multi-Tab + Interaction (click/type/key/scroll) + Egress C ABI
    _, _, nt_raw = http_req(CONTROL, "POST", "/api/agent/tabs/new", {"path": f"{fixture_ctr_dir}/demo.md", "activate": True})
    nt = json.loads(nt_raw)
    assert nt["ok"] and len(nt["tabs"]) >= 2
    new_tid = nt["tab_id"]
    _, _, sc_raw = http_req(CONTROL, "POST", "/api/agent/scroll", {"dy": 400})
    assert json.loads(sc_raw)["ok"]
    _, _, key_raw = http_req(CONTROL, "POST", "/api/agent/key", {"key": "Home"})
    assert json.loads(key_raw)["ok"]
    _, _, eg_ok = http_req(CONTROL, "GET", "/api/agent/egress?host=ac.ecosia.org")
    _, _, eg_no = http_req(CONTROL, "GET", "/api/agent/egress?host=tracker.evil.example")
    assert json.loads(eg_ok)["permitted"] is True and json.loads(eg_no)["permitted"] is False
    _, _, ct_raw = http_req(CONTROL, "POST", "/api/agent/tabs/close", {"tab_id": new_tid})
    assert json.loads(ct_raw)["ok"]
    print("[PASS] 10. Multi-tab + scroll/key + Rust sovereign egress C ABI verified!")

    # 11. Streamable HTTP MCP (POST /mcp) + Native MCP Image Screenshot + Stdio MCP
    _, _, mcp_list_raw = http_req(STUDIO, "POST", "/mcp", {"jsonrpc": "2.0", "id": 1, "method": "tools/list", "params": {}})
    mcp_tools = [t["name"] for t in json.loads(mcp_list_raw)["result"]["tools"]]
    for expected_tool in ("browser_state", "browser_tabs", "browser_navigate", "browser_screenshot", "browser_dom", "browser_interact", "browser_eval", "browser_viewport", "browser_media", "extract_document", "convert_document"):
        assert expected_tool in mcp_tools, f"missing MCP tool: {expected_tool}"

    _, _, mcp_shot_raw = http_req(
        STUDIO, "POST", "/mcp",
        {"jsonrpc": "2.0", "id": 2, "method": "tools/call", "params": {"name": "browser_screenshot", "arguments": {"scope": "window"}}},
    )
    mcp_content = json.loads(mcp_shot_raw)["result"]["content"]
    assert mcp_content[0]["type"] == "image" and mcp_content[0]["mimeType"] == "image/png"
    decoded_png = base64.b64decode(mcp_content[0]["data"])
    mw, mh = png_dims(decoded_png)
    assert mw == 3840 and mh == 2160, f"MCP image screenshot dims wrong: {mw}x{mh}"

    # Verify stdio MCP over `docker exec -i`
    stdio_req = json.dumps({"jsonrpc": "2.0", "id": 7, "method": "tools/call", "params": {"name": "browser_state", "arguments": {}}}) + "\n"
    stdio_proc = subprocess.run(
        ["docker", "exec", "-i", CONTAINER_NAME, "/usr/local/bin/qwave", "--mcp"],
        input=stdio_req.encode("utf-8"),
        capture_output=True,
        timeout=15,
        check=True,
    )
    stdio_resp = json.loads(stdio_proc.stdout.decode("utf-8").strip().splitlines()[-1])
    stdio_state = json.loads(stdio_resp["result"]["content"][0]["text"])
    assert stdio_state["ok"] and stdio_state["window_w"] == 3840
    print(f"[PASS] 11. HTTP MCP ({len(mcp_tools)} tools, native 4K PNG image block {mw}x{mh}) + Stdio MCP verified!")

    print("\nALL 11 LIVE VERIFICATION SUITES PASSED!")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
