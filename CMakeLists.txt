# 3.14 for FetchContent_MakeAvailable, which every vendored dependency below is
# pulled in with. The file also uses CONFIGURE_DEPENDS (3.12) and
# target_link_options (3.13), so anything lower has never actually worked.
cmake_minimum_required(VERSION 3.14)

# Name project, and set version. If updating version, change it here, and then re-generate your Visual
# Studio solution.
project(CedarLogic VERSION 3.4.3)
# project() takes only numbers, so a prerelease's "-rc1" lives here; `task bump` writes both.
set(CEDARLOGIC_VERSION_SUFFIX "")
set(CEDARLOGIC_VERSION "${PROJECT_VERSION}${CEDARLOGIC_VERSION_SUFFIX}")
# What the updaters compare: Sparkle ignores everything after a "-", but orders 3.5.0rc1 < 3.5.0.
string(REPLACE "-" "" CEDARLOGIC_UPDATE_VERSION "${CEDARLOGIC_VERSION}")

# The Windows build ships 32-bit and the Skia dist is built target_cpu="x86". A
# 64-bit configure succeeds and only fails at link, with a wall of unresolved
# Skia symbols, so reject it here instead.
if(WIN32 AND NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR
        "CedarLogic builds 32-bit on Windows. Configure with -A Win32 on Visual "
        "Studio generators, or point CMake at a 32-bit toolchain.")
endif()

# macOS: Enable Objective-C++ for Sparkle updater (.mm files)
if(APPLE)
    enable_language(OBJCXX)
endif()

# macOS: Set deployment target (arm64 only for now)
if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")
    set(SPARKLE_ED_PUBLIC_KEY "" CACHE STRING "Sparkle EdDSA public key for auto-updates")
endif()

# This configure file is where we store version info that's auto-populated by cmake configure.
# This file is not considered part of the source code and it's stored in the build directory
# It is made visible as an external header when we add CMAKE_CURRENT_BINARY_DIR (build) in 
# include_directories. This may seem odd, but it's how they do it in the official cmake tutorial.
configure_file(CedarLogic.h.in CedarLogic.h)

