"""Render the VESSRON USB console guide from its Markdown source.

Requires Python 3.9 or newer, ReportLab, and Calibri/Consolas TrueType fonts.
Run `python tools/render_usb_console_guide.py` from the repository root.
Use --font-dir to select the same fonts on another machine.
"""

import argparse
import os
import re
from functools import partial
from pathlib import Path
from tempfile import TemporaryDirectory
from xml.sax.saxutils import escape, quoteattr

from reportlab.lib import colors
from reportlab.lib.pagesizes import A4
from reportlab.lib.styles import ParagraphStyle
from reportlab.lib.utils import ImageReader
from reportlab.pdfbase import pdfmetrics
from reportlab.pdfbase.ttfonts import TTFont
from reportlab.platypus import Image, KeepTogether, PageBreak, Paragraph, SimpleDocTemplate, Spacer, Table, TableStyle


ROOT = Path(__file__).resolve().parents[1]
DEFAULT_SOURCE = ROOT / "doc" / "USB_KONSOL_KULLANIM_KILAVUZU.md"
DEFAULT_OUTPUT = ROOT / "output" / "pdf" / "VESSRON_RM610_USB_SERVIS_KONSOLU_KILAVUZU.pdf"
DEFAULT_FONT_DIR = Path(os.environ.get("WINDIR", "C:/Windows")) / "Fonts"

MARGIN = 41
CONTENT_WIDTH = A4[0] - 2 * MARGIN - 12
INK = colors.HexColor("#202428")
CHARCOAL = colors.HexColor("#444A50")
RULE = colors.HexColor("#BDC1C6")
PALE = colors.HexColor("#F0F1F2")
PAGE_BREAK = "<!-- pagebreak -->"

INLINE = re.compile(
    r"\[([^\]]+)\]\(([^)]+)\)|\*\*(`[^`]+`|[^*]+)\*\*|`([^`]+)`"
)
HEADING = re.compile(r"^(#{1,3}) (.+)$")
LIST_ITEM = re.compile(r"^(\d+)\. (.+)$")
FIGURE = re.compile(r"^!\[([^\]]+)\]\(([^)]+)\)$")
TABLE_SEPARATOR = re.compile(r"^:?-{3,}:?$")

TABLE_WIDTHS = {
    ("Yazım", 2): (.25, .75),
    ("Komut", 3): (.30, .46, .24),
    ("Parametre", 5): (.21, .11, .12, .14, .42),
    ("Mesaj", 2): (.48, .52),
    ("Mesaj", 3): (.38, .28, .34),
    ("Alan", 3): (.37, .16, .47),
    ("Arayüz alanı", 3): (.31, .25, .44),
    ("Seçenek", 2): (.25, .75),
    ("Tarih", 3): (.17, .14, .69),
    ("Terim", 2): (.25, .75),
    ("Ekran", 3): (.26, .51, .23),
}


def register_fonts(font_dir):
    fonts = {
        "Body": "calibri.ttf",
        "Body-Bold": "calibrib.ttf",
        "Mono": "consola.ttf",
        "Mono-Bold": "consolab.ttf",
    }
    for name, filename in fonts.items():
        path = font_dir / filename
        if not path.is_file():
            raise ValueError(f"Font not found: {path}. Set --font-dir to the font directory.")
        pdfmetrics.registerFont(TTFont(name, str(path)))
    pdfmetrics.registerFontFamily("Body", normal="Body", bold="Body-Bold")


def make_styles():
    def style(name, size, leading, **options):
        return ParagraphStyle(name, fontName="Body", fontSize=size, leading=leading,
                              textColor=INK, **options)

    return {
        "cover": style("cover", 38, 43, spaceAfter=11, keepWithNext=True),
        "cover_title": style("cover_title", 21, 24, spaceAfter=5, keepWithNext=True),
        "cover_subtitle": style("cover_subtitle", 12, 15, spaceAfter=12, keepWithNext=True),
        "cover_version": style("cover_version", 10.5, 12, spaceAfter=27),
        "cover_links": style("cover_links", 10.5, 14, spaceBefore=13),
        "title": style("title", 24, 26, spaceAfter=5, keepWithNext=True),
        "section": style("section", 15, 17, spaceBefore=8, spaceAfter=4, keepWithNext=True),
        "label": style("label", 11, 12, spaceBefore=4, spaceAfter=2, keepWithNext=True),
        "body": style("body", 10.1, 11.5, spaceAfter=3),
        "cell": style("cell", 9, 10.4),
        "code": style("code", 9.3, 10.8, splitLongWords=False),
        "step": style("step", 10.5, 12.2, spaceAfter=4, leftIndent=15, firstLineIndent=-15),
        "figure_caption": style("figure_caption", 9, 11, spaceBefore=5, spaceAfter=9),
    }


def markdown_blocks(text):
    """Yield the guide's blocks, keeping blank lines inside fenced examples."""
    block = []
    in_fence = False
    for line in text.splitlines():
        if not line.strip() and not in_fence:
            if block:
                yield block
                block = []
            continue
        block.append(line)
        if line.startswith("```"):
            in_fence = not in_fence
    if in_fence:
        raise ValueError("Unclosed fenced code block.")
    if block:
        yield block


def anchor_name(heading):
    return re.sub(r"[^\w -]", "", heading.lower()).replace(" ", "-")


def inline(text):
    def format_match(match):
        label, target, bold, code = match.groups()
        if target:
            if not target.startswith("#"):
                raise ValueError(f"Only document links are supported: {target}")
            return f"<link href={quoteattr(target)}><u>{inline(label)}</u></link>"
        if code is not None:
            return f'<font name="Mono">{escape(code)}</font>'
        if bold.startswith("`"):
            return f'<font name="Mono-Bold">{escape(bold[1:-1])}</font>'
        return f"<b>{escape(bold)}</b>"

    parts = []
    previous = 0
    for match in INLINE.finditer(text):
        parts.extend((escape(text[previous:match.start()]), format_match(match)))
        previous = match.end()
    parts.append(escape(text[previous:]))
    return "".join(parts)


def code_block(block, styles):
    if block[-1] != "```" or block[0] not in ("```text", "```console", "```"):
        raise ValueError("Use a fenced text or console block.")
    lines = [line.expandtabs(8) for line in block[1:-1]]
    if block[0] == "```console" and any(len(line) > 80 for line in lines):
        raise ValueError("A console line exceeds 80 characters.")
    text = "<br/>".join(escape(line).replace(" ", "&#160;") for line in lines)
    code = Paragraph(f'<font name="Mono">{text}</font>', styles["code"])
    table = Table([[code]], colWidths=[CONTENT_WIDTH], hAlign="LEFT", spaceAfter=4)
    table.setStyle(TableStyle([
        ("BACKGROUND", (0, 0), (-1, -1), PALE),
        ("LEFTPADDING", (0, 0), (-1, -1), 9),
        ("TOPPADDING", (0, 0), (-1, -1), 4),
        ("BOTTOMPADDING", (0, 0), (-1, -1), 4),
    ]))
    return table


def data_table(block, styles):
    rows = [[cell.strip().replace(r"\|", "|") for cell in
             re.split(r"(?<!\\)\|", line.strip().strip("|"))] for line in block]
    columns = len(rows[0])
    if len(rows) < 2 or not all(len(row) == columns for row in rows):
        raise ValueError(f"Invalid table columns: {block[0]}")
    if not all(TABLE_SEPARATOR.fullmatch(cell) for cell in rows[1]):
        raise ValueError(f"Missing table separator: {block[0]}")
    widths = TABLE_WIDTHS.get((rows[0][0], columns), (1 / columns,) * columns)
    header = [Paragraph(f'<font color="#FFFFFF"><b>{inline(cell)}</b></font>', styles["cell"])
              for cell in rows[0]]
    body = [[Paragraph(inline(cell), styles["cell"]) for cell in row] for row in rows[2:]]
    table = Table([header, *body], colWidths=[CONTENT_WIDTH * width for width in widths],
                  hAlign="LEFT", repeatRows=1, spaceAfter=4)
    table.setStyle(TableStyle([
        ("BACKGROUND", (0, 0), (-1, 0), CHARCOAL),
        ("ROWBACKGROUNDS", (0, 1), (-1, -1), [colors.HexColor("#F1F2F3"), colors.HexColor("#FAFAFA")]),
        ("LINEBELOW", (0, 1), (-1, -1), .35, RULE),
        ("VALIGN", (0, 0), (-1, -1), "TOP"),
        ("LEFTPADDING", (0, 0), (-1, -1), 8),
        ("RIGHTPADDING", (0, 0), (-1, -1), 8),
        ("TOPPADDING", (0, 0), (-1, -1), 2.5),
        ("BOTTOMPADDING", (0, 0), (-1, -1), 2.5),
    ]))
    return table


def callout(block, styles):
    text = " ".join(line.removeprefix("> ").strip() for line in block)
    table = Table([[Paragraph(inline(text), styles["body"])]],
                  colWidths=[CONTENT_WIDTH], hAlign="LEFT", spaceAfter=4)
    table.setStyle(TableStyle([
        ("BACKGROUND", (0, 0), (0, 0), PALE),
        ("LINEBEFORE", (0, 0), (0, 0), 2, CHARCOAL),
        ("LEFTPADDING", (0, 0), (0, 0), 8),
    ]))
    return table


def heading_paragraph(heading, styles, kind):
    name = anchor_name(heading)
    text = inline(heading)
    if heading.startswith("`"):
        text = text.replace('name="Mono"', 'name="Mono-Bold"')
    else:
        text = f"<b>{text}</b>"
    return Paragraph(f"<a name={quoteattr(name)}/>{text}", styles[kind])


def figure_block(caption, target, source_dir, styles):
    path = source_dir / target
    if not path.is_file():
        raise ValueError(f"Figure not found: {path}")
    width, height = ImageReader(str(path)).getSize()
    scale = min(CONTENT_WIDTH / width, 390 / height, 1)
    image = Image(str(path), width=width * scale, height=height * scale)
    image.hAlign = "LEFT"
    return KeepTogether([Spacer(1, 6), image, Paragraph(inline(caption), styles["figure_caption"])])


