/*
This Source Code Form is subject to the
terms of the Mozilla Public License, v.
2.0. If a copy of the MPL was not
distributed with this file, You can
obtain one at
http://mozilla.org/MPL/2.0/.
*/

// over the 3d view: the tools of the field of work in a pill at its top, the modes of the gizmo in a column at its top left, the
// axes of the world and the top view in its top right corner

#include "stdafx.h"
#include "application/editormode.h"
#include "application/editortoolbutton.h"
#include "application/editoruilayer.h"
#include "application/editormodeshared.h"
#include "editor/editorFormat.hpp"
#include "editor/editorIcons.hpp"
#include "editor/editorSettings.hpp"
#include "rendering/renderer.h"
#include "utilities/Globals.h"
#include "utilities/translation.h"
#include "imgui/imgui.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <numbers>
#include <vector>

namespace
{

using editor_icons::icon;
using tool_button = editor_tool_button;

float scale()
{
	return std::max(1.0f, Global.ui_scale);
}

bool terrain_tools_more{false};

// side of a button, the icon with some room around it
float button_side()
{
	return editor_icons::size() + 10.0f * scale();
}

// a window of no looks of its own, for the buttons over the 3d view; it takes the mouse only where it lies
bool begin_overlay(char const *Name, ImVec2 const &Position, ImVec2 const &Size)
{
	ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);
	ImGui::SetNextWindowPos(Position);
	ImGui::SetNextWindowSize(Size);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1.0f, 1.0f));
	auto const flags{ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
	                 ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollWithMouse};
	auto const open{ImGui::Begin(Name, nullptr, flags)};
	ImGui::PopStyleVar(3);
	return open;
}

// the name of the tool with its key, and what it does
void button_tooltip(tool_button const &Button)
{
	std::string tip{Button.label};
	if (Button.key != nullptr)
		tip += std::string{"  ["} + Button.key + "]";
	if (Button.tooltip != nullptr)
		tip += std::string{"\n"} + Button.tooltip;
	ImGui::SetTooltip("%s", tip.c_str());
}

// the first letters of the label in place of the icon, if the renderer can't show images
void icon_or_letters(ImDrawList *List, tool_button const &Button, ImVec2 const &Center, ImU32 const Color)
{
	if (editor_icons::draw(List, Button.picture, Center, Color))
		return;
	char const text[]{Button.label[0], (Button.label[0] != '\0' ? Button.label[1] : '\0'), '\0'};
	auto const size{ImGui::CalcTextSize(text)};
	List->AddText(ImVec2(Center.x - size.x * 0.5f, Center.y - size.y * 0.5f), Color, text);
}

// the button with the icon at the place; the label stands in for the icon if the renderer can't show images
void icon_button(tool_button const &Button, ImVec2 const &Position, int const Id)
{
	auto const side{button_side()};
	ImGui::SetCursorScreenPos(Position);
	ImGui::PushID(Id);
	auto const clicked{ImGui::InvisibleButton("##tool", ImVec2(side, side))};
	ImGui::PopID();
	auto const hovered{ImGui::IsItemHovered()};
	auto *list{ImGui::GetWindowDrawList()};
	ImVec2 const end{Position.x + side, Position.y + side};
	auto const rounding{4.0f * scale()};
	auto const background{Button.chosen                 ? ImGui::GetColorU32(ImGuiCol_ButtonActive) :
	                      hovered && Button.enabled ? ImGui::GetColorU32(ImGuiCol_ButtonHovered) :
	                                                    IM_COL32(24, 26, 30, 200)};
	list->AddRectFilled(Position, end, background, rounding);
	if (Button.chosen)
		list->AddRect(Position, end, ImGui::GetColorU32(ImGuiCol_CheckMark), rounding, 0, 1.5f * scale());
	auto const color{Button.enabled ? (Button.chosen || hovered ? IM_COL32(255, 255, 255, 255) : IM_COL32(215, 220, 225, 235)) : IM_COL32(150, 150, 150, 110)};
	icon_or_letters(list, Button, ImVec2(Position.x + side * 0.5f, Position.y + side * 0.5f), color);
	if (hovered)
		button_tooltip(Button);
	if (clicked && Button.enabled && Button.action)
		Button.action();
}

} // namespace

void editor_mode::render_viewport_overlays()
{
	render_tool_wheel();
	render_command_search();
	render_tool_pill();
	auto const width{editor_ui::view_max().x - editor_ui::view_min().x};
	auto const height{editor_ui::view_max().y - editor_ui::view_min().y};
	// a view squeezed between the docks has no room for them
	if (width < 8.0f * button_side() || height < 6.0f * button_side())
		return;
	render_viewport_gizmo();
	render_view_axes();
}

void editor_mode::work_area_tools(std::vector<tool_button> &Buttons)
{
	work_area_tools(Buttons, current_work_area());
}

