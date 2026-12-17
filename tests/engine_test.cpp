// Engine tests. No ROMs are needed: a stand-in firmware written here (a few 8051 instructions)
// shows "PROG: Preset NN", follows the wheel and notes a push in its RAM. With the real files:
//   engine_test FOLDER_WITH_THE_ROMS   also boots firmware 2.01 and picks programs on it.
#include "Engine.h"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <string>

using namespace quad;
static int fails = 0;
static void check(bool ok, const char *what)
{
	std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
	fails += !ok;
}

static Bytes fakeFirmware()
{
	Bytes r(0x20000, 0);
	for (size_t b : {size_t(0), size_t(0x10000)}) {
		r[b] = 0x02; r[b + 1] = 0x01; r[b + 2] = 0x00; // LJMP 0100h
	}
	const std::string banner = "QUADRAVERB 2"; // what checkRom looks for
	std::copy(banner.begin(), banner.end(), r.begin() + 0x800);
	size_t at = 0x100;
	auto e = [&](std::initializer_list<int> c) { for (int v : c) r[at++] = uint8_t(v); };
	auto put = [&](const char *s) { for (; *s; ++s) e({0x74, *s, 0xf0}); };
	e({0x75, 0x89, 0x06, 0xd2, 0x8c, 0x7e, 0x00, 0x7f, 0x00});              // timer 0 counts T0
	e({0x90, 0x80, 0x04, 0x74, 0x0c, 0xf0, 0x74, 0x06, 0xf0});              // display on
	const size_t draw = at;
	e({0x90, 0x80, 0x04, 0x74, 0x80, 0xf0, 0x90, 0x80, 0x05});              // home, then data
	put("PROG: Preset ");
	e({0xef, 0x75, 0xf0, 0x0a, 0x84, 0x24, 0x30, 0xf0, 0xe5, 0xf0, 0x24, 0x30, 0xf0}); // R7 in decimal
	put(" \"Stand-in    \"");
	const size_t loop = at;
	e({0xe5, 0x8a, 0xc3, 0x9e, 0x60, 18});                                   // TL0 - R6, JZ idle
	e({0x0e, 0x20, 0x94, 9, 0x0f, 0xbf, 100, 2, 0x7f, 0x00, 0x02, int(draw >> 8), int(draw & 255)}); // up
	e({0x1f, 0x02, int(draw >> 8), int(draw & 255), 0x00});                  // down
	e({0x20, 0xb5, int(256 + long(loop) - long(at) - 3)});                   // idle: JB P3.5, loop
	e({0x90, 0x12, 0x34, 0xef, 0xf0, 0x80, int(256 + long(loop) - long(at) - 7)}); // pushed: note R7
	return r;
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

int main(int argc, char **argv)
{
	// the state list
	{
		Bytes ram(0x10000);
		uint32_t s = 1;
		for (size_t i = 0; i < ram.size(); ++i) {
			s = s * 1664525u + 1013904223u;
			ram[i] = i < 20000 ? uint8_t(s >> 24) : uint8_t((i / 300) & 255);
		}
		auto v = encodeState(ram);
		Bytes back;
		check(decodeState(v, ram.size(), back) && back == ram, "the memory survives the state list");
		bool fits = true;
		for (long x : v)
			fits = fits && x >= 0 && x < (1 << 24);
		check(fits, "every number fits 24 bits");
		v[100] ^= 5;
		check(!decodeState(v, ram.size(), back), "a damaged state is refused");
		check(!decodeState({0}, ram.size(), back), "an empty state is refused");
		for (auto &b : ram) { s = s * 1664525u + 1013904223u; b = uint8_t(s >> 24); }
		v = encodeState(ram);
		check(decodeState(v, ram.size(), back) && back == ram && v.size() < 32767, "the worst case fits a Max list");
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
			run(e, 3.5, 44100);
			check(e.loadedProgram() == target && e.ram()[0x1234 + 0x8000] + e.ram()[0x1234] == target, ("picks and loads preset " + std::to_string(target)).c_str());
		}
		Bytes ram;
		check(e.takeEditedRam(ram) && ram.size() == 0x10000, "an edit offers the memory for saving");
		check(!e.takeEditedRam(ram), "once");
		check(std::isfinite(run(e, 1, 44100, 0.5)), "the output stays finite");
		Engine f;
		f.setRoms(store.load());
		f.boot(ram);
		f.waitForBoot();
		check(f.ram()[0x1234 + 0x8000] + f.ram()[0x1234] == 4, "a saved memory comes back");
		for (int k = 0; k < 16; ++k)
			f.tapKey(k);
		check(std::isfinite(run(f, 3, 96000, 0.5)), "every key, at another rate");
		f.boot({});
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
			const auto ram = e.ram();
			std::printf("      state: %zu numbers\n", encodeState(ram).size());
			Engine f;
			f.setRoms(e.roms());
			e.selectProgram(41);
			run(e, 5, 44100);
			f.boot(e.ram());
			f.waitForBoot();
			run(f, 0.5, 44100);
			check(f.loadedProgram() == 41, "a saved set comes back on its program");
		}
	}
	std::filesystem::remove_all(tmp);
	std::printf(fails ? "\n%d FAILED\n" : "\nall passed\n", fails);
	return fails != 0;
}
