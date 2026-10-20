#!/usr/bin/env python3
"""Markdown → Word (.docx), yalnız standart kütüphaneyle (D: bitirme belgesi).

    python3 tools/md_to_docx.py docs/BITIRME.md docs/BITIRME.docx
    python3 tools/md_to_docx.py --no-cover girdi.md cikti.docx   # kapaksız (önizleme)

Belgenin kullandığı Markdown alt kümesini çevirir: başlıklar (#, ##, ###),
paragraflar, madde ve numaralı listeler (iç içe), tablolar, kod blokları,
satır içi **kalın**, *eğik*, `kod` ve [bağlantı](...). Çıktıda kapak sayfası,
Word'ün güncellediği içindekiler alanı, her ana bölüm yeni sayfada ve sayfa
numaraları vardır. Yazı tipi, punto ve kenar boşlukları aşağıdaki sabitlerdir
(üniversitenin yazım kılavuzuna göre değiştirin).

Kurallar: Markdown'daki ilk "# Başlık" kapak başlığı olur; "## İçindekiler"
bölümü atlanır (yerine Word'ün içindekiler alanı gelir); "## X" ana bölüm
(Başlık 1), "### X" alt bölüm (Başlık 2) olur.
"""
import datetime
import os
import re
import sys
import zipfile
from xml.sax.saxutils import escape

# ── Biçim ────────────────────────────────────────────────────────────────────
BODY_FONT = "Times New Roman"
BODY_SIZE = 24            # yarım punto (24 = 12 pt)
LINE = 360                # satır aralığı (240 = tek, 360 = 1,5)
CODE_FONT = "Consolas"
CODE_SIZE = 17            # 8,5 pt
TABLE_SIZE = 19           # 9,5 pt
MARGIN = 1417             # 2,5 cm (DXA; 1 cm = 567)
PAGE_W, PAGE_H = 11906, 16838   # A4
TEXT_W = PAGE_W - 2 * MARGIN

COVER = {
    "subtitle": "Bitirme Projesi — Özellikler ve Mekanizmalar",
    "lines": ["Sürüm 5.1.0", "Hazırlayan: ……………………………", "Danışman: ……………………………",
              "Bölüm / Üniversite: ……………………………"],
    "image": "docs/img/sonfener_mabet.jpg",
}

MONTHS = ["Ocak", "Şubat", "Mart", "Nisan", "Mayıs", "Haziran", "Temmuz", "Ağustos", "Eylül",
          "Ekim", "Kasım", "Aralık"]


# ── Satır içi biçim ──────────────────────────────────────────────────────────
INLINE = re.compile(r"(\*\*(.+?)\*\*|`([^`]+)`|\[([^\]]+)\]\(([^)]+)\)|(?<![\w*])\*(?!\s)(.+?)(?<!\s)\*(?![\w*]))")


def run(text, bold=False, italic=False, code=False, size=None, color=None):
    if not text:
        return ""
    props = []
    if code:
        props.append(f'<w:rFonts w:ascii="{CODE_FONT}" w:hAnsi="{CODE_FONT}" w:cs="{CODE_FONT}"/>')
    if bold:
        props.append("<w:b/>")
    if italic:
        props.append("<w:i/>")
    if color:
        props.append(f'<w:color w:val="{color}"/>')
    if size:
        props.append(f'<w:sz w:val="{size}"/><w:szCs w:val="{size}"/>')
    if code and size is None:   # şemada sz'den sonra
        props.append('<w:shd w:val="clear" w:color="auto" w:fill="EEF0F3"/>')
    rpr = f"<w:rPr>{''.join(props)}</w:rPr>" if props else ""
    return f'<w:r>{rpr}<w:t xml:space="preserve">{escape(text)}</w:t></w:r>'


def inline(text, size=None, bold=False):
    """Markdown satırını run'lara çevirir."""
    out, pos = [], 0
    text = text.replace("<br/>", " ")
    for m in INLINE.finditer(text):
        out.append(run(text[pos:m.start()], bold=bold, size=size))
        if m.group(2) is not None:
            out.append(inline(m.group(2), size=size, bold=True))
        elif m.group(3) is not None:
            out.append(run(m.group(3), code=True, bold=bold, size=size))
        elif m.group(4) is not None:
            out.append(inline(m.group(4), size=size, bold=bold))
        elif m.group(6) is not None:
            out.append(run(m.group(6), italic=True, bold=bold, size=size))
        pos = m.end()
    out.append(run(text[pos:], bold=bold, size=size))
    return "".join(out)


def para(runs, style=None, align=None, spacing=None, keep_next=False, num=None, page_break=False, ind=None):
    ppr = []
    if style:
        ppr.append(f'<w:pStyle w:val="{style}"/>')
    if keep_next:
        ppr.append("<w:keepNext/>")
    if page_break:
        ppr.append("<w:pageBreakBefore/>")
    if num:
        ppr.append(f'<w:numPr><w:ilvl w:val="{num[1]}"/><w:numId w:val="{num[0]}"/></w:numPr>')
    if spacing:
        ppr.append(spacing)
    if ind:
        ppr.append(ind)
    if align:
        ppr.append(f'<w:jc w:val="{align}"/>')
    p = f"<w:pPr>{''.join(ppr)}</w:pPr>" if ppr else ""
    return f"<w:p>{p}{runs}</w:p>"


# ── Bloklar ──────────────────────────────────────────────────────────────────
class Numbering:
    """Madde işaretleri tek tanım (numId 1); her numaralı liste yeniden başlar."""

    def __init__(self):
        self.nums = []   # (numId, abstractId)

    def bullet(self):
        return 1

    def new_ordered(self):
        num_id = 2 + len(self.nums)
        self.nums.append(num_id)
        return num_id

    def xml(self):
        def lvl(i, fmt, text, font=None):
            rpr = f'<w:rPr><w:rFonts w:ascii="{font}" w:hAnsi="{font}"/></w:rPr>' if font else ""
            return (f'<w:lvl w:ilvl="{i}"><w:start w:val="1"/><w:numFmt w:val="{fmt}"/>'
                    f'<w:lvlText w:val="{text}"/><w:lvlJc w:val="left"/>'
                    f'<w:pPr><w:ind w:left="{360 + 360 * (i + 1)}" w:hanging="360"/></w:pPr>{rpr}</w:lvl>')
        bullets = "".join(lvl(i, "bullet", ch, "Symbol" if ch == "" else None)
                          for i, ch in enumerate(["•", "–", "•"]))
        ordered = "".join(lvl(i, f, t) for i, (f, t) in enumerate(
            [("decimal", "%1."), ("decimal", "%2."), ("decimal", "%3.")]))
        parts = [f'<w:abstractNum w:abstractNumId="0"><w:multiLevelType w:val="hybridMultilevel"/>{bullets}</w:abstractNum>',
                 f'<w:abstractNum w:abstractNumId="1"><w:multiLevelType w:val="hybridMultilevel"/>{ordered}</w:abstractNum>',
                 '<w:num w:numId="1"><w:abstractNumId w:val="0"/></w:num>']
        for n in self.nums:
            parts.append(f'<w:num w:numId="{n}"><w:abstractNumId w:val="1"/>'
                         f'<w:lvlOverride w:ilvl="0"><w:startOverride w:val="1"/></w:lvlOverride></w:num>')
        return ('<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
                '<w:numbering xmlns:w="http://schemas.openxmlformats.org/wordprocessingml/2006/main">'
                + "".join(parts) + "</w:numbering>")


