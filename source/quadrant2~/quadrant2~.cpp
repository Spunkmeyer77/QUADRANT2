// quadrant2~: the Max external of QUADRANT2, Lemus's QuadraVerb 2 emulation in a Live device.
// Copyright (C) 2026 Transistor Labs. AGPL-3.0-or-later (see LICENSE).
//
// Inlets:  0 signal left and messages, 1 signal right.
// Outlets: 0, 1 signal; 2 display messages (state, roms, lcd, glass, leds, program, note);
//          3 "set ram ..." for the pattr that keeps the unit's memory in the Live set.
#include "ext.h"
#include "ext_obex.h"
#include "z_dsp.h"

#include "Engine.h"

#include <cstring>
#include <string>
#include <vector>

struct t_quad {
	t_pxobject ob;
	quad::Engine *engine;
	quad::RomStore *store;
	quad::Bytes *ram; // the Live set's memory, as last loaded or saved
	quad::Display *shown;
	t_outlet *outDisplay, *outStore;
	t_clock *clock;
	void *qelem;
	double inL, inR, out;
	long started, restored, pendingProgram, shownState, shownProgram, ticks;
};

static t_class *s_class = nullptr;

static void sendLongs(t_outlet *o, const char *name, const std::vector<long> &v)
{
	std::vector<t_atom> av(v.size() + 1);
	for (size_t i = 0; i < v.size(); ++i)
		atom_setlong(&av[i], v[i]);
	outlet_anything(o, gensym(name), short(v.size()), av.data());
}

static void note(t_quad *x, const char *text)
{
	t_atom a;
	atom_setsym(&a, gensym(text));
	outlet_anything(x->outDisplay, gensym("note"), 1, &a);
}

static void sendRoms(t_quad *x)
{
	const auto &r = x->engine->roms();
	sendLongs(x->outDisplay, "roms", {r.firmware.empty() ? 0 : 1, r.font.empty() ? 0 : 1});
}

static void boot(t_quad *x)
{
	x->restored = !x->ram->empty();
	x->engine->boot(*x->ram);
	x->shownState = -1;
}

// ---- The display, 30 times a second on the main thread ------------------------------------

static void sendDisplay(t_quad *x, const quad::Display &d, bool all)
{
	const auto &font = x->engine->roms().font;
	if (font.size() != quad::kFontSize)
		return;
	if (all || d.text != x->shown->text || d.cgram != x->shown->cgram) {
		// the line as dots: eight rows of five for each of the 32 characters
		std::vector<long> rows;
		rows.reserve(256);
		for (uint8_t c : d.text)
			for (size_t y = 0; y < 8; ++y)
				rows.push_back((c < 0x10 ? d.cgram[size_t(c & 7) * 8 + y] : font[size_t(c) * 16 + y]) & 31);
		sendLongs(x->outDisplay, "lcd", rows);
		sendLongs(x->outDisplay, "glass", std::vector<long>(d.cgram.begin(), d.cgram.end()));
	}
	if (all || d.leds != x->shown->leds || d.on != x->shown->on)
		sendLongs(x->outDisplay, "leds", {d.leds[0], d.leds[1], d.leds[2], d.on ? 1 : 0});
	*x->shown = d;
}

static void poll(t_quad *x)
{
	if (!x->started)
		return;
	auto &e = *x->engine;
	// another copy of the device may have been given the ROMs meanwhile
	if (e.state() == quad::Engine::kNoRom && ++x->ticks % 60 == 0) {
		e.setRoms(x->store->load());
		if (e.roms().complete()) {
			sendRoms(x);
			boot(x);
		}
	}
	const long state = long(e.state());
	if (state != x->shownState) {
		x->shownState = state;
		sendLongs(x->outDisplay, "state", {state});
		if (state == quad::Engine::kReady) {
			sendDisplay(x, e.display(), true);
			// a stored memory already holds its program; a new unit takes the one Live asks for
			if (x->pendingProgram >= 0 && !x->restored)
				e.selectProgram(int(x->pendingProgram));
			x->pendingProgram = -1;
		}
	}
	if (state != quad::Engine::kReady)
		return;
	const auto d = e.display();
	if (!(d == *x->shown))
		sendDisplay(x, d, false);
	const long p = e.loadedProgram();
	if (p != x->shownProgram) {
		x->shownProgram = p;
		if (p >= 0)
			sendLongs(x->outDisplay, "program", {p});
	}
	quad::Bytes ram;
	if (e.takeEditedRam(ram)) {
		*x->ram = ram;
		const auto v = quad::encodeState(ram);
		std::vector<t_atom> av(v.size() + 1);
		atom_setsym(&av[0], gensym("ram"));
		for (size_t i = 0; i < v.size(); ++i)
			atom_setlong(&av[i + 1], v[i]);
		outlet_anything(x->outStore, gensym("set"), short(av.size()), av.data());
	}
}

