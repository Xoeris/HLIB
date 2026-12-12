add_library(HLIBCodeEditorXesc STATIC src/XescEngine.cpp)
add_library(HLIB::CodeEditor::Xesc ALIAS HLIBCodeEditorXesc)
target_include_directories(HLIBCodeEditorXesc
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)

if(HLIB_BUILD_TESTS)
  add_executable(test_codeeditor_xesc tests/test_codeeditor_xesc.cpp)
  target_link_libraries(test_codeeditor_xesc PRIVATE HLIBCodeEditorXesc)
  add_test(NAME CodeEditorXesc COMMAND test_codeeditor_xesc)
endif()