void editor_mode::work_area_tools(std::vector<tool_button> &Buttons, work_area const Area)
{
	switch (Area)
	{
	case work_area::surroundings:
	{
		struct mode
		{
			icon picture;
			char const *label;
			char const *key;
			nodebank_panel::edit_mode which;
		};
		mode const modes[] = {{icon::select, STR_C("Select"), "1", nodebank_panel::MODIFY},
		                      {icon::insert, STR_C("Insert"), "2", nodebank_panel::ADD},
		                      {icon::brush, STR_C("Brush"), "3", nodebank_panel::BRUSH},
		                      {icon::area_fill, STR_C("Area fill"), "4", nodebank_panel::FILL},
		                      {icon::copy_to_bank, STR_C("Copy to bank"), "5", nodebank_panel::COPY}};
		for (auto const &entry : modes)
			Buttons.push_back({entry.picture, entry.label, entry.key, nullptr, ui()->mode() == entry.which, [this, which = entry.which]() { choose_edit_mode(which); }});
		break;
	}
	case work_area::tracks:
	{
		auto const vehicle{m_track_tab == track_tab::lineside && m_vehicle.tab().open};
		auto const add = [&](track_tab const Tab, bool const Group) {
			auto const &modes{track_modes()};
			auto const found{std::find_if(modes.begin(), modes.end(), [&](track_mode const &Mode) { return Mode.tab == Tab; })};
			if (found == modes.end())
				return;
			// a tool chosen again gives way to the select one
			auto const chosen{(m_track_tab == Tab || (Tab == track_tab::straights && track_plan_tab())) && false == (Tab == track_tab::lineside && vehicle)};
			Buttons.push_back({found->picture, STR_C(found->label), found->key, STR_C(found->tooltip), chosen, [this, Tab, chosen]() {
				                   show_track_tab(chosen ? track_tab::path : Tab);
				                   // Posts opens on the posts, whichever part of the tab was left open
				                   if (Tab == track_tab::lineside && false == chosen)
					                   m_hekto.tab().expand = true;
			                   }, Group});
			Buttons.back().accent = family_colour(found->family);
		};
		// the tools of laying track first, then the signals, the km and the posts a plain line needs; the others behind More, shown while one of them is in use
		add(track_tab::path, false);
		add(track_tab::lay, false);
		add(track_tab::straights, false);
		add(track_tab::turnout, false);
		add(track_tab::parallel, false);
		add(track_tab::signals, true);
		add(track_tab::kilometrage, false);
		add(track_tab::lineside, false);
		auto const advanced{m_track_tab == track_tab::turntable || srk_tab() || vehicle || m_track_tab == track_tab::profile || m_track_tab == track_tab::speed || m_track_tab == track_tab::joints || m_gauge.is_open()};
		auto const more{EditorSettings.track_tools_more()};
		Buttons.push_back({icon::more, more ? STR_C("Less") : STR_C("More"), nullptr, STR_C("Turntable, stations and their signals, line block, trainset, profile, speed, joints, gauge"), more, [more]() {
			                   EditorSettings.track_tools_more(false == more);
			                   EditorSettings.save();
		                   }, true});
		if (false == more && false == advanced)
			break;
		add(track_tab::turntable, true);
		add(track_tab::station, false);
		add(track_tab::station_signals, false);
		add(track_tab::line_block, false);
		Buttons.push_back({icon::vehicle, STR_C("Trainset"), nullptr, STR_C("A trainset on the selected track: written to the scenery on save, and to drive at once"), vehicle, [this, vehicle]() {
			                   show_track_tab(vehicle ? track_tab::path : track_tab::lineside);
			                   m_vehicle.tab().expand = false == vehicle;
		                   }});
		Buttons.back().accent = family_colour(1);
		add(track_tab::profile, true);
		add(track_tab::speed, false);
		add(track_tab::joints, false);
		Buttons.push_back({icon::gauge, STR_C("Structure gauge"), nullptr, STR_C("Checks which models enter the structure gauge of the tracks and the clearance over the roads (skrajnia budowli)"), m_gauge.is_open(),
		                   [this]() { m_gauge.toggle(); }});
		Buttons.back().accent = family_colour(2);
		break;
	}
	case work_area::roads:
	{
		auto &tool{m_roadtool};
		Buttons.push_back({icon::select, STR_C("Select"), nullptr, STR_C("LMB: a road piece, a junction, a point where pieces meet, a level crossing or a traffic point"), tool.tool == 0, [this]() { road_choose_tool(0); }});
		Buttons.push_back({icon::road, STR_C("Build"), nullptr, STR_C("LMB: start a road, then each next point; on a loose end, the side of a road or a junction it's joined to them"), tool.tool == 1, [this]() { road_choose_tool(1); }});
		Buttons.push_back({icon::place, STR_C("Place"), nullptr, STR_C("Level crossings, and the points where vehicles appear on the roads or are taken off them"), tool.tool == 2, [this]() { road_choose_tool(2); }});
		if (tool.tool == 2)
		{
			// what the place tool puts
			char const *const kinds[] = {STR_C("Level crossing"), STR_C("Spawn point"), STR_C("Removal point"), STR_C("Pedestrian crossing")};
			for (int index = 0; index < static_cast<int>(std::size(kinds)); ++index)
				Buttons.push_back({icon::count, kinds[index], nullptr, nullptr, tool.placekind == index, [&tool, index]() { tool.placekind = index; }, index == 0});
		}
		Buttons.push_back({icon::lanes, STR_C("Show lanes"), nullptr, STR_C("The lanes of the roads drawn as the paths the vehicles take"), tool.lanes, [&tool]() { tool.lanes = !tool.lanes; }, true});
		break;
	}
	case work_area::events:
	{
		// as in the surroundings: Select picks the sounds and moves them with the gizmo, Insert puts new ones
		auto &state{m_events};
		Buttons.push_back({icon::select, STR_C("Select"), "1", STR_C("LMB picks a sound, the gizmo moves it; Del deletes it, Esc deselects it"), false == state.placing, [this]() { events_choose_tool(false); }});
		Buttons.push_back({icon::insert, STR_C("Insert"), "2", STR_C("LMB on the ground puts a sound of the file chosen in the tool options"), state.placing, [this]() { events_choose_tool(true); }});
		auto const chosen{state.selected >= 0 && state.selected < static_cast<int>(state.sounds.size())};
		auto const listening{chosen && state.previewing == state.selected};
		Buttons.push_back({icon::sound, listening ? STR_C("Stop") : STR_C("Listen"), nullptr, STR_C("The selected sound played where it is, in a loop, until stopped"), listening,
		                   [this, listening]() { events_listen(listening ? -1 : m_events.selected); }, true});
		Buttons.back().enabled = chosen;
		Buttons.push_back({icon::count, STR_C("Ranges"), nullptr, STR_C("How far each sound is heard, drawn around all of them; else around the selected one only"), state.ranges, [&state]() { state.ranges = false == state.ranges; }});
		break;
	}
	case work_area::cables:
	{
		// as in the surroundings: Select picks the cables and their points, the gizmo moves a point, Lay lays new ones
		auto &state{m_cables};
		Buttons.push_back({icon::select, STR_C("Select"), "1", STR_C("LMB picks a cable or a point of it, the gizmo moves the point; Ctrl+LMB puts a point into a span, Del deletes"), false == state.laying && false == state.wiring, [this]() {
			                   cables_finish();
			                   m_cables.laying = false;
			                   m_cables.wiring = false;
		                   }});
		Buttons.push_back({icon::cable, STR_C("Lay"), "2", STR_C("LMB puts the points a new cable hangs from; Enter ends it"), state.laying, [&state]() {
			                   state.laying = true;
			                   state.wiring = false;
		                   }});
		Buttons.push_back({icon::work_cables, STR_C("Wiring"), "3", STR_C("The poles clicked one after another, the wires led along them where the templates of the poles say they hang"), state.wiring, [this]() {
			                   cables_finish();
			                   m_cables.laying = false;
			                   m_cables.wiring = true;
		                   }});
		Buttons.push_back({icon::magnet, STR_C("Snap"), nullptr, STR_C("A point goes onto a point of a model (an insulator) or of a cable near the cursor"), m_snap_objects, [this]() { m_snap_objects = false == m_snap_objects; }, true});
		Buttons.push_back({icon::more, STR_C("Points"), nullptr, STR_C("The points of all the cables marked; else of the selected one only"), state.points, [&state]() { state.points = false == state.points; }});
		Buttons.push_back({icon::objects, STR_C("Scenery lines"), nullptr, STR_C("The lines of the scenery files near the camera marked: they can be picked and taken over"), state.scenery_shown, [&state]() { state.scenery_shown = false == state.scenery_shown; }});
		break;
	}
	case work_area::terrain:
	{
		// what the left button does on the terrain
		auto const choose = [this](terrain_tool const Tool) { return [this, Tool]() { m_terrain_tool = Tool; }; };
		auto const chosen = [this](terrain_tool const Tool) { return m_terrain_tool == Tool; };
		Buttons.push_back({icon::select, STR_C("Select"), nullptr, STR_C("LMB picks the models, as in the surroundings"), chosen(terrain_tool::none), choose(terrain_tool::none)});
		Buttons.push_back({icon::sculpt, STR_C("Sculpt"), nullptr, STR_C("LMB raises the terrain under the brush, Shift+LMB lowers it"), chosen(terrain_tool::sculpt), choose(terrain_tool::sculpt)});
		Buttons.push_back({icon::smooth, STR_C("Smooth"), nullptr, STR_C("LMB evens the terrain out under the brush"), chosen(terrain_tool::smooth), choose(terrain_tool::smooth)});
		Buttons.push_back({icon::profile, STR_C("Level"), nullptr, STR_C("LMB leads the terrain under the brush to the target height, Ctrl+LMB takes the target height from what's under the cursor"),
		                   chosen(terrain_tool::level), choose(terrain_tool::level)});
		Buttons.push_back({icon::brush, STR_C("Paint"), nullptr, STR_C("LMB paints the material chosen in the palette, Shift+LMB the first material of the palette"), chosen(terrain_tool::paint) && false == m_terrain_erase,
		                   [this]() {
			                   m_terrain_tool = terrain_tool::paint;
			                   m_terrain_erase = false;
		                   }});
		Buttons.push_back({icon::eraser, STR_C("Eraser"), nullptr, STR_C("LMB takes the painted materials away under the brush, back to the first material of each chunk; Shift+LMB all of them always"),
		                   chosen(terrain_tool::paint) && m_terrain_erase, [this]() {
			                   m_terrain_tool = terrain_tool::paint;
			                   m_terrain_erase = true;
		                   }});
		Buttons.push_back({icon::chunks, STR_C("Chunks"), nullptr, STR_C("LMB adds a chunk next to the clicked one, Shift+LMB removes it"), chosen(terrain_tool::chunks), choose(terrain_tool::chunks)});
		Buttons.push_back({icon::area_fill, STR_C("Water"), nullptr, STR_C("LMB adds a point of the outline of a body of water, Shift+LMB takes the last one back"), chosen(terrain_tool::water), choose(terrain_tool::water)});
		Buttons.push_back({icon::area_fill, STR_C("Fill"), nullptr, STR_C("LMB adds a point of the outline of an area to fill with a material, Shift+LMB takes the last one back"), chosen(terrain_tool::fill),
		                   choose(terrain_tool::fill)});
		auto const orthophoto{m_orthophoto.enabled()};
		Buttons.push_back({icon::orthophoto, STR_C("Orthophoto"), nullptr, STR_C("Aerial imagery of geoportal.gov.pl under the scenery, laid out by the origin of the scenery"), orthophoto,
		                   [this, orthophoto]() { choose_orthophoto(false == orthophoto); }, true});
		auto const advanced{m_terrain_tool == terrain_tool::spacing || m_terrain_tool == terrain_tool::restore || orthophoto_settings_open()};
		Buttons.push_back({icon::more, terrain_tools_more ? STR_C("Less") : STR_C("More"), nullptr, STR_C("Point spacing, restoring the terrain, orthophoto settings"), terrain_tools_more,
		                   []() { terrain_tools_more = false == terrain_tools_more; }, true});
		if (false == terrain_tools_more && false == advanced)
			break;
		Buttons.push_back({icon::count, STR_C("Point spacing"), nullptr, STR_C("LMB selects the clicked chunk, Ctrl+LMB adds one or takes it away; the tool options convert the point spacing of the selected"),
		                   chosen(terrain_tool::spacing), choose(terrain_tool::spacing), true});
		Buttons.push_back({icon::joints, STR_C("Restore terrain"), nullptr, STR_C("LMB takes back the touch-ups made over the tracks: the terrain returns to the shape the tracks give it"), chosen(terrain_tool::restore),
		                   choose(terrain_tool::restore)});
		Buttons.push_back({icon::count, STR_C("Orthophoto settings..."), nullptr, nullptr, orthophoto_settings_open(), [this]() {
			                   // among the base layers in the layers window
			                   ui()->show_layers();
			                   m_orthophoto_window = true;
		                   }});
		break;
	}
	}
}

