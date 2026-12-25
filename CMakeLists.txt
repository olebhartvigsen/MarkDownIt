cmake_minimum_required(VERSION 3.20)
project(MarkDownIt LANGUAGES C CXX)

# The oldest macOS the app supports. It has to be set before the
# targets are created, because it decides the compiler flags.
if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0")
endif()

# The architectures the macOS build produces. Apple Silicon is the
# default, because that is what the runner has. A universal binary is
# one setting away:
#
#     cmake -B build-mac -DMARKDOWNIT_MAC_ARCHS="arm64;x86_64"
#
set(MARKDOWNIT_MAC_ARCHS "arm64" CACHE STRING
    "The macOS architectures to build")
if(APPLE AND NOT CMAKE_OSX_ARCHITECTURES)
    set(CMAKE_OSX_ARCHITECTURES "${MARKDOWNIT_MAC_ARCHS}")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Static runtime so the exe has zero redistributable deps.
set(CMAKE_MSVC_RUNTIME_LIBRARY
    "$<$<CONFIG:Debug>:MultiThreadedDebug>$<$<CONFIG:Release>:MultiThreaded>$<$<CONFIG:RelWithDebInfo>:MultiThreaded>$<$<CONFIG:MinSizeRel>:MultiThreaded>"
)

# The one source manifest. Every target composes the shared source pools
# from cmake/sources.cmake; tools/check_sources_listed.py holds the
# groups and the targets to the usage declared there.
include(cmake/sources.cmake)

# md4c: vendored markdown parser (MIT, release-0.5.3, tag commit 472c417).
add_library(md4c STATIC third_party/md4c/md4c.c)
target_include_directories(md4c PUBLIC third_party/md4c)
if(MSVC)
    target_compile_options(md4c PRIVATE /W1)
endif()


# miniz: vendored zlib-compatible compression (MIT, 3.0.2 amalgamation).
# The zlib-compatible names stay enabled so pdfio's zlib include can be
# routed to third_party/miniz/zlib.h.
add_library(miniz STATIC third_party/miniz/miniz.c)
target_include_directories(miniz PUBLIC third_party/miniz)
if(MSVC)
    target_compile_options(miniz PRIVATE /W1)
endif()

# pugixml: vendored XML parser for the OOXML parts of a .docx (MIT, 1.15).
add_library(pugixml STATIC third_party/pugixml/pugixml.cpp)
target_include_directories(pugixml PUBLIC third_party/pugixml)
if(MSVC)
    target_compile_options(pugixml PRIVATE /W1)
endif()

