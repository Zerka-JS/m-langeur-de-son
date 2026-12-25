# Dépendances. Chacune est prise sur le système si elle s'y trouve, sinon téléchargée à une version
# fixée. JUCE est toujours téléchargé, sauf si CONSOLE1202_JUCE_DIR désigne une copie locale.
include(FetchContent)

# En-têtes tiers sans avertissements. Avant CMake 3.25.2, ce mot est mal compris et fait échouer le téléchargement.
set(quiet_headers "")
if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.25.2)
    set(quiet_headers SYSTEM)
endif()

find_package(Threads REQUIRED)

find_package(nlohmann_json 3.11 QUIET)
if(NOT nlohmann_json_FOUND)
    FetchContent_Declare(nlohmann_json
        URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
        URL_HASH SHA256=d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d
        ${quiet_headers})
    FetchContent_MakeAvailable(nlohmann_json)
endif()

if(CONSOLE1202_BUILD_TESTS)
    find_package(doctest 2.4 QUIET)
    if(NOT doctest_FOUND)
        set(DOCTEST_WITH_TESTS OFF CACHE BOOL "" FORCE)
        set(DOCTEST_NO_INSTALL ON CACHE BOOL "" FORCE)
        FetchContent_Declare(doctest
            GIT_REPOSITORY https://github.com/doctest/doctest.git
            GIT_TAG v2.4.12
            GIT_SHALLOW ON
            ${quiet_headers})
        FetchContent_MakeAvailable(doctest)
    endif()
endif()

if(CONSOLE1202_BUILD_APP)
    set(CONSOLE1202_JUCE_DIR "" CACHE PATH "Copie locale de JUCE 9 (sinon téléchargée)")
    if(CONSOLE1202_JUCE_DIR)
        add_subdirectory("${CONSOLE1202_JUCE_DIR}" "${CMAKE_BINARY_DIR}/juce" EXCLUDE_FROM_ALL ${quiet_headers})
    else()
        FetchContent_Declare(JUCE
            GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
            GIT_TAG 9.0.7
            GIT_SHALLOW ON
            ${quiet_headers})
        FetchContent_MakeAvailable(JUCE)
    endif()
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(PipeWire IMPORTED_TARGET libpipewire-0.3>=0.3.50)
    if(NOT PipeWire_FOUND)
        message(WARNING "libpipewire-0.3 introuvable : seul le repli JACK sera disponible, sans "
                        "périphériques virtuels. Installez libpipewire-0.3-dev (Debian/Ubuntu) ou pipewire-devel (Fedora).")
    endif()
endif()
