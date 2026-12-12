//! Sovereign Office, Spreadsheet, Presentation, E-book, Image & Range Engine (`qwave_core::office`).
//!
//! Zero-dependency, zero-float pure-Rust document classification, RFC 4180 CSV/TSV table
//! parsing, image dimension sniffing, RFC 9110 HTTP byte-range parsing, and Sovereign
//! Studio Markdown composition for Office files (`.docx`, `.doc`, `.odt`, `.rtf`, `.xlsx`,
//! `.xls`, `.ods`, `.csv`, `.tsv`, `.pptx`, `.ppt`, `.odp`), e-books (`.epub`), and 4K
//! raster/vector images.

use crate::tex_pdf::{is_audio_extension, is_pdf_extension, is_tex_extension, is_video_extension};

/// High-level document category recognized by Qwave Studio and its AI agent tools.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum DocumentKind {
    Markdown,
    Tex,
    Pdf,
    WordDoc,
    Spreadsheet,
    Csv,
    Presentation,
    Ebook,
    Image,
    Video,
    Audio,
    Html,
    CodeOrText,
}

impl DocumentKind {
    pub fn as_str(self) -> &'static str {
        match self {
            Self::Markdown => "markdown",
            Self::Tex => "tex",
            Self::Pdf => "pdf",
            Self::WordDoc => "office_document",
            Self::Spreadsheet => "office_spreadsheet",
            Self::Csv => "csv",
            Self::Presentation => "office_presentation",
            Self::Ebook => "ebook",
            Self::Image => "image",
            Self::Video => "video",
            Self::Audio => "audio",
            Self::Html => "html",
            Self::CodeOrText => "code_or_text",
        }
    }

    pub fn icon(self) -> &'static str {
        match self {
            Self::Markdown => "📝",
            Self::Tex => "∑",
            Self::Pdf => "📄",
            Self::WordDoc => "📘",
            Self::Spreadsheet | Self::Csv => "📊",
            Self::Presentation => "📽️",
            Self::Ebook => "📚",
            Self::Image => "🖼️",
            Self::Video => "🎬",
            Self::Audio => "🎵",
            Self::Html => "🌐",
            Self::CodeOrText => "💻",
        }
    }

    pub fn is_libreoffice_convertible(self) -> bool {
        matches!(
            self,
            Self::WordDoc | Self::Spreadsheet | Self::Presentation
        )
    }
}

fn norm_ext(ext: &str) -> String {
    ext.trim().trim_start_matches('.').to_ascii_lowercase()
}

/// Returns `true` for word-processor Office documents (`.docx`, `.doc`, `.odt`, `.rtf`, `.ott`, `.fodt`).
pub fn is_word_extension(ext: &str) -> bool {
    matches!(
        norm_ext(ext).as_str(),
        "docx" | "doc" | "docm" | "dotx" | "odt" | "ott" | "fodt" | "rtf" | "abw" | "wps"
    )
}

/// Returns `true` for spreadsheet Office documents (`.xlsx`, `.xls`, `.ods`, `.xlsm`, `.xlsb`, `.fods`).
pub fn is_spreadsheet_extension(ext: &str) -> bool {
    matches!(
        norm_ext(ext).as_str(),
        "xlsx" | "xls" | "xlsm" | "xlsb" | "ods" | "ots" | "fods"
    )
}

/// Returns `true` for delimited text spreadsheets (`.csv`, `.tsv`).
pub fn is_csv_extension(ext: &str) -> bool {
    matches!(norm_ext(ext).as_str(), "csv" | "tsv")
}

/// Returns `true` for presentation Office documents (`.pptx`, `.ppt`, `.odp`, `.ppsx`, `.fodp`).
pub fn is_presentation_extension(ext: &str) -> bool {
    matches!(
        norm_ext(ext).as_str(),
        "pptx" | "ppt" | "pptm" | "ppsx" | "odp" | "otp" | "fodp"
    )
}

/// Returns `true` for any Office document (Word, Spreadsheet, Presentation, or CSV/TSV).
pub fn is_office_extension(ext: &str) -> bool {
    is_word_extension(ext)
        || is_spreadsheet_extension(ext)
        || is_presentation_extension(ext)
        || is_csv_extension(ext)
}

