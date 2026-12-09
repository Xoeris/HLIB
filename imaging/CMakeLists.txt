add_library(HLIBImaging STATIC
  src/Timeline.cpp
  src/Compositor.cpp
)
add_library(HLIB::Imaging ALIAS HLIBImaging)
target_include_directories(HLIBImaging
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)

if(HLIB_BUILD_TESTS)
  add_executable(test_imaging_core tests/test_imaging_core.cpp)
  target_link_libraries(test_imaging_core PRIVATE HLIBImaging)
  add_test(NAME ImagingCore COMMAND test_imaging_core)
endif()
