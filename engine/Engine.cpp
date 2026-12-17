#include "Engine.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>

namespace fs = std::filesystem;

namespace quad {

namespace {
const char *const kFirmwareName = "qv2_v201e.bin";
const char *const kFontName = "hd44780_a00.bin";

// The firmware scans its keys and takes one detent from a timer interrupt: how long a tap must
// last, the pause between two, and the detents' spacing: under about 12 ms the firmware takes them as
// a fast spin and jumps several programs for each.
constexpr double kTapSeconds = 0.08, kTapGapSeconds = 0.05, kDetentSeconds = 0.016, kPushSeconds = 0.15;
constexpr double kSelectTimeout = 15.0;

Bytes readFile(const fs::path &p)
{
	std::error_code ec;
	const auto size = fs::file_size(p, ec);
	if (ec || size == 0 || size > (1u << 20))
		return {};
	std::ifstream f(p, std::ios::binary);
	Bytes b(static_cast<size_t>(size));
	if (!f.read(reinterpret_cast<char *>(b.data()), std::streamsize(b.size())))
		return {};
	return b;
}

bool writeFile(const fs::path &p, const Bytes &b)
{
	const fs::path tmp = fs::path(p).concat(".part");
	{
		std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
		if (!f.write(reinterpret_cast<const char *>(b.data()), std::streamsize(b.size())))
			return false;
	}
	std::error_code ec;
	fs::rename(tmp, p, ec);
	return !ec;
}
} // namespace

// ---- ROMs ---------------------------------------------------------------------------------

RomKind identify(const Bytes &d)
{
	if (qv2::Board::checkRom(d))
		return RomKind::Firmware;
	// The HD44780's character generator: 256 characters of 16 rows, five dots wide. 'A' and 'H' have
	// dots, the space has none, and nothing lies outside the five columns.
	if (d.size() == kFontSize) {
		auto any = [&](int c) { return std::any_of(d.begin() + c * 16, d.begin() + c * 16 + 8, [](uint8_t v) { return (v & 31) != 0; }); };
		const bool narrow = std::all_of(d.begin() + 0x20 * 16, d.begin() + 0x80 * 16, [](uint8_t v) { return (v & 0xe0) == 0; });
		if (narrow && any('A') && any('H') && !any(' '))
			return RomKind::Font;
	}
	return RomKind::None;
}

fs::path RomStore::defaultFolder()
{
#ifdef _WIN32
	wchar_t *v = nullptr;
	size_t n = 0;
	fs::path base;
	if (_wdupenv_s(&v, &n, L"APPDATA") == 0 && v != nullptr)
		base = v;
	std::free(v);
#else
	const char *home = std::getenv("HOME");
	fs::path base = home != nullptr ? fs::path(home) / "Library" / "Application Support" : fs::path();
#endif
	return base.empty() ? base : base / "Transistor Labs" / "QUADRANT2";
}

RomSet RomStore::load() const
{
	RomSet s;
	if (m_folder.empty())
		return s;
	s.firmware = readFile(m_folder / kFirmwareName);
	s.font = readFile(m_folder / kFontName);
	if (identify(s.firmware) != RomKind::Firmware)
		s.firmware.clear();
	if (identify(s.font) != RomKind::Font)
		s.font.clear();
	return s;
}

RomKind RomStore::import(const fs::path &file) const
{
	if (m_folder.empty())
		return RomKind::None;
	const Bytes data = readFile(file);
	const RomKind kind = identify(data);
	if (kind == RomKind::None)
		return kind;
	std::error_code ec;
	fs::create_directories(m_folder, ec);
	if (!writeFile(m_folder / (kind == RomKind::Firmware ? kFirmwareName : kFontName), data))
		return RomKind::None;
	const RomKind other = kind == RomKind::Firmware ? RomKind::Font : RomKind::Firmware;
	const char *name = other == RomKind::Firmware ? kFirmwareName : kFontName;
	if (!fs::exists(m_folder / name, ec)) {
		const Bytes beside = readFile(file.parent_path() / name);
		if (identify(beside) == other)
			writeFile(m_folder / name, beside);
	}
	return kind;
}

// ---- Boot ---------------------------------------------------------------------------------

Engine::~Engine() { stopBoot(); }

void Engine::stopBoot()
{
	m_cancel = true;
	if (m_boot.joinable())
		m_boot.join();
	m_cancel = false;
}

void Engine::waitForBoot()
{
	if (m_boot.joinable())
		m_boot.join();
}

void Engine::boot(Bytes ram)
{
	stopBoot();
	{
		std::lock_guard<std::mutex> lock(m_audio);
		m_ready = false;
	}
	if (!m_roms.complete())
		return;
	{
		std::lock_guard<std::mutex> lock(m_inputsLock);
		m_inputs.clear();
	}
	m_keyLeft.fill(0);
	m_tapQueue.clear();
	m_tapGap = m_pushLeft = 0;
	m_sinceDetent = 1;
	m_sincePush = -1;
	m_cursor = m_cursorSeen = -1;
	m_wheel = 0;
	m_select = kIdle;
	m_edited = false;
	m_loaded = -1;
	m_unit = std::make_unique<qv2::Unit>(m_roms.firmware);
	m_link = kLinkFree;
	m_linkBegin = m_linkDone = false;
	m_ops.clear();
	m_opActive = false;
	const bool factory = ram.size() != qv2::kRamSize;
	if (!factory)
		std::memcpy(m_unit->board().ram().data(), ram.data(), qv2::kRamSize);
	m_boot = std::thread([this, factory] {
		auto &u = *m_unit;
		if (factory)
			u.reinitialize();
		else
			u.powerOn(1.5);
		while (!m_cancel) {
			const double rate = m_rate.load();
			u.prepare(rate);
			std::lock_guard<std::mutex> lock(m_audio);
			if (rate == m_rate.load()) {
				m_loaded = shownEdited() ? -1 : shownPreset();
				publish();
				m_ready.store(true, std::memory_order_release);
				break;
			}
		}
	});
}

void Engine::prepare(double rate)
{
	std::lock_guard<std::mutex> lock(m_audio);
	if (rate == m_rate.load())
		return;
	m_rate = rate;
	if (m_ready.load(std::memory_order_acquire))
		m_unit->prepare(rate);
}

Display Engine::display() const
{
	std::lock_guard<std::mutex> lock(m_displayLock);
	return m_display;
}

Bytes Engine::ram()
{
	if (!m_ready.load(std::memory_order_acquire))
		return {};
	std::lock_guard<std::mutex> lock(m_audio);
	const auto &r = m_unit->board().ram();
	return Bytes(r.begin(), r.end());
}

// ---- Exchanges over the unit's MIDI -------------------------------------------------------

Engine::Event Engine::service()
{
	if (!m_ready.load(std::memory_order_acquire)) {
		m_ops.clear();
		m_opActive = false;
		return {};
	}
	const auto now = std::chrono::steady_clock::now();
	if (!m_opActive) {
		if (m_ops.empty() && m_edited.load() && m_sinceEdit.load() > 1.0) {
			m_edited = false;
			return {Event::kState, ram()};
		}
		if (m_ops.empty() || m_linkBegin.load() || m_linkDone.load())
			return {};
		m_linkOut = m_ops.front().dump;
		m_linkIn.clear();
		m_linkGot = false;
		m_opActive = true;
		m_opStart = now;
		m_linkBegin.store(true, std::memory_order_release);
		return {};
	}
	Event e;
	const bool late = now - m_opStart > std::chrono::seconds(6); // Live's audio is off
	if (!m_linkDone.load(std::memory_order_acquire) && !late)
		return {};
	Bytes got;
	if (late && !m_linkDone.load(std::memory_order_acquire)) {
		std::lock_guard<std::mutex> lock(m_audio);
		m_link = kLinkFree;
		m_linkBegin = false;
		m_linkGot = false;
	} else if (m_linkGot)
		got = m_linkIn;
	m_linkDone = false;
	const Op op = std::move(m_ops.front());
	m_ops.pop_front();
	m_opActive = false;
	switch (op.kind) {
	case kCapture:
		e.kind = got.empty() ? Event::kFailed : Event::kCaptured;
		e.data = got;
		break;
	case kLoad:
		e.kind = late ? Event::kFailed : m_linkGot ? Event::kLoaded : Event::kRefused;
		m_edited = true;
		m_sinceEdit = 0;
		break;
	}
	return e;
}

void Engine::finishLink(bool got)
{
	m_link = kLinkFree;
	m_linkGot = got;
	if (got && m_linkOut.empty())
		m_linkIn = m_reader.message;
	m_linkDone.store(true, std::memory_order_release);
}

// Audio thread: takes what the unit sends and moves the exchange on.
void Engine::stepLink(double seconds)
{
	auto &u = *m_unit;
	auto &b = u.board();
	m_midiOut.clear();
	b.takeMidiOut(m_midiOut);
	m_linkTime += seconds;
	if (m_linkBegin.load(std::memory_order_acquire)) {
		m_linkBegin = false;
		m_linkTime = 0;
		u.wake();
		if (m_linkOut.empty()) {
			m_reader.message.clear();
			for (uint8_t v : dumpRequest())
				b.midiIn(v);
			m_link = kLinkAsk;
		} else {
			m_select = kIdle;
			m_loaded = -1; // not a factory preset any more
			for (uint8_t v : m_linkOut)
				b.midiIn(v);
			m_link = kLinkSend;
			m_linkTaken = false;
		}
	}
	// "LOADING MIDI PROGRAMS..." shows for about a quarter of a second when the unit takes a dump
	if (m_link == kLinkSend || m_link == kLinkSettle) {
		uint8_t line[qv2::kLcdColumns];
		b.lcd().line(0, line);
		m_linkTaken = m_linkTaken || std::memcmp(line, "LOADING MIDI", 12) == 0;
	}
	switch (m_link) {
	case kLinkFree:
		break;
	case kLinkSend:
		if (b.midiInQueued() == 0) {
			m_link = kLinkSettle;
			m_linkTime = 0;
		}
		break;
	case kLinkSettle:
		if (m_linkTime > 0.5)
			finishLink(m_linkTaken);
		break;
	case kLinkAsk:
		for (uint8_t v : m_midiOut)
			if (m_reader.push(v)) {
				finishLink(true);
				return;
			}
		if (m_linkTime > 1.5)
			finishLink(false);
		break;
	}
}

std::vector<std::string> factoryNames(const Bytes &firmware, const std::atomic<bool> &cancel)
{
	qv2::Unit u(firmware);
	u.reinitialize();
	std::vector<std::string> names;
	for (int n = 0; n < 100 && !cancel; ++n) {
		std::string name;
		// turning the wheel shows the next program's name without loading it
		for (int t = 0; t < 20 && name.empty(); ++t) {
			u.runSilent(0.03);
			const std::string s = u.board().lcd().text(0);
			char head[24];
			std::snprintf(head, sizeof head, "PROG: Preset %02d \"", n);
			if (s.rfind(head, 0) == 0) {
				name = s.substr(std::strlen(head), 14);
				name.erase(name.find_last_not_of(" \"") + 1);
			}
		}
		names.push_back(name);
		u.board().turnWheel(1);
	}
	return names;
}

// ---- Panel input --------------------------------------------------------------------------

void Engine::queue(Input in)
{
	if (!m_ready.load(std::memory_order_acquire))
		return;
	std::lock_guard<std::mutex> lock(m_inputsLock);
	if (m_inputs.size() < 1024)
		m_inputs.push_back(in);
}

void Engine::tapKey(int key)
{
	if (key >= 0 && key < 16)
		queue({kTap, key});
}
void Engine::turnWheel(int detents) { queue({kWheel, std::clamp(detents, -100, 100)}); }
void Engine::pushWheel() { queue({kPush, 0}); }
void Engine::selectProgram(int preset)
{
	if (preset >= 0 && preset < 100)
		queue({kSelect, preset});
}

void Engine::setLevels(double inL, double inR, double out)
{
	m_inL = inL;
	m_inR = inR;
	m_out = out;
}

// "PROG: Preset 05 ..." on the display: 5. Anything else, the number blinking out included: -1.
int Engine::shownPreset() const
{
	uint8_t line[qv2::kLcdColumns];
	m_unit->board().lcd().line(0, line);
	static const char kHead[] = "PROG: Preset ";
	constexpr size_t n = sizeof kHead - 1;
	if (std::memcmp(line, kHead, n) != 0)
		return -1;
	const int a = line[n] - '0', b = line[n + 1] - '0';
	return a >= 0 && a < 10 && b >= 0 && b < 10 ? a * 10 + b : -1;
}

// The wheel's place on the program page, or -1 while the number blinks out or on another page. The
// wheel runs through the presets 00-99, then the user programs 0-00 to 0-99 and 1-00 to 1-99.
int Engine::shownPlace() const
{
	const int preset = shownPreset();
	if (preset >= 0)
		return preset;
	uint8_t line[qv2::kLcdColumns];
	m_unit->board().lcd().line(0, line);
	if (std::memcmp(line, "PROG: User ", 11) != 0 || line[12] != '-')
		return -1;
	const int bank = line[11] - '0', a = line[13] - '0', b = line[14] - '0';
	return (bank == 0 || bank == 1) && a >= 0 && a < 10 && b >= 0 && b < 10 ? 100 + bank * 100 + a * 10 + b : -1;
}

void Engine::takeInputs()
{
	{
		std::unique_lock<std::mutex> lock(m_inputsLock, std::try_to_lock);
		if (!lock.owns_lock() || m_inputs.empty())
			return;
		std::swap(m_inputs, m_taken);
	}
	for (const auto &in : m_taken) {
		if (in.kind == kSelect) {
			if (m_select == kIdle && in.value == m_loaded.load() && !shownEdited())
				continue;
			m_target = in.value;
			m_wheel = 0;
			m_tapQueue.assign(1, qv2::Board::kKeyProgram);
			m_select = kGoProgram;
			m_selectTime = m_selectAge = 0;
			m_seen = -1;
			m_offPage = 0;
		} else {
			m_select = kIdle; // a hand on the panel wins
			if (in.kind == kTap)
				m_tapQueue.push_back(in.value);
			else if (in.kind == kWheel)
				m_wheel = std::clamp(m_wheel + in.value, -200, 200);
			else
				m_pushLeft = kPushSeconds;
		}
		m_edited = true;
		m_sinceEdit = 0;
	}
	m_taken.clear();
	m_unit->wake();
}

// Moves the tapped keys, the wheel and its push on by `seconds`.
void Engine::stepPanel(double seconds)
{
	auto &board = m_unit->board();
	bool down = false;
	for (int k = 0; k < 16; ++k) {
		auto &left = m_keyLeft[size_t(k)];
		if (left <= 0)
			continue;
		left -= seconds;
		if (left <= 0) {
			board.setKey(k, false);
			m_tapGap = kTapGapSeconds;
		} else
			down = true;
	}
	if (!down && m_tapGap > 0)
		m_tapGap -= seconds;
	else if (!down && !m_tapQueue.empty()) {
		const int k = m_tapQueue.front();
		m_tapQueue.erase(m_tapQueue.begin());
		board.setKey(k, true);
		m_keyLeft[size_t(k)] = kTapSeconds;
	}

	m_sinceDetent += seconds;
	if (m_wheel != 0 && m_sinceDetent >= kDetentSeconds) {
		board.turnWheel(m_wheel > 0 ? 1 : -1);
		m_wheel += m_wheel > 0 ? -1 : 1;
		m_sinceDetent = 0;
	}

	// the push waits for the wheel to come to rest
	if (m_pushLeft > 0 && m_wheel == 0) {
		board.setWheelPush(true);
		m_pushLeft -= seconds;
		if (m_pushLeft <= 0) {
			board.setWheelPush(false);
			m_sincePush = 0;
		}
	}
	// a push may have loaded a program: read which once the display has settled
	if (m_sincePush >= 0) {
		m_sincePush += seconds;
		if (m_sincePush > 1.0) {
			m_loaded = shownPreset();
			m_sincePush = -1;
		}
	}
}

// Picks a factory preset as a hand would: PROGRAM, the wheel until the display shows it, the push.
void Engine::stepSelect(double seconds)
{
	if (m_select == kIdle)
		return;
	m_selectTime += seconds;
	m_selectAge += seconds;
	if (m_selectAge > kSelectTimeout) {
		m_select = kIdle;
		return;
	}
	const bool still = m_tapQueue.empty() && m_wheel == 0 && m_sinceDetent > 0.1;
	switch (m_select) {
	case kIdle:
		break;
	case kGoProgram:
		if (m_tapQueue.empty() && m_selectTime > 0.3) {
			m_select = kCheck;
			m_selectTime = 0;
		}
		break;
	case kSettle:
		if (still) {
			m_select = kCheck;
			m_selectTime = 0;
		}
		break;
	case kCheck: {
		// the display follows the wheel with a delay, and blinks: believe what stays for a moment
		const int at = shownPlace();
		uint8_t line[qv2::kLcdColumns];
		m_unit->board().lcd().line(0, line);
		if (std::memcmp(line, "PROG:", 5) != 0) {
			// the unit takes no keys while it shows a MIDI message: PROGRAM again
			if ((m_offPage += seconds) > 0.5) {
				m_offPage = 0;
				m_tapQueue.assign(1, qv2::Board::kKeyProgram);
			}
			m_selectTime = 0;
		} else if (at < 0 || at != m_seen) {
			m_seen = at;
			m_selectTime = 0;
		} else if (m_selectTime < 0.15) {
			break;
		} else if (at == m_target) {
			m_pushLeft = kPushSeconds;
			m_select = kIdle;
		} else {
			m_wheel = m_target - at;
			m_sinceDetent = kDetentSeconds;
			m_select = kSettle;
			m_seen = -1;
		}
		break;
	}
	default:
		m_select = kIdle;
	}
}

// ---- Audio --------------------------------------------------------------------------------

std::pair<int, int> valueAt(const std::string &line, int cursor)
{
	const int n = int(line.size());
	if (cursor < 0 || cursor >= n)
		return {-1, -1};
	if (line.rfind("EDIT NAME", 0) == 0 || line[size_t(cursor)] == ' ')
		return {cursor, cursor}; // a letter at a time
	auto ends = [&](int i) { return i < 0 || i >= n || std::string(" :=,\"").find(line[size_t(i)]) != std::string::npos; };
	// a '-' is a sign after a space or a colon, else it joins two values ("1-INPUT", "User1-99")
	auto joins = [&](int i) { return line[size_t(i)] == '-' && !ends(i - 1); };
	int from = cursor, to = cursor;
	while (!ends(from - 1) && !joins(from - 1))
		--from;
	while (!ends(to + 1) && !joins(to + 1))
		++to;
	// words that are the line's only value ("REVERB TYPE: LARGE ROOM") go together
	int before = from - 1, last = n - 1;
	while (before >= 0 && line[size_t(before)] == ' ')
		--before;
	while (last > to && line[size_t(last)] == ' ')
		--last;
	if (before >= 0 && line[size_t(before)] == ':' && last > to) {
		const std::string rest = line.substr(size_t(to + 1), size_t(last - to));
		if (rest.find_first_of(":=-,\"") == std::string::npos && rest.find("  ") == std::string::npos)
			to = last;
	}
	return {from, to};
}

// The cursor leaves its place for a few milliseconds whenever the firmware writes: take where it rests.
void Engine::followCursor(double seconds)
{
	const auto &lcd = m_unit->board().lcd();
	const int at = lcd.displayOn && lcd.cursor != 0 && !lcd.cgMode && lcd.addr < 32 ? lcd.addr : -1;
	if (at != m_cursorSeen) {
		m_cursorSeen = at;
		m_cursorTime = 0;
	} else if ((m_cursorTime += seconds) > 0.025)
		m_cursor = at;
}

void Engine::publish()
{
	std::unique_lock<std::mutex> lock(m_displayLock, std::try_to_lock);
	if (!lock.owns_lock())
		return;
	auto &b = m_unit->board();
	uint8_t line[qv2::kLcdColumns];
	b.lcd().line(0, line);
	std::copy(line, line + m_display.text.size(), m_display.text.begin());
	std::copy(std::begin(b.lcd().cgram), std::end(b.lcd().cgram), m_display.cgram.begin());
	m_display.leds = {{b.latch(0), b.latch(1), b.latch(3)}};
	m_display.on = b.lcd().displayOn;
	const auto mark = valueAt(std::string(line, line + m_display.text.size()), m_cursor);
	m_display.markFrom = mark.first;
	m_display.markTo = mark.second;
}

void Engine::process(const double *inL, const double *inR, double *outL, double *outR, int n)
{
	std::unique_lock<std::mutex> lock(m_audio, std::try_to_lock);
	if (!lock.owns_lock() || !m_ready.load(std::memory_order_acquire)) {
		std::fill(outL, outL + n, 0.0);
		std::fill(outR, outR + n, 0.0);
		return;
	}
	auto &u = *m_unit;
	takeInputs();
	u.inputPotL = std::clamp(m_inL.load() / 10, 0.0, 1.0);
	u.inputPotR = std::clamp(m_inR.load() / 10, 0.0, 1.0);
	u.outputPot = std::clamp(m_out.load() / 10, 0.0, 1.0);

	const double rate = m_rate.load();
	const int chunk = std::max(1, int(0.004 * rate));
	for (auto *v : {&m_fIn[0], &m_fIn[1], &m_fOut[0], &m_fOut[1]})
		if (int(v->size()) < chunk)
			v->resize(size_t(chunk));
	for (int at = 0; at < n; at += chunk) {
		const int len = std::min(chunk, n - at);
		const double t = len / rate;
		const bool busy = m_select != kIdle || m_wheel != 0 || m_pushLeft > 0;
		stepSelect(t);
		stepPanel(t);
		stepLink(t);
		if (busy) {
			m_sinceEdit = 0;
			u.wake();
		}
		// read both inputs before writing: Max may hand over the same buffers
		for (int i = 0; i < len; ++i) {
			const double l = inL[at + i], r = inR[at + i];
			m_fIn[0][size_t(i)] = std::isfinite(l) ? float(l) : 0.0f;
			m_fIn[1][size_t(i)] = std::isfinite(r) ? float(r) : 0.0f;
		}
		u.process(m_fIn[0].data(), m_fIn[1].data(), m_fOut[0].data(), m_fOut[1].data(), len);
		followCursor(t);
		for (int i = 0; i < len; ++i) {
			outL[at + i] = double(m_fOut[0][size_t(i)]);
			outR[at + i] = double(m_fOut[1][size_t(i)]);
		}
	}
	m_sinceEdit = m_sinceEdit.load() + n / rate;
	publish();
}

} // namespace quad
