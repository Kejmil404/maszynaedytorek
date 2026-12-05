/*
This Source Code Form is subject to the
terms of the Mozilla Public License, v.
2.0. If a copy of the MPL was not
distributed with this file, You can
obtain one at
http://mozilla.org/MPL/2.0/.
*/

#pragma once

#include "editor/editorIcons.hpp"
#include "imgui/imgui.h"

#include <functional>

// a tool of the toolbar of a field of work: drawn there, on the wheel of the tools, and listed with the shortcuts
struct editor_tool_button
{
	editor_icons::icon picture; // icon::count if it has none: then it's only in the toolbar, as its name
	char const *label;
	char const *key; // nullptr if there's none
	char const *tooltip; // nullptr if the label says enough
	bool chosen;
	std::function<void()> action;
	bool group{false}; // a gap before it, it starts another group
	bool enabled{true};
	ImU32 accent{0}; // the colour of the family of the tool, 0 if it has none
};