/// Returns `true` for e-book files (`.epub`).
pub fn is_ebook_extension(ext: &str) -> bool {
    matches!(norm_ext(ext).as_str(), "epub")
}

/// Returns `true` for raster and vector image formats supported by the 4K viewer.
pub fn is_image_extension(ext: &str) -> bool {
    matches!(
        norm_ext(ext).as_str(),
        "png"
            | "jpg"
            | "jpeg"
            | "webp"
            | "avif"
            | "gif"
            | "svg"
            | "bmp"
            | "ico"
            | "tif"
            | "tiff"
    )
}

/// Classify a file extension into a `DocumentKind`.
pub fn classify_extension(ext: &str) -> DocumentKind {
    let e = norm_ext(ext);
    if is_pdf_extension(&e) {
        DocumentKind::Pdf
    } else if is_tex_extension(&e) {
        DocumentKind::Tex
    } else if is_word_extension(&e) {
        DocumentKind::WordDoc
    } else if is_spreadsheet_extension(&e) {
        DocumentKind::Spreadsheet
    } else if is_csv_extension(&e) {
        DocumentKind::Csv
    } else if is_presentation_extension(&e) {
        DocumentKind::Presentation
    } else if is_ebook_extension(&e) {
        DocumentKind::Ebook
    } else if is_image_extension(&e) {
        DocumentKind::Image
    } else if is_video_extension(&e) {
        DocumentKind::Video
    } else if is_audio_extension(&e) {
        DocumentKind::Audio
    } else if matches!(e.as_str(), "html" | "htm" | "xhtml") {
        DocumentKind::Html
    } else if matches!(
        e.as_str(),
        "md" | "markdown" | "mdown" | "mkd" | "mdx" | "txt" | ""
    ) {
        DocumentKind::Markdown
    } else {
        DocumentKind::CodeOrText
    }
}

/// Parse an RFC 9110 `Range` header (`bytes=start-end`, `bytes=start-`, `bytes=-suffix`)
/// against `total_len` using checked integer arithmetic.
/// Returns inclusive `(start, end)` bounds when satisfiable, or `None` if invalid/unsatisfiable.
pub fn parse_byte_range(range_header: &str, total_len: u64) -> Option<(u64, u64)> {
    if total_len == 0 {
        return None;
    }
    let trimmed = range_header.trim();
    let spec = trimmed
        .strip_prefix("bytes=")
        .or_else(|| trimmed.strip_prefix("BYTES="))?;
    // Handle single range (first range spec before any comma).
    let first = spec.split(',').next()?.trim();
    let (start_s, end_s) = first.split_once('-')?;
    let start_s = start_s.trim();
    let end_s = end_s.trim();

    if start_s.is_empty() {
        // Suffix byte range: bytes=-N (last N bytes)
        let suffix_len: u64 = end_s.parse().ok()?;
        if suffix_len == 0 {
            return None;
        }
        let start = total_len.saturating_sub(suffix_len);
        let end = total_len - 1;
        return Some((start, end));
    }

    let start: u64 = start_s.parse().ok()?;
    if start >= total_len {
        return None;
    }
    if end_s.is_empty() {
        return Some((start, total_len - 1));
    }
    let requested_end: u64 = end_s.parse().ok()?;
    if requested_end < start {
        return None;
    }
    let end = requested_end.min(total_len - 1);
    Some((start, end))
}

/// Parsed delimited table (CSV / TSV) with bounded row/column capture.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct ParsedTable {
    pub rows: Vec<Vec<String>>,
    pub total_rows: usize,
    pub max_cols: usize,
    pub truncated: bool,
}

