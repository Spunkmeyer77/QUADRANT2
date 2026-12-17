// Draws the panel script without Max, as an SVG: node tools/preview.js <mode> [big [width height]] > out.svg
// Modes: play, roms, about, library. The display's letters here are drawn for the preview only.
const fs = require('fs'), path = require('path');
const mode = process.argv[2] || 'play', big = process.argv[3] === 'big';
const W = big ? Number(process.argv[4] || 1400) : 700, H = big ? Number(process.argv[5] || 338) : 169;
let out = [], d = '', col = '#000', op = 1, lw = 1, font = 10, bold = true, pos = [0, 0], off = [0, 0];
const f = (v) => (Math.round(v * 100) / 100).toString();
const ell = (x, y, w, h) => `M${f(x)} ${f(y + h / 2)}a${f(w / 2)} ${f(h / 2)} 0 1 0 ${f(w)} 0a${f(w / 2)} ${f(h / 2)} 0 1 0 ${f(-w)} 0z`;
global.mgraphics = {
	init() {}, redraw() {}, save() { out.push('<g>'); }, restore() { out.push('</g>'); },
	translate(a, b) { out.push(`</g><g transform="translate(${a} ${b})">`); off = [a, b]; },
	scale(a, b) { out.push(`</g><g transform="translate(${off}) scale(${a} ${b})">`); },
	set_source_rgba(r, g, b, a) { col = `rgb(${[r, g, b].map((v) => Math.round(v * 255))})`; op = a; },
	rectangle(x, y, w, h) { d += `M${f(x)} ${f(y)}h${f(w)}v${f(h)}h${f(-w)}z`; },
	rectangle_rounded(x, y, w, h, rw) { const r = rw / 2; d += `M${f(x + r)} ${f(y)}h${f(w - 2 * r)}a${r} ${r} 0 0 1 ${r} ${r}v${f(h - 2 * r)}a${r} ${r} 0 0 1 ${-r} ${r}h${f(2 * r - w)}a${r} ${r} 0 0 1 ${-r} ${-r}v${f(2 * r - h)}a${r} ${r} 0 0 1 ${r} ${-r}z`; },
	ellipse(x, y, w, h) { d += ell(x, y, w, h); },
	move_to(x, y) { pos = [x, y]; d += `M${f(x)} ${f(y)}`; }, line_to(x, y) { d += `L${f(x)} ${f(y)}`; }, close_path() { d += 'z'; },
	set_line_width(w) { lw = w; },
	fill() { out.push(`<path d="${d}" fill="${col}" fill-opacity="${op}"/>`); d = ''; },
	stroke() { out.push(`<path d="${d}" fill="none" stroke="${col}" stroke-opacity="${op}" stroke-width="${lw}"/>`); d = ''; },
	select_font_face(n) { bold = /Bold/.test(n); }, set_font_size(s) { font = s; },
	text_measure(t) { let w = 0; for (const c of t) w += /[ilI.,:'|]/.test(c) ? 0.28 : /[mwMW@]/.test(c) ? 0.86 : /[A-Z]/.test(c) ? 0.69 : 0.555; return [w * font * (bold ? 1.02 : 0.95), font]; },
	show_text(t) { out.push(`<text x="${f(pos[0])}" y="${f(pos[1])}" font-family="Liberation Sans,Arial" font-weight="${bold ? 700 : 400}" font-size="${font}" fill="${col}">${t.replace(/&/g, '&amp;').replace(/</g, '&lt;')}</text>`); d = ''; }
};
global.outlet = () => {}; global.arrayfromargs = (a) => Array.from(a); global.Task = function () { this.schedule = this.repeat = () => {}; };
global.max = {}; global.jsarguments = ['x'].concat(big ? ['big'] : []);
const FONT = {
	'P': [30, 17, 17, 30, 16, 16, 16], 'R': [30, 17, 17, 30, 20, 18, 17], 'O': [14, 17, 17, 17, 17, 17, 14], 'G': [14, 17, 16, 23, 17, 17, 15],
	':': [0, 12, 12, 0, 12, 12, 0], 'r': [0, 0, 22, 25, 16, 16, 16], 'e': [0, 0, 14, 17, 31, 16, 14], 's': [0, 0, 14, 16, 14, 1, 30],
	't': [8, 8, 28, 8, 8, 9, 6], '0': [14, 17, 19, 21, 25, 17, 14], '"': [10, 10, 10, 0, 0, 0, 0], 'C': [14, 17, 16, 16, 16, 17, 14],
	'o': [0, 0, 14, 17, 17, 17, 14], 'n': [0, 0, 22, 25, 17, 17, 17], 'c': [0, 0, 14, 16, 16, 17, 14], 'H': [17, 17, 17, 31, 17, 17, 17],
	'a': [0, 0, 14, 1, 15, 17, 15], 'l': [12, 4, 4, 4, 4, 4, 14]
};
const rows = [];
for (const c of 'PROG: Preset 00 "Concert Hall  "') for (let y = 0; y < 8; y++) rows.push((FONT[c] || [])[y] || 0);
const glass = new Array(64).fill(0);
const on = (c, r) => { glass[Math.floor(c / 5) * 8 + r] |= 1 << (4 - c % 5); };
for (const r of [1, 2, 3, 5, 6, 7]) { on(3, r); on(4, r); }
on(3, 0); on(1, 7); on(1, 5); on(1, 3); on(1, 6);
const block = (k, fn, ch) => { const c = 4 * k + 3; for (const [o, r] of [[0, 2], [0, 4], [1, 1], [2, 5], [0, 3]]) on(c + o, r); on(c + 1, 5 - fn); for (const n of ch) on(c + 2, 4 - n); };
block(1, 3, [0, 2]); block(2, 0, [1]); block(3, 2, [0, 2]);
on(7, 5); on(6, 4); on(6, 3); on(10, 4); on(10, 3); on(14, 4);       // straight through 1, 2, 3
on(17, 6); on(17, 1); for (const k of [4, 5, 6, 7, 8]) { on(4 * k + 3, 6); on(4 * k + 3, 1); on(4 * k + 6, 6); on(4 * k + 6, 1); }
on(39, 7); on(39, 6); on(39, 2); on(39, 1);                           // and block 3 to both outputs
const src = fs.readFileSync(path.join(__dirname, '..', 'device', 'quadrant2_panel.js'), 'utf8');
const msg = (name, ...a) => `messagename=${JSON.stringify(name)};anything(...${JSON.stringify(a)});`;
const mine = [['Cathedral Pad', 'Reverb', 1], ['Dark Plate', 'Reverb', 0], ['Dub Echo', 'Delay', 1], ['Tape Wobble', 'Delay', 0], ['Octave Shimmer', 'Pitch', 1], ['Detuned Wide', 'Pitch', 0], ['Drexciya Deep', 'Multi', 1], ['Lead Space', 'Multi', 0], ['Snare Gate', 'Reverb', 0], ['Ping Pong 3-16', 'Delay', 0]];
const lib = msg('libclear') + msg('libitem', 0, 'Concert Hall', 'Factory', 0) + mine.map((m, i) => msg('libitem', 1000 + i, ...m)).join('') + msg('libdone') + msg('preset', 1006, 'Drexciya Deep') + 'libOpen=1;';
new Function('var messagename;' + src + ';' + (mode === 'roms' ? msg('roms', 1, 0) + msg('state', 0)
	: msg('state', 2) + msg('lcd', ...rows) + msg('glass', ...glass) + msg('leds', 255, 0xfb, 0x13, 1) + msg('ctl', 'output', 5.45))
	+ (mode === 'about' ? 'about=1;' : '') + (mode === 'library' ? lib : '') + (big ? `fit(${W}, ${H});` : '') + 'paint();')();
console.log(`<svg xmlns="http://www.w3.org/2000/svg" width="${W}" height="${H}" viewBox="0 0 ${W} ${H}">${out.join('')}</svg>`);
