# One ctest per behaviour test in tests/oracle_tests.py.
# SPDX-License-Identifier: AGPL-3.0-only
find_package(Python3 3.10 COMPONENTS Interpreter REQUIRED)

set(JUCE_ORACLE_TESTS
    b1_runner_reports_juce_9_0_4
    b1_lists_supported_kinds
    b1_cli_usage_errors_exit_2
    b2_value_tree_listener_fixtures_run
    b2_big_integer_records_every_step
    b2_big_integer_steps_that_never_return_time_out
    b2_wav_reads_built_files_and_writes
    b2_aiff_writes_and_records_requested_fields
    b2_truncated_audio_is_reproducible
    b2_flac_reads_files_beside_the_scenario
    b2_flac_writes_the_ramp
    b2_mp3_reads_files_beside_the_scenario
    b2_opus_writes_the_tone
    b2_ogg_keeps_the_file_it_wrote
    b2_format_manager_opens_by_path_and_stream
    b2_sampler_renders_notes
    b2_images_are_decoded_and_filtered
    b2_paths_are_flattened_and_stroked
    b2_state_formats_are_written_and_read
    b2_state_formats_survive_a_crash
    b2_render_draws_clips_and_gradients
    b2_plugin_descriptions_are_written_and_loaded
    b2_midi_collector_places_messages
    b2_playback_records_blocks_and_state
    b2_device_state_is_written_and_restored
    b2_colour_names_are_looked_up
    b2_midi_files_are_read_and_written
    b2_ump_conversions_are_recorded
    b2_crypto_records_layouts
    b2_key_files_are_generated_and_applied
    b2_mistyped_fields_are_errors
    b2_selftest_writes_valid_wav
    b2_manifest_hashes_match_outputs
    b2_scenario_set_hash_matches_reference
    b2_outputs_are_deterministic
    b2_unsupported_kind_is_reported
    b2_malformed_scenario_is_an_error
    b2_out_of_range_integers_are_errors
    b2_refuses_non_empty_output_dir
    b2_syrp_scenarios_run
    b3_workflow_lint
    b3_release_dry_run)

file(TO_CMAKE_PATH "${JUCE_ORACLE_SCENARIOS_DIR}" _oracle_scenarios_dir)

foreach(test_name IN LISTS JUCE_ORACLE_TESTS)
    add_test(NAME ${test_name}
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tests/oracle_tests.py"
                ${test_name} $<TARGET_FILE:juce-oracle>
                "${CMAKE_CURRENT_BINARY_DIR}/test-work/${test_name}"
                "${_oracle_scenarios_dir}")
    set_tests_properties(${test_name} PROPERTIES SKIP_RETURN_CODE 77 LABELS "${test_name}")
endforeach()
