cmake_minimum_required(VERSION 3.22)

project(OpenMailStudio DESCRIPTION "Offline mail viewer, exporter and converter for Windows" LANGUAGES CXX)

option(OPENMAILSTUDIO_BUILD_GUI "Build the native Windows conversion wizard" OFF)
option(OPENMAILSTUDIO_WORKSPACE_PREVIEW "Build the read-only React/WebView2 desktop preview" OFF)
option(OPENMAILSTUDIO_STATIC_RUNTIME "Use the static MSVC runtime in all native targets" OFF)
option(OPENMAILSTUDIO_MSVC_ANALYZE "Analyze first-party translation units during this build" OFF)
option(OPENMAILSTUDIO_EXPERIMENTAL_PREVIEW "Enable the experimental offline HTML viewer (not for distribution)" OFF)
set(OPENMAILSTUDIO_WEBVIEW2_SDK_DIR "" CACHE PATH "Optional official WebView2 SDK directory")
if(OPENMAILSTUDIO_EXPERIMENTAL_PREVIEW AND (NOT WIN32 OR NOT OPENMAILSTUDIO_BUILD_GUI OR NOT OPENMAILSTUDIO_WEBVIEW2_SDK_DIR))
  message(FATAL_ERROR "Experimental preview requires Windows GUI and OPENMAILSTUDIO_WEBVIEW2_SDK_DIR")
endif()
if(MSVC AND OPENMAILSTUDIO_STATIC_RUNTIME)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
  add_compile_options(/W4 /permissive- /Zc:__cplusplus /utf-8)
  add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/guard:cf;/GS;/sdl>")
  add_link_options(/guard:cf /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /CETCOMPAT /DEPENDENTLOADFLAG:0xA00)
  if(OPENMAILSTUDIO_MSVC_ANALYZE)
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/analyze;/analyze:external-;/external:anglebrackets;/external:W0>")
  endif()
else()
  add_compile_options(-Wall -Wextra)
endif()