/// Pure-Rust RFC 4180 CSV/TSV parser with bounded memory (C64 discipline).
pub fn parse_delimited_table(
    input: &str,
    delimiter: char,
    max_rows: usize,
    max_cols: usize,
) -> ParsedTable {
    let mut rows: Vec<Vec<String>> = Vec::new();
    let mut current_row: Vec<String> = Vec::new();
    let mut field = String::new();
    let mut in_quotes = false;
    let mut total_rows = 0usize;
    let mut observed_cols = 0usize;
    let mut truncated = false;

    let chars: Vec<char> = input.chars().collect();
    let mut i = 0usize;
    let len = chars.len();

    let flush_row = |rows: &mut Vec<Vec<String>>,
                     current_row: &mut Vec<String>,
                     total_rows: &mut usize,
                     observed_cols: &mut usize,
                     truncated: &mut bool| {
        if current_row.is_empty() {
            return;
        }
        if current_row.len() == 1 && current_row[0].is_empty() && rows.is_empty() && *total_rows == 0
        {
            current_row.clear();
            return;
        }
        *total_rows += 1;
        if current_row.len() > *observed_cols {
            *observed_cols = current_row.len();
        }
        if rows.len() < max_rows {
            let mut capped = std::mem::take(current_row);
            if capped.len() > max_cols {
                capped.truncate(max_cols);
                *truncated = true;
            }
            rows.push(capped);
        } else {
            current_row.clear();
            *truncated = true;
        }
    };

    while i < len {
        let c = chars[i];
        if in_quotes {
            if c == '"' {
                if i + 1 < len && chars[i + 1] == '"' {
                    field.push('"');
                    i += 2;
                    continue;
                } else {
                    in_quotes = false;
                    i += 1;
                    continue;
                }
            }
            field.push(c);
            i += 1;
            continue;
        }

        if c == '"' && field.is_empty() {
            in_quotes = true;
            i += 1;
        } else if c == delimiter {
            current_row.push(std::mem::take(&mut field));
            i += 1;
        } else if c == '\r' {
            if i + 1 < len && chars[i + 1] == '\n' {
                i += 2;
            } else {
                i += 1;
            }
            current_row.push(std::mem::take(&mut field));
            flush_row(
                &mut rows,
                &mut current_row,
                &mut total_rows,
                &mut observed_cols,
                &mut truncated,
            );
        } else if c == '\n' {
            i += 1;
            current_row.push(std::mem::take(&mut field));
            flush_row(
                &mut rows,
                &mut current_row,
                &mut total_rows,
                &mut observed_cols,
                &mut truncated,
            );
        } else {
            field.push(c);
            i += 1;
        }
    }

    if !field.is_empty() || !current_row.is_empty() {
        current_row.push(field);
        flush_row(
            &mut rows,
            &mut current_row,
            &mut total_rows,
            &mut observed_cols,
            &mut truncated,
        );
    }

    ParsedTable {
        rows,
        total_rows,
        max_cols: observed_cols.min(max_cols),
        truncated,
    }
}

fn escape_md_cell(raw: &str) -> String {
    let mut out = String::with_capacity(raw.len());
    for c in raw.trim().chars() {
        match c {
            '|' => out.push_str("\\|"),
            '\n' | '\r' => out.push(' '),
            _ => out.push(c),
        }
    }
    if out.len() > 240 {
        let mut cut = 240;
        while !out.is_char_boundary(cut) {
            cut -= 1;
        }
        out.truncate(cut);
        out.push('…');
    }
    out
}

/// Format a `ParsedTable` (CSV/TSV) into clean Sovereign Markdown.
pub fn format_csv_to_markdown(filename: &str, raw: &str, is_tsv: bool) -> String {
    let delim = if is_tsv { '\t' } else { ',' };
    let table = parse_delimited_table(raw, delim, 250, 32);
    let kind_label = if is_tsv { "TSV" } else { "CSV" };
    let mut out = String::new();
    out.push_str(&format!("# 📊 {filename}\n\n"));
    out.push_str(&format!(
        "📐 **{kind_label} Table** · **{} rows** × **{} columns**{}\n\n",
        table.total_rows,
        table.max_cols,
        if table.truncated {
            " *(showing first 250 rows / 32 cols)*"
        } else {
            ""
        }
    ));

    if table.rows.is_empty() || table.max_cols == 0 {
        out.push_str("> [!NOTE]\n> This delimited file contains no rows.\n");
        return out;
    }

    let cols = table.max_cols;
    let header = &table.rows[0];
    out.push('|');
    for col in 0..cols {
        let val = header.get(col).map(String::as_str).unwrap_or("");
        let label = if val.trim().is_empty() {
            format!("Col {}", col + 1)
        } else {
            escape_md_cell(val)
        };
        out.push_str(&format!(" {label} |"));
    }
    out.push('\n');

    out.push('|');
    for _ in 0..cols {
        out.push_str(" :--- |");
    }
    out.push('\n');

    for row in table.rows.iter().skip(1) {
        out.push('|');
        for col in 0..cols {
            let val = row.get(col).map(String::as_str).unwrap_or("");
            out.push_str(&format!(" {} |", escape_md_cell(val)));
        }
        out.push('\n');
    }

    out
}

