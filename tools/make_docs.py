#!/usr/bin/env python3
"""Writes docs/QUADRANT2 User Manual.pdf and docs/QUADRANT2 Update History.pdf. The pictures are
drawn by the real panel script (tools/preview.js). Needs reportlab, cairosvg and node."""
import io
import subprocess
from pathlib import Path

import cairosvg
from reportlab.lib.colors import HexColor
from reportlab.lib.pagesizes import A4
from reportlab.lib.styles import ParagraphStyle
from reportlab.platypus import Image, KeepTogether, Paragraph, SimpleDocTemplate, Spacer, Table, TableStyle

ROOT = Path(__file__).resolve().parent.parent
VERSION = (ROOT / "VERSION").read_text().strip()
INK, BLUE, GREY, DARK = HexColor("#1b1e23"), HexColor("#0b6fa4"), HexColor("#59616d"), HexColor("#1b1e23")
W = A4[0] - 104
body = ParagraphStyle("b", fontName="Helvetica", fontSize=10.5, leading=15, textColor=INK, spaceAfter=6)
bullet = ParagraphStyle("u", parent=body, leftIndent=14, bulletIndent=3, spaceAfter=3)
h1 = ParagraphStyle("h", fontName="Helvetica-Bold", fontSize=16, leading=20, textColor=BLUE, spaceBefore=14, spaceAfter=7)
code = ParagraphStyle("c", parent=body, fontName="Courier", fontSize=9.5, leading=13, backColor=HexColor("#e8eef3"), borderPadding=6, spaceBefore=6, spaceAfter=10)
cell = ParagraphStyle("t", parent=body, fontSize=9.5, leading=12.5, spaceAfter=0)
cap = ParagraphStyle("cap", parent=body, fontSize=9, leading=12, textColor=GREY)

P = lambda t: Paragraph(t, body)
B = lambda *ts: [Paragraph(t, bullet, bulletText="\u2022") for t in ts]
N = lambda *ts: [Paragraph(t, bullet, bulletText=f"{i}.") for i, t in enumerate(ts, 1)]


def picture(mode, caption):
    svg = subprocess.run(["node", str(ROOT / "tools" / "preview.js"), mode], check=True, capture_output=True).stdout
    png = cairosvg.svg2png(bytestring=svg, scale=3)
    return [Image(io.BytesIO(png), W, W * 169 / 700), Paragraph(caption, cap), Spacer(1, 4)]


def table(rows, widths):
    t = Table([[Paragraph(c, cell) for c in r] for r in rows], colWidths=[W * w for w in widths])
    t.setStyle(TableStyle([("VALIGN", (0, 0), (-1, -1), "TOP"), ("LINEBELOW", (0, 0), (-1, -1), 0.4, HexColor("#c8d0d8")),
                           ("LEFTPADDING", (0, 0), (-1, -1), 4), ("TOPPADDING", (0, 0), (-1, -1), 4), ("BOTTOMPADDING", (0, 0), (-1, -1), 4)]))
    return [t, Spacer(1, 6)]


def logo():
    svg = (ROOT / "assets" / "tl_logo_ink.svg").read_bytes().replace(b"#1d1d1d", b"#ffffff")
    return Image(io.BytesIO(cairosvg.svg2png(bytestring=svg, output_width=900)), 152, 25)


def title(sub):
    big = ParagraphStyle("T", fontName="Helvetica-Bold", fontSize=26, leading=30, textColor=HexColor("#ffffff"))
    small = ParagraphStyle("S", fontName="Helvetica", fontSize=11, leading=15, textColor=HexColor("#8fdcff"))
    t = Table([[[Paragraph("QUADRANT2", big), Paragraph(f"{sub} &nbsp; v{VERSION}", small)], logo()]], colWidths=[W - 172, 172])
    t.setStyle(TableStyle([("BACKGROUND", (0, 0), (-1, -1), DARK), ("VALIGN", (0, 0), (-1, -1), "MIDDLE"), ("LEFTPADDING", (0, 0), (0, 0), 14),
                           ("TOPPADDING", (0, 0), (-1, -1), 12), ("BOTTOMPADDING", (0, 0), (-1, -1), 14)]))
    return [t, Spacer(1, 12)]


def footer(c, d):
    c.setFont("Helvetica", 8)
    c.setFillColor(GREY)
    c.drawString(52, 28, f"QUADRANT2 v{VERSION}  |  Transistor Labs  |  ticcoross.gumroad.com")
    c.drawRightString(A4[0] - 52, 28, str(d.page))


