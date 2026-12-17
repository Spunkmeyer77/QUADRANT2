#include "Library.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>

namespace fs = std::filesystem;

namespace quad {

namespace {
std::string utf8(const fs::path &p)
{
	const auto s = p.u8string();
	return std::string(s.begin(), s.end());
}

Bytes readAll(const fs::path &p)
{
	std::error_code ec;
	const auto size = fs::file_size(p, ec);
	if (ec || size > (1u << 20))
		return {};
	std::ifstream f(p, std::ios::binary);
	return Bytes((std::istreambuf_iterator<char>(f)), {});
}

std::vector<Bytes> dumpsIn(const Bytes &data)
{
	std::vector<Bytes> v;
	DumpReader r;
	for (uint8_t b : data)
		if (r.push(b))
			v.push_back(r.message);
	return v;
}

// A file name both macOS and Windows take.
std::string safeName(std::string s)
{
	for (char &c : s)
		if (static_cast<unsigned char>(c) < 32 || std::string("/\\:*?\"<>|").find(c) != std::string::npos)
			c = '-';
	while (!s.empty() && (s.back() == ' ' || s.back() == '.'))
		s.pop_back();
	while (!s.empty() && (s.front() == ' ' || s.front() == '.'))
		s.erase(s.begin());
	if (s.size() > 60) {
		s.resize(60);
		while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xc0) == 0x80)
			s.pop_back();
		if (!s.empty() && (static_cast<unsigned char>(s.back()) & 0x80))
			s.pop_back();
	}
	std::string up = s;
	std::transform(up.begin(), up.end(), up.begin(), [](unsigned char c) { return char(std::toupper(c)); });
	for (const char *r : {"CON", "PRN", "AUX", "NUL"})
		if (up == r)
			s += "-";
	return s.empty() ? "Untitled" : s;
}

fs::path freePlace(const fs::path &dir, const std::string &name)
{
	std::error_code ec;
	fs::path p = dir / fs::u8path(name + ".syx");
	for (int n = 2; fs::exists(p, ec); ++n)
		p = dir / fs::u8path(name + " " + std::to_string(n) + ".syx");
	return p;
}

std::string lower(std::string s)
{
	std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
	return s;
}
} // namespace

void Library::scan()
{
	m_presets.clear();
	m_favourites.clear();
	{
		std::ifstream f(m_root / "favourites.txt");
		for (std::string line; std::getline(f, line);)
			if (!line.empty())
				m_favourites.insert(line);
	}
	std::error_code ec;
	auto add = [&](const fs::path &p, const std::string &category) {
		if (lower(utf8(p.extension())) != ".syx" || utf8(p.filename())[0] == '.')
			return;
		Preset x;
		x.name = utf8(p.stem());
		x.category = category;
		x.file = p;
		x.favourite = m_favourites.count(category + "/" + x.name) > 0;
		m_presets.push_back(std::move(x));
	};
	for (fs::directory_iterator it(folder(), ec), end; !ec && it != end; it.increment(ec)) {
		std::error_code e2;
		if (it->is_directory(e2)) {
			for (fs::directory_iterator in(it->path(), e2); !e2 && in != end; in.increment(e2))
				add(in->path(), utf8(it->path().filename()));
		} else
			add(it->path(), "Other");
	}
	std::sort(m_presets.begin(), m_presets.end(), [](const Preset &a, const Preset &b) {
		const std::string x = lower(a.name), y = lower(b.name);
		return x != y ? x < y : a.category < b.category;
	});
}

Bytes Library::read(size_t i) const
{
	if (i >= m_presets.size())
		return {};
	const auto v = dumpsIn(readAll(m_presets[i].file));
	return v.empty() ? Bytes() : v.front();
}

int Library::save(const Bytes &dump, const std::string &name)
{
	if (!isDump(dump))
		return -1;
	std::error_code ec;
	const fs::path dir = folder() / programCategory(dump);
	fs::create_directories(dir, ec);
	const fs::path p = freePlace(dir, safeName(name.empty() ? programName(dump) : name));
	const Bytes m = toEditBuffer(dump);
	{
		std::ofstream f(p, std::ios::binary);
		if (!f.write(reinterpret_cast<const char *>(m.data()), std::streamsize(m.size())))
			return -1;
	}
	scan();
	for (size_t i = 0; i < m_presets.size(); ++i)
		if (m_presets[i].file == p)
			return int(i);
	return -1;
}

int Library::importFile(const fs::path &file)
{
	const auto dumps = dumpsIn(readAll(file));
	int n = 0;
	for (const auto &d : dumps) // a single preset keeps its file's name
		n += save(d, dumps.size() == 1 ? utf8(file.stem()) : std::string()) >= 0;
	return n;
}

bool Library::remove(size_t i)
{
	if (i >= m_presets.size())
		return false;
	std::error_code ec;
	const fs::path dir = m_root / "Deleted Presets";
	fs::create_directories(dir, ec);
	fs::rename(m_presets[i].file, freePlace(dir, m_presets[i].name), ec);
	if (ec)
		return false;
	if (m_presets[i].favourite)
		toggleFavourite(i);
	scan();
	return true;
}

void Library::toggle(const std::string &key)
{
	if (!m_favourites.erase(key))
		m_favourites.insert(key);
	std::error_code ec;
	fs::create_directories(m_root, ec);
	std::ofstream f(m_root / "favourites.txt", std::ios::trunc);
	for (const auto &k : m_favourites)
		f << k << "\n";
}

void Library::toggleFavourite(size_t i)
{
	if (i >= m_presets.size())
		return;
	toggle(m_presets[i].category + "/" + m_presets[i].name);
	m_presets[i].favourite = !m_presets[i].favourite;
}

std::vector<std::string> Library::factoryNames() const
{
	std::vector<std::string> v;
	std::ifstream f(m_root / "factory-names.txt");
	for (std::string line; std::getline(f, line);)
		v.push_back(line);
	if (v.size() != 100)
		v.clear();
	return v;
}

void Library::keepFactoryNames(const std::vector<std::string> &names) const
{
	std::error_code ec;
	fs::create_directories(m_root, ec);
	std::ofstream f(m_root / "factory-names.txt", std::ios::trunc);
	for (const auto &n : names)
		f << n << "\n";
}

} // namespace quad
