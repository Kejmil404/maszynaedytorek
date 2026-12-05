/*
This Source Code Form is subject to the
terms of the Mozilla Public License, v.
2.0. If a copy of the MPL was not
distributed with this file, You can
obtain one at
http://mozilla.org/MPL/2.0/.
*/

// The shortcuts of the editor, and the search of the commands (Ctrl+K).
//
// Every action is listed once: the keys the editor has always had (native ones: a shortcut set for one hands its old key on to
// what the editor does with it, and the old key does nothing then), and those which had no key, which run a function: each tool
// of each field of work, the wheel of the tools, the search. The shortcuts set are kept in the settings of the editor.

#include "stdafx.h"
#include "application/editormode.h"
#include "application/editortoolbutton.h"
#include "application/editoruilayer.h"
#include "editor/editorFormat.hpp"
#include "editor/editorSettings.hpp"
#include "utilities/Globals.h"
#include "utilities/translation.h"
#include "imgui/imgui.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cctype>

namespace
{

int constexpr modifiers{GLFW_MOD_SHIFT | GLFW_MOD_CONTROL | GLFW_MOD_ALT};

// the name of a key which glfw doesn't name, as it's written on it
char const *key_label(int const Key)
{
	switch (Key)
	{
	case GLFW_KEY_SPACE:
		return "Space";
	case GLFW_KEY_ESCAPE:
		return "Esc";
	case GLFW_KEY_ENTER:
		return "Enter";
	case GLFW_KEY_TAB:
		return "Tab";
	case GLFW_KEY_BACKSPACE:
		return "Backspace";
	case GLFW_KEY_INSERT:
		return "Insert";
	case GLFW_KEY_DELETE:
		return "Del";
	case GLFW_KEY_HOME:
		return "Home";
	case GLFW_KEY_END:
		return "End";
	case GLFW_KEY_PAGE_UP:
		return "PgUp";
	case GLFW_KEY_PAGE_DOWN:
		return "PgDn";
	case GLFW_KEY_LEFT:
		return "Left";
	case GLFW_KEY_RIGHT:
		return "Right";
	case GLFW_KEY_UP:
		return "Up";
	case GLFW_KEY_DOWN:
		return "Down";
	default:
		return nullptr;
	}
}

bool is_modifier(int const Key)
{
	return Key == GLFW_KEY_LEFT_SHIFT || Key == GLFW_KEY_RIGHT_SHIFT || Key == GLFW_KEY_LEFT_CONTROL || Key == GLFW_KEY_RIGHT_CONTROL || Key == GLFW_KEY_LEFT_ALT || Key == GLFW_KEY_RIGHT_ALT ||
	       Key == GLFW_KEY_LEFT_SUPER || Key == GLFW_KEY_RIGHT_SUPER;
}

std::string lowered(std::string Text)
{
	std::ranges::transform(Text, Text.begin(), [](unsigned char const Letter) { return static_cast<char>(std::tolower(Letter)); });
	return Text;
}

editor_mode_action native(std::string Id, char const *Group, char const *Name, int const Key, int const Mods = 0)
{
	editor_mode_action action;
	action.id = std::move(Id);
	action.group = Group;
	action.name = Name;
	action.standard = {Key, Mods};
	action.native = true;
	return action;
}

} // namespace

std::string editor_mode::chord_name(editor_mode_chord const &Chord)
{
	if (Chord.empty())
		return STR("none");
	std::string text;
	if ((Chord.mods & GLFW_MOD_CONTROL) != 0)
		text += "Ctrl+";
	if ((Chord.mods & GLFW_MOD_ALT) != 0)
		text += "Alt+";
	if ((Chord.mods & GLFW_MOD_SHIFT) != 0)
		text += "Shift+";
	if (Chord.key >= GLFW_KEY_F1 && Chord.key <= GLFW_KEY_F25)
		return text + "F" + std::to_string(Chord.key - GLFW_KEY_F1 + 1);
	if (auto const *label{key_label(Chord.key)}; label != nullptr)
		return text + label;
	if (auto const *name{glfwGetKeyName(Chord.key, 0)}; name != nullptr)
	{
		std::string key{name};
		std::ranges::transform(key, key.begin(), [](unsigned char const Letter) { return static_cast<char>(std::toupper(Letter)); });
		return text + key;
	}
	return text + "#" + std::to_string(Chord.key);
}

editor_mode_chord editor_mode::bound(editor_mode_action const &Action)
{
	auto const &bindings{EditorSettings.bindings()};
	if (auto const found{bindings.find(Action.id)}; found != bindings.end())
		return {found->second.first, found->second.second};
	return Action.standard;
}

