# SPDX-License-Identifier: MIT
# Copyright (c) 2026-2027 Igusado
cmake_minimum_required(VERSION 3.21)
project(igusa VERSION 0.0.2 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets)
find_package(Threads REQUIRED)

if(MSVC)
    add_compile_options(/utf-8 /W4)
else()
    add_compile_options(-Wall -Wextra)
endif()

# エンジン本体
add_library(igusa STATIC
    include/igusado/igusa/buffer/edithistory.h
    include/igusado/igusa/buffer/encodedmemorybuffer.h
    include/igusado/igusa/buffer/itextbuffer.h
    include/igusado/igusa/buffer/mappedfilebuffer.h
    include/igusado/igusa/buffer/utf8memorybuffer.h
    include/igusado/igusa/common/canceltoken.h
    include/igusado/igusa/common/qtstring.h
    include/igusado/igusa/common/textnavigation.h
    include/igusado/igusa/decoration/inlineobjects.h
    include/igusado/igusa/decoration/isyntaxhighlighter.h
    include/igusado/igusa/decoration/itextdecorations.h
    include/igusado/igusa/decoration/markdownhighlighter.h
    include/igusado/igusa/decoration/textstyle.h
    include/igusado/igusa/detail/piecetextbuffer.h
    include/igusado/igusa/detail/textrendererbase.h
    include/igusado/igusa/editor/compoundtexteditor.h
    include/igusado/igusa/editor/editorinput.h
    include/igusado/igusa/editor/editorsearch.h
    include/igusado/igusa/editor/markdowneditor.h
    include/igusado/igusa/editor/styledtexteditor.h
    include/igusado/igusa/editor/textdocument.h
    include/igusado/igusa/editor/texteditorengine.h
    include/igusado/igusa/io/itextio.h
    include/igusado/igusa/io/mappedfileio.h
    include/igusado/igusa/io/textencoding.h
    include/igusado/igusa/io/textfileio.h
    include/igusado/igusa/layout/ilinemap.h
    include/igusado/igusa/layout/textmeasure.h
    include/igusado/igusa/render/itextrenderer.h
    include/igusado/igusa/render/qttextrenderer.h
    include/igusado/igusa/search/itextsearch.h
    include/igusado/igusa/search/regextextsearch.h
    include/igusado/igusa/search/searchjob.h
    src/igusa/buffer/edithistory.cpp
    src/igusa/buffer/encodedmemorybuffer.cpp
    src/igusa/buffer/itextbuffer.cpp
    src/igusa/buffer/mappedfile.h
    src/igusa/buffer/mappedfile.cpp
    src/igusa/buffer/mappedfilebuffer.cpp
    src/igusa/buffer/piecetextbuffer.cpp
    src/igusa/buffer/piecetree.h
    src/igusa/buffer/piecetree.cpp
    src/igusa/common/textnavigation.cpp
    src/igusa/common/utf8.h
    src/igusa/common/utf8.cpp
    src/igusa/decoration/compounddecorations.h
    src/igusa/decoration/compounddecorations.cpp
    src/igusa/decoration/inlineobjects.cpp
    src/igusa/decoration/itextdecorations.cpp
    src/igusa/decoration/markdownhighlighter.cpp
    src/igusa/decoration/rangedecorations.h
    src/igusa/decoration/rangedecorations.cpp
    src/igusa/decoration/styleddecorations.h
    src/igusa/decoration/styleddecorations.cpp
    src/igusa/decoration/syntaxdecorations.h
    src/igusa/decoration/syntaxdecorations.cpp
    src/igusa/decoration/textstyle.cpp
    src/igusa/editor/compoundtexteditor.cpp
    src/igusa/editor/editorinput.cpp
    src/igusa/editor/editorsearch.cpp
    src/igusa/editor/markdowneditor.cpp
    src/igusa/editor/styledtexteditor.cpp
    src/igusa/editor/textdocument.cpp
    src/igusa/editor/texteditorengine.cpp
    src/igusa/io/charactercodec.h
    src/igusa/io/charactercodec.cpp
    src/igusa/io/charsetconverter.h
    src/igusa/io/charsetconverter.cpp
    src/igusa/io/mappedfileio.cpp
    src/igusa/io/textcodec.h
    src/igusa/io/textcodec.cpp
    src/igusa/io/textencoding.cpp
    src/igusa/io/textfileio.cpp
    src/igusa/layout/linemaps.h
    src/igusa/layout/linemaps.cpp
    src/igusa/layout/rowheights.h
    src/igusa/layout/rowheights.cpp
    src/igusa/layout/textmeasure.cpp
    src/igusa/render/qttextrenderer.cpp
    src/igusa/render/textrendererbase.cpp
    src/igusa/search/regextextsearch.cpp
    src/igusa/search/searchjob.cpp
)
# 使う側には、公開ヘッダーだけを見せる
target_include_directories(igusa PUBLIC include PRIVATE src/igusa)
target_link_libraries(igusa PUBLIC Qt6::Widgets)
if(WIN32)
    target_sources(igusa PRIVATE
        include/igusado/igusa/render/directwritetextrenderer.h
        src/igusa/render/directwritetextrenderer.cpp)
    target_link_libraries(igusa PRIVATE d2d1 dwrite gdi32 user32)
