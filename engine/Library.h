// The preset library: one .syx file a preset, in a folder a category, shared by every Live set.
#pragma once

#include "Program.h"

#include <filesystem>
#include <set>
#include <string>
#include <vector>

namespace quad {

struct Preset {
	std::string name, category; // UTF-8
	std::filesystem::path file;
	bool favourite = false;
};

class Library {
public:
	explicit Library(std::filesystem::path root) : m_root(std::move(root)) {}
	std::filesystem::path folder() const { return m_root / "Presets"; }

	void scan(); // reads the folder again
	const std::vector<Preset> &presets() const { return m_presets; }
	Bytes read(size_t i) const; // the preset's dump, or empty

	// Saves under `name` (the program's own when empty) in the category its effects suggest; a name
	// already taken gets a number. Returns the preset's place, or -1.
	int save(const Bytes &dump, const std::string &name);
	int importFile(const std::filesystem::path &file); // every program in a .syx; how many
	bool remove(size_t i);                             // into the folder "Deleted Presets"
	void toggleFavourite(size_t i);

	// the factory presets: names kept from the first scan, favourites by number
	std::vector<std::string> factoryNames() const;
	void keepFactoryNames(const std::vector<std::string> &names) const;
	bool factoryFavourite(int n) const { return m_favourites.count("factory/" + std::to_string(n)) > 0; }
	void toggleFactoryFavourite(int n) { toggle("factory/" + std::to_string(n)); }

private:
	void toggle(const std::string &key);
	std::filesystem::path m_root;
	std::vector<Preset> m_presets;
	std::set<std::string> m_favourites;
};

} // namespace quad
