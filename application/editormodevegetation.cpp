/*
This Source Code Form is subject to the
terms of the Mozilla Public License, v.
2.0. If a copy of the MPL was not
distributed with this file, You can
obtain one at
http://mozilla.org/MPL/2.0/.
*/

// The area fill with the vegetation of BDOT10k (experimental): the forests, trees, bushes and grass of the topographic database
// of GUGiK are planted inside the outline of the fill, each kind with models of its own, as dense as it's set. What's planted
// goes to a layer of its own, <scenery>_roslinnosc.scm, a plain include of models the release reads as any other, so it's
// hidden, locked or dropped as a whole; each planting is one step of the history.

#include "stdafx.h"
#include "application/editormode.h"
#include "application/editoruilayer.h"
#include "editor/editorBdot.hpp"
#include "editor/editorFormat.hpp"
#include "editor/editorSettings.hpp"
#include "model/AnimModel.h"
#include "scene/scenelayers.h"
#include "simulation/simulation.h"
#include "utilities/Logs.h"
#include "utilities/translation.h"
#include "utilities/utilities.h"
#include "world/Track.h"
#include "imgui/imgui.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>
#include <unordered_map>

// a kind of the vegetation found in the outline, and what's planted on it
struct editor_mode_vegetation_kind
{
	std::string kind; // the class of BDOT10k, e.g. OT_PTLZ_A
	std::string code; // the kind of object within it (x_kod), e.g. PTLZ01
	std::size_t found{0}; // objects of it reaching into the outline
	bool use{false};
	bool by_names{true}; // the models of the node bank whose names tell what they are, rather than a set
	model_set_ref set; // with by_names off: a set, or the list below when manual
	std::vector<std::string> custom;
	int custom_index{-1};
	float density{150.0f}; // models per hectare; along a line per 100 m
	editor_bdot::feature::shape type{editor_bdot::feature::shape::area};
};

// an object of BDOT10k in the coordinates of the scenery: x, z
struct editor_mode_vegetation_shape
{
	std::size_t kind{0}; // into the kinds
	editor_bdot::feature::shape type{editor_bdot::feature::shape::area};
	std::vector<std::vector<glm::dvec2>> parts;
	glm::dvec2 low{0.0};
	glm::dvec2 high{0.0};
};

struct editor_mode_vegetation
{
	editor_bdot::source source;
	std::array<char, 64> teryt{}; // the codes of the counties typed by hand
	std::vector<editor_mode_vegetation_kind> kinds;
	std::vector<editor_mode_vegetation_shape> shapes;
	bool taken{false}; // what the source loaded is in the kinds and the shapes
	float clearance{4.0f}; // m kept free around the tracks and the roads
	std::string status;
};