std::vector<editor_mode_action> const &editor_mode::editor_actions()
{
	// listed again each frame they're needed in: their names follow the language, the tools the state of the editor
	if (m_actions_frame == ImGui::GetFrameCount())
		return m_actions;
	m_actions_frame = ImGui::GetFrameCount();
	m_actions.clear();
	auto const general{STR("General")};
	auto const camera{STR("View and camera")};
	auto const editing{STR("Editing")};
	m_actions.push_back(native("save", general.c_str(), STR_C("Save the scenery"), GLFW_KEY_S, GLFW_MOD_CONTROL));
	m_actions.push_back(native("undo", general.c_str(), STR_C("Undo"), GLFW_KEY_Z, GLFW_MOD_CONTROL));
	m_actions.push_back(native("redo", general.c_str(), STR_C("Redo"), GLFW_KEY_Y, GLFW_MOD_CONTROL));
	m_actions.push_back(native("docks", general.c_str(), STR_C("Unpin all docks for the most of the view, or pin them back"), GLFW_KEY_SPACE, GLFW_MOD_CONTROL));
	m_actions.push_back(native("help", general.c_str(), STR_C("Shortcuts"), GLFW_KEY_F1));
	{
		editor_mode_action search;
		search.id = "search";
		search.group = general;
		search.name = STR("Search the commands");
		search.standard = {GLFW_KEY_K, GLFW_MOD_CONTROL};
		search.run = [this]() {
			m_search_open = true;
			m_search_focus = true;
			m_search_text.fill('\0');
			m_search_index = 0;
		};
		m_actions.push_back(std::move(search));
	}
	{
		editor_mode_action wheel;
		wheel.id = "wheel";
		wheel.group = general;
		wheel.name = STR("The wheel of the tools at the cursor");
		wheel.run = [this]() { open_tool_wheel(m_toolwheel.key != 0); };
		m_actions.push_back(std::move(wheel));
	}
	m_actions.push_back(native("copy", editing.c_str(), STR_C("Copy"), GLFW_KEY_C, GLFW_MOD_CONTROL));
	m_actions.push_back(native("paste", editing.c_str(), STR_C("Paste"), GLFW_KEY_V, GLFW_MOD_CONTROL));
	m_actions.push_back(native("group", editing.c_str(), STR_C("Group the selected"), GLFW_KEY_G, GLFW_MOD_CONTROL));
	m_actions.push_back(native("delete", editing.c_str(), STR_C("Deletes what is selected"), GLFW_KEY_DELETE));
	m_actions.push_back(native("drop", editing.c_str(), STR_C("Drop to the ground"), GLFW_KEY_END));
	m_actions.push_back(native("bend", editing.c_str(), STR_C("Bend the model along the track"), GLFW_KEY_B));
	m_actions.push_back(native("split", editing.c_str(), STR_C("Split the track or the road at the cursor"), GLFW_KEY_K));
	m_actions.push_back(native("translate", editing.c_str(), STR_C("Gizmo: translate"), GLFW_KEY_Q));
	m_actions.push_back(native("rotate", editing.c_str(), STR_C("Gizmo: rotate"), GLFW_KEY_W));
	m_actions.push_back(native("scale", editing.c_str(), STR_C("Gizmo: scale"), GLFW_KEY_E));
	m_actions.push_back(native("local", editing.c_str(), STR_C("Gizmo: local space"), GLFW_KEY_R));
	m_actions.push_back(native("focus", camera.c_str(), STR_C("Fly to the selected"), GLFW_KEY_F));
	m_actions.push_back(native("ortho", camera.c_str(), STR_C("Top view, orthographic"), GLFW_KEY_O));
	m_actions.push_back(native("ride", camera.c_str(), STR_C("Ride along the track under the cursor"), GLFW_KEY_Y));
	m_actions.push_back(native("minimap", camera.c_str(), STR_C("Minimap"), GLFW_KEY_M, GLFW_MOD_CONTROL));

	// the fields of work and their tools: the keys of the slots of the toolbar, and each tool of each field on its own
	auto const fields{STR("Fields of work")};
	std::array const areas{work_area::surroundings, work_area::tracks, work_area::roads, work_area::terrain, work_area::events, work_area::cables};
	for (std::size_t index = 0; index < areas.size(); ++index)
	{
		auto const area{areas[index]};
		if ((area == work_area::events || area == work_area::cables) && false == EditorSettings.experimental())
			continue;
		m_actions.push_back(native("area." + std::to_string(index), fields.c_str(), work_area_name(area), GLFW_KEY_F2 + static_cast<int>(index)));
	}
	auto const slots{STR("Tools, by their place in the toolbar")};
	for (int slot = 1; slot <= 5; ++slot)
		m_actions.push_back(native("slot." + std::to_string(slot), slots.c_str(), format(STR_C("Tool %d of the field of work"), slot).c_str(), GLFW_KEY_0 + slot));
	for (std::size_t index = 0; index < areas.size(); ++index)
	{
		auto const area{areas[index]};
		if ((area == work_area::events || area == work_area::cables) && false == EditorSettings.experimental())
			continue;
		std::vector<editor_tool_button> buttons;
		work_area_tools(buttons, area);
		auto const group{format(STR_C("Tools: %s"), work_area_name(area))};
		for (std::size_t tool = 0; tool < buttons.size(); ++tool)
		{
			editor_mode_action action;
			action.id = "tool." + std::to_string(index) + "." + std::to_string(tool);
			action.group = group;
			action.name = buttons[tool].label;
			// the field of work is chosen first, then the tool at the same place of its toolbar
			action.run = [this, area, tool]() {
				if (current_work_area() != area)
					choose_work_area(area);
				std::vector<editor_tool_button> current;
				work_area_tools(current);
				if (tool < current.size() && current[tool].enabled && current[tool].action)
					current[tool].action();
			};
			m_actions.push_back(std::move(action));
		}
	}
	return m_actions;
}

