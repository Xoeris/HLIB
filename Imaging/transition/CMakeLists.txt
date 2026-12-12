# HLIB.Imaging.Transition: video and layer transitions. No other dependencies, so apps can build it alone.
add_library(HLIBImagingTransition STATIC src/Transition.cpp)
add_library(HLIB::ImagingTransition ALIAS HLIBImagingTransition)
target_include_directories(HLIBImagingTransition
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../include>
    $<INSTALL_INTERFACE:include>
)

# C ABI for .NET.
add_library(hlib_imaging_transition SHARED src/Transition.cpp)
target_include_directories(hlib_imaging_transition PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../include)

if(HLIB_BUILD_TESTS)
  add_executable(test_imaging_transition tests/test_transition.cpp)
  target_link_libraries(test_imaging_transition PRIVATE HLIBImagingTransition)
  add_test(NAME ImagingTransition COMMAND test_imaging_transition)
endif()
