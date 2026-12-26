cmake_minimum_required(VERSION 3.13)
project(arqVB C)

set(ARQ_VB_VERSION 0.1)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_EXTENSIONS ON)
if(NOT CMAKE_BUILD_TYPE)
	set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
add_compile_options(-Wall -Wextra)

# Arqulators, from the arqulators submodule: libretro.h and the core's helpers, RetroArch's archive
# reading, the app, and the V810.
if(NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/arqulators/CMakeLists.txt)
	message(FATAL_ERROR "arqVB builds with the arqulators submodule: git submodule update --init")
endif()
add_subdirectory(arqulators)

add_library(arq_vb STATIC src/vb/vb.c src/vb/ports.c src/vb/vip.c src/vb/vsu.c)
target_include_directories(arq_vb PUBLIC src)
target_link_libraries(arq_vb PUBLIC arqulators-v810)
target_compile_options(arq_vb PRIVATE -O3)

# The libretro core
add_library(arq_vb_libretro SHARED libretro/libretro.c)
if(ANDROID)
	set_target_properties(arq_vb_libretro PROPERTIES OUTPUT_NAME arq_vb_libretro_android)
endif()
target_compile_definitions(arq_vb_libretro PRIVATE ARQ_VB_VERSION="${ARQ_VB_VERSION}")
target_link_libraries(arq_vb_libretro arq_vb arqulators-libretro arqulators-archive ZLIB::ZLIB)
set_target_properties(arq_vb_libretro PROPERTIES PREFIX "")
target_link_options(arq_vb_libretro PRIVATE -Wl,--version-script=${ARQULATORS_LINK_SCRIPT} -Wl,--no-undefined)

# The standalone app: Arqulators' (arqulators/app) with the core linked in, named by app.cmake
option(ARQ_VB_APP "Build arq_vb, the standalone SDL2 app" OFF)
if(ARQ_VB_APP)
	arqulators_app(arq_vb-app DESCRIPTOR ${CMAKE_CURRENT_SOURCE_DIR}/app.cmake
		SOURCES libretro/libretro.c app/hooks.c INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/libretro
		LIBS arq_vb arqulators-libretro)
	target_compile_definitions(arq_vb-app PRIVATE ARQ_VB_VERSION="${ARQ_VB_VERSION}")
endif()

# The machine's tests, and a frontend that checks the core's states replay exactly
add_executable(vbtest tests/vbtest.c)
target_link_libraries(vbtest arq_vb)
add_executable(coreopttest tests/coreopttest.c)
target_include_directories(coreopttest PRIVATE libretro)
target_compile_definitions(coreopttest PRIVATE ARQ_VB_VERSION="${ARQ_VB_VERSION}")
target_link_libraries(coreopttest arq_vb arqulators-libretro arqulators-archive ZLIB::ZLIB)
add_executable(statefuzz tests/statefuzz.c)
target_link_libraries(statefuzz arq_vb)
add_executable(vbtiming tests/vbtiming.c)
target_link_libraries(vbtiming arq_vb m)
# Runs a game with nothing around it and tells where it is
add_executable(vbrun tests/vbrun.c)
target_link_libraries(vbrun arq_vb)
# The same, built to count where a game's instructions and clocks go
add_executable(vbtrace tests/vbrun.c src/vb/vb.c src/vb/ports.c src/vb/vip.c src/vb/vsu.c)
target_include_directories(vbtrace PRIVATE src)
target_link_libraries(vbtrace arqulators-v810 m)
target_compile_definitions(vbtrace PRIVATE VB_TRACE=vbTrace)
add_executable(coretest tests/coretest.c)
target_include_directories(coretest PRIVATE arqulators/libretro)
target_link_libraries(coretest ZLIB::ZLIB dl)