def table(rows, aligns, has_header=True):
    cols = max(len(r) for r in rows)
    rows = [r + [""] * (cols - len(r)) for r in rows]
    # Sütun genişlikleri içerik uzunluğuyla orantılı (en az %8).
    lengths = []
    for c in range(cols):
        longest = max(len(re.sub(r"[*`]", "", r[c])) for r in rows)
        lengths.append(min(max(longest, 6), 70))
    total = sum(lengths)
    widths = [max(int(TEXT_W * n / total), int(TEXT_W * 0.08)) for n in lengths]
    widths[-1] += TEXT_W - sum(widths)
    grid = "".join(f'<w:gridCol w:w="{w}"/>' for w in widths)
    # Kenarlıklar tabloda da yazılır: bazı görüntüleyiciler tablo stilini okumaz.
    borders = "".join(f'<w:{b} w:val="single" w:sz="4" w:space="0" w:color="A6B0BD"/>'
                      for b in ("top", "left", "bottom", "right", "insideH", "insideV"))
    out = [f'<w:tbl><w:tblPr><w:tblStyle w:val="Tablo"/><w:tblW w:w="{TEXT_W}" w:type="dxa"/>'
           f'<w:tblBorders>{borders}</w:tblBorders><w:tblLayout w:type="fixed"/></w:tblPr><w:tblGrid>{grid}</w:tblGrid>']
    for ri, r in enumerate(rows):
        header = has_header and ri == 0
        tr = ['<w:tr>' + ('<w:trPr><w:tblHeader/><w:cantSplit/></w:trPr>' if header else '<w:trPr><w:cantSplit/></w:trPr>')]
        for c, cell in enumerate(r):
            shade = '<w:shd w:val="clear" w:color="auto" w:fill="DCE3EC"/>' if header else ""
            align = {"r": "right", "c": "center"}.get(aligns[c] if c < len(aligns) else "", None)
            body = para(inline(cell.strip(), size=TABLE_SIZE, bold=header), style="TabloMetni", align=align)
            tr.append(f'<w:tc><w:tcPr><w:tcW w:w="{widths[c]}" w:type="dxa"/>{shade}</w:tcPr>{body}</w:tc>')
        tr.append("</w:tr>")
        out.append("".join(tr))
    out.append("</w:tbl>")
    out.append(para("", style="TabloSonrasi"))
    return "".join(out)


def code_block(lines):
    out = []
    for i, line in enumerate(lines):
        out.append(para(run(line.replace("\t", "    ") or " ", code=True, size=CODE_SIZE),
                        style="Kod", keep_next=i < len(lines) - 1))
    return "".join(out)


def split_row(line):
    line = line.strip()
    if line.startswith("|"):
        line = line[1:]
    if line.endswith("|"):
        line = line[:-1]
    cells, cur, in_code = [], "", False
    for ch in line:
        if ch == "`":
            in_code = not in_code
        if ch == "|" and not in_code:
            cells.append(cur)
            cur = ""
        else:
            cur += ch
    cells.append(cur)
    return [c.strip() for c in cells]


