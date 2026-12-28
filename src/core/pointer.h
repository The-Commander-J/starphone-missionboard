// What the phone's mouse cursor can point at on a canvas page. The page names its targets while it is drawn (later ones
// lie over earlier ones), as the phone's own pages do. The same file in all our phone apps.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace PhoneMouse
{
	class Targets
	{
	public:
		static constexpr int kNone = -1;
		static constexpr int kEnter = 1'000'000;  // the prompts at the bottom: a click is that key
		static constexpr int kBack = 1'000'001;
		static constexpr int kIdle = 1'000'002;   // covers what is below, nothing happens there
		static constexpr int kEscape = 1'000'003;  // the prompt of the Esc key (while typing)
		static constexpr int kLeft = 1'000'004;    // the prompt of the arrows ←→: its two halves
		static constexpr int kRight = 1'000'005;

		void Clear() { m_all.clear(); }
		void Add(int a_id, int x, int y, int w, int h)
		{
			if (w > 0 && h > 0) m_all.push_back({ a_id, x, y, w, h });
		}
		int At(float a_x, float a_y) const
		{
			for (auto t = m_all.rbegin(); t != m_all.rend(); ++t)
				if (a_x >= float(t->x) && a_x < float(t->x + t->w) && a_y >= float(t->y) && a_y < float(t->y + t->h)) return t->id;
			return kNone;
		}
		// the middle of a target, for the tests; false: not on the page
		bool Middle(int a_id, float& a_x, float& a_y) const
		{
			for (auto t = m_all.rbegin(); t != m_all.rend(); ++t)
				if (t->id == a_id) {
					a_x = float(t->x) + float(t->w) * 0.5f, a_y = float(t->y) + float(t->h) * 0.5f;
					return true;
				}
			return false;
		}

	private:
		struct Target
		{
			int id, x, y, w, h;
		};
		std::vector<Target> m_all;
	};

	// A prompt at the bottom, by the name of its key ("Enter", "R\xC3\xBCcktaste", "\xE2\x86\x91\xE2\x86\x93" ...): what a click on it is,
	// and its name while the mouse is in use, as the phone has it (LMB, RMB, Wheel)
	// (A and B are the controller's, on the pages with keys on the screen)
	inline bool IsBackKey(std::string_view a_key) { return a_key == "R\xC3\xBC" "cktaste" || a_key == "Backspace" || a_key == "Bksp" || a_key == "B"; }
	inline bool IsEnterKey(std::string_view a_key) { return a_key == "Enter" || a_key == "A"; }
	inline int  PromptTarget(std::string_view a_key)
	{
		if (IsEnterKey(a_key) || a_key == "LMT" || a_key == "LMB") return Targets::kEnter;
		if (IsBackKey(a_key) || a_key == "RMT" || a_key == "RMB") return Targets::kBack;
		return a_key == "Esc" ? Targets::kEscape : Targets::kIdle;
	}
	// a prompt as drawn: the key's frame at x, a_keyW wide, all of it w wide
	inline void AddPrompt(Targets& a_targets, std::string_view a_key, int x, int y, int a_keyW, int w, int h)
	{
		if (a_key != "\xE2\x86\x90\xE2\x86\x92") return a_targets.Add(PromptTarget(a_key), x, y, w, h);
		a_targets.Add(Targets::kLeft, x, y, a_keyW / 2, h);
		a_targets.Add(Targets::kRight, x + a_keyW / 2, y, w - a_keyW / 2, h);
	}
	inline std::string PromptName(const std::string& a_key, bool a_mouse, bool a_german)
	{
		if (!a_mouse) return a_key;
		if (IsEnterKey(a_key)) return a_german ? "LMT" : "LMB";
		if (IsBackKey(a_key)) return a_german ? "RMT" : "RMB";
		if (a_key == "\xE2\x86\x91\xE2\x86\x93") return a_german ? "Rad" : "Wheel";
		return a_key;
	}
}
