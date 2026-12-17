// QUADRANT2 panel (jsui, ES5). Copyright (C) 2026 Transistor Labs. AGPL-3.0-or-later.
//
// The same script draws the device and the big window (argument "big": it fills the window at any size). In the
// device, invisible live.* controls lie over the knobs and keys, so they can be mapped and
// automated; in the big window the script takes the mouse itself and moves those controls.
//
// From quadrant2~:  state n | roms f d | lcd <256 rows> | glass <64> | leds a b meter on | note s
// From the patch:   ctl <name> <value>
// Outlet 0, to quadrant2~:  key n | wheel n | push | loadrom | factory | refresh
// Outlet 1, to the patch:   open | set <inputl|inputr|output|program|ontop> <value>

autowatch = 1;
inlets = 1;
outlets = 2;

mgraphics.init();
mgraphics.relative_coords = 0;
mgraphics.autofill = 0;

var VERSION = "0.1.0";
var STORE = "https://ticcoross.gumroad.com/";
var EMAIL = "ticcoross@gmail.com";
var BIG = jsarguments.length > 1 && jsarguments[1] === "big";
var W = 700, H = 169;
var Z = BIG ? 2 : 1, OX = 0, OY = 0, winW = W * Z, winH = H * Z; // scale, margins, window size

var C = {
	bg: [27, 30, 35], edge: [52, 58, 67], txt: [238, 241, 245], sub: [169, 178, 191],
	key: [44, 50, 58], line: [74, 83, 95], on: [92, 200, 255], onink: [6, 32, 46],
	glass: [6, 21, 30], ink: [143, 220, 255], dim: [24, 52, 68], knob: [58, 66, 77], clip: [255, 120, 60]
};

// ---- Layout (tools/make_device.py places the live.* controls by the same numbers) ----------

var LCD = { x: 108, y: 25, w: 394, h: 77 };
var KW = 45.75, KH = 26, KX = 108, KY = [107, 137], KP = 49.75;
// name, the unit's key number, its light: [latch, bit]
var KEYS = [
	["PROGRAM", 3, [1, 2]], ["COMPARE", 2, [1, 1]], ["<BLOCK", 1, null], ["BLOCK>", 0, null],
	["TYPE", 8, [1, 0]], ["ROUTING", 9, [0, 7]], ["PARAM", 10, [0, 6]], ["MIX", 11, [0, 5]],
	["STORE", 7, [1, 3]], ["BYPASS", 6, [0, 0]], ["<PAGE", 5, null], ["PAGE>", 4, null],
	["GLOBAL", 12, [0, 1]], ["NAME", 13, [0, 2]], ["MIDI", 14, [0, 3]], ["MOD", 15, [0, 4]]
];
var KNOBS = [
	{ name: "inputl", label: "INPUT L", x: 30, y: 54, r: 16, init: 3.33 },
	{ name: "inputr", label: "INPUT R", x: 76, y: 54, r: 16, init: 3.33 },
	{ name: "output", label: "OUTPUT", x: 647, y: 98, r: 20, init: 5.45 }
];
var WHEEL = { x: 552, y: 80, r: 37 };
var VKEYS = [["-", 512, 22], ["ENTER", 536, 32], ["+", 570, 22]], VY = 137;
var MENU = { x: 602, y: 36, w: 90, h: 16 }, OPEN = { x: 602, y: 143, w: 52, h: 20 }, TOP = { x: 657, y: 143, w: 35, h: 20 };

// ---- State ---------------------------------------------------------------------------------

var ustate = -1, uroms = [0, 0], lcdRows = [], cg = [], uleds = [255, 255, 255, 0], noteText = "", noteUntil = 0;
var ctlv = { inputl: 3.33, inputr: 3.33, output: 5.45, program: 0, ontop: 1 };
var about = 0, sureUntil = 0, hits = [], drag = null, angle = 0, pressedKey = -1;

function now() { return new Date().getTime(); }
function redraw() { mgraphics.redraw(); }
function later(ms) { var t = new Task(function () { redraw(); }, this); t.schedule(ms); }