# The converter and its tests are versioned with the application.
set(OPENMAILSTUDIO_ENGINE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/engine")
add_subdirectory(engine EXCLUDE_FROM_ALL)

add_library(openmailstudio_msg STATIC
  src/ltp/recovery.cpp
  src/ltp/deep_recovery.cpp
  src/ltp/orphan_blocks.cpp
  src/ltp/repair_blocks.cpp
  src/msg/msg_contents_revision.cpp
  src/msg/message_export.cpp
  src/msg/eml_export.cpp
  src/msg/eml_body.cpp
  src/msg/eml_headers.cpp
  src/msg/eml_calendar.cpp
  src/msg/eml_message.cpp
  src/msg/source_text.cpp
  src/msg/body_text.cpp
  src/msg/body_html.cpp
  src/msg/body_rtf.cpp
  src/msg/rtf_html.cpp
  src/msg/mail_search.cpp
  src/msg/mail_document.cpp
  src/msg/browse.cpp
  src/msg/browse_values.cpp
  src/msg/browse_attachments.cpp
  src/msg/browse_recipients.cpp
  src/msg/browse_body.cpp
  src/msg/browse_item.cpp
  src/msg/browse_list.cpp
  src/msg/browse_images.cpp
  src/msg/browse_center.cpp
  src/msg/browse_search.cpp
  src/msg/pst_check.cpp
  src/msg/recovery_embedded.cpp
  src/msg/structured_calendar.cpp
  src/msg/browse_snapshot.cpp)
target_include_directories(openmailstudio_msg PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(openmailstudio_msg PUBLIC openmailstudio_engine_msg)
if(WIN32)
  target_sources(openmailstudio_msg PRIVATE src/msg/standalone_file.cpp src/msg/eml_read.cpp src/msg/msg_read.cpp src/msg/msg_candidate.cpp src/msg/msg_html_plain.cpp
    src/msg/msg_fields.cpp src/msg/msg_properties.cpp src/msg/msg_storage.cpp
    src/msg/msg_html_rtf.cpp src/msg/msg_meeting_rtf.cpp src/msg/msg_lzfu.cpp)
  target_link_libraries(openmailstudio_msg PRIVATE bcrypt ole32 crypt32)
endif()

add_library(openmailstudio_cli STATIC src/cli/message_export.cpp src/cli/rebuild_pst.cpp)
target_link_libraries(openmailstudio_cli PUBLIC openmailstudio_msg)
if(WIN32)
  target_link_libraries(openmailstudio_cli PRIVATE bcrypt)
endif()

add_library(openmailstudio_gui_protocol STATIC src/gui/browse_protocol.cpp src/gui/browse_response.cpp)
target_link_libraries(openmailstudio_gui_protocol PUBLIC crypt32 advapi32 shell32 ole32)
target_include_directories(openmailstudio_gui_protocol PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(openmailstudio_gui_protocol PUBLIC openmailstudio_engine_gui_protocol openmailstudio_util)
add_library(openmailstudio_workers STATIC src/cli/browse_worker.cpp src/cli/browse_preview.cpp
  src/cli/browse_reply.cpp src/cli/archive_worker.cpp)
target_link_libraries(openmailstudio_workers PUBLIC openmailstudio_cli openmailstudio_gui_protocol OpenMailStudio::Converter)
add_executable(openmailstudio-cli src/cli/main.cpp)
target_link_libraries(openmailstudio-cli PRIVATE openmailstudio_workers)

# Explicit development target only. The shipped CLI, worker and viewer do not link it.
if(WIN32)
  add_library(openmailstudio_msg_comparison STATIC EXCLUDE_FROM_ALL src/cli/msg_candidate.cpp src/cli/msg_account_supplement.cpp)
  target_link_libraries(openmailstudio_msg_comparison PUBLIC openmailstudio_msg PRIVATE ole32 crypt32)
  add_executable(openmailstudio-msg-candidate EXCLUDE_FROM_ALL src/cli/msg_candidate_main.cpp)
  target_link_libraries(openmailstudio-msg-candidate PRIVATE openmailstudio_msg_comparison)
endif()

if(OPENMAILSTUDIO_BUILD_GUI)
  if(NOT WIN32)
    message(FATAL_ERROR "The native wizard requires Windows; use OPENMAILSTUDIO_BUILD_GUI=OFF for CLI only")
  endif()
  enable_language(RC)
  add_library(openmailstudio_preview_profile STATIC src/gui/preview_profile.cpp)
  target_compile_definitions(openmailstudio_preview_profile PRIVATE UNICODE _UNICODE NOMINMAX)
  target_link_libraries(openmailstudio_preview_profile PUBLIC ole32 advapi32)
  add_library(openmailstudio_gui_controls STATIC
    src/gui/process_host.cpp src/gui/browse_host.cpp src/gui/reading_window.cpp
    src/gui/viewer.cpp src/gui/viewer_mailbox.cpp src/gui/viewer_replies.cpp
    src/gui/localization.cpp src/gui/wizard.cpp src/gui/wizard_layout.cpp
    src/gui/wizard_conversion.cpp src/gui/conversion_prompt.cpp)
  target_link_libraries(openmailstudio_gui_controls PUBLIC openmailstudio_gui_protocol comctl32 ole32 shell32 uuid PRIVATE gdiplus psapi)
  target_compile_definitions(openmailstudio_gui_controls PUBLIC UNICODE _UNICODE _WIN32_WINNT=0x0A00)
  if(OPENMAILSTUDIO_EXPERIMENTAL_PREVIEW OR OPENMAILSTUDIO_WORKSPACE_PREVIEW)
    if(OPENMAILSTUDIO_WORKSPACE_PREVIEW)
      target_sources(openmailstudio_gui_controls PRIVATE src/gui/multi_workspace.cpp src/gui/mcp/server.cpp)
      target_sources(openmailstudio_gui_controls PRIVATE src/gui/mcp/config.cpp)
      target_link_libraries(openmailstudio_gui_controls PUBLIC advapi32 comdlg32)
      target_link_libraries(openmailstudio_gui_controls PUBLIC winsqlite3)
    endif()
    add_library(openmailstudio_html_preview STATIC src/gui/offline_preview.cpp)
    target_compile_definitions(openmailstudio_html_preview PRIVATE OPENMAILSTUDIO_EXPERIMENTAL_PREVIEW UNICODE _UNICODE _WIN32_WINNT=0x0A00
      $<$<BOOL:${OPENMAILSTUDIO_EXPERIMENTAL_PREVIEW}>:OPENMAILSTUDIO_CLASSIC_HTML_PREVIEW>)
    target_include_directories(openmailstudio_html_preview PRIVATE "${OPENMAILSTUDIO_WEBVIEW2_SDK_DIR}/build/native/include")
    target_link_libraries(openmailstudio_html_preview PRIVATE openmailstudio_gui_protocol
      "${OPENMAILSTUDIO_WEBVIEW2_SDK_DIR}/build/native/x64/WebView2LoaderStatic.lib"
      openmailstudio_preview_profile shlwapi version windowscodecs)
  endif()
  add_library(openmailstudio_gui_native INTERFACE)
  if(OPENMAILSTUDIO_EXPERIMENTAL_PREVIEW)
    target_link_libraries(openmailstudio_gui_native INTERFACE openmailstudio_gui_controls openmailstudio_html_preview)
  else()
    add_library(openmailstudio_preview_stub STATIC src/gui/offline_preview.cpp)
    target_compile_definitions(openmailstudio_preview_stub PRIVATE UNICODE _UNICODE _WIN32_WINNT=0x0A00)
    target_link_libraries(openmailstudio_preview_stub PRIVATE openmailstudio_gui_protocol)
    target_link_libraries(openmailstudio_gui_native INTERFACE openmailstudio_gui_controls openmailstudio_preview_stub)
  endif()
  add_executable(openmailstudio-gui WIN32 src/gui/main.cpp resources/gui/app.rc)
  target_link_libraries(openmailstudio-gui PRIVATE openmailstudio_gui_native)
  target_include_directories(openmailstudio-gui PRIVATE resources/gui)
  target_link_options(openmailstudio-gui PRIVATE /MANIFEST:NO)
  add_dependencies(openmailstudio-gui openmailstudio-cli)
endif()

add_executable(ostinfo "${OPENMAILSTUDIO_ENGINE_DIR}/src/cli/ostinfo.cpp")
target_link_libraries(ostinfo PRIVATE openmailstudio_engine_cli)

if(OPENMAILSTUDIO_WORKSPACE_PREVIEW)
  if(NOT WIN32 OR NOT OPENMAILSTUDIO_BUILD_GUI OR NOT OPENMAILSTUDIO_WEBVIEW2_SDK_DIR)
    message(FATAL_ERROR "Workspace preview requires Windows GUI and a local WebView2 SDK")
  endif()
  find_program(WORKSPACE_NODE node REQUIRED)
  set(WORKSPACE_UI "${CMAKE_CURRENT_SOURCE_DIR}/frontend")
  set(WORKSPACE_ASSETS "${CMAKE_CURRENT_BINARY_DIR}/workspace-ui")
  file(MAKE_DIRECTORY "${WORKSPACE_ASSETS}")
  configure_file(src/gui/workspace_assets.rc.in "${WORKSPACE_ASSETS}/assets.template" @ONLY)
  file(GLOB WORKSPACE_SOURCES LIST_DIRECTORIES false CONFIGURE_DEPENDS "${WORKSPACE_UI}/src/*")
  add_custom_command(OUTPUT "${WORKSPACE_ASSETS}/assets.rc"
    BYPRODUCTS "${WORKSPACE_ASSETS}/openmailstudio-version.rcinc" "${WORKSPACE_ASSETS}/mcp-version.h"
               "${WORKSPACE_ASSETS}/OpenMailStudio-NOTICES.txt"
    COMMAND "${WORKSPACE_NODE}" "${WORKSPACE_UI}/build.mjs" --desktop "${WORKSPACE_ASSETS}" "${OPENMAILSTUDIO_WEBVIEW2_SDK_DIR}"
    COMMAND "${CMAKE_COMMAND}" -E copy "${WORKSPACE_ASSETS}/assets.template" "${WORKSPACE_ASSETS}/assets.rc"
    DEPENDS ${WORKSPACE_SOURCES} "${WORKSPACE_UI}/index.html" "${WORKSPACE_UI}/build.mjs"
            "${WORKSPACE_UI}/package-lock.json" "${WORKSPACE_UI}/package.json" "${WORKSPACE_UI}/notices.mjs"
            "${CMAKE_CURRENT_SOURCE_DIR}/third_party/tomlplusplus/LICENSE" "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE"
            "${OPENMAILSTUDIO_WEBVIEW2_SDK_DIR}/LICENSE.txt" "${OPENMAILSTUDIO_WEBVIEW2_SDK_DIR}/NOTICE.txt"
            "${OPENMAILSTUDIO_WEBVIEW2_SDK_DIR}/Microsoft.Web.WebView2.nuspec"
            licenses/fluent-system-icons-2.0.347-LICENSE.txt licenses/html-character-data-NOTICES.txt resources/gui/catalogs.json
            resources/OpenMailStudio/about-128.png store/windows/AppxManifest.xml "${WORKSPACE_ASSETS}/assets.template"
    VERBATIM)
  # Only the workspace uses the isolated HTML reader here. The classic wizard keeps
  # its own OPENMAILSTUDIO_EXPERIMENTAL_PREVIEW setting.
  add_library(openmailstudio_workspace_files STATIC src/gui/workspace_shell_files.cpp
    src/gui/pdf_attachments.cpp src/gui/workspace_ocr.cpp)
  target_include_directories(openmailstudio_workspace_files PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
  target_compile_definitions(openmailstudio_workspace_files PRIVATE UNICODE _UNICODE NOMINMAX)
  # Keep absolute build paths out of Release HRESULT diagnostics. Propagate the
  # same C++/WinRT setting to the Store host and both OCR implementations.
  target_compile_definitions(openmailstudio_workspace_files PUBLIC "$<$<CONFIG:Release>:WINRT_NO_SOURCE_LOCATION>")
  target_link_libraries(openmailstudio_workspace_files PUBLIC openmailstudio_util openmailstudio_preview_profile shell32 shlwapi windowscodecs crypt32 windowsapp)
  add_custom_target(workspace_assets DEPENDS "${WORKSPACE_ASSETS}/assets.rc")
  add_dependencies(openmailstudio_gui_controls workspace_assets)
  target_sources(openmailstudio_gui_controls PRIVATE
    src/gui/workspace_requests.cpp src/gui/workspace_replies.cpp
    src/gui/workspace_dashboard.cpp src/gui/workspace_dialogs.cpp src/gui/workspace_pdf.cpp)
  set_property(SOURCE src/gui/mcp/server.cpp APPEND PROPERTY INCLUDE_DIRECTORIES "${WORKSPACE_ASSETS}")
  add_library(openmailstudio_webview_runtime STATIC src/gui/webview_runtime.cpp)
  target_compile_definitions(openmailstudio_webview_runtime PRIVATE NOMINMAX)
  target_include_directories(openmailstudio_webview_runtime PRIVATE "${OPENMAILSTUDIO_WEBVIEW2_SDK_DIR}/build/native/include")
  target_link_libraries(openmailstudio_webview_runtime PUBLIC openmailstudio_gui_controls
    PRIVATE "${OPENMAILSTUDIO_WEBVIEW2_SDK_DIR}/build/native/x64/WebView2LoaderStatic.lib")
  foreach(workspace_target IN ITEMS openmailstudio-workspace OpenMailStudio)
  add_executable(${workspace_target} WIN32 src/gui/workspace_host.cpp
    src/gui/workspace_webview.cpp
    resources/OpenMailStudio/icon.rc resources/OpenMailStudio/workspace.manifest "${WORKSPACE_ASSETS}/assets.rc")
  add_dependencies(${workspace_target} workspace_assets)
  target_include_directories(${workspace_target} PRIVATE resources/OpenMailStudio "${OPENMAILSTUDIO_WEBVIEW2_SDK_DIR}/build/native/include")
  target_link_libraries(${workspace_target} PRIVATE openmailstudio_gui_controls openmailstudio_html_preview openmailstudio_workspace_files openmailstudio_workers openmailstudio_webview_runtime
    "${OPENMAILSTUDIO_WEBVIEW2_SDK_DIR}/build/native/x64/WebView2LoaderStatic.lib" shlwapi comdlg32 version)
  add_custom_command(TARGET ${workspace_target} POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${WORKSPACE_ASSETS}/OpenMailStudio-NOTICES.txt" "$<TARGET_FILE_DIR:${workspace_target}>/OpenMailStudio-NOTICES.txt"
    VERBATIM)
  endforeach()
  # Each target opts in separately. Only the WinRT projection is generated at build time.
  option(OPENMAILSTUDIO_ONEOCR_PREVIEW "Use the installed Snipping Tool provider in the preview" OFF)
  option(OPENMAILSTUDIO_ONEOCR_STORE "Use the installed Snipping Tool provider in the Store app" OFF)
  if(OPENMAILSTUDIO_ONEOCR_PREVIEW OR OPENMAILSTUDIO_ONEOCR_STORE)
    execute_process(COMMAND powershell.exe -NoProfile -NonInteractive -Command
      "(Get-AppxPackage Microsoft.ScreenSketch).InstallLocation"
      OUTPUT_VARIABLE screensketch OUTPUT_STRIP_TRAILING_WHITESPACE)
    set(vision_winmd "${screensketch}/SnippingTool/SnippingTool.Vision.winmd")
    if(NOT EXISTS "${vision_winmd}")
      message(FATAL_ERROR "OneOCR builds require SnippingTool.Vision.winmd on the build PC")
    endif()
    set(vision_dir "${CMAKE_CURRENT_BINARY_DIR}/vision-projection")
    set(vision_header "${vision_dir}/winrt/SnippingTool.Vision.h")
    add_custom_command(OUTPUT "${vision_header}"
      COMMAND cppwinrt.exe -input "${vision_winmd}" -reference sdk -include SnippingTool.Vision
              -output "${vision_dir}"
      DEPENDS "${vision_winmd}" VERBATIM)
    add_library(openmailstudio_oneocr STATIC src/gui/workspace_oneocr.cpp "${vision_header}")
    target_include_directories(openmailstudio_oneocr PRIVATE "${vision_dir}" "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_definitions(openmailstudio_oneocr PRIVATE UNICODE _UNICODE NOMINMAX)
    target_link_libraries(openmailstudio_oneocr PUBLIC openmailstudio_workspace_files)
    if(OPENMAILSTUDIO_ONEOCR_PREVIEW)
      target_link_libraries(openmailstudio-workspace PRIVATE openmailstudio_oneocr)
      target_compile_definitions(openmailstudio-workspace PRIVATE OPENMAILSTUDIO_ONEOCR_ENABLED)
    endif()
    if(OPENMAILSTUDIO_ONEOCR_STORE)
      target_link_libraries(OpenMailStudio PRIVATE openmailstudio_oneocr)
      target_compile_definitions(OpenMailStudio PRIVATE OPENMAILSTUDIO_ONEOCR_ENABLED)
    endif()
  endif()
  add_executable(store_media_host WIN32 EXCLUDE_FROM_ALL tests/tools/store_media_host.cpp
    src/gui/workspace_webview.cpp
    resources/OpenMailStudio/icon.rc resources/OpenMailStudio/workspace.manifest "${WORKSPACE_ASSETS}/assets.rc")
  add_dependencies(store_media_host workspace_assets)
  target_include_directories(store_media_host PRIVATE src/gui resources/OpenMailStudio "${OPENMAILSTUDIO_WEBVIEW2_SDK_DIR}/build/native/include")
  target_link_libraries(store_media_host PRIVATE openmailstudio_gui_controls openmailstudio_html_preview openmailstudio_workspace_files openmailstudio_workers openmailstudio_webview_runtime
    "${OPENMAILSTUDIO_WEBVIEW2_SDK_DIR}/build/native/x64/WebView2LoaderStatic.lib" shlwapi comdlg32 version)
  target_compile_definitions(OpenMailStudio PRIVATE OPENMAILSTUDIO_RELEASE)
  target_link_libraries(OpenMailStudio PRIVATE windowsapp)
  set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT OpenMailStudio)
endif()

# ostinfo --ndb reports peak RSS, which needs the process memory counters API.
if(WIN32)
  target_link_libraries(ostinfo PRIVATE psapi)
  target_link_libraries(openmailstudio-cli PRIVATE psapi)
endif()

include(CTest)
if(BUILD_TESTING)
  add_subdirectory(tests)
endif()

# Optional synthetic-only B3 laboratory. No SDK download, runtime installation, or shipping
# dependency is implied. Supply a separately obtained official WebView2 NuGet SDK directory.
if(WIN32 AND OPENMAILSTUDIO_BUILD_GUI AND OPENMAILSTUDIO_WEBVIEW2_SDK_DIR)
  add_executable(preview_webview_experiment tests/tools/preview_webview_experiment.cpp)
  target_include_directories(preview_webview_experiment PRIVATE "${OPENMAILSTUDIO_WEBVIEW2_SDK_DIR}/build/native/include")
  target_compile_definitions(preview_webview_experiment PRIVATE UNICODE _UNICODE NOMINMAX)
  target_link_libraries(preview_webview_experiment PRIVATE
    "${OPENMAILSTUDIO_WEBVIEW2_SDK_DIR}/build/native/x64/WebView2LoaderStatic.lib"
    openmailstudio_msg openmailstudio_preview_profile ole32 shlwapi user32 version psapi)
endif()





# Project-authored audits; external libpff is supplied separately to Python/tools.
option(OPENMAILSTUDIO_BUILD_AUDIT_TOOLS "Build independent reference/content audit executables" OFF)
if(WIN32 AND OPENMAILSTUDIO_BUILD_AUDIT_TOOLS)
  add_executable(verify_pst_refs "${OPENMAILSTUDIO_ENGINE_DIR}/tests/tools/verify_pst_refs.cpp")
  target_link_libraries(verify_pst_refs PRIVATE openmailstudio_ltp)
  add_executable(mapped_content_compare tests/tools/mapped_content_compare.cpp)
  target_link_libraries(mapped_content_compare PRIVATE openmailstudio_msg)
endif()