static void tick(t_quad *x)
{
	qelem_set(x->qelem);
	clock_fdelay(x->clock, 33);
}

// ---- Messages -----------------------------------------------------------------------------

// start: the device has loaded, and its stored memory has arrived if there is one.
static void doStart(t_quad *x, t_symbol *, short, t_atom *)
{
	if (x->started)
		return;
	x->started = 1;
	x->engine->setRoms(x->store->load());
	sendRoms(x);
	boot(x);
}
static void m_start(t_quad *x) { defer_low(x, (method)doStart, nullptr, 0, nullptr); }

// refresh: the panel or the big window wants everything again.
static void doRefresh(t_quad *x, t_symbol *, short, t_atom *)
{
	sendRoms(x);
	sendLongs(x->outDisplay, "state", {long(x->engine->state())});
	if (x->engine->state() == quad::Engine::kReady)
		sendDisplay(x, x->engine->display(), true);
}
static void m_refresh(t_quad *x) { defer_low(x, (method)doRefresh, nullptr, 0, nullptr); }

// ram <numbers>: from the pattr, when the set loads or Live undoes.
static void doRam(t_quad *x, t_symbol *, short argc, t_atom *argv)
{
	std::vector<long> v(size_t(argc > 0 ? argc : 0));
	for (size_t i = 0; i < v.size(); ++i)
		v[i] = long(atom_getlong(argv + i));
	quad::Bytes ram;
	if (!quad::decodeState(v, qv2::kRamSize, ram)) {
		object_warn((t_object *)x, "stored memory not recognised: the unit starts as from the factory");
		return;
	}
	if (ram == *x->ram)
		return;
	*x->ram = std::move(ram);
	if (x->started)
		boot(x);
}
static void m_ram(t_quad *x, t_symbol *s, long argc, t_atom *argv) { defer(x, (method)doRam, s, short(argc), argv); }

static void doFactory(t_quad *x, t_symbol *, short, t_atom *)
{
	x->ram->clear();
	x->pendingProgram = -1;
	boot(x);
	note(x, "FACTORY RESET");
	t_atom a;
	atom_setsym(&a, gensym("none")); // the stored memory goes too
	outlet_anything(x->outStore, gensym("set"), 1, &a);
}
static void m_factory(t_quad *x) { defer_low(x, (method)doFactory, nullptr, 0, nullptr); }
static void m_none(t_quad *) {} // what the pattr gives back after a factory reset

static void doLoadRom(t_quad *x, t_symbol *, short, t_atom *)
{
	char name[MAX_FILENAME_CHARS] = "";
	short path = 0;
	t_fourcc type = 0;
	open_promptset("Choose qv2_v201e.bin or hd44780_a00.bin");
	if (open_dialog(name, &path, &type, nullptr, 0) != 0)
		return;
	char full[MAX_PATH_CHARS], native[MAX_PATH_CHARS];
	if (path_toabsolutesystempath(path, name, full) != MAX_ERR_NONE) {
		object_error((t_object *)x, "can't resolve the file's path");
		return;
	}
	path_nameconform(full, native, PATH_STYLE_NATIVE, PATH_TYPE_BOOT);
	if (x->store->import(std::filesystem::u8path(native)) == quad::RomKind::None) {
		note(x, "NOT ONE OF THE TWO ROMS");
		return;
	}
	x->engine->boot({}); // stops the unit while its ROMs change
	x->engine->waitForBoot();
	x->engine->setRoms(x->store->load());
	sendRoms(x);
	if (x->engine->roms().complete())
		boot(x);
}
static void m_loadrom(t_quad *x) { defer_low(x, (method)doLoadRom, nullptr, 0, nullptr); }