function anything() {
	var a = arrayfromargs(arguments), m = messagename;
	if (m === "state") ustate = a[0];
	else if (m === "roms") uroms = a;
	else if (m === "lcd") lcdRows = a;
	else if (m === "glass") cg = a;
	else if (m === "leds") uleds = a;
	else if (m === "note") { noteText = String(a[0]); noteUntil = now() + 2500; later(2600); }
	else if (m === "ctl" && a.length > 1) ctlv[a[0]] = a[1];
	else return; // program and the rest are for the patch
	redraw();
}

// Glass bit, column 0-39 and row 0-7 (Lemus, machines/qv2/docs/firmware.md, "The glass").
function bit(c, r) { return c >= 0 && c < 40 && ((cg[Math.floor(c / 5) * 8 + r] >> (4 - c % 5)) & 1) === 1; }
function lit(latch, b) { return ustate === 2 && ((uleds[latch] >> b) & 1) === 0; }

// ---- Drawing -------------------------------------------------------------------------------

function rgb(c, a) { mgraphics.set_source_rgba(c[0] / 255, c[1] / 255, c[2] / 255, a === undefined ? 1 : a); }
function frect(x, y, w, h) { mgraphics.rectangle(x, y, w, h); mgraphics.fill(); }
function rrect(x, y, w, h, r) { mgraphics.rectangle_rounded(x, y, w, h, r * 2, r * 2); mgraphics.fill(); }
function oval(x, y, r) { mgraphics.ellipse(x - r, y - r, r * 2, r * 2); mgraphics.fill(); }
function line(x0, y0, x1, y1, w) { mgraphics.set_line_width(w); mgraphics.move_to(x0, y0); mgraphics.line_to(x1, y1); mgraphics.stroke(); }
function tri(a, b, c, d, e, f) { mgraphics.move_to(a, b); mgraphics.line_to(c, d); mgraphics.line_to(e, f); mgraphics.close_path(); mgraphics.fill(); }
function text(t, x, y, size, align, plain) {
	mgraphics.select_font_face(plain ? "Arial" : "Arial Bold");
	mgraphics.set_font_size(size);
	var w = mgraphics.text_measure(t)[0];
	mgraphics.move_to(align === "l" ? x : align === "r" ? x - w : x - w / 2, y + size * 0.36);
	mgraphics.show_text(t);
}
function button(x, y, w, h, label, size, isOn) {
	rgb(C.line); rrect(x, y, w, h, 2.5);
	rgb(isOn ? C.on : C.key); rrect(x + 0.8, y + 0.8, w - 1.6, h - 1.6, 2);
	rgb(isOn ? C.onink : C.txt);
	var left = label.charAt(0) === "<", right = label.charAt(label.length - 1) === ">";
	var cx = x + w / 2, cy = y + h / 2;
	if (left) { text(label.substr(1), cx + 4, cy, size); tri(x + 5, cy, x + 9, cy - 3, x + 9, cy + 3); }
	else if (right) { text(label.substr(0, label.length - 1), cx - 4, cy, size); tri(x + w - 5, cy, x + w - 9, cy - 3, x + w - 9, cy + 3); }
	else text(label, cx, cy, size);
}
function hit(x, y, w, h, act) { hits.push({ x: x, y: y, w: w, h: h, act: act }); }
function arcLine(x, y, r, a0, a1, w) {
	var n = Math.max(2, Math.ceil((a1 - a0) / 0.12));
	mgraphics.set_line_width(w);
	for (var i = 0; i <= n; i++) {
		var a = a0 + (a1 - a0) * i / n, px = x + r * Math.sin(a), py = y - r * Math.cos(a);
		if (i === 0) mgraphics.move_to(px, py); else mgraphics.line_to(px, py);
	}
	mgraphics.stroke();
}
function knob(k) {
	var v = ctlv[k.name] / 10, a0 = -2.356, a = a0 + 4.712 * v, s = Math.sin(a), c = Math.cos(a);
	rgb(C.txt); text(k.label, k.x, k.y - k.r - 6, 8);
	rgb(C.edge); arcLine(k.x, k.y, k.r, a0, 2.356, 2.4);
	if (v > 0.005) { rgb(C.on); arcLine(k.x, k.y, k.r, a0, a, 2.4); }
	rgb(C.knob); oval(k.x, k.y, k.r - 3.5);
	rgb(C.txt); line(k.x + s * (k.r - 11), k.y - c * (k.r - 11), k.x + s * (k.r - 5), k.y - c * (k.r - 5), 2.2);
	rgb(C.sub); text(Number(ctlv[k.name]).toFixed(2), k.x, k.y + k.r + 5, 8);
}

