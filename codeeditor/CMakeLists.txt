add_library(HLIBCodeEditor STATIC
  src/Document.cpp
  src/Features.cpp
  src/View.cpp
)
add_library(HLIB::CodeEditor ALIAS HLIBCodeEditor)
target_include_directories(HLIBCodeEditor
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)

if(HLIB_BUILD_TESTS)
  add_executable(test_codeeditor_core tests/test_codeeditor_core.cpp)
  target_link_libraries(test_codeeditor_core PRIVATE HLIBCodeEditor)
  add_test(NAME CodeEditorCore COMMAND test_codeeditor_core)
endif()