elseif(APPLE)
    # Qt に ICU がないときの、文字コードの変換
    target_link_libraries(igusa PRIVATE "-framework CoreFoundation")
endif()

# GPU の描画エンジン (QRhiWidget)。OFF にすると、関係するファイルを一切ビルドしない。
# QRhi は Qt の版の間の互換性が保証されていないので、Qt を更新してビルドできなくなったときも OFF にする
option(IGUSA_RHI_RENDERER "Build the GPU text renderer based on QRhiWidget (Qt 6.7 or later)" ON)
if(IGUSA_RHI_RENDERER)
    if(Qt6_VERSION VERSION_LESS 6.7)
        message(FATAL_ERROR "IGUSA_RHI_RENDERER needs Qt 6.7 or later. "
            "Configure with -DIGUSA_RHI_RENDERER=OFF to build without it.")
    endif()
    # 非公開ヘッダを使うのは承知の上なので、Qt の警告は出さない
    set(QT_NO_PRIVATE_MODULE_WARNING ON)
    # Qt 6.10 からは、独立したパッケージになっている。見つからない理由が分かるように、QUIET は付けない
    if(NOT TARGET Qt6::GuiPrivate)
        find_package(Qt6 COMPONENTS GuiPrivate)
    endif()
    if(NOT TARGET Qt6::GuiPrivate)
        message(FATAL_ERROR "IGUSA_RHI_RENDERER needs Qt6GuiPrivate, "
            "which was not found for Qt ${Qt6_VERSION} in ${Qt6_DIR}.\n"
            "${Qt6GuiPrivate_NOT_FOUND_MESSAGE}\n"
            "On Linux, it also needs the development files of xkbcommon: libxkbcommon-dev "
            "(Debian, Ubuntu) or libxkbcommon-devel (Fedora). With the Qt of the distribution, "
            "install qt6-base-private-dev or qt6-qtbase-private-devel, too.\n"
            "Then delete the build folder and configure again, or configure with "
            "-DIGUSA_RHI_RENDERER=OFF to build without it.")
    endif()
    target_sources(igusa PRIVATE
        src/igusa/render/glyphatlas.h
        src/igusa/render/glyphatlas.cpp
        include/igusado/igusa/render/rhitextrenderer.h
        src/igusa/render/rhitextrenderer.cpp
        src/igusa/render/rhitextsurface.h
        src/igusa/render/rhitextsurface.cpp)
    # シェーダは変換済みのものを使う
    qt_add_resources(igusa igusa_rhi_shaders
        PREFIX /igusa/render
        BASE src/igusa/render
        FILES src/igusa/render/rhitext.vert.qsb src/igusa/render/rhitext.frag.qsb)
    # リンクすると、エンジンを取り込む側でも GuiPrivate が必要になるので、ヘッダの場所だけを使う
    target_include_directories(igusa SYSTEM PRIVATE
        $<TARGET_PROPERTY:Qt6::GuiPrivate,INTERFACE_INCLUDE_DIRECTORIES>)
    target_compile_definitions(igusa PUBLIC IGUSA_RHI_RENDERER)
    if(MSVC)
        # Qt のヘッダの中で出る警告 (到達しないコード)
        set_source_files_properties(src/igusa/render/rhitextsurface.cpp
            src/igusa/render/rhitextrenderer.cpp src/igusa/render/glyphatlas.cpp
            PROPERTIES COMPILE_OPTIONS /wd4702)
    endif()
endif()

# 動作確認用のアプリの共通部分と、アプリごとのウィンドウ。
# ウィンドウは順に継承し、自己テストもすべてを使うので、1つのライブラリにまとめる
add_library(editor_example_ui STATIC
    examples/common/colordialog.h
    examples/common/colordialog.cpp
    examples/common/editorapp.h
    examples/common/editorapp.cpp
    examples/common/editorwindow.h
    examples/common/editorwindow.cpp
    examples/common/hexdocument.h
    examples/common/hexdocument.cpp
    examples/common/hexview.h
    examples/common/hexview.cpp
    examples/common/searchbar.h
    examples/common/searchbar.cpp
    examples/compound_editor/compoundwindow.h
    examples/compound_editor/compoundwindow.cpp
    examples/markdown_editor/markdownwindow.h
    examples/markdown_editor/markdownwindow.cpp
    examples/styled_editor/cpphighlighter.h
    examples/styled_editor/cpphighlighter.cpp
    examples/styled_editor/styledwindow.h
    examples/styled_editor/styledwindow.cpp
)
target_include_directories(editor_example_ui PUBLIC examples)
target_link_libraries(editor_example_ui PUBLIC igusa Threads::Threads)