function drawLine() {
	// the 32 characters as the display's own dots: the dark ones faintly, the lit ones over them
	var x0 = LCD.x + 8, y0 = LCD.y + 7, p = 11.8, d = p / 6, i, r, b, v;
	for (var pass = 0; pass < 2; pass++) {
		var any = false;
		for (i = 0; i < 32; i++)
			for (r = 0; r < 8; r++) {
				v = lcdRows[i * 8 + r] || 0;
				for (b = 0; b < 5; b++)
					if ((((v >> (4 - b)) & 1) === 1) === (pass === 1)) {
						mgraphics.rectangle(x0 + i * p + b * d, y0 + r * d, d - 0.3, d - 0.3);
						any = true;
					}
			}
		rgb(pass === 1 ? C.ink : C.dim, pass === 1 ? 1 : 0.45);
		if (any) mgraphics.fill();
	}
}

var SEG = { a: [0, 0, 1, 0], b: [1, 0, 1, 0.5], c: [1, 0.5, 1, 1], d: [0, 1, 1, 1], e: [0, 0.5, 0, 1], f: [0, 0, 0, 0.5], g: [0, 0.5, 1, 0.5] };
var SEGROW = "dcegbfa", FN = ["EQ", "PCH", "DLY", "RVB"];
var PAGEBITS = [[1, 7], [1, 5], [1, 3], [1, 1], [0, 1], [2, 6], [2, 4], [2, 2]];
var LINEBITS = [[1, 6], [1, 4], [1, 2], [0, 2], [0, 0], [2, 5], [2, 3], [2, 1]];

