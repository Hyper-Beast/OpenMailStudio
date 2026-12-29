find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)
if(TARGET openmailstudio-workspace)
  add_executable(workspace_results_test unit/workspace_results_test.cpp)
  target_link_libraries(workspace_results_test PRIVATE openmailstudio_gui_controls)
  add_test(NAME workspace_results_test COMMAND workspace_results_test)
  add_executable(workspace_driver workspace_driver.cpp)
  target_link_libraries(workspace_driver PRIVATE openmailstudio_gui_controls)
  add_test(NAME multi_workspace COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/multi_workspace.py" "$<TARGET_FILE:workspace_driver>" "$<TARGET_FILE:openmailstudio-workspace>" "$<TARGET_FILE:cli_fixture_builder>")
  add_test(NAME workspace_sources COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/workspace_sources.py" "$<TARGET_FILE:openmailstudio-workspace>" "$<TARGET_FILE:cli_fixture_builder>")
  add_executable(archive_fault_driver archive_fault_driver.cpp)
  target_link_libraries(archive_fault_driver PRIVATE openmailstudio_gui_controls openmailstudio_workers)
  add_test(NAME archive_faults COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/archive_faults.py"
    "$<TARGET_FILE:openmailstudio-workspace>" "$<TARGET_FILE:archive_fault_driver>" "$<TARGET_FILE:cli_fixture_builder>")
  set_tests_properties(archive_faults PROPERTIES TIMEOUT 120)
  add_test(NAME archive_worker COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/archive_worker_test.py" "$<TARGET_FILE:openmailstudio-workspace>" "$<TARGET_FILE:cli_fixture_builder>")
  add_test(NAME mcp_stdio COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/mcp_test.py" "$<TARGET_FILE:openmailstudio-workspace>" "$<TARGET_FILE:cli_fixture_builder>")
  set_tests_properties(mcp_stdio PROPERTIES TIMEOUT 180)
  add_executable(mcp_export_driver mcp_export_driver.cpp)
  target_include_directories(mcp_export_driver PRIVATE ../src/gui)
  target_link_libraries(mcp_export_driver PRIVATE openmailstudio_gui_controls openmailstudio_workers)
  add_test(NAME mcp_export_checks COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/mcp_test.py"
    - "$<TARGET_FILE:cli_fixture_builder>" "$<TARGET_FILE:mcp_export_driver>")
  add_test(NAME long_export_test COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/long_export_test.py"
    "$<TARGET_FILE:openmailstudio-workspace>" "$<TARGET_FILE:cli_fixture_builder>")
  set_tests_properties(long_export_test PROPERTIES TIMEOUT 90)
  add_executable(export_fault_driver export_fault_driver.cpp)
  target_link_libraries(export_fault_driver PRIVATE openmailstudio_gui_controls openmailstudio_workers)
  add_test(NAME export_faults COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/export_faults.py"
    "$<TARGET_FILE:openmailstudio-workspace>" "$<TARGET_FILE:export_fault_driver>" "$<TARGET_FILE:cli_fixture_builder>")
  set_tests_properties(export_faults PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE)
  add_test(NAME mcp_tokens COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/mcp_tokens.py" "$<TARGET_FILE:openmailstudio-workspace>" "$<TARGET_FILE:cli_fixture_builder>")
  set_tests_properties(mcp_tokens PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE)
  add_executable(mcp_config_driver mcp_config.cpp)
  add_test(NAME mcp_history COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/mcp_history.py" "$<TARGET_FILE:openmailstudio-workspace>" "$<TARGET_FILE:mcp_config_driver>" "$<TARGET_FILE:cli_fixture_builder>")
  set_tests_properties(mcp_history PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE)
  add_test(NAME free_features COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/free_features.py"
    "$<TARGET_FILE:openmailstudio-workspace>" "$<TARGET_FILE:cli_fixture_builder>" "$<TARGET_FILE:OpenMailStudio>")
  set_tests_properties(free_features PROPERTIES RUN_SERIAL TRUE TIMEOUT 120)
  add_test(NAME package_version_test COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/package_version_test.py" "$<TARGET_FILE:OpenMailStudio>")
  target_include_directories(mcp_config_driver PRIVATE ../src/gui)
  target_link_libraries(mcp_config_driver PRIVATE openmailstudio_gui_controls)
  add_test(NAME mcp_config COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/mcp_config.py" "$<TARGET_FILE:mcp_config_driver>")
  add_test(NAME mcp_upgrade COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/mcp_upgrade.py"
    "$<TARGET_FILE:openmailstudio-workspace>" "$<TARGET_FILE:mcp_config_driver>" "$<TARGET_FILE:cli_fixture_builder>")
  set_tests_properties(mcp_upgrade PROPERTIES TIMEOUT 90)
  # MCP split/merge invokes the same archive worker and shares the destination volume.
  set_tests_properties(archive_worker archive_faults multi_workspace mcp_stdio long_export_test
    PROPERTIES RESOURCE_LOCK archive_volume)
endif()
if(WIN32)
  add_executable(store_media_fixture EXCLUDE_FROM_ALL tools/store_media_fixture.cpp)
  target_link_libraries(store_media_fixture PRIVATE openmailstudio_writer)
endif()
set(OPENMAILSTUDIO_FIXTURE_DIR "${CMAKE_CURRENT_BINARY_DIR}/fixtures")
set(OPENMAILSTUDIO_GOLDEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/golden")
execute_process(COMMAND "${Python3_EXECUTABLE}" "${OPENMAILSTUDIO_ENGINE_DIR}/tests/tools/generate_fixtures.py"
  "${CMAKE_CURRENT_BINARY_DIR}" RESULT_VARIABLE fixture_result)
if(NOT fixture_result EQUAL 0)
  message(FATAL_ERROR "Synthetic fixture generation failed")
endif()
option(OPENMAILSTUDIO_EXTERNAL_GATE_TESTS "Run gate fault injection (requires separately built libpff)" OFF)

# Paths reach tests through a generated header: -DFOO="path" quoting on MSVC is a footgun.
configure_file("${OPENMAILSTUDIO_ENGINE_DIR}/tests/paths.h.in"
  "${CMAKE_CURRENT_BINARY_DIR}/generated/test_paths.h" @ONLY)

function(openmailstudio_add_unit_test name)
  add_executable(${name} "unit/${name}.cpp")
  # OpenMailStudio-specific tests also have access to the local test helpers.
  target_link_libraries(${name} PRIVATE openmailstudio_ndb ${ARGN})
  target_include_directories(${name} PRIVATE
    "${PROJECT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_BINARY_DIR}/generated"
    "${CMAKE_CURRENT_SOURCE_DIR}/unit")
  add_test(NAME ${name} COMMAND ${name})
endfunction()

function(openmailstudio_add_shared_unit_test name)
  add_executable(${name} "${OPENMAILSTUDIO_ENGINE_DIR}/tests/unit/${name}.cpp")
  target_link_libraries(${name} PRIVATE openmailstudio_ndb ${ARGN})
  target_include_directories(${name} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
  add_test(NAME ${name} COMMAND ${name})
endfunction()

openmailstudio_add_unit_test(crc_test)
openmailstudio_add_shared_unit_test(sha256_test)
openmailstudio_add_unit_test(source_catalog_test openmailstudio_engine_msg)
if(WIN32)
  openmailstudio_add_unit_test(archive_calendar_test)
  openmailstudio_add_unit_test(standalone_msg_test openmailstudio_msg)
endif()
openmailstudio_add_shared_unit_test(inflate_test)
openmailstudio_add_shared_unit_test(sig_test)
openmailstudio_add_unit_test(header_test)
openmailstudio_add_unit_test(trailer_test)
openmailstudio_add_shared_unit_test(golden_test)
openmailstudio_add_shared_unit_test(file_reader_test)
openmailstudio_add_shared_unit_test(file_identity_test)
openmailstudio_add_shared_unit_test(file_writer_test)
openmailstudio_add_shared_unit_test(value_spool_test)
openmailstudio_add_shared_unit_test(workspace_test)
openmailstudio_add_unit_test(attachment_test openmailstudio_msg)

# M1: the NDB reader and the index every later layer resolves BIDs through.
openmailstudio_add_shared_unit_test(bbt_index_test)
openmailstudio_add_unit_test(ndb_reader_test)

# M2: the LTP layer's own tests.
openmailstudio_add_shared_unit_test(ltp_hn_test openmailstudio_ltp)
openmailstudio_add_shared_unit_test(ltp_hn_block_test openmailstudio_ltp)
openmailstudio_add_shared_unit_test(ltp_multi_block_test openmailstudio_ltp)
openmailstudio_add_shared_unit_test(ltp_data_tree_test openmailstudio_ltp)
openmailstudio_add_shared_unit_test(ltp_bth_test openmailstudio_ltp)
openmailstudio_add_shared_unit_test(ltp_pc_test openmailstudio_ltp)
openmailstudio_add_shared_unit_test(ltp_tc_test openmailstudio_ltp)
openmailstudio_add_shared_unit_test(ltp_nid_map_test openmailstudio_ltp)
openmailstudio_add_shared_unit_test(ltp_node_value_test openmailstudio_ltp)
openmailstudio_add_unit_test(ltp_name_id_test openmailstudio_ltp)
openmailstudio_add_shared_unit_test(ltp_smq_test openmailstudio_ltp)
openmailstudio_add_shared_unit_test(ltp_ltp_read_test openmailstudio_ltp)
openmailstudio_add_shared_unit_test(ltp_findings_test openmailstudio_ltp)

# M3: the Messaging layer's own tests.
openmailstudio_add_shared_unit_test(msg_node_class_test openmailstudio_msg)
openmailstudio_add_shared_unit_test(msg_inventory_test openmailstudio_msg)
openmailstudio_add_shared_unit_test(msg_subset_test openmailstudio_msg)
openmailstudio_add_unit_test(msg_mailbox_test openmailstudio_msg)
openmailstudio_add_unit_test(browse_session_test openmailstudio_msg)
openmailstudio_add_unit_test(center_cancel_test openmailstudio_workers)
if(WIN32)
  openmailstudio_add_unit_test(browse_sort_budget_test openmailstudio_msg)
endif()
if(WIN32 AND OPENMAILSTUDIO_WORKSPACE_PREVIEW)
  add_executable(workspace_support_test unit/workspace_support_test.cpp)
  target_link_libraries(workspace_support_test PRIVATE advapi32)
  add_dependencies(workspace_support_test OpenMailStudio)
  add_test(NAME workspace_support_test COMMAND workspace_support_test "$<TARGET_FILE:OpenMailStudio>")
  add_executable(webview_runtime_test unit/webview_runtime_test.cpp "${PROJECT_SOURCE_DIR}/resources/gui/app.rc")
  target_include_directories(webview_runtime_test PRIVATE "${PROJECT_SOURCE_DIR}/resources/gui")
  target_link_libraries(webview_runtime_test PRIVATE openmailstudio_webview_runtime)
  target_link_options(webview_runtime_test PRIVATE /MANIFEST:NO)
  add_test(NAME webview_runtime_test COMMAND webview_runtime_test "${PROJECT_BINARY_DIR}/runtime-evidence")
  set_tests_properties(webview_runtime_test PROPERTIES TIMEOUT 45 RUN_SERIAL TRUE)
  add_test(NAME center_failures COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/center_failures.py"
    "$<TARGET_FILE:cli_fixture_builder>" "$<TARGET_FILE:openmailstudio-workspace>")
  add_test(NAME center_sources COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/center_sources.py"
    "$<TARGET_FILE:cli_fixture_builder>" "$<TARGET_FILE:openmailstudio-workspace>")
  add_test(NAME center_export COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/center_export.py"
    "$<TARGET_FILE:cli_fixture_builder>" "$<TARGET_FILE:openmailstudio-workspace>")
  add_test(NAME center_worker COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/center_worker.py"
    "$<TARGET_FILE:cli_fixture_builder>" "$<TARGET_FILE:openmailstudio-workspace>")
  add_test(NAME center_fixture COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/center_fixture.py"
    "$<TARGET_FILE:cli_fixture_builder>" "$<TARGET_FILE:openmailstudio-workspace>")
endif()
openmailstudio_add_unit_test(structured_calendar_test openmailstudio_msg)
openmailstudio_add_unit_test(group_members_test openmailstudio_msg)
openmailstudio_add_unit_test(body_text_test openmailstudio_msg)
openmailstudio_add_unit_test(preview_document_test openmailstudio_msg)
openmailstudio_add_unit_test(mail_search_test openmailstudio_msg)
openmailstudio_add_unit_test(eml_export_unit_test openmailstudio_msg)
openmailstudio_add_unit_test(eml_export_view_test openmailstudio_msg)
add_executable(browse_fixture_builder browse_fixture_builder.cpp)
target_link_libraries(browse_fixture_builder PRIVATE openmailstudio_msg)
option(OPENMAILSTUDIO_TEST_MSG_CANDIDATE "Run developer-only MSG tests (requires Python olefile 0.47)" OFF)
if(WIN32 AND OPENMAILSTUDIO_TEST_MSG_CANDIDATE)
  target_compile_definitions(openmailstudio-cli PRIVATE OPENMAILSTUDIO_MSG_COMPARISON_BUILD)
  target_link_libraries(openmailstudio-cli PRIVATE openmailstudio_msg_comparison)
  openmailstudio_add_unit_test(msg_export_contents_revision_test openmailstudio_msg)
  openmailstudio_add_unit_test(msg_account_supplement_test openmailstudio_msg_comparison crypt32)
  # Exercise the same MSG writer objects that ship in openmailstudio_msg.
  openmailstudio_add_unit_test(msg_export_object_fields_test openmailstudio_msg ole32)
  set_property(TARGET openmailstudio-msg-candidate PROPERTY EXCLUDE_FROM_ALL FALSE)
  add_executable(msg_rtf_html_probe tools/msg_rtf_html_probe.cpp)
  add_executable(msg_html_plain_probe tools/msg_html_plain_probe.cpp "${PROJECT_SOURCE_DIR}/src/msg/msg_html_plain.cpp")
  target_include_directories(msg_html_plain_probe PRIVATE "${PROJECT_SOURCE_DIR}/src/msg")
  target_sources(msg_html_plain_probe PRIVATE "${PROJECT_SOURCE_DIR}/src/msg/msg_html_rtf.cpp" "${PROJECT_SOURCE_DIR}/src/msg/msg_lzfu.cpp")
  target_link_libraries(msg_html_plain_probe PRIVATE openmailstudio_msg)
  target_include_directories(msg_rtf_html_probe PRIVATE "${PROJECT_SOURCE_DIR}/src/msg")
  target_link_libraries(msg_rtf_html_probe PRIVATE openmailstudio_msg)
  add_test(NAME msg_export_candidate_test COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/msg_candidate_test.py" "$<TARGET_FILE:openmailstudio-msg-candidate>"
    "$<TARGET_FILE:browse_fixture_builder>" "$<TARGET_FILE:msg_rtf_html_probe>" "$<TARGET_FILE:openmailstudio-cli>")
endif()
openmailstudio_add_unit_test(browse_protocol_test openmailstudio_gui_protocol)
add_test(NAME browse_worker_test COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/browse_worker_test.py"
  --worker "$<TARGET_FILE:openmailstudio-cli>" --fixture-builder "$<TARGET_FILE:browse_fixture_builder>")
set_tests_properties(browse_worker_test PROPERTIES TIMEOUT 90)
add_test(NAME mail_search_worker_test COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/mail_search_worker_test.py"
  --worker "$<TARGET_FILE:openmailstudio-cli>" --fixture-builder "$<TARGET_FILE:browse_fixture_builder>")
set_tests_properties(mail_search_worker_test PROPERTIES TIMEOUT 90)
add_test(NAME preview_worker_test COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/preview_worker_test.py"
  --worker "$<TARGET_FILE:openmailstudio-cli>" --fixture-builder "$<TARGET_FILE:browse_fixture_builder>")
set_tests_properties(preview_worker_test PROPERTIES TIMEOUT 90)
add_test(NAME viewer_budget_worker_test COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/viewer_budget_worker_test.py"
  --worker "$<TARGET_FILE:openmailstudio-cli>" --fixture-builder "$<TARGET_FILE:browse_fixture_builder>")
set_tests_properties(viewer_budget_worker_test PROPERTIES TIMEOUT 90)
add_test(NAME eml_export_test COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/eml_export_test.py"
  --worker "$<TARGET_FILE:openmailstudio-cli>" --fixture-builder "$<TARGET_FILE:browse_fixture_builder>")
set_tests_properties(eml_export_test PROPERTIES TIMEOUT 180 RUN_SERIAL TRUE)
add_test(NAME eml_calendar_test COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/eml_calendar_test.py"
  --unit "$<TARGET_FILE:eml_export_unit_test>")
set_tests_properties(eml_calendar_test PROPERTIES TIMEOUT 60)
openmailstudio_add_unit_test(viewer_ime_gate_test openmailstudio_gui_protocol)
openmailstudio_add_shared_unit_test(msg_outcome_test openmailstudio_msg)
openmailstudio_add_unit_test(conversion_regressions_test openmailstudio_msg)
# Includes a synthetic BBT just above the former 128 MiB ceiling.
set_tests_properties(conversion_regressions_test PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE)

# M4: the writer's own components, each checked through the reader that has to accept its bytes.
openmailstudio_add_shared_unit_test(writer_heap_test openmailstudio_writer)
openmailstudio_add_shared_unit_test(writer_pc_test openmailstudio_writer)
openmailstudio_add_shared_unit_test(writer_tc_test openmailstudio_writer)
openmailstudio_add_unit_test(writer_empty_pst_test openmailstudio_writer)
openmailstudio_add_shared_unit_test(writer_store_test openmailstudio_writer)
openmailstudio_add_shared_unit_test(writer_streaming_test openmailstudio_writer)
openmailstudio_add_unit_test(writer_staging_journal_test openmailstudio_writer)
openmailstudio_add_shared_unit_test(writer_staging_manifest_test openmailstudio_writer)
if(WIN32)
  openmailstudio_add_unit_test(workspace_attachment_test openmailstudio_cli)
  if(TARGET openmailstudio_workspace_files)
    openmailstudio_add_unit_test(pdf_attachments_test openmailstudio_workspace_files)
    target_compile_definitions(pdf_attachments_test PRIVATE NOMINMAX)
    target_link_libraries(workspace_attachment_test PRIVATE openmailstudio_workspace_files)
    target_compile_definitions(workspace_attachment_test PRIVATE TEST_ATTACHMENT_SHELL NOMINMAX)
  endif()
  openmailstudio_add_shared_unit_test(writer_publication_test openmailstudio_writer)
  openmailstudio_add_unit_test(writer_staging_process_test openmailstudio_writer)
  openmailstudio_add_unit_test(writer_staging_workspace_test openmailstudio_writer)
  openmailstudio_add_shared_unit_test(full_conversion_process_test OpenMailStudio::Converter)
  set_tests_properties(full_conversion_process_test PROPERTIES TIMEOUT 180)
endif()
add_executable(gui_protocol_test unit/gui_protocol_test.cpp)
target_link_libraries(gui_protocol_test PRIVATE openmailstudio_gui_protocol)
add_test(NAME gui_protocol_test COMMAND gui_protocol_test)
# M5: the content build checked against the readers that have to accept its bytes.
openmailstudio_add_shared_unit_test(writer_content_test openmailstudio_writer)
openmailstudio_add_unit_test(writer_item_plan_test openmailstudio_msg)
openmailstudio_add_unit_test(writer_staged_plan_test openmailstudio_writer)

# W3: the CLI's own file handling, checked by running the built executable against real files.
openmailstudio_add_unit_test(writer_cli_test openmailstudio_writer openmailstudio_msg)
target_compile_definitions(writer_cli_test PRIVATE OPENMAILSTUDIO_CLI_EXE="$<TARGET_FILE:openmailstudio-cli>")
add_dependencies(writer_cli_test openmailstudio-cli)

# The CLI's own verdict: this test runs ostinfo as a child process, so it needs the built executable's
# path and has to be built after it.
openmailstudio_add_shared_unit_test(cli_inventory_test)
target_compile_definitions(cli_inventory_test PRIVATE OPENMAILSTUDIO_OSTINFO_EXE="$<TARGET_FILE:ostinfo>")
add_dependencies(cli_inventory_test ostinfo)

add_executable(cli_fixture_builder cli_fixture_builder.cpp)
target_link_libraries(cli_fixture_builder PRIVATE openmailstudio_writer openmailstudio_msg)
add_executable(shared_cli_fixture_builder "${OPENMAILSTUDIO_ENGINE_DIR}/tests/cli_fixture_builder.cpp")
target_link_libraries(shared_cli_fixture_builder PRIVATE openmailstudio_engine_msg)
add_test(NAME pst_consistency_test COMMAND "${Python3_EXECUTABLE}"
  "${OPENMAILSTUDIO_ENGINE_DIR}/tests/pst_consistency_test.py"
  "$<TARGET_FILE:openmailstudio-cli>" "$<TARGET_FILE:shared_cli_fixture_builder>")
set_tests_properties(pst_consistency_test PROPERTIES TIMEOUT 90)
add_test(NAME attachment_metadata_test COMMAND "${Python3_EXECUTABLE}"
  "${OPENMAILSTUDIO_ENGINE_DIR}/tests/attachment_metadata_test.py"
  "$<TARGET_FILE:openmailstudio-cli>" "$<TARGET_FILE:shared_cli_fixture_builder>" 0)
if(WIN32)
  add_executable(rebuild_check_driver rebuild_check_driver.cpp)
  target_link_libraries(rebuild_check_driver PRIVATE openmailstudio_cli)
  add_test(NAME pst_check_test COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/pst_check_test.py"
    "$<TARGET_FILE:openmailstudio-cli>" "$<TARGET_FILE:shared_cli_fixture_builder>" "$<TARGET_FILE:rebuild_check_driver>"
    "${OPENMAILSTUDIO_FIXTURE_DIR}/synthetic-ost.bin")
endif()
add_test(NAME pst_recovery_test COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/pst_recovery_test.py"
         "$<TARGET_FILE:cli_fixture_builder>" "$<TARGET_FILE:openmailstudio-cli>")
add_test(NAME deep_recovery_test COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/deep_recovery_test.py"
         "$<TARGET_FILE:cli_fixture_builder>" "$<TARGET_FILE:openmailstudio-cli>")
add_test(NAME recovery_parts_test COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/recovery_parts_test.py"
         "$<TARGET_FILE:cli_fixture_builder>" "$<TARGET_FILE:openmailstudio-cli>")
add_test(NAME recovery_extent_test COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_recovery_scale.py"
         "$<TARGET_FILE:cli_fixture_builder>" "$<TARGET_FILE:openmailstudio-cli>"
         --work "${CMAKE_CURRENT_BINARY_DIR}" --count 8 --rebuild)
add_test(NAME attachment_projection_test COMMAND "${Python3_EXECUTABLE}"
         "${CMAKE_CURRENT_SOURCE_DIR}/attachment_projection_test.py"
         "$<TARGET_FILE:cli_fixture_builder>" "$<TARGET_FILE:openmailstudio-cli>")

# W4: the gate script's own failure semantics. Each case injects one fault into a real scripts/verify.sh
# run and checks the label and the exit code, so "ran and failed" cannot collapse back into NOT VERIFIED.
# It shells out to the built executables, which a build-then-ctest run already provides.
find_program(OPENMAILSTUDIO_BASH bash)
if(OPENMAILSTUDIO_EXTERNAL_GATE_TESTS AND NOT OPENMAILSTUDIO_BASH)
  message(FATAL_ERROR "OPENMAILSTUDIO_EXTERNAL_GATE_TESTS requires Git Bash")
endif()
if(OPENMAILSTUDIO_BASH AND OPENMAILSTUDIO_EXTERNAL_GATE_TESTS)
  file(RELATIVE_PATH OPENMAILSTUDIO_GATE_BUILD "${PROJECT_SOURCE_DIR}" "${PROJECT_BINARY_DIR}")
  add_test(NAME verify_gate_test
    COMMAND "${CMAKE_COMMAND}" -E env
      "OPENMAILSTUDIO_GATE_BUILD=${OPENMAILSTUDIO_GATE_BUILD}" "OPENMAILSTUDIO_GATE_CONFIG=$<CONFIG>"
      "${OPENMAILSTUDIO_BASH}" "${CMAKE_CURRENT_SOURCE_DIR}/verify_gate_test.sh")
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
    add_test(NAME standalone_file_test COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/standalone_file_test.py" "$<TARGET_FILE:openmailstudio-cli>")
  endif()
  add_test(NAME gui_catalog_test COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/scripts/generate_gui_strings.py" --check)
  if(OPENMAILSTUDIO_BUILD_GUI)
    openmailstudio_add_unit_test(viewer_resources_test ole32 windowscodecs)
    openmailstudio_add_unit_test(preview_profile_test openmailstudio_preview_profile)
    add_executable(browse_fake_worker browse_fake_worker.cpp)
    target_link_libraries(browse_fake_worker PRIVATE openmailstudio_gui_protocol)
    add_executable(browse_host_test unit/browse_host_test.cpp)
    add_executable(preview_transport_probe EXCLUDE_FROM_ALL tools/preview_transport_probe.cpp)
    target_link_libraries(preview_transport_probe PRIVATE openmailstudio_gui_native)
    target_link_libraries(browse_host_test PRIVATE openmailstudio_gui_native)
    target_include_directories(browse_host_test PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated" "${PROJECT_SOURCE_DIR}/include")
    # Pass the fake worker explicitly; production discovery never searches PATH.
    add_test(NAME browse_host_faults_test COMMAND browse_host_test "$<TARGET_FILE:browse_fake_worker>")
    set_tests_properties(browse_host_faults_test PROPERTIES TIMEOUT 90)
    add_executable(browse_native_test unit/browse_native_test.cpp "${PROJECT_SOURCE_DIR}/resources/gui/app.rc")
    target_include_directories(browse_native_test PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated" "${PROJECT_SOURCE_DIR}/resources/gui")
    target_link_libraries(browse_native_test PRIVATE openmailstudio_gui_native openmailstudio_msg)
    target_link_options(browse_native_test PRIVATE /MANIFEST:NO)
    add_test(NAME browse_native_test COMMAND browse_native_test "$<TARGET_FILE:openmailstudio-cli>" "${PROJECT_BINARY_DIR}/browse-evidence")
    set_tests_properties(browse_native_test PROPERTIES TIMEOUT 180 RUN_SERIAL TRUE)
    add_executable(viewer_benchmark tools/viewer_benchmark.cpp "${PROJECT_SOURCE_DIR}/resources/gui/app.rc")
    target_include_directories(viewer_benchmark PRIVATE "${PROJECT_SOURCE_DIR}/resources/gui")
    target_link_libraries(viewer_benchmark PRIVATE openmailstudio_gui_native openmailstudio_msg psapi)
    target_link_options(viewer_benchmark PRIVATE /MANIFEST:NO)
    if(OPENMAILSTUDIO_EXPERIMENTAL_PREVIEW)
      add_executable(preview_accessibility_probe tools/preview_accessibility_probe.cpp)
      target_link_libraries(preview_accessibility_probe PRIVATE ole32 oleaut32)
      target_compile_definitions(preview_accessibility_probe PRIVATE UNICODE _UNICODE _WIN32_WINNT=0x0A00)
      add_executable(preview_native_test unit/preview_native_test.cpp "${PROJECT_SOURCE_DIR}/resources/gui/app.rc")
      add_dependencies(preview_native_test preview_accessibility_probe)
      target_include_directories(preview_native_test PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated" "${PROJECT_SOURCE_DIR}/resources/gui")
      target_link_libraries(preview_native_test PRIVATE openmailstudio_gui_native openmailstudio_msg shlwapi)
      target_link_options(preview_native_test PRIVATE /MANIFEST:NO)
      add_test(NAME preview_native_test COMMAND preview_native_test "$<TARGET_FILE:openmailstudio-cli>" "${PROJECT_BINARY_DIR}/preview-evidence")
      set_tests_properties(preview_native_test PROPERTIES TIMEOUT 240 RUN_SERIAL TRUE)
    endif()
    add_executable(viewer_ime_test unit/viewer_ime_test.cpp "${PROJECT_SOURCE_DIR}/resources/gui/app.rc")
    target_include_directories(viewer_ime_test PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated" "${PROJECT_SOURCE_DIR}/resources/gui")
    target_link_libraries(viewer_ime_test PRIVATE openmailstudio_gui_native openmailstudio_msg)
    target_link_options(viewer_ime_test PRIVATE /MANIFEST:NO)
    add_test(NAME viewer_ime_test COMMAND viewer_ime_test "$<TARGET_FILE:openmailstudio-cli>" "${PROJECT_BINARY_DIR}/search-evidence")
    set_tests_properties(viewer_ime_test PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE)
    add_executable(gui_host_boundaries_test unit/gui_host_boundaries_test.cpp)
    openmailstudio_add_unit_test(gui_localization_test openmailstudio_gui_native)
    if(OPENMAILSTUDIO_WORKSPACE_PREVIEW)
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
        "${PROJECT_SOURCE_DIR}/resources/OpenMailStudio" "${OPENMAILSTUDIO_WEBVIEW2_SDK_DIR}/build/native/include")
      target_link_libraries(workspace_lifecycle_test PRIVATE openmailstudio_gui_controls openmailstudio_html_preview openmailstudio_workspace_files
        openmailstudio_workers openmailstudio_webview_runtime
        "${OPENMAILSTUDIO_WEBVIEW2_SDK_DIR}/build/native/x64/WebView2LoaderStatic.lib" shlwapi comdlg32 version)
      add_test(NAME workspace_lifecycle_test COMMAND workspace_lifecycle_test)
      add_test(NAME workspace_caption_test COMMAND workspace_lifecycle_test --test-caption)
      set_tests_properties(workspace_caption_test PROPERTIES TIMEOUT 45 RUN_SERIAL TRUE)
      add_test(NAME workspace_attachment_preview COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/workspace_attachment_preview.py"
        "$<TARGET_FILE:workspace_lifecycle_test>" "$<TARGET_FILE:cli_fixture_builder>" "$<TARGET_FILE:openmailstudio-workspace>")
      set_tests_properties(workspace_attachment_preview PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE)
      set_tests_properties(workspace_lifecycle_test PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE)
    endif()
    target_link_libraries(gui_host_boundaries_test PRIVATE openmailstudio_gui_native)
    add_test(NAME gui_host_boundaries_test COMMAND gui_host_boundaries_test)
    set_tests_properties(gui_host_boundaries_test PROPERTIES TIMEOUT 90)
    add_executable(gui_native_test unit/gui_native_test.cpp "${PROJECT_SOURCE_DIR}/resources/gui/app.rc")
    target_include_directories(gui_native_test PRIVATE "${PROJECT_SOURCE_DIR}/resources/gui")
    target_link_options(gui_native_test PRIVATE /MANIFEST:NO)
    add_executable(gui_failure_worker gui_failure_worker.cpp)
    target_link_libraries(gui_failure_worker PRIVATE OpenMailStudio::Converter)
    target_link_libraries(gui_native_test PRIVATE openmailstudio_gui_native)
    add_dependencies(gui_native_test openmailstudio-cli)
    add_test(NAME gui_native_test COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/gui_native_test.py"
      --native-test "$<TARGET_FILE:gui_native_test>" --worker "$<TARGET_FILE:openmailstudio-cli>"
      --failure-worker "$<TARGET_FILE:gui_failure_worker>"
      --fixture-builder "$<TARGET_FILE:cli_fixture_builder>" --evidence "${PROJECT_BINARY_DIR}/gui-evidence")
    set_tests_properties(gui_native_test PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE)
  endif()
  add_test(NAME gui_worker_protocol_test COMMAND "${Python3_EXECUTABLE}"
    "${OPENMAILSTUDIO_ENGINE_DIR}/tests/gui_protocol_test.py" --worker "$<TARGET_FILE:openmailstudio-cli>"
    --fixture-builder "$<TARGET_FILE:cli_fixture_builder>")
  add_test(NAME cli_read_only_test
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/cli_read_only_test.py"
      --worker "$<TARGET_FILE:openmailstudio-cli>" --ostinfo "$<TARGET_FILE:ostinfo>"
      --fixture-builder "$<TARGET_FILE:cli_fixture_builder>")
  set_tests_properties(cli_read_only_test PROPERTIES TIMEOUT 90)
  add_test(NAME truncation_cli_test
    COMMAND "${Python3_EXECUTABLE}" "${OPENMAILSTUDIO_ENGINE_DIR}/tests/truncation_cli_test.py"
      --worker "$<TARGET_FILE:openmailstudio-cli>" --ostinfo "$<TARGET_FILE:ostinfo>"
      --fixture-builder "$<TARGET_FILE:cli_fixture_builder>")
  set_tests_properties(truncation_cli_test PROPERTIES TIMEOUT 180 LABELS truncation)
  add_test(NAME attachment_compare_test
    COMMAND "${Python3_EXECUTABLE}" "${OPENMAILSTUDIO_ENGINE_DIR}/tests/unit/attachment_compare_test.py")
  add_test(NAME verify_full_test
    COMMAND "${Python3_EXECUTABLE}" "${OPENMAILSTUDIO_ENGINE_DIR}/tests/unit/verify_full_test.py")
endif()