void editor_mode::hand_key(editor_mode_chord const &Chord, int const Action)
{
	// the modifiers of the key handed on, as the editor reads them, for as long as it goes through
	auto const shift{Global.shiftState};
	auto const ctrl{Global.ctrlState};
	auto const alt{Global.altState};
	Global.shiftState = (Chord.mods & GLFW_MOD_SHIFT) != 0;
	Global.ctrlState = (Chord.mods & GLFW_MOD_CONTROL) != 0;
	Global.altState = (Chord.mods & GLFW_MOD_ALT) != 0;
	m_handing = true;
	on_key(Chord.key, glfwGetKeyScancode(Chord.key), Action, Chord.mods);
	m_handing = false;
	Global.shiftState = shift;
	Global.ctrlState = ctrl;
	Global.altState = alt;
}

void editor_mode::run_action(editor_mode_action const &Action)
{
	if (Action.run)
	{
		Action.run();
		return;
	}
	if (Action.native)
	{
		hand_key(Action.standard, GLFW_PRESS);
		hand_key(Action.standard, GLFW_RELEASE);
	}
}

bool editor_mode::shortcut_key(int const Key, int const Action, int const Mods)
{
	if (m_handing || is_modifier(Key))
		return false;
	// the shortcut being set takes the key: Esc leaves it as it was, Backspace takes it away
	if (false == m_capturing.empty())
	{
		if (Action != GLFW_PRESS)
			return true;
		auto &bindings{EditorSettings.bindings()};
		if (Key == GLFW_KEY_BACKSPACE)
			bindings[m_capturing] = {0, 0};
		else if (Key != GLFW_KEY_ESCAPE)
		{
			editor_mode_chord const chord{Key, Mods & modifiers};
			// a key is of one action: it's taken from another one which had it
			for (auto const &other : editor_actions())
				if (other.id != m_capturing && bound(other) == chord)
					bindings[other.id] = {0, 0};
			bindings[m_capturing] = {chord.key, chord.mods};
		}
		m_capturing.clear();
		m_actions_frame = -1;
		EditorSettings.save();
		return true;
	}
	if (Action == GLFW_RELEASE)
	{
		auto const handed{m_handed.find(Key)};
		if (handed == m_handed.end())
			return false;
		hand_key(handed->second, GLFW_RELEASE);
		m_handed.erase(handed);
		return true;
	}
	if (ImGui::GetIO().WantTextInput)
		return false;
	editor_mode_chord const pressed{Key, Mods & modifiers};
	auto const &actions{editor_actions()};
	auto const action{std::ranges::find_if(actions, [&pressed](editor_mode_action const &Each) { return bound(Each) == pressed; })};
	if (action != actions.end())
	{
		if (action->native && action->standard == pressed)
			return false; // its own key, as it always was
		if (action->native)
		{
			hand_key(action->standard, Action);
			m_handed[Key] = action->standard;
			return true;
		}
		if (Action == GLFW_PRESS)
		{
			m_toolwheel.key = action->id == "wheel" ? Key : 0;
			action->run();
		}
		return true;
	}
	// a key the editor has for an action moved to another key, or taken away, does nothing
	return std::ranges::any_of(actions, [&pressed](editor_mode_action const &Each) { return Each.native && Each.standard == pressed; });
}

