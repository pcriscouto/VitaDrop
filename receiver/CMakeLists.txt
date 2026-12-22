cmake_minimum_required(VERSION 3.16)
project(VitaDropReceiver C)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(DEPS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../.deps" CACHE PATH "Dependency root")
option(VD_VITA "Build for PS Vita" OFF)
option(VD_SANITIZE "Enable host sanitizers" OFF)
set(VD_CORE_SOURCES src/platform.c src/storage.c src/server.c src/domain/session.c
    src/domain/remote_path.c src/domain/file_name.c src/domain/doorbell.c src/domain/mdns_packet.c
    src/infrastructure/explorer.c src/infrastructure/trash.c src/infrastructure/mdns.c src/infrastructure/core_link.c src/infrastructure/vpk.c src/infrastructure/package_head.c src/infrastructure/installer.c)
if(VD_VITA)
    include("$ENV{VITASDK}/share/vita.cmake")
    set(MBED "${DEPS_DIR}/mbedtls-vita")
    add_executable(VitaDrop src/main_vita.c ${VD_CORE_SOURCES} "${DEPS_DIR}/qrcodegen/c/qrcodegen.c")
    target_include_directories(VitaDrop PRIVATE "${DEPS_DIR}/qrcodegen/c")
    # Unused code out. Sony's data goes in the gap this leaves before the next
    # 64 KB; "Cannot allocate ... for SCE data" means the code ended right at one.
    target_compile_options(VitaDrop PRIVATE -ffunction-sections -fdata-sections)
    target_link_options(VitaDrop PRIVATE -Wl,--gc-sections)
    target_link_libraries(VitaDrop PRIVATE vita2d png z SceGxm_stub SceDisplay_stub ScePgf_stub SceSysmodule_stub SceCommonDialog_stub SceAppMgr_stub ScePromoterUtil_stub SceCtrl_stub SceNet_stub SceNetCtl_stub SceIofilemgr_stub SceLibKernel_stub SceProcessmgr_stub SceSysmem_stub ScePower_stub pthread m)
    # Full access: the console's installer answers to nothing less.
    vita_create_self(VitaDrop.self VitaDrop UNSAFE)
    # The background core ships inside the VPK so it can be copied to ur0:tai.
    vita_create_vpk(VitaDrop.vpk VDROP0001 VitaDrop.self VERSION 01.40 NAME "VitaDrop" FILE assets/landscape.png landscape.png assets/logo.png logo.png assets/sce_sys/icon0.png sce_sys/icon0.png assets/sce_sys/livearea/contents/bg.png sce_sys/livearea/contents/bg.png assets/sce_sys/livearea/contents/startup.png sce_sys/livearea/contents/startup.png assets/sce_sys/livearea/contents/template.xml sce_sys/livearea/contents/template.xml "${CMAKE_CURRENT_BINARY_DIR}/vitadrop_core.suprx" vitadrop_core.suprx)

    # VitaDrop Core: a doorbell inside SceShell. Small on purpose; the build
    # fails if it grows (scripts/check-core-imports.py).
    add_executable(vitadrop_core src/main_doorbell.c src/domain/doorbell.c)
    target_include_directories(vitadrop_core PRIVATE src)
    target_compile_options(vitadrop_core PRIVATE -Os -Wall -Wextra)
    target_link_options(vitadrop_core PRIVATE -nostartfiles)
    # Weak imports, and none but these: SceShell starts plugins before it loads
    # SceNet, and a strong import of a missing library rejects the whole plugin
    # in silence. The group keeps the compiler's own strong stubs out.
    set(VD_CORE_STUBS SceNet SceIofilemgr SceLibKernel SceKernelThreadMgr SceKernelModulemgr SceSysmem SceAppMgr)
    list(TRANSFORM VD_CORE_STUBS APPEND _stub_weak)
    target_link_libraries(vitadrop_core PRIVATE -Wl,--start-group c ${VD_CORE_STUBS} -Wl,--end-group)
    # vita.cmake keeps the flags of the previous call.
    set(VITA_MAKE_FSELF_FLAGS "")
    vita_create_self(vitadrop_core.suprx vitadrop_core UNSAFE CONFIG "${CMAKE_CURRENT_SOURCE_DIR}/core_exports.yml")
    add_dependencies(VitaDrop.vpk-vpk vitadrop_core.suprx-self)
    set(VD_TARGETS VitaDrop)
else()
    set(MBED "${DEPS_DIR}/mbedtls-host")
    add_executable(VitaDrop src/main_host.c ${VD_CORE_SOURCES})
    set_target_properties(VitaDrop PROPERTIES OUTPUT_NAME vitadrop-host)
    find_package(Threads REQUIRED)
    target_link_libraries(VitaDrop PRIVATE Threads::Threads z)
    if(VD_SANITIZE)
        target_compile_options(VitaDrop PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(VitaDrop PRIVATE -fsanitize=address,undefined)
    endif()
    set(VD_TARGETS VitaDrop)
endif()
if(NOT EXISTS "${MBED}/lib/libmbedtls.a")
    message(FATAL_ERROR "Build mbedTLS first with scripts/setup-deps.sh")
endif()
foreach(target ${VD_TARGETS})
    target_include_directories(${target} PRIVATE "${MBED}/include" src)
    target_compile_options(${target} PRIVATE -O2 -Wall -Wextra -Wno-unused-parameter)
    target_link_libraries(${target} PRIVATE "${MBED}/lib/libmbedtls.a" "${MBED}/lib/libmbedx509.a" "${MBED}/lib/libmbedcrypto.a")
endforeach()
