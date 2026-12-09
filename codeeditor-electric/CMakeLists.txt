add_library(HLIBCodeEditorElectric STATIC src/Electric.cpp)
add_library(HLIB::CodeEditor::Electric ALIAS HLIBCodeEditorElectric)
target_compile_definitions(HLIBCodeEditorElectric PUBLIC HLIB_ELECTRIC_STATIC)
target_include_directories(HLIBCodeEditorElectric
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)

if(HLIB_BUILD_TESTS)
  add_executable(test_codeeditor_electric tests/test_codeeditor_electric.cpp)
  target_link_libraries(test_codeeditor_electric PRIVATE HLIBCodeEditorElectric)
  add_test(NAME CodeEditorElectric COMMAND test_codeeditor_electric)
endif()