namespace
{

// the names next to the icons of the tools if there's room for them; if there isn't, the name of the chosen tool only, or none
enum class tool_names
{
	all,
	chosen,
	none
};

// sizes of the buttons in the pill of the tools
struct pill_metrics
{
	float s;
	float iconside;
	float buttonheight;
	float pad; // inside the button, at its ends
	float spacing; // between the icon and the name
	float gap;
	float groupgap;

	bool named(tool_button const &Button, tool_names const Names) const
	{
		return Button.picture == icon::count || Names == tool_names::all || (Names == tool_names::chosen && Button.chosen);
	}
	float width(tool_button const &Button, tool_names const Names) const
	{
		if (false == named(Button, Names))
			return std::max(buttonheight, iconside + pad);
		auto result{2.0f * pad + ImGui::CalcTextSize(Button.label).x};
		if (Button.picture != icon::count)
			result += iconside + spacing;
		return result;
	}
	float total(std::vector<tool_button> const &Buttons, tool_names const Names) const
	{
		auto result{0.0f};
		for (std::size_t index = 0; index < Buttons.size(); ++index)
		{
			result += width(Buttons[index], Names);
			if (index > 0)
				result += Buttons[index].group ? groupgap : gap;
		}
		return result;
	}
};

// a tool in the pill: the chosen one stands out as the chosen field of work does, the others as buttons
void pill_button(tool_button const &Button, ImVec2 const &Position, float const Width, pill_metrics const &Metrics, tool_names const Shown, int const Id)
{
	auto *list{ImGui::GetWindowDrawList()};
	ImVec2 const size{Width, Metrics.buttonheight};
	ImGui::SetCursorScreenPos(Position);
	ImGui::PushID(Id);
	auto const clicked{ImGui::InvisibleButton("##tool", size)};
	ImGui::PopID();
	auto const hovered{ImGui::IsItemHovered()};
	auto const s{Metrics.s};
	auto const rounding{5.0f * s};
	ImVec2 const end{Position.x + size.x, Position.y + size.y};
	if (Button.chosen)
		list->AddRectFilled(Position, end, ImGui::GetColorU32(ImGuiCol_Header), rounding);
	else if (hovered && Button.enabled)
		list->AddRectFilled(Position, end, ImGui::GetColorU32(ImGuiCol_HeaderHovered), rounding);
	auto const accent{Button.accent != 0 ? Button.accent : ImGui::GetColorU32(ImGuiCol_CheckMark)};
	if (Button.chosen)
		list->AddRectFilled(ImVec2(Position.x + rounding, end.y - 2.5f * s), ImVec2(end.x - rounding, end.y), accent, 1.5f * s);
	else if (Button.accent != 0)
		list->AddRectFilled(ImVec2(Position.x + rounding * 1.5f, end.y - 1.0f * s), ImVec2(end.x - rounding * 1.5f, end.y), (Button.accent & ~IM_COL32_A_MASK) | (IM_COL32(0, 0, 0, hovered ? 200 : 90) & IM_COL32_A_MASK));
	auto color{ImGui::GetColorU32(ImGuiCol_TextDisabled)};
	if (Button.enabled)
		color = ImGui::GetColorU32(ImGuiCol_Text, Button.chosen || hovered ? 1.0f : 0.8f);
	auto const center{Position.y + size.y * 0.5f};
	if (Metrics.named(Button, Shown))
	{
		auto textx{Position.x + Metrics.pad};
		if (Button.picture != icon::count)
		{
			editor_icons::draw(list, Button.picture, ImVec2(textx + Metrics.iconside * 0.5f, center), Button.chosen && Button.accent != 0 ? Button.accent : color);
			textx += Metrics.iconside + Metrics.spacing;
		}
		list->AddText(ImVec2(textx, std::round(center - ImGui::GetFontSize() * 0.5f)), color, Button.label);
	}
	else
		icon_or_letters(list, Button, ImVec2(Position.x + size.x * 0.5f, center), color);
	if (hovered)
		button_tooltip(Button);
	if (clicked && Button.enabled && Button.action)
		Button.action();
}

} // namespace