def build(path, name, story):
    SimpleDocTemplate(str(path), pagesize=A4, leftMargin=52, rightMargin=52, topMargin=46, bottomMargin=50, title=f"QUADRANT2 {name}",
                      author="Transistor Labs").build(story, onFirstPage=footer, onLaterPages=footer)


def chapter(name, *parts):  # a chapter stays whole: it moves to the next page if it doesn't fit
    flat = []
    for p in parts:
        flat += p if isinstance(p, list) else [p]
    return KeepTogether([Paragraph(name, h1)] + flat)


manual = title("User Manual") + [
    P("QUADRANT2 is a free Max for Live audio effect: an emulation of the Alesis QuadraVerb 2 multi-effects processor that runs "
      "the unit's own firmware. Up to eight effect blocks (reverb, delay, pitch and EQ) can be joined in any order.")]
manual += picture("play", "The panel. The display shows what the firmware draws.")
manual += [
    chapter("System Requirements",
            B("Ableton Live 12 Suite, or Live 12 Standard with Max for Live.", "macOS 11 Big Sur or later, Apple Silicon or Intel; or 64-bit Windows 10 or 11.",
              "The two ROM files described below. They are not included.", "Push 3: two banks of controls are set up, Main and Edit.")),
    chapter("Installing",
            N("Unzip the download and drag the <b>QUADRANT2</b> folder into Live's User Library. Keep its files together.",
              "Drop <b>QUADRANT2.amxd</b> on an audio track, a return track, or after an instrument."),
            P("<b>macOS security warning.</b> QUADRANT2 isn't notarised by Apple, so macOS may say that <i>quadrant2~.mxo</i> can't be opened or is "
              "from an unidentified developer. Close Live, open <b>Terminal</b>, type the line below with a space at the end, drag the QUADRANT2 folder "
              "into the window and press Return. Then open Live again."),
            Paragraph("xattr -dr com.apple.quarantine ", code),
            P("<b>To update,</b> quit Live completely (Cmd+Q on a Mac), replace the folder with the new one, do the security step again on a Mac, and open "
              "Live. If Live stays open, it keeps running the old engine.")),
    chapter("First start: the ROM files",
            P("The device needs two files. They are other companies' work, so they aren't included and Transistor Labs can't supply them."),
            table([["<b>File</b>", "<b>Size</b>", "<b>What it is</b>"], ["qv2_v201e.bin", "128 KB", "The unit's firmware, version 2.01"],
                   ["hd44780_a00.bin", "4 KB", "The display's characters"]], [.32, .16, .52]),
            picture("roms", "The display asks for the files that are missing."),
            P("Click <b>CHOOSE FILE</b> and pick each one. If both are in the same folder under these names, the second loads by itself. You only do "
              "this once: every copy of the device, in every Set, finds them. To replace one, click the QUADRANT2 name and then <b>LOAD A ROM</b>.")),
    chapter("The controls",
            table([["<b>Control</b>", "<b>What it does</b>"],
                   ["INPUT L, INPUT R", "Input levels. 3.33 is unity gain. The meters light at -32, -12 and -3 dB; keep CLIP dark."],
                   ["LINK", "When lit, INPUT R follows INPUT L. Switch it off and INPUT R stays where it is, free again."],
                   ["OUTPUT", "Output level. At 5.45 a dry sound comes out as loud as it went in."],
                   ["PROGRAM menu", "The 100 factory presets by name, read from your firmware. It can be automated; the change takes one to three seconds, as the unit finds and loads the program."],
                   ["VALUE wheel", "Drag round it, or scroll over it, to turn. Click it to enter. The -, ENTER and + buttons do the same."],
                   ["The 16 buttons", "The unit's own front panel keys. A lit button is the page you are on."],
                   ["PRESETS, with arrows", "Opens the preset library. The arrows load the previous or next preset."],
                   ["DETACH, ON TOP", "The panel in its own window; see below."]], [.28, .72]),
            ),
    chapter("MIDI control",
            P("Every control can be mapped to a MIDI controller or a computer key."),
            N("Click <b>MIDI</b> (or <b>KEY</b>) at the top right of Live.", "Click the control on the panel in the device, not in the detached window.",
              "Move the knob or press the button on your controller, then click MIDI again to finish."),
            P("To map the wheel to a knob, click the word <b>VALUE</b> above it. The knob then changes whatever the display is showing, by as much as you turn "
              "it. Map -, ENTER and + if you prefer buttons. Map the arrows beside PRESETS to step through your sounds.")),
    chapter("Editing a sound",
            N("Pick a preset with the PROGRAM menu, or press <b>PROGRAM</b>, turn the wheel and press <b>ENTER</b>.",
              "Choose a block with <b>BLOCK</b> left and right. The triangle in the display shows which one.",
              "Press <b>TYPE</b> to choose its effect, <b>PARAM</b> for its settings and <b>MIX</b> for its levels.",
              "The <b>lit block</b> in the display is the value you are editing. Turn the wheel to change it, and press <b>ENTER</b> for the next one (on a delay time, ENTER taps the tempo instead).",
              "Move through the pages with <b>PAGE</b> left and right.",
              "<b>ROUTING</b> joins the blocks; <b>MOD</b> sets up modulation; <b>NAME</b> renames the program.",
              "<b>COMPARE</b> plays the stored version against your edit."),
            P("Your edits are saved with the Live Set, also when you haven't stored them.")),
    chapter("The preset library",
            picture("library", "The library, with the presets of every Set."),
            B("<b>SAVE</b> keeps the current sound. Type a name, or keep the one suggested, and press Return or SAVE.",
              "<b>Click a name</b> to load it. <b>Click the star</b> to make it a favourite.",
              "The categories on the left follow the effects used. Search by typing and pressing Return; clear the field and press Return to see everything.",
              "The arrows beside PRESETS step through the list as it is filtered, so you can map them and step through your favourites only.",
              "<b>IMPORT</b> reads a .syx file with one QuadraVerb 2 program or a whole bank.",
              "<b>FOLDER</b> shows the files. Each preset is one .syx file: copy them to share them, or make folders for your own categories.",
              "<b>DELETE</b> moves the loaded preset to the folder Deleted Presets, so it can be brought back."),
            P("The unit's own <b>STORE</b> button also works, but it keeps the program inside this device in this Set only.")),
    chapter("The detached window",
            P("<b>DETACH</b> opens the whole panel in its own window. Drag its edges to any size and the panel grows or shrinks with it. With "
              "<b>ON TOP</b> lit it stays above Live; click to switch that off. The setting is saved with the Set.")),
    chapter("If something isn't right",
            table([["<b>What you see</b>", "<b>What to do</b>"],
                   ["No sound, and the display asks for files", "Load the two ROM files."],
                   ["NOT ONE OF THE TWO ROMS", "The file has the wrong size or version. The firmware must be version 2.01."],
                   ["NO ANSWER: IS AUDIO ON?", "Turn Live's audio engine on, and the device too."],
                   ["The unit behaves strangely", "Click the QUADRANT2 name, then FACTORY RESET twice. This erases the programs stored in this device, not the library."]],
                  [.4, .6])),
    chapter("Credits and licence",
            P("QUADRANT2 by <b>Transistor Labs</b>. ticcoross@gmail.com, https://ticcoross.gumroad.com/"),
            P("The emulation is al-fx-quad2 from <b>Lemus</b> (github.com/lemus-dev/lemus). Its processor core is a port of MAME's mcs51, by Steve Ellenoff, "
              "Manuel Abadia and Couriersud. QUADRANT2 is free software under the GNU Affero General Public License, version 3. The source code is at "
              "github.com/Spunkmeyer77/QUADRANT2."),
            P("Not affiliated with or endorsed by Alesis. Alesis and QuadraVerb are trademarks of their owner and are used only to say what is emulated."))]