function drawGlass() {
	var i, k, s, on;
	function ink(b) { rgb(b ? C.ink : C.dim); }
	function seg(b, x0, y0, x1, y1) { if (b) { rgb(C.ink); line(x0, y0, x1, y1, 1); } }
	// the program number
	for (i = 0; i < 2; i++)
		for (s in SEG) {
			on = ((cg[1 + SEGROW.indexOf(s)] >> (i === 0 ? 1 : 0)) & 1) === 1;
			ink(on);
			var g = SEG[s], dx = LCD.x + 10 + i * 14;
			line(dx + g[0] * 9, 59 + g[1] * 21, dx + g[2] * 9, 59 + g[3] * 21, 2);
		}
	ink(bit(3, 0)); text("PRESET", 147, 59, 6, "l");
	ink(bit(4, 0)); text("EDITED", 147, 67, 6, "l");
	ink(true); text("PAGE", 147, 78, 6, "l");
	for (i = 0; i < 8; i++) {
		ink(bit(PAGEBITS[i][0], PAGEBITS[i][1])); text(String(i + 1), 149 + i * 5.6, 87, 6);
		if (bit(LINEBITS[i][0], LINEBITS[i][1])) { rgb(C.ink); frect(147 + i * 5.6, 91, 4, 1); }
	}
	// the eight blocks and the routes between them
	var bx = 216, bp = 32.6, bw = 20, top = 62, bot = 91, ym = 76.5, yT = 57.5, yB = 96;
	var inX = 203, outX = 487;
	ink(true); text("IN", inX - 3, top + 3, 6); text("L", inX - 3, ym - 4, 5.5); text("R", inX - 3, ym + 5, 5.5);
	text("OUT", outX + 4, top + 3, 6); text("L", outX + 5, ym - 4, 5.5); text("R", outX + 5, ym + 5, 5.5);
	for (k = -1; k < 8; k++) {
		var c0 = 4 * (k + 1) + 3, x0 = bx + bp * k, x1 = k < 0 ? inX : x0 + bw, nx = k === 7 ? outX : bx + bp * (k + 1);
		var cgx = k < 0 ? 6 : c0 + 3, xd = nx - 4.5;
		if (k >= 0) {
			on = bit(c0, 2) || bit(c0, 4) || bit(c0 + 1, 1) || bit(c0 + 2, 5);
			rgb(on ? C.ink : C.dim);
			mgraphics.set_line_width(1);
			mgraphics.rectangle_rounded(x0, top, bw, bot - top, 4, 4);
			mgraphics.stroke();
			ink(on); text(String(k + 1), x0 + bw / 2, top + 5.5, 5.5);
			for (i = 0; i < 4; i++)
				if (bit(c0 + 1, 5 - i)) { rgb(C.ink); text(FN[i], x0 + bw / 2, ym, 7.5); }
			for (i = 0; i < 3; i++)
				if (on && bit(c0 + 2, 4 - i)) { rgb(C.ink); text("LMR".charAt(i), x0 + 4.5 + i * 5.5, bot - 5.5, 5); }
			if (bit(c0, 5)) { rgb(C.ink); tri(x0 + bw / 2 - 3, top - 4, x0 + bw / 2 + 3, top - 4, x0 + bw / 2, top - 0.8); }
			if (bit(c0, 3)) { rgb(C.ink); tri(x0 - 3.2, ym - 2, x0 - 3.2, ym + 2, x0 - 0.6, ym); }
			// routes over and under the block, and its outputs to the buses
			seg(bit(c0, 6) || bit(c0 + 1, 6), x0 - 4.5, yT, x1 + 2.5, yT);
			seg(bit(c0, 1) || bit(c0 + 1, 0), x0 - 4.5, yB, x1 + 2.5, yB);
			seg(bit(c0 + 2, 6), x1, ym - 5, x1 + 2.5, ym - 5); seg(bit(c0 + 2, 6), x1 + 2.5, ym - 5, x1 + 2.5, yT);
			seg(bit(c0 + 2, 1), x1, ym + 5, x1 + 2.5, ym + 5); seg(bit(c0 + 2, 1), x1 + 2.5, ym + 5, x1 + 2.5, yB);
			seg(bit(c0 + 2, 6) || bit(cgx, 6) || bit(cgx, 5), x1 + 2.5, yT, xd, yT);
			seg(bit(c0 + 2, 1) || bit(cgx, 1) || bit(cgx, 2), x1 + 2.5, yB, xd, yB);
			seg(bit(cgx, 5) && k < 7, xd, yT, xd, ym);
			seg(bit(cgx, 2) && k < 7, xd, yB, xd, ym);
		} else {
			seg(bit(6, 6), x1, ym - 4, x1 + 3, ym - 4); seg(bit(6, 6), x1 + 3, ym - 4, x1 + 3, yT); seg(bit(6, 6), x1 + 3, yT, xd, yT);
			seg(bit(6, 1), x1, ym + 5, x1 + 3, ym + 5); seg(bit(6, 1), x1 + 3, ym + 5, x1 + 3, yB); seg(bit(6, 1), x1 + 3, yB, xd, yB);
			seg(bit(6, 2), xd, yB, xd, ym);
		}
		if (k < 7) {
			seg(bit(cgx, 4), x1, ym - 4, xd, ym);
			seg(bit(cgx, 3), x1, ym + 5, xd, ym);
			seg(bit(cgx, 3) || bit(cgx, 4) || (k >= 0 && (bit(cgx, 5) || bit(cgx, 2))), xd, ym, nx - 3, ym);
		}
	}
	seg(bit(39, 7), outX - 4, yT, outX - 4, ym - 4); seg(bit(39, 6), outX - 4, ym - 4, outX + 2, ym - 4);
	seg(bit(39, 2), outX - 4, yB, outX - 4, ym + 5); seg(bit(39, 1), outX - 4, ym + 5, outX + 2, ym + 5);
}