/// Pure-Rust zero-dependency image dimension sniffer (PNG, GIF, BMP, JPEG, WebP).
pub fn sniff_image_dimensions(bytes: &[u8]) -> Option<(u32, u32)> {
    // PNG: 8-byte signature + IHDR chunk (width @ 16..20, height @ 20..24 big-endian)
    if bytes.len() >= 24 && &bytes[0..8] == b"\x89PNG\r\n\x1a\n" {
        let w = u32::from_be_bytes([bytes[16], bytes[17], bytes[18], bytes[19]]);
        let h = u32::from_be_bytes([bytes[20], bytes[21], bytes[22], bytes[23]]);
        if w > 0 && h > 0 {
            return Some((w, h));
        }
    }
    // GIF87a / GIF89a
    if bytes.len() >= 10 && (&bytes[0..6] == b"GIF87a" || &bytes[0..6] == b"GIF89a") {
        let w = u16::from_le_bytes([bytes[6], bytes[7]]) as u32;
        let h = u16::from_le_bytes([bytes[8], bytes[9]]) as u32;
        if w > 0 && h > 0 {
            return Some((w, h));
        }
    }
    // BMP
    if bytes.len() >= 26 && &bytes[0..2] == b"BM" {
        let w = i32::from_le_bytes([bytes[18], bytes[19], bytes[20], bytes[21]]).unsigned_abs();
        let h = i32::from_le_bytes([bytes[22], bytes[23], bytes[24], bytes[25]]).unsigned_abs();
        if w > 0 && h > 0 {
            return Some((w, h));
        }
    }
    // WebP (RIFF....WEBP)
    if bytes.len() >= 30 && &bytes[0..4] == b"RIFF" && &bytes[8..12] == b"WEBP" {
        if &bytes[12..16] == b"VP8X" && bytes.len() >= 30 {
            let w = 1 + (bytes[24] as u32 | ((bytes[25] as u32) << 8) | ((bytes[26] as u32) << 16));
            let h = 1 + (bytes[27] as u32 | ((bytes[28] as u32) << 8) | ((bytes[29] as u32) << 16));
            return Some((w, h));
        }
        if &bytes[12..16] == b"VP8 " && bytes.len() >= 30 {
            let w = (u16::from_le_bytes([bytes[26], bytes[27]]) & 0x3FFF) as u32;
            let h = (u16::from_le_bytes([bytes[28], bytes[29]]) & 0x3FFF) as u32;
            if w > 0 && h > 0 {
                return Some((w, h));
            }
        }
        if &bytes[12..16] == b"VP8L" && bytes.len() >= 25 && bytes[20] == 0x2F {
            let bits = u32::from_le_bytes([bytes[21], bytes[22], bytes[23], bytes[24]]);
            let w = (bits & 0x3FFF) + 1;
            let h = ((bits >> 14) & 0x3FFF) + 1;
            return Some((w, h));
        }
    }
    // JPEG SOF0/SOF1/SOF2
    if bytes.len() >= 4 && bytes[0] == 0xFF && bytes[1] == 0xD8 {
        let mut pos = 2usize;
        while pos + 9 < bytes.len() {
            if bytes[pos] != 0xFF {
                pos += 1;
                continue;
            }
            while pos < bytes.len() && bytes[pos] == 0xFF {
                pos += 1;
            }
            if pos >= bytes.len() {
                break;
            }
            let marker = bytes[pos];
            pos += 1;
            if marker == 0xD9 || marker == 0xDA {
                break;
            }
            if pos + 2 > bytes.len() {
                break;
            }
            let seg_len = u16::from_be_bytes([bytes[pos], bytes[pos + 1]]) as usize;
            if seg_len < 2 || pos + seg_len > bytes.len() {
                break;
            }
            if matches!(
                marker,
                0xC0 | 0xC1 | 0xC2 | 0xC3 | 0xC5 | 0xC6 | 0xC7 | 0xC9 | 0xCA | 0xCB | 0xCD | 0xCE | 0xCF
            ) && seg_len >= 7
            {
                let h = u16::from_be_bytes([bytes[pos + 3], bytes[pos + 4]]) as u32;
                let w = u16::from_be_bytes([bytes[pos + 5], bytes[pos + 6]]) as u32;
                if w > 0 && h > 0 {
                    return Some((w, h));
                }
            }
            pos += seg_len;
        }
    }
    None
}

