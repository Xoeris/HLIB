add_library(HLIBCodeEditorLsp STATIC src/Framing.cpp)
add_library(HLIB::CodeEditor::Lsp ALIAS HLIBCodeEditorLsp)
target_include_directories(HLIBCodeEditorLsp
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)

if(HLIB_BUILD_TESTS)
  add_executable(test_codeeditor_lsp tests/test_codeeditor_lsp.cpp)
  target_link_libraries(test_codeeditor_lsp PRIVATE HLIBCodeEditorLsp)
  add_test(NAME CodeEditorLsp COMMAND test_codeeditor_lsp)
endif()