// the tools of the field of work in a pill floating at the top of the 3d view: the name of the field, its tools, undo and redo
void editor_mode::render_tool_pill()
{
	std::vector<tool_button> buttons;
	buttons.reserve(24);
	work_area_tools(buttons);
	auto const s{scale()};
	auto const height{std::max(ImGui::GetFrameHeight(), editor_icons::size() + 12.0f * s)};
	auto const margin{4.0f * s}; // over and under the buttons
	pill_metrics const metrics{s, editor_icons::size(), height - 2.0f * margin, 7.0f * s, 5.0f * s, 3.0f * s, 13.0f * s};
	// the name of the field of work before the tools, as wide as the longest name, so the tools stay in place
	auto const captionmargin{std::round(ImGui::GetFontSize() * 0.75f)};
	auto widest{0.0f};
	for (auto const area : {work_area::surroundings, work_area::tracks, work_area::roads, work_area::terrain, work_area::events, work_area::cables})
		widest = std::max(widest, ImGui::CalcTextSize(work_area_name(area)).x);
	auto const caption{widest + 2.0f * captionmargin};
	auto const history{2.0f * metrics.buttonheight + metrics.gap};
	auto const ends{6.0f * s};
	auto const fixed{2.0f * ends + caption + history + metrics.groupgap};
	// out of the way of the axes of the world in the top right corner, on both sides so that it stays in the middle
	auto const viewwidth{editor_ui::view_max().x - editor_ui::view_min().x};
	auto const room{viewwidth - 2.0f * (96.0f * s + 8.0f * s)};
	auto shown{tool_names::none};
	for (auto const option : {tool_names::all, tool_names::chosen})
	{
		if (fixed + metrics.total(buttons, option) <= room)
		{
			shown = option;
			break;
		}
	}
	auto const width{fixed + metrics.total(buttons, shown)};
	ImVec2 const origin{std::round((editor_ui::view_min().x + editor_ui::view_max().x - width) * 0.5f), editor_ui::view_min().y + 8.0f * s};
	if (begin_overlay("##editortoolbar", origin, ImVec2(width, height)))
	{
		auto *list{ImGui::GetWindowDrawList()};
		ImVec2 const end{origin.x + width, origin.y + height};
		auto const rounding{9.0f * s};
		auto background{ImGui::GetStyleColorVec4(ImGuiCol_MenuBarBg)};
		background.w = 0.96f;
		list->AddRectFilled(origin, end, ImGui::GetColorU32(background), rounding);
		list->AddRect(origin, end, ImGui::GetColorU32(ImGuiCol_Border), rounding, 0, 1.0f);
		auto const name{work_area_name(current_work_area())};
		auto const text{ImGui::CalcTextSize(name)};
		list->AddText(ImVec2(origin.x + ends + captionmargin, std::round(origin.y + (height - text.y) * 0.5f)), ImGui::GetColorU32(ImGuiCol_Text), name);
		auto const separator = [list, &origin, height](float const X) {
			list->AddLine(ImVec2(std::round(X), origin.y + height * 0.22f), ImVec2(std::round(X), origin.y + height * 0.78f), ImGui::GetColorU32(ImGuiCol_Separator));
		};
		separator(origin.x + ends + caption);
		auto x{origin.x + ends + caption + metrics.groupgap * 0.5f};
		auto const top{origin.y + margin};
		for (std::size_t index = 0; index < buttons.size(); ++index)
		{
			auto const &button{buttons[index]};
			if (index > 0)
			{
				x += button.group ? metrics.groupgap : metrics.gap;
				if (button.group)
					separator(x - metrics.groupgap * 0.5f);
			}
			auto const size{metrics.width(button, shown)};
			pill_button(button, ImVec2(x, top), size, metrics, shown, static_cast<int>(index));
			x += size;
		}
		separator(end.x - ends - history - metrics.groupgap * 0.5f);
		render_pill_history(ImVec2(end.x - ends - history, top), metrics.buttonheight, metrics.gap);
	}
	ImGui::End();
}

