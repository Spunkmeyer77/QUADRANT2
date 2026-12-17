// Clicks through the panel script without Max: node tests/panel_test.js
const fs = require('fs'), path = require('path'), assert = require('assert');
const noop = () => {}, sent = [], fieldMsgs = [];
global.mgraphics = new Proxy({}, { get: (t, k) => (k === 'text_measure' ? (s) => [s.length * 4, 8] : noop) });
global.outlet = (o, ...a) => sent.push([o, ...a]);
global.arrayfromargs = (a) => Array.from(a); global.Task = function () { this.schedule = this.repeat = noop; };
const opened = []; global.max = { launchbrowser: (u) => opened.push(u) };
for (const big of [false, true]) {
	sent.length = 0;
	global.jsarguments = big ? ['x', 'big'] : ['x'];
	const field = { setboxattr: noop, message: (...a) => fieldMsgs.push(a) };
	const ctx = { patcher: { getnamed: () => field, wind: {} }, box: { setboxattr: noop } };
	const p = new Function('var messagename;' + fs.readFileSync(path.join(__dirname, '../device/quadrant2_panel.js'), 'utf8')
		+ ';return {msg:function(n){messagename=n;anything.apply(this,[].slice.call(arguments,1));paint();},click:function(x,y){paint();onclick.call(this,x*Z+OX,y*Z+OY,1);ondrag.call(this,x*Z+OX,y*Z+OY,0);paint();},drag:function(x,y,x2,y2){onclick.call(this,x*Z+OX,y*Z+OY,1);ondrag.call(this,x2*Z+OX,y2*Z+OY,1);ondrag.call(this,x2*Z+OX,y2*Z+OY,0);},fit:fit,st:function(){return {cat:cat,page:page,libOpen:libOpen,naming:naming,current:current};}};').call(ctx);
	const last = () => sent[sent.length - 1];
	if (big) p.fit(1000, 420); // an odd shape: the margins count too
	p.msg('state', 0); p.msg('roms', 0, 0); p.click(460, 70); assert.deepEqual(last(), [0, 'loadrom']);
	p.msg('state', 2);
	p.msg('libclear'); for (let i = 0; i < 20; i++) p.msg('libitem', i, 'F' + i, 'Factory', 0);
	p.msg('libitem', 1000, 'Cathedral', 'Reverb', 1); p.msg('libitem', 1001, 'Dub', 'Delay', 0); p.msg('libdone');
	p.click(645, 65); assert.deepEqual(last(), [0, 'libopen']); assert(p.st().libOpen);
	p.click(493, 90); assert.equal(p.st().page, 1);
	p.click(130, 61); assert.equal(p.st().cat, 'Favourites');
	p.click(200, 50); assert.deepEqual(last(), [0, 'libload', 1000]);
	p.click(184, 50); assert.deepEqual(last(), [0, 'libfav', 1000]);
	p.click(130, 50); p.msg('step', 1); assert.deepEqual(last(), [0, 'libload', 1001]);
	p.msg('step', 1); assert.deepEqual(last(), [0, 'libload', 0]); // round to the first
	p.msg('field', 'text', 'cath'); p.msg('step', 1); assert.deepEqual(last(), [0, 'libload', 1000]);
	p.click(440, 35); const n = sent.length; p.click(440, 35); assert.deepEqual(last(), [0, 'libdelete', 1000]); assert(sent.length === n + 1);
	p.click(316, 35); assert.deepEqual(last(), [0, 'libcapture']);
	p.msg('saveas', 'Deep'); assert.deepEqual(fieldMsgs.pop(), ['set', 'Deep']);
	p.click(316, 35); assert.deepEqual(fieldMsgs.pop(), ['bang']);
	p.msg('field', 'text', 'My', 'Hall'); assert.deepEqual(last(), [0, 'libsave', 'My Hall']); assert(!p.st().naming);
	p.msg('folder', '/a b/Presets'); assert.equal(opened.pop(), 'file:///a%20b/Presets');
	p.click(490, 35); assert(!p.st().libOpen);
	p.click(552, 80); assert.deepEqual(last(), [0, 'push']);
	p.drag(552, 50, 582, 80); assert.equal(last()[1], 'wheel'); assert(last()[2] > 0);
	p.msg('ctl', 'inputl', 7); p.msg('ctl', 'linkin', 1);
	if (big) { p.drag(76, 54, 76, 44); assert.equal(last()[2], 'inputl'); assert(last()[3] > 7); }
	p.msg('ctl', 'linkin', 0); if (!big) assert.deepEqual(last(), [1, 'set', 'inputr', 7]);
	if (big) { p.click(53, 98); assert.deepEqual(last(), [1, 'set', 'linkin', 1]); }
	if (!big) { p.click(620, 153); assert.deepEqual(last(), [1, 'open']); }
	else { p.click(130, 120); assert.deepEqual(last(), [0, 'key', 3]); p.click(675, 153); assert.deepEqual(last(), [1, 'set', 'ontop', 0]); }
}
console.log('panel: all passed');
