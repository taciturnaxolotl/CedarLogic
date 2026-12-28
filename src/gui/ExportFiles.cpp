#include "ExportFiles.h"

#include <cctype>

using cl::render::TitleBlock;
using cl::render::TitleField;
using cl::render::TitleFieldId;

// Windows allows 259 bytes or so for a whole path, folder included.
static const std::size_t MAX_TITLE = 80;
static const std::size_t MAX_AUTHOR = 60;

static std::string upperCase(std::string text) {
	for (char& c : text) c = (char)std::toupper((unsigned char)c);
	return text;
}

// `text` with only what a file name may have on every system, and not too long.
static std::string cleaned(const std::string& text, std::size_t longest) {
	std::string out;
	for (char c : text) {
		if ((unsigned char)c < ' ') c = ' ';
		if (std::string("<>:\"/\\|?*").find(c) != std::string::npos) c = '-';
		if (c != ' ' || (!out.empty() && out.back() != ' ')) out += c;
	}
	if (out.size() > longest) {
		// Not in the middle of a character: its later bytes all look like 10xxxxxx.
		std::size_t end = longest;
		while (end > 0 && ((unsigned char)out[end] & 0xC0) == 0x80) end--;
		out.resize(end);
	}
	// Windows drops dots and spaces from the end, and the comma goes with a name cut off.
	while (!out.empty() && std::string(" .,").find(out.back()) != std::string::npos) out.pop_back();
	return out;
}

std::string exportName(const std::string& title, const std::string& author, int page) {
	std::string base = title;
	while (!base.empty() && base.back() == ' ') base.pop_back();
	if (base.size() > 4 && upperCase(base.substr(base.size() - 4)) == ".CDL") base.resize(base.size() - 4);

	std::string name = cleaned(base, MAX_TITLE);
	if (name.empty()) name = "Circuit";
	const std::string by = cleaned(author, MAX_AUTHOR);
	if (!by.empty()) name += " - " + by;
	if (page > 0) name += " - Page " + std::to_string(page);

	// Names Windows keeps for devices, whatever comes after a dot.
	const std::string stem = upperCase(name.substr(0, name.find('.')));
	const bool numbered = stem.size() == 4 && stem[3] >= '1' && stem[3] <= '9' &&
		(stem.compare(0, 3, "COM") == 0 || stem.compare(0, 3, "LPT") == 0);
	if (numbered || stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL") name = "_" + name;
	return name;
}

std::string unusedName(const std::string& name, const std::function<bool(const std::string&)>& taken) {
	std::string candidate = name;
	for (int i = 2; taken(candidate); i++) candidate = name + " (" + std::to_string(i) + ")";
	return candidate;
}

std::vector<TitleFieldId> missingDetails(const TitleBlock& block, bool explain,
                                         const ExportSettings& settings) {
	std::vector<TitleFieldId> missing;
	if (!block.enabled) return missing;
	for (const TitleField& field : block.fields) {
		if (!field.shown || !field.value.empty()) continue;
		if ((field.id == TitleFieldId::Author && settings.warnAuthor) ||
		    (field.id == TitleFieldId::Status && settings.warnStatus) ||
		    (field.id == TitleFieldId::Notes && settings.warnNotes && explain))
			missing.push_back(field.id);
	}
	return missing;
}