// undo and redo, as Ctrl+Z and Ctrl+Y: not in the middle of a drag, it would go on from the state which was undone
void editor_mode::render_pill_history(ImVec2 const &Position, float const Side, float const Gap)
{
	auto const s{scale()};
	auto *list{ImGui::GetWindowDrawList()};
	auto const rounding{5.0f * s};
	auto const dragging{m_track_gizmo_using || m_track_set_using || m_straights.dragging || m_extend.active || m_switch.placing || m_point_drag.active || m_handle_drag.active};
	for (int index = 0; index < 2; ++index)
	{
		auto const redo{index == 1};
		auto const steps{redo ? g_redo.size() : m_history.size()};
		auto const enabled{steps > 0 && false == dragging && false == m_history_busy};
		ImVec2 const position{Position.x + static_cast<float>(index) * (Side + Gap), Position.y};
		ImVec2 const end{position.x + Side, position.y + Side};
		ImGui::SetCursorScreenPos(position);
		ImGui::PushID(redo ? "##redo" : "##undo");
		auto const clicked{ImGui::InvisibleButton("##history", ImVec2(Side, Side))};
		ImGui::PopID();
		auto const hovered{ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)};
		if (hovered && enabled)
			list->AddRectFilled(position, end, ImGui::GetColorU32(ImGuiCol_HeaderHovered), rounding);
		auto const colour{enabled ? ImGui::GetColorU32(ImGuiCol_Text, hovered ? 1.0f : 0.8f) : ImGui::GetColorU32(ImGuiCol_TextDisabled, 0.6f)};
		// a hook of an arrow: back to the left for undo, on to the right for redo
		auto const centre{ImVec2(position.x + Side * 0.5f, position.y + Side * 0.5f)};
		auto const r{Side * 0.22f};
		auto const direction{redo ? -1.0f : 1.0f};
		ImVec2 const from{centre.x + direction * r, centre.y + r * 0.9f};
		ImVec2 const to{centre.x - direction * r * 0.2f, centre.y - r * 0.55f};
		list->AddBezierCubic(from, ImVec2(centre.x + direction * r * 1.6f, centre.y + r * 0.2f), ImVec2(centre.x + direction * r * 1.2f, centre.y - r * 0.6f), to, colour, 1.8f * s);
		list->AddLine(to, ImVec2(to.x - direction * r * 0.9f, to.y), colour, 1.8f * s);
		list->AddTriangleFilled(ImVec2(to.x - direction * r * 1.45f, to.y), ImVec2(to.x - direction * r * 0.75f, to.y - r * 0.5f), ImVec2(to.x - direction * r * 0.75f, to.y + r * 0.5f), colour);
		if (hovered)
			ImGui::SetTooltip("%s", (redo ? format(STR_C("Redo (Ctrl+Y): %zu steps"), steps) : format(STR_C("Undo (Ctrl+Z): %zu steps"), steps)).c_str());
		if (clicked && enabled)
		{
			if (redo)
				redo_last();
			else
				undo_last();
		}
	}
}