static void m_key(t_quad *x, long k) { x->engine->tapKey(int(k)); }
static void m_wheel(t_quad *x, long d) { x->engine->turnWheel(int(d)); }
static void m_push(t_quad *x) { x->engine->pushWheel(); }
static void m_program(t_quad *x, long n)
{
	if (x->engine->state() == quad::Engine::kReady)
		x->engine->selectProgram(int(n));
	else
		x->pendingProgram = n;
}

static void levels(t_quad *x) { x->engine->setLevels(x->inL, x->inR, x->out); }
static void m_inputl(t_quad *x, double v) { x->inL = v; levels(x); }
static void m_inputr(t_quad *x, double v) { x->inR = v; levels(x); }
static void m_output(t_quad *x, double v) { x->out = v; levels(x); }

// ---- Audio --------------------------------------------------------------------------------

static void perform64(t_quad *x, t_object *, double **ins, long, double **outs, long, long n, long, void *)
{
	x->engine->process(ins[0], ins[1], outs[0], outs[1], int(n));
}

static void dsp64(t_quad *x, t_object *dsp, short *, double samplerate, long, long)
{
	x->engine->prepare(samplerate);
	object_method(dsp, gensym("dsp_add64"), x, perform64, 0, NULL);
}

// ---- Lifetime -----------------------------------------------------------------------------

static void *quad_new(t_symbol *, long, t_atom *)
{
	t_quad *x = (t_quad *)object_alloc(s_class);
	if (!x)
		return nullptr;
	dsp_setup((t_pxobject *)x, 2);
	x->outStore = (t_outlet *)outlet_new(x, NULL);
	x->outDisplay = (t_outlet *)outlet_new(x, NULL);
	outlet_new(x, "signal");
	outlet_new(x, "signal");
	x->engine = new quad::Engine();
	x->store = new quad::RomStore(quad::RomStore::defaultFolder());
	x->ram = new quad::Bytes();
	x->shown = new quad::Display();
	x->inL = x->inR = 3.33;
	x->out = 5.45;
	x->started = x->restored = x->ticks = 0;
	x->pendingProgram = x->shownState = x->shownProgram = -1;
	x->qelem = qelem_new(x, (method)poll);
	x->clock = clock_new(x, (method)tick);
	clock_fdelay(x->clock, 100);
	return x;
}

static void quad_free(t_quad *x)
{
	dsp_free((t_pxobject *)x);
	clock_unset(x->clock);
	object_free(x->clock);
	qelem_free(x->qelem);
	delete x->engine;
	delete x->store;
	delete x->ram;
	delete x->shown;
}

static void quad_assist(t_quad *, void *, long m, long a, char *s)
{
	static const char *const outs[] = {"(signal) left", "(signal) right", "display messages", "memory for the pattr"};
	std::strcpy(s, m == ASSIST_INLET ? (a == 0 ? "(signal) left, messages" : "(signal) right") : outs[a & 3]);
}

void ext_main(void *)
{
	t_class *c = class_new("quadrant2~", (method)quad_new, (method)quad_free, (long)sizeof(t_quad), 0L, A_GIMME, 0);
	class_addmethod(c, (method)dsp64, "dsp64", A_CANT, 0);
	class_addmethod(c, (method)quad_assist, "assist", A_CANT, 0);
	class_addmethod(c, (method)m_start, "start", 0);
	class_addmethod(c, (method)m_refresh, "refresh", 0);
	class_addmethod(c, (method)m_ram, "ram", A_GIMME, 0);
	class_addmethod(c, (method)m_none, "none", 0);
	class_addmethod(c, (method)m_factory, "factory", 0);
	class_addmethod(c, (method)m_loadrom, "loadrom", 0);
	class_addmethod(c, (method)m_key, "key", A_LONG, 0);
	class_addmethod(c, (method)m_wheel, "wheel", A_LONG, 0);
	class_addmethod(c, (method)m_push, "push", 0);
	class_addmethod(c, (method)m_program, "program", A_LONG, 0);
	class_addmethod(c, (method)m_inputl, "inputl", A_FLOAT, 0);
	class_addmethod(c, (method)m_inputr, "inputr", A_FLOAT, 0);
	class_addmethod(c, (method)m_output, "output", A_FLOAT, 0);
	class_dspinit(c);
	class_register(CLASS_BOX, c);
	s_class = c;
}
