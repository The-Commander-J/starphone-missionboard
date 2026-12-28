-- StarPhone Mission Board: the mission boards of Starfield as an app for StarPhone Pro Max, as an SFSE plugin built on CommonLibSF
includes("lib/commonlibsf")

set_project("StarPhoneMissionBoard")
set_version("0.4.0")
set_languages("c++23")
set_warnings("allextra")

add_rules("mode.debug", "mode.releasedbg")

add_requires("stb")            -- stb_truetype: text on the canvas page
add_requires("nlohmann_json")
add_requires("zlib")          -- the game's string tables in its BA2 archive

-- the drawn board (no game or Windows headers; also used by the test)
local core_files = { "src/core/util.cpp", "src/core/canvas.cpp", "src/core/board.cpp", "src/core/gamefiles.cpp", "src/core/assets.cpp" }

target("StarPhoneMissionBoard")
    add_rules("commonlibsf.plugin", {
        name = "StarPhoneMissionBoard",
        author = "The-Commander-J",
        description = "Mission boards for StarPhone Pro Max"
    })
    add_files("src/plugin.cpp", "src/win/phonemouse.cpp", core_files)
    add_includedirs("src", "include")
    add_packages("stb", "nlohmann_json", "zlib")
    add_syslinks("user32")
    add_cxflags("/utf-8")

-- BoardTest: draws every view of the board with made-up missions into PNG files
--   xmake run BoardTest <scratch folder> [font file]
target("BoardTest")
    set_kind("binary")
    set_default(false)
    add_files("test/board_test.cpp", core_files)
    add_includedirs("src")
    add_packages("stb", "zlib")
    add_cxflags("/utf-8")

-- MouseTest: src/win/phonemouse.cpp with real raw input against a stand-in for PhoneTest.dll
target("PhoneTest")
    set_kind("shared")
    set_default(false)
    add_files("test/fakephone.cpp")
    add_syslinks("user32")

target("MouseTest")
    set_kind("binary")
    set_default(false)
    add_deps("PhoneTest", { inherit = false })
    add_files("test/mouse_test.cpp", "src/win/phonemouse.cpp")
    add_includedirs("src")
    add_syslinks("user32")
    add_cxflags("/utf-8")
