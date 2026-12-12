add_executable(test_core test_core.cpp)
target_link_libraries(test_core PRIVATE HLIBEngineCore)
add_test(NAME EngineCore COMMAND test_core)

add_executable(test_shaders test_shaders.cpp)
target_link_libraries(test_shaders PRIVATE HLIBEngineShaders)
target_compile_definitions(test_shaders PRIVATE HLIB_ENGINE_SHADER_DIR_DEFAULT="${CMAKE_CURRENT_SOURCE_DIR}/../Shaders")
add_test(NAME EngineShaders COMMAND test_shaders)

if(TARGET HLIBEngineRHI)
  add_executable(test_rhi test_rhi.cpp)
  target_link_libraries(test_rhi PRIVATE HLIBEngineAPI HLIBEngineRHI HLIBEngineShaders HLIBEngineCore)
  target_compile_definitions(test_rhi PRIVATE HLIB_ENGINE_SHADER_DIR_DEFAULT="${CMAKE_CURRENT_SOURCE_DIR}/../Shaders")
  add_test(NAME EngineRHI_Conformance COMMAND test_rhi)
endif()

add_executable(test_scene test_scene.cpp)
target_link_libraries(test_scene PRIVATE HLIBEngineScene)
add_test(NAME EngineScene COMMAND test_scene)
