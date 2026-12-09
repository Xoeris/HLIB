# libHLIBEngineRendering: the HRENDER editor viewport as a shared library HENGINECore loads at run time (E2).
if(HLIB_ENGINE_VULKAN)
  add_library(HLIBEngineRendering SHARED src/EditorViewport.cpp src/NativeScene.cpp src/edit_mesh.cpp)
  target_include_directories(HLIBEngineRendering PUBLIC include)
  target_link_libraries(HLIBEngineRendering PRIVATE HLIBEngineRHI HLIBEngineShaders HLIBEngineScene HLIBEngineCore)
  set_target_properties(HLIBEngineRendering PROPERTIES CXX_VISIBILITY_PRESET hidden POSITION_INDEPENDENT_CODE ON)
  target_compile_definitions(HLIBEngineRendering PRIVATE HR_BUILDING=1)
endif()
if(HLIB_ENGINE_VULKAN AND NOT MSVC AND NOT APPLE)
  target_link_options(HLIBEngineRendering PRIVATE -Wl,--exclude-libs,ALL)  # export only the HR_* C ABI
endif()
