// quadrant2~: the Max external of QUADRANT2, Lemus's QuadraVerb 2 emulation in a Live device.
// Copyright (C) 2026 Transistor Labs. AGPL-3.0-or-later (see LICENSE).
//
// Inlets:  0 signal left and messages, 1 signal right.
// Outlets: 0, 1 signal; 2 display messages (state, roms, lcd, glass, mark, leds, program, names, note,
//          and the library: libclear, libitem, libdone, preset, saveas, folder);
//          3 "set ram ..." for the pattr that keeps the unit's memory in the Live set.
#include "ext.h"
#include "ext_obex.h"
#include "z_dsp.h"

#include "Engine.h"
#include "Library.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <cstdio>
#include <functional>
#include <future>
#include <string>
#include <vector>

struct t_quad {
	t_pxobject ob;
	quad::Engine *engine;
	quad::RomStore *store;
	quad::Bytes *ram; // the Live set's memory, as last loaded or saved
	quad::Library *library;
	std::vector<std::string> *names;                  // the factory presets'
	std::future<std::vector<std::string>> *nameScan;
	std::atomic<bool> *cancel;
	quad::Bytes *captured;                            // waiting for its name
	std::filesystem::path *current;                   // the library preset last loaded or saved
	quad::Display *shown;
	t_outlet *outDisplay, *outStore;
	t_clock *clock;
	void *qelem;
	double inL, inR, out;
	long started, restored, pendingProgram, shownState, shownProgram, ticks, value, linked;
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

// ---- The library -------------------------------------------------------------------------

constexpr long kLibraryIds = 1000; // 0-99 are the factory presets

static void sendPreset(t_quad *x, long id, const std::string &name)
{
	t_atom av[2];
	atom_setlong(av, id);
	atom_setsym(av + 1, gensym(name.c_str()));
	outlet_anything(x->outDisplay, gensym("preset"), 2, av);
}

static void sendItem(t_quad *x, long id, const std::string &name, const std::string &category, bool favourite)
{
	t_atom av[4];
	atom_setlong(av, id);
	atom_setsym(av + 1, gensym(name.c_str()));
	atom_setsym(av + 2, gensym(category.c_str()));
	atom_setlong(av + 3, favourite ? 1 : 0);
	outlet_anything(x->outDisplay, gensym("libitem"), 4, av);
}

// names <100 symbols>: the factory presets, for Live's Program menu
static void sendNames(t_quad *x)
{
	if (x->names->size() != 100)
		return;
	t_atom av[100];
	for (size_t n = 0; n < 100; ++n)
		atom_setsym(av + n, gensym(((n < 10 ? "0" : "") + std::to_string(n) + " " + (*x->names)[n]).c_str()));
	outlet_anything(x->outDisplay, gensym("names"), 100, av);
	const int p = x->engine->loadedProgram(); // the menu keeps its place
	if (p >= 0)
		sendLongs(x->outDisplay, "program", {p});
}

static void sendLibrary(t_quad *x)
{
	outlet_anything(x->outDisplay, gensym("libclear"), 0, nullptr);
	for (long n = 0; n < 100; ++n) {
		std::string name = std::string(n < 10 ? "0" : "") + std::to_string(n);
		if (size_t(n) < x->names->size())
			name += " " + (*x->names)[size_t(n)];
		sendItem(x, n, name, "Factory", x->library->factoryFavourite(int(n)));
	}
	const auto &v = x->library->presets();
	for (size_t i = 0; i < v.size(); ++i)
		sendItem(x, kLibraryIds + long(i), v[i].name, v[i].category, v[i].favourite);
	outlet_anything(x->outDisplay, gensym("libdone"), 0, nullptr);
	if (!x->current->empty()) // its place in the list may have changed
		for (size_t i = 0; i < v.size(); ++i)
			if (v[i].file == *x->current)
				sendPreset(x, kLibraryIds + long(i), v[i].name);
}

// The factory presets' names: from the last time, or read off the firmware in the background.
static void needNames(t_quad *x)
{
	if (!x->names->empty() || x->nameScan->valid() || !x->engine->roms().complete())
		return;
	*x->names = x->library->factoryNames();
	if (x->names->empty())
		*x->nameScan = std::async(std::launch::async, quad::factoryNames, x->engine->roms().firmware, std::cref(*x->cancel));
}

static void pollNames(t_quad *x)
{
	if (!x->nameScan->valid() || x->nameScan->wait_for(std::chrono::seconds(0)) != std::future_status::ready)
		return;
	*x->names = x->nameScan->get();
	if (x->names->size() == 100)
		x->library->keepFactoryNames(*x->names);
	sendNames(x);
	sendLibrary(x);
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
	if (all || d.markFrom != x->shown->markFrom || d.markTo != x->shown->markTo)
		sendLongs(x->outDisplay, "mark", {d.markFrom, d.markTo});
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
			needNames(x);
			sendNames(x);
			sendLibrary(x);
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
		if (p >= 0) {
			x->current->clear();
			sendLongs(x->outDisplay, "program", {p});
		}
	}
	pollNames(x);
	using Event = quad::Engine::Event;
	const Event ev = e.service();
	if (ev.kind == Event::kState) {
		*x->ram = ev.data;
		const auto v = quad::encodeState(ev.data);
		// the pattr keeps any message whole and gives it back at once: doRam knows its own
		sendLongs(x->outStore, "ram", v);
	} else if (ev.kind == Event::kCaptured) {
		*x->captured = ev.data;
		t_atom a;
		atom_setsym(&a, gensym(quad::programName(ev.data).c_str()));
		outlet_anything(x->outDisplay, gensym("saveas"), 1, &a);
	} else if (ev.kind == Event::kRefused)
		note(x, "THE UNIT REFUSED THE PRESET");
	else if (ev.kind == Event::kFailed)
		note(x, "NO ANSWER: IS AUDIO ON?");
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
	x->library->scan();
	needNames(x);
	sendNames(x);
	sendLibrary(x);
}
static void m_start(t_quad *x) { defer_low(x, (method)doStart, nullptr, 0, nullptr); }

