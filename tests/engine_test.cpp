// Engine tests. No ROMs are needed: a stand-in firmware written here (a few 8051 instructions)
// shows "PROG: Preset NN", follows the wheel and notes a push in its RAM. With the real files:
//   engine_test FOLDER_WITH_THE_ROMS   also boots firmware 2.01 and picks programs on it.
#include "Engine.h"
#include "Library.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <string>

using namespace quad;
static int fails = 0;
static void check(bool ok, const char *what)
{
	std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
	fails += !ok;
}

// A two-pass 8051 assembler, as far as the stand-in needs one.
struct Asm {
	Bytes &r;
	size_t at;
	std::map<std::string, size_t> labels;
	struct Fix { size_t at; std::string to; bool rel; };
	std::vector<Fix> fixes;
	void e(std::initializer_list<int> c) { for (int v : c) r[at++] = uint8_t(v); }
	void label(const char *l) { labels[l] = at; }
	void rel(std::initializer_list<int> c, const char *to) { e(c); fixes.push_back({at, to, true}); e({0}); }
	void abs(int op, const char *to) { e({op}); fixes.push_back({at, to, false}); e({0, 0}); } // 02 LJMP, 12 LCALL
	void done()
	{
		for (const auto &f : fixes) {
			const size_t t = labels.at(f.to);
			if (f.rel) {
				const long d = long(t) - long(f.at) - 1;
				if (d < -128 || d > 127)
					std::abort();
				r[f.at] = uint8_t(d);
			} else {
				r[f.at] = uint8_t(t >> 8);
				r[f.at + 1] = uint8_t(t);
			}
		}
	}
};

constexpr int kDumpData = 306; // the service manual's count; firmware 2.01 sends 293

// Shows "PROG: Preset NN" (and a name with NN in it), follows the wheel, notes a push at XRAM
// 1234h, keeps an "edit buffer" at 2000h (as the real one, across power-on), and answers dumps and requests.
static Bytes fakeFirmware()
{
	Bytes r(0x20000, 0);
	for (size_t b : {size_t(0), size_t(0x10000)}) {
		r[b] = 0x02; r[b + 1] = 0x01; r[b + 2] = 0x00; // LJMP 0100h
	}
	const std::string banner = "QUADRAVERB 2"; // what checkRom looks for
	std::copy(banner.begin(), banner.end(), r.begin() + 0x800);
	Asm a{r, 0x100, {}, {}};
	auto put = [&](const char *s) { for (; *s; ++s) a.e({0x74, *s, 0xf0}); };
	a.e({0x75, 0x81, 0x60});                                     // SP
	a.e({0x75, 0x89, 0x26, 0x75, 0x8d, 0xff, 0x75, 0x8b, 0xff}); // timer 0 counts T0, timer 1: 31250 baud
	a.e({0xd2, 0x8c, 0xd2, 0x8e, 0x75, 0x98, 0x50, 0x7e, 0x00, 0x7f, 0x00, 0x7c, 0x00, 0x7d, 0x00});
	a.e({0x90, 0x80, 0x04, 0x74, 0x0c, 0xf0, 0x74, 0x06, 0xf0}); // display on
	a.label("draw");
	a.e({0x90, 0x80, 0x04, 0x74, 0x80, 0xf0, 0x90, 0x80, 0x05});
	put("PROG: Preset ");
	a.abs(0x12, "number");
	put(" \"Stand-in ");
	a.abs(0x12, "number");
	put("   \"");
	a.label("loop");
	a.rel({0x20, 0x98}, "rx");                                   // JB RI
	a.e({0xe5, 0x8a, 0xc3, 0x9e}); a.rel({0x60}, "still");       // TL0 - R6
	a.e({0x0e}); a.rel({0x20, 0x94}, "down");
	a.e({0x0f, 0xbf, 100, 2, 0x7f, 0x00}); a.abs(0x02, "draw");
	a.label("down"); a.e({0x1f}); a.abs(0x02, "draw");
	a.label("still"); a.rel({0x20, 0xb5}, "loop");               // JB P3.5
	a.e({0x90, 0x12, 0x34, 0xef, 0xf0}); a.rel({0x80}, "loop");
	a.label("rx");
	a.e({0xe5, 0x99, 0xc2, 0x98});                               // A = SBUF
	a.rel({0xb4, 0xf0}, "notstart"); a.e({0x7d, 0x00}); a.abs(0x02, "loop");
	a.label("notstart"); a.rel({0xb4, 0xf7}, "data");
	a.rel({0xbc, 0x03}, "noanswer"); a.abs(0x12, "answer");
	a.label("noanswer"); a.rel({0xbc, 0x02}, "nothing");
	a.e({0x90, 0x80, 0x04, 0x74, 0x80, 0xf0, 0x90, 0x80, 0x05});
	put("LOADING MIDI");
	a.e({0x7c, 0x00, 0x79, 100, 0x78, 0x00});                    // shown for 50 ms
	a.label("show"); a.rel({0xd8}, "show"); a.rel({0xd9}, "show"); a.abs(0x02, "draw");
	a.label("nothing"); a.e({0x7c, 0x00}); a.abs(0x02, "loop");
	a.label("data"); a.e({0x0d});
	a.rel({0xbd, 0x05}, "n5"); a.e({0xfc}); a.abs(0x02, "loop"); // the fifth byte: the opcode
	a.label("n5"); a.rel({0xbd, 0x06}, "n6"); a.e({0x7a, 0x20, 0x7b, 0x00}); a.abs(0x02, "loop");
	a.label("n6"); a.rel({0xbc, 0x02}, "ignored");
	a.e({0x8a, 0x83, 0x8b, 0x82, 0xf0, 0xa3, 0xaa, 0x83, 0xab, 0x82});
	a.label("ignored"); a.e({0xbd, 0x01, 0x00});
	a.e({0xbd, 0x07, 0x00}); a.rel({0x40}, "early"); a.e({0x7d, 0x07});
	a.label("early"); a.abs(0x02, "loop");
	a.label("answer");
	for (int v : {0xf0, 0x00, 0x00, 0x0e, 0x0f, 0x02, 0x64}) { a.e({0x74, v}); a.abs(0x12, "tx"); }
	a.e({0x90, 0x20, 0x00, 0x79, 0x02, 0x78, 0x32});
	a.label("more"); a.e({0xe0, 0xa3}); a.abs(0x12, "tx"); a.rel({0xd8}, "more"); a.rel({0xd9}, "more");
	a.e({0x74, 0xf7}); a.abs(0x12, "tx"); a.e({0x22});
	a.label("tx"); a.e({0xf5, 0x99}); a.label("wait"); a.rel({0x30, 0x99}, "wait"); a.e({0xc2, 0x99, 0x22});
	a.label("number");                                           // R7 in decimal
	a.e({0xef, 0x75, 0xf0, 0x0a, 0x84, 0x24, 0x30, 0xf0, 0xe5, 0xf0, 0x24, 0x30, 0xf0, 0x22});
	a.done();
	return r;
}

// A program's dump: its name, its blocks' types, the rest from `seed`.
static Bytes makeDump(const std::string &name, std::initializer_list<int> types, int seed)
{
	Bytes p(kProgramBytes);
	for (size_t i = 0; i < p.size(); ++i)
		p[i] = uint8_t(seed * 31 + int(i) * 7);
	for (size_t i = 0; i < 14; ++i)
		p[i] = i < name.size() ? uint8_t(name[i]) : ' ';
	for (size_t i = 14; i < 22; ++i)
		p[i] = 0;
	size_t k = 14;
	for (int t : types)
		p[k++] = uint8_t(t << 5 | 3);
	Bytes m = {0xf0, 0, 0, 0x0e, 0x0f, 0x02, kEditBuffer};
	m.resize(kDumpHeader + size_t(kDumpData), 0);
	for (size_t b = 0; b < p.size() * 8; ++b)
		if ((p[b / 8] >> (7 - b % 8)) & 1)
			m[kDumpHeader + b / 7] = uint8_t(m[kDumpHeader + b / 7] | 1 << (6 - b % 7));
	m.push_back(0xf7);
	return m;
}

static Bytes fakeFont()
{
	Bytes f(kFontSize, 0);
	for (int c = 0x21; c < 0x7f; ++c)
		for (int y = 0; y < 7; ++y)
			f[size_t(c * 16 + y)] = uint8_t((c * (y + 3)) & 31) | 1;
	return f;
}

