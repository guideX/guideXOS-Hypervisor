# Optional CMAKE_PROJECT_INCLUDE for optimized regression builds.
# Keep test assertions enabled while using normal Release flags for the core.
file(GLOB test_sources "${CMAKE_SOURCE_DIR}/tests/*.cpp")
if(MSVC)
    set(assert_option /UNDEBUG)
else()
    set(assert_option -UNDEBUG)
endif()
foreach(source IN LISTS test_sources)
    set_property(SOURCE "${source}" APPEND PROPERTY COMPILE_OPTIONS ${assert_option})
endforeach()
