# Included by app/CMakeLists.txt once the desktop target exists.
#
# Compiles po/<lang>.po into ragtime.mo for each language in po/LINGUAS,
# beside the program as locale/<lang>/LC_MESSAGES/ragtime.mo, where
# app/src/Language.cpp looks (and the Windows zip carries it). With a
# wxWidgets built here, its own catalog for each language goes there too,
# as wxstd.mo (OK, Cancel, the file dialogs); a system wxWidgets has its
# own catalogs installed (wx3.2-i18n on Ubuntu).
#
# Needs gettext's msgfmt; without it Ragtime builds in English only.
#
#   cmake --build build --target ragtime_pot        po/ragtime.pot from the sources
#   cmake --build build --target ragtime_po_update  merges it into each po/<lang>.po

set(RAGTIME_PO_DIR "${PROJECT_SOURCE_DIR}/po")
file(STRINGS "${RAGTIME_PO_DIR}/LINGUAS" RAGTIME_LINGUAS REGEX "^[a-z]")
set(RAGTIME_LOCALE_DIR "${CMAKE_CURRENT_BINARY_DIR}/locale")

find_program(RAGTIME_MSGFMT msgfmt)
find_program(RAGTIME_XGETTEXT xgettext)
find_program(RAGTIME_MSGMERGE msgmerge)

if(RAGTIME_MSGFMT)
    set(mos)
    foreach(lang ${RAGTIME_LINGUAS})
        set(mo "${RAGTIME_LOCALE_DIR}/${lang}/LC_MESSAGES/ragtime.mo")
        add_custom_command(OUTPUT "${mo}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${RAGTIME_LOCALE_DIR}/${lang}/LC_MESSAGES"
            COMMAND "${RAGTIME_MSGFMT}" --check -o "${mo}" "${RAGTIME_PO_DIR}/${lang}.po"
            DEPENDS "${RAGTIME_PO_DIR}/${lang}.po"
            VERBATIM)
        list(APPEND mos "${mo}")
        if(RAGTIME_WX_PO_DIR AND EXISTS "${RAGTIME_WX_PO_DIR}/${lang}.po")
            set(wxmo "${RAGTIME_LOCALE_DIR}/${lang}/LC_MESSAGES/wxstd.mo")
            add_custom_command(OUTPUT "${wxmo}"
                COMMAND ${CMAKE_COMMAND} -E make_directory "${RAGTIME_LOCALE_DIR}/${lang}/LC_MESSAGES"
                COMMAND "${RAGTIME_MSGFMT}" -o "${wxmo}" "${RAGTIME_WX_PO_DIR}/${lang}.po"
                DEPENDS "${RAGTIME_WX_PO_DIR}/${lang}.po"
                VERBATIM)
            list(APPEND mos "${wxmo}")
        endif()
        if(APPLE)
            # The bundle's Resources/<lang>.lproj, where wx looks on the Mac.
            foreach(m ${mos})
                if(m MATCHES "/${lang}/LC_MESSAGES/")
                    target_sources(ragtime PRIVATE "${m}")
                    set_source_files_properties("${m}" PROPERTIES
                        MACOSX_PACKAGE_LOCATION "Resources/${lang}.lproj" GENERATED TRUE)
                endif()
            endforeach()
        endif()
    endforeach()
    add_custom_target(ragtime_translations ALL DEPENDS ${mos})
    add_dependencies(ragtime ragtime_translations)
    if(NOT APPLE AND NOT WIN32)
        install(DIRECTORY "${RAGTIME_LOCALE_DIR}/" DESTINATION share/locale FILES_MATCHING PATTERN "ragtime.mo")
    endif()
else()
    message(WARNING "gettext's msgfmt not found: Ragtime will be built in English only")
endif()

if(RAGTIME_XGETTEXT)
    # Every source that may hold words for the operator.
    file(GLOB_RECURSE RAGTIME_POT_SOURCES RELATIVE "${PROJECT_SOURCE_DIR}"
        "${PROJECT_SOURCE_DIR}/app/src/*.cpp" "${PROJECT_SOURCE_DIR}/app/src/*.h"
        "${PROJECT_SOURCE_DIR}/core/src/*.cpp" "${PROJECT_SOURCE_DIR}/core/include/*.h"
        "${PROJECT_SOURCE_DIR}/rig/src/*.cpp" "${PROJECT_SOURCE_DIR}/audio/src/*.cpp"
        "${PROJECT_SOURCE_DIR}/image/src/*.cpp" "${PROJECT_SOURCE_DIR}/platform/macos/*.mm"
        "${PROJECT_SOURCE_DIR}/platform/macos/*.cpp")
    list(SORT RAGTIME_POT_SOURCES)
    add_custom_target(ragtime_pot
        COMMAND "${RAGTIME_XGETTEXT}" --from-code=UTF-8 --language=C++ --c++ --add-comments=TRANSLATORS:
            --keyword=_ --keyword=wtr --keyword=tr --keyword=trn:1,2 --keyword=wxPLURAL:1,2
            --keyword=wxTRANSLATE --keyword=RT_N_ --keyword=wxGETTEXT_IN_CONTEXT:1c,2
            --package-name=Ragtime --package-version=${PROJECT_VERSION}
            --msgid-bugs-address=https://github.com/baitisj/ragtime/issues
            --sort-by-file -o "${RAGTIME_PO_DIR}/ragtime.pot" ${RAGTIME_POT_SOURCES}
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
        COMMENT "Extracting po/ragtime.pot"
        VERBATIM)
    if(RAGTIME_MSGMERGE)
        set(merges)
        foreach(lang ${RAGTIME_LINGUAS})
            list(APPEND merges COMMAND "${RAGTIME_MSGMERGE}" --update --backup=none
                "${RAGTIME_PO_DIR}/${lang}.po" "${RAGTIME_PO_DIR}/ragtime.pot")
        endforeach()
        add_custom_target(ragtime_po_update ${merges} DEPENDS ragtime_pot VERBATIM)
    endif()
endif()