def convert(md_text):
    lines = md_text.split("\n")
    numbering = Numbering()
    body, title, toc_skip = [], None, False
    first_h1_done = False
    i = 0
    list_stack = []   # (indent, kind, numId)

    def end_lists():
        list_stack.clear()

    while i < len(lines):
        line = lines[i]
        stripped = line.strip()
        # Kod bloğu
        if stripped.startswith("```"):
            end_lists()
            block = []
            i += 1
            while i < len(lines) and not lines[i].strip().startswith("```"):
                block.append(lines[i])
                i += 1
            i += 1
            if not toc_skip:
                body.append(code_block(block))
            continue
        # Başlıklar
        m = re.match(r"^(#{1,3})\s+(.*)$", line)
        if m:
            end_lists()
            level, text = len(m.group(1)), m.group(2).strip()
            if level == 1 and title is None:
                title = text
                i += 1
                continue
            if level == 2 and text == "İçindekiler":
                toc_skip = True
                i += 1
                continue
            toc_skip = False
            if level == 2 and text == "Özellikler ve Mekanizmalar":   # kapakta
                i += 1
                continue
            if level == 2:
                body.append(para(inline(text), style="Heading1", page_break=first_h1_done, keep_next=True))
                first_h1_done = True
            else:
                body.append(para(inline(text), style="Heading2", keep_next=True))
            i += 1
            continue
        if toc_skip:
            i += 1
            continue
        if stripped in ("---", "***"):
            end_lists()
            i += 1
            continue
        if not stripped:
            i += 1
            continue
        # Tablo
        if stripped.startswith("|") and i + 1 < len(lines) and re.match(r"^\s*\|?\s*:?-{2,}", lines[i + 1]):
            end_lists()
            header = split_row(lines[i])
            seps = split_row(lines[i + 1])
            aligns = ["r" if s.endswith(":") and not s.startswith(":") else
                      "c" if s.startswith(":") and s.endswith(":") else "" for s in seps]
            rows = [header]
            i += 2
            while i < len(lines) and lines[i].strip().startswith("|"):
                rows.append(split_row(lines[i]))
                i += 1
            if all(not c for c in header):   # başlıksız künye tablosu
                rows = rows[1:]
                body.append(table(rows, aligns, has_header=False))
            else:
                body.append(table(rows, aligns))
            continue
        # Alıntı
        if stripped.startswith(">"):
            end_lists()
            quote = []
            while i < len(lines) and lines[i].strip().startswith(">"):
                quote.append(lines[i].strip().lstrip(">").strip())
                i += 1
            body.append(para(inline(" ".join(quote)), style="Alinti"))
            continue
        # Liste
        lm = re.match(r"^(\s*)([-*]|\d+\.)\s+(.*)$", line)
        if lm:
            indent = len(lm.group(1))
            ordered = lm.group(2)[0].isdigit()
            text = lm.group(3)
            i += 1
            # Devam satırları (girintili, liste işareti olmayan)
            while i < len(lines) and lines[i].strip() and not re.match(r"^\s*([-*]|\d+\.)\s+", lines[i]) \
                    and not lines[i].strip().startswith(("```", "|", "#")) and lines[i].startswith(" "):
                text += " " + lines[i].strip()
                i += 1
            while list_stack and list_stack[-1][0] > indent:
                list_stack.pop()
            if not list_stack or list_stack[-1][0] < indent or (list_stack[-1][1] != ordered):
                if list_stack and list_stack[-1][0] == indent:
                    list_stack.pop()
                num_id = numbering.new_ordered() if ordered else numbering.bullet()
                list_stack.append((indent, ordered, num_id))
            level = min(len(list_stack) - 1, 2)
            body.append(para(inline(text), style="Liste", num=(list_stack[-1][2], level)))
            continue
        # Paragraf
        end_lists()
        text = stripped
        i += 1
        while i < len(lines) and lines[i].strip() and not re.match(r"^(#{1,3}\s|\s*([-*]|\d+\.)\s|\s*\||```|>)", lines[i]):
            text += " " + lines[i].strip()
            i += 1
        body.append(para(inline(text), style="Govde"))
    return title or "Belge", "".join(body), numbering


