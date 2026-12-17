#include "core/assets.h"

#include "core/assets_data.h"

#include <mutex>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#if __has_include(<stb_image.h>)
#	include <stb_image.h>
#else
#	include <stb/stb_image.h>
#endif

namespace MB::Assets
{
	namespace
	{
		Image Decode(const std::uint8_t* a_data, std::size_t a_n)
		{
			Image im;
			int   w = 0, h = 0, n = 0;
			if (auto* px = stbi_load_from_memory(a_data, int(a_n), &w, &h, &n, 4)) {
				im.w = w, im.h = h;
				im.rgba.assign(px, px + std::size_t(w) * std::size_t(h) * 4);
				stbi_image_free(px);
			}
			return im;
		}

		struct Set
		{
			Image row[7], act[7];
		};

		const Set& Get()
		{
			static Set            s;
			static std::once_flag once;
			std::call_once(once, [] {
				s.row[1] = Decode(row_UC, sizeof(row_UC)), s.act[1] = Decode(act_UC, sizeof(act_UC));
				s.row[2] = Decode(row_FC, sizeof(row_FC)), s.act[2] = Decode(act_FC, sizeof(act_FC));
				s.row[3] = Decode(row_RY, sizeof(row_RY)), s.act[3] = Decode(act_RY, sizeof(act_RY));
				s.row[4] = Decode(row_CF, sizeof(row_CF)), s.act[4] = Decode(act_CF, sizeof(act_CF));
				s.row[5] = Decode(row_TA, sizeof(row_TA)), s.act[5] = Decode(act_TA, sizeof(act_TA));
				s.row[6] = Decode(row_CO, sizeof(row_CO)), s.act[6] = Decode(act_CO, sizeof(act_CO));
			});
			return s;
		}
	}

	const Image& Row(int a_faction) { return Get().row[a_faction >= 0 && a_faction < 7 ? a_faction : 0]; }
	const Image& Active(int a_faction) { return Get().act[a_faction >= 0 && a_faction < 7 ? a_faction : 0]; }
}