void editor_mode::render_viewport_gizmo()
{
	// the gizmo moves the models and the tracks; on the terrain the mouse is the brush's
	// in the tracks the row stays with the gizmo hidden, so it can be brought out with a click
	auto const tracks{ui()->mode() == nodebank_panel::TRACK};
	if ((false == tracks && false == m_gizmo_enabled) || current_work_area() == work_area::terrain || (tracks && track_plan_tab()))
		return;
	auto const tooltip{STR_C("What the handles of the gizmo on the selection do when dragged; Ctrl held snaps the values")};
	auto const on{gizmo_shown()};
	auto const choose = [this](gizmo_operation const Operation) {
		m_gizmo_op = Operation;
		if (ui()->mode() == nodebank_panel::TRACK)
			m_track_gizmo_on = true;
	};
	std::vector<tool_button> buttons;
	if (tracks)
		buttons.push_back({icon::select, STR_C("No gizmo"), nullptr, STR_C("The gizmo hidden: a track is changed by dragging its ends, and won't move nor bend by chance; its control vectors come out with the gizmo"), false == on, [this]() { m_track_gizmo_on = false; }});
	buttons.push_back({icon::translate, STR_C("Translate"), "Q", tooltip, on && m_gizmo_op == gizmo_operation::translate, [choose]() { choose(gizmo_operation::translate); }, tracks});
	buttons.push_back({icon::rotate, STR_C("Rotate"), "W", tooltip, on && m_gizmo_op == gizmo_operation::rotate, [choose]() { choose(gizmo_operation::rotate); }});
	buttons.push_back({icon::scale, STR_C("Scale"), "E", tooltip, on && m_gizmo_op == gizmo_operation::scale, [choose]() { choose(gizmo_operation::scale); }});
	// the gizmo always scales along the axes of the model
	buttons.push_back({icon::local_space, STR_C("Local space"), "R", STR_C("The handles along the axes of the selected model instead of the axes of the world"), on && (m_gizmo_local || m_gizmo_op == gizmo_operation::scale),
	                   [this]() { m_gizmo_local = !m_gizmo_local; }, true, on && m_gizmo_op != gizmo_operation::scale});
	// drawn to the other models while moved; what to and how near is set in the options of the gizmo
	if (false == tracks)
		buttons.push_back({icon::magnet, STR_C("Snap to objects"), nullptr, STR_C("While moved with the gizmo the model is drawn to the other models; Alt held: not"), on && m_snap_objects,
		                   [this]() { m_snap_objects = !m_snap_objects; }, false, on && m_gizmo_op == gizmo_operation::translate});
	// in a column at the top left, under it nothing else of the overlays
	auto const side{button_side()};
	auto const gap{2.0f * scale()};
	auto const groupgap{8.0f * scale()};
	auto const margin{8.0f * scale()};
	auto const pad{3.0f * scale()};
	float height{0.0f};
	for (auto const &button : buttons)
	{
		height += side;
		if (&button != &buttons.front())
			height += button.group ? groupgap : gap;
	}
	ImVec2 const origin{editor_ui::view_min().x + margin + pad, editor_ui::view_min().y + margin + pad};
	if (begin_overlay("##viewportgizmo", ImVec2(origin.x - pad, origin.y - pad), ImVec2(side + 2.0f * pad, height + 2.0f * pad)))
	{
		auto *list{ImGui::GetWindowDrawList()};
		auto background{ImGui::GetStyleColorVec4(ImGuiCol_MenuBarBg)};
		background.w = 0.9f;
		ImVec2 const low{origin.x - pad, origin.y - pad};
		ImVec2 const high{origin.x + side + pad, origin.y + height + pad};
		list->AddRectFilled(low, high, ImGui::GetColorU32(background), 8.0f * scale());
		list->AddRect(low, high, ImGui::GetColorU32(ImGuiCol_Border), 8.0f * scale(), 0, 1.0f);
		auto y{origin.y};
		for (std::size_t index = 0; index < buttons.size(); ++index)
		{
			if (buttons[index].group)
				y += groupgap - gap;
			icon_button(buttons[index], ImVec2(origin.x, y), static_cast<int>(index));
			y += side + gap;
		}
	}
	ImGui::End();
}