static std::string text(const Engine &e)
{
	const auto d = e.display();
	return std::string(d.text.begin(), d.text.end());
}

static double run(Engine &e, double seconds, double rate, double level = 0)
{
	std::vector<double> l(512), r(512);
	double peak = 0;
	static long t = 0;
	for (long n = 0; n < long(seconds * rate); n += 512) {
		for (int i = 0; i < 512; ++i, ++t)
			l[size_t(i)] = r[size_t(i)] = level * std::sin(2 * 3.14159265358979 * 440 * double(t) / rate);
		e.process(l.data(), r.data(), l.data(), r.data(), 512); // in place, as Max may call it
		for (int i = 0; i < 512; ++i)
			peak = std::max({peak, std::abs(l[size_t(i)]), std::abs(r[size_t(i)])});
		if (!std::isfinite(l[0]))
			return NAN;
	}
	return peak;
}

// Runs the audio until the engine reports something.
static Engine::Event wait(Engine &e, double rate, double seconds = 6)
{
	for (double t = 0; t < seconds; t += 0.02) {
		run(e, 0.02, rate);
		const auto ev = e.service();
		if (ev.kind != Engine::Event::kNone)
			return ev;
	}
	return {};
}

int main(int argc, char **argv)
{
	// the state list
	{
		Bytes ram(0x10000 + 314);
		uint32_t s = 1;
		for (size_t i = 0; i < ram.size(); ++i) {
			s = s * 1664525u + 1013904223u;
			ram[i] = i < 20000 ? uint8_t(s >> 24) : uint8_t((i / 300) & 255);
		}
		auto v = encodeState(ram);
		Bytes back;
		check(decodeState(v, back) && back == ram, "the memory survives the state list");
		bool fits = true;
		for (long x : v)
			fits = fits && x >= 0 && x < (1 << 24);
		check(fits, "every number fits 24 bits");
		v[100] ^= 5;
		check(!decodeState(v, back), "a damaged state is refused");
		check(!decodeState({0}, back), "an empty state is refused");
		for (auto &b : ram) { s = s * 1664525u + 1013904223u; b = uint8_t(s >> 24); }
		v = encodeState(ram);
		check(decodeState(v, back) && back == ram && v.size() < 32767, "the worst case fits a Max list");
	}

	// the value under the cursor, on lines firmware 2.01 shows
	{
		struct { const char *line; int cursor; const char *value; } lines[] = {
			{"SPEED:16  DEPTH:50  FEEDBACK:+80", 0x06, "16"}, {"SPEED:16  DEPTH:50  FEEDBACK:+80", 0x1e, "+80"},
			{"SPEED:16  DEPTH:90  FEEDBACK:-99", 0x1e, "-99"}, {"DECAY:2.70s  DAMPING HI:60 LO: 0", 0x06, "2.70s"},
			{"DECAY:2.70s  DAMPING HI:60 LO: 0", 0x1f, "0"}, {"REVERB TYPE: LARGE ROOM         ", 0x0d, "LARGE ROOM"},
			{"MOD 1 TO:RVB 1-INPUT HI ROLL OFF", 0x04, "1"}, {"MOD 1 TO:RVB 1-INPUT HI ROLL OFF", 0x09, "RVB"},
			{"MOD 1 TO:RVB 1-INPUT HI ROLL OFF", 0x0f, "INPUT"}, {"MOVE BLOCK: 1  INTO BLOCK  1    ", 0x0c, "1"},
			{"DIG CH IN: L=1,R=2  OUT: L=1,R=2", 0x0d, "1"}, {"EDIT NAME: \"Concert Hall  \"     ", 0x0e, "n"},
			{"PREDELAY:115mS MIX:DIRECT 84~DLY", 0x09, "115mS"}, {"LEVEL TO L/R:RVB= 70%           ", 0x12, "70%"}};
		bool ok = true;
		for (const auto &l : lines) {
			const auto m = valueAt(l.line, l.cursor);
			const std::string v = m.first < 0 ? "" : std::string(l.line).substr(size_t(m.first), size_t(m.second - m.first + 1));
			if (v != l.value) {
				ok = false;
				std::printf("      %s at %d: \"%s\"\n", l.line, l.cursor, v.c_str());
			}
		}
		check(ok, "the value the wheel changes is found on the line");
	}

	// ROM files
	const auto tmp = std::filesystem::temp_directory_path() / "quadrant2-test";
	std::filesystem::remove_all(tmp);
	std::filesystem::create_directories(tmp / "from");
	auto save = [](const std::filesystem::path &p, const Bytes &b) { std::ofstream(p, std::ios::binary).write(reinterpret_cast<const char *>(b.data()), std::streamsize(b.size())); };
	save(tmp / "from" / "anything.rom", fakeFirmware());
	save(tmp / "from" / "hd44780_a00.bin", fakeFont());
	save(tmp / "from" / "wrong.bin", Bytes(1000, 7));
	RomStore store(tmp / "store");
	check(!store.load().complete(), "no ROMs at first");
	check(store.import(tmp / "from" / "wrong.bin") == RomKind::None, "a wrong file is refused");
	check(store.import(tmp / "from" / "anything.rom") == RomKind::Firmware, "the firmware is known by its content");
	check(store.load().complete(), "and the display ROM beside it comes along");

	// the engine on the stand-in firmware
	{
		Engine e;
		check(e.state() == Engine::kNoRom && run(e, 0.1, 48000, 0.5) == 0, "silent without ROMs");
		e.setRoms(store.load());
		e.prepare(44100);
		e.boot({});
		e.waitForBoot();
		check(e.state() == Engine::kReady, "boots");
		run(e, 0.2, 44100);
		check(text(e).rfind("PROG: Preset 00", 0) == 0, "the display comes through");
		check(e.loadedProgram() == 0, "and the program is read from it");
		e.turnWheel(3);
		run(e, 0.3, 44100);
		check(text(e).rfind("PROG: Preset 03", 0) == 0, "three detents up");
		e.turnWheel(-2);
		run(e, 0.3, 44100);
		check(text(e).rfind("PROG: Preset 01", 0) == 0, "two down");
		for (int target : {57, 99, 4}) {
			e.selectProgram(target);
			run(e, 4.5, 44100);
			check(e.loadedProgram() == target && e.ram()[0x1234 + 0x8000] + e.ram()[0x1234] == target, ("picks and loads preset " + std::to_string(target)).c_str());
		}
		auto ev = wait(e, 44100);
		check(ev.kind == Engine::Event::kState && ev.data.size() == 0x10000, "an edit offers the memory for the Live set");
		check(wait(e, 44100, 2).kind == Engine::Event::kNone, "once");

		const Bytes hall = makeDump("Big Hall", {1, 4}, 3);
		check(isDump(hall) && programName(hall) == "Big Hall" && programCategory(hall) == std::string("Reverb"), "a program's name and kind are read from its dump");
		e.loadDump(hall);
		check(wait(e, 44100).kind == Engine::Event::kLoaded, "a preset goes into the edit buffer");
		check(e.loadedProgram() == -1, "and is no factory preset");
		e.capture();
		ev = wait(e, 44100);
		check(ev.kind == Engine::Event::kCaptured && sameProgram(ev.data, hall), "what is being edited can be saved");
		ev = wait(e, 44100);
		check(ev.kind == Engine::Event::kState, "the loaded preset offers the state too");
		const Bytes ram = ev.data;
		check(std::isfinite(run(e, 1, 44100, 0.5)), "the output stays finite");
		Engine f;
		f.setRoms(store.load());
		f.boot(ram);
		f.waitForBoot();
		check(f.ram()[0x1234 + 0x8000] + f.ram()[0x1234] == 4, "a saved memory comes back");
		f.capture();
		ev = wait(f, 48000);
		check(ev.kind == Engine::Event::kCaptured && sameProgram(ev.data, hall), "and the unstored edits with it");
		f.selectProgram(9);
		run(f, 4.5, 48000);
		check(f.loadedProgram() == 9, "then a factory preset");
		for (int k = 0; k < 16; ++k)
			f.tapKey(k);
		check(std::isfinite(run(f, 3, 96000, 0.5)), "every key, at another rate");
		f.boot({});
	}

	// the library
	{
		const auto root = tmp / "lib";
		Library lib(root);
		lib.scan();
		check(lib.presets().empty(), "an empty library");
		const Bytes hall = makeDump("Big Hall", {1, 4}, 3), echo = makeDump("Echo/Pitch", {3, 2}, 4);
		check(lib.save(hall, "") == 0 && lib.presets()[0].name == "Big Hall" && lib.presets()[0].category == "Reverb", "saves under the program's own name and kind");
		lib.save(hall, "");
		check(lib.presets().size() == 2 && lib.presets()[1].name == "Big Hall 2", "never over another");
		const int at = lib.save(echo, "My: caf\xc3\xa9");
		check(at == 2 && lib.presets()[2].name == "My- caf\xc3\xa9" && lib.presets()[2].category == "Multi", "under a name of your own");
		lib.toggleFavourite(2);
		lib.toggleFactoryFavourite(7);
		Library other(root); // another copy of the device
		other.scan();
		check(other.presets().size() == 3 && other.presets()[2].favourite && other.factoryFavourite(7), "another copy finds the presets and the favourites");
		check(sameProgram(other.read(2), echo), "and the sound");
		Bytes bank;
		for (int i = 0; i < 3; ++i) {
			Bytes d = makeDump("Bank " + std::to_string(i), {3}, i);
			d[6] = uint8_t(i);
			bank.insert(bank.end(), d.begin(), d.end());
		}
		save(tmp / "from" / "bank.syx", bank);
		check(other.importFile(tmp / "from" / "bank.syx") == 3 && other.presets().size() == 6, "a bank of programs comes in");
		check(other.importFile(tmp / "from" / "wrong.bin") == 0, "a wrong file doesn't");
		check(other.remove(0) && other.presets().size() == 5 && std::filesystem::exists(root / "Deleted Presets"), "a deleted one is kept aside");
		const std::atomic<bool> no{false};
		const auto names = factoryNames(store.load().firmware, no);
		check(names.size() == 100 && names[0] == "Stand-in 00" && names[57] == "Stand-in 57", "the factory presets' names come off the display");
		other.keepFactoryNames(names);
		check(lib.factoryNames() == names, "and are kept");
	}

	if (argc > 1) {
		std::printf("\nWith the real ROMs in %s\n", argv[1]);
		Engine e;
		e.setRoms(RomStore(argv[1]).load());
		check(e.roms().complete(), "qv2_v201e.bin and hd44780_a00.bin are there");
		if (e.roms().complete()) {
			e.prepare(44100);
			e.boot({});
			e.waitForBoot();
			run(e, 0.5, 44100);
			std::printf("      %s\n", text(e).c_str());
			check(e.loadedProgram() == 0, "firmware 2.01 starts on preset 00");
			check(run(e, 2, 44100, 0.25) > 0.01, "sound comes out");
			for (int target : {41, 99, 0}) {
				e.selectProgram(target);
				run(e, 5, 44100, 0.1);
				std::printf("      %s\n", text(e).c_str());
				check(e.loadedProgram() == target, ("picks preset " + std::to_string(target)).c_str());
			}
			for (auto ev = wait(e, 44100); ev.kind != Engine::Event::kNone; ev = wait(e, 44100, 2))
				std::printf("      state: %zu numbers\n", encodeState(ev.data).size());
			e.capture();
			const auto got = wait(e, 44100);
			check(got.kind == Engine::Event::kCaptured, "the firmware gives its edit buffer");
			if (got.kind == Engine::Event::kCaptured) {
				std::printf("      \"%s\", %s\n", programName(got.data).c_str(), programCategory(got.data));
				e.selectProgram(50);
				run(e, 5, 44100);
				e.loadDump(got.data);
				auto ev = wait(e, 44100);
				while (ev.kind == Engine::Event::kState)
					ev = wait(e, 44100);
				check(ev.kind == Engine::Event::kLoaded, "and takes it back");
				std::printf("      %s\n", text(e).c_str());
			}
			// an unstored edit: a detent on a parameter page, then a set saved and loaded
			e.tapKey(qv2::Board::kKeyParameter);
			run(e, 0.5, 44100);
			e.turnWheel(5);
			run(e, 1.5, 44100);
			std::printf("      %s\n", text(e).c_str());
			const std::string page = text(e);
			check(text(e).substr(size_t(e.display().markFrom), size_t(e.display().markTo - e.display().markFrom + 1)) == "2.95s", "the value being edited is marked");
			const auto kept = wait(e, 44100);
			check(kept.kind == Engine::Event::kState && text(e) == page, "saving leaves the display alone");
			e.capture();
			const auto before = wait(e, 44100);
			Engine g;
			g.setRoms(e.roms());
			g.boot(kept.data);
			g.waitForBoot();
			g.capture();
			const auto after = wait(g, 48000);
			check(sameProgram(before.data, after.data) && !sameProgram(before.data, got.data), "the edit is there when the set loads again");
			// the sound itself: a burst of noise and its tail, before saving, after loading, on reopening
			auto tail = [](Engine &u) {
				run(u, 6, 48000);
				std::vector<double> l(480), r(480), dB;
				uint32_t s = 7;
				for (int b = 0; b < 200; ++b) {
					double sum = 0;
					for (int i = 0; i < 480; ++i) {
						s = s * 1664525u + 1013904223u;
						l[size_t(i)] = r[size_t(i)] = b < 10 ? ((s >> 8) / 8388608.0 - 1) * 0.3 : 0;
					}
					u.process(l.data(), r.data(), l.data(), r.data(), 480);
					for (double v : l)
						sum += v * v;
					if (b % 10 == 0)
						dB.push_back(0);
					dB.back() += sum;
				}
				for (double &v : dB)
					v = 10 * std::log10(v / 4800 + 1e-12);
				return dB;
			};
			auto apart = [](const std::vector<double> &a, const std::vector<double> &b) {
				double m = 0;
				for (size_t i = 0; i < a.size(); ++i)
					m = std::max(m, std::abs(a[i] - b[i]));
				return m;
			};
			{
				Engine u;
				u.setRoms(e.roms());
				u.boot({});
				u.waitForBoot();
				const auto hall = tail(u);
				u.capture();
				const auto dump = wait(u, 48000);
				u.selectProgram(77);
				run(u, 5, 48000);
				const auto kick = tail(u);
				u.loadDump(dump.data);
				run(u, 2, 48000);
				for (int i = 0; i < 100; ++i) { run(u, 0.02, 48000); u.service(); }
				const auto loaded = tail(u);
				Engine again;
				again.setRoms(e.roms());
				again.boot(u.ram());
				again.waitForBoot();
				const auto reopened = tail(again);
				std::printf("      other preset %.1f dB apart, loaded %.2f, reopened %.2f\n", apart(hall, kick), apart(hall, loaded), apart(hall, reopened));
				check(apart(hall, kick) > 10 && apart(hall, loaded) < 1 && apart(hall, reopened) < 1, "a preset sounds the same loaded, and when the set opens again");
			}
			int wrong = 0;
			for (int i = 0; i < 24; ++i) { // all over the list, from whatever page, right after a save too
				const int target = (i * 37 + 5) % 100;
				if (i % 3 == 0)
					e.tapKey(i % 16);
				if (i % 5 == 0)
					e.capture();
				for (int k = 0; k < 20; ++k) { run(e, 0.02, 44100); e.service(); }
				e.selectProgram(target);
				for (int k = 0; k < 350; ++k) { run(e, 0.02, 44100); e.service(); }
				if (e.loadedProgram() != target) {
					++wrong;
					std::printf("      %d: %s %d\n", target, text(e).c_str(), e.loadedProgram());
				}
			}
			check(wrong == 0, "24 presets picked from every kind of page");
			const std::atomic<bool> no{false};
			const auto names = factoryNames(e.roms().firmware, no);
			std::printf("      names: %s, %s ... %s\n", names[0].c_str(), names[1].c_str(), names[99].c_str());
			check(std::count(names.begin(), names.end(), std::string()) == 0, "all 100 names are read");
			Engine f;
			f.setRoms(e.roms());
			e.selectProgram(41);
			run(e, 5, 44100);
			f.boot(e.ram());
			f.waitForBoot();
			run(f, 0.5, 44100);
			std::printf("      %s e=%d f=%d\n", text(f).c_str(), e.loadedProgram(), f.loadedProgram());
			check(f.loadedProgram() == 41, "a saved set comes back on its program");
		}
	}
	std::filesystem::remove_all(tmp);
	std::printf(fails ? "\n%d FAILED\n" : "\nall passed\n", fails);
	return fails != 0;
}
