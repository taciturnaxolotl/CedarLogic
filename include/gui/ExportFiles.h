// What to call an exported image. No windows and no wx in here, so that it can be
// tested by itself.

#pragma once

#include <functional>
#include <string>

// "title - author - Page 2", leaving out what is blank, or a page of 0. Whatever a file
// name cannot have is replaced or left out. `title` may end in ".cdl".
std::string exportName(const std::string& title, const std::string& author, int page);

// `name`, or "name (2)", "name (3)" and so on: the first one that is not `taken`.
std::string unusedName(const std::string& name, const std::function<bool(const std::string&)>& taken);