function drawRoms() {
	rgb(C.ink); text("Load your two ROM files to start", LCD.x + 12, LCD.y + 13, 11, "l");
	rgb(C.sub); text("They are not included. You only do this once: every copy of the device finds them.", LCD.x + 12, LCD.y + 26, 7, "l", true);
	var rows = [["Firmware 2.01", "qv2_v201e.bin, 128 KB"], ["Display characters", "hd44780_a00.bin, 4 KB"]];
	for (var i = 0; i < 2; i++) {
		var y = LCD.y + 36 + i * 19;
		rgb(uroms[i] ? C.on : C.txt); text(rows[i][0], LCD.x + 12, y + 8, 8.5, "l");
		rgb(C.sub); text(rows[i][1], LCD.x + 118, y + 8, 8, "l", true);
		if (uroms[i]) { rgb(C.on); text("LOADED", LCD.x + LCD.w - 46, y + 8, 8); }
		else {
			button(LCD.x + LCD.w - 82, y, 72, 16, "CHOOSE FILE", 7.5, false);
			hit(LCD.x + LCD.w - 82, y, 72, 16, function () { outlet(0, "loadrom"); });
		}
	}
}

function drawAbout() {
	var x = LCD.x, y = LCD.y;
	rgb(C.on); rrect(x, y, LCD.w, LCD.h, 4);
	rgb(C.bg); rrect(x + 1.2, y + 1.2, LCD.w - 2.4, LCD.h - 2.4, 3);
	rgb(C.txt); text("QUADRANT2", x + 12, y + 14, 14, "l");
	rgb(C.on); text("v" + VERSION, x + 104, y + 15, 9, "l");
	rgb(C.sub); text("by Transistor Labs", x + 142, y + 15, 8.5, "l");
	rgb(C.txt); text(EMAIL, x + 12, y + 30, 8, "l", true);
	rgb(C.on); text(STORE, x + 142, y + 30, 8, "l");
	hit(x + 140, y + 23, 140, 14, function () { max.launchbrowser(STORE); });
	rgb(C.sub);
	text("Emulation: Lemus al-fx-quad2 by lemus-dev (with MAME's 8051 core). Free software, GNU AGPL v3.", x + 12, y + 43, 6.5, "l", true);
	text("An emulation of the Alesis QuadraVerb 2. Not affiliated with or endorsed by Alesis.", x + 12, y + 52, 6.5, "l", true);
	var sure = now() < sureUntil;
	button(x + 12, y + 59, 92, 14, sure ? "CLICK AGAIN TO ERASE" : "FACTORY RESET", 6.5, sure);
	hit(x + 12, y + 59, 92, 14, function () {
		if (now() < sureUntil) { sureUntil = 0; about = 0; outlet(0, "factory"); }
		else { sureUntil = now() + 3000; later(3100); }
	});
	button(x + 110, y + 59, 72, 14, "LOAD A ROM", 6.5, false);
	hit(x + 110, y + 59, 72, 14, function () { about = 0; outlet(0, "loadrom"); });
	button(x + LCD.w - 60, y + 59, 48, 14, "CLOSE", 6.5, false);
	hit(x + LCD.w - 60, y + 59, 48, 14, function () { about = 0; });
}