namespace
{

// the name of a class of BDOT10k
char const *class_name(std::string_view const Kind)
{
	if (Kind == "OT_PTLZ_A")
		return STR_C("Forests and trees");
	if (Kind == "OT_PTRK_A")
		return STR_C("Bushes");
	if (Kind == "OT_PTTR_A")
		return STR_C("Grass and crops");
	if (Kind == "OT_OIPR_P")
		return STR_C("Natural objects, points");
	if (Kind == "OT_OIPR_L")
		return STR_C("Natural objects, lines");
	return "";
}

// words in the names of the models which tell what's planted on a class
std::vector<std::string_view> const &names_for(std::string_view const Kind)
{
	static std::vector<std::string_view> const trees{"drzew", "tree", "sosn", "swierk", "brzoz", "dab", "dęb", "buk", "olch", "olsz", "topol", "lipa", "klon", "jesion", "modrzew", "jodl", "wierzb", "grab", "pine", "spruce", "birch", "oak", "beech"};
	static std::vector<std::string_view> const bushes{"krzew", "krzak", "bush", "shrub", "zarosl"};
	static std::vector<std::string_view> const grass{"traw", "grass", "trzcin", "zielsk"};
	if (Kind == "OT_PTRK_A")
		return bushes;
	if (Kind == "OT_PTTR_A")
		return grass;
	return trees;
}

// even-odd over all the rings, so the holes of an area are left out
bool inside_rings(std::vector<std::vector<glm::dvec2>> const &Rings, glm::dvec2 const &Point)
{
	bool inside{false};
	for (auto const &ring : Rings)
	{
		for (std::size_t index = 0, previous = ring.size() - 1; index < ring.size(); previous = index++)
		{
			auto const &a{ring[index]};
			auto const &b{ring[previous]};
			if ((a.y > Point.y) != (b.y > Point.y) && Point.x < (b.x - a.x) * (Point.y - a.y) / (b.y - a.y) + a.x)
				inside = !inside;
		}
	}
	return inside;
}

bool inside_outline(std::vector<glm::dvec3> const &Outline, glm::dvec2 const &Point)
{
	bool inside{false};
	for (std::size_t index = 0, previous = Outline.size() - 1; index < Outline.size(); previous = index++)
	{
		auto const &a{Outline[index]};
		auto const &b{Outline[previous]};
		if ((a.z > Point.y) != (b.z > Point.y) && Point.x < (b.x - a.x) * (Point.y - a.z) / (b.z - a.z) + a.x)
			inside = !inside;
	}
	return inside;
}

bool in_bounds(glm::dvec2 const &Low, glm::dvec2 const &High, glm::dvec2 const &Point)
{
	return Point.x >= Low.x && Point.x <= High.x && Point.y >= Low.y && Point.y <= High.y;
}

// points kept apart, on a grid of cells as large as the distance
class spacing_grid
{
  public:
	explicit spacing_grid(double const Distance) : m_distance{Distance} {}
	// true if the point is farther than the distance from the points in the grid
	bool free(glm::dvec2 const &Point) const
	{
		if (m_distance <= 0.0)
			return true;
		auto const cell{cell_of(Point)};
		for (std::int64_t dz = -1; dz <= 1; ++dz)
		{
			for (std::int64_t dx = -1; dx <= 1; ++dx)
			{
				if (false == free_in(key(cell.first + dx, cell.second + dz), Point))
					return false;
			}
		}
		return true;
	}
	void add(glm::dvec2 const &Point)
	{
		if (m_distance <= 0.0)
			return;
		auto const cell{cell_of(Point)};
		m_cells[key(cell.first, cell.second)].push_back(Point);
	}

