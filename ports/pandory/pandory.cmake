# Pandory DX: the program with SDL's renderer instead of OpenGL 3.3, librashader and Dear ImGui.
set(PD ${CMAKE_SOURCE_DIR}/ports/pandory)
add_executable(neogeo-launcher
  src/main.c src/bus68k.c src/hle_bios.c src/video.c src/disc.c src/cart.c src/cart_prot.c src/sound.cpp
  src/recomp_rt.c src/savestate.c src/gui.cpp src/settings.cpp src/neoui.cpp src/controls_ui.cpp
  ${PD}/present_sdl.cpp ${PD}/menu/menu_sdl.cpp ${PD}/device.c ${PD}/vblank.c
  src/platform.c third_party/neogeorecomp/src/cpu.c)
target_compile_definitions(neogeo-launcher PRIVATE NGL_VERSION="${NGL_VERSION}" NGL_PANDORY)
# ports/pandory/menu first: its imgui.h stands in for Dear ImGui's
target_include_directories(neogeo-launcher PRIVATE ${PD}/menu ${PD} src src/rt ${CMAKE_SOURCE_DIR}/third_party/imgui
  ${CMAKE_SOURCE_DIR}/third_party/libchdr/deps/miniz-3.1.2 third_party/neogeorecomp/include ${SDL2_INCLUDE_DIRS}
  ${CMAKE_SOURCE_DIR}/third_party/chips/chips)
target_compile_options(neogeo-launcher PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-include> $<$<COMPILE_LANGUAGE:CXX>:${PD}/compat.h>)
target_link_libraries(neogeo-launcher PRIVATE musashi ymfm chdr-static miniz ${SDL2_LIBRARIES} ${CMAKE_DL_LIBS} m pthread)
set_target_properties(neogeo-launcher PROPERTIES SKIP_BUILD_RPATH ON)