function paint() {
	var i, j;
	hits = [];
	mgraphics.save();
	rgb(C.bg); frect(0, 0, winW, winH);
	mgraphics.translate(OX, OY);
	mgraphics.scale(Z, Z);

	rgb(C.txt); text("QUADRANT2", 8, 12, 13, "l");
	hit(4, 2, 180, 19, function () { about = about ? 0 : 1; });
	rgb(C.sub); text("Transistor Labs", 100, 13, 8.5, "l");
	text("ticcoross.gumroad.com", 660, 12, 8, "r", true);
	hit(560, 2, 102, 19, function () { max.launchbrowser(STORE); });
	rgb(C.txt); text("v" + VERSION, 692, 12, 8.5, "r");

	for (i = 0; i < KNOBS.length; i++) knob(KNOBS[i]);

	// the input meter: -32, -12, -3 dB and CLIP, left over right
	for (i = 0; i < 2; i++) {
		rgb(C.txt); text(i ? "R" : "L", 11, 131 + i * 12, 8);
		for (j = 0; j < 4; j++) {
			rgb(lit(2, (i ? 3 : 7) - j) ? (j === 3 ? C.clip : C.on) : C.edge);
			rrect(19 + j * 19.5, 127.5 + i * 12, 17.5, 7, 1);
		}
	}
	rgb(C.sub);
	var marks = ["-32", "-12", "-3", "CLIP"];
	for (j = 0; j < 4; j++) text(marks[j], 27.7 + j * 19.5, 157, 7);

	rgb(C.edge); rrect(LCD.x, LCD.y, LCD.w, LCD.h, 4);
	rgb(C.glass); rrect(LCD.x + 1, LCD.y + 1, LCD.w - 2, LCD.h - 2, 3);
	if (about) drawAbout();
	else if (ustate === 2) { drawLine(); drawGlass(); }
	else if (ustate === 0) drawRoms();
	else { rgb(C.ink); text("Starting...", LCD.x + LCD.w / 2, LCD.y + LCD.h / 2, 11); }
	if (now() < noteUntil) {
		rgb(C.on); rrect(LCD.x + 97, LCD.y + 28, 200, 20, 3);
		rgb(C.onink); text(noteText, LCD.x + 197, LCD.y + 38, 9);
	}

	for (i = 0; i < 16; i++) {
		var kx = KX + (i % 8) * KP, ky = KY[Math.floor(i / 8)], led = KEYS[i][2];
		button(kx, ky, KW, KH, KEYS[i][0], 7.1, pressedKey === i || (led !== null && lit(led[0], led[1])));
		if (BIG) (function (n) { hit(kx, ky, KW, KH, function () { tap(n); }); })(i);
	}

	rgb(C.txt); text("VALUE", WHEEL.x, 33, 8);
	rgb(C.line); oval(WHEEL.x, WHEEL.y, WHEEL.r);
	rgb(C.knob); oval(WHEEL.x, WHEEL.y, WHEEL.r - 1.5);
	var dx = WHEEL.x + Math.sin(angle) * 20, dy = WHEEL.y - Math.cos(angle) * 20;
	rgb(C.line); oval(dx, dy, 9.5); rgb(C.glass); oval(dx, dy, 8.5);
	for (i = 0; i < 3; i++) {
		button(VKEYS[i][1], VY, VKEYS[i][2], KH, VKEYS[i][0], i === 1 ? 7.5 : 12, false);
		if (BIG) (function (n) { hit(VKEYS[n][1], VY, VKEYS[n][2], KH, function () { if (n === 1) outlet(0, "push"); else turn(n - 1); }); })(i);
	}

	rgb(C.txt); text("PROGRAM", MENU.x, 30, 8, "l");
	if (BIG) {
		button(MENU.x, MENU.y, 20, MENU.h, "-", 11, false);
		button(MENU.x + 70, MENU.y, 20, MENU.h, "+", 11, false);
		rgb(C.txt); text("P" + (ctlv.program < 10 ? "0" : "") + ctlv.program, MENU.x + 45, MENU.y + 8, 10);
		hit(MENU.x, MENU.y, 20, MENU.h, function () { outlet(1, "set", "program", (ctlv.program + 99) % 100); });
		hit(MENU.x + 70, MENU.y, 20, MENU.h, function () { outlet(1, "set", "program", (ctlv.program + 1) % 100); });
	} else {
		button(OPEN.x, OPEN.y, OPEN.w, OPEN.h, "DETACH", 7.5, false);
		hit(OPEN.x, OPEN.y, OPEN.w, OPEN.h, function () { outlet(1, "open"); });
	}
	button(TOP.x, TOP.y, TOP.w, TOP.h, "ON TOP", 7, Number(ctlv.ontop) > 0);
	if (BIG) hit(TOP.x, TOP.y, TOP.w, TOP.h, function () { outlet(1, "set", "ontop", Number(ctlv.ontop) > 0 ? 0 : 1); });
	mgraphics.restore();
}

// ---- The detached window: the panel follows its size, in proportion and centred -------------

