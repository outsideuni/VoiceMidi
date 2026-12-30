cmake_minimum_required(VERSION 3.25)
project(VoiceMidi CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

set(SDK ${CMAKE_SOURCE_DIR}/tools/vst3sdk)
file(GLOB ORT_DIR ${CMAKE_SOURCE_DIR}/tools/onnxruntime-win-x64-*/onnxruntime-win-x64-*)
set(PS ${SDK}/public.sdk/source)

add_compile_definitions(UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00
  $<IF:$<CONFIG:Debug>,DEVELOPMENT=1,RELEASE=1>)
add_link_options(-static)

file(GLOB BASE ${SDK}/base/source/*.cpp ${SDK}/base/thread/source/*.cpp ${SDK}/pluginterfaces/base/*.cpp)
add_library(sdk STATIC ${BASE}
  ${PS}/common/commoniids.cpp ${PS}/common/pluginview.cpp ${PS}/common/memorystream.cpp ${PS}/common/commonstringconvert.cpp ${PS}/common/threadchecker_win32.cpp ${PS}/vst/utility/stringconvert.cpp
  ${PS}/vst/vstinitiids.cpp ${PS}/vst/vstbus.cpp ${PS}/vst/vstparameters.cpp ${PS}/vst/vstcomponentbase.cpp)
target_include_directories(sdk PUBLIC ${SDK})
target_link_libraries(sdk PUBLIC ole32 oleaut32 uuid shell32)

add_library(detection STATIC src/detection.cpp src/midi.cpp src/key.cpp src/live.cpp)
target_include_directories(detection PUBLIC src)
target_include_directories(detection SYSTEM PRIVATE ${ORT_DIR}/include)
target_compile_options(detection PRIVATE -Wall -Wextra)

add_library(plugin MODULE src/plugin.cpp src/window.cpp
  ${PS}/vst/vstsinglecomponenteffect.cpp ${PS}/main/pluginfactory.cpp ${PS}/main/dllmain.cpp ${PS}/main/moduleinit.cpp)
target_link_libraries(plugin PRIVATE sdk detection d2d1 dwrite ole32 uuid shell32 user32 gdi32)
target_link_options(plugin PRIVATE ${CMAKE_SOURCE_DIR}/src/plugin.def)
set(BUNDLE "${CMAKE_BINARY_DIR}/VoiceMidi.vst3/Contents")
set_target_properties(plugin PROPERTIES PREFIX "" OUTPUT_NAME "VoiceMidi" SUFFIX ".vst3"
  LIBRARY_OUTPUT_DIRECTORY "${BUNDLE}/x86_64-win")
add_custom_command(TARGET plugin POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${ORT_DIR}/lib/onnxruntime.dll "${BUNDLE}/x86_64-win/"
  COMMAND ${CMAKE_COMMAND} -E make_directory "${BUNDLE}/Resources"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_SOURCE_DIR}/model/nmp.onnx ${CMAKE_SOURCE_DIR}/LICENSES.txt "${BUNDLE}/Resources/"
  VERBATIM)

add_executable(notes_test test/notes_test.cpp)
target_link_options(notes_test PRIVATE -municode)
target_link_libraries(notes_test PRIVATE detection)

add_executable(live_test test/live_test.cpp)
target_link_libraries(live_test PRIVATE detection)

add_executable(plugin_test test/plugin_test.cpp ${PS}/vst/hosting/eventlist.cpp ${PS}/vst/hosting/hostclasses.cpp ${PS}/vst/hosting/pluginterfacesupport.cpp)
target_link_options(plugin_test PRIVATE -municode)
target_link_libraries(plugin_test PRIVATE sdk detection user32 gdi32)

# Makes the short explainer for the project page (needs ffmpeg)
add_executable(explainer EXCLUDE_FROM_ALL test/explainer.cpp ${PS}/vst/hosting/eventlist.cpp ${PS}/vst/hosting/hostclasses.cpp ${PS}/vst/hosting/pluginterfacesupport.cpp)
target_link_options(explainer PRIVATE -municode)
target_link_libraries(explainer PRIVATE sdk detection user32 gdi32 gdiplus)

# Validator by Steinberg
file(GLOB VALIDATOR ${SDK}/public.sdk/samples/vst-hosting/validator/source/*.cpp ${PS}/vst/testsuite/*.cpp
  ${PS}/vst/testsuite/*/*.cpp ${PS}/vst/hosting/test/*.cpp)
add_executable(validator EXCLUDE_FROM_ALL ${VALIDATOR} ${PS}/vst/vstpresetfile.cpp ${PS}/vst/moduleinfo/moduleinfoparser.cpp ${PS}/vst/utility/testing.cpp
  ${PS}/main/moduleinit.cpp ${PS}/vst/hosting/module.cpp ${PS}/vst/hosting/module_win32.cpp ${PS}/vst/hosting/plugprovider.cpp
  ${PS}/vst/hosting/connectionproxy.cpp ${PS}/vst/hosting/eventlist.cpp ${PS}/vst/hosting/hostclasses.cpp
  ${PS}/vst/hosting/parameterchanges.cpp ${PS}/vst/hosting/pluginterfacesupport.cpp ${PS}/vst/hosting/processdata.cpp)
target_link_libraries(validator PRIVATE sdk)
target_link_options(validator PRIVATE -municode)