# ── Paketin parçaları ────────────────────────────────────────────────────────
def styles_xml():
    def style(sid, name, ppr="", rpr="", based="Normal", nxt=None, extra=""):
        n = f'<w:next w:val="{nxt}"/>' if nxt else ""
        b = f'<w:basedOn w:val="{based}"/>' if based else ""
        return (f'<w:style w:type="paragraph" w:customStyle="1" w:styleId="{sid}"><w:name w:val="{name}"/>{b}{n}{extra}'
                f'<w:pPr>{ppr}</w:pPr><w:rPr>{rpr}</w:rPr></w:style>')
    font = f'<w:rFonts w:ascii="{BODY_FONT}" w:hAnsi="{BODY_FONT}" w:cs="{BODY_FONT}" w:eastAsia="{BODY_FONT}"/>'
    heading = lambda sid, name, size, before, outline: (
        f'<w:style w:type="paragraph" w:styleId="{sid}"><w:name w:val="{name}"/><w:basedOn w:val="Normal"/>'
        f'<w:next w:val="Govde"/><w:qFormat/><w:pPr><w:keepNext/><w:spacing w:before="{before}" w:after="160" w:line="276" w:lineRule="auto"/>'
        f'<w:outlineLvl w:val="{outline}"/></w:pPr><w:rPr><w:b/><w:color w:val="1F3A5F"/><w:sz w:val="{size}"/><w:szCs w:val="{size}"/></w:rPr></w:style>')
    return ('<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
            '<w:styles xmlns:w="http://schemas.openxmlformats.org/wordprocessingml/2006/main">'
            f'<w:docDefaults><w:rPrDefault><w:rPr>{font}<w:sz w:val="{BODY_SIZE}"/><w:szCs w:val="{BODY_SIZE}"/>'
            '<w:lang w:val="tr-TR"/></w:rPr></w:rPrDefault>'
            f'<w:pPrDefault><w:pPr><w:spacing w:after="120" w:line="{LINE}" w:lineRule="auto"/></w:pPr></w:pPrDefault></w:docDefaults>'
            '<w:style w:type="paragraph" w:default="1" w:styleId="Normal"><w:name w:val="Normal"/><w:qFormat/></w:style>'
            + heading("Heading1", "heading 1", 32, 0, 0)
            + heading("Heading2", "heading 2", 26, 240, 1)
            + style("Govde", "Gövde", '<w:jc w:val="both"/>')
            + style("Liste", "Liste", '<w:spacing w:after="60"/><w:jc w:val="both"/>')
            + style("Kod", "Kod", '<w:shd w:val="clear" w:color="auto" w:fill="F3F4F6"/><w:spacing w:after="0" w:line="240" w:lineRule="auto"/>'
                    '<w:ind w:left="170" w:right="170"/>',
                    f'<w:rFonts w:ascii="{CODE_FONT}" w:hAnsi="{CODE_FONT}" w:cs="{CODE_FONT}"/><w:sz w:val="{CODE_SIZE}"/>')
            + style("TabloMetni", "Tablo metni", '<w:spacing w:before="20" w:after="20" w:line="240" w:lineRule="auto"/>',
                    f'<w:sz w:val="{TABLE_SIZE}"/><w:szCs w:val="{TABLE_SIZE}"/>')
            + style("TabloSonrasi", "Tablo sonrası", '<w:spacing w:after="60" w:line="240" w:lineRule="auto"/>',
                    '<w:sz w:val="8"/>')
            + style("Alinti", "Alıntı", '<w:ind w:left="567"/><w:jc w:val="both"/>', '<w:i/><w:color w:val="44546A"/>')
            + style("Kapak", "Kapak", '<w:jc w:val="center"/><w:spacing w:after="120"/>')
            + style("TOCHeading", "TOC Heading", '<w:spacing w:after="240"/>', '<w:b/><w:color w:val="1F3A5F"/><w:sz w:val="32"/>')
            + '<w:style w:type="paragraph" w:styleId="TOC1"><w:name w:val="toc 1"/><w:basedOn w:val="Normal"/>'
              '<w:pPr><w:tabs><w:tab w:val="right" w:leader="dot" w:pos="' + str(TEXT_W) + '"/></w:tabs>'
              '<w:spacing w:before="60" w:after="0" w:line="276" w:lineRule="auto"/></w:pPr><w:rPr><w:b/></w:rPr></w:style>'
            + '<w:style w:type="paragraph" w:styleId="TOC2"><w:name w:val="toc 2"/><w:basedOn w:val="Normal"/>'
              '<w:pPr><w:tabs><w:tab w:val="right" w:leader="dot" w:pos="' + str(TEXT_W) + '"/></w:tabs>'
              '<w:spacing w:after="0" w:line="276" w:lineRule="auto"/><w:ind w:left="284"/></w:pPr></w:style>'
            + '<w:style w:type="table" w:customStyle="1" w:styleId="Tablo"><w:name w:val="Tablo"/>'
              '<w:tblPr><w:tblBorders>'
              + "".join(f'<w:{b} w:val="single" w:sz="4" w:space="0" w:color="A6B0BD"/>'
                        for b in ("top", "left", "bottom", "right", "insideH", "insideV"))
              + '</w:tblBorders><w:tblCellMar><w:left w:w="80" w:type="dxa"/><w:right w:w="80" w:type="dxa"/></w:tblCellMar>'
              '</w:tblPr></w:style>'
            + '</w:styles>')


def image_xml(rel_id, cx, cy):
    return (f'<w:r><w:drawing><wp:inline distT="0" distB="0" distL="0" distR="0">'
            f'<wp:extent cx="{cx}" cy="{cy}"/><wp:docPr id="1" name="Kapak"/>'
            '<wp:cNvGraphicFramePr><a:graphicFrameLocks noChangeAspect="1"/></wp:cNvGraphicFramePr>'
            '<a:graphic><a:graphicData uri="http://schemas.openxmlformats.org/drawingml/2006/picture">'
            f'<pic:pic><pic:nvPicPr><pic:cNvPr id="1" name="kapak.jpg"/><pic:cNvPicPr/></pic:nvPicPr>'
            f'<pic:blipFill><a:blip r:embed="{rel_id}"/><a:stretch><a:fillRect/></a:stretch></pic:blipFill>'
            f'<pic:spPr><a:xfrm><a:off x="0" y="0"/><a:ext cx="{cx}" cy="{cy}"/></a:xfrm>'
            '<a:prstGeom prst="rect"><a:avLst/></a:prstGeom></pic:spPr></pic:pic>'
            '</a:graphicData></a:graphic></wp:inline></w:drawing></w:r>')


