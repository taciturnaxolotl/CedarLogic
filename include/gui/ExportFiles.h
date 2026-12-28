// What to call an exported image, and what to check before making one. No windows and
// no wx in here, so that it can be tested by itself.

#pragma once

#include <functional>
#include <string>
#include <vector>

#include "render/TitleBlock.h"

// How the user exports, from one time to the next. The text is UTF-8.
struct ExportSettings {
	bool askWhere = false;     // every time, instead of using `folder`
	std::string folder;        // blank: the user's Downloads
	std::string askedFolder;   // the last one chosen when asked
	std::string format = "png";   // or "svg" or "bmp"
	bool grid = false;
	bool connections = true;   // the dots at the ends of wires
	bool color = true;
	bool bold = false;
	int resolution = 4;        // or 2 or 6

	// Whether to stop for what is missing from the title block.
	bool warnAuthor = true;
	bool warnStatus = true;
	bool warnNotes = true;     // on a circuit that is not working or not tested
};

// "title - author - Page 2", leaving out what is blank, or a page of 0. Whatever a file
// name cannot have is replaced or left out. `title` may end in ".cdl".
std::string exportName(const std::string& title, const std::string& author, int page);

// `name`, or "name (2)", "name (3)" and so on: the first one that is not `taken`.
std::string unusedName(const std::string& name, const std::function<bool(const std::string&)>& taken);

// What the block should say but does not: Author, Status or Notes, if the user wants to
// be told about it. A field that is turned off is not missing. `explain` is true when the
// status calls for a note.
std::vector<cl::render::TitleFieldId> missingDetails(const cl::render::TitleBlock& block, bool explain,
                                                     const ExportSettings& settings);
