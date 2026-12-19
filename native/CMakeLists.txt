cmake_minimum_required(VERSION 3.25)
project(DotaHelper VERSION 2.6.0 LANGUAGES C CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
string(REPLACE "/O2" "" CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE}")
string(REPLACE "/O2" "" CMAKE_C_FLAGS_RELEASE "${CMAKE_C_FLAGS_RELEASE}")

# Static CRT (/MT): zero Visual C++ Redistributable DLLs to ship or load!
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

set(DH_SEC_C /GS /guard:cf)
set(DH_SEC_L /guard:cf)
set(DH_MANIFEST ${CMAKE_SOURCE_DIR}/res/dotahelper.manifest)

# Hot path sources (/O2): window, DirectWrite->GDI canvas, capture, SIMD vision, advisor, HTTP/WS server
add_executable(DotaHelper WIN32
    src/main.cpp
    src/util.cpp
    src/db.cpp
    src/capture.cpp
    src/video_recorder.cpp
    src/mystery_box.cpp
    src/sideshow_assist.cpp
    src/box_overlay.cpp
    src/vision.cpp
    src/shop_price.cpp
    src/advisor.cpp
    src/progress_store.cpp
    src/http_server.cpp
    src/hud_access.cpp
    src/ui_canvas.cpp
    src/app_ui.cpp
    res/dotahelper.rc
)

# Cold path sources (/O1 for minimal EXE size -> lower Defender CreateProcess tax!)
add_library(dh_cold OBJECT
    src/system_tools.cpp
    src/net_client.cpp
    third_party/qrcodegen/qrcodegen.cpp
)

foreach(tgt DotaHelper dh_cold)
    target_include_directories(${tgt} PRIVATE
        ${CMAKE_SOURCE_DIR}/src
        ${CMAKE_SOURCE_DIR}/third_party
        ${CMAKE_SOURCE_DIR}/third_party/qrcodegen
    )
    target_compile_definitions(${tgt} PRIVATE
        UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS
        DH_VERSION_STR="${PROJECT_VERSION}"
        DH_GITHUB_REPO="beanbo/DotaHelper"
    )
endforeach()

target_compile_options(DotaHelper PRIVATE /utf-8 /W3 /permissive- /Zc:__cplusplus /EHsc
    $<$<CONFIG:Release>:/O2 /Oi /GL /Gy /DNDEBUG> ${DH_SEC_C})
target_compile_options(dh_cold PRIVATE /utf-8 /W3 /permissive- /Zc:__cplusplus /EHsc
    $<$<CONFIG:Release>:/O1 /Oi /GL /Gy /DNDEBUG> ${DH_SEC_C})
set_source_files_properties(third_party/qrcodegen/qrcodegen.cpp PROPERTIES COMPILE_OPTIONS "/W0")

target_sources(DotaHelper PRIVATE $<TARGET_OBJECTS:dh_cold>)

set_source_files_properties(res/dotahelper.rc PROPERTIES OBJECT_DEPENDS
    "${CMAKE_SOURCE_DIR}/../assets/dota_helper.ico")

# Delay-load every DLL not needed before the very first frame (FastMD pattern!)
target_link_options(DotaHelper PRIVATE
    /MANIFEST:EMBED /MANIFESTINPUT:${DH_MANIFEST}
    /DELAYLOAD:dwrite.dll
    /DELAYLOAD:ole32.dll
    /DELAYLOAD:oleaut32.dll
    /DELAYLOAD:shell32.dll
    /DELAYLOAD:imm32.dll
    /DELAYLOAD:windowscodecs.dll
    /DELAYLOAD:wintrust.dll
    /DELAYLOAD:crypt32.dll
    /DELAYLOAD:winhttp.dll
    /DELAYLOAD:ws2_32.dll
    /DELAYLOAD:iphlpapi.dll
    /DELAYLOAD:bcrypt.dll
    /DELAYLOAD:uxtheme.dll
    /DELAYLOAD:d3d11.dll
    /DELAYLOAD:dxgi.dll
    /DELAYLOAD:mfplat.dll
    /DELAYLOAD:mfreadwrite.dll
    /INCREMENTAL:NO
    $<$<CONFIG:Release>:/LTCG /OPT:REF /OPT:ICF> ${DH_SEC_L}
)

target_link_libraries(DotaHelper PRIVATE
    user32 gdi32 dwmapi dwrite ole32 oleaut32 shell32 imm32
    windowscodecs advapi32 winhttp ws2_32 iphlpapi bcrypt psapi uxtheme wintrust crypt32 delayimp
    d3d11 dxgi mfplat mfreadwrite mfuuid
)

option(DH_BUILD_CHECKS "Build native regression checks" OFF)
if(DH_BUILD_CHECKS)
    add_executable(DotaHelperChecks tests/review_checks.cpp src/util.cpp src/db.cpp src/vision.cpp src/shop_price.cpp
        src/capture.cpp src/video_recorder.cpp src/mystery_box.cpp src/sideshow_assist.cpp src/advisor.cpp src/progress_store.cpp src/http_server.cpp src/hud_access.cpp src/ui_canvas.cpp
        $<TARGET_OBJECTS:dh_cold>)
    target_include_directories(DotaHelperChecks PRIVATE src third_party third_party/qrcodegen)
    target_compile_definitions(DotaHelperChecks PRIVATE $<TARGET_PROPERTY:DotaHelper,COMPILE_DEFINITIONS>)
    target_compile_options(DotaHelperChecks PRIVATE /utf-8 /EHsc /permissive-)
    target_link_libraries(DotaHelperChecks PRIVATE $<TARGET_PROPERTY:DotaHelper,LINK_LIBRARIES>)
endif()
