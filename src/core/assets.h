// The faction pictures of the board (from the design Layout.psd): the tiles of the faction row (89 x 93) and the top
// of the selected "all" tile (184 x 107), both at the design's size (a 636 x 566 canvas).
#pragma once

#include "core/image.h"

namespace MB::Assets
{
	// a_faction: 1 UC, 2 Freestar, 3 Ryujin, 4 Crimson Fleet, 5 Trackers Alliance; an empty picture for others
	const Image& Row(int a_faction);
	const Image& Active(int a_faction);
}
