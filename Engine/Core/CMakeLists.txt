add_library(HLIBEngineCore STATIC src/Core.cpp src/Json.cpp)
target_include_directories(HLIBEngineCore PUBLIC include)
target_link_libraries(HLIBEngineCore PUBLIC Threads::Threads)