# エディタごとの動作確認用のアプリ
set(_apps plain_editor_example styled_editor_example compound_editor_example markdown_editor_example)
add_executable(plain_editor_example examples/plain_editor/main.cpp)
add_executable(styled_editor_example examples/styled_editor/main.cpp)
add_executable(compound_editor_example examples/compound_editor/main.cpp)
add_executable(markdown_editor_example examples/markdown_editor/main.cpp)
foreach(_app IN LISTS _apps)
    target_link_libraries(${_app} PRIVATE editor_example_ui)
    set_target_properties(${_app} PROPERTIES WIN32_EXECUTABLE $<CONFIG:Release>)
    # アイコン。元の図は各アプリのフォルダの icon.svg で、ほかの形式はそこから作ってある
    string(REPLACE "_example" "" _dir "${_app}")
    set(_icon "${CMAKE_CURRENT_SOURCE_DIR}/examples/${_dir}/icon")
    set_source_files_properties("${_icon}-32.png" PROPERTIES QT_RESOURCE_ALIAS app-32.png)
    set_source_files_properties("${_icon}-256.png" PROPERTIES QT_RESOURCE_ALIAS app-256.png)
    qt_add_resources(${_app} ${_app}_icons
        PREFIX /icons
        FILES "${_icon}-32.png" "${_icon}-256.png")
    if(WIN32)
        # exe のファイルのアイコン
        file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${_app}.rc"
            CONTENT "IDI_ICON1 ICON \"${_icon}.ico\"\n")
        target_sources(${_app} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/${_app}.rc")
        set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/${_app}.rc"
            PROPERTIES OBJECT_DEPENDS "${_icon}.ico")
    elseif(APPLE)
        target_sources(${_app} PRIVATE "${_icon}.icns")
        set_source_files_properties("${_icon}.icns"
            PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
        set_target_properties(${_app} PROPERTIES MACOSX_BUNDLE_ICON_FILE icon.icns)
    endif()
endforeach()

# 自己テスト
add_executable(text_editor_test
    tests/appstest.cpp
    tests/documenttest.cpp
    tests/encodedtest.cpp
    tests/hextest.cpp
    tests/inputtest.cpp
    tests/main.cpp
    tests/mappedtest.cpp
    tests/markdowntest.cpp
    tests/objecttest.cpp
    tests/searchtest.cpp
    tests/selftest.h
    tests/selftest.cpp
    tests/styletest.cpp
    tests/tester.h
    tests/viewtest.cpp
)
# 内部用のクラスも確かめる
target_include_directories(text_editor_test PRIVATE src/igusa)
target_link_libraries(text_editor_test PRIVATE editor_example_ui)
if(WIN32)
    target_sources(text_editor_test PRIVATE tests/directwritetest.cpp)
endif()
if(IGUSA_RHI_RENDERER)
    target_sources(text_editor_test PRIVATE tests/rhitest.cpp)
endif()

# macOS では、バンドルの ID がないと、ファイルを選ぶ標準のダイアログが表示されない
foreach(_app IN LISTS _apps ITEMS text_editor_test)
    string(REPLACE "_" "-" _id "${_app}") # ID に下線は使えない
    set_target_properties(${_app} PROPERTIES
        MACOSX_BUNDLE ON
        MACOSX_BUNDLE_GUI_IDENTIFIER "igusa.${_id}"
        MACOSX_BUNDLE_BUNDLE_NAME "${_app}")
endforeach()

# Release ビルドでは Qt のランタイムを同梱する (Linux は公式ツールが無いので対象外)
get_target_property(_qmake Qt6::qmake IMPORTED_LOCATION)
get_filename_component(_qt_bin "${_qmake}" DIRECTORY)
if(WIN32)
    # すべての exe が同じフォルダに入るので、最後に作る exe で1回だけコピーする
    find_program(DEPLOYQT_EXECUTABLE windeployqt HINTS "${_qt_bin}" REQUIRED)
    add_dependencies(text_editor_test ${_apps})
    set(_deploy "${DEPLOYQT_EXECUTABLE}" --release --no-compiler-runtime
        "$<TARGET_FILE:text_editor_test>")
    add_custom_command(TARGET text_editor_test POST_BUILD
        COMMAND "$<$<CONFIG:Release>:${_deploy}>"
        COMMAND_EXPAND_LISTS VERBATIM)
elseif(APPLE)
    find_program(DEPLOYQT_EXECUTABLE macdeployqt HINTS "${_qt_bin}" REQUIRED)
    foreach(_app IN LISTS _apps ITEMS text_editor_test)
        set(_deploy "${DEPLOYQT_EXECUTABLE}" "$<TARGET_BUNDLE_DIR:${_app}>")
        add_custom_command(TARGET ${_app} POST_BUILD
            COMMAND "$<$<CONFIG:Release>:${_deploy}>"
            COMMAND_EXPAND_LISTS VERBATIM)
    endforeach()
endif()
