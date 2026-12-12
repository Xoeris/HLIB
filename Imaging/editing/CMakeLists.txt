# HLIB.Imaging.Editing: timeline trimming and export settings. No other dependencies.
add_library(HLIBImagingEditing STATIC src/Editing.cpp src/Adjust.cpp src/Look.cpp src/Video.cpp)
add_library(HLIB::ImagingEditing ALIAS HLIBImagingEditing)
target_include_directories(HLIBImagingEditing
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../include>
    $<INSTALL_INTERFACE:include>
)

# C ABI for .NET.
add_library(hlib_imaging_editing SHARED src/Editing.cpp src/Adjust.cpp src/Look.cpp src/Video.cpp)
target_include_directories(hlib_imaging_editing PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../include)

if(HLIB_BUILD_TESTS)
  add_executable(test_imaging_editing tests/test_editing.cpp)
  target_link_libraries(test_imaging_editing PRIVATE HLIBImagingEditing)
  add_test(NAME ImagingEditing COMMAND test_imaging_editing)
endif()