# pdfio: vendored PDF reader/writer (Apache-2.0, 1.6.5).
# third_party/miniz is listed first so pdfio's unconditional zlib.h include
# resolves to the vendored miniz shim instead of a system zlib.
add_library(pdfio STATIC
    third_party/pdfio/pdfio-aes.c
    third_party/pdfio/pdfio-array.c
    third_party/pdfio/pdfio-common.c
    third_party/pdfio/pdfio-content.c
    third_party/pdfio/pdfio-crypto.c
    third_party/pdfio/pdfio-dict.c
    third_party/pdfio/pdfio-file.c
    third_party/pdfio/pdfio-md5.c
    third_party/pdfio/pdfio-object.c
    third_party/pdfio/pdfio-page.c
    third_party/pdfio/pdfio-rc4.c
    third_party/pdfio/pdfio-sha256.c
    third_party/pdfio/pdfio-stream.c
    third_party/pdfio/pdfio-string.c
    third_party/pdfio/pdfio-token.c
    third_party/pdfio/pdfio-value.c
    third_party/pdfio/ttf.c
)
set_target_properties(pdfio PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
target_include_directories(pdfio
    PRIVATE third_party/miniz
    PUBLIC third_party/pdfio
)
target_link_libraries(pdfio PRIVATE miniz)
if(MSVC)
    target_compile_options(pdfio PRIVATE /W1)
    target_compile_definitions(pdfio PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

# Windows Ribbon Framework: compile ribbon.xml with UICC.exe
if(MSVC)
    if(NOT UICC_EXE)
        file(GLOB UICC_CANDIDATES
            "C:/Program Files (x86)/Windows Kits/10/bin/*/x64/uicc.exe"
            "C:/Program Files/Windows Kits/10/bin/*/x64/uicc.exe"
            "C:/Program Files (x86)/Windows Kits/10/bin/*/x86/uicc.exe"
        )
        if(UICC_CANDIDATES)
            list(SORT UICC_CANDIDATES COMPARE NATURAL ORDER DESCENDING)
            list(GET UICC_CANDIDATES 0 UICC_EXE)
        endif()
    endif()

    if(NOT UICC_EXE)
        message(WARNING "UICC.exe not found. Ribbon will not be built.")
        set(RIBBON_AVAILABLE FALSE)
    else()
        message(STATUS "Using UICC: ${UICC_EXE}")
        set(RIBBON_AVAILABLE TRUE)
    endif()

    set(RIBBON_XML ${CMAKE_CURRENT_SOURCE_DIR}/src/ribbon.xml)
    set(RIBBON_OUT_DIR ${CMAKE_CURRENT_BINARY_DIR}/ribbon)
    set(RIBBON_HEADER ${RIBBON_OUT_DIR}/ribbonUI.h)
    set(RIBBON_RC2 ${RIBBON_OUT_DIR}/ribbonUI.rc2)
    set(RIBBON_BML ${RIBBON_OUT_DIR}/ribbonUI.bml)

    if(RIBBON_AVAILABLE)
        # Step 1: Compile ribbon.xml -> ribbonUI.h + ribbonUI.rc2 + ribbonUI.bml
        add_custom_command(
            OUTPUT ${RIBBON_HEADER} ${RIBBON_RC2} ${RIBBON_BML}
            COMMAND ${CMAKE_COMMAND} -E make_directory ${RIBBON_OUT_DIR}
            COMMAND ${UICC_EXE} ${RIBBON_XML} ${RIBBON_BML}
                /header:${RIBBON_HEADER}
                /res:${RIBBON_RC2}
                /name:MARKDOWNIT
            DEPENDS ${RIBBON_XML}
            COMMENT "Compiling Ribbon markup (UICC)"
            VERBATIM
        )

        # Step 2: Compile the RC file to a .res using rc.exe.
        # Find rc.exe in the Windows SDK.
        file(GLOB RC_CANDIDATES
            "C:/Program Files (x86)/Windows Kits/10/bin/*/x64/rc.exe"
            "C:/Program Files (x86)/Windows Kits/10/bin/*/x86/rc.exe"
        )
        list(SORT RC_CANDIDATES COMPARE NATURAL ORDER DESCENDING)
        if(RC_CANDIDATES)
            list(GET RC_CANDIDATES 0 RC_EXE)
        endif()
        # The app.rc includes ribbonUI.rc2 which references ribbonUI.bml.
        # Both are in RIBBON_OUT_DIR.
        set(RIBBON_RC ${CMAKE_CURRENT_SOURCE_DIR}/src/app.rc)
        set(RIBBON_RES ${RIBBON_OUT_DIR}/app.res)
        add_custom_command(
            OUTPUT ${RIBBON_RES}
            COMMAND ${RC_EXE} /nologo /r /I${RIBBON_OUT_DIR} /I${CMAKE_CURRENT_SOURCE_DIR}/src /fo${RIBBON_RES} ${RIBBON_RC}
            DEPENDS ${RIBBON_RC} ${RIBBON_RC2} ${RIBBON_BML} ${CMAKE_CURRENT_SOURCE_DIR}/src/app.manifest
            COMMENT "Compiling Ribbon RC resource"
            VERBATIM
        )
        add_custom_target(ribbon_markup ALL DEPENDS ${RIBBON_RES})
    endif()
endif()

# Main application.
#
# The Win32 sources only build on Windows, and the macOS build has its
# own target, so the Windows target is not defined there.
if(NOT APPLE)
add_executable(MarkDownIt WIN32
    ${MARKDOWNIT_CORE_SOURCES}
    ${MARKDOWNIT_SVG_SHARED_SOURCES}
    ${MARKDOWNIT_MERMAID_SOURCES}
    ${MARKDOWNIT_MERMAID_STATE_SOURCES}
    ${MARKDOWNIT_OFFICE_SOURCES}
    ${MARKDOWNIT_WINDOWS_APP_SOURCES}
    ${MARKDOWNIT_DOCUMENT_RENDERER_SOURCES}
    ${MARKDOWNIT_WINDOWS_RENDERER_SOURCES}
    src/main.cpp
    src/app.cpp
    src/renderer.cpp
    src/mermaid/painter.cpp
    src/colortext.cpp
    src/imagehelper.cpp
    src/filewatch.cpp
    src/ribbon.cpp
    src/textlayout_dwrite.cpp
    src/findbar.cpp
    src/outlinepane.cpp
    src/fileassoc.cpp
    src/print_win.cpp
    src/print_winrt.cpp
    src/welcome_screen.cpp
    src/welcome_palette.cpp
    src/svgdoc.cpp
)

if(MSVC AND RIBBON_AVAILABLE)
    # The Windows SDK keeps per-arch import libs under Lib/*/um/<arch>.
    # Cross builds (-A ARM64) must link the arm64 flavor of uiribbon and
    # propsys, not the x64 one.
    if(CMAKE_GENERATOR_PLATFORM MATCHES "ARM64")
        set(SDK_UM_ARCH arm64)
    else()
        set(SDK_UM_ARCH x64)
    endif()

    target_include_directories(MarkDownIt PRIVATE
        src
        ${RIBBON_OUT_DIR}
    )
    add_dependencies(MarkDownIt ribbon_markup)

    # Pass the .res file directly to the linker via LINK_FLAGS.
    # CMake's VS generator doesn't handle .res in target_sources properly,
    # so we add it to LINK_FLAGS which passes it directly to link.exe.
    # Convert to Windows-style path for MSVC.
    file(TO_NATIVE_PATH "${RIBBON_RES}" RIBBON_RES_NATIVE)
    set_property(TARGET MarkDownIt APPEND PROPERTY LINK_FLAGS "${RIBBON_RES_NATIVE}")

    # uiribbon.lib and propsys.lib
    if(NOT UIRIBBON_LIB)
        file(GLOB SDK_LIB_DIRS
            "C:/Program Files (x86)/Windows Kits/10/Lib/*/um/${SDK_UM_ARCH}"
            "C:/Program Files/Windows Kits/10/Lib/*/um/${SDK_UM_ARCH}"
        )
        list(SORT SDK_LIB_DIRS COMPARE NATURAL ORDER DESCENDING)
        if(SDK_LIB_DIRS)
            list(GET SDK_LIB_DIRS 0 SDK_LIB_DIR)
            find_library(UIRIBBON_LIB NAMES uiribbon HINTS ${SDK_LIB_DIR})
        endif()
    endif()
    if(NOT PROPSYS_LIB)
        if(NOT SDK_LIB_DIR)
            file(GLOB SDK_LIB_DIRS
                "C:/Program Files (x86)/Windows Kits/10/Lib/*/um/${SDK_UM_ARCH}"
                "C:/Program Files/Windows Kits/10/Lib/*/um/${SDK_UM_ARCH}"
            )
            list(SORT SDK_LIB_DIRS COMPARE NATURAL ORDER DESCENDING)
            if(SDK_LIB_DIRS)
                list(GET SDK_LIB_DIRS 0 SDK_LIB_DIR)
            endif()
        endif()
        if(SDK_LIB_DIR)
            find_library(PROPSYS_LIB NAMES propsys HINTS ${SDK_LIB_DIR})
        endif()
    endif()
    if(UIRIBBON_LIB)
        set(UIRIBBON_LINK_LIB ${UIRIBBON_LIB})
    endif()
    if(PROPSYS_LIB)
        set(PROPSYS_LINK_LIB ${PROPSYS_LIB})
    endif()
    message(STATUS "Using uiribbon.lib: ${UIRIBBON_LIB}")
    message(STATUS "Using propsys.lib: ${PROPSYS_LIB}")
endif() # MSVC AND RIBBON_AVAILABLE

target_link_libraries(MarkDownIt PRIVATE
    md4c
    miniz
    pugixml
    pdfio
    d2d1
    dwrite
    user32
    imm32
    gdi32
    ole32
    oleaut32
    oleacc
    shell32
    shlwapi
    comctl32
    # The frame, the scrollbars and the ribbon's dark property: DWM and
    # uxtheme are OS components on every supported Windows.
    dwmapi
    uxtheme
    windowscodecs
    winhttp
    # WinHttpTelemetrySink reads the app version from the version resource
    # that src/app.rc compiles in (VerQueryValueW).
    version
    comdlg32
    # The modern print contract: the D3D11 preview surfaces, DXGI, and
    # the OS loader for the C++/WinRT headers (an OS component, nothing
    # new ships with the exe).
    d3d11
    dxgi
    windowsapp
    ${UIRIBBON_LINK_LIB}
    ${PROPSYS_LINK_LIB}
)

target_compile_definitions(MarkDownIt PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

if(MSVC)
    target_compile_options(MarkDownIt PRIVATE /W4)
endif()

endif() # NOT APPLE

# The linker auto-generates a manifest from the
# #pragma comment(linker, "/manifestdependency:...") in main.cpp,
# which enables ComCtl32 v6 (visual styles) for the ribbon framework.

# Tests
option(BUILD_TESTS "Build test binary" OFF)
if(BUILD_TESTS AND APPLE)
    # The macOS test target. It compiles the same suite the Windows build
    # compiles, with two differences:
    #   * findbar_window_test.cpp is a real Win32 window test, so it stays
    #     on Windows. The navigation it covers is tested through the
    #     portable FindBarModel instead, in findstate_test.cpp.
    #   * the layout cache asks the platform-neutral text layout seam,
    #     which the macOS build answers with Core Text.
    add_executable(MarkDownIt.tests
        tests/parser_smoke.cpp
        tests/textbuffer_test.cpp
        tests/caret_test.cpp
        tests/mousegesture_test.cpp
        tests/hittest_test.cpp
        tests/editcontroller_test.cpp
        tests/composition_test.cpp
        tests/navigation_test.cpp
        tests/undo_test.cpp
        tests/incremental_test.cpp
        tests/analytics_test.cpp
        tests/clipboard_test.cpp
        tests/formatting_test.cpp
        tests/clear_format_test.cpp
        tests/autoformat_test.cpp
        tests/inputfilter_test.cpp
        tests/editor_features_test.cpp
        tests/findstate_test.cpp
        tests/unicode_fold_test.cpp
        tests/findbar_ids_test.cpp
        tests/markers_test.cpp
        tests/outline_test.cpp
        tests/table_interaction_test.cpp
        tests/tableedit_test.cpp
        tests/fake_engine_test.cpp
        tests/seam_conformance_test.cpp
        tests/range_highlights_test.cpp
        tests/layout_golden_test.cpp
        tests/command_table_test.cpp
        tests/commandstate_test.cpp
        tests/thememode_test.cpp
        tests/palette_contrast_test.cpp
        tests/filewatch_model_test.cpp
        tests/paragraph_list_quote_test.cpp
        # The transcript replay of the inline formatting family
        # (family 3): reads tests/transcripts/inline_formatting from
        # the repo root, the way the perf harness reads its fixture.
        tests/documentcontroller_transcript_test.cpp
        # Family 6: what a file becomes in the editor and back (BOM,
        # line ends, the .mmd and .svg fence).
        tests/documentfile_test.cpp
        tests/csv_test.cpp
        tests/csvfilter_test.cpp
        tests/csvdocument_test.cpp
        tests/csvedit_test.cpp
        tests/caret_rect_test.cpp
        tests/find_table_test.cpp
        tests/linegutter_test.cpp
        tests/settings_test.cpp
        tests/settings_model_test.cpp
        tests/json_test.cpp
        tests/jsonedit_test.cpp
        tests/json_view_test.cpp
        tests/source_view_typing_test.cpp
        tests/code_table_layout_test.cpp
        tests/run_spans_test.cpp
        tests/svg_mermaid_layout_test.cpp
        tests/display_player_test.cpp
        tests/print_paint_test.cpp
        tests/print_pages_test.cpp
        tests/print_pdf_test.cpp
        tests/mermaid_model_test.cpp
        tests/mermaid_parse_test.cpp
        tests/mermaid_class_golden_test.cpp
        tests/mermaid_state_golden_test.cpp
        tests/mermaid_layout_test.cpp
        tests/mermaid_elk_profile_test.cpp
        tests/mermaid_golden_test.cpp
        tests/mermaid_elk_fixtures_test.cpp
        tests/mermaid_elk_golden_test.cpp
        tests/mermaid_validation_test.cpp
        tests/mermaid_pie_golden_test.cpp
        tests/mermaid_pie_label_test.cpp
        tests/mermaid_seq_golden_test.cpp
        tests/mermaid_gantt_test.cpp
        tests/mermaid_swimlanes_test.cpp
        tests/mermaid_measure_test.cpp
        tests/dom_mermaid_test.cpp
        tests/mermaid_cache_test.cpp
        tests/theme_test.cpp
        tests/theme_alias_test.cpp
        tests/caret_record_test.cpp
        tests/imagepath_test.cpp
        tests/markdown_style_test.cpp
        tests/perf_harness.cpp
        tests/test_main.cpp
        tests/svgtext_test.cpp
        tests/svglink_test.cpp
        tests/svg_interaction_fuzz_test.cpp
        tests/svg_interaction_hit_test.cpp
        tests/svg_selector_test.cpp
        tests/svg_css_cascade_test.cpp
        tests/svg_css_restyle_test.cpp
        tests/svg_keyboard_test.cpp
        tests/svg_visibility_test.cpp
        tests/svg_focus_test.cpp
        tests/svg_fragment_test.cpp
        tests/svg_smil_timing_test.cpp
        tests/svg_link_action_test.cpp
        tests/zoommodel_test.cpp
        tests/zoomhud_test.cpp
        tests/office_interop_smoke_test.cpp
        tests/office_docx_import_test.cpp
        tests/office_docx_export_test.cpp
        tests/office_pdf_export_test.cpp
        tests/office_pdf_import_test.cpp
        tests/office_markdown_bridge_test.cpp
        tests/office_session_test.cpp
        tests/table_picker_test.cpp
        ${MARKDOWNIT_CORE_SOURCES}
        ${MARKDOWNIT_DOCUMENT_RENDERER_SOURCES}
        ${MARKDOWNIT_SVG_SHARED_SOURCES}
        ${MARKDOWNIT_MERMAID_SOURCES}
        ${MARKDOWNIT_MERMAID_STATE_SOURCES}
        ${MARKDOWNIT_OFFICE_SOURCES}
        src/textlayout_coretext.cpp
    )
    target_include_directories(MarkDownIt.tests PRIVATE
        src
        tests
        tests/mermaid
        third_party/md4c
        third_party/miniz
        third_party/pugixml
        third_party/pdfio
    )
    target_link_libraries(MarkDownIt.tests PRIVATE
        md4c
        miniz
        pugixml
        pdfio
        # The text layout of the shared core is Core Text on macOS, and
        # the text engine makes its colors and paths with Core Graphics.
        "-framework CoreGraphics"
        "-framework CoreText"
        "-framework CoreFoundation"
        # The font registration goes through Foundation and AppKit, so
        # the test binary links them too.
        "-framework AppKit"
    )
    target_compile_features(MarkDownIt.tests PRIVATE cxx_std_17)
    set_target_properties(MarkDownIt.tests PROPERTIES
        MACOSX_BUNDLE OFF
        WIN32_EXECUTABLE OFF
    )
    # The app layer's text engine, with its test, so the Core Text
    # measure path runs in CI and not only on real hardware.
    target_compile_options(MarkDownIt.tests PRIVATE -Wall -Wextra -Wpedantic)
    target_sources(MarkDownIt.tests PRIVATE
        tests/settings_mac_test.cpp
        tests/clipboard_mac_test.mm
        tests/settings_window_mac_test.mm
        tests/text_engine_mac_test.cpp
        tests/svg_native_mac_test.mm
        tests/svg_interaction_mac_test.mm
        tests/document_renderer_test.cpp
        tests/source_view_pitch_test.cpp
        tests/source_view_caret_test.cpp
        tests/welcome_screen_test.cpp
        src/macos/text_engine_mac.cpp
        src/macos/clipboard_mac.mm
        src/macos/fonts_mac.mm
        src/macos/crash_trace_mac.cpp
        src/macos/settings_mac.cpp
        src/macos/settings_window_mac.mm
        # The renderer's layout arithmetic, driven by its test with a
        # fixed text engine, so the typography runs in CI and not only
        # on real hardware. The renderer links the pieces it draws with.
        src/macos/image_mac.mm
        src/macos/image_draw_mac.mm
        src/macos/svg_raster_mac.cpp
        src/mermaid/painter.cpp
        src/welcome_screen.cpp
        src/welcome_palette.cpp
    )
elseif(BUILD_TESTS)
    add_executable(MarkDownIt.tests
        tests/parser_smoke.cpp
        tests/textbuffer_test.cpp
        tests/caret_test.cpp
        tests/mousegesture_test.cpp
        tests/hittest_test.cpp
        tests/editcontroller_test.cpp
        tests/composition_test.cpp
        tests/navigation_test.cpp
        tests/undo_test.cpp
        tests/incremental_test.cpp
        tests/analytics_test.cpp
        tests/renderer_win_test.cpp
        tests/source_view_pitch_test.cpp
        tests/source_view_caret_test.cpp
        tests/clipboard_test.cpp
        tests/formatting_test.cpp
        tests/autoformat_test.cpp
        tests/inputfilter_test.cpp
        tests/editor_features_test.cpp
        tests/findstate_test.cpp
        tests/unicode_fold_test.cpp
        tests/findbar_ids_test.cpp
        tests/findbar_window_test.cpp
        tests/svgdoc_transform_test.cpp
        tests/markers_test.cpp
        tests/outline_test.cpp
        tests/table_interaction_test.cpp
        tests/tableedit_test.cpp
        tests/fake_engine_test.cpp
        tests/seam_conformance_test.cpp
        tests/range_highlights_test.cpp
        tests/layout_golden_test.cpp
        tests/command_table_test.cpp
        tests/commandstate_test.cpp
        tests/thememode_test.cpp
        tests/palette_contrast_test.cpp
        tests/filewatch_model_test.cpp
        tests/paragraph_list_quote_test.cpp
        # The transcript replay of the inline formatting family
        # (family 3): reads tests/transcripts/inline_formatting from
        # the repo root, the way the perf harness reads its fixture.
        tests/documentcontroller_transcript_test.cpp
        # Family 6: what a file becomes in the editor and back (BOM,
        # line ends, the .mmd and .svg fence).
        tests/documentfile_test.cpp
        tests/csv_test.cpp
        tests/csvfilter_test.cpp
        tests/csvdocument_test.cpp
        tests/csvedit_test.cpp
        tests/caret_rect_test.cpp
        tests/find_table_test.cpp
        tests/linegutter_test.cpp
        tests/settings_test.cpp
        tests/settings_model_test.cpp
        tests/settings_window_win_test.cpp
        tests/json_test.cpp
        tests/jsonedit_test.cpp
        tests/json_view_test.cpp
        tests/source_view_typing_test.cpp
        tests/code_table_layout_test.cpp
        tests/run_spans_test.cpp
        tests/svg_mermaid_layout_test.cpp
        tests/display_player_test.cpp
        tests/print_paint_test.cpp
        tests/print_pages_test.cpp
        tests/print_pdf_test.cpp
        tests/svg_interaction_win_test.cpp
        # The Windows renderer test (batch 5.3): the selection wash
        # twin through the walk engine seam, with COM shims that
        # compile against the real SDK on the Windows runner.
        tests/mermaid_legacy_test.cpp
        tests/mermaid_model_test.cpp
        tests/mermaid_parse_test.cpp
        tests/mermaid_class_golden_test.cpp
        tests/mermaid_state_golden_test.cpp
        tests/mermaid_layout_test.cpp
        tests/mermaid_elk_profile_test.cpp
        tests/mermaid_golden_test.cpp
        tests/mermaid_elk_fixtures_test.cpp
        tests/mermaid_elk_golden_test.cpp
        tests/mermaid_validation_test.cpp
        tests/mermaid_pie_golden_test.cpp
        tests/mermaid_pie_label_test.cpp
        tests/mermaid_seq_golden_test.cpp
        tests/mermaid_gantt_test.cpp
        tests/mermaid_swimlanes_test.cpp
        tests/mermaid_measure_test.cpp
        tests/dom_mermaid_test.cpp
        tests/mermaid_cache_test.cpp
        tests/theme_test.cpp
        tests/theme_alias_test.cpp
        tests/caret_record_test.cpp
        tests/imagepath_test.cpp
        tests/markdown_style_test.cpp
        tests/perf_harness.cpp
        tests/test_main.cpp
        tests/svgtext_test.cpp
        tests/svglink_test.cpp
        tests/svg_interaction_fuzz_test.cpp
        tests/svg_interaction_hit_test.cpp
        tests/svg_selector_test.cpp
        tests/svg_css_cascade_test.cpp
        tests/svg_css_restyle_test.cpp
        tests/svg_keyboard_test.cpp
        tests/svg_visibility_test.cpp
        tests/svg_focus_test.cpp
        tests/svg_fragment_test.cpp
        tests/svg_smil_timing_test.cpp
        tests/svg_link_action_test.cpp
        tests/zoommodel_test.cpp
        tests/zoomhud_test.cpp
        tests/office_interop_smoke_test.cpp
        tests/office_docx_import_test.cpp
        tests/office_docx_export_test.cpp
        tests/office_pdf_export_test.cpp
        tests/office_pdf_import_test.cpp
        tests/office_markdown_bridge_test.cpp
        tests/office_session_test.cpp
        tests/table_picker_test.cpp
        ${MARKDOWNIT_CORE_SOURCES}
        ${MARKDOWNIT_SVG_SHARED_SOURCES}
        ${MARKDOWNIT_MERMAID_SOURCES}
        ${MARKDOWNIT_MERMAID_STATE_SOURCES}
        ${MARKDOWNIT_MERMAID_LEGACY_SOURCES}
        ${MARKDOWNIT_OFFICE_SOURCES}
        ${MARKDOWNIT_WINDOWS_APP_SOURCES}
        ${MARKDOWNIT_DOCUMENT_RENDERER_SOURCES}
        ${MARKDOWNIT_WINDOWS_RENDERER_SOURCES}
        # The Windows renderer chain the batch 5.3 twin drives: the
        # painters the wash test renders through, the shared diagram
        # painter, the DirectWrite Mermaid measure the painters charge,
        # and the real image loader the painters call
        # (the twin fixtures carry no image URLs, so it only links).
        src/renderer.cpp
        src/mermaid/painter.cpp
        src/imagehelper.cpp
        src/textlayout_dwrite.cpp
        src/findbar.cpp
        src/svgdoc.cpp
        src/welcome_screen.cpp
        src/welcome_palette.cpp
        tests/welcome_screen_test.cpp
    )
    target_link_libraries(MarkDownIt.tests PRIVATE
        md4c
        miniz
        pugixml
        pdfio
        user32
        advapi32
        gdi32
        d2d1
        dwrite
        d3d11
        dxgi
        ole32
        shell32
        shlwapi
        windowscodecs
        winhttp
        # The WinHTTP telemetry transport builds into this target too, and
        # it reads the app version with VerQueryValueW.
        version
    )
    target_include_directories(MarkDownIt.tests PRIVATE
        src
        tests
        tests/mermaid
        third_party/md4c
        third_party/miniz
        third_party/pugixml
        third_party/pdfio
    )
    target_compile_definitions(MarkDownIt.tests PRIVATE
        UNICODE
        _UNICODE
        WIN32_LEAN_AND_MEAN
        NOMINMAX
    )
    set_target_properties(MarkDownIt.tests PROPERTIES WIN32_EXECUTABLE OFF)
    if(MSVC)
        target_compile_options(MarkDownIt.tests PRIVATE /W4)
    endif()
endif()

# Both platforms record the unchanged macOS SVG scene with injected metrics.
# The pinned tests/fixtures/wpt-svg cases are also drawn through this executable.
if(BUILD_TESTS)
    add_executable(MarkDownIt.svg-parity
        tests/svg_parity_dump.cpp
        src/macos/svg_mac.cpp
        src/svgtext.cpp
        src/svglink.cpp
        src/svgsmil.cpp
        src/svginteraction.cpp
    )
    target_include_directories(MarkDownIt.svg-parity PRIVATE src)
    target_link_libraries(MarkDownIt.svg-parity PRIVATE pugixml)
    if(WIN32)
        target_sources(MarkDownIt.svg-parity PRIVATE src/svgdoc.cpp)
        target_compile_definitions(MarkDownIt.svg-parity PRIVATE
            UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
        target_link_libraries(MarkDownIt.svg-parity PRIVATE
            d2d1 dwrite d3d11 dxgi ole32 shell32 shlwapi)
    endif()
    target_compile_features(MarkDownIt.svg-parity PRIVATE cxx_std_17)
    set_target_properties(MarkDownIt.svg-parity PROPERTIES WIN32_EXECUTABLE OFF)
endif()

# Shared interaction state dump; Windows and macOS run the same fake-model binary.
if(BUILD_TESTS)
    add_executable(MarkDownIt.svg-interaction-dump
        tests/svg_interaction_dump.cpp
        src/svgtree.cpp
        src/svginteraction.cpp
    )
    target_include_directories(MarkDownIt.svg-interaction-dump PRIVATE src)
    target_link_libraries(MarkDownIt.svg-interaction-dump PRIVATE pugixml)
    target_compile_features(MarkDownIt.svg-interaction-dump PRIVATE cxx_std_17)
    set_target_properties(MarkDownIt.svg-interaction-dump PROPERTIES WIN32_EXECUTABLE OFF)
endif()

# Portable shared SVG test executable. Keeps Linux sanitizer jobs independent
# of the platform-only MarkDownIt.tests target.
if(BUILD_TESTS AND NOT WIN32)
    add_executable(MarkDownIt.svg-tests
        tests/test_main.cpp
        tests/svglink_test.cpp
        tests/svgtext_test.cpp
        tests/svg_interaction_fuzz_test.cpp
        tests/svg_interaction_hit_test.cpp
        tests/svg_selector_test.cpp
        tests/svg_css_cascade_test.cpp
        tests/svg_css_restyle_test.cpp
        tests/svg_keyboard_test.cpp
        tests/svg_visibility_test.cpp
        tests/svg_focus_test.cpp
        tests/svg_fragment_test.cpp
        tests/svg_smil_timing_test.cpp
        tests/svg_link_action_test.cpp
        src/svgtree.cpp
        src/svginteraction.cpp
        src/svgsmil.cpp
        src/svglink.cpp
        src/macos/svg_mac.cpp
        src/svgtext.cpp
    )
    target_include_directories(MarkDownIt.svg-tests PRIVATE src tests)
    target_link_libraries(MarkDownIt.svg-tests PRIVATE pugixml)
    target_compile_features(MarkDownIt.svg-tests PRIVATE cxx_std_17)
endif()

# Both platforms lay out the parity fixtures with the fixed-width fake
# text engine (tests/fake_text_engine.h) and write a canonical JSON
# dump: block order, rectangles, line breaks, table column widths,
# list marker positions and the display list. The CI parity job
# compares a platform's own dump against the committed golden in
# tests/layout-golden/, then the Windows dump directly against the
# macOS one, the backstop if a golden was updated wrongly
# (references/platform-parity.md, "Layout dump parity").
if(BUILD_TESTS)
    add_executable(MarkDownIt.layout-parity
        tests/layout_parity_dump.cpp
        src/parser.cpp
        src/layout/break_heading_layout.cpp
        src/layout/text_runs.cpp
        src/layout/paragraph_layout.cpp
        src/layout/quote_layout.cpp
        src/layout/list_layout.cpp
        src/layout/code_layout.cpp
        src/layout/table_layout.cpp
        src/layout/json_tree_layout.cpp
        src/linegutter.cpp
        src/layout/svg_mermaid_layout.cpp
        src/layout/display_player.cpp
        src/svgtext.cpp
        src/svglink.cpp
        src/json.cpp
        ${MARKDOWNIT_MERMAID_SOURCES}
        ${MARKDOWNIT_MERMAID_STATE_SOURCES}
    )
    target_include_directories(MarkDownIt.layout-parity PRIVATE src tests)
    target_link_libraries(MarkDownIt.layout-parity PRIVATE md4c pugixml)
    if(WIN32)
        target_compile_definitions(MarkDownIt.layout-parity PRIVATE
            UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
    endif()
    target_compile_features(MarkDownIt.layout-parity PRIVATE cxx_std_17)
    set_target_properties(MarkDownIt.layout-parity PROPERTIES
        WIN32_EXECUTABLE OFF)
endif()

# ============================================================================
# macOS
# ============================================================================
#
# The macOS app is a PARALLEL UI LAYER on the shared core, not a fork. The
# shared sources are compiled as they are; the files under src/macos/ add
# the platform pieces. The Windows build above is untouched.
if(APPLE)
    # The shared core takes its source pools from cmake/sources.cmake:
    # core, Mermaid (with the state diagrams) and Office. The layouts sit
    # behind the textlayout.h seam, which the mac side answers with Core
    # Text. tools/check_sources_listed.py holds this composition to the
    # usage declared in the manifest.
    add_library(markdownit_core STATIC
        ${MARKDOWNIT_CORE_SOURCES}
        ${MARKDOWNIT_DOCUMENT_RENDERER_SOURCES}
        ${MARKDOWNIT_MERMAID_SOURCES}
        ${MARKDOWNIT_MERMAID_STATE_SOURCES}
        ${MARKDOWNIT_OFFICE_SOURCES}
        src/textlayout_coretext.cpp

    )
    target_include_directories(markdownit_core
        PUBLIC
            ${CMAKE_SOURCE_DIR}/src
            ${CMAKE_SOURCE_DIR}/src/office
            ${CMAKE_SOURCE_DIR}/third_party/md4c
            ${CMAKE_SOURCE_DIR}/third_party/miniz
            ${CMAKE_SOURCE_DIR}/third_party/pugixml
            ${CMAKE_SOURCE_DIR}/third_party/pdfio
    )
    target_compile_features(markdownit_core PUBLIC cxx_std_17)
    target_compile_options(markdownit_core PRIVATE -Wall -Wextra -Wpedantic)

    add_executable(MarkDownItMac
        src/macos/main_mac.mm
        src/macos/app_mac.cpp
        src/macos/filewatch_mac.cpp
        src/macos/filewatch_mac.h
        src/macos/content_view_mac.mm
        src/macos/svg_raster_mac.cpp
        src/mermaid/painter.cpp
        src/macos/text_engine_mac.cpp
        src/macos/fonts_mac.mm
        src/macos/system_theme_mac.mm
        src/macos/system_theme_mac.h
        src/macos/settings_window_mac.mm
        src/macos/settings_window_mac.h
        src/macos/clipboard_mac.mm
        src/macos/pdf_ocr_mac.mm
        src/macos/settings_mac.cpp
            src/macos/menu_mac.mm
        src/macos/format_bar_mac.mm
        src/macos/format_bar_mac.h
        src/macos/toolbar_mac.h
        src/macos/outline_pane_mac.cpp
        src/macos/outline_pane_mac.h
        src/macos/outline_nsview_mac.h
        src/macos/outline_nsview_mac.mm
        src/macos/crash_trace_mac.cpp
        src/macos/telemetry_mac.mm
        src/macos/image_mac.mm
        src/macos/image_draw_mac.mm
        src/macos/findbar_mac.mm
        src/macos/print_mac.mm
        src/macos/print_mac.h
        src/macos/toolbar_mac.mm
        src/macos/table_picker_mac.mm
        ${MARKDOWNIT_SVG_SHARED_SOURCES}
        src/welcome_screen.cpp
        src/welcome_palette.cpp
        src/macos/zoom_hud_mac.mm
        src/macos/zoom_hud_mac.h
    )
    # The Objective-C++ sources need the Objective-C runtime and the
    # frameworks, which the C++ sources do not.
    set_source_files_properties(
        src/macos/main_mac.mm
        src/macos/content_view_mac.mm
        src/macos/clipboard_mac.mm
        src/macos/menu_mac.mm
        src/macos/pdf_ocr_mac.mm
        src/macos/image_mac.mm
        src/macos/image_draw_mac.mm
        src/macos/findbar_mac.mm
        src/macos/fonts_mac.mm
        src/macos/toolbar_mac.mm
        src/macos/format_bar_mac.mm
        src/macos/table_picker_mac.mm
        src/macos/zoom_hud_mac.mm
        src/macos/telemetry_mac.mm
        tests/clipboard_mac_test.mm
        PROPERTIES COMPILE_FLAGS "-fobjc-arc"
    )
    target_link_libraries(MarkDownItMac
        PRIVATE
            markdownit_core
            md4c
            miniz
            pugixml
            pdfio
            "-framework Cocoa"
            "-framework CoreGraphics"
            "-framework CoreText"
            "-framework AppKit"
            # CATransaction, so the dark QA state can commit its pixels
            # before the screenshot takes them.
            "-framework QuartzCore"
            "-framework CoreServices"
            "-framework Vision"
    )
    target_compile_features(MarkDownItMac PRIVATE cxx_std_17)
    target_compile_options(MarkDownItMac PRIVATE -Wall -Wextra -Wpedantic)

    # The version lives in the Windows resource script, so the two
    # platforms never drift apart.
    file(READ "${CMAKE_SOURCE_DIR}/src/app.rc" MARKDOWNIT_APP_RC)
    string(REGEX MATCH "FILEVERSION[ \t]+([0-9,]+)" _version_match
           "${MARKDOWNIT_APP_RC}")
    string(REPLACE "," "." _version "${CMAKE_MATCH_1}")
    if(NOT _version)
        set(_version "0.0.0")
    endif()

    # The icon is a resource in the bundle. It comes from the same art
    # the Windows and the Store icons are rendered from.
    set(MARKDOWNIT_MAC_ICON "${CMAKE_SOURCE_DIR}/installer/macos/app.icns")
    set_source_files_properties("${MARKDOWNIT_MAC_ICON}"
        PROPERTIES MACOSX_PACKAGE_LOCATION Resources)

    # The app bundle. CMake lays out Contents/MacOS, Contents/Resources
    # and the Info.plist.
    set(_buildVersion "${_version}")
    execute_process(
        COMMAND git rev-parse --short HEAD
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        OUTPUT_VARIABLE _commit
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET)
    if (_commit)
        set(_buildVersion "${_commit}")
    endif()
    message(STATUS "MarkDownIt build ${_buildVersion}")

    set_target_properties(MarkDownItMac PROPERTIES
        OUTPUT_NAME MarkDownIt
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_INFO_PLIST
            "${CMAKE_SOURCE_DIR}/installer/macos/Info.plist"
        MACOSX_BUNDLE_ICON_FILE "app"
        MACOSX_BUNDLE_BUNDLE_NAME "MarkDownIt"
        MACOSX_BUNDLE_GUI_IDENTIFIER "dk.olebhartvigsen.markdownit"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${_version}"
        # The build number is the commit the bundle came from, so the
        # About panel tells a stale copy from the current one.
        MACOSX_BUNDLE_BUNDLE_VERSION "${_buildVersion}"
    )
    target_sources(MarkDownItMac PRIVATE "${MARKDOWNIT_MAC_ICON}")

    # The bundled fonts. They give the mac build the same faces and the
    # same metrics as the Windows build, so a document lays out the same
    # way on both systems (see src/macos/fonts_mac.h). The copy into the
    # bundle happens at build time, before the signing step runs.
    set(MARKDOWNIT_MAC_FONTS
        "${CMAKE_SOURCE_DIR}/third_party/selawik/Selawik-Regular.ttf"
        "${CMAKE_SOURCE_DIR}/third_party/selawik/Selawik-Bold.ttf"
        "${CMAKE_SOURCE_DIR}/third_party/selawik/Selawik-Semibold.ttf"
        "${CMAKE_SOURCE_DIR}/third_party/cascadia-mono/CascadiaMono-Regular.ttf"
        "${CMAKE_SOURCE_DIR}/third_party/cascadia-mono/CascadiaMono-Bold.ttf"
        "${CMAKE_SOURCE_DIR}/third_party/cascadia-mono/CascadiaMono-Italic.ttf"
        "${CMAKE_SOURCE_DIR}/third_party/cascadia-mono/CascadiaMono-BoldItalic.ttf"
    )
    set_source_files_properties(${MARKDOWNIT_MAC_FONTS}
        PROPERTIES MACOSX_PACKAGE_LOCATION "Resources/Fonts")
    target_sources(MarkDownItMac PRIVATE ${MARKDOWNIT_MAC_FONTS})

    # The native toolbar draws system symbols, so the mac window no
    # longer carries the raster icon set; the Windows ribbon keeps its
    # own copy inside its exe.
endif()  # APPLE

# The tests measure one fixed style so the layout goldens, which pin
# GitHub's numbers, do not move with MARKDOWNIT_STYLE. The style
# profile test names both styles explicitly.
if(BUILD_TESTS)
    target_compile_definitions(MarkDownIt.tests PRIVATE MDI_PIN_STYLE_GITHUB)
endif()
