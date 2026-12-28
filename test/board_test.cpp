// BoardTest: draws every view of the board with made-up missions into PNG files.
//   xmake run BoardTest <scratch folder> [font file]
#include "core/board.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#if __has_include(<stb_image_write.h>)
#	include <stb_image_write.h>
#else
#	include <stb/stb_image_write.h>
#endif

#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

using namespace MB;

static void Save(const Image& a_im, const std::string& a_path)
{
	stbi_write_png(a_path.c_str(), a_im.w, a_im.h, 4, a_im.rgba.data(), a_im.w * 4);
	std::printf("%s\n", a_path.c_str());
}

// the picture once the animation is over
static void Shot(Board& b, const BoardData& d, int w, int h, const std::string& a_path)
{
	Image im = b.Draw(d, w, h);
	while (b.Animating()) {
		std::this_thread::sleep_for(std::chrono::milliseconds(40));
		im = b.Draw(d, w, h);
	}
	Save(im, a_path);
}

int main(int argc, char** argv)
{
	const std::string dir = argc > 1 ? argv[1] : ".";
	if (argc > 2) SetFontSearch({ argv[2] });
	BoardData d;
	d.place = "New Atlantis";
	d.system = "Alpha Centauri";
	d.date = "12. Apr 2330";
	d.version = "0.1.0";
	d.pickupNote = "Abholort für: Fracht, Passagiere";
	d.atPickup = true;
	auto add = [&](uint32_t id, const char* t, const char* k, int cat, int st, const char* e) { d.missions.push_back({ id, t, k, e, cat, st, st == 1 ? 10 : 5 }); };
	add(0x00123401, "Kopfgeld: Ecliptic-Anführer auf Akila", "bounty", 0, 0, "MB_Bounty01");
	add(0x00123402, "Spacer-Kapitän ausschalten", "bounty", 0, 0, "MB_Bounty02");
	add(0x00123403, "Piratenschiff „Viper“ zerstören", "shipbounty", 0, 0, "MB_BountySpace01");
	add(0x00123404, "Außenposten säubern", "clear", 0, 0, "MB_Hunt01");
	add(0x00123405, "Medizin nach Cydonia", "cargo", 1, 0, "MB_Cargo01Far");
	add(0x00123406, "3 Siedler nach Gagarin", "passenger", 1, 0, "MB_Passenger01");
	add(0x00123407, "Versorgung: Aluminium", "supply", 1, 0, "MB_Supply01");
	add(0x00123408, "Vermessung von Jemison", "survey", 2, 0, "MB_Survey01");
	add(0x00123409, "Daten von einer Station hacken", "hack", 3, 0, "MB_Hack01");
	add(0x0012340A, "Schmuggelware nach Neon", "smuggle", 3, 3, "MB_Smuggle01");
	add(0x0012340B, "Kopfgeld: Crimson-Fregatte", "bounty", 0, 1, "DLC_MB_BountyElite01");
	d.missions[0].details = { { "Target Location", "Ecliptic-Anführer Hauptquartier" }, { "Your Passenger Space", "4 / 12" }, { "Ort", "Akila" } };
	d.missions[0].description = "Tracker's Alliance Contract\nOutlaw activity is at an all time high. We got a lead on a particularly notorious group last seen at the Abandoned Mine on Hyla II in the Hyla system. Take them out before they cause more trouble for the settlers around the area.";
	Board b;
	Action a;
	Shot(b, d, 636, 566, dir + "/1-start.png");
	b.Key(4, a), b.Key(5, a);  // Kampf
	Shot(b, d, 636, 566, dir + "/2-kampf.png");
	b.Key(4, a), b.Key(2, a);
	Shot(b, d, 636, 566, dir + "/3-kampf-filter.png");
	b.Key(3, a), b.Key(5, a);
	Shot(b, d, 636, 566, dir + "/4-annehmen.png");
	// in space: no pickup place
	BoardData sp = d;
	sp.place = "Jemison";
	sp.pickupNote = "Kein Abholort: Fracht und Passagiere gibt es nur dort, wo das Spiel sie verlädt (z. B. New Atlantis).";
	for (auto& m : sp.missions)
		if (m.kind == "cargo" || m.kind == "passenger") m.state = 3, m.pickup = "Akila City", m.details.insert(m.details.begin(), { "Pick Up Location", "Akila City" });
	Board h;
	h.Key(4, a), h.Key(4, a);
	Shot(h, sp, 636, 566, sp.place == "" ? "" : dir + "/5-start-all.png");
	h.Key(5, a), h.Key(2, a);
	Shot(h, sp, 636, 566, dir + "/6-transport-all.png");
	h.Key(2, a);
	Shot(h, sp, 636, 566, dir + "/11-abholorte.png");
	Board acc;
	acc.Key(2, a), acc.Key(4, a), acc.Key(4, a), acc.Key(5, a);
	Shot(acc, d, 636, 566, dir + "/7-angenommen.png");
	{ Board q; Shot(q, d, 1332, 620, dir + "/8-quer.png"); }
	Board o;
	o.Options();
	Shot(o, d, 636, 566, dir + "/9-options.png");
	SetGerman(true);
	{ Board g; Shot(g, d, 636, 566, dir + "/10-start-de.png"); }
	// factions: UC, Freestar, Ryujin, Crimson Fleet, Trackers Alliance and missions without one
	BoardData fd = d;
	fd.time = "18:46 UTC";
	const int fac[] = { 1, 2, 1, 6, 6, 0, 0, 0, 3, 4, 5 };
	for (std::size_t i = 0; i < fd.missions.size() && i < 11; ++i) fd.missions[i].faction = fac[i];
	{
		Mission m;
		m.id = 0x0012340C, m.title = "Elite-Kopfgeld: Varuun-Jäger", m.kind = "shipbounty", m.edid = "SFBGS003_MB_EliteBountySpace01_TA";
		m.category = 0, m.stage = 5, m.faction = 5;
		fd.missions.push_back(m);
	}
	Board f;
	Shot(f, fd, 636, 566, dir + "/12-fraktionen.png");
	const char* names[] = { "constellation", "uc", "fc", "ryujin", "ta", "cf" };
	for (int i = 0; i < 6; ++i) {
		Board g;
		g.Draw(fd, 636, 566);  // the row is known after a picture
		g.Key(1, a);  // into the row
		for (int k = 0; k < i; ++k) g.Key(4, a);
		g.Key(5, a), g.Key(2, a);  // filter, back to the tiles
		Shot(g, fd, 636, 566, dir + "/13-filter-" + std::to_string(i) + "-" + names[i] + ".png");
	}
	// a list under the UC filter
	Board u;
	u.Draw(fd, 636, 566);
	u.Key(1, a), u.Key(4, a), u.Key(5, a), u.Key(2, a), u.Key(4, a), u.Key(5, a);
	Shot(u, fd, 636, 566, dir + "/14-uc-kampf.png");
	Board r;
	r.Draw(fd, 636, 566);
	r.Key(1, a), r.Key(4, a), r.Key(4, a), r.Key(4, a), r.Key(4, a), r.Key(5, a), r.Key(1, a);
	Shot(r, fd, 636, 566, dir + "/15-cursor-reihe.png");
	// how long one picture takes while moving through a list
	{
		Board t;
		t.Draw(fd, 636, 566);
		t.Key(5, a);
		Shot(t, fd, 636, 566, dir + "/16-liste.png");
		const auto t0 = std::chrono::steady_clock::now();
		for (int k = 0; k < 20; ++k) t.Key(k % 10 < 5 ? 2 : 1, a), t.Draw(fd, 636, 566);
		const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 20;
		std::printf("one picture in a list: %.1f ms\n", ms);
	}
	// the mouse: the cursor over a target, and a click there
	{
		Board      m;
		int        failed = 0;
		const auto check = [&](bool a_ok, const char* a_what) {
			if (!a_ok) ++failed, std::printf("FAILED mouse: %s\n", a_what);
		};
		const auto point = [&](int a_id, bool a_click) {
			float x = 0, y = 0;
			bool  back = false;
			a = {};
			if (!m.Targets().Middle(a_id, x, y)) return false;
			m.Point(x, y);
			if (a_click) m.Click(x, y, a, back);
			m.Draw(fd, 636, 566);
			return true;
		};
		using PM = PhoneMouse::Targets;
		float x = 0, y = 0;
		bool  back = false;
		m.Draw(fd, 636, 566);
		check(m.SetMouse(true) && !m.SetMouse(true), "prompts");
		check(point(Board::kTargetTile, false) && m.AtHome(), "over a tile");
		Shot(m, fd, 636, 566, dir + "/17-maus-start.png");
		check(point(Board::kTargetFaction + 1, true) && m.AtHome() && point(Board::kTargetFaction + 1, true), "a faction and off again");
		check(point(Board::kTargetTile, true) && !m.AtHome() && !m.Targets().Middle(Board::kTargetTile, x, y), "open a tile");
		check(point(Board::kTargetRow + 1, false) && a.type == Action::kNone, "over a mission");
		check(point(Board::kTargetRow + 2, true) && a.type == Action::kNone, "choose a mission");
		check(point(Board::kTargetRow, false), "over another one: the chosen one stays");
		Shot(m, fd, 636, 566, dir + "/18-maus-liste.png");
		check(point(Board::kTargetAccept, true) && a.type == Action::kAccept, "accept");
		const auto chosen = a.id;
		check(point(Board::kTargetRow, false) && point(Board::kTargetAccept, true) && a.type == Action::kAccept && a.id != chosen, "accept another one");
		check(m.Targets().Middle(PM::kBack, x, y) && !m.Click(x, y, a, back) && back, "the prompt of Back");
		check(!m.Click(3, 300, a, back) && !back, "a click on nothing");
		m.Options();
		m.Draw(fd, 636, 566);
		check(point(Board::kTargetValue + 1, true) && a.type == Action::kNone && point(Board::kTargetValue, true) && a.type == Action::kLanguage && a.id == 0, "language");
		check(point(Board::kTargetOption + 1, true) && a.type == Action::kDebug, "a row of the options");
		std::printf("mouse: %d failed\n", failed);
		if (failed) return 1;
	}
	return 0;
}
