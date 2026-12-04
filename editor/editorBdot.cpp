/*
This Source Code Form is subject to the
terms of the Mozilla Public License, v.
2.0. If a copy of the MPL was not
distributed with this file, You can
obtain one at
http://mozilla.org/MPL/2.0/.
*/

#include "stdafx.h"
#include "editor/editorBdot.hpp"

#include "editor/editorHttp.hpp"
#include "stb/stb_image.h"
#include "utilities/Logs.h"
#include "utilities/translation.h"
#include "utilities/utilities.h"

#include <algorithm>
#include <bit>
#include <cctype>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <iterator>
#include <fstream>
#include <memory>
#include <sstream>
#include <string_view>

namespace editor_bdot
{

namespace
{

namespace fs = std::filesystem;

// the shapefiles of a county, by the format of the data of BDOT10k in the schema of 2021
std::string const download_root{"https://opendata.geoportal.gov.pl/bdot10k/schemat2021/SHP/"};
std::string const county_service{"https://uldk.gugik.gov.pl/?request=GetCountyByXY&result=teryt,county&xy="};
// the classes the cache of a county was made of: a cache made of other ones is made again
std::string const cache_mark{"classes 1"};

std::uint16_t le16(std::uint8_t const *Bytes)
{
	return static_cast<std::uint16_t>(Bytes[0] | (Bytes[1] << 8));
}

std::uint32_t le32(std::uint8_t const *Bytes)
{
	return static_cast<std::uint32_t>(Bytes[0]) | (static_cast<std::uint32_t>(Bytes[1]) << 8) | (static_cast<std::uint32_t>(Bytes[2]) << 16) | (static_cast<std::uint32_t>(Bytes[3]) << 24);
}

std::uint32_t be32(std::uint8_t const *Bytes)
{
	return (static_cast<std::uint32_t>(Bytes[0]) << 24) | (static_cast<std::uint32_t>(Bytes[1]) << 16) | (static_cast<std::uint32_t>(Bytes[2]) << 8) | static_cast<std::uint32_t>(Bytes[3]);
}

double le_double(std::uint8_t const *Bytes)
{
	std::uint64_t value{0};
	for (int index = 7; index >= 0; --index)
		value = (value << 8) | Bytes[index];
	return std::bit_cast<double>(value);
}

std::string lower(std::string Text)
{
	std::ranges::transform(Text, Text.begin(), [](unsigned char const Letter) { return static_cast<char>(std::tolower(Letter)); });
	return Text;
}

bool digits(std::string_view const Text)
{
	return false == Text.empty() && std::ranges::all_of(Text, [](unsigned char const Letter) { return std::isdigit(Letter) != 0; });
}

fs::path county_directory(std::string const &Teryt)
{
	auto root{user_cache_path("geoportal")};
	if (root.empty())
		root = fs::path{".cache"} / "geoportal";
	return root / "bdot10k" / Teryt;
}

bool read_file(fs::path const &Path, std::vector<std::uint8_t> &Out)
{
	std::ifstream input{Path, std::ios::binary};
	if (false == input.is_open())
		return false;
	Out.assign(std::istreambuf_iterator<char>{input}, std::istreambuf_iterator<char>{});
	return true;
}

bool write_file(fs::path const &Path, std::vector<std::uint8_t> const &Data)
{
	std::ofstream output{Path, std::ios::binary | std::ios::trunc};
	output.write(reinterpret_cast<char const *>(Data.data()), static_cast<std::streamsize>(Data.size()));
	return output.good();
}

// an entry of the central directory of a ZIP
struct zip_entry
{
	std::string name;
	std::uint16_t method{0};
	std::uint32_t compressed{0};
	std::uint32_t size{0};
	std::uint32_t offset{0};
};

// where the end of the central directory starts, its comment at most 64 KiB long; npos where there's none
std::size_t zip_end(std::vector<std::uint8_t> const &Zip)
{
	std::size_t constexpr length{22};
	if (Zip.size() < length)
		return std::string::npos;
	auto const earliest{Zip.size() > length + 65535 ? Zip.size() - length - 65535 : 0};
	for (auto at{Zip.size() - length + 1}; at-- > earliest;)
	{
		if (le32(&Zip[at]) == 0x06054b50)
			return at;
	}
	return std::string::npos;
}

bool zip_entries(std::vector<std::uint8_t> const &Zip, std::vector<zip_entry> &Out, std::string &Error)
{
	auto const end{zip_end(Zip)};
	if (end == std::string::npos)
	{
		Error = "not a ZIP archive";
		return false;
	}
	auto const count{le16(&Zip[end + 10])};
	auto const directory{le32(&Zip[end + 16])};
	if (count == 0xffff || directory == 0xffffffff)
	{
		Error = "a ZIP64 archive";
		return false;
	}
	std::size_t at{directory};
	for (std::uint16_t index = 0; index < count; ++index)
	{
		if (at + 46 > Zip.size() || le32(&Zip[at]) != 0x02014b50)
		{
			Error = "a broken ZIP directory";
			return false;
		}
		zip_entry entry;
		entry.method = le16(&Zip[at + 10]);
		entry.compressed = le32(&Zip[at + 20]);
		entry.size = le32(&Zip[at + 24]);
		auto const name{le16(&Zip[at + 28])};
		auto const extra{le16(&Zip[at + 30])};
		auto const comment{le16(&Zip[at + 32])};
		entry.offset = le32(&Zip[at + 42]);
		if (at + 46 + name > Zip.size())
		{
			Error = "a broken ZIP directory";
			return false;
		}
		entry.name.assign(reinterpret_cast<char const *>(&Zip[at + 46]), name);
		Out.push_back(std::move(entry));
		at += 46u + name + extra + comment;
	}
	return true;
}

bool zip_read(std::vector<std::uint8_t> const &Zip, zip_entry const &Entry, std::vector<std::uint8_t> &Out, std::string &Error)
{
	std::size_t const local{Entry.offset};
	if (local + 30 > Zip.size() || le32(&Zip[local]) != 0x04034b50)
	{
		Error = "a broken ZIP entry";
		return false;
	}
	auto const data{local + 30u + le16(&Zip[local + 26]) + le16(&Zip[local + 28])};
	if (data + Entry.compressed > Zip.size() || Entry.compressed > INT_MAX || Entry.size > INT_MAX)
	{
		Error = "a broken ZIP entry";
		return false;
	}
	if (Entry.method == 0)
	{
		Out.assign(Zip.begin() + static_cast<std::ptrdiff_t>(data), Zip.begin() + static_cast<std::ptrdiff_t>(data + Entry.compressed));
		return true;
	}
	if (Entry.method != 8)
	{
		Error = "a ZIP entry packed in an unknown way";
		return false;
	}
	// a raw deflate stream: the inflater of stb_image, without the header of zlib
	int length{0};
	std::unique_ptr<char, decltype(&std::free)> const unpacked{
	    stbi_zlib_decode_malloc_guesssize_headerflag(reinterpret_cast<char const *>(&Zip[data]), static_cast<int>(Entry.compressed), std::max(1, static_cast<int>(Entry.size)), &length, 0), &std::free};
	if (unpacked == nullptr)
	{
		Error = "a ZIP entry which doesn't unpack";
		return false;
	}
	Out.assign(unpacked.get(), unpacked.get() + length);
	return true;
}

// the shape of a record of a shapefile, by its type; false for one which isn't drawn (null, multipatch)
bool shape_of(std::int32_t const Type, feature::shape &Shape)
{
	if (Type == 31)
		return false; // a multipatch
	switch (Type % 10)
	{
	case 1:
	case 8:
		Shape = feature::shape::point;
		return true;
	case 3:
		Shape = feature::shape::line;
		return true;
	case 5:
		Shape = feature::shape::area;
		return true;
	default:
		return false;
	}
}

// the parts of a polyline or polygon record: its content after the type
void read_parts(std::uint8_t const *Content, std::size_t const Length, feature &Out)
{
	// the bounds, the counts of the parts and of the points, where each part starts, the points
	if (Length < 40)
		return;
	auto const parts{static_cast<std::int32_t>(le32(Content + 32))};
	auto const points{static_cast<std::int32_t>(le32(Content + 36))};
	if (parts <= 0 || points <= 0 || 40u + 4u * parts + 16u * points > Length)
		return;
	for (std::int32_t part = 0; part < parts; ++part)
	{
		auto const first{static_cast<std::int32_t>(le32(Content + 40 + 4 * part))};
		auto const last{part + 1 < parts ? static_cast<std::int32_t>(le32(Content + 40 + 4 * (part + 1))) : points};
		if (first < 0 || last > points || first >= last)
			continue;
		auto &ring{Out.parts.emplace_back()};
		auto const *coordinates{Content + 40 + 4 * parts};
		for (auto point{first}; point < last; ++point)
			ring.emplace_back(le_double(coordinates + 16 * point), le_double(coordinates + 16 * point + 8));
	}
}

// the points of a multipoint record: its content after the type
void read_points(std::uint8_t const *Content, std::size_t const Length, feature &Out)
{
	if (Length < 36)
		return;
	auto const points{static_cast<std::int32_t>(le32(Content + 32))};
	if (points <= 0 || 36u + 16u * points > Length)
		return;
	for (std::int32_t point = 0; point < points; ++point)
		Out.parts.push_back({glm::dvec2{le_double(Content + 36 + 16 * point), le_double(Content + 36 + 16 * point + 8)}});
}

// a record of a shapefile; one which can't be read stays empty, so the records still go along with those of the table
feature read_record(std::uint8_t const *Content, std::size_t const Length)
{
	feature result;
	if (Length < 4)
		return result;
	auto const type{static_cast<std::int32_t>(le32(Content))};
	if (false == shape_of(type, result.type))
		return result;
	if (type % 10 == 1 && Length >= 20)
		result.parts.push_back({glm::dvec2{le_double(Content + 4), le_double(Content + 12)}});
	else if (type % 10 == 8)
		read_points(Content + 4, Length - 4, result);
	else
		read_parts(Content + 4, Length - 4, result);
	return result;
}

std::vector<feature> read_shapes(std::vector<std::uint8_t> const &Shp)
{
	std::vector<feature> result;
	if (Shp.size() < 100 || be32(Shp.data()) != 9994)
		return result;
	std::size_t at{100};
	while (at + 8 <= Shp.size())
	{
		std::size_t const length{2u * be32(&Shp[at + 4])};
		at += 8;
		if (at + length > Shp.size())
			break;
		result.push_back(read_record(&Shp[at], length));
		at += length;
	}
	return result;
}

// the field of the kind of object (x_kod) of each record of a dBASE table; empty where it has none
std::vector<std::string> read_codes(std::vector<std::uint8_t> const &Dbf)
{
	std::vector<std::string> result;
	if (Dbf.size() < 32)
		return result;
	auto const records{le32(&Dbf[4])};
	std::size_t const header{le16(&Dbf[8])};
	std::size_t const length{le16(&Dbf[10])};
	std::size_t offset{1}; // past the mark of a deleted record
	std::size_t field{0};
	std::size_t found{std::string::npos};
	for (std::size_t at = 32; at + 32 <= header && at < Dbf.size() && Dbf[at] != 0x0d; at += 32)
	{
		std::string name(reinterpret_cast<char const *>(&Dbf[at]), 11);
		name.resize(std::strlen(name.c_str()));
		if (lower(name) == "x_kod")
		{
			found = offset;
			field = Dbf[at + 16];
		}
		offset += Dbf[at + 16];
	}
	if (found == std::string::npos)
		return std::vector<std::string>(records);
	for (std::uint32_t record = 0; record < records; ++record)
	{
		auto const at{header + record * length + found};
		if (at + field > Dbf.size())
			break;
		std::string value(reinterpret_cast<char const *>(&Dbf[at]), field);
		value.erase(value.find_last_not_of(" \0", std::string::npos, 2) + 1);
		value.erase(0, value.find_first_not_of(' '));
		result.push_back(std::move(value));
	}
	return result;
}

bool overlaps(feature const &Feature, glm::dvec2 const &Low, glm::dvec2 const &High)
{
	return Feature.low.x <= High.x && Feature.high.x >= Low.x && Feature.low.y <= High.y && Feature.high.y >= Low.y;
}

void bound(feature &Feature)
{
	Feature.low = glm::dvec2{std::numeric_limits<double>::max()};
	Feature.high = glm::dvec2{-std::numeric_limits<double>::max()};
	for (auto const &part : Feature.parts)
	{
		for (auto const &point : part)
		{
			Feature.low = glm::min(Feature.low, point);
			Feature.high = glm::max(Feature.high, point);
		}
	}
}

// the features of the classes in the cache of a county
std::vector<feature> read_county_data(fs::path const &Directory)
{
	std::vector<feature> result;
	for (auto const &name : classes())
	{
		std::vector<std::uint8_t> shp;
		std::vector<std::uint8_t> dbf;
		if (false == read_file(Directory / (name + ".shp"), shp))
			continue;
		read_file(Directory / (name + ".dbf"), dbf);
		auto shapes{read_shapes(shp)};
		auto const codes{read_codes(dbf)};
		for (std::size_t index = 0; index < shapes.size(); ++index)
		{
			auto &shape{shapes[index]};
			if (shape.parts.empty())
				continue;
			bound(shape);
			shape.kind = name;
			if (index < codes.size())
				shape.code = codes[index];
			result.push_back(std::move(shape));
		}
	}
	return result;
}

std::vector<feature> take_overlapping(std::vector<feature> const &All, glm::dvec2 const &Low, glm::dvec2 const &High)
{
	std::vector<feature> result;
	std::ranges::copy_if(All, std::back_inserter(result), [&Low, &High](feature const &Feature) { return overlaps(Feature, Low, High); });
	return result;
}

void swap_axes(feature &Feature)
{
	for (auto &part : Feature.parts)
		for (auto &point : part)
			point = glm::dvec2{point.y, point.x};
	bound(Feature);
}

// the entry of the archive which holds the file of the class, by the end of its name
zip_entry const *entry_of(std::vector<zip_entry> const &Entries, std::string const &Class, std::string const &Extension)
{
	auto const ending{lower(Class + Extension)};
	auto const found{std::ranges::find_if(Entries, [&ending](zip_entry const &Entry) { return lower(Entry.name).ends_with(ending); })};
	return found != Entries.end() ? &*found : nullptr;
}

// the status line of ULDK, 0 when found, then the code and the name split by |
bool read_county(std::string const &Text, county &Out)
{
	std::istringstream lines{Text};
	std::string line;
	while (std::getline(lines, line))
	{
		if (false == line.empty() && line.back() == '\r')
			line.pop_back();
		if (line.empty() || line == "0")
			continue;
		if (line.starts_with("-1"))
			return false;
		auto const bar{line.find('|')};
		Out.teryt = line.substr(0, std::min<std::size_t>(bar, 4));
		Out.name = bar == std::string::npos ? std::string{} : line.substr(bar + 1);
		return Out.teryt.size() == 4 && digits(Out.teryt);
	}
	return false;
}

} // namespace

std::vector<std::string> const &classes()
{
	static std::vector<std::string> const names{"OT_PTLZ_A", "OT_PTRK_A", "OT_PTTR_A", "OT_OIPR_P", "OT_OIPR_L"};
	return names;
}

source::~source()
{
	cancel();
}

void source::cancel()
{
	if (m_worker.joinable())
	{
		m_worker.request_stop();
		m_worker.join();
	}
}

void source::load(std::vector<glm::dvec2> const &Points, std::vector<std::string> const &Teryts, glm::dvec2 const &Low, glm::dvec2 const &High)
{
	cancel();
	{
		std::scoped_lock lock{m_mutex};
		m_features.clear();
		m_counties.clear();
	}
	report(Teryts.empty() ? state::locating : state::downloading, {});
	m_worker = std::jthread{[this, Points, Teryts, Low, High](std::stop_token const &Stop) { work(Stop, Points, Teryts, Low, High); }};
}

std::string source::message() const
{
	std::scoped_lock lock{m_mutex};
	return m_message;
}

std::vector<feature> source::features() const
{
	std::scoped_lock lock{m_mutex};
	return m_features;
}

std::vector<county> source::counties() const
{
	std::scoped_lock lock{m_mutex};
	return m_counties;
}

std::vector<std::string> source::read_teryts(std::string const &Text)
{
	std::vector<std::string> result;
	std::string code;
	for (auto const letter : Text + ' ')
	{
		if (std::isdigit(static_cast<unsigned char>(letter)) != 0)
		{
			code += letter;
			continue;
		}
		if (code.size() == 4 && std::ranges::find(result, code) == result.end())
			result.push_back(code);
		code.clear();
	}
	return result;
}

void source::report(state const State, std::string Message)
{
	{
		std::scoped_lock lock{m_mutex};
		m_message = std::move(Message);
	}
	m_state = State;
}

void source::work(std::stop_token const &Stop, std::vector<glm::dvec2> Points, std::vector<std::string> Teryts, glm::dvec2 Low, glm::dvec2 High)
{
	editor_http::client client;
	auto const stopped = [&Stop]() { return Stop.stop_requested(); };
	std::vector<county> counties;
	for (auto const &teryt : Teryts)
		counties.push_back({teryt, {}});
	// the counties of the points: the corners and the middle of the area are enough for one which isn't larger than a county
	for (auto const &point : Points)
	{
		if (stopped())
			return;
		std::vector<std::uint8_t> reply;
		std::string error;
		if (false == client.get(county_service + std::format("{:.1f},{:.1f}", point.x, point.y), reply, error, stopped))
		{
			report(state::failed, std::format("{} {}", STR("The county of the place wasn't found:"), error));
			return;
		}
		county located;
		if (read_county(std::string(reply.begin(), reply.end()), located) && std::ranges::none_of(counties, [&located](county const &Known) { return Known.teryt == located.teryt; }))
			counties.push_back(located);
	}
	if (counties.empty())
	{
		report(state::failed, STR("No county was found for the area; give its TERYT code by hand"));
		return;
	}
	{
		std::scoped_lock lock{m_mutex};
		m_counties = counties;
	}

	std::vector<feature> found;
	for (auto const &place : counties)
	{
		auto const directory{county_directory(place.teryt)};
		std::vector<std::uint8_t> mark;
		if (false == read_file(directory / "classes", mark) || std::string(mark.begin(), mark.end()) != cache_mark)
		{
			report(state::downloading, std::format("{} {}", STR("Downloading the data of the county"), place.teryt));
			std::vector<std::uint8_t> zip;
			std::string error;
			auto const address{download_root + place.teryt.substr(0, 2) + "/" + place.teryt + "_SHP"};
			if (false == client.get(address + ".zip", zip, error, stopped) && false == client.get(address + ".ZIP", zip, error, stopped))
			{
				if (false == stopped())
					report(state::failed, std::format("{} {}: {}", STR("The data of the county couldn't be downloaded"), place.teryt, error));
				return;
			}
			report(state::reading, std::format("{} {}", STR("Unpacking the data of the county"), place.teryt));
			std::vector<zip_entry> entries;
			if (false == zip_entries(zip, entries, error))
			{
				report(state::failed, std::format("{} {}: {}", STR("The data of the county couldn't be read"), place.teryt, error));
				return;
			}
			std::error_code failure;
			fs::create_directories(directory, failure);
			for (auto const &name : classes())
			{
				for (auto const *extension : {".shp", ".dbf"})
				{
					std::vector<std::uint8_t> file;
					if (auto const *entry{entry_of(entries, name, extension)}; entry != nullptr && zip_read(zip, *entry, file, error))
						write_file(directory / (name + extension), file);
				}
			}
			write_file(directory / "classes", std::vector<std::uint8_t>(cache_mark.begin(), cache_mark.end()));
			WriteLog("Editor: BDOT10k data of the county " + place.teryt + " in the cache, " + std::to_string(zip.size()) + " bytes downloaded");
		}
		if (stopped())
			return;
		report(state::reading, std::format("{} {}", STR("Reading the vegetation of the county"), place.teryt));
		auto all{read_county_data(directory)};
		auto taken{take_overlapping(all, Low, High)};
		if (taken.empty() && false == all.empty())
		{
			// the axes the other way round: easting second
			for (auto &feature : all)
				swap_axes(feature);
			taken = take_overlapping(all, Low, High);
			if (false == taken.empty())
				WriteLog("Editor: BDOT10k data of the county " + place.teryt + " read with its axes swapped");
		}
		std::ranges::move(taken, std::back_inserter(found));
	}
	{
		std::scoped_lock lock{m_mutex};
		m_features = std::move(found);
	}
	report(state::ready, {});
}

} // namespace editor_bdot