def jpeg_size(data):
    i = 2
    while i < len(data):
        if data[i] != 0xFF:
            i += 1
            continue
        marker = data[i + 1]
        length = int.from_bytes(data[i + 2:i + 4], "big")
        if marker in (0xC0, 0xC1, 0xC2):
            return int.from_bytes(data[i + 7:i + 9], "big"), int.from_bytes(data[i + 5:i + 7], "big")
        i += 2 + length
    return 16, 9


def document_xml(title, body, image, cover_page=True):
    today = datetime.date.today()
    cover = [para("", spacing='<w:spacing w:before="1800"/>'),
             para(run(title.split(" — ")[0], bold=True, size=56, color="1F3A5F"), style="Kapak"),
             para(run(COVER["subtitle"], size=32, color="44546A"), style="Kapak",
                  spacing='<w:spacing w:after="600"/>')]
    if image:
        width = TEXT_W * 635   # DXA → EMU
        cover.append(para(image_xml("rIdImg", width, int(width * image[1] / image[0])), style="Kapak",
                          spacing='<w:spacing w:after="600"/>'))
    for line in COVER["lines"]:
        cover.append(para(run(line, size=24), style="Kapak"))
    cover.append(para(run(f"{MONTHS[today.month - 1]} {today.year}", size=24), style="Kapak"))
    toc = [para(run("İçindekiler"), style="TOCHeading", page_break=True),
           '<w:p><w:r><w:fldChar w:fldCharType="begin" w:dirty="true"/></w:r>'
           '<w:r><w:instrText xml:space="preserve"> TOC \\o "1-2" \\h \\z \\u </w:instrText></w:r>'
           '<w:r><w:fldChar w:fldCharType="separate"/></w:r>'
           + run("İçindekiler tablosu belge açılınca güncellenir (Word: sağ tık → Alanı güncelleştir).", italic=True)
           + '<w:r><w:fldChar w:fldCharType="end"/></w:r></w:p>']
    footer_ref = '<w:footerReference w:type="default" r:id="rIdFooter"/>'
    sect = (f'<w:sectPr>{footer_ref}<w:pgSz w:w="{PAGE_W}" w:h="{PAGE_H}"/>'
            f'<w:pgMar w:top="{MARGIN}" w:right="{MARGIN}" w:bottom="{MARGIN}" w:left="{MARGIN}" '
            'w:header="709" w:footer="709" w:gutter="0"/><w:titlePg/></w:sectPr>')
    return ('<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
            '<w:document xmlns:w="http://schemas.openxmlformats.org/wordprocessingml/2006/main" '
            'xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships" '
            'xmlns:wp="http://schemas.openxmlformats.org/drawingml/2006/wordprocessingDrawing" '
            'xmlns:a="http://schemas.openxmlformats.org/drawingml/2006/main" '
            'xmlns:pic="http://schemas.openxmlformats.org/drawingml/2006/picture">'
            + (f'<w:body>{"".join(cover)}{"".join(toc)}' + para("", page_break=True) if cover_page else "<w:body>")
            + body + sect + "</w:body></w:document>")


FOOTER = ('<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
          '<w:ftr xmlns:w="http://schemas.openxmlformats.org/wordprocessingml/2006/main">'
          '<w:p><w:pPr><w:jc w:val="center"/></w:pPr>'
          '<w:r><w:fldChar w:fldCharType="begin"/></w:r><w:r><w:instrText xml:space="preserve"> PAGE </w:instrText></w:r>'
          '<w:r><w:fldChar w:fldCharType="separate"/></w:r><w:r><w:t>1</w:t></w:r><w:r><w:fldChar w:fldCharType="end"/></w:r>'
          '</w:p></w:ftr>')

