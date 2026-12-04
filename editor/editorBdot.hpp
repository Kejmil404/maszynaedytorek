/*
This Source Code Form is subject to the
terms of the Mozilla Public License, v.
2.0. If a copy of the MPL was not
distributed with this file, You can
obtain one at
http://mozilla.org/MPL/2.0/.
*/

#pragma once

#include <glm/glm.hpp>

#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// Editor aid: the vegetation of BDOT10k, the topographic database of GUGiK, for the area fill.
//
// The data of a county (powiat) is downloaded once from opendata.geoportal.gov.pl as the ZIP of its shapefiles, and the
// classes of the vegetation are taken out of it into the disk cache, next to the orthophoto. The county of a place is found
// through the ULDK service of GUGiK, or given by its TERYT code. Coordinates are those of PUWG 1992 (EPSG:2180): easting,
// northing, as the shapefiles have them.
namespace editor_bdot
{

// an object of a class of BDOT10k: an area (its rings), a line or a point
struct feature
{
	std::string kind; // the class, e.g. OT_PTLZ_A
	std::string code; // the kind of object within it (x_kod), e.g. PTLZ01; empty where the data has none
	enum class shape
	{
		point,
		line,
		area
	};
	shape type{shape::area};
	std::vector<std::vector<glm::dvec2>> parts; // rings of an area, parts of a line, a single point
	glm::dvec2 low{0.0};
	glm::dvec2 high{0.0};
};

// the classes taken out of the data of a county: the areas of forests and trees, bushes and grass, and the single trees and
// rows of trees of the natural objects, where the county has them
std::vector<std::string> const &classes();

struct county
{
	std::string teryt; // four digits
	std::string name;
};

class source
{
  public:
	enum class state
	{
		idle,
		locating,
		downloading,
		reading,
		ready,
		failed
	};

	source() = default;
	~source();
	source(source const &) = delete;
	source &operator=(source const &) = delete;

	// starts loading in the background the vegetation inside the bounds (easting, northing) of the counties given by their codes,
	// or, with none given, of the counties the points lie in
	void load(std::vector<glm::dvec2> const &Points, std::vector<std::string> const &Teryts, glm::dvec2 const &Low, glm::dvec2 const &High);
	void cancel();
	state status() const { return m_state.load(); }
	std::string message() const;
	// once ready: what was found, and in which counties
	std::vector<feature> features() const;
	std::vector<county> counties() const;
	// the codes of the counties as typed by hand: four digits each, separated by anything else
	static std::vector<std::string> read_teryts(std::string const &Text);

  private:
	void work(std::stop_token const &Stop, std::vector<glm::dvec2> Points, std::vector<std::string> Teryts, glm::dvec2 Low, glm::dvec2 High);
	void report(state State, std::string Message);

	std::atomic<state> m_state{state::idle};
	mutable std::mutex m_mutex;
	std::string m_message;
	std::vector<feature> m_features;
	std::vector<county> m_counties;
	std::jthread m_worker;
};

} // namespace editor_bdot