  private:
	std::pair<std::int64_t, std::int64_t> cell_of(glm::dvec2 const &Point) const
	{
		return {static_cast<std::int64_t>(std::floor(Point.x / m_distance)), static_cast<std::int64_t>(std::floor(Point.y / m_distance))};
	}
	static std::int64_t key(std::int64_t const X, std::int64_t const Z)
	{
		return (X << 32) ^ (Z & 0xffffffff);
	}
	bool free_in(std::int64_t const Key, glm::dvec2 const &Point) const
	{
		auto const found{m_cells.find(Key)};
		return found == m_cells.end() || std::ranges::none_of(found->second, [this, &Point](glm::dvec2 const &Other) { return glm::distance(Other, Point) < m_distance; });
	}
	double m_distance;
	std::unordered_map<std::int64_t, std::vector<glm::dvec2>> m_cells;
};

// a point of a path of a track: its ends, and the control points the vectors point at
glm::dvec3 path_point(segment_data const &Path, double const T)
{
	auto const &start{Path.points[segment_data::point::start]};
	auto const &end{Path.points[segment_data::point::end]};
	auto const first{start + Path.points[segment_data::point::control1]};
	auto const second{end + Path.points[segment_data::point::control2]};
	auto const u{1.0 - T};
	return u * u * u * start + 3.0 * u * u * T * first + 3.0 * u * T * T * second + T * T * T * end;
}

// the tracks and roads in the bounds, as points every 2 m along their paths, in a grid which tells what's within the clearance
spacing_grid track_grid(glm::dvec2 const &Low, glm::dvec2 const &High, double const Clearance)
{
	spacing_grid grid{Clearance};
	if (Clearance <= 0.0)
		return grid;
	auto const add_path = [&grid](segment_data const &Path) {
		auto const length{glm::distance(Path.points[segment_data::point::start], Path.points[segment_data::point::end])};
		auto const steps{std::clamp(static_cast<int>(std::ceil(length / 2.0)), 2, 2000)};
		for (int step = 0; step <= steps; ++step)
		{
			auto const point{path_point(Path, static_cast<double>(step) / steps)};
			grid.add({point.x, point.z});
		}
	};
	for (auto const *track : simulation::Paths.sequence())
	{
		if (track == nullptr || track->m_editorremoved)
			continue;
		auto const where{track->location()};
		auto const reach{static_cast<double>(track->radius()) + Clearance};
		if (where.x + reach < Low.x || where.x - reach > High.x || where.z + reach < Low.y || where.z - reach > High.y)
			continue;
		for (auto const &path : track->m_paths)
		{
			if (path.pieces.empty())
				add_path(path);
			for (auto const &piece : path.pieces)
				add_path(piece);
		}
	}
	return grid;
}

// the points to plant on a kind: random ones as dense as set inside its areas, every so many metres along its lines, its points
struct planting_area
{
	std::vector<glm::dvec3> const *outline{nullptr};
	glm::dvec2 low{0.0};
	glm::dvec2 high{0.0};
};

void area_points(planting_area const &Area, std::vector<editor_mode_vegetation_shape const *> const &Shapes, float const Density, std::vector<glm::dvec2> &Out)
{
	std::size_t constexpr most_samples{400000};
	auto const hectares{(Area.high.x - Area.low.x) * (Area.high.y - Area.low.y) / 10000.0};
	auto const samples{static_cast<std::size_t>(std::min<double>(most_samples, std::max(0.0, hectares * Density)))};
	for (std::size_t sample = 0; sample < samples; ++sample)
	{
		glm::dvec2 const point{LocalRandom(Area.low.x, Area.high.x), LocalRandom(Area.low.y, Area.high.y)};
		if (false == inside_outline(*Area.outline, point))
			continue;
		if (std::ranges::any_of(Shapes, [&point](editor_mode_vegetation_shape const *Shape) { return in_bounds(Shape->low, Shape->high, point) && inside_rings(Shape->parts, point); }))
			Out.push_back(point);
	}
}

void line_points(planting_area const &Area, std::vector<editor_mode_vegetation_shape const *> const &Shapes, float const Density, std::vector<glm::dvec2> &Out)
{
	auto const step{100.0 / std::max(0.1f, Density)};
	for (auto const *shape : Shapes)
	{
		for (auto const &part : shape->parts)
		{
			// the distance walked past the last point planted, carried over the corners
			double walked{step * 0.5};
			for (std::size_t index = 1; index < part.size(); ++index)
			{
				auto const length{glm::distance(part[index - 1], part[index])};
				for (; walked <= length; walked += step)
				{
					auto const point{glm::mix(part[index - 1], part[index], length > 0.0 ? walked / length : 0.0)};
					if (inside_outline(*Area.outline, point))
						Out.push_back(point);
				}
				walked -= length;
			}
		}
	}
}

void single_points(planting_area const &Area, std::vector<editor_mode_vegetation_shape const *> const &Shapes, std::vector<glm::dvec2> &Out)
{
	for (auto const *shape : Shapes)
	{
		for (auto const &part : shape->parts)
		{
			if (false == part.empty() && inside_outline(*Area.outline, part.front()))
				Out.push_back(part.front());
		}
	}
}

// the kind of the feature among the kinds, added where it's not there yet: as it was set before, else with the forests planted
std::size_t kind_of(std::vector<editor_mode_vegetation_kind> &Kinds, std::vector<editor_mode_vegetation_kind> const &Before, editor_bdot::feature const &Feature)
{
	auto const same = [&Feature](editor_mode_vegetation_kind const &Kind) { return Kind.kind == Feature.kind && Kind.code == Feature.code; };
	if (auto const existing{std::ranges::find_if(Kinds, same)}; existing != Kinds.end())
		return static_cast<std::size_t>(std::distance(Kinds.begin(), existing));
	editor_mode_vegetation_kind made;
	if (auto const previous{std::ranges::find_if(Before, same)}; previous != Before.end())
		made = *previous;
	else
	{
		made.kind = Feature.kind;
		made.code = Feature.code;
		made.use = Feature.kind == "OT_PTLZ_A";
		made.type = Feature.type;
		made.density = Feature.type == editor_bdot::feature::shape::area ? 150.0f : 10.0f;
	}
	made.found = 0;
	Kinds.push_back(std::move(made));
	return Kinds.size() - 1;
}

// the feature in the coordinates of the scenery: x = E0 - easting, z = northing - N0
editor_mode_vegetation_shape scenery_shape(editor_bdot::feature const &Feature, editor_orthophoto::config const &Config)
{
	editor_mode_vegetation_shape shape;
	shape.type = Feature.type;
	shape.low = glm::dvec2{Config.east - Feature.high.x, Feature.low.y - Config.north};
	shape.high = glm::dvec2{Config.east - Feature.low.x, Feature.high.y - Config.north};
	for (auto const &part : Feature.parts)
	{
		auto &scenery{shape.parts.emplace_back()};
		scenery.reserve(part.size());
		for (auto const &point : part)
			scenery.emplace_back(Config.east - point.x, point.y - Config.north);
	}
	return shape;
}

// what the source loaded, in the coordinates of the scenery, and the kinds of it which reach into the outline
void take_loaded(editor_mode_vegetation &State, std::vector<glm::dvec3> const &Outline, editor_orthophoto::config const &Config)
{
	State.taken = true;
	State.shapes.clear();
	std::vector<editor_mode_vegetation_kind> kinds;
	glm::dvec2 low{std::numeric_limits<double>::max()};
	glm::dvec2 high{-std::numeric_limits<double>::max()};
	for (auto const &point : Outline)
	{
		low = glm::min(low, glm::dvec2{point.x, point.z});
		high = glm::max(high, glm::dvec2{point.x, point.z});
	}
	for (auto const &feature : State.source.features())
	{
		auto shape{scenery_shape(feature, Config)};
		if (shape.high.x < low.x || shape.low.x > high.x || shape.high.y < low.y || shape.low.y > high.y)
			continue;
		shape.kind = kind_of(kinds, State.kinds, feature);
		++kinds[shape.kind].found;
		State.shapes.push_back(std::move(shape));
	}
	State.kinds = std::move(kinds);
	State.status.clear();
}

// how densely a kind is planted: per hectare in an area, per 100 m along a line; a point takes a model
void render_density(editor_mode_vegetation_kind &Kind)
{
	if (Kind.type == editor_bdot::feature::shape::point)
		return;
	ImGui::SetNextItemWidth(120.0f);
	ImGui::InputFloat(Kind.type == editor_bdot::feature::shape::line ? STR_C("Per 100 m") : STR_C("Density (objects/ha)"), &Kind.density, 10.0f, 100.0f, "%.1f");
	Kind.density = std::max(0.0f, Kind.density);
}

// whether a kind is planted, with what and how densely
void render_kind(editor_mode_vegetation_kind &Kind, nodebank_panel &Bank)
{
	auto const label{format("%s %s (%zu)", class_name(Kind.kind), Kind.code.c_str(), Kind.found)};
	ImGui::Checkbox(label.c_str(), &Kind.use);
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip(STR_C("%s, objects of the kind %s of BDOT10k reaching into the outline"), Kind.kind.c_str(), Kind.code.c_str());
	if (false == Kind.use)
		return;
	ImGui::Indent();
	ImGui::Checkbox(STR_C("Models found by their names"), &Kind.by_names);
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("%s", STR_C("The models of the node bank whose files are named after trees, bushes or grass, as the kind is; else a set of your own"));
	if (Kind.by_names)
		ImGui::TextDisabled(STR_C("%zu models of the node bank"), Bank.matching(names_for(Kind.kind)).size());
	else
	{
		Bank.set_combo(STR_C("Model set"), Kind.set, STR_C("Custom list"));
		if (Kind.set.kind == model_set_ref::source::manual)
			Bank.manual_list("vegetation", Kind.custom, Kind.custom_index);
	}
	render_density(Kind);
	ImGui::Unindent();
}

void render_kinds(std::vector<editor_mode_vegetation_kind> &Kinds, nodebank_panel &Bank)
{
	for (std::size_t index = 0; index < Kinds.size(); ++index)
	{
		ImGui::PushID(static_cast<int>(index));
		render_kind(Kinds[index], Bank);
		ImGui::PopID();
	}
}

// the models planted on a kind
std::vector<std::string const *> package_of(editor_mode_vegetation_kind const &Kind, nodebank_panel &Bank)
{
	if (Kind.by_names)
		return Bank.matching(names_for(Kind.kind));
	std::vector<std::string const *> package;
	if (Kind.set.kind != model_set_ref::source::manual)
		package = Bank.set_entries(Kind.set);
	else
		for (auto const &entry : Kind.custom)
			package.push_back(&entry);
	std::erase_if(package, [](std::string const *Template) { return Template == nullptr || Template->empty(); });
	return package;
}

// the vegetation of the bounds of the outline in PUWG 1992 (easting = E0 - x, northing = N0 + z), of the counties typed or of
// those of its corners and its middle
void load_outline(editor_mode_vegetation &State, std::vector<glm::dvec3> const &Outline, editor_orthophoto::config const &Config)
{
	glm::dvec2 low{std::numeric_limits<double>::max()};
	glm::dvec2 high{-std::numeric_limits<double>::max()};
	for (auto const &point : Outline)
	{
		glm::dvec2 const puwg{Config.east - point.x, Config.north + point.z};
		low = glm::min(low, puwg);
		high = glm::max(high, puwg);
	}
	std::vector<glm::dvec2> const places{low, high, {low.x, high.y}, {high.x, low.y}, (low + high) * 0.5};
	State.taken = false;
	State.source.load(places, editor_bdot::source::read_teryts(std::string{State.teryt.data()}), low - glm::dvec2{50.0}, high + glm::dvec2{50.0});
}

void render_status(editor_bdot::source const &Source)
{
	using enum editor_bdot::source::state;
	switch (Source.status())
	{
	case idle:
	case ready:
		break;
	case locating:
		ImGui::TextDisabled("%s", STR_C("Finding the county of the place..."));
		break;
	case failed:
		ImGui::PushTextWrapPos(0.0f);
		ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), "%s", Source.message().c_str());
		ImGui::PopTextWrapPos();
		break;
	default:
		ImGui::TextDisabled("%s", Source.message().c_str());
		break;
	}
}

} // namespace