def guide_story(blocks, styles, source_dir):
    cover_styles = ("cover_title", "cover_subtitle", "cover_version")
    story = [Spacer(1, 145)]
    on_cover = True
    for index, block in enumerate(blocks):
        first = block[0]
        if first == PAGE_BREAK:
            on_cover = False
            story.append(PageBreak())
            continue
        heading = HEADING.fullmatch(first)
        if heading:
            level, title = heading.groups()
            kind = "cover" if index == 0 else {"#": "title", "##": "section", "###": "label"}[level]
            story.append(heading_paragraph(title, styles, kind))
        elif len(block) == 1 and (figure := FIGURE.fullmatch(first)):
            story.append(figure_block(*figure.groups(), source_dir, styles))
        elif first.startswith("```"):
            story.append(code_block(block, styles))
        elif first.startswith("|"):
            story.append(data_table(block, styles))
        elif first.startswith("> "):
            story.append(callout(block, styles))
        elif LIST_ITEM.fullmatch(first):
            items = re.findall(r"(?ms)^(\d+)\. (.*?)(?=^\d+\. |\Z)", "\n".join(block))
            for number, text in items:
                item = " ".join(line.strip() for line in text.splitlines())
                story.append(Paragraph(f"<b>{number}.</b> {inline(item)}", styles["step"]))
        else:
            kind = "body"
            if on_cover and 1 <= index <= len(cover_styles):
                kind = cover_styles[index - 1]
            elif on_cover and first.startswith("["):
                kind = "cover_links"
            elif len(block) == 1 and re.fullmatch(r"\*\*[^*]+\*\*", first):
                kind = "label"
            paragraph = Paragraph(inline(" ".join(line.strip() for line in block)), styles[kind])
            if index + 1 < len(blocks) and blocks[index + 1][0] == "```console":
                paragraph.keepWithNext = True
            story.append(paragraph)
    return story


def page_frame(canvas, document, product, guide, category):
    left, right = MARGIN + 6, A4[0] - MARGIN - 6
    if document.page == 1:
        canvas.setStrokeColor(CHARCOAL)
        canvas.setLineWidth(2.4)
        canvas.line(left, A4[1] - 173, left + 71, A4[1] - 173)
        return
    canvas.setStrokeColor(RULE)
    canvas.setLineWidth(.7)
    canvas.line(left, A4[1] - 37, right, A4[1] - 37)
    canvas.line(left, 36, right, 36)
    canvas.setFillColor(CHARCOAL)
    canvas.setFont("Body-Bold", 9)
    canvas.drawString(left, A4[1] - 30, product)
    canvas.drawRightString(right, A4[1] - 30, category)
    canvas.setFont("Body", 8.5)
    canvas.drawString(left, 23, guide)
    canvas.drawRightString(right, 23, str(document.page))


def render(source, output, font_dir, category="USB SERVİS KONSOLU"):
    if source.resolve() == output.resolve() or output.suffix.lower() != ".pdf":
        raise ValueError("Choose a separate output path ending in .pdf.")
    markdown = source.read_text(encoding="utf-8-sig")
    blocks = list(markdown_blocks(markdown))
    if len(blocks) < 4 or not blocks[0][0].startswith("# "):
        raise ValueError("Expected the product heading and guide title at the start.")
    product = blocks[0][0][2:]
    guide = blocks[1][0].removeprefix("**").removesuffix("**")
    title = f"{product.removesuffix(' Radio Modem')} {guide}"

    headings = [anchor_name(match[2]) for block in blocks if (match := HEADING.fullmatch(block[0]))]
    if len(headings) != len(set(headings)):
        raise ValueError("The guide has duplicate heading anchors.")
    targets = set(re.findall(r"\]\(#([^)]+)\)", markdown))
    missing = targets.difference(headings)
    if missing:
        raise ValueError(f"Unknown document link targets: {', '.join(sorted(missing))}")

    register_fonts(font_dir)
    story = guide_story(blocks, make_styles(), source.parent)
    frame = partial(page_frame, product=product, guide=guide, category=category)
    output.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=output.parent) as temp_dir:
        temp_pdf = Path(temp_dir) / output.name
        document = SimpleDocTemplate(str(temp_pdf), pagesize=A4, title=title,
                                     author=product, leftMargin=MARGIN, rightMargin=MARGIN,
                                     topMargin=44, bottomMargin=42, pageCompression=1, invariant=1)
        document.build(story, onFirstPage=frame, onLaterPages=frame)
        temp_pdf.replace(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, default=DEFAULT_SOURCE, help="Markdown guide path")
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT, help="PDF output path")
    parser.add_argument("--font-dir", type=Path, default=DEFAULT_FONT_DIR,
                        help="directory containing Calibri and Consolas .ttf files")
    parser.add_argument("--category", default="USB SERVİS KONSOLU", help="page header category")
    args = parser.parse_args()
    try:
        render(args.source, args.output, args.font_dir, args.category)
    except (OSError, ValueError) as exc:
        parser.exit(1, f"Could not render guide: {exc}\n")
    print(args.output.resolve())


if __name__ == "__main__":
    main()
