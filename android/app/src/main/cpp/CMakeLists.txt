# The game, built from the firmware sources for Android.
#
# Same recipe as tools/emu/build.sh: the sketch and its modules UNMODIFIED, the
# hardware layer from tools/emu, plus the three Android pieces in this folder.
cmake_minimum_required(VERSION 3.22)
project(tamapoke C CXX)

get_filename_component(REPO "${CMAKE_CURRENT_SOURCE_DIR}/../../../../.." ABSOLUTE)
set(EMU "${REPO}/tools/emu")
set(SDL_DIR "${REPO}/android/third_party/SDL")

if(NOT EXISTS "${SDL_DIR}/CMakeLists.txt")
  message(FATAL_ERROR "SDL2 sources missing: run android/fetch_sdl.sh first")
endif()
set(SDL_SHARED ON CACHE BOOL "" FORCE)
set(SDL_STATIC OFF CACHE BOOL "" FORCE)
set(SDL_TEST OFF CACHE BOOL "" FORCE)
add_subdirectory("${SDL_DIR}" SDL)

# The Arduino build generates the sketch's prototypes and compiles the .ino as
# C++; a plain compiler does neither. Regenerated whenever the sketch changes.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(GEN "${CMAKE_CURRENT_BINARY_DIR}/gen")
file(MAKE_DIRECTORY "${GEN}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${REPO}/TamaPoke.ino" "${EMU}/genproto.py")
execute_process(
  COMMAND "${Python3_EXECUTABLE}" "${EMU}/genproto.py" "${REPO}/TamaPoke.ino"
  WORKING_DIRECTORY "${GEN}"
  RESULT_VARIABLE PROTO_RESULT)
if(NOT PROTO_RESULT EQUAL 0)
  message(FATAL_ERROR "genproto.py failed")
endif()
file(READ "${REPO}/TamaPoke.ino" SKETCH)
# phone_ui.inc goes at the END of the sketch's translation unit: the phone layout
# needs things the sketch keeps file-local, and this way TamaPoke.ino is untouched.
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/phone_ui.inc" PHONE_UI)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/phone_ui.inc")
# On the phone the main screen's care arcs and buttons move to that panel, so the
# sketch's own pair must not also be drawn over the scene. This is the one place
# the build edits the firmware's text, and it stops the build if the line it
# edits ever changes rather than quietly drawing both.
set(DRAW_PAIR "    drawBars();\n    drawButtons();\n")
string(FIND "${SKETCH}" "${DRAW_PAIR}" PAIR_AT)
if(PAIR_AT EQUAL -1)
  message(FATAL_ERROR "TamaPoke.ino no longer has the drawBars()/drawButtons() pair phone_ui.inc replaces")
endif()
string(REPLACE "${DRAW_PAIR}" "    if (!phonePanelActive) {\n      drawBars();\n      drawButtons();\n    }\n" SKETCH "${SKETCH}")
file(WRITE "${GEN}/sketch.cpp.new"
  "#include \"proto.h\"\n// set by the Android app when it draws the care bars and buttons itself\nbool phonePanelActive = false;\n${SKETCH}\n${PHONE_UI}")
configure_file("${GEN}/sketch.cpp.new" "${GEN}/sketch.cpp" COPYONLY)

add_library(main SHARED
  "${GEN}/sketch.cpp"
  "${REPO}/gbsynth.cpp" "${REPO}/pet.cpp" "${REPO}/i18n.cpp" "${REPO}/party.cpp"
  "${REPO}/battle.cpp" "${REPO}/link.cpp" "${REPO}/save.cpp" "${REPO}/inventory.cpp"
  "${REPO}/wild.cpp" "${REPO}/steps.cpp" "${REPO}/audio.cpp"
  "${EMU}/host_impl.cpp" "${EMU}/font.cpp" "${EMU}/clock.cpp"
  main_android.cpp android_audio.cpp)

# This folder first: its ESP_I2S.h is the one audio.cpp must get.
target_include_directories(main PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${EMU}" "${REPO}" "${GEN}" "${SDL_DIR}/include")
target_compile_features(main PRIVATE cxx_std_17)
target_compile_definitions(main PRIVATE
  TAMA_REAL_AUDIO        # audio.cpp itself, not host_impl's silent stubs
  TAMA_SDL_RWOPS         # sprites and cries read from the APK's assets
  SPRITE_DIR="mons")
target_compile_options(main PRIVATE -w -O2)
target_link_libraries(main PRIVATE SDL2 android log)