/// Format an exact human-readable byte size using integer arithmetic (no floats!).
pub fn format_size_integer(bytes: u64) -> String {
    if bytes < 1024 {
        format!("{bytes} B")
    } else if bytes < 1024 * 1024 {
        let kb_tenths = (bytes * 10) / 1024;
        format!("{}.{} KiB", kb_tenths / 10, kb_tenths % 10)
    } else if bytes < 1024 * 1024 * 1024 {
        let mb_tenths = (bytes * 10) / (1024 * 1024);
        format!("{}.{} MiB", mb_tenths / 10, mb_tenths % 10)
    } else {
        let gb_hundredths = (bytes * 100) / (1024 * 1024 * 1024);
        format!("{}.{:02} GiB", gb_hundredths / 100, gb_hundredths % 100)
    }
}

/// Compose Sovereign Studio Markdown for an Office document (`.docx`, `.xlsx`, `.pptx`, `.odt`, etc.)
/// combining a pixel-accurate LibreOffice PDFium preview dock with structured extracted text/tables.
pub fn format_office_to_markdown(
    filename: &str,
    kind: DocumentKind,
    pdf_preview_url: Option<&str>,
    extracted_markdown: &str,
    page_count: usize,
    size_bytes: u64,
    converter_note: &str,
) -> String {
    let icon = kind.icon();
    let label = match kind {
        DocumentKind::WordDoc => "Office Document",
        DocumentKind::Spreadsheet => "Office Spreadsheet",
        DocumentKind::Presentation => "Office Presentation",
        DocumentKind::Ebook => "E-Book",
        _ => "Document",
    };

    let mut out = String::new();
    out.push_str(&format!("# {icon} {filename}\n\n"));

    let mut badges = vec![
        format!("📂 **{label}**"),
        format!("💾 **{}**", format_size_integer(size_bytes)),
    ];
    if page_count > 0 {
        badges.push(format!("📄 **{page_count} pages/slides**"));
    }
    if !converter_note.is_empty() {
        badges.push(format!("⚙️ **{converter_note}**"));
    }
    out.push_str(&badges.join(" · "));
    out.push_str("\n\n");

    if let Some(pdf_url) = pdf_preview_url {
        out.push_str("```qwave-pdf\n");
        out.push_str(&format!("src={pdf_url}\n"));
        out.push_str(&format!("pages={}\n", page_count.max(1)));
        out.push_str(&format!("title={filename}\n"));
        out.push_str("default_mode=split\n");
        out.push_str("```\n\n");
    }

    if !extracted_markdown.trim().is_empty() {
        out.push_str("## 📖 Extracted Content & Outline\n\n");
        out.push_str(extracted_markdown.trim());
        out.push('\n');
    } else if pdf_preview_url.is_some() {
        out.push_str(
            "> [!TIP]\n> Full visual layout is rendered in the embedded 4K PDF viewer above (switch between **Split** and **Original PDF**).\n",
        );
    } else {
        out.push_str(
            "> [!WARNING]\n> LibreOffice / Pandoc conversion is not available on this host. Run inside the Qwave Linux container (`container/qwave-container up`) for full Office rendering.\n",
        );
    }

    out
}

/// Compose Sovereign Studio Markdown for a 4K image file.
pub fn format_image_to_markdown(
    filename: &str,
    asset_url: &str,
    ext: &str,
    dims: Option<(u32, u32)>,
    size_bytes: u64,
) -> String {
    let mut out = String::new();
    out.push_str(&format!("# 🖼️ {filename}\n\n"));
    let mut badges = vec![format!("🎨 **{}**", ext.to_ascii_uppercase())];
    if let Some((w, h)) = dims {
        let is_4k = w >= 3840 || h >= 2160;
        badges.push(format!(
            "📐 **{w}×{h} px{}**",
            if is_4k { " (4K+)" } else { "" }
        ));
    }
    badges.push(format!("💾 **{}**", format_size_integer(size_bytes)));
    badges.push(format!("[🔍 Open Raw Asset]({asset_url})"));
    out.push_str(&badges.join(" · "));
    out.push_str("\n\n");
    out.push_str(&format!("![{filename}]({asset_url})\n"));
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn classifies_all_supported_document_formats() {
        assert_eq!(classify_extension("docx"), DocumentKind::WordDoc);
        assert_eq!(classify_extension(".ODT"), DocumentKind::WordDoc);
        assert_eq!(classify_extension("rtf"), DocumentKind::WordDoc);
        assert_eq!(classify_extension("xlsx"), DocumentKind::Spreadsheet);
        assert_eq!(classify_extension("ods"), DocumentKind::Spreadsheet);
        assert_eq!(classify_extension("csv"), DocumentKind::Csv);
        assert_eq!(classify_extension("tsv"), DocumentKind::Csv);
        assert_eq!(classify_extension("pptx"), DocumentKind::Presentation);
        assert_eq!(classify_extension("odp"), DocumentKind::Presentation);
        assert_eq!(classify_extension("epub"), DocumentKind::Ebook);
        assert_eq!(classify_extension("tex"), DocumentKind::Tex);
        assert_eq!(classify_extension("pdf"), DocumentKind::Pdf);
        assert_eq!(classify_extension("md"), DocumentKind::Markdown);
        assert_eq!(classify_extension("mp4"), DocumentKind::Video);
        assert_eq!(classify_extension("mkv"), DocumentKind::Video);
        assert_eq!(classify_extension("png"), DocumentKind::Image);
        assert_eq!(classify_extension("svg"), DocumentKind::Image);
    }

    #[test]
    fn parses_rfc9110_byte_ranges_without_floats() {
        assert_eq!(parse_byte_range("bytes=0-99", 1000), Some((0, 99)));
        assert_eq!(parse_byte_range("bytes=500-", 1000), Some((500, 999)));
        assert_eq!(parse_byte_range("bytes=-250", 1000), Some((750, 999)));
        assert_eq!(parse_byte_range("bytes=-5000", 1000), Some((0, 999)));
        assert_eq!(parse_byte_range("bytes=0-9999", 1000), Some((0, 999)));
        assert_eq!(parse_byte_range("bytes=1000-1200", 1000), None);
        assert_eq!(parse_byte_range("bytes=200-100", 1000), None);
        assert_eq!(parse_byte_range("bytes=-0", 1000), None);
        assert_eq!(parse_byte_range("items=0-10", 1000), None);
        assert_eq!(parse_byte_range("bytes=0-0", 0), None);
    }

    #[test]
    fn parses_quoted_csv_and_renders_markdown_table() {
        let csv = "Name,Role,Note\n\"Hue, Chris\",Architect,\"Says \"\"Hi\"\"\"\nAye,Partner,4K|GPU\n";
        let md = format_csv_to_markdown("team.csv", csv, false);
        assert!(md.contains("| Name | Role | Note |"));
        assert!(md.contains("| Hue, Chris | Architect | Says \"Hi\" |"));
        assert!(md.contains("| Aye | Partner | 4K\\|GPU |"));
    }

    #[test]
    fn sniffs_4k_png_dimensions() {
        let mut png = vec![0u8; 24];
        png[0..8].copy_from_slice(b"\x89PNG\r\n\x1a\n");
        png[16..20].copy_from_slice(&3840u32.to_be_bytes());
        png[20..24].copy_from_slice(&2160u32.to_be_bytes());
        assert_eq!(sniff_image_dimensions(&png), Some((3840, 2160)));
    }

    #[test]
    fn formats_office_document_with_split_pdf_dock() {
        let md = format_office_to_markdown(
            "quarterly.docx",
            DocumentKind::WordDoc,
            Some("/api/office/pdf?path=%2Fworkspace%2Fquarterly.docx"),
            "Summary line",
            4,
            49_152,
            "LibreOffice 26.8",
        );
        assert!(md.contains("```qwave-pdf"));
        assert!(md.contains("default_mode=split"));
        assert!(md.contains("48.0 KiB"));
        assert!(md.contains("Summary line"));
    }
}
