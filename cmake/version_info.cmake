# Version details (File Explorer > Properties > Details) for the DLLs built
# here and in the SDK. A DLL with no product or version is one of the things
# antivirus heuristics count against an unsigned file.
#
# Used two ways:
# - by the game's CMakeLists.txt, for rexgpu-native;
# - by tools/Build-Sdk.ps1 as CMAKE_PROJECT_ReXGlue_INCLUDE, for rexruntime and
#   rexgpu-xenos, which needs no patch to the SDK's own files.

# The same version as src/game.rc; CMakeLists.txt checks that they match.
set(BBR_FILE_VERSION "0.9.3a")
set(BBR_FILE_VERSION_NUMBERS "0,9,3,1")

function(bbr_find_rc)
    find_program(BBR_RC rc)
    if(NOT BBR_RC)
        file(GLOB _kits "$ENV{ProgramFiles\(x86\)}/Windows Kits/10/bin/*/x64/rc.exe")
        list(SORT _kits COMPARE NATURAL ORDER DESCENDING)
        list(LENGTH _kits _count)
        if(_count EQUAL 0)
            message(FATAL_ERROR "Windows SDK resource compiler not found; install the Windows SDK or set BBR_RC.")
        endif()
        list(GET _kits 0 _rc)
        set(BBR_RC "${_rc}" CACHE FILEPATH "Windows SDK resource compiler" FORCE)
    endif()
endfunction()

# Compiled while configuring, so the resource needs no rule of its own in the
# folder that owns the target.
function(bbr_add_version_info target description)
    bbr_find_rc()
    set(_rc "${CMAKE_BINARY_DIR}/version-info/${target}.rc")
    set(_res "${CMAKE_BINARY_DIR}/version-info/${target}.res")
    file(CONFIGURE OUTPUT "${_rc}" @ONLY CONTENT [[1 VERSIONINFO
 FILEVERSION @BBR_FILE_VERSION_NUMBERS@
 PRODUCTVERSION @BBR_FILE_VERSION_NUMBERS@
 FILEOS 0x40004
 FILETYPE 0x2
BEGIN
 BLOCK "StringFileInfo"
 BEGIN
  BLOCK "040904B0"
  BEGIN
   VALUE "CompanyName", "CaiusCodes\0"
   VALUE "FileDescription", "@description@\0"
   VALUE "FileVersion", "@BBR_FILE_VERSION@\0"
   VALUE "InternalName", "@target@\0"
   VALUE "OriginalFilename", "@target@.dll\0"
   VALUE "ProductName", "Boom Boom Rocket XBLA PC Recomp\0"
   VALUE "ProductVersion", "@BBR_FILE_VERSION@\0"
  END
 END
 BLOCK "VarFileInfo"
 BEGIN
  VALUE "Translation", 0x409, 1200
 END
END
]])
    execute_process(COMMAND "${BBR_RC}" /nologo /fo "${_res}" "${_rc}"
        RESULT_VARIABLE _result OUTPUT_VARIABLE _output ERROR_VARIABLE _output)
    if(NOT _result EQUAL 0)
        message(FATAL_ERROR "Version details for ${target} did not compile: ${_output}")
    endif()
    target_link_options(${target} PRIVATE "${_res}")
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${_res}")
endfunction()

if(PROJECT_NAME STREQUAL "ReXGlue" AND WIN32)
    # The SDK's targets exist once its top-level CMakeLists.txt has been read.
    cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL
        bbr_add_version_info rexruntime "ReXGlue runtime for Boom Boom Rocket")
    cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL
        bbr_add_version_info rexgpu-xenos "Classic renderer for Boom Boom Rocket")
endif()
