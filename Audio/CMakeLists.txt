add_library(HLIBAudio STATIC
  src/Pcm.cpp
  src/TimeStretch.cpp
  src/Voice.cpp
)
add_library(HLIB::Audio ALIAS HLIBAudio)
target_include_directories(HLIBAudio
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)

if(HLIB_BUILD_TESTS)
  add_executable(test_audio_core tests/test_audio.cpp)
  target_link_libraries(test_audio_core PRIVATE HLIBAudio)
  add_test(NAME AudioCore COMMAND test_audio_core)
endif()
