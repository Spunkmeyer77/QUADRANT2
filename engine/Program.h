// A QuadraVerb 2 program as the unit itself sends it over MIDI (service manual, "System exclusive
// format"): F0 00 00 0E 0F 02 <number> <data> F7, number 0-99 a user program, 100 the edit buffer.
// The data is 256 bytes as a stream of 7-bit pieces, most significant bit first. Bytes 0-13 are the
// name, bytes 14-21 the eight blocks' types (bits 7-5: 1 EQ, 2 pitch, 3 delay, 4 reverb).
#pragma once

#include "StateCodec.h"

#include <string>

namespace quad {

constexpr uint8_t kEditBuffer = 100;
constexpr size_t kDumpHeader = 7, kProgramBytes = 256;
constexpr size_t kPackedBytes = (kProgramBytes * 8 + 6) / 7;

inline Bytes dumpRequest(uint8_t number = kEditBuffer) { return {0xf0, 0x00, 0x00, 0x0e, 0x0f, 0x03, number, 0xf7}; }

// One whole program dump (user bank 0 or 1), header to F7.
inline bool isDump(const Bytes &m)
{
	if (m.size() < kDumpHeader + kPackedBytes + 1 || m.size() > 400)
		return false;
	if (m[0] != 0xf0 || m[1] != 0 || m[2] != 0 || m[3] != 0x0e || (m[4] != 0x0f && m[4] != 0x0e) || (m[5] != 0x02 && m[5] != 0x0c) || m.back() != 0xf7)
		return false;
	for (size_t i = 6; i + 1 < m.size(); ++i)
		if (m[i] & 0x80)
			return false;
	return true;
}

// The same program addressed to the edit buffer.
inline Bytes toEditBuffer(Bytes m)
{
	m[4] = 0x0f;
	m[5] = 0x02;
	m[6] = kEditBuffer;
	return m;
}

inline bool sameProgram(const Bytes &a, const Bytes &b)
{
	return isDump(a) && isDump(b) && std::equal(a.begin() + kDumpHeader, a.begin() + kDumpHeader + long(kPackedBytes), b.begin() + kDumpHeader);
}

inline uint8_t programByte(const Bytes &m, size_t n)
{
	const size_t bit = n * 8, at = kDumpHeader + bit / 7;
	const unsigned two = unsigned(m[at]) << 14 | unsigned(m[at + 1]) << 7 | (at + 2 < m.size() ? unsigned(m[at + 2] & 0x7f) : 0u);
	return uint8_t(two >> (13 - bit % 7));
}

inline std::string programName(const Bytes &m)
{
	std::string s;
	for (size_t i = 0; i < 14; ++i) {
		const uint8_t c = programByte(m, i);
		s += c >= 32 && c < 127 ? char(c) : ' ';
	}
	const size_t a = s.find_first_not_of(' ');
	return a == std::string::npos ? std::string() : s.substr(a, s.find_last_not_of(' ') - a + 1);
}

// What the program is, from its blocks; an EQ beside an effect doesn't count.
inline const char *programCategory(const Bytes &m)
{
	bool has[8]{};
	for (size_t i = 0; i < 8; ++i)
		has[programByte(m, 14 + i) >> 5] = true;
	const int n = has[2] + has[3] + has[4];
	return n > 1 ? "Multi" : has[4] ? "Reverb" : has[3] ? "Delay" : has[2] ? "Pitch" : has[1] ? "EQ" : "Other";
}

// Picks program dumps out of a stream of MIDI bytes (or a .syx file).
class DumpReader {
public:
	bool push(uint8_t b) // true: `message` is a whole dump
	{
		if (b == 0xf0)
			message.clear();
		else if (message.empty() || b >= 0xf8 || message.size() > 400)
			return false;
		message.push_back(b);
		return b == 0xf7 && isDump(message);
	}
	Bytes message;
};

} // namespace quad
