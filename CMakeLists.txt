cmake_minimum_required(VERSION 3.22)
project(OpenPluginAnalyzer VERSION 0.0.4 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
option(OPA_WITH_VST3 "Build JUCE-based VST3 probe" OFF)
option(OPA_WITH_CLAP "Build native CLAP probe" ON)
include(CTest)
find_package(Threads REQUIRED)
add_library(opa_dsp src/dsp.cpp src/processor.cpp)
target_include_directories(opa_dsp PUBLIC include)
add_executable(opa src/main.cpp)
target_link_libraries(opa PRIVATE opa_dsp)
add_executable(opa_supervise src/supervisor.cpp)
target_link_libraries(opa_supervise PRIVATE Threads::Threads)
add_executable(opa_discover src/discover.cpp)
if(MINGW)
  target_link_options(opa_supervise PRIVATE -municode)
  target_link_options(opa_discover PRIVATE -municode)
endif()
if(OPA_WITH_VST3)
  include(FetchContent)
  FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.8 GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(JUCE)
  juce_add_console_app(opa_probe PRODUCT_NAME "opa_probe")
  target_sources(opa_probe PRIVATE src/probe.cpp)
  target_compile_definitions(opa_probe PRIVATE OPA_WITH_VST3=1 JUCE_PLUGINHOST_VST3=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
  target_link_libraries(opa_probe PRIVATE juce::juce_audio_processors)
  install(FILES "${juce_SOURCE_DIR}/LICENSE.md" DESTINATION . RENAME JUCE-LICENSE.md)
  if(BUILD_TESTING)
    juce_add_plugin(opa_reference
      COMPANY_NAME "OpenPluginAnalyzer"
      PLUGIN_MANUFACTURER_CODE OpaA
      PLUGIN_CODE OpaG
      FORMATS VST3
      PRODUCT_NAME "OPA Reference Gain"
      IS_SYNTH FALSE
      NEEDS_MIDI_INPUT FALSE
      NEEDS_MIDI_OUTPUT FALSE
      COPY_PLUGIN_AFTER_BUILD FALSE
      VST3_AUTO_MANIFEST FALSE)
    target_sources(opa_reference PRIVATE tests/reference_vst3.cpp)
    target_compile_definitions(opa_reference PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
    target_link_libraries(opa_reference PRIVATE juce::juce_audio_processors)
    add_test(NAME vst3_reference COMMAND ${CMAKE_COMMAND}
      "-DPROBE=$<TARGET_FILE:opa_probe>"
      "-DPLUGIN=${CMAKE_CURRENT_BINARY_DIR}/opa_reference_artefacts/$<CONFIG>/VST3/OPA Reference Gain.vst3"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_vst3.cmake")
    set_tests_properties(vst3_reference PROPERTIES TIMEOUT 75)
  endif()
else()
  add_executable(opa_probe src/probe.cpp)
endif()
target_link_libraries(opa_probe PRIVATE opa_dsp)
if(OPA_WITH_CLAP)
  include(FetchContent)
  FetchContent_Declare(clap_sdk GIT_REPOSITORY https://github.com/free-audio/clap.git GIT_TAG 1.2.5 GIT_SHALLOW TRUE SOURCE_SUBDIR unused)
  FetchContent_MakeAvailable(clap_sdk)
  add_executable(opa_clap_probe src/clap_probe.cpp)
  target_include_directories(opa_clap_probe PRIVATE "${clap_sdk_SOURCE_DIR}/include")
  target_link_libraries(opa_clap_probe PRIVATE opa_dsp Threads::Threads ${CMAKE_DL_LIBS})
  if(MINGW)
    target_link_options(opa_clap_probe PRIVATE -municode)
  endif()
  install(TARGETS opa_clap_probe RUNTIME DESTINATION bin)
  install(FILES "${clap_sdk_SOURCE_DIR}/LICENSE" DESTINATION . RENAME CLAP-LICENSE.txt)
  if(BUILD_TESTING)
    add_library(opa_reference_clap MODULE tests/reference_clap.cpp)
    target_include_directories(opa_reference_clap PRIVATE "${clap_sdk_SOURCE_DIR}/include")
    set_target_properties(opa_reference_clap PROPERTIES PREFIX "" SUFFIX ".clap")
    add_test(NAME clap_reference COMMAND ${CMAKE_COMMAND}
      "-DPROBE=$<TARGET_FILE:opa_clap_probe>"
      "-DPLUGIN=$<TARGET_FILE:opa_reference_clap>"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_clap.cmake")
    set_tests_properties(clap_reference PROPERTIES TIMEOUT 75)
  endif()
endif()
if(BUILD_TESTING)
  add_executable(opa_tests tests/dsp_tests.cpp)
  target_link_libraries(opa_tests PRIVATE opa_dsp)
  add_test(NAME dsp_accuracy COMMAND opa_tests)
  add_executable(opa_processor_tests tests/processor_tests.cpp)
  target_link_libraries(opa_processor_tests PRIVATE opa_dsp)
  add_test(NAME processor_accuracy COMMAND opa_processor_tests)
  add_test(NAME probe_reference COMMAND opa_probe --reference)
  set_tests_properties(probe_reference PROPERTIES PASS_REGULAR_EXPRESSION "gain_db=-6\\.02059991" TIMEOUT 15)
  add_executable(opa_worker_fixture tests/worker_fixture.cpp)
  target_link_libraries(opa_worker_fixture PRIVATE Threads::Threads)
  add_test(NAME worker_supervision COMMAND ${CMAKE_COMMAND}
    "-DSUPERVISOR=$<TARGET_FILE:opa_supervise>"
    "-DFIXTURE=$<TARGET_FILE:opa_worker_fixture>"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_supervisor.cmake")
  set_tests_properties(worker_supervision PROPERTIES TIMEOUT 40)
endif()
install(TARGETS opa opa_probe opa_supervise opa_discover RUNTIME DESTINATION bin)
install(FILES README.md LICENSE DESTINATION .)
