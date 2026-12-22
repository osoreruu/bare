cmake_minimum_required(VERSION 3.20)
project(bare VERSION 0.0.2 LANGUAGES CXX)
add_executable(bare 
	src/main.cpp
	src/parser.cpp
	src/normalizer.cpp
)
target_compile_features(bare PRIVATE cxx_std_20)

find_package(PkgConfig REQUIRED)
find_package(CURL REQUIRED)

pkg_check_modules(LEXBOR REQUIRED IMPORTED_TARGET lexbor)

target_link_libraries(bare PRIVATE 
	CURL::libcurl
	PkgConfig::LEXBOR
)