// refresh: the panel or the big window wants everything again.
static void doRefresh(t_quad *x, t_symbol *, short, t_atom *)
{
	sendRoms(x);
	sendLongs(x->outDisplay, "state", {long(x->engine->state())});
	if (x->engine->state() == quad::Engine::kReady)
		sendDisplay(x, x->engine->display(), true);
	sendLibrary(x);
}
static void m_refresh(t_quad *x) { defer_low(x, (method)doRefresh, nullptr, 0, nullptr); }

// ram <numbers>: from the pattr, when the set loads or Live undoes.
static void doRam(t_quad *x, t_symbol *, short argc, t_atom *argv)
{
	std::vector<long> v(size_t(argc > 0 ? argc : 0));
	for (size_t i = 0; i < v.size(); ++i)
		v[i] = long(atom_getlong(argv + i));
	quad::Bytes ram;
	if (!quad::decodeState(v, ram) || ram.size() < qv2::kRamSize) {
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
	outlet_anything(x->outStore, gensym("none"), 0, nullptr); // the stored memory goes too
}
static void m_factory(t_quad *x) { defer_low(x, (method)doFactory, nullptr, 0, nullptr); }
static void m_none(t_quad *) {} // what the pattr gives back after a factory reset
static void m_int(t_quad *, t_atom_long) {} // the pattr of a new device, with nothing in it yet
// Sets saved with 0.1.0 and 0.1.1 hold "set ram ...": the memory is whole behind the word.
static void m_set(t_quad *x, t_symbol *, long argc, t_atom *argv)
{
	if (argc > 1 && atom_getsym(argv) == gensym("ram"))
		m_ram(x, gensym("ram"), argc - 1, argv + 1);
}

// The user's choice of a file, or an empty path.
static std::filesystem::path askFile(t_quad *x, const char *prompt)
{
	char name[MAX_FILENAME_CHARS] = "";
	short path = 0;
	t_fourcc type = 0;
	open_promptset(prompt);
	if (open_dialog(name, &path, &type, nullptr, 0) != 0)
		return {};
	char full[MAX_PATH_CHARS], native[MAX_PATH_CHARS];
	if (path_toabsolutesystempath(path, name, full) != MAX_ERR_NONE) {
		object_error((t_object *)x, "can't resolve the file's path");
		return {};
	}
	path_nameconform(full, native, PATH_STYLE_NATIVE, PATH_TYPE_BOOT);
	return std::filesystem::u8path(native);
}

static void doLoadRom(t_quad *x, t_symbol *, short, t_atom *)
{
	const auto file = askFile(x, "Choose qv2_v201e.bin or hd44780_a00.bin");
	if (file.empty())
		return;
	if (x->store->import(file) == quad::RomKind::None) {
		note(x, "NOT ONE OF THE TWO ROMS");
		return;
	}
	x->engine->boot({}); // stops the unit while its ROMs change
	x->engine->waitForBoot();
	x->engine->setRoms(x->store->load());
	sendRoms(x);
	if (x->engine->roms().complete()) {
		boot(x);
		needNames(x);
		sendNames(x);
	}
}
static void m_loadrom(t_quad *x) { defer_low(x, (method)doLoadRom, nullptr, 0, nullptr); }

static void doLibOpen(t_quad *x, t_symbol *, short, t_atom *)
{
	x->library->scan();
	needNames(x);
	sendLibrary(x);
}
static void m_libopen(t_quad *x) { defer_low(x, (method)doLibOpen, nullptr, 0, nullptr); }

static void doLibLoad(t_quad *x, t_symbol *, short, t_atom *argv)
{
	const long id = long(atom_getlong(argv));
	if (id >= 0 && id < 100) {
		x->current->clear();
		x->engine->selectProgram(int(id));
		return;
	}
	const size_t i = size_t(id - kLibraryIds);
	const quad::Bytes dump = id >= kLibraryIds ? x->library->read(i) : quad::Bytes();
	if (dump.empty()) {
		note(x, "CAN'T READ THAT PRESET");
		return;
	}
	*x->current = x->library->presets()[i].file;
	x->engine->loadDump(dump);
	sendPreset(x, id, x->library->presets()[i].name);
}
static void m_libload(t_quad *x, long id)
{
	t_atom a;
	atom_setlong(&a, id);
	defer_low(x, (method)doLibLoad, nullptr, 1, &a);
}

static void doLibFav(t_quad *x, t_symbol *, short, t_atom *argv)
{
	const long id = long(atom_getlong(argv));
	if (id >= kLibraryIds)
		x->library->toggleFavourite(size_t(id - kLibraryIds));
	else if (id >= 0 && id < 100)
		x->library->toggleFactoryFavourite(int(id));
	sendLibrary(x);
}
static void m_libfav(t_quad *x, long id)
{
	t_atom a;
	atom_setlong(&a, id);
	defer_low(x, (method)doLibFav, nullptr, 1, &a);
}

static void doLibDelete(t_quad *x, t_symbol *, short, t_atom *argv)
{
	const long id = long(atom_getlong(argv));
	if (id >= kLibraryIds && x->library->remove(size_t(id - kLibraryIds))) {
		x->current->clear();
		note(x, "MOVED TO DELETED PRESETS");
	}
	sendLibrary(x);
}
static void m_libdelete(t_quad *x, long id)
{
	t_atom a;
	atom_setlong(&a, id);
	defer_low(x, (method)doLibDelete, nullptr, 1, &a);
}

// Saving: the unit gives its program (libcapture), the panel asks for a name (libsave).
static void m_libcapture(t_quad *x) { x->engine->capture(); }
static void doLibSave(t_quad *x, t_symbol *, short argc, t_atom *argv)
{
	if (x->captured->empty())
		return;
	std::string name;
	for (short i = 0; i < argc; ++i) { // a name typed as "12 Echo 3" may come as numbers and words
		char word[512] = "";
		if (atom_gettype(argv + i) == A_SYM)
			name += (i ? " " : "") + std::string(atom_getsym(argv + i)->s_name);
		else if (atom_gettype(argv + i) == A_LONG)
			name += (i ? " " : "") + std::to_string(long(atom_getlong(argv + i)));
		else {
			std::snprintf(word, sizeof word, "%g", atom_getfloat(argv + i));
			name += (i ? " " : "") + std::string(word);
		}
	}
	const int at = x->library->save(*x->captured, name);
	x->captured->clear();
	if (at >= 0)
		*x->current = x->library->presets()[size_t(at)].file;
	note(x, at >= 0 ? "PRESET SAVED" : "CAN'T WRITE THE PRESET");
	sendLibrary(x);
}
static void m_libsave(t_quad *x, t_symbol *s, long argc, t_atom *argv) { defer_low(x, (method)doLibSave, s, short(argc), argv); }

static void doLibImport(t_quad *x, t_symbol *, short, t_atom *)
{
	const auto file = askFile(x, "Choose a QuadraVerb 2 .syx file");
	if (file.empty())
		return;
	const int n = x->library->importFile(file);
	note(x, n > 0 ? (std::to_string(n) + (n == 1 ? " PRESET" : " PRESETS") + " IMPORTED").c_str() : "NO PRESETS IN THAT FILE");
	sendLibrary(x);
}
static void m_libimport(t_quad *x) { defer_low(x, (method)doLibImport, nullptr, 0, nullptr); }

static void doLibFolder(t_quad *x, t_symbol *, short, t_atom *)
{
	std::error_code ec;
	std::filesystem::create_directories(x->library->folder(), ec);
	const auto u = x->library->folder().generic_u8string();
	std::string path(u.begin(), u.end());
	if (path.empty() || path[0] != '/')
		path = "/" + path; // file:///C:/...
	t_atom a;
	atom_setsym(&a, gensym(path.c_str()));
	outlet_anything(x->outDisplay, gensym("folder"), 1, &a);
}
static void m_libfolder(t_quad *x) { defer_low(x, (method)doLibFolder, nullptr, 0, nullptr); }

static void m_key(t_quad *x, long k) { x->engine->tapKey(int(k)); }
static void m_wheel(t_quad *x, long d) { x->engine->turnWheel(int(d)); }
// value <0-127>: the Value parameter. How far it moves is how far the wheel turns.
static void m_value(t_quad *x, long v)
{
	if (x->value >= 0 && x->engine->state() == quad::Engine::kReady && v != x->value)
		x->engine->turnWheel(int(v - x->value));
	x->value = v;
}
static void m_push(t_quad *x) { x->engine->pushWheel(); }
static void m_program(t_quad *x, long n)
{
	if (x->engine->state() == quad::Engine::kReady)
		x->engine->selectProgram(int(n));
	else
		x->pendingProgram = n;
}

static void levels(t_quad *x) { x->engine->setLevels(x->inL, x->linked ? x->inL : x->inR, x->out); }
// linkin 0/1: INPUT R follows INPUT L; unlinked, it stays where it was
static void m_linkin(t_quad *x, long v)
{
	if (x->linked && !v)
		x->inR = x->inL;
	x->linked = v != 0;
	levels(x);
}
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
	x->library = new quad::Library(quad::RomStore::defaultFolder());
	x->names = new std::vector<std::string>();
	x->nameScan = new std::future<std::vector<std::string>>();
	x->cancel = new std::atomic<bool>(false);
	x->captured = new quad::Bytes();
	x->current = new std::filesystem::path();
	x->shown = new quad::Display();
	x->inL = x->inR = 3.33;
	x->out = 5.45;
	x->started = x->restored = x->ticks = x->linked = 0;
	x->pendingProgram = x->shownState = x->shownProgram = x->value = -1;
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
	*x->cancel = true;
	delete x->nameScan; // waits for it
	delete x->cancel;
	delete x->names;
	delete x->library;
	delete x->captured;
	delete x->current;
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
	class_addmethod(c, (method)m_int, "int", A_LONG, 0);
	class_addmethod(c, (method)m_set, "set", A_GIMME, 0);
	class_addmethod(c, (method)m_factory, "factory", 0);
	class_addmethod(c, (method)m_loadrom, "loadrom", 0);
	class_addmethod(c, (method)m_key, "key", A_LONG, 0);
	class_addmethod(c, (method)m_wheel, "wheel", A_LONG, 0);
	class_addmethod(c, (method)m_value, "value", A_LONG, 0);
	class_addmethod(c, (method)m_push, "push", 0);
	class_addmethod(c, (method)m_program, "program", A_LONG, 0);
	class_addmethod(c, (method)m_inputl, "inputl", A_FLOAT, 0);
	class_addmethod(c, (method)m_inputr, "inputr", A_FLOAT, 0);
	class_addmethod(c, (method)m_linkin, "linkin", A_LONG, 0);
	class_addmethod(c, (method)m_output, "output", A_FLOAT, 0);
	class_addmethod(c, (method)m_libopen, "libopen", 0);
	class_addmethod(c, (method)m_libload, "libload", A_LONG, 0);
	class_addmethod(c, (method)m_libfav, "libfav", A_LONG, 0);
	class_addmethod(c, (method)m_libdelete, "libdelete", A_LONG, 0);
	class_addmethod(c, (method)m_libcapture, "libcapture", 0);
	class_addmethod(c, (method)m_libsave, "libsave", A_GIMME, 0);
	class_addmethod(c, (method)m_libimport, "libimport", 0);
	class_addmethod(c, (method)m_libfolder, "libfolder", 0);
	class_dspinit(c);
	class_register(CLASS_BOX, c);
	s_class = c;
}