SETTINGS = ('<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
            '<w:settings xmlns:w="http://schemas.openxmlformats.org/wordprocessingml/2006/main">'
            '<w:updateFields w:val="true"/><w:defaultTabStop w:val="709"/><w:characterSpacingControl w:val="doNotCompress"/>'
            '<w:compat><w:compatSetting w:name="compatibilityMode" w:uri="http://schemas.microsoft.com/office/word" w:val="15"/></w:compat>'
            '</w:settings>')


def write_docx(out_path, title, body, numbering, image_path, cover_page=True):
    image, image_bytes = None, None
    if image_path and os.path.exists(image_path):
        image_bytes = open(image_path, "rb").read()
        image = jpeg_size(image_bytes)
    rels_doc = ['<Relationship Id="rIdStyles" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles" Target="styles.xml"/>',
                '<Relationship Id="rIdNum" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/numbering" Target="numbering.xml"/>',
                '<Relationship Id="rIdSettings" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/settings" Target="settings.xml"/>',
                '<Relationship Id="rIdFooter" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/footer" Target="footer1.xml"/>']
    if image:
        rels_doc.append('<Relationship Id="rIdImg" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/image" Target="media/kapak.jpg"/>')
    content_types = ('<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
                     '<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">'
                     '<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>'
                     '<Default Extension="xml" ContentType="application/xml"/>'
                     '<Default Extension="jpg" ContentType="image/jpeg"/>'
                     '<Override PartName="/word/document.xml" ContentType="application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml"/>'
                     '<Override PartName="/word/styles.xml" ContentType="application/vnd.openxmlformats-officedocument.wordprocessingml.styles+xml"/>'
                     '<Override PartName="/word/numbering.xml" ContentType="application/vnd.openxmlformats-officedocument.wordprocessingml.numbering+xml"/>'
                     '<Override PartName="/word/settings.xml" ContentType="application/vnd.openxmlformats-officedocument.wordprocessingml.settings+xml"/>'
                     '<Override PartName="/word/footer1.xml" ContentType="application/vnd.openxmlformats-officedocument.wordprocessingml.footer+xml"/>'
                     '<Override PartName="/docProps/core.xml" ContentType="application/vnd.openxmlformats-package.core-properties+xml"/>'
                     '</Types>')
    now = datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    core = ('<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
            '<cp:coreProperties xmlns:cp="http://schemas.openxmlformats.org/package/2006/metadata/core-properties" '
            'xmlns:dc="http://purl.org/dc/elements/1.1/" xmlns:dcterms="http://purl.org/dc/terms/" '
            'xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance">'
            f'<dc:title>{escape(title)} — {escape(COVER["subtitle"])}</dc:title><dc:language>tr-TR</dc:language>'
            f'<dcterms:created xsi:type="dcterms:W3CDTF">{now}</dcterms:created></cp:coreProperties>')
    with zipfile.ZipFile(out_path, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("[Content_Types].xml", content_types)
        z.writestr("_rels/.rels", '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
                   '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
                   '<Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument" Target="word/document.xml"/>'
                   '<Relationship Id="rId2" Type="http://schemas.openxmlformats.org/package/2006/relationships/metadata/core-properties" Target="docProps/core.xml"/>'
                   '</Relationships>')
        z.writestr("docProps/core.xml", core)
        z.writestr("word/document.xml", document_xml(title, body, image, cover_page))
        z.writestr("word/styles.xml", styles_xml())
        z.writestr("word/numbering.xml", numbering.xml())
        z.writestr("word/settings.xml", SETTINGS)
        z.writestr("word/footer1.xml", FOOTER)
        z.writestr("word/_rels/document.xml.rels", '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
                   '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
                   + "".join(rels_doc) + "</Relationships>")
        if image:
            z.writestr("word/media/kapak.jpg", image_bytes)


def main():
    args = [a for a in sys.argv[1:] if a != "--no-cover"]
    cover_page = "--no-cover" not in sys.argv
    if len(args) != 2:
        print(__doc__)
        return 2
    src, out = args
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    with open(src, encoding="utf-8") as f:
        title, body, numbering = convert(f.read())
    write_docx(out, title, body, numbering, os.path.join(root, COVER["image"]), cover_page)
    print("yazıldı:", out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
