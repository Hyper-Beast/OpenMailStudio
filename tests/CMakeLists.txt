find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)
if(TARGET ost2pst-workspace)
  add_executable(workspace_results_test unit/workspace_results_test.cpp)
  target_link_libraries(workspace_results_test PRIVATE ost2pst_gui_controls)
  add_test(NAME workspace_results_test COMMAND workspace_results_test)
  add_executable(workspace_driver workspace_driver.cpp)
  target_link_libraries(workspace_driver PRIVATE ost2pst_gui_controls)
  add_test(NAME multi_workspace COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/multi_workspace.py" "$<TARGET_FILE:workspace_driver>" "$<TARGET_FILE:ost2pst-workspace>" "$<TARGET_FILE:cli_fixture_builder>")
  add_test(NAME workspace_sources COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/workspace_sources.py" "$<TARGET_FILE:ost2pst-workspace>" "$<TARGET_FILE:cli_fixture_builder>")
  add_executable(archive_fault_driver archive_fault_driver.cpp)
  target_link_libraries(archive_fault_driver PRIVATE ost2pst_gui_controls ost2pst_engine)
  add_test(NAME archive_faults COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/archive_faults.py"
    "$<TARGET_FILE:ost2pst-workspace>" "$<TARGET_FILE:archive_fault_driver>" "$<TARGET_FILE:cli_fixture_builder>")
  set_tests_properties(archive_faults PROPERTIES TIMEOUT 120)
  add_test(NAME archive_worker COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/archive_worker_test.py" "$<TARGET_FILE:ost2pst-workspace>" "$<TARGET_FILE:cli_fixture_builder>")
  add_test(NAME mcp_stdio COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/mcp_test.py" "$<TARGET_FILE:ost2pst-workspace>" "$<TARGET_FILE:cli_fixture_builder>")
  set_tests_properties(mcp_stdio PROPERTIES TIMEOUT 180)
  add_executable(mcp_export_driver mcp_export_driver.cpp)
  target_include_directories(mcp_export_driver PRIVATE ../src/gui)
  target_link_libraries(mcp_export_driver PRIVATE ost2pst_gui_controls ost2pst_engine)
  add_test(NAME mcp_export_checks COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/mcp_test.py"
    - "$<TARGET_FILE:cli_fixture_builder>" "$<TARGET_FILE:mcp_export_driver>")
  add_test(NAME long_export_test COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/long_export_test.py"
    "$<TARGET_FILE:ost2pst-workspace>" "$<TARGET_FILE:cli_fixture_builder>")
  set_tests_properties(long_export_test PROPERTIES TIMEOUT 90)
  add_executable(export_fault_driver export_fault_driver.cpp)
  target_link_libraries(export_fault_driver PRIVATE ost2pst_gui_controls ost2pst_engine)
  add_test(NAME export_faults COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/export_faults.py"
    "$<TARGET_FILE:ost2pst-workspace>" "$<TARGET_FILE:export_fault_driver>" "$<TARGET_FILE:cli_fixture_builder>")
  set_tests_properties(export_faults PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE)
  add_test(NAME mcp_tokens COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/mcp_tokens.py" "$<TARGET_FILE:ost2pst-workspace>" "$<TARGET_FILE:cli_fixture_builder>")
  set_tests_properties(mcp_tokens PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE)
  add_executable(mcp_config_driver mcp_config.cpp)
  add_test(NAME mcp_history COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/mcp_history.py" "$<TARGET_FILE:ost2pst-workspace>" "$<TARGET_FILE:mcp_config_driver>" "$<TARGET_FILE:cli_fixture_builder>")
  set_tests_properties(mcp_history PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE)
  add_test(NAME free_features COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/free_features.py"
    "$<TARGET_FILE:ost2pst-workspace>" "$<TARGET_FILE:cli_fixture_builder>" "$<TARGET_FILE:OpenMailStudio>")
  set_tests_properties(free_features PROPERTIES RUN_SERIAL TRUE TIMEOUT 120)
  target_include_directories(mcp_config_driver PRIVATE ../src/gui)
  target_link_libraries(mcp_config_driver PRIVATE ost2pst_gui_controls)
  add_test(NAME mcp_config COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/mcp_config.py" "$<TARGET_FILE:mcp_config_driver>")
  add_test(NAME mcp_upgrade COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/mcp_upgrade.py"
    "$<TARGET_FILE:ost2pst-workspace>" "$<TARGET_FILE:mcp_config_driver>" "$<TARGET_FILE:cli_fixture_builder>")
  set_tests_properties(mcp_upgrade PROPERTIES TIMEOUT 90)
  # MCP split/merge invokes the same archive worker and shares the destination volume.
  set_tests_properties(archive_worker archive_faults multi_workspace mcp_stdio long_export_test
    PROPERTIES RESOURCE_LOCK archive_volume)
endif()
if(WIN32)
  add_executable(store_media_fixture EXCLUDE_FROM_ALL tools/store_media_fixture.cpp)
  target_link_libraries(store_media_fixture PRIVATE ost2pst_writer)
endif()
set(OST2PST_FIXTURE_DIR "${CMAKE_CURRENT_BINARY_DIR}/fixtures")
set(OST2PST_GOLDEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/golden")
execute_process(COMMAND "${Python3_EXECUTABLE}" "${OPENMAILSTUDIO_OST2PST_SOURCE}/tests/tools/generate_fixtures.py"
  "${CMAKE_CURRENT_BINARY_DIR}" RESULT_VARIABLE fixture_result)
if(NOT fixture_result EQUAL 0)
  message(FATAL_ERROR "Synthetic fixture generation failed")
endif()
option(OST2PST_EXTERNAL_GATE_TESTS "Run gate fault injection (requires separately built libpff)" OFF)

# Paths reach tests through a generated header: -DFOO="path" quoting on MSVC is a footgun.
configure_file("${OPENMAILSTUDIO_OST2PST_SOURCE}/tests/paths.h.in"
  "${CMAKE_CURRENT_BINARY_DIR}/generated/test_paths.h" @ONLY)

function(ost2pst_add_unit_test name)
  add_executable(${name} "unit/${name}.cpp")
  # OpenMailStudio-specific tests also have access to the local test helpers.
  target_link_libraries(${name} PRIVATE ost2pst_ndb ${ARGN})
  target_include_directories(${name} PRIVATE
    "${PROJECT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_BINARY_DIR}/generated"
    "${CMAKE_CURRENT_SOURCE_DIR}/unit")
  add_test(NAME ${name} COMMAND ${name})
endfunction()

function(ost2pst_add_shared_unit_test name)
  add_executable(${name} "${OPENMAILSTUDIO_OST2PST_SOURCE}/tests/unit/${name}.cpp")
  target_link_libraries(${name} PRIVATE ost2pst_ndb ${ARGN})
  target_include_directories(${name} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
  add_test(NAME ${name} COMMAND ${name})
endfunction()

ost2pst_add_unit_test(crc_test)
ost2pst_add_shared_unit_test(sha256_test)
ost2pst_add_unit_test(source_catalog_test ost2pst_msg)
if(WIN32)
  ost2pst_add_unit_test(archive_calendar_test)
  ost2pst_add_unit_test(standalone_msg_test openmailstudio_msg)
endif()
ost2pst_add_shared_unit_test(inflate_test)
ost2pst_add_shared_unit_test(sig_test)
ost2pst_add_unit_test(header_test)
ost2pst_add_unit_test(trailer_test)
ost2pst_add_shared_unit_test(golden_test)
ost2pst_add_shared_unit_test(file_reader_test)
ost2pst_add_shared_unit_test(file_identity_test)
ost2pst_add_shared_unit_test(file_writer_test)
ost2pst_add_shared_unit_test(value_spool_test)
ost2pst_add_shared_unit_test(workspace_test)
ost2pst_add_unit_test(attachment_test openmailstudio_msg)

# M1: the NDB reader and the index every later layer resolves BIDs through.
ost2pst_add_shared_unit_test(bbt_index_test)
ost2pst_add_unit_test(ndb_reader_test)

# M2: the LTP layer's own tests.
ost2pst_add_shared_unit_test(ltp_hn_test ost2pst_ltp)
ost2pst_add_shared_unit_test(ltp_hn_block_test ost2pst_ltp)
ost2pst_add_shared_unit_test(ltp_multi_block_test ost2pst_ltp)
ost2pst_add_shared_unit_test(ltp_data_tree_test ost2pst_ltp)
ost2pst_add_shared_unit_test(ltp_bth_test ost2pst_ltp)
ost2pst_add_shared_unit_test(ltp_pc_test ost2pst_ltp)
ost2pst_add_shared_unit_test(ltp_tc_test ost2pst_ltp)
ost2pst_add_shared_unit_test(ltp_nid_map_test ost2pst_ltp)
ost2pst_add_shared_unit_test(ltp_node_value_test ost2pst_ltp)
ost2pst_add_unit_test(ltp_name_id_test ost2pst_ltp)
ost2pst_add_shared_unit_test(ltp_smq_test ost2pst_ltp)
ost2pst_add_shared_unit_test(ltp_ltp_read_test ost2pst_ltp)
ost2pst_add_shared_unit_test(ltp_findings_test ost2pst_ltp)

# M3: the Messaging layer's own tests.
ost2pst_add_shared_unit_test(msg_node_class_test openmailstudio_msg)
ost2pst_add_shared_unit_test(msg_inventory_test openmailstudio_msg)
ost2pst_add_shared_unit_test(msg_subset_test openmailstudio_msg)
ost2pst_add_unit_test(msg_mailbox_test openmailstudio_msg)
ost2pst_add_unit_test(browse_session_test openmailstudio_msg)
ost2pst_add_unit_test(center_cancel_test ost2pst_engine)
if(WIN32)
  ost2pst_add_unit_test(browse_sort_budget_test openmailstudio_msg)
endif()
if(WIN32 AND OST2PST_WORKSPACE_PREVIEW)
  add_executable(webview_runtime_test unit/webview_runtime_test.cpp "${PROJECT_SOURCE_DIR}/resources/gui/app.rc")
  target_include_directories(webview_runtime_test PRIVATE "${PROJECT_SOURCE_DIR}/resources/gui")
  target_link_libraries(webview_runtime_test PRIVATE ost2pst_webview_runtime)
  target_link_options(webview_runtime_test PRIVATE /MANIFEST:NO)
  add_test(NAME webview_runtime_test COMMAND webview_runtime_test "${PROJECT_BINARY_DIR}/runtime-evidence")
  set_tests_properties(webview_runtime_test PROPERTIES TIMEOUT 45 RUN_SERIAL TRUE)
  add_test(NAME center_failures COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/center_failures.py"
    "$<TARGET_FILE:cli_fixture_builder>" "$<TARGET_FILE:ost2pst-workspace>")
  add_test(NAME center_sources COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/center_sources.py"
    "$<TARGET_FILE:cli_fixture_builder>" "$<TARGET_FILE:ost2pst-workspace>")
  add_test(NAME center_export COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/center_export.py"
    "$<TARGET_FILE:cli_fixture_builder>" "$<TARGET_FILE:ost2pst-workspace>")
  add_test(NAME center_worker COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/center_worker.py"
    "$<TARGET_FILE:cli_fixture_builder>" "$<TARGET_FILE:ost2pst-workspace>")
  add_test(NAME center_fixture COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/center_fixture.py"
    "$<TARGET_FILE:cli_fixture_builder>" "$<TARGET_FILE:ost2pst-workspace>")
endif()
ost2pst_add_unit_test(structured_calendar_test openmailstudio_msg)
ost2pst_add_unit_test(group_members_test openmailstudio_msg)
ost2pst_add_unit_test(body_text_test openmailstudio_msg)
ost2pst_add_unit_test(preview_document_test openmailstudio_msg)
ost2pst_add_unit_test(mail_search_test openmailstudio_msg)
ost2pst_add_unit_test(eml_export_unit_test openmailstudio_msg)
ost2pst_add_unit_test(eml_export_view_test openmailstudio_msg)
add_executable(browse_fixture_builder browse_fixture_builder.cpp)
target_link_libraries(browse_fixture_builder PRIVATE openmailstudio_msg)
option(OST2PST_TEST_MSG_CANDIDATE "Run developer-only MSG tests (requires Python olefile 0.47)" OFF)
if(WIN32 AND OST2PST_TEST_MSG_CANDIDATE)
  target_compile_definitions(ost2pst PRIVATE OST2PST_MSG_COMPARISON_BUILD)
  target_link_libraries(ost2pst PRIVATE ost2pst_msg_comparison)
  ost2pst_add_unit_test(msg_export_contents_revision_test openmailstudio_msg)
  ost2pst_add_unit_test(msg_account_supplement_test ost2pst_msg_comparison crypt32)
  # Exercise the same MSG writer objects that ship in openmailstudio_msg.
  ost2pst_add_unit_test(msg_export_object_fields_test openmailstudio_msg ole32)
  set_property(TARGET ost2pst-msg-candidate PROPERTY EXCLUDE_FROM_ALL FALSE)
  add_executable(msg_rtf_html_probe tools/msg_rtf_html_probe.cpp)
  add_executable(msg_html_plain_probe tools/msg_html_plain_probe.cpp "${PROJECT_SOURCE_DIR}/src/msg/msg_html_plain.cpp")
  target_include_directories(msg_html_plain_probe PRIVATE "${PROJECT_SOURCE_DIR}/src/msg")
  target_sources(msg_html_plain_probe PRIVATE "${PROJECT_SOURCE_DIR}/src/msg/msg_html_rtf.cpp" "${PROJECT_SOURCE_DIR}/src/msg/msg_lzfu.cpp")
  target_link_libraries(msg_html_plain_probe PRIVATE openmailstudio_msg)
  target_include_directories(msg_rtf_html_probe PRIVATE "${PROJECT_SOURCE_DIR}/src/msg")
  target_link_libraries(msg_rtf_html_probe PRIVATE openmailstudio_msg)
  add_test(NAME msg_export_candidate_test COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/msg_candidate_test.py" "$<TARGET_FILE:ost2pst-msg-candidate>"
    "$<TARGET_FILE:browse_fixture_builder>" "$<TARGET_FILE:msg_rtf_html_probe>" "$<TARGET_FILE:ost2pst>")
endif()
ost2pst_add_unit_test(browse_protocol_test openmailstudio_gui_protocol)
add_test(NAME browse_worker_test COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/browse_worker_test.py"
  --worker "$<TARGET_FILE:ost2pst>" --fixture-builder "$<TARGET_FILE:browse_fixture_builder>")
set_tests_properties(browse_worker_test PROPERTIES TIMEOUT 90)
add_test(NAME mail_search_worker_test COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/mail_search_worker_test.py"
  --worker "$<TARGET_FILE:ost2pst>" --fixture-builder "$<TARGET_FILE:browse_fixture_builder>")
set_tests_properties(mail_search_worker_test PROPERTIES TIMEOUT 90)
add_test(NAME preview_worker_test COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/preview_worker_test.py"
  --worker "$<TARGET_FILE:ost2pst>" --fixture-builder "$<TARGET_FILE:browse_fixture_builder>")
set_tests_properties(preview_worker_test PROPERTIES TIMEOUT 90)
add_test(NAME viewer_budget_worker_test COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/viewer_budget_worker_test.py"
  --worker "$<TARGET_FILE:ost2pst>" --fixture-builder "$<TARGET_FILE:browse_fixture_builder>")
set_tests_properties(viewer_budget_worker_test PROPERTIES TIMEOUT 90)
add_test(NAME eml_export_test COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/eml_export_test.py"
  --worker "$<TARGET_FILE:ost2pst>" --fixture-builder "$<TARGET_FILE:browse_fixture_builder>")
set_tests_properties(eml_export_test PROPERTIES TIMEOUT 180 RUN_SERIAL TRUE)
add_test(NAME eml_calendar_test COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/eml_calendar_test.py"
  --unit "$<TARGET_FILE:eml_export_unit_test>")
set_tests_properties(eml_calendar_test PROPERTIES TIMEOUT 60)
ost2pst_add_unit_test(viewer_ime_gate_test openmailstudio_gui_protocol)
ost2pst_add_shared_unit_test(msg_outcome_test openmailstudio_msg)
ost2pst_add_unit_test(conversion_regressions_test openmailstudio_msg)
# Includes a synthetic BBT just above the former 128 MiB ceiling.
set_tests_properties(conversion_regressions_test PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE)

# M4: the writer's own components, each checked through the reader that has to accept its bytes.
ost2pst_add_shared_unit_test(writer_heap_test ost2pst_writer)
ost2pst_add_shared_unit_test(writer_pc_test ost2pst_writer)
ost2pst_add_shared_unit_test(writer_tc_test ost2pst_writer)
ost2pst_add_unit_test(writer_empty_pst_test ost2pst_writer)
ost2pst_add_shared_unit_test(writer_store_test ost2pst_writer)
ost2pst_add_shared_unit_test(writer_streaming_test ost2pst_writer)
ost2pst_add_unit_test(writer_staging_journal_test ost2pst_writer)
ost2pst_add_shared_unit_test(writer_staging_manifest_test ost2pst_writer)
if(WIN32)
  ost2pst_add_unit_test(workspace_attachment_test openmailstudio_cli)
  if(TARGET ost2pst_workspace_files)
    ost2pst_add_unit_test(pdf_attachments_test ost2pst_workspace_files)
    target_compile_definitions(pdf_attachments_test PRIVATE NOMINMAX)
    target_link_libraries(workspace_attachment_test PRIVATE ost2pst_workspace_files)
    target_compile_definitions(workspace_attachment_test PRIVATE TEST_ATTACHMENT_SHELL NOMINMAX)
  endif()
  ost2pst_add_shared_unit_test(writer_publication_test ost2pst_writer)
  ost2pst_add_unit_test(writer_staging_process_test ost2pst_writer)
  ost2pst_add_unit_test(writer_staging_workspace_test ost2pst_writer)
  ost2pst_add_shared_unit_test(full_conversion_process_test OST2PST::Converter)
  set_tests_properties(full_conversion_process_test PROPERTIES TIMEOUT 180)
endif()
add_executable(gui_protocol_test unit/gui_protocol_test.cpp)
target_link_libraries(gui_protocol_test PRIVATE openmailstudio_gui_protocol)
add_test(NAME gui_protocol_test COMMAND gui_protocol_test)
# M5: the content build checked against the readers that have to accept its bytes.
ost2pst_add_shared_unit_test(writer_content_test ost2pst_writer)
ost2pst_add_unit_test(writer_item_plan_test openmailstudio_msg)
ost2pst_add_unit_test(writer_staged_plan_test ost2pst_writer)

# W3: the CLI's own file handling, checked by running the built executable against real files.
ost2pst_add_unit_test(writer_cli_test ost2pst_writer openmailstudio_msg)
target_compile_definitions(writer_cli_test PRIVATE OST2PST_OST2PST_EXE="$<TARGET_FILE:ost2pst>")
add_dependencies(writer_cli_test ost2pst)

# The CLI's own verdict: this test runs ostinfo as a child process, so it needs the built executable's
# path and has to be built after it.
ost2pst_add_shared_unit_test(cli_inventory_test)
target_compile_definitions(cli_inventory_test PRIVATE OST2PST_OSTINFO_EXE="$<TARGET_FILE:ostinfo>")
add_dependencies(cli_inventory_test ostinfo)

add_executable(cli_fixture_builder cli_fixture_builder.cpp)
target_link_libraries(cli_fixture_builder PRIVATE ost2pst_writer openmailstudio_msg)
add_executable(shared_cli_fixture_builder "${OPENMAILSTUDIO_OST2PST_SOURCE}/tests/cli_fixture_builder.cpp")
target_link_libraries(shared_cli_fixture_builder PRIVATE ost2pst_msg)
add_test(NAME pst_consistency_test COMMAND "${Python3_EXECUTABLE}"
  "${OPENMAILSTUDIO_OST2PST_SOURCE}/tests/pst_consistency_test.py"
  "$<TARGET_FILE:ost2pst>" "$<TARGET_FILE:shared_cli_fixture_builder>")
set_tests_properties(pst_consistency_test PROPERTIES TIMEOUT 90)
add_test(NAME attachment_metadata_test COMMAND "${Python3_EXECUTABLE}"
  "${OPENMAILSTUDIO_OST2PST_SOURCE}/tests/attachment_metadata_test.py"
  "$<TARGET_FILE:ost2pst>" "$<TARGET_FILE:shared_cli_fixture_builder>" 0)
if(WIN32)
  add_executable(rebuild_check_driver rebuild_check_driver.cpp)
  target_link_libraries(rebuild_check_driver PRIVATE openmailstudio_cli)
  add_test(NAME pst_check_test COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/pst_check_test.py"
    "$<TARGET_FILE:ost2pst>" "$<TARGET_FILE:shared_cli_fixture_builder>" "$<TARGET_FILE:rebuild_check_driver>"
    "${OST2PST_FIXTURE_DIR}/synthetic-ost.bin")
endif()
add_test(NAME pst_recovery_test COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/pst_recovery_test.py"
         "$<TARGET_FILE:cli_fixture_builder>" "$<TARGET_FILE:ost2pst>")
add_test(NAME attachment_projection_test COMMAND "${Python3_EXECUTABLE}"
         "${CMAKE_CURRENT_SOURCE_DIR}/attachment_projection_test.py"
         "$<TARGET_FILE:cli_fixture_builder>" "$<TARGET_FILE:ost2pst>")

# W4: the gate script's own failure semantics. Each case injects one fault into a real scripts/verify.sh
# run and checks the label and the exit code, so "ran and failed" cannot collapse back into NOT VERIFIED.
# It shells out to the built executables, which a build-then-ctest run already provides.
find_program(OST2PST_BASH bash)
if(OST2PST_EXTERNAL_GATE_TESTS AND NOT OST2PST_BASH)
  message(FATAL_ERROR "OST2PST_EXTERNAL_GATE_TESTS requires Git Bash")
endif()
if(OST2PST_BASH AND OST2PST_EXTERNAL_GATE_TESTS)
  file(RELATIVE_PATH OST2PST_GATE_BUILD "${PROJECT_SOURCE_DIR}" "${PROJECT_BINARY_DIR}")
  add_test(NAME verify_gate_test
    COMMAND "${CMAKE_COMMAND}" -E env
      "OST2PST_GATE_BUILD=${OST2PST_GATE_BUILD}" "OST2PST_GATE_CONFIG=$<CONFIG>"
      "${OST2PST_BASH}" "${CMAKE_CURRENT_SOURCE_DIR}/verify_gate_test.sh")
  # The meta-test runs scripts/verify.sh once per injected case, and every one of those runs configures and
  # builds the project and probes the OST sample, so it needs far longer than a unit test. Measured on
  # 2026-10-13 (build/scratch/ctest_gate_only.log): 301.16 s for its 15 injected cases, so the 290 s
  # ctest --timeout used by the previous batch cut it off mid-case. The injected cases still FAIL as before.
  set_tests_properties(verify_gate_test PROPERTIES TIMEOUT 900 RUN_SERIAL TRUE)
endif()

# Research comparison is Python-only; it adds no converter runtime dependency.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
  if(WIN32)
    add_test(NAME standalone_file_test COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/standalone_file_test.py" "$<TARGET_FILE:ost2pst>")
  endif()
  add_test(NAME gui_catalog_test COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/scripts/generate_gui_strings.py" --check)
  if(OST2PST_BUILD_GUI)
    ost2pst_add_unit_test(viewer_resources_test ole32 windowscodecs)
    ost2pst_add_unit_test(preview_profile_test ost2pst_preview_profile)
    add_executable(browse_fake_worker browse_fake_worker.cpp)
    target_link_libraries(browse_fake_worker PRIVATE openmailstudio_gui_protocol)
    add_executable(browse_host_test unit/browse_host_test.cpp)
    add_executable(preview_transport_probe EXCLUDE_FROM_ALL tools/preview_transport_probe.cpp)
    target_link_libraries(preview_transport_probe PRIVATE ost2pst_gui_native)
    target_link_libraries(browse_host_test PRIVATE ost2pst_gui_native)
    target_include_directories(browse_host_test PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated" "${PROJECT_SOURCE_DIR}/include")
    # Pass the fake worker explicitly; production discovery never searches PATH.
    add_test(NAME browse_host_faults_test COMMAND browse_host_test "$<TARGET_FILE:browse_fake_worker>")
    set_tests_properties(browse_host_faults_test PROPERTIES TIMEOUT 90)
    add_executable(browse_native_test unit/browse_native_test.cpp "${PROJECT_SOURCE_DIR}/resources/gui/app.rc")
    target_include_directories(browse_native_test PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated" "${PROJECT_SOURCE_DIR}/resources/gui")
    target_link_libraries(browse_native_test PRIVATE ost2pst_gui_native openmailstudio_msg)
    target_link_options(browse_native_test PRIVATE /MANIFEST:NO)
    add_test(NAME browse_native_test COMMAND browse_native_test "$<TARGET_FILE:ost2pst>" "${PROJECT_BINARY_DIR}/browse-evidence")
    set_tests_properties(browse_native_test PROPERTIES TIMEOUT 180 RUN_SERIAL TRUE)
    add_executable(viewer_benchmark tools/viewer_benchmark.cpp "${PROJECT_SOURCE_DIR}/resources/gui/app.rc")
    target_include_directories(viewer_benchmark PRIVATE "${PROJECT_SOURCE_DIR}/resources/gui")
    target_link_libraries(viewer_benchmark PRIVATE ost2pst_gui_native openmailstudio_msg psapi)
    target_link_options(viewer_benchmark PRIVATE /MANIFEST:NO)
    if(OST2PST_EXPERIMENTAL_PREVIEW)
      add_executable(preview_accessibility_probe tools/preview_accessibility_probe.cpp)
      target_link_libraries(preview_accessibility_probe PRIVATE ole32 oleaut32)
      target_compile_definitions(preview_accessibility_probe PRIVATE UNICODE _UNICODE _WIN32_WINNT=0x0A00)
      add_executable(preview_native_test unit/preview_native_test.cpp "${PROJECT_SOURCE_DIR}/resources/gui/app.rc")
      add_dependencies(preview_native_test preview_accessibility_probe)
      target_include_directories(preview_native_test PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated" "${PROJECT_SOURCE_DIR}/resources/gui")
      target_link_libraries(preview_native_test PRIVATE ost2pst_gui_native openmailstudio_msg shlwapi)
      target_link_options(preview_native_test PRIVATE /MANIFEST:NO)
      add_test(NAME preview_native_test COMMAND preview_native_test "$<TARGET_FILE:ost2pst>" "${PROJECT_BINARY_DIR}/preview-evidence")
      set_tests_properties(preview_native_test PROPERTIES TIMEOUT 240 RUN_SERIAL TRUE)
    endif()
    add_executable(viewer_ime_test unit/viewer_ime_test.cpp "${PROJECT_SOURCE_DIR}/resources/gui/app.rc")
    target_include_directories(viewer_ime_test PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated" "${PROJECT_SOURCE_DIR}/resources/gui")
    target_link_libraries(viewer_ime_test PRIVATE ost2pst_gui_native openmailstudio_msg)
    target_link_options(viewer_ime_test PRIVATE /MANIFEST:NO)
    add_test(NAME viewer_ime_test COMMAND viewer_ime_test "$<TARGET_FILE:ost2pst>" "${PROJECT_BINARY_DIR}/search-evidence")
    set_tests_properties(viewer_ime_test PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE)
    add_executable(gui_host_boundaries_test unit/gui_host_boundaries_test.cpp)
    ost2pst_add_unit_test(gui_localization_test ost2pst_gui_native)
    if(OST2PST_WORKSPACE_PREVIEW)
      if(TARGET openmailstudio_oneocr)
        add_executable(workspace_oneocr_test unit/workspace_oneocr_test.cpp)
        target_include_directories(workspace_oneocr_test PRIVATE "${PROJECT_SOURCE_DIR}/src/gui")
        target_link_libraries(workspace_oneocr_test PRIVATE openmailstudio_oneocr gdi32)
        add_test(NAME workspace_oneocr_test COMMAND workspace_oneocr_test)
        set_tests_properties(workspace_oneocr_test PROPERTIES TIMEOUT 45)
      endif()
      add_executable(workspace_lifecycle_test unit/workspace_lifecycle_test.cpp
        "${PROJECT_SOURCE_DIR}/src/gui/workspace_webview.cpp"
        "${PROJECT_SOURCE_DIR}/resources/OpenMailStudio/icon.rc" "${WORKSPACE_ASSETS}/assets.rc")
      add_dependencies(workspace_lifecycle_test workspace_assets)
      target_include_directories(workspace_lifecycle_test PRIVATE
        "${PROJECT_SOURCE_DIR}/resources/OpenMailStudio" "${OST2PST_WEBVIEW2_SDK_DIR}/build/native/include")
      target_link_libraries(workspace_lifecycle_test PRIVATE ost2pst_gui_controls ost2pst_html_preview ost2pst_workspace_files
        ost2pst_engine ost2pst_webview_runtime
        "${OST2PST_WEBVIEW2_SDK_DIR}/build/native/x64/WebView2LoaderStatic.lib" shlwapi comdlg32 version)
      add_test(NAME workspace_lifecycle_test COMMAND workspace_lifecycle_test)
      add_test(NAME workspace_attachment_preview COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/workspace_attachment_preview.py"
        "$<TARGET_FILE:workspace_lifecycle_test>" "$<TARGET_FILE:cli_fixture_builder>" "$<TARGET_FILE:ost2pst-workspace>")
      set_tests_properties(workspace_attachment_preview PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE)
      set_tests_properties(workspace_lifecycle_test PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE)
    endif()
    target_link_libraries(gui_host_boundaries_test PRIVATE ost2pst_gui_native)
    add_test(NAME gui_host_boundaries_test COMMAND gui_host_boundaries_test)
    set_tests_properties(gui_host_boundaries_test PROPERTIES TIMEOUT 90)
    add_executable(gui_native_test unit/gui_native_test.cpp "${PROJECT_SOURCE_DIR}/resources/gui/app.rc")
    target_include_directories(gui_native_test PRIVATE "${PROJECT_SOURCE_DIR}/resources/gui")
    target_link_options(gui_native_test PRIVATE /MANIFEST:NO)
    add_executable(gui_failure_worker gui_failure_worker.cpp)
    target_link_libraries(gui_failure_worker PRIVATE OST2PST::Converter)
    target_link_libraries(gui_native_test PRIVATE ost2pst_gui_native)
    add_dependencies(gui_native_test ost2pst)
    add_test(NAME gui_native_test COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/gui_native_test.py"
      --native-test "$<TARGET_FILE:gui_native_test>" --worker "$<TARGET_FILE:ost2pst>"
      --failure-worker "$<TARGET_FILE:gui_failure_worker>"
      --fixture-builder "$<TARGET_FILE:cli_fixture_builder>" --evidence "${PROJECT_BINARY_DIR}/gui-evidence")
    set_tests_properties(gui_native_test PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE)
  endif()
  add_test(NAME gui_worker_protocol_test COMMAND "${Python3_EXECUTABLE}"
    "${OPENMAILSTUDIO_OST2PST_SOURCE}/tests/gui_protocol_test.py" --worker "$<TARGET_FILE:ost2pst>"
    --fixture-builder "$<TARGET_FILE:cli_fixture_builder>")
  add_test(NAME cli_read_only_test
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/cli_read_only_test.py"
      --ost2pst "$<TARGET_FILE:ost2pst>" --ostinfo "$<TARGET_FILE:ostinfo>"
      --fixture-builder "$<TARGET_FILE:cli_fixture_builder>")
  set_tests_properties(cli_read_only_test PROPERTIES TIMEOUT 90)
  add_test(NAME truncation_cli_test
    COMMAND "${Python3_EXECUTABLE}" "${OPENMAILSTUDIO_OST2PST_SOURCE}/tests/truncation_cli_test.py"
      --ost2pst "$<TARGET_FILE:ost2pst>" --ostinfo "$<TARGET_FILE:ostinfo>"
      --fixture-builder "$<TARGET_FILE:cli_fixture_builder>")
  set_tests_properties(truncation_cli_test PROPERTIES TIMEOUT 180 LABELS truncation)
  add_test(NAME attachment_compare_test
    COMMAND "${Python3_EXECUTABLE}" "${OPENMAILSTUDIO_OST2PST_SOURCE}/tests/unit/attachment_compare_test.py")
  add_test(NAME verify_full_test
    COMMAND "${Python3_EXECUTABLE}" "${OPENMAILSTUDIO_OST2PST_SOURCE}/tests/unit/verify_full_test.py")
endif()
