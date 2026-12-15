// BoardTest: draws every view of the board with made-up missions into PNG files.
//   xmake run BoardTest <scratch folder> [font file]
#include "core/board.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#if __has_include(<stb_image_write.h>)
#	include <stb_image_write.h>
#else
#	include <stb/stb_image_write.h>
#endif

#include <cstdio>
#include <string>

using namespace MB;

static void Save(const Image& a_im, const std::string& a_path)
{
	stbi_write_png(a_path.c_str(), a_im.w, a_im.h, 4, a_im.rgba.data(), a_im.w * 4);
	std::printf("%s\n", a_path.c_str());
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
	Save(b.Draw(d, 636, 566), dir + "/1-start.png");
	b.Key(4, a), b.Key(5, a);  // Kampf
	Save(b.Draw(d, 636, 566), dir + "/2-kampf.png");
	b.Key(4, a), b.Key(2, a);
	Save(b.Draw(d, 636, 566), dir + "/3-kampf-filter.png");
	b.Key(3, a), b.Key(5, a);
	Save(b.Draw(d, 636, 566), dir + "/4-annehmen.png");
	// in space: no pickup place
	BoardData sp = d;
	sp.place = "Jemison";
	sp.pickupNote = "Kein Abholort: Fracht und Passagiere gibt es nur dort, wo das Spiel sie verlädt (z. B. New Atlantis).";
	for (auto& m : sp.missions)
		if (m.kind == "cargo" || m.kind == "passenger") m.state = 3, m.pickup = "Akila City (Cheyenne), Neon (Volii), New Atlantis (Alpha Centauri), Red Mile (Porrima) and 3 more";
	Board h;
	h.Key(4, a), h.Key(4, a);
	Save(h.Draw(sp, 636, 566), sp.place == "" ? "" : dir + "/5-start-all.png");
	h.Key(5, a), h.Key(2, a);
	Save(h.Draw(sp, 636, 566), dir + "/6-transport-all.png");
	h.Key(2, a);
	Save(h.Draw(sp, 636, 566), dir + "/11-abholorte.png");
	Board acc;
	acc.Key(2, a), acc.Key(4, a), acc.Key(4, a), acc.Key(5, a);
	Save(acc.Draw(d, 636, 566), dir + "/7-angenommen.png");
	Save(Board().Draw(d, 1332, 620), dir + "/8-quer.png");
	Board o;
	o.Options();
	Save(o.Draw(d, 636, 566), dir + "/9-options.png");
	SetGerman(true);
	Save(Board().Draw(d, 636, 566), dir + "/10-start-de.png");
	return 0;
}
