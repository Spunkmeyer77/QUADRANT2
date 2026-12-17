// QUADRANT2's engine: Lemus's emulation (third_party/lemus/qv2) driven from Max. Plain C++, no Max.
// The main thread loads ROMs, boots and reads the display; one audio thread calls process().
#pragma once

#include "Program.h"
#include "qv2/core/unit.h"

#include <array>
#include <atomic>
#include <chrono>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace quad {

constexpr size_t kFontSize = 4096;
enum class RomKind { None, Firmware, Font };

// What a file is, by its size and content, whatever its name.
RomKind identify(const Bytes &data);

// Both ROMs, shared by every instance and kept in the user's own application data folder.
struct RomSet {
	Bytes firmware, font;
	bool complete() const { return !firmware.empty() && !font.empty(); }
};

class RomStore {
public:
	explicit RomStore(std::filesystem::path folder) : m_folder(std::move(folder)) {}
	static std::filesystem::path defaultFolder();
	RomSet load() const;
	// Copies a ROM the user picked into the folder (and the other one, if it lies beside it under
	// its usual name). Returns what the picked file was.
	RomKind import(const std::filesystem::path &file) const;

private:
	std::filesystem::path m_folder;
};

// The factory presets' names, read off the display of a second, silent unit (a second's work).
std::vector<std::string> factoryNames(const Bytes &firmware, const std::atomic<bool> &cancel);

// The firmware puts the LCD's cursor on one character of the value the wheel changes: the whole
// value's first and last characters.
std::pair<int, int> valueAt(const std::string &line, int cursor);

struct Display {
	std::array<uint8_t, 32> text{};
	std::array<uint8_t, 64> cgram{};
	std::array<uint8_t, 3> leds{{0xff, 0xff, 0xff}}; // U10, U11, the meter; active low
	bool on = false;
	int markFrom = -1, markTo = -1; // the characters of the value the wheel changes
	bool operator==(const Display &o) const { return text == o.text && cgram == o.cgram && leds == o.leds && on == o.on && markFrom == o.markFrom && markTo == o.markTo; }
};

class Engine {
public:
	enum State { kNoRom, kBooting, kReady };

	Engine() = default;
	~Engine();

	// ---- main thread ----
	void setRoms(RomSet roms) { m_roms = std::move(roms); }
	const RomSet &roms() const { return m_roms; }
	// Starts the unit on a worker thread: from its RAM, which keeps the program being edited too, or
	// as it left the factory when that is empty.
	void boot(Bytes ram);
	void waitForBoot();
	State state() const { return !m_roms.complete() ? kNoRom : m_ready.load(std::memory_order_acquire) ? kReady : kBooting; }
	void prepare(double rate);
	Display display() const;

	// Exchanges with the unit over its MIDI, one at a time; service() moves them on and is called
	// often. capture() asks for the program being edited; loadDump() puts one there and
	// watches the display say that the unit takes it.
	// After an edit, and a moment without one, the RAM for the Live set comes by itself.
	struct Event {
		enum Kind { kNone, kState, kCaptured, kLoaded, kRefused, kFailed } kind = kNone;
		Bytes data; // kState: for boot(); kCaptured: the dump
	};
	void capture() { m_ops.push_back({kCapture, {}}); }
	void loadDump(Bytes dump) { m_ops.push_back({kLoad, toEditBuffer(std::move(dump))}); }
	Event service();
	// A copy of the memory now (the audio thread's block is over in microseconds).
	Bytes ram();

	// ---- any thread ----
	void tapKey(int key);
	void turnWheel(int detents);
	void pushWheel();
	void selectProgram(int preset); // factory presets 0-99
	// The preset the display last settled on after a load, or -1 (a user program, or not known yet).
	int loadedProgram() const { return m_loaded.load(); }
	void setLevels(double inL, double inR, double out); // 0-10 each

	// ---- audio thread ----
	void process(const double *inL, const double *inR, double *outL, double *outR, int n);

private:
	enum InputKind { kTap, kWheel, kPush, kSelect };
	struct Input {
		InputKind kind;
		int value;
	};
	enum SelectStep { kIdle, kGoProgram, kSettle, kCheck };

	enum OpKind { kCapture, kLoad };
	struct Op {
		OpKind kind;
		Bytes dump;
	};
	enum LinkStep { kLinkFree, kLinkSend, kLinkSettle, kLinkAsk };

	void stopBoot();
	void stepLink(double seconds);
	void finishLink(bool got);
	void queue(Input in);
	void takeInputs();
	void stepPanel(double seconds);
	void stepSelect(double seconds);
	int shownPreset() const;
	int shownPlace() const;
	bool shownEdited() const { return (m_unit->board().lcd().cgram[0] & 1) != 0; } // the EDITED flag
	void followCursor(double seconds);
	void publish();

	RomSet m_roms;
	std::unique_ptr<qv2::Unit> m_unit;
	std::thread m_boot;
	std::atomic<bool> m_ready{false}, m_cancel{false};
	std::mutex m_audio;
	std::atomic<double> m_rate{48000.0};

	std::mutex m_inputsLock;
	std::vector<Input> m_inputs, m_taken;

	// audio thread
	std::array<double, 16> m_keyLeft{}; // seconds each tapped key stays down
	std::vector<int> m_tapQueue;
	double m_tapGap = 0, m_sinceDetent = 1, m_pushLeft = 0, m_sincePush = -1;
	int m_wheel = 0;
	SelectStep m_select = kIdle;
	int m_target = -1, m_seen = -1;
	double m_selectTime = 0, m_selectAge = 0, m_offPage = 0;
	std::vector<float> m_fIn[2], m_fOut[2];
	std::vector<uint8_t> m_midiOut;
	LinkStep m_link = kLinkFree;
	double m_linkTime = 0;
	bool m_linkTaken = false;
	DumpReader m_reader;

	// the exchange under way: begun by the main thread, done by the audio thread
	std::deque<Op> m_ops;
	bool m_opActive = false;
	std::chrono::steady_clock::time_point m_opStart;
	std::atomic<bool> m_linkBegin{false}, m_linkDone{false};
	bool m_linkGot = false;
	Bytes m_linkOut, m_linkIn; // owned by the audio thread from m_linkBegin to m_linkDone

	std::atomic<int> m_loaded{-1};
	std::atomic<bool> m_edited{false};
	std::atomic<double> m_sinceEdit{0};
	std::atomic<double> m_inL{3.33}, m_inR{3.33}, m_out{5.45};

	int m_cursor = -1, m_cursorSeen = -1;
	double m_cursorTime = 0;
	mutable std::mutex m_displayLock;
	Display m_display;
};

} // namespace quad