void editor_mode::render_view_axes()
{
	// the axes of the world as the camera sees them, as in blender: a click on one looks along it
	auto const s{scale()};
	auto const radius{40.0f * s};
	auto const margin{8.0f * s};
	auto const side{button_side()};
	auto const size{2.0f * radius};
	ImVec2 const origin{editor_ui::view_max().x - margin - size, editor_ui::view_min().y + margin};
	if (begin_overlay("##viewaxes", origin, ImVec2(size, size + 6.0f * s + side)))
	{
		auto *list{ImGui::GetWindowDrawList()};
		ImVec2 const center{origin.x + radius, origin.y + radius};
		ImGui::SetCursorScreenPos(origin);
		ImGui::InvisibleButton("##axes", ImVec2(size, size));
		auto const hovered{ImGui::IsItemHovered()};
		auto const clicked{ImGui::IsItemClicked(ImGuiMouseButton_Left)};
		if (hovered)
			list->AddCircleFilled(center, radius, IM_COL32(255, 255, 255, 28), 48);
		// the view matrix is of the camera turned only, the axes go through it as they are
		glm::mat3 const view{GfxRenderer->Camera_View_Matrix()};
		struct end
		{
			int axis;
			bool positive;
			glm::vec3 seen;
		};
		std::array<end, 6> ends;
		for (int axis = 0; axis < 3; ++axis)
		{
			glm::vec3 direction{0.0f};
			direction[axis] = 1.0f;
			auto const seen{view * direction};
			ends[axis * 2] = {axis, true, seen};
			ends[axis * 2 + 1] = {axis, false, -seen};
		}
		// the farther ones first, the nearer ones over them
		std::sort(ends.begin(), ends.end(), [](end const &Left, end const &Right) { return Left.seen.z < Right.seen.z; });
		ImU32 const colors[]{IM_COL32(230, 70, 80, 255), IM_COL32(130, 200, 40, 255), IM_COL32(60, 135, 235, 255)};
		char const *const names[]{"X", "Y", "Z"};
		auto const reach{radius - 10.0f * s};
		auto const mouse{ImGui::GetIO().MousePos};
		end const *pointed{nullptr};
		auto const place = [&](end const &End) { return ImVec2(center.x + End.seen.x * reach, center.y - End.seen.y * reach); };
		for (auto const &entry : ends)
		{
			auto const at{place(entry)};
			auto const dot{(entry.positive ? 8.0f : 6.0f) * s};
			if (hovered && (mouse.x - at.x) * (mouse.x - at.x) + (mouse.y - at.y) * (mouse.y - at.y) <= (dot + 2.0f * s) * (dot + 2.0f * s))
				pointed = &entry; // the nearest one under the mouse, as it's drawn over the others
		}
		for (auto const &entry : ends)
		{
			auto const at{place(entry)};
			auto const color{colors[entry.axis]};
			if (entry.positive)
			{
				list->AddLine(center, at, color, 2.0f * s);
				list->AddCircleFilled(at, 8.0f * s, color, 24);
				auto const text{ImGui::CalcTextSize(names[entry.axis])};
				list->AddText(ImVec2(at.x - text.x * 0.5f, at.y - text.y * 0.5f), IM_COL32(20, 20, 20, 255), names[entry.axis]);
			}
			else
			{
				list->AddCircleFilled(at, 6.0f * s, (color & ~IM_COL32_A_MASK) | IM_COL32(0, 0, 0, 90), 24);
				list->AddCircle(at, 6.0f * s, color, 24, 1.5f * s);
			}
			if (&entry == pointed)
				list->AddCircle(at, (entry.positive ? 9.5f : 7.5f) * s, IM_COL32(255, 255, 255, 255), 24, 1.5f * s);
		}
		if (pointed != nullptr)
		{
			ImGui::SetTooltip(STR_C("Look along %s%s; from over the scenery it's the top view"), pointed->positive ? "-" : "+", names[pointed->axis]);
			if (clicked)
				look_along_axis(pointed->axis, pointed->positive);
		}
		// the top view, under the axes
		tool_button const ortho{Global.EditorOrtho ? icon::ortho : icon::perspective,
		                        STR_C("Top view, orthographic"),
		                        "O",
		                        STR_C("The view straight down without perspective, as on a map; again for the camera as it was"),
		                        Global.EditorOrtho,
		                        [this]() { toggle_ortho(); }};
		icon_button(ortho, ImVec2(std::round(center.x - side * 0.5f), origin.y + size + 6.0f * s), 0);
	}
	ImGui::End();
}

void editor_mode::look_along_axis(int const Axis, bool const Positive)
{
	m_focus_active = false;
	if (Axis == 1)
	{
		if (Positive)
		{
			// from over the scenery: the top view
			if (false == Global.EditorOrtho)
				toggle_ortho();
			return;
		}
		if (Global.EditorOrtho)
			toggle_ortho();
		Camera.Angle.x = M_PI_2;
		Camera.Angle.z = 0.0;
		return;
	}
	if (Global.EditorOrtho)
		toggle_ortho();
	// from the side of the axis the camera's on, towards the other one; the yaw as the camera works it out of where it looks
	glm::dvec3 where{0.0};
	where[Axis] = Positive ? -1.0 : 1.0;
	Camera.Angle.y = std::atan2(-where.x, -where.z);
	Camera.Angle.x = 0.0;
	Camera.Angle.z = 0.0;
}

namespace
{
// the tools a wheel offers: those of the toolbar which do something now
std::vector<tool_button> wheel_tools(std::vector<tool_button> Buttons)
{
	std::erase_if(Buttons, [](tool_button const &Button) { return false == Button.enabled || false == static_cast<bool>(Button.action); });
	return Buttons;
}

// where a tool of the wheel stands around its middle: the first at the top, the others after it clockwise
ImVec2 wheel_place(ImVec2 const &Centre, float const Radius, int const Index, int const Count)
{
	auto const angle{2.0 * std::numbers::pi * Index / Count};
	return ImVec2(Centre.x + static_cast<float>(std::sin(angle)) * Radius, Centre.y - static_cast<float>(std::cos(angle)) * Radius);
}
} // namespace

