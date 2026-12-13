-- StarPhone Mission Board: the mission boards of Starfield as an app for StarPhone Pro Max, as an SFSE plugin built on CommonLibSF
includes("lib/commonlibsf")

set_project("StarPhoneMissionBoard")
set_version("0.0.10")
set_languages("c++23")
set_warnings("allextra")

add_rules("mode.debug", "mode.releasedbg")

add_requires("nlohmann_json")

target("StarPhoneMissionBoard")
    add_rules("commonlibsf.plugin", {
        name = "StarPhoneMissionBoard",
        author = "The-Commander-J",
        description = "Mission boards for StarPhone Pro Max"
    })
    add_files("src/plugin.cpp")
    add_includedirs("src", "include")
    add_packages("nlohmann_json")
    add_syslinks("user32")
    add_cxflags("/utf-8")
