cmake_minimum_required(VERSION 3.20)
project(bare VERSION 0.2.7 LANGUAGES CXX)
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
	src/tor.cpp
	src/native.cpp
	src/content.cpp
	src/charset.cpp
	src/file_io.cpp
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
find_package(OpenSSL REQUIRED)

pkg_check_modules(LEXBOR REQUIRED IMPORTED_TARGET lexbor)
pkg_check_modules(NCURSESW REQUIRED IMPORTED_TARGET ncursesw)
pkg_check_modules(SMBCLIENT QUIET IMPORTED_TARGET smbclient)
pkg_check_modules(ICU REQUIRED IMPORTED_TARGET icu-uc)
pkg_check_modules(UCHARDET REQUIRED IMPORTED_TARGET uchardet)

target_link_libraries(bare PRIVATE 
	CURL::libcurl
	OpenSSL::SSL
	OpenSSL::Crypto
	PkgConfig::LEXBOR
	PkgConfig::NCURSESW
	PkgConfig::ICU
	PkgConfig::UCHARDET
)
if(SMBCLIENT_FOUND)
	target_compile_definitions(bare PRIVATE BARE_HAVE_SMB=1)
	target_link_libraries(bare PRIVATE PkgConfig::SMBCLIENT)
endif()

option(BARE_BUILD_TESTS "Build regression tests" OFF)
if(BARE_BUILD_TESTS)
	enable_testing()
	find_package(Threads REQUIRED)
	add_executable(bare_regression
		tests/regression.cpp
		src/bookmarks.cpp
		src/config.cpp
		src/download.cpp
		src/forms.cpp
		src/file_io.cpp
		src/history.cpp
		src/http.cpp
		src/tor.cpp
		src/native.cpp
		src/content.cpp
		src/charset.cpp
		src/parser.cpp
		src/parser_controls.cpp
		src/parser_helpers.cpp
		src/tui_text.cpp
		src/tui_layout.cpp
		src/url.cpp
	)
	target_include_directories(bare_regression PRIVATE src)
	target_compile_features(bare_regression PRIVATE cxx_std_20)
	target_link_libraries(bare_regression PRIVATE
		CURL::libcurl
		OpenSSL::SSL
		OpenSSL::Crypto
		PkgConfig::LEXBOR
		PkgConfig::ICU
		PkgConfig::UCHARDET
		Threads::Threads
	)
	if(SMBCLIENT_FOUND)
		target_compile_definitions(bare_regression PRIVATE BARE_HAVE_SMB=1)
		target_link_libraries(bare_regression PRIVATE PkgConfig::SMBCLIENT)
	endif()
	add_test(NAME bare_regression COMMAND bare_regression)
endif()
