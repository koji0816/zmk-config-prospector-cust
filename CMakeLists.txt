cmake_minimum_required(VERSION 3.20.0)

# FORCE traditional approach to ensure BLE API linking works
# The modern zmk_library approach may not link BLE symbols correctly
zephyr_include_directories(include)
zephyr_include_directories(${APPLICATION_SOURCE_DIR}/include)

# Add status advertisement support - EXACTLY like rgbled-widget
if(CONFIG_ZMK_STATUS_ADVERTISEMENT)
        target_sources(app PRIVATE src/status_advertisement.c)
endif()

# Add scanner mode support.
# status_scanner.c = BLE receive layer, scanner_core.c = keyboard state.
# Both are shield-agnostic and shared by every scanner shield.
if(CONFIG_PROSPECTOR_MODE_SCANNER)
        target_sources(app PRIVATE src/status_scanner.c)
        target_sources(app PRIVATE src/scanner_core.c)

        # Get version string for scanner version display (base: upstream v2.2.3)
        set(PROSPECTOR_VERSION_STR "v2.2.3-cust")
        execute_process(
                COMMAND git describe --tags --exact-match
                WORKING_DIRECTORY ${ZEPHYR_CURRENT_MODULE_DIR}
                OUTPUT_VARIABLE PROSPECTOR_GIT_DESCRIBE
                OUTPUT_STRIP_TRAILING_WHITESPACE
                ERROR_QUIET
                RESULT_VARIABLE GIT_RESULT
        )
        if(GIT_RESULT EQUAL 0 AND PROSPECTOR_GIT_DESCRIBE MATCHES "^v[0-9]+\\.[0-9]+\\.[0-9]+")
                if(PROSPECTOR_GIT_DESCRIBE MATCHES "-cust")
                        set(PROSPECTOR_VERSION_STR "${PROSPECTOR_GIT_DESCRIBE}")
                else()
                        set(PROSPECTOR_VERSION_STR "${PROSPECTOR_GIT_DESCRIBE}-cust")
                endif()
        endif()
        zephyr_compile_definitions(PROSPECTOR_GIT_VERSION="${PROSPECTOR_VERSION_STR}")
        message(STATUS "Prospector module version: ${PROSPECTOR_VERSION_STR}")
endif()

# DISABLED FOR DEBUG: Custom display/LVGL drivers may be causing boot issues
# Display_test works without these - use Zephyr's built-in drivers instead
# if(CONFIG_SHIELD_PROSPECTOR_ADAPTER OR CONFIG_SHIELD_PROSPECTOR_SCANNER)
#         add_subdirectory(${ZEPHYR_CURRENT_MODULE_DIR}/drivers/display)
#         add_subdirectory(${ZEPHYR_CURRENT_MODULE_DIR}/modules/lvgl)
# endif()

if(CONFIG_SHIELD_PROSPECTOR_ADAPTER)
        if(CONFIG_DT_HAS_ZMK_BEHAVIOR_CAPS_WORD_ENABLED)
                target_sources(app PRIVATE src/events/caps_word_state_changed.c)
                set_source_files_properties(
                        ${APPLICATION_SOURCE_DIR}/src/behaviors/behavior_caps_word.c
                        TARGET_DIRECTORY app
                        PROPERTIES HEADER_FILE_ONLY ON)
                target_sources(app PRIVATE src/behaviors/behavior_caps_word.c)
        endif()

        target_sources(app PRIVATE src/events/split_central_status_changed.c)
        target_sources(app PRIVATE src/split/bluetooth/central_status_changed_observer.c)
endif()

# Scanner shield sources are handled by boards/shields/prospector_scanner/CMakeLists.txt