void editor_mode::render_shortcut_settings()
{
	ImGui::TextDisabled("%s", STR_C("Click a shortcut and press the key for it; Backspace takes it away, Esc leaves it"));
	ImGui::SetNextItemWidth(-FLT_MIN);
	ImGui::InputTextWithHint("##shortcutfilter", STR_C("Find an action..."), m_shortcut_filter.data(), m_shortcut_filter.size());
	auto const filter{lowered(m_shortcut_filter.data())};
	if (ImGui::Button(STR_C("Default shortcuts for all")))
	{
		EditorSettings.bindings().clear();
		EditorSettings.save();
		m_actions_frame = -1;
	}
	if (false == ImGui::BeginTable("##shortcuts", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp, ImVec2(0.0f, ImGui::GetContentRegionAvail().y)))
		return;
	ImGui::TableSetupColumn(STR_C("Action"), ImGuiTableColumnFlags_WidthStretch, 3.0f);
	ImGui::TableSetupColumn(STR_C("Shortcut"), ImGuiTableColumnFlags_WidthStretch, 1.4f);
	ImGui::TableSetupColumn("##reset", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight());
	ImGui::TableSetupScrollFreeze(0, 1);
	ImGui::TableHeadersRow();
	std::string group;
	for (auto const &action : editor_actions())
	{
		if (false == filter.empty() && lowered(action.group + " " + action.name).find(filter) == std::string::npos)
			continue;
		if (action.group != group)
		{
			group = action.group;
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);
			ImGui::SeparatorText(group.c_str());
		}
		ImGui::PushID(action.id.c_str());
		ImGui::TableNextRow();
		ImGui::TableSetColumnIndex(0);
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(action.name.c_str());
		ImGui::TableSetColumnIndex(1);
		auto const chord{bound(action)};
		auto const label{m_capturing == action.id ? std::string{STR_C("Press a key...")} : chord_name(chord)};
		if (ImGui::Button(label.c_str(), ImVec2(-FLT_MIN, 0.0f)))
			m_capturing = action.id;
		ImGui::TableSetColumnIndex(2);
		if (chord != action.standard && ImGui::SmallButton("x"))
		{
			EditorSettings.bindings().erase(action.id);
			EditorSettings.save();
			m_actions_frame = -1;
		}
		if (chord != action.standard && ImGui::IsItemHovered())
			ImGui::SetTooltip(STR_C("Back to the default: %s"), chord_name(action.standard).c_str());
		ImGui::PopID();
	}
	ImGui::EndTable();
}

void editor_mode::render_command_search()
{
	if (false == m_search_open)
		return;
	// over the top of the view, as wide as a third of the window
	auto const *viewport{ImGui::GetMainViewport()};
	auto const width{std::max(420.0f * Global.ui_scale, viewport->WorkSize.x * 0.34f)};
	ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + (viewport->WorkSize.x - width) * 0.5f, viewport->WorkPos.y + viewport->WorkSize.y * 0.12f));
	ImGui::SetNextWindowSize(ImVec2(width, 0.0f));
	ImGui::SetNextWindowFocus();
	if (false == ImGui::Begin("##commandsearch", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::End();
		return;
	}
	if (m_search_focus)
	{
		ImGui::SetKeyboardFocusHere();
		m_search_focus = false;
	}
	ImGui::SetNextItemWidth(-FLT_MIN);
	auto const entered{ImGui::InputTextWithHint("##commandtext", STR_C("A tool, a field of work, a command..."), m_search_text.data(), m_search_text.size(), ImGuiInputTextFlags_EnterReturnsTrue)};
	auto const filter{lowered(m_search_text.data())};
	std::vector<editor_mode_action const *> found;
	for (auto const &action : editor_actions())
		if (filter.empty() || lowered(action.group + " " + action.name).find(filter) != std::string::npos)
			found.push_back(&action);
	if (ImGui::IsKeyPressed(ImGuiKey_DownArrow))
		++m_search_index;
	if (ImGui::IsKeyPressed(ImGuiKey_UpArrow))
		--m_search_index;
	m_search_index = std::clamp(m_search_index, 0, std::max(0, static_cast<int>(found.size()) - 1));
	editor_mode_action const *chosen{nullptr};
	auto const shown{std::min<std::size_t>(found.size(), 12)};
	for (std::size_t index = 0; index < shown; ++index)
	{
		auto const &action{*found[index]};
		auto const selected{static_cast<int>(index) == m_search_index};
		auto const text{action.group + "  ·  " + action.name};
		if (ImGui::Selectable(text.c_str(), selected))
			chosen = &action;
		if (auto const chord{bound(action)}; false == chord.empty())
		{
			auto const name{chord_name(chord)};
			ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - ImGui::CalcTextSize(name.c_str()).x);
			ImGui::TextDisabled("%s", name.c_str());
		}
	}
	if (found.size() > shown)
		ImGui::TextDisabled(STR_C("and %zu more"), found.size() - shown);
	if (entered && false == found.empty())
		chosen = found[static_cast<std::size_t>(m_search_index)];
	auto const close{chosen != nullptr || ImGui::IsKeyPressed(ImGuiKey_Escape) || (false == ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && false == m_search_focus)};
	ImGui::End();
	if (close)
		m_search_open = false;
	// run after the window is done with: an action may open another one
	if (chosen != nullptr)
		run_action(*chosen);
}