void editor_mode::render_tool_wheel()
{
	if (false == m_toolwheel.open)
		return;
	std::vector<tool_button> all;
	work_area_tools(all);
	auto const buttons{wheel_tools(std::move(all))};
	if (buttons.empty())
	{
		m_toolwheel.open = false;
		return;
	}
	auto const s{scale()};
	auto const count{static_cast<int>(buttons.size())};
	auto const radius{std::max(110.0f, 18.0f * count) * s};
	auto const dead{22.0f * s};
	ImVec2 const centre{m_toolwheel.x, m_toolwheel.y};
	auto const &mouse{ImGui::GetIO().MousePos};
	auto const dx{mouse.x - centre.x};
	auto const dy{mouse.y - centre.y};
	// the tool in the direction of the cursor, once it's off the middle
	m_toolwheel.hovered = -1;
	if (dx * dx + dy * dy > dead * dead)
	{
		auto angle{std::atan2(static_cast<double>(dx), static_cast<double>(-dy))};
		if (angle < 0.0)
			angle += 2.0 * std::numbers::pi;
		m_toolwheel.hovered = static_cast<int>(std::lround(angle / (2.0 * std::numbers::pi / count))) % count;
	}
	auto *list{ImGui::GetForegroundDrawList(ImGui::GetMainViewport())};
	auto const accent{ImGui::GetColorU32(ImGuiCol_CheckMark)};
	list->AddCircleFilled(centre, dead, ImGui::GetColorU32(ImGuiCol_WindowBg, 0.9f));
	list->AddCircle(centre, dead, accent, 0, 2.0f * s);
	if (m_toolwheel.hovered >= 0)
		list->AddLine(centre, wheel_place(centre, radius - 18.0f * s, m_toolwheel.hovered, count), accent, 2.0f * s);
	auto const iconside{editor_icons::size()};
	auto const pad{8.0f * s};
	auto const height{iconside + 2.0f * pad};
	for (int index = 0; index < count; ++index)
	{
		auto const &button{buttons[index]};
		auto const text{ImGui::CalcTextSize(button.label)};
		ImVec2 const size{pad * 3.0f + iconside + text.x, height};
		auto const place{wheel_place(centre, radius, index, count)};
		ImVec2 const from{std::round(place.x - size.x * 0.5f), std::round(place.y - size.y * 0.5f)};
		ImVec2 const to{from.x + size.x, from.y + size.y};
		auto const hovered{index == m_toolwheel.hovered};
		list->AddRectFilled(from, to, ImGui::GetColorU32(hovered ? ImGuiCol_HeaderActive : ImGuiCol_WindowBg, hovered ? 1.0f : 0.95f), height * 0.5f);
		list->AddRect(from, to, button.chosen ? accent : ImGui::GetColorU32(ImGuiCol_Border), height * 0.5f, 0, (button.chosen ? 2.0f : 1.0f) * s);
		auto const colour{ImGui::GetColorU32(ImGuiCol_Text)};
		auto const middle{from.y + size.y * 0.5f};
		if (button.picture != icon::count)
			editor_icons::draw(list, button.picture, ImVec2(from.x + pad * 1.5f + iconside * 0.5f, middle), button.chosen && button.accent != 0 ? button.accent : colour);
		list->AddText(ImVec2(from.x + pad * 2.0f + iconside, std::round(middle - ImGui::GetFontSize() * 0.5f)), colour, button.label);
	}
}

void editor_mode::open_tool_wheel(bool const Held)
{
	// opened again while it's open: it closes
	if (m_toolwheel.open)
	{
		m_toolwheel.open = false;
		return;
	}
	auto const &mouse{ImGui::GetIO().MousePos};
	m_toolwheel.open = true;
	m_toolwheel.held = Held;
	m_toolwheel.x = mouse.x;
	m_toolwheel.y = mouse.y;
	m_toolwheel.opened = ImGui::GetTime();
	m_toolwheel.hovered = -1;
}

void editor_mode::tool_wheel_pick()
{
	std::vector<tool_button> all;
	work_area_tools(all);
	auto const buttons{wheel_tools(std::move(all))};
	auto const hovered{m_toolwheel.hovered};
	m_toolwheel.open = false;
	m_toolwheel.held = false;
	if (hovered >= 0 && hovered < static_cast<int>(buttons.size()))
		buttons[hovered].action();
}

bool editor_mode::tool_wheel_key(int const Key, int const Action, bool const AnyModifier)
{
	if (Key == GLFW_KEY_ESCAPE && Action == GLFW_PRESS && m_toolwheel.open)
	{
		m_toolwheel.open = false;
		return true;
	}
	// a key the wheel was opened with, through the shortcuts, chooses the tool it's let go over
	if (AnyModifier || ImGui::GetIO().WantTextInput || false == m_toolwheel.held || Key != m_toolwheel.key)
		return false;
	if (Action == GLFW_RELEASE)
	{
		// let go over a tool: it's chosen. a short tap leaves the wheel open for a click, a long hold let go in the middle closes it
		m_toolwheel.held = false;
		if (m_toolwheel.hovered >= 0)
			tool_wheel_pick();
		else if (ImGui::GetTime() - m_toolwheel.opened > 0.3)
			m_toolwheel.open = false;
		return true;
	}
	return Action == GLFW_REPEAT;
}

bool editor_mode::tool_wheel_click(int const Button, int const Action)
{
	if (false == m_toolwheel.open || Action != GLFW_PRESS)
		return false;
	// a click over a tool chooses it, anywhere else it closes the wheel; either way it's not a click in the view
	if (Button == GLFW_MOUSE_BUTTON_LEFT)
		tool_wheel_pick();
	else
		m_toolwheel.open = false;
	return true;
}