void editor_mode::render_vegetation_fill()
{
	if (m_vegetation == nullptr)
		m_vegetation = std::make_shared<editor_mode_vegetation>();
	auto &state{*m_vegetation};
	auto const &config{m_orthophoto.settings()};
	ImGui::PushTextWrapPos(0.0f);
	ImGui::TextDisabled("%s", STR_C("Forests, trees, bushes and grass of BDOT10k, the topographic database of GUGiK, planted inside the outline"));
	if (config.north == 0.0 && config.east == 0.0)
	{
		ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.35f, 1.0f), "%s", STR_C("The scenery isn't placed on the map yet: set its place in the orthophoto settings first"));
		ImGui::PopTextWrapPos();
		return;
	}
	ImGui::PopTextWrapPos();

	// the counties, found by the place or given by hand, and the loading of their data
	ImGui::SetNextItemWidth(140.0f);
	ImGui::InputTextWithHint("##teryt", STR_C("found by the place"), state.teryt.data(), state.teryt.size());
	ImGui::SameLine();
	ImGui::TextUnformatted(STR_C("County (TERYT)"));
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("%s", STR_C("The four digits of the code of the county; empty: found through the ULDK service of GUGiK. Several: separated by commas"));
	auto const busy{state.source.status() == editor_bdot::source::state::locating || state.source.status() == editor_bdot::source::state::downloading || state.source.status() == editor_bdot::source::state::reading};
	ImGui::BeginDisabled(busy || m_fill_points.size() < 3);
	if (ImGui::Button(STR_C("Load the vegetation of the outline")))
		load_outline(state, m_fill_points, config);
	ImGui::EndDisabled();
	if (m_fill_points.size() < 3 && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
		ImGui::SetTooltip("%s", STR_C("Draw the outline first: LMB on the ground"));

	render_status(state.source);
	if (state.source.status() != editor_bdot::source::state::ready)
		return;

	if (false == state.taken)
		take_loaded(state, m_fill_points, config);

	auto const counties{state.source.counties()};
	std::string names;
	for (auto const &county : counties)
		names += (names.empty() ? "" : ", ") + county.teryt + (county.name.empty() ? std::string{} : " " + county.name);
	ImGui::TextDisabled(STR_C("County: %s"), names.c_str());
	if (state.kinds.empty())
	{
		ImGui::TextUnformatted(STR_C("BDOT10k has no vegetation in this outline"));
		return;
	}

	render_kinds(state.kinds, ui()->nodebank());

	ImGui::Separator();
	ImGui::SetNextItemWidth(120.0f);
	ImGui::InputFloat(STR_C("Min. spacing (m)"), &m_fill_min_spacing, 0.5f, 2.0f, "%.1f");
	m_fill_min_spacing = std::max(0.0f, m_fill_min_spacing);
	ImGui::SetNextItemWidth(120.0f);
	ImGui::InputFloat(STR_C("Away from tracks and roads (m)"), &state.clearance, 0.5f, 2.0f, "%.1f");
	state.clearance = std::max(0.0f, state.clearance);
	ui()->render_rotation_controls();
	ImGui::Checkbox(STR_C("Large models count as ground (terrain tiles)"), &m_fill_models_as_ground);

	if (ImGui::Button(STR_C("Plant the vegetation")))
		run_vegetation_fill();
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("%s", STR_C("Into a layer of its own, <scenery>_roslinnosc.scm; Ctrl+Z takes the planting back as a whole"));
	ImGui::SameLine();
	if (ImGui::Button(STR_C("Select the planted vegetation")))
		select_vegetation();
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("%s", STR_C("Selects the models of the layer of the vegetation inside the outline: Del deletes them"));
	if (false == state.status.empty())
	{
		ImGui::PushTextWrapPos(0.0f);
		ImGui::TextUnformatted(state.status.c_str());
		ImGui::PopTextWrapPos();
	}
}