# CMake modules, that is, files specifying functions we can use in CMake
# each is a .cmake file in the CMAKE_MODULE_PATH and we include them below
# so we can use their functions later on.
set(CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake/module")
include(ResourceTools)
include(EmbedResources)
include(VsSourceGroups)
include(GNUInstallDirs)

# Skia rendering engine (Workstream G). Required: it is the renderer.
include(SetupSkia)

##
# Testing options. The logic/ and format/ subdirectories build their own
# doctest suites; enabling BUILD_TESTING here lets `ctest` aggregate them.
##
option(BUILD_TESTING "Build the logic/format test suites" ON)
option(ENABLE_SANITIZERS "Instrument tests with ASan/UBSan (GCC/Clang only)" OFF)
if(BUILD_TESTING)
    enable_testing()
endif()

##
# Connect external libraries
##

# Use static runtime libs.
# The Skia lib is built /MT, so the whole app must link /MT too or the link
# fails (LNK2038/LNK2005). CMAKE_MSVC_RUNTIME_LIBRARY only works under policy
# CMP0091, which arrived in 3.15 and so is still OLD at our floor -- so rewrite
# /MD -> /MT directly in the flag variables (the pre-CMP0091 idiom). This
# reaches the app and every subdirectory.
if(MSVC)
    foreach(flag_var
        CMAKE_CXX_FLAGS CMAKE_CXX_FLAGS_DEBUG CMAKE_CXX_FLAGS_RELEASE
        CMAKE_CXX_FLAGS_MINSIZEREL CMAKE_CXX_FLAGS_RELWITHDEBINFO
        CMAKE_C_FLAGS CMAKE_C_FLAGS_DEBUG CMAKE_C_FLAGS_RELEASE
        CMAKE_C_FLAGS_MINSIZEREL CMAKE_C_FLAGS_RELWITHDEBINFO)
        if(${flag_var} MATCHES "/MD")
            string(REPLACE "/MD" "/MT" ${flag_var} "${${flag_var}}")
        endif()
    endforeach()
endif()
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Linking to the system version of wxWidgets is usually preferred on linux, and
# it makes the build much faster.
if (CMAKE_SYSTEM_NAME STREQUAL Linux)
    set(USE_SYSWX_DEF TRUE)
else()
    set(USE_SYSWX_DEF FALSE)
endif()
set(USE_SYSTEM_WXWIDGETS "${USE_SYSWX_DEF}" CACHE BOOL
    "Use the system version of wxWidgets or build it from soruce")

if (USE_SYSTEM_WXWIDGETS)
    if(WIN32)
        # A prebuilt system wxWidgets links its own libjpeg, which collides
        # (LNK2005 on _jpeg_*) with the libjpeg-turbo Skia's PDF backend needs.
        # The only fix is to drop wx's JPEG (wxUSE_LIBJPEG=OFF), which requires a
        # from-source wx -- impossible with a prebuilt system one. Fail clearly
        # rather than at link time.
        message(FATAL_ERROR
            "Windows requires the bundled wxWidgets "
            "(-DUSE_SYSTEM_WXWIDGETS=OFF): a prebuilt system wxWidgets links a "
            "libjpeg that collides with Skia's (LNK2005).")
    endif()
    find_package(wxWidgets 3.2.0 COMPONENTS html aui adv gl core base REQUIRED)
    include("${wxWidgets_USE_FILE}")
else()
    include(FetchContent)

    FetchContent_Declare(
       wxWidgets_fetch
       GIT_REPOSITORY https://github.com/wxWidgets/wxWidgets.git
       GIT_TAG v3.2.9
       GIT_SHALLOW 1
    )

    set(wxBUILD_INSTALL OFF)
    set(wxBUILD_SHARED OFF)
    set(wxUSE_GLCANVAS ON)
    set(wxBUILD_USE_STATIC_RUNTIME ON)
    set(wxUSE_OLE ON)  # Required to use wxUSE_DRAG_AND_DROP

    # Disabled because they break the windows build
    set(wxUSE_SOCKETS OFF)
    set(wxUSE_PROTOCOL OFF)
    set(wxUSE_URL OFF)
    set(wxUSE_FS_INET OFF)
    set(wxUSE_PROTOCOL_FTP OFF)
    set(wxUSE_PROTOCOL_HTTP OFF)
    # Its curl backend is built whenever libcurl is present, and it calls into
    # the socket support turned off above -- so installing libcurl for the crash
    # reporter is enough to break the wx build. Nothing here uses wx for HTTP.
    set(wxUSE_WEBREQUEST OFF)
    set(wxUSE_WEBREQUEST_CURL OFF)

    # Skia's PDF backend needs libjpeg-turbo, whose symbols duplicate wxWidgets'
    # bundled libjpeg on Windows (LNK2005 on _jpeg_*). Drop wx's copy so Skia's
    # is the only libjpeg; the app exposes PNG/SVG/PDF export instead of JPEG (a
    # poor format for line-art schematics anyway). wxTIFF pulls jpeglib.h for
    # JPEG-in-TIFF, so it must go too -- the app never reads/writes TIFF.
    #
    # Off on every platform, not just Windows. On Linux wx links the system
    # libjpeg/libtiff, which put libjpeg.so.8 and libtiff.so.6 in the shipped
    # binary's DT_NEEDED for image formats nothing in the app ever touches.
    # Distros disagree about that soname (Debian ships libjpeg.so.62), so the
    # release archive refused to start on Debian until the user hand-installed
    # Ubuntu's libjpeg8.
    #
    # macOS is the reason this must stay off rather than merely being tidy.
    # There the two libjpegs link without complaint and the linker takes half of
    # each: 3.1.2 shipped jpeg_CreateDecompress and jpeg_read_header from wx's
    # libjpeg 9d and jpeg_start_decompress from Skia's libjpeg-turbo 2.1.4. The
    # two disagree on the layout of jpeg_decompress_struct (v9 added
    # color_transform and split min_DCT_scaled_size in two), so a struct built by
    # one half was read by the other and every JPEG decode segfaulted -- which
    # took out the help viewer, the only thing in the app that reads JPEG.
    # Turning JPEG back on for one platform re-arms that.
    set(wxUSE_LIBJPEG OFF)
    set(wxUSE_LIBTIFF OFF)

    FetchContent_MakeAvailable(wxWidgets_fetch)
    set(wxWidgets_LIBRARIES wx::html wx::aui wx::adv wx::gl wx::core wx::base)
endif()

find_package(OpenGL REQUIRED)

# macOS: Download and setup Sparkle framework for auto-updates
if(APPLE)
    include(FetchContent)
    set(SPARKLE_VERSION "2.6.4")
    FetchContent_Declare(
        Sparkle
        URL "https://github.com/sparkle-project/Sparkle/releases/download/${SPARKLE_VERSION}/Sparkle-${SPARKLE_VERSION}.tar.xz"
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_MakeAvailable(Sparkle)
    set(SPARKLE_FRAMEWORK "${sparkle_SOURCE_DIR}/Sparkle.framework")
endif()

# Windows: Download and setup WinSparkle for auto-updates
if(WIN32)
    include(FetchContent)
    # 0.9.0 is the first release that can verify EdDSA signatures. On 0.8.1 the
    # downloader had no EdDSA support at all and, with no DSA key configured
    # either, logged "Using unsigned updates!" and ran the payload anyway -- so
    # every Windows update was installed unauthenticated.
    set(WINSPARKLE_VERSION "0.9.4")
    FetchContent_Declare(
        WinSparkle
        URL "https://github.com/vslavik/winsparkle/releases/download/v${WINSPARKLE_VERSION}/WinSparkle-${WINSPARKLE_VERSION}.zip"
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_MakeAvailable(WinSparkle)

    # Find the real dist root rather than assuming it is the extract directory.
    # CMake only strips an archive's leading directory when the archive holds
    # exactly one top-level entry. The 0.9.x zips were packaged on a Mac and
    # carry a stray __MACOSX/ alongside WinSparkle-<version>/, which makes two,
    # so the contents land one level deeper than they did for 0.8.1. Locating
    # the header keeps this working either way, and if upstream cleans up its
    # packaging nothing here has to change.
    file(GLOB_RECURSE WINSPARKLE_HEADER
         "${winsparkle_SOURCE_DIR}/*/include/winsparkle.h"
         "${winsparkle_SOURCE_DIR}/include/winsparkle.h")
    if(NOT WINSPARKLE_HEADER)
        message(FATAL_ERROR
            "WinSparkle ${WINSPARKLE_VERSION}: no include/winsparkle.h under "
            "'${winsparkle_SOURCE_DIR}'. The dist layout must have changed.")
    endif()
    list(GET WINSPARKLE_HEADER 0 WINSPARKLE_HEADER)
    # <root>/include/winsparkle.h -> <root>
    get_filename_component(WINSPARKLE_DIR "${WINSPARKLE_HEADER}" DIRECTORY)
    get_filename_component(WINSPARKLE_DIR "${WINSPARKLE_DIR}" DIRECTORY)
    message(STATUS "WinSparkle ${WINSPARKLE_VERSION} dist: ${WINSPARKLE_DIR}")

    # The WinSparkle zip ships a separate import lib + DLL per architecture.
    # Pick the one matching the target, or the link fails with LNK4272
    # (machine-type conflict) on any non-x86 build. Note the x86 directory was
    # renamed from Release/ to Win32/Release/ in 0.9.0.
    if(CMAKE_GENERATOR_PLATFORM MATCHES "[Aa][Rr][Mm]64" OR CMAKE_SYSTEM_PROCESSOR MATCHES "[Aa][Rr][Mm]64")
        set(WINSPARKLE_ARCH_DIR "ARM64/Release")
    elseif(CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(WINSPARKLE_ARCH_DIR "x64/Release")
    else()
        set(WINSPARKLE_ARCH_DIR "Win32/Release")
    endif()

    # Fail here, with the path, rather than at link time with LNK1104.
    if(NOT EXISTS "${WINSPARKLE_DIR}/${WINSPARKLE_ARCH_DIR}/WinSparkle.lib")
        message(FATAL_ERROR
            "WinSparkle ${WINSPARKLE_VERSION}: no WinSparkle.lib at "
            "'${WINSPARKLE_DIR}/${WINSPARKLE_ARCH_DIR}'.")
    endif()
endif()

##
# Crash reporting (Sentry)
#
# Off unless a DSN is configured, which keeps this out of every build that is
# not an official release: a fork, a local build, and a contributor's checkout
# all compile with no reporting code and no network calls at all. Pass
# -DSENTRY_DSN=... to switch it on.
#
# It earns its place on macOS and Linux, where the handler deliberately walks no
# stacks -- doing that safely from a signal handler is not possible, so those
# platforms currently report a signal name and nothing else. Crashpad collects
# the dump from a separate process, which has none of that problem.
##
set(SENTRY_DSN "" CACHE STRING
    "Sentry DSN for crash reporting; empty disables it entirely")

# Emscripten has no signals, no Mach ports and no SEH, so none of the backends
# have anything to hook. The browser build reports through the page's JS SDK.
if(SENTRY_DSN AND NOT EMSCRIPTEN)
    include(FetchContent)
    set(SENTRY_VERSION "0.17.0")
    # CMake skips a subdirectory's install() rules entirely when it is added
    # EXCLUDE_FROM_ALL, which is the whole fix for sentry installing its own
    # static libraries into our program folder. FetchContent takes the keyword from 3.28.
    if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.28)
        set(SENTRY_EXCLUDE EXCLUDE_FROM_ALL)
    endif()
    FetchContent_Declare(
        sentry
        GIT_REPOSITORY https://github.com/getsentry/sentry-native.git
        GIT_TAG ${SENTRY_VERSION}
        GIT_SHALLOW 1
        ${SENTRY_EXCLUDE}
    )

    # Skia forces /MT on the whole app (see the runtime-library block above), and
    # sentry-native defaults to /MD. Mixing them is an LNK2038 at best. The
    # parent's /MD -> /MT rewrite cannot reach it either: sentry sets CMP0091 to
    # NEW, and under that policy the flag never appears in the variables being
    # rewritten. So ask for it directly, which stamps the runtime onto sentry's
    # targets and all twelve of crashpad's.
    set(SENTRY_BUILD_RUNTIMESTATIC ON CACHE BOOL "" FORCE)
    # Static: nothing extra to find at runtime. A shared build would also keep
    # sentry's install rules from firing, but it has to be shipped, signed and
    # found again on three platforms, and a library the program cannot find at
    # startup is a worse failure than a stray file in the install tree.
    set(SENTRY_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(SENTRY_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(SENTRY_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    # Reach libcurl through dlopen rather than linking it. Linked, it becomes a
    # hard dependency of the executable, and a machine without it could not
    # start CedarLogic at all -- crash reporting must never be the reason the
    # program will not open. Unlinked, a missing libcurl costs the reports and
    # nothing else. The headers are still needed to build.
    if(UNIX AND NOT APPLE)
        set(SENTRY_LINK_CURL OFF CACHE STRING "" FORCE)
    endif()

    if(SENTRY_EXCLUDE)
        FetchContent_MakeAvailable(sentry)
    else()
        # What MakeAvailable does with EXCLUDE_FROM_ALL, by hand.
        FetchContent_GetProperties(sentry)
        if(NOT sentry_POPULATED)
            FetchContent_Populate(sentry)
            add_subdirectory("${sentry_SOURCE_DIR}" "${sentry_BINARY_DIR}" EXCLUDE_FROM_ALL)
        endif()
    endif()

    # crashpad_handler is a separate program, and has to be: the whole point is
    # that it is still alive and uninvolved when the app is not. It has to be
    # installed beside the app on every platform -- see the install rules.
    if(NOT TARGET crashpad_handler)
        message(FATAL_ERROR
            "sentry-native ${SENTRY_VERSION} built without crashpad_handler. "
            "Without it a crash is never captured, so this is not a warning.")
    endif()
    message(STATUS "Crash reporting: sentry-native ${SENTRY_VERSION}")
else()
    message(STATUS "Crash reporting: disabled (no SENTRY_DSN)")
endif()

###
### Build Config.
###

# Our sources are UTF-8. Without this MSVC reads them in whatever ANSI code page
# the build machine happens to use, which turns non-ASCII characters in string
# literals into mojibake on screen and non-ASCII in comments into warnings. It
# sits below the wxWidgets fetch on purpose so it only reaches our own targets.
if(MSVC)
    add_compile_options(/utf-8)
endif()

# Strips the development logs. Set here rather than per target so it reaches the
# logic library too, which was opening corelog.log relative to the working
# directory in release builds (#124).
add_compile_definitions($<$<CONFIG:Release>:_PRODUCTION_>)

# Glob all the source files to be added when CedarLogic executable is added later.
file(GLOB SRC_FILES CONFIGURE_DEPENDS
	"${PROJECT_SOURCE_DIR}/src/*.cpp"
	"${PROJECT_SOURCE_DIR}/src/gui/*.cpp"
	"${PROJECT_SOURCE_DIR}/src/logic/*.cpp"
	"${PROJECT_SOURCE_DIR}/src/gui/command/*.cpp"
	"${PROJECT_SOURCE_DIR}/src/gui/route/*.cpp"
	"${PROJECT_SOURCE_DIR}/src/gui/wire/*.cpp"
	"${PROJECT_SOURCE_DIR}/include/*.h"
	"${PROJECT_SOURCE_DIR}/include/gui/*.h"
	"${PROJECT_SOURCE_DIR}/include/gui/render/*.h"
	"${PROJECT_SOURCE_DIR}/include/gui/route/*.h"
	"${PROJECT_SOURCE_DIR}/include/gui/wire/*.h"
	"${PROJECT_SOURCE_DIR}/include/logic/*.h"
	"${PROJECT_SOURCE_DIR}/include/gui/command/*.h"
)

# One crash handler per platform; see CrashPlatform.h.
if(WIN32)
	list(FILTER SRC_FILES EXCLUDE REGEX "/CrashTracePosix\\.cpp$")
else()
	list(FILTER SRC_FILES EXCLUDE REGEX "/CrashTraceWin\\.cpp$")
endif()

# Skia backend translation units (SkiaScene/SkiaBackend). Only these TUs include
# Skia and need C++17, so raise the standard per-source rather than on the whole
# target: the legacy app code keeps its historical standard, avoiding C++17
# clashes there (e.g. std::byte vs windows.h's 'byte' under `using namespace
# std`). They stay in the app target so their Skia symbols get linked.
file(GLOB SKIA_SRC_FILES "${PROJECT_SOURCE_DIR}/src/gui/render/*.cpp")
list(APPEND SRC_FILES ${SKIA_SRC_FILES})
set_source_files_properties(${SKIA_SRC_FILES} PROPERTIES
    COMPILE_OPTIONS "$<IF:$<CXX_COMPILER_ID:MSVC>,/std:c++17,-std=c++17>")

# The gate library and toolbar icons are compiled into the executable (see
# include/gui/EmbeddedRes.h); everything else in res/ is still read from disk.
file(GLOB EMBED_ICONS RELATIVE "${PROJECT_SOURCE_DIR}/res" "${PROJECT_SOURCE_DIR}/res/icons/*.svg")
embed_resources(EMBEDDED_RES_CPP "${PROJECT_SOURCE_DIR}/res"
    cl_gatedefs.xml ${EMBED_ICONS})
list(APPEND SRC_FILES "${EMBEDDED_RES_CPP}")

# macOS: Add Objective-C++ sources
if(APPLE)
    list(APPEND SRC_FILES
        "${PROJECT_SOURCE_DIR}/src/gui/SparkleUpdater.mm"
        "${PROJECT_SOURCE_DIR}/src/gui/NativeIcons.mm"
        "${PROJECT_SOURCE_DIR}/src/gui/MacAppearance.mm"
    )
endif()

if(APPLE)
    add_executable(CedarLogic MACOSX_BUNDLE "${SRC_FILES}")
else()
    add_executable(CedarLogic WIN32 "${SRC_FILES}")
endif()

# Keep debug symbols on the app so a crash address can be turned back into a
# function and a line -- in-process on Windows, from an archived debug file
# everywhere else. App target only -- does not touch wxWidgets, so no dependency
# rebuild, and the code stays optimized; this only emits/links symbol info.
if(MSVC)
    # Windows: emit a .pdb in Release so writeCrashTrace resolves file:line.
    target_compile_options(CedarLogic PRIVATE $<$<CONFIG:Release>:/Zi>)
    target_link_options(CedarLogic PRIVATE $<$<CONFIG:Release>:/DEBUG>)
    # Make the process DPI-aware by merging a windowsSettings fragment into the
    # linker's embedded application manifest (which already carries the wx
    # Common-Controls v6 dependency -- so we merge, not add a second manifest,
    # which would conflict). See res/dpiaware.manifest.
    target_link_options(CedarLogic PRIVATE
        /MANIFEST:EMBED
        "/MANIFESTINPUT:${PROJECT_SOURCE_DIR}/res/dpiaware.manifest")
else()
    # POSIX: -g emits DWARF for the app's own sources. Nothing walks the stack
    # in-process here -- the handler records the signal and lets the OS write
    # the report -- so this exists to symbolize that report afterwards, on a
    # machine that is not the one that crashed.
    target_compile_options(CedarLogic PRIVATE -g)
    if(NOT APPLE)
        # -rdynamic exports symbols to the dynamic table, so frames are still
        # named without the debug file. The build ID is what ties a stripped
        # binary back to the debug file split out of it below; ld normally
        # writes one already, but a crash report is a bad place to discover
        # that this toolchain did not.
        target_link_options(CedarLogic PRIVATE -rdynamic -Wl,--build-id=sha1)
    endif()
endif()

# Collect the debug info somewhere that outlives the build tree.
#
# Release only: a local debug build already has everything a debugger needs, and
# these steps only matter for a binary that gets handed to someone else.
if(NOT MSVC AND CMAKE_BUILD_TYPE STREQUAL "Release")
    if(APPLE)
        # -g leaves the DWARF in the .o files and links only a debug map
        # pointing at them, so the symbols die with the build tree. In 3.2.1's
        # shipped .dmg those entries name /Users/runner/work/..., and atos
        # resolves guiWire::setSubState with no file and no line at all.
        # dsymutil gathers them into a bundle that can be archived and used
        # months later. It sits beside the .app and is deliberately not
        # installed, so it stays out of the .dmg.
        add_custom_command(TARGET CedarLogic POST_BUILD
            COMMAND dsymutil "$<TARGET_FILE:CedarLogic>"
                    -o "$<TARGET_BUNDLE_DIR:CedarLogic>.dSYM"
            COMMENT "Collecting DWARF into CedarLogic.app.dSYM"
            VERBATIM)
    else()
        # Linux links the DWARF into the executable instead, which works but
        # ships it to every user: 3.2.1's binary is 69.5MB, ~27MB of that debug
        # info nobody downloading it will ever read. Split it into a sidecar the
        # way Windows already does with its .pdb. Run from the output directory
        # so the debuglink records a bare filename rather than a build path.
        if(NOT CMAKE_OBJCOPY OR NOT CMAKE_STRIP)
            # Better to stop here than to ship a release whose only debug info
            # was silently dropped, which is how 3.0.2's crash reports became
            # permanently unreadable.
            message(FATAL_ERROR
                "objcopy and strip are required to split debug info for a "
                "Release build; without them a crash report cannot be "
                "symbolized after the fact.")
        endif()
        add_custom_command(TARGET CedarLogic POST_BUILD
            WORKING_DIRECTORY "$<TARGET_FILE_DIR:CedarLogic>"
            COMMAND ${CMAKE_OBJCOPY} --only-keep-debug
                    "$<TARGET_FILE_NAME:CedarLogic>"
                    "$<TARGET_FILE_NAME:CedarLogic>.debug"
            COMMAND ${CMAKE_STRIP} --strip-debug "$<TARGET_FILE_NAME:CedarLogic>"
            COMMAND ${CMAKE_OBJCOPY}
                    "--add-gnu-debuglink=$<TARGET_FILE_NAME:CedarLogic>.debug"
                    "$<TARGET_FILE_NAME:CedarLogic>"
            COMMENT "Splitting debug info into CedarLogic.debug"
            VERBATIM)
    endif()
endif()

# Add the external libraries for CedarLogic
target_link_libraries(CedarLogic PRIVATE
    Logic
    CircuitFile
    ${OPENGL_opengl_LIBRARY}
    ${OPENGL_glu_LIBRARY}
    ${wxWidgets_LIBRARIES}
)

# Skia carries its own includes, static libs, system deps, and the WITH_SKIA/
# SK_GL defines.
target_link_libraries(CedarLogic PRIVATE cedar_skia)

# Crash reporting, when a DSN was configured. The DSN is compiled in rather than
# read at runtime so there is no configuration file to get out of step with the
# build, and so a build without one has no reporting code at all.
if(SENTRY_DSN AND NOT EMSCRIPTEN)
    target_link_libraries(CedarLogic PRIVATE sentry::sentry)
    target_compile_definitions(CedarLogic PRIVATE
        CEDARLOGIC_SENTRY_DSN="${SENTRY_DSN}")
    if(UNIX AND NOT APPLE)
        # Under libexec, not bin: /usr/bin/crashpad_handler is a name other packages ship too.
        set(CEDARLOGIC_HANDLER_DIR "${CMAKE_INSTALL_LIBEXECDIR}/cedarlogic")
        file(RELATIVE_PATH _handlerFromExe "${CMAKE_INSTALL_FULL_BINDIR}"
             "${CMAKE_INSTALL_FULL_LIBEXECDIR}/cedarlogic")
        target_compile_definitions(CedarLogic PRIVATE
            CEDARLOGIC_HANDLER_RELDIR="${_handlerFromExe}")
    endif()
    # The handler has to sit beside the executable at runtime, so put it there
    # at build time too -- otherwise reporting works from an installed copy and
    # silently does nothing when running out of the build directory.
    add_custom_command(TARGET CedarLogic POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE:crashpad_handler>"
                "$<TARGET_FILE_DIR:CedarLogic>/$<TARGET_FILE_NAME:crashpad_handler>"
        COMMENT "Staging crashpad_handler beside the app"
        VERBATIM)
endif()

# macOS: Link Sparkle framework
if(APPLE)
    target_link_libraries(CedarLogic PRIVATE "${SPARKLE_FRAMEWORK}")
    target_include_directories(CedarLogic PRIVATE "${sparkle_SOURCE_DIR}")
    set_target_properties(CedarLogic PROPERTIES
        INSTALL_RPATH "@executable_path/../Frameworks"
        BUILD_RPATH "@executable_path/../Frameworks"
    )
endif()

# Windows: Link WinSparkle
if(WIN32)
    target_include_directories(CedarLogic PRIVATE "${WINSPARKLE_DIR}/include")
    target_link_libraries(CedarLogic PRIVATE "${WINSPARKLE_DIR}/${WINSPARKLE_ARCH_DIR}/WinSparkle.lib")
    # UpdateInfo.cpp reads the appcast with WinINet for the crash dialog's update
    # offer. Linked explicitly rather than relying on wininet.h's self-link
    # pragma, so the Windows build cannot turn on a missing-library surprise.
    target_link_libraries(CedarLogic PRIVATE wininet)
    # Stage the DLL beside the exe. It was only handled by install(), so a plain
    # build produced a binary that could not start ("error while loading shared
    # libraries") until the DLL was copied by hand.
    add_custom_command(TARGET CedarLogic POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${WINSPARKLE_DIR}/${WINSPARKLE_ARCH_DIR}/WinSparkle.dll"
            "$<TARGET_FILE_DIR:CedarLogic>/WinSparkle.dll"
        COMMENT "Staging WinSparkle.dll next to the executable...")
endif()

# This is for internal headers
include_directories(
	"${PROJECT_SOURCE_DIR}/include/"
	"${PROJECT_SOURCE_DIR}/include/gui/"
	"${PROJECT_SOURCE_DIR}/include/logic/"
	"${PROJECT_SOURCE_DIR}/include/gui/command/"
	"${PROJECT_SOURCE_DIR}/format/"
	"${CMAKE_CURRENT_BINARY_DIR}"
)

# format/ is the wx-free v3 .cdl model, legacy reader, and migration layer; the
# app links it to load circuits and surface migration notices. It also builds its
# own doctest suite under BUILD_TESTING. Added before logic/, whose fixture replay
# test links it.
add_subdirectory("${PROJECT_SOURCE_DIR}/format/")

add_subdirectory(
    "${PROJECT_SOURCE_DIR}/logic/"
)

if(BUILD_TESTING)
    # Headless differential test for the collision checker's spatial grid.
    add_subdirectory("${PROJECT_SOURCE_DIR}/src/gui/tests/")
    # Unit tests for the wire router seam (Workstream H).
    add_subdirectory("${PROJECT_SOURCE_DIR}/src/gui/route/tests/")
endif()


# Linux: Define GL_GLEXT_PROTOTYPES for OpenGL extension functions
if(UNIX AND NOT APPLE)
    target_compile_definitions(CedarLogic PRIVATE "GL_GLEXT_PROTOTYPES")
endif()

if (WIN32)
    # Compile icon.rc into the exe. Without it the binary carries no RT_GROUP_ICON
    # and Explorer/taskbar/Alt-Tab fall back to the generic executable icon.
    #
    # It is generated from icon.rc.in so the EdDSA public key can ride along in
    # the same resource script. WinSparkle looks for a resource named "EdDSAPub"
    # of type "EDDSA" and, when it finds one, verifies every downloaded update
    # against it before running the installer. A build with no key omits the
    # resource entirely rather than emitting an empty one.
    enable_language(RC)
    set(CEDARLOGIC_ICON "${PROJECT_SOURCE_DIR}/res/icon.ico")
    if(SPARKLE_ED_PUBLIC_KEY)
        # Braces matter: `EdDSAPub EDDSA "..."` makes rc.exe treat the quoted
        # text as a *filename* to load, so the build fails looking for a file
        # named after the key. `{"..."}` is an inline raw-data block, which is
        # the form winsparkle-tool prints and what the library reads back.
        set(WINSPARKLE_EDDSA_RESOURCE "EdDSAPub EDDSA {\"${SPARKLE_ED_PUBLIC_KEY}\"}")
    else()
        set(WINSPARKLE_EDDSA_RESOURCE "")
        message(STATUS "No SPARKLE_ED_PUBLIC_KEY: Windows updates will not be signature-verified")
    endif()
    configure_file("${PROJECT_SOURCE_DIR}/icon.rc.in"
                   "${CMAKE_CURRENT_BINARY_DIR}/icon.rc" @ONLY)
    target_sources(CedarLogic PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/icon.rc")

    target_compile_options(CedarLogic PRIVATE /MP)
    target_compile_definitions(CedarLogic PRIVATE
	"WIN32"
	"STRICT"
	"__WXMSW__"
	"__WX__"
	"__WXDEBUG__"
	"_WINDOWS"
	"_CRT_SECURE_NO_DEPRECATE"
    )
endif()

if(APPLE)
    # Set macOS bundle properties
    set_target_properties(CedarLogic PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_BUNDLE_NAME "CedarLogic"
        MACOSX_BUNDLE_BUNDLE_VERSION "${CEDARLOGIC_UPDATE_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${CEDARLOGIC_VERSION}"
        MACOSX_BUNDLE_GUI_IDENTIFIER "edu.cedarville.cedarlogic"
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_SOURCE_DIR}/res/macos/Info.plist.in"
    )

    # Copy icon into Resources (not in res/ subdirectory)
    set(MACOS_ICON "${CMAKE_SOURCE_DIR}/res/macos/CedarLogic.icns")
    set_source_files_properties(${MACOS_ICON} PROPERTIES
        MACOSX_PACKAGE_LOCATION "Resources"
    )
    target_sources(CedarLogic PRIVATE ${MACOS_ICON})

    # Copy res folder contents into Resources/res (app expects res/ subdirectory)
    add_custom_command(TARGET CedarLogic POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory
            "$<TARGET_BUNDLE_DIR:CedarLogic>/Contents/Resources/res"
        COMMAND ${CMAKE_COMMAND} -E copy
            "${CMAKE_SOURCE_DIR}/res/arial.glf"
            "${CMAKE_SOURCE_DIR}/res/cl_gatedefs.xml"
            "${CMAKE_SOURCE_DIR}/res/LICENSE.txt"
            "$<TARGET_BUNDLE_DIR:CedarLogic>/Contents/Resources/res/"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_SOURCE_DIR}/res/bitmaps"
            "$<TARGET_BUNDLE_DIR:CedarLogic>/Contents/Resources/res/bitmaps"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_SOURCE_DIR}/res/help"
            "$<TARGET_BUNDLE_DIR:CedarLogic>/Contents/Resources/res/help"
    )

    # Copy Sparkle.framework into the app bundle (cp -a preserves symlinks)
    add_custom_command(TARGET CedarLogic POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory
            "$<TARGET_BUNDLE_DIR:CedarLogic>/Contents/Frameworks"
        COMMAND ${CMAKE_COMMAND} -E rm -rf
            "$<TARGET_BUNDLE_DIR:CedarLogic>/Contents/Frameworks/Sparkle.framework"
        COMMAND cp -a
            "${SPARKLE_FRAMEWORK}"
            "$<TARGET_BUNDLE_DIR:CedarLogic>/Contents/Frameworks/Sparkle.framework"
    )
endif()


###
### Dev Setup.
###

copy_resources(CedarLogic res)
vs_source_groups(src ${Sources})


###
### Installation.
###

if (WIN32)
    install(TARGETS CedarLogic RUNTIME DESTINATION ".")
    install(FILES "${WINSPARKLE_DIR}/${WINSPARKLE_ARCH_DIR}/WinSparkle.dll" DESTINATION ".")
    # The debug symbols, beside the exe. The in-app crash handler symbolizes
    # against whatever .pdb sits next to the program (see CrashTrace.cpp), so
    # shipping it is the difference between a crash report
    # naming a function and file:line, and one that is a column of hex offsets
    # nobody can act on. The linker records the .pdb's BUILD path, which on a CI
    # runner is a directory that never existed on the user's machine, so without
    # this there is nothing for the handler to find.
    if(MSVC)
        install(FILES "$<TARGET_PDB_FILE:CedarLogic>" DESTINATION "." OPTIONAL)
    endif()
    install_resources(res)
elseif(APPLE)
    install(TARGETS CedarLogic BUNDLE DESTINATION ".")
else()
    install(TARGETS CedarLogic RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
    install(FILES res/CedarLogic.desktop DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/applications)
    install(FILES res/mime.xml DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/mime/packages RENAME CedarLogic.xml)
    install(FILES res/icon.png DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/icons/hicolor/64x64/apps RENAME CedarLogic.png)
    install_resources(res)
endif()

# The reporting helper, beside the program on every platform, because that is
# where the program looks for it at startup. On macOS it goes inside the bundle
# and is signed with it; the signing step signs nested binaries first, which is
# what notarization requires.
if(SENTRY_DSN AND NOT EMSCRIPTEN)
    if(WIN32)
        # The staged copy, which release.yml Authenticode-signs beside CedarLogic.exe.
        install(PROGRAMS "$<TARGET_FILE_DIR:CedarLogic>/$<TARGET_FILE_NAME:crashpad_handler>"
                DESTINATION ".")
    elseif(APPLE)
        install(PROGRAMS "$<TARGET_FILE:crashpad_handler>"
                DESTINATION "CedarLogic.app/Contents/MacOS")
    else()
        install(PROGRAMS "$<TARGET_FILE:crashpad_handler>"
                DESTINATION "${CEDARLOGIC_HANDLER_DIR}")
    endif()
endif()

set(CPACK_PACKAGE_NAME "CedarLogic")
if(NOT CPACK_PACKAGE_VERSION)
    set(CPACK_PACKAGE_VERSION "${CEDARLOGIC_VERSION}")
endif()
# No version in the name, so each release installs over the last.
set(CPACK_PACKAGE_INSTALL_DIRECTORY "CedarLogic")
set(CPACK_PACKAGE_INSTALL_REGISTRY_KEY "CedarLogic")
# The executable sits at the top of the install folder, not in bin, which is
# where CPack's shortcuts and "run after install" would otherwise look.
set(CPACK_NSIS_EXECUTABLES_DIRECTORY ".")
set(CPACK_PACKAGE_EXECUTABLES CedarLogic "CedarLogic" Uninstall "Uninstall CedarLogic")
set(CPACK_PACKAGE_VENDOR "Cedarville University")
# set(CPACK_PACKAGE_VERSION_MAJOR "${CEDARLOGIC_MAJOR}")
# set(CPACK_PACKAGE_VERSION_MINOR "${CEDARLOGIC_MINOR}")
# set(CPACK_PACKAGE_VERSION_PATCH "${CEDARLOGIC_PATCH}")
if(APPLE)
    set(CPACK_PACKAGE_ICON ${CMAKE_SOURCE_DIR}/res/macos/CedarLogic.icns)
else()
    set(CPACK_PACKAGE_ICON ${CMAKE_SOURCE_DIR}/cmake\\\\InstallSmall.bmp)
endif()
set(CPACK_RESOURCE_FILE_LICENSE ${CMAKE_SOURCE_DIR}/res/LICENSE.txt)
set(CPACK_NSIS_MUI_ICON ${CMAKE_SOURCE_DIR}/cmake\\\\icon.ico)
set(CPACK_NSIS_MUI_WELCOMEFINISHPAGE_BITMAP ${CMAKE_SOURCE_DIR}/cmake\\\\InstallLarge.bmp)
# Not CPACK_NSIS_ENABLE_UNINSTALL_BEFORE_INSTALL: it uninstalls in .onInit, before any wait.
set(CPACK_NSIS_EXTRA_PREINSTALL_COMMANDS
    "!include \\\"${CMAKE_SOURCE_DIR}/cmake/cpack\\\\RemovePreviousVersions.nsh\\\"
    \\\${RemovePreviousVersions}"
)
set(CPACK_NSIS_EXTRA_INSTALL_COMMANDS
    "!include \\\"${CMAKE_SOURCE_DIR}/cmake/cpack\\\\FileAssociation.nsh\\\"
    \\\${registerExtension} \\\"$INSTDIR\\\\CedarLogic.exe\\\" \\\".cdl\\\" \\\"CedarLogic Project\\\"
    \\\${RestoreDesktopShortcut}
    \\\${RestartCedarLogic}"
)
set(CPACK_NSIS_EXTRA_UNINSTALL_COMMANDS
    "\\\${unregisterExtension} \\\".cdl\\\" \\\"CedarLogic Project\\\""
)
# A "Create a Desktop shortcut" checkbox on the finish page, and the folder
# page says what it is for, so it does not read as the place to ask for one.
# Its "Run CedarLogic" box launches through Explorer, so not elevated.
set(CPACK_NSIS_DEFINES
    "!include \\\"${CMAKE_SOURCE_DIR}/cmake/cpack\\\\DesktopShortcut.nsh\\\"
    !include \\\"${CMAKE_SOURCE_DIR}/cmake/cpack\\\\RestartAfterUpdate.nsh\\\"
    !define MUI_FINISHPAGE_RUN_FUNCTION LaunchCedarLogic
    !define MUI_DIRECTORYPAGE_TEXT_TOP \\\"Setup will install CedarLogic in the folder below. You shouldn't normally need to change this location.\\\"
    !define MUI_DIRECTORYPAGE_TEXT_DESTINATION \\\"Program Folder\\\""
)
set(CPACK_NSIS_DELETE_ICONS_EXTRA
    "Delete \\\"$DESKTOP\\\\CedarLogic.lnk\\\""
)
set(CPACK_NSIS_MUI_FINISHPAGE_RUN "CedarLogic.exe")

# macOS DMG configuration
if(APPLE)
    set(CPACK_GENERATOR "DragNDrop")
    set(CPACK_DMG_VOLUME_NAME "CedarLogic")
    set(CPACK_DMG_FORMAT "UDZO")
    set(CPACK_BUNDLE_NAME "CedarLogic")
    set(CPACK_BUNDLE_PLIST "${CMAKE_SOURCE_DIR}/res/macos/Info.plist.in")
    set(CPACK_BUNDLE_ICON "${CMAKE_SOURCE_DIR}/res/macos/CedarLogic.icns")
    # The Applications symlink comes for free, but on its own it is only an icon
    # sitting next to another icon: nothing says to drag one onto the other, and
    # opening the app where it lies is the easier thing to do. That copy runs
    # from the read-only image, so it cannot update itself and dies outright if
    # the image is ejected. Hence a background with an arrow on it, and a script
    # that puts the icons where the arrow points.
    set(CPACK_DMG_BACKGROUND_IMAGE "${CMAKE_SOURCE_DIR}/res/macos/dmg-background.tiff")
    set(CPACK_DMG_DS_STORE_SETUP_SCRIPT "${CMAKE_SOURCE_DIR}/res/macos/dmg-setup.applescript")
elseif(UNIX AND NOT EMSCRIPTEN)
    include(LinuxPackaging)
endif()

include(CPack)
