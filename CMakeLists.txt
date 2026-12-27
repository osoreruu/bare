cmake_minimum_required(VERSION 3.20)
project(bare VERSION 0.1.4 LANGUAGES CXX)
add_executable(bare 
	src/main.cpp
	src/parser.cpp
	src/normalizer.cpp
	src/entities.cpp
	src/url.cpp
	src/tui.cpp
	src/bookmarks.cpp
	src/download.cpp
	src/config.cpp
	src/history.cpp
	src/http.cpp
	src/forms.cpp
	src/parser_helpers.cpp
	src/parser_controls.cpp
	src/tui_text.cpp
	src/tui_layout.cpp
	src/tui_input.cpp
	src/tui_dialogs.cpp
	src/tui_render.cpp
	src/tui_start.cpp
	src/tui_show.cpp
	src/tui_settings.cpp
)
target_compile_features(bare PRIVATE cxx_std_20)

find_package(PkgConfig REQUIRED)
find_package(CURL REQUIRED)

pkg_check_modules(LEXBOR REQUIRED IMPORTED_TARGET lexbor)
pkg_check_modules(NCURSESW REQUIRED IMPORTED_TARGET ncursesw)

target_link_libraries(bare PRIVATE 
	CURL::libcurl
	PkgConfig::LEXBOR
	PkgConfig::NCURSESW
)