void editor_mode::run_vegetation_fill()
{
	// limits keeping a single click from freezing the editor for too long
	std::size_t constexpr max_objects{20000};
	auto &state{*m_vegetation};
	if (m_fill_points.size() < 3)
	{
		state.status = STR("Outline needs at least 3 points");
		return;
	}
	planting_area area;
	area.outline = &m_fill_points;
	area.low = glm::dvec2{std::numeric_limits<double>::max()};
	area.high = glm::dvec2{-std::numeric_limits<double>::max()};
	for (auto const &point : m_fill_points)
	{
		area.low = glm::min(area.low, glm::dvec2{point.x, point.z});
		area.high = glm::max(area.high, glm::dvec2{point.x, point.z});
	}

	// the points of each kind planted, with a template of its models for each; apart from each other and from the tracks
	auto const tracks{track_grid(area.low, area.high, state.clearance)};
	spacing_grid spaced{m_fill_min_spacing};
	std::vector<glm::dvec2> points;
	std::vector<std::string const *> templates;
	std::string missing;
	for (std::size_t index = 0; index < state.kinds.size(); ++index)
	{
		auto const &kind{state.kinds[index]};
		if (false == kind.use)
			continue;
		auto const package{package_of(kind, ui()->nodebank())};
		if (package.empty())
		{
			missing += (missing.empty() ? "" : ", ") + format("%s %s", class_name(kind.kind), kind.code.c_str());
			continue;
		}
		std::vector<editor_mode_vegetation_shape const *> shapes;
		for (auto const &shape : state.shapes)
			if (shape.kind == index)
				shapes.push_back(&shape);
		std::vector<glm::dvec2> candidates;
		if (kind.type == editor_bdot::feature::shape::area)
			area_points(area, shapes, kind.density, candidates);
		else if (kind.type == editor_bdot::feature::shape::line)
			line_points(area, shapes, kind.density, candidates);
		else
			single_points(area, shapes, candidates);
		for (auto const &point : candidates)
		{
			if (points.size() >= max_objects || false == tracks.free(point) || false == spaced.free(point))
				continue;
			spaced.add(point);
			points.push_back(point);
			templates.push_back(package[package.size() > 1 ? std::min(package.size() - 1, static_cast<std::size_t>(LocalRandom(0.0, static_cast<double>(package.size())))) : 0]);
		}
	}
	if (points.empty())
	{
		state.status = missing.empty() ? STR("Nothing to plant: no kind of the vegetation is ticked, or the outline has none of it") : format(STR_C("Nothing planted: no models for %s"), missing.c_str());
		return;
	}

	// a layer of its own, which takes the whole planting
	auto const layer{output_layer("roslinnosc")};
	std::size_t unsupported{0};
	auto const created{plant_on_ground(points, templates, layer, unsupported)};
	record_added(created);
	state.status = format(STR_C("Planted %zu models; Ctrl+Z takes them back"), created.size());
	if (points.size() >= max_objects)
		state.status += format(STR_C(" (at most %zu at once)"), max_objects);
	if (unsupported > 0)
		state.status += format(STR_C(", without ground under them (height from the outline): %zu"), unsupported);
	if (false == missing.empty())
		state.status += format(STR_C("; no models for %s"), missing.c_str());
	WriteLog("Editor: vegetation of BDOT10k - " + state.status, logtype::generic);
}

void editor_mode::select_vegetation()
{
	auto &state{*m_vegetation};
	// the layers made for the vegetation: <scenery>_roslinnosc.scm, a second one numbered
	std::vector<scene::layer_handle> layers;
	for (std::size_t index = 1; index <= scene::Layers.size(); ++index)
	{
		auto const &layer{scene::Layers.layer(static_cast<scene::layer_handle>(index))};
		auto const name{ToLower(layer.name)};
		if (false == layer.dead && false == layer.removed && name.find("_roslinnosc") != std::string::npos && name.ends_with(".scm"))
			layers.push_back(static_cast<scene::layer_handle>(index));
	}
	std::size_t selected{0};
	for (auto *model : simulation::Instances.sequence())
	{
		if (model == nullptr || std::ranges::find(layers, model->layer()) == layers.end() || false == scene::Layers.editable(model))
			continue;
		if (m_fill_points.size() >= 3 && false == inside_outline(m_fill_points, {model->location().x, model->location().z}))
			continue;
		select_node(model, true);
		++selected;
	}
	ui()->set_node(m_node);
	state.status = format(STR_C("%zu models of the vegetation selected; Del deletes them"), selected);
}