function fit(w, h) {
	winW = w; winH = h;
	Z = Math.max(0.3, Math.min(w / W, h / H));
	OX = Math.max(0, (w - W * Z) / 2);
	OY = Math.max(0, (h - H * Z) / 2);
}
function follow() {
	var wind = this.patcher ? this.patcher.wind : null;
	if (!wind || !wind.visible) return;
	var s = wind.size;
	if (!s || s[0] < 50 || s[1] < 20 || (s[0] === winW && s[1] === winH)) return;
	fit(s[0], s[1]);
	this.box.setboxattr("patching_rect", [0, 0, winW, winH]);
	this.box.setboxattr("presentation_rect", [0, 0, winW, winH]);
	redraw();
}
follow.local = 1;
fit.local = 1;
if (BIG) {
	var follower = new Task(follow, this);
	follower.interval = 100;
	follower.repeat();
}
function notifydeleted() { if (BIG) follower.cancel(); }
notifydeleted.local = 1;

// ---- Mouse ---------------------------------------------------------------------------------

function tap(n) {
	outlet(0, "key", KEYS[n][1]);
	pressedKey = n;
	var t = new Task(function () { pressedKey = -1; redraw(); }, this);
	t.schedule(120);
}
function turn(d) { angle += d * 0.26; outlet(0, "wheel", d); redraw(); }

function inCircle(x, y, c, r) { return (x - c.x) * (x - c.x) + (y - c.y) * (y - c.y) <= r * r; }

function onclick(x, y, but, cmd, shift) {
	x = (x - OX) / Z; y = (y - OY) / Z;
	for (var i = hits.length - 1; i >= 0; i--) {
		var h = hits[i];
		if (x >= h.x && x < h.x + h.w && y >= h.y && y < h.y + h.h) { h.act(); redraw(); return; }
	}
	if (inCircle(x, y, WHEEL, WHEEL.r)) { drag = { wheel: 1, x: x, y: y, rest: 0, moved: 0 }; return; }
	if (BIG)
		for (i = 0; i < KNOBS.length; i++)
			if (inCircle(x, y, KNOBS[i], KNOBS[i].r + 2)) drag = { knob: KNOBS[i], y: y, v: Number(ctlv[KNOBS[i].name]) };
}
onclick.local = 1;

function ondrag(x, y, but, cmd, shift) {
	x = (x - OX) / Z; y = (y - OY) / Z;
	if (!drag) return;
	if (drag.wheel) {
		if (!but) { // a click without a turn is the wheel's push
			if (!drag.moved) outlet(0, "push");
			drag = null;
			return;
		}
		// round the centre as a hand turns it, near the centre up and down
		var ax = drag.x - WHEEL.x, ay = drag.y - WHEEL.y, bx = x - WHEEL.x, by = y - WHEEL.y, d;
		if (ax * ax + ay * ay > 100 && bx * bx + by * by > 100) d = Math.atan2(ax * by - ay * bx, ax * bx + ay * by) / 0.26;
		else d = (drag.y - y) / 5;
		drag.x = x; drag.y = y;
		drag.rest += d;
		var n = drag.rest > 0 ? Math.floor(drag.rest) : Math.ceil(drag.rest);
		if (n !== 0) { drag.rest -= n; drag.moved = 1; turn(n); }
		return;
	}
	if (!but) { drag = null; return; }
	var v = drag.v + (drag.y - y) * (shift ? 0.01 : 0.07);
	drag.v = v < 0 ? 0 : v > 10 ? 10 : v;
	drag.y = y;
	outlet(1, "set", drag.knob.name, drag.v);
}
ondrag.local = 1;

function ondblclick(x, y, but, cmd, shift) {
	if (BIG)
		for (var i = 0; i < KNOBS.length; i++)
			if (inCircle((x - OX) / Z, (y - OY) / Z, KNOBS[i], KNOBS[i].r + 2)) { outlet(1, "set", KNOBS[i].name, KNOBS[i].init); return; }
	onclick(x, y, but, cmd, shift);
}
ondblclick.local = 1;

var scroll = 0;
function onwheel(x, y, dx, dy) {
	if (!inCircle((x - OX) / Z, (y - OY) / Z, WHEEL, WHEEL.r)) return;
	scroll += dy * 4;
	var n = scroll > 0 ? Math.floor(scroll) : Math.ceil(scroll);
	if (n !== 0) { scroll -= n; turn(n > 5 ? 5 : n < -5 ? -5 : n); }
}
onwheel.local = 1;

function onresize() { redraw(); }
onresize.local = 1;