HISTORY = [("0.1.2", "Edits kept with the Live Set", [
    "Edits that aren't stored come back when the Live Set is opened again, also in Sets saved with v0.1.0 and v0.1.1."]),
    ("0.1.1", "Clearer to edit", [
    "The value being edited is lit in the display.",
    "The PROGRAM menu lists the factory presets by name.",
    "The dark ring over the knobs in the device is gone."]),
    ("0.1.0", "First version", [
    "Emulation of the QuadraVerb 2 running firmware 2.01, with its display, 16 buttons and value wheel.",
    "LINK button: INPUT R follows INPUT L.",
    "Automatable input levels, output level and program; every button can be mapped; two banks for Push 3.",
    "Preset library shared by all Sets: save, search, categories, favourites, previous and next, .syx import.",
    "Detached window that can be resized and kept on top.",
    "Edits are saved with the Live Set, also when they aren't stored."])]
history = title("Update History")
for v, what, items in HISTORY:
    history.append(chapter(f"v{v}: {what}", B(*items)))
assert HISTORY[0][0] == VERSION, "the update history has no entry for this version"

(ROOT / "docs").mkdir(exist_ok=True)
build(ROOT / "docs" / "QUADRANT2 User Manual.pdf", "User Manual", manual)
build(ROOT / "docs" / "QUADRANT2 Update History.pdf", "Update History", history)
print("docs written")
