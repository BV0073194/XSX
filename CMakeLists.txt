cmake_minimum_required(VERSION 3.25)
project(xsx LANGUAGES CXX)
if(NOT EXISTS "${PROJECT_SOURCE_DIR}/ds/native/include/dstorage.h")
 file(DOWNLOAD https://api.nuget.org/v3-flatcontainer/microsoft.direct3d.directstorage/1.3.0/microsoft.direct3d.directstorage.1.3.0.nupkg ${PROJECT_BINARY_DIR}/ds.zip EXPECTED_HASH SHA256=8AB6C1082537565388B79050D94FDD7F5F437CD0F1D909E7B19F786042B97177)
 file(ARCHIVE_EXTRACT INPUT ${PROJECT_BINARY_DIR}/ds.zip DESTINATION ${PROJECT_SOURCE_DIR}/ds)
endif()
set(ds ${PROJECT_SOURCE_DIR}/ds/native)
add_executable(xsx main.cpp)
option(XSX_STAGE "Build into candidate/ and publish only after successful tests" OFF)
if(XSX_STAGE)
 set_target_properties(xsx PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/candidate/$<CONFIG>")
 add_custom_target(publish
   COMMAND "${CMAKE_CTEST_COMMAND}" -C "$<CONFIG>" --output-on-failure --no-tests=error
   COMMAND "${CMAKE_COMMAND}" "-Dsource=$<TARGET_FILE_DIR:xsx>" "-Ddest=${PROJECT_BINARY_DIR}/$<CONFIG>" -P "${PROJECT_SOURCE_DIR}/publish.cmake"
   DEPENDS xsx WORKING_DIRECTORY "${PROJECT_BINARY_DIR}" VERBATIM)
endif()
target_compile_features(xsx PRIVATE cxx_std_23)
target_compile_options(xsx PRIVATE /W4 /EHsc)
target_include_directories(xsx PRIVATE ${ds}/include ${PROJECT_SOURCE_DIR})
target_link_libraries(xsx PRIVATE WinHvPlatform dxgi d3d12 xinput ${ds}/lib/x64/dstorage.lib)
add_custom_command(TARGET xsx POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_directory ${ds}/bin/x64 $<TARGET_FILE_DIR:xsx>)
enable_testing()
foreach(mode scheduler gpu storage guest long64 protect smp devices apic watchdog eight paging displaydisk diagnostics)
 add_test(NAME ${mode} COMMAND xsx ${mode})
endforeach()
set_tests_properties(guest long64 protect smp devices apic watchdog eight paging displaydisk diagnostics PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 10)








set(llvm "C:/Program Files/Microsoft Visual Studio/18/Community/VC/Tools/Llvm/x64/bin" CACHE PATH "LLVM tools")
find_program(assembler clang HINTS "${llvm}" REQUIRED)
find_program(ldlinux ld.lld HINTS "${llvm}" REQUIRED)
add_custom_command(OUTPUT kernel.inc
 COMMAND "${assembler}" --target=x86_64-none-elf -std=c++23 -O2 -ffreestanding -fno-exceptions -fno-unwind-tables -fno-asynchronous-unwind-tables -mno-red-zone -mno-sse -c "${PROJECT_SOURCE_DIR}/kernel.cpp" -o kernel.o
 COMMAND "${ldlinux}" --image-base=0 --oformat=binary -Ttext=0x8000 kernel.o -o kernel.bin
 COMMAND ${CMAKE_COMMAND} -Dinfile=kernel.bin -Doutfile=kernel.inc -P "${PROJECT_SOURCE_DIR}/embed.cmake"
 DEPENDS kernel.cpp embed.cmake VERBATIM)
target_sources(xsx PRIVATE ${PROJECT_BINARY_DIR}/kernel.inc)
target_include_directories(xsx PRIVATE ${PROJECT_BINARY_DIR})
add_test(NAME boot COMMAND xsx boot)
set_tests_properties(boot PROPERTIES TIMEOUT 15 SKIP_RETURN_CODE 77)
add_test(NAME reject COMMAND xsx reject)
set_tests_properties(reject PROPERTIES TIMEOUT 10 SKIP_RETURN_CODE 77)
find_program(rustc rustc REQUIRED)
add_custom_command(OUTPUT image.exe
 COMMAND "${rustc}" --edition=2024 -O "${PROJECT_SOURCE_DIR}/image.rs" -o image.exe
 DEPENDS image.rs VERBATIM)
add_custom_target(images_tool DEPENDS image.exe)
add_custom_command(OUTPUT media.obj media_tests.exe
 COMMAND "${rustc}" --edition=2024 -O -C panic=abort --crate-type lib --emit=obj "${PROJECT_SOURCE_DIR}/media.rs" -o media.obj
 COMMAND "${rustc}" --edition=2024 --test "${PROJECT_SOURCE_DIR}/media.rs" -o media_tests.exe
 DEPENDS media.rs VERBATIM)
target_sources(xsx PRIVATE ${PROJECT_BINARY_DIR}/media.obj)
add_test(NAME media COMMAND "${PROJECT_BINARY_DIR}/media_tests.exe")
add_test(NAME xbox COMMAND xsx --xbox)
add_test(NAME xbox_bad_args COMMAND xsx --xbox --iso)
set_tests_properties(xbox_bad_args PROPERTIES WILL_FAIL TRUE)
set_tests_properties(xbox PROPERTIES TIMEOUT 20)
set(guest_flags --target=x86_64-none-elf -std=c++23 -Wno-register -ffreestanding -fno-exceptions -fno-rtti -fno-stack-protector -O2 -mno-sse)

add_custom_command(OUTPUT init.inc
 COMMAND "${assembler}" ${guest_flags} -c "${PROJECT_SOURCE_DIR}/init.cpp" -o init.o
 COMMAND "${ldlinux}" -static --build-id=none -o init.elf init.o
 COMMAND "${PROJECT_BINARY_DIR}/image.exe" init "${CMAKE_COMMAND}"
 WORKING_DIRECTORY "${PROJECT_BINARY_DIR}"
 DEPENDS init.cpp images_tool image.exe VERBATIM)
target_sources(xsx PRIVATE ${PROJECT_BINARY_DIR}/init.inc)
target_link_libraries(xsx PRIVATE bcrypt)
add_test(NAME linux COMMAND xsx linux)
set_tests_properties(linux PROPERTIES TIMEOUT 50 SKIP_RETURN_CODE 77)
add_test(NAME linux8 COMMAND xsx linux8)
set_tests_properties(linux8 PROPERTIES TIMEOUT 50)
if(NOT EXISTS "${PROJECT_BINARY_DIR}/busybox.deb")
 file(DOWNLOAD "https://deb.debian.org/debian/pool/main/b/busybox/busybox-static_1.37.0-6+b10_amd64.deb" "${PROJECT_BINARY_DIR}/busybox.deb" EXPECTED_HASH SHA256=70bc72272e4bd964482eda7414864ba307c0aabc703977d7c5a37f140e710d00)
endif()
add_custom_command(OUTPUT shell.inc shell.cpio
 COMMAND "${assembler}" ${guest_flags} -c "${PROJECT_SOURCE_DIR}/gpu_client.cpp" -o gpu_client.o
 COMMAND "${ldlinux}" -static --build-id=none -o gpu_client.elf gpu_client.o
 COMMAND "${assembler}" ${guest_flags} -c "${PROJECT_SOURCE_DIR}/dashboard_client.cpp" -o dashboard_client.o
 COMMAND "${ldlinux}" -static --build-id=none -o dashboard_client.elf dashboard_client.o
 COMMAND "${assembler}" ${guest_flags} -c "${PROJECT_SOURCE_DIR}/shell_init.cpp" -o shell_init.o
 COMMAND "${ldlinux}" -static --build-id=none -o shell_init.elf shell_init.o
 COMMAND "${PROJECT_BINARY_DIR}/image.exe" shell "${CMAKE_COMMAND}"
 WORKING_DIRECTORY "${PROJECT_BINARY_DIR}"
 DEPENDS gpu_client.cpp dashboard_client.cpp xsx_gpu.h shell_init.cpp image.rs images_tool image.exe "${PROJECT_BINARY_DIR}/busybox.deb" VERBATIM)
target_sources(xsx PRIVATE ${PROJECT_BINARY_DIR}/shell.inc)
add_custom_command(TARGET xsx POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different "${PROJECT_BINARY_DIR}/shell.cpio" $<TARGET_FILE_DIR:xsx>)
add_test(NAME virtqueue COMMAND xsx virtqueue)
set_tests_properties(linux8 PROPERTIES SKIP_RETURN_CODE 77)

target_link_libraries(xsx PRIVATE d3dcompiler)
add_test(NAME linux7 COMMAND xsx linux7-test)
set_tests_properties(linux7 PROPERTIES TIMEOUT 40 SKIP_RETURN_CODE 77)
add_test(NAME dashboard COMMAND xsx dashboard-test)
set_tests_properties(dashboard PROPERTIES TIMEOUT 50 SKIP_RETURN_CODE 77)
set_tests_properties(linux8 linux7 dashboard PROPERTIES RESOURCE_LOCK m6test)
add_test(NAME net-bounds COMMAND xsx net-bounds)




add_test(NAME xbox_media COMMAND xsx --xbox --media-test)
set_tests_properties(xbox_media PROPERTIES TIMEOUT 15)
add_custom_target(recovery_tool
 COMMAND "${rustc}" --edition=2024 -O "${PROJECT_SOURCE_DIR}/recovery.rs" -o recovery.exe
 DEPENDS recovery.rs VERBATIM)
add_custom_command(OUTPUT recovery_guest.inc
 COMMAND "${assembler}" ${guest_flags} -mno-red-zone -fno-asynchronous-unwind-tables -c "${PROJECT_SOURCE_DIR}/recovery_guest.cpp" -o recovery_guest.o
 COMMAND "${ldlinux}" --image-base=0 --oformat=binary -T "${PROJECT_SOURCE_DIR}/recovery.ld" recovery_guest.o -o recovery_guest.bin
 COMMAND ${CMAKE_COMMAND} -Dinfile=recovery_guest.bin -Doutfile=recovery_guest.inc -P "${PROJECT_SOURCE_DIR}/embed.cmake"
 DEPENDS recovery_guest.cpp recovery_index.hpp recovery_layout.hpp recovery.ld embed.cmake VERBATIM)
target_sources(xsx PRIVATE ${PROJECT_BINARY_DIR}/recovery_guest.inc)
set_tests_properties(media PROPERTIES ENVIRONMENT "XSX_STARTUP_EXE=$<TARGET_FILE:xsx>" TIMEOUT 30)
if(EXISTS "${PROJECT_BINARY_DIR}/recovery.ntfs")
 add_test(NAME recovery_startup COMMAND xsx --xbox --startup "${PROJECT_BINARY_DIR}/recovery.ntfs")
 set_tests_properties(recovery_startup PROPERTIES TIMEOUT 40 PASS_REGULAR_EXPRESSION "Staging verified")
endif()


add_executable(trust_probe EXCLUDE_FROM_ALL trust_probe.cpp)
target_compile_features(trust_probe PRIVATE cxx_std_23)
target_link_libraries(trust_probe PRIVATE crypt32 wintrust)
add_executable(xvd_signature_test xvd_signature_test.cpp)
target_compile_features(xvd_signature_test PRIVATE cxx_std_23)
target_link_libraries(xvd_signature_test PRIVATE bcrypt)
add_dependencies(xsx xvd_signature_test)
add_executable(boot_services_test firmware/signed/boot_services_test.cpp)
target_compile_features(boot_services_test PRIVATE cxx_std_20)
add_dependencies(xsx boot_services_test)
add_test(NAME signature_pss COMMAND xvd_signature_test)
set_tests_properties(signature_pss PROPERTIES TIMEOUT 45)
add_test(NAME lab_handoff COMMAND xsx --xbox --handoff-test)
add_test(NAME vm_state COMMAND xsx --vm-state)
set_tests_properties(vm_state PROPERTIES TIMEOUT 15)
set_tests_properties(lab_handoff PROPERTIES TIMEOUT 25)

find_program(efi_linker lld-link HINTS "${llvm}" REQUIRED)
add_custom_command(OUTPUT xsx-esp.img
 COMMAND "${assembler}" --target=x86_64-pc-windows-msvc -std=c++23 -O2 -ffreestanding -fno-stack-protector -fno-exceptions -fno-rtti -mno-red-zone -c "${PROJECT_SOURCE_DIR}/firmware/main.cpp" -o xsx-efi.obj
 COMMAND "${efi_linker}" /subsystem:efi_application /entry:efi_main /nodefaultlib /machine:x64 /out:BOOTX64.EFI xsx-efi.obj
 COMMAND "${rustc}" --edition=2024 -O "${PROJECT_SOURCE_DIR}/firmware/fat.rs" -o make_esp.exe
 COMMAND "${PROJECT_BINARY_DIR}/make_esp.exe" BOOTX64.EFI xsx-esp.img
 WORKING_DIRECTORY "${PROJECT_BINARY_DIR}"
 DEPENDS firmware/main.cpp firmware/efi.hpp firmware/fat.rs VERBATIM)
add_custom_target(esp DEPENDS xsx-esp.img)
add_custom_command(OUTPUT firmware.exe
 COMMAND "${rustc}" --edition=2024 -O "${PROJECT_SOURCE_DIR}/firmware/runner.rs" -o firmware.exe
 DEPENDS firmware/runner.rs VERBATIM)
add_custom_target(firmware_boot DEPENDS firmware.exe xsx-esp.img)
add_custom_target(firmware_check COMMAND "${PROJECT_BINARY_DIR}/firmware.exe" test WORKING_DIRECTORY "${PROJECT_BINARY_DIR}" DEPENDS firmware_boot VERBATIM)
add_custom_command(OUTPUT recovery-esp.img
 COMMAND "${assembler}" --target=x86_64-pc-windows-msvc -DXSX_RECOVERY -std=c++23 -O2 -ffreestanding -fno-stack-protector -fno-exceptions -fno-rtti -mno-red-zone -c "${PROJECT_SOURCE_DIR}/firmware/main.cpp" -o recovery-efi.obj
 COMMAND "${efi_linker}" /subsystem:efi_application /entry:efi_main /nodefaultlib /machine:x64 /out:recovery.efi recovery-efi.obj
 COMMAND "${PROJECT_BINARY_DIR}/make_esp.exe" recovery.efi recovery-esp.img
 WORKING_DIRECTORY "${PROJECT_BINARY_DIR}"
 DEPENDS xsx-esp.img firmware/efi.hpp firmware/main.cpp firmware/recovery.hpp recovery_index.hpp recovery_layout.hpp VERBATIM)
add_custom_target(recovery_firmware DEPENDS firmware.exe recovery-esp.img)

set(lab "${PROJECT_SOURCE_DIR}/firmware/signed")
set(lab_flags --target=x86_64-pc-windows-msvc -std=c++23 -O2 -ffreestanding -fno-stack-protector -fno-exceptions -fno-rtti -mno-red-zone)
set(lab_link /subsystem:efi_application /entry:efi_main /nodefaultlib /machine:x64 /opt:ref)
set(lab_cargo build --manifest-path "${lab}/Cargo.toml" --target-dir auth --locked --release)
add_custom_command(OUTPUT signed-esp.img rejected-esp.img
 COMMAND cargo ${lab_cargo} --lib
 COMMAND cargo ${lab_cargo} --bin sign --features getrandom
 COMMAND "${assembler}" ${lab_flags} -c "${lab}/kernel.cpp" -o lab-kernel.obj
 COMMAND "${efi_linker}" ${lab_link} /out:lab-kernel.efi lab-kernel.obj
 COMMAND "${PROJECT_BINARY_DIR}/auth/release/sign.exe"
 COMMAND "${assembler}" ${lab_flags} -I. -c "${lab}/loader.cpp" -o lab-loader.obj
 COMMAND "${efi_linker}" ${lab_link} /out:loader.efi lab-loader.obj auth/release/xsx_auth.lib
 COMMAND "${PROJECT_BINARY_DIR}/make_esp.exe" loader.efi signed-esp.img
 COMMAND "${assembler}" ${lab_flags} -I. -DNEGATIVE_TEST -c "${lab}/loader.cpp" -o reject.obj
 COMMAND "${efi_linker}" ${lab_link} /out:reject.efi reject.obj auth/release/xsx_auth.lib
 COMMAND "${PROJECT_BINARY_DIR}/make_esp.exe" reject.efi rejected-esp.img
 WORKING_DIRECTORY "${PROJECT_BINARY_DIR}"
 DEPENDS xsx-esp.img firmware/efi.hpp "${lab}/kernel.cpp" "${lab}/boot_services.hpp" "${lab}/loader.cpp" "${lab}/src/lib.rs" "${lab}/src/sign.rs" "${lab}/Cargo.toml" "${lab}/Cargo.lock" VERBATIM)
add_custom_target(signed_boot DEPENDS signed-esp.img rejected-esp.img)
add_custom_target(signed_check
 COMMAND python "${lab}/boot.py" --test WORKING_DIRECTORY "${PROJECT_BINARY_DIR}" DEPENDS signed_boot VERBATIM)

set(m12 "${PROJECT_BINARY_DIR}/m12")
file(MAKE_DIRECTORY "${m12}")
add_custom_command(OUTPUT m12/signed-esp.img m12/rejected-esp.img
 COMMAND "${assembler}" ${lab_flags} -DPLATFORM -c "${lab}/kernel.cpp" -o lab-kernel.obj
 COMMAND "${efi_linker}" ${lab_link} /out:lab-kernel.efi lab-kernel.obj
 COMMAND "${PROJECT_BINARY_DIR}/auth/release/sign.exe"
 COMMAND "${assembler}" ${lab_flags} -DPLATFORM -I. -c "${lab}/loader.cpp" -o lab-loader.obj
 COMMAND "${efi_linker}" ${lab_link} /out:loader.efi lab-loader.obj ../auth/release/xsx_auth.lib
 COMMAND "${PROJECT_BINARY_DIR}/make_esp.exe" loader.efi signed-esp.img
 COMMAND "${assembler}" ${lab_flags} -DPLATFORM -DNEGATIVE_TEST -I. -c "${lab}/loader.cpp" -o reject.obj
 COMMAND "${efi_linker}" ${lab_link} /out:reject.efi reject.obj ../auth/release/xsx_auth.lib
 COMMAND "${PROJECT_BINARY_DIR}/make_esp.exe" reject.efi rejected-esp.img
 WORKING_DIRECTORY "${m12}"
 DEPENDS signed-esp.img "${lab}/platform.hpp" recovery_layout.hpp recovery_index.hpp VERBATIM)
add_custom_target(platform_boot DEPENDS m12/signed-esp.img m12/rejected-esp.img)
add_custom_target(platform_check COMMAND python "${lab}/boot.py" --platform --test WORKING_DIRECTORY "${PROJECT_BINARY_DIR}" DEPENDS platform_boot VERBATIM)

file(MAKE_DIRECTORY "${PROJECT_BINARY_DIR}/m13")
add_custom_target(menu_boot
 COMMAND "${assembler}" ${lab_flags} -c "${PROJECT_SOURCE_DIR}/firmware/menu.cpp" -o m13/menu.obj
 COMMAND "${efi_linker}" ${lab_link} /out:m13/menu.efi m13/menu.obj
 COMMAND python "${PROJECT_SOURCE_DIR}/firmware/winpe.py" --menu
 DEPENDS platform_boot recovery_firmware VERBATIM)
add_custom_target(menu_check
 COMMAND python "${PROJECT_SOURCE_DIR}/firmware/menu.py" --test 2
 COMMAND python "${PROJECT_SOURCE_DIR}/firmware/menu.py" --test 3
 WORKING_DIRECTORY "${PROJECT_BINARY_DIR}"
 DEPENDS menu_boot VERBATIM)
add_executable(xvd_audit EXCLUDE_FROM_ALL firmware/inspector.cpp "${PROJECT_BINARY_DIR}/media.obj")
target_compile_definitions(xvd_audit PRIVATE BATCH)
target_link_libraries(xvd_audit PRIVATE bcrypt)
add_executable(inspector WIN32 EXCLUDE_FROM_ALL firmware/inspector.cpp "${PROJECT_BINARY_DIR}/media.obj")
target_link_libraries(inspector PRIVATE bcrypt gdi32 user32)
set_target_properties(inspector xvd_audit PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded" CXX_STANDARD 20)
file(MAKE_DIRECTORY "${PROJECT_BINARY_DIR}/m14")
add_custom_target(inspector_boot
 COMMAND "${assembler}" ${lab_flags} -DINSPECTOR -c "${PROJECT_SOURCE_DIR}/firmware/menu.cpp" -o m14/menu.obj
 COMMAND "${efi_linker}" ${lab_link} /out:m14/menu.efi m14/menu.obj
 COMMAND python "${PROJECT_SOURCE_DIR}/firmware/winpe.py" --menu --inspect
 DEPENDS inspector platform_boot recovery_firmware VERBATIM)

# Build the installed image first. The separately signed installer includes
# its EFI volume and partition tables as immutable data.
set(m15 "${PROJECT_BINARY_DIR}/m15")
foreach(stage system installer)
 file(MAKE_DIRECTORY "${m15}/${stage}")
 set(defines -DPLATFORM -DSSD)
 set(inputs signed-esp.img)
 set(layout_cmd)
 if(stage STREQUAL "installer")
  list(APPEND defines -DINSTALLER)
  list(APPEND inputs m15/system/esp.img "${lab}/layout.py")
  set(layout_cmd COMMAND python "${lab}/layout.py")
 endif()
 add_custom_command(OUTPUT m15/${stage}/esp.img
  ${layout_cmd}
  COMMAND "${assembler}" ${lab_flags} ${defines} -I. -c "${lab}/kernel.cpp" -o lab-kernel.obj
  COMMAND "${efi_linker}" ${lab_link} /out:lab-kernel.efi lab-kernel.obj
  COMMAND "${PROJECT_BINARY_DIR}/auth/release/sign.exe"
  COMMAND "${assembler}" ${lab_flags} ${defines} -I. -c "${lab}/loader.cpp" -o lab-loader.obj
  COMMAND "${efi_linker}" ${lab_link} /out:loader.efi lab-loader.obj ../../auth/release/xsx_auth.lib
  COMMAND "${PROJECT_BINARY_DIR}/make_esp.exe" loader.efi esp.img
  WORKING_DIRECTORY "${m15}/${stage}"
  DEPENDS ${inputs} "${lab}/platform.hpp" "${lab}/ssd.hpp" "${lab}/kernel.cpp" "${lab}/loader.cpp"
  VERBATIM)
endforeach()
add_custom_target(ssd_boot DEPENDS m15/installer/esp.img)
add_custom_target(ssd_check COMMAND python "${lab}/ssd.py" --test WORKING_DIRECTORY "${PROJECT_BINARY_DIR}" DEPENDS ssd_boot VERBATIM)

# Isolated development signer and position-independent WHP test guest.
set(probe_dir "${PROJECT_BINARY_DIR}/boot-lab")
file(MAKE_DIRECTORY "${probe_dir}")
add_custom_command(OUTPUT boot-lab/signed.inc boot-lab/auth/release/xsx_auth.lib boot-lab/auth/release/sign.exe
 COMMAND cargo ${lab_cargo} --lib
 COMMAND cargo ${lab_cargo} --bin sign --features getrandom
 COMMAND "${assembler}" --target=x86_64-pc-windows-msvc -c "${lab}/probe.s" -o probe.obj
 COMMAND "${efi_linker}" /subsystem:native /entry:probe /fixed /nodefaultlib /machine:x64 /out:lab-kernel.efi probe.obj
 COMMAND "${probe_dir}/auth/release/sign.exe"
 WORKING_DIRECTORY "${probe_dir}"
 DEPENDS "${lab}/probe.s" "${lab}/src/lib.rs" "${lab}/src/sign.rs" "${lab}/Cargo.toml" "${lab}/Cargo.lock" VERBATIM)
target_sources(xsx PRIVATE "${probe_dir}/signed.inc")
target_link_libraries(xsx PRIVATE "${probe_dir}/auth/release/xsx_auth.lib")
add_test(NAME signed_probe COMMAND xsx xbox-boot-test)

set(m17 "${PROJECT_SOURCE_DIR}/m17")
file(MAKE_DIRECTORY "${PROJECT_BINARY_DIR}/m17")
add_custom_command(OUTPUT m17/signed.inc
 COMMAND "${efi_linker}" /lib /machine:x64 /def:${m17}/lab.def /out:lab.lib
 COMMAND "${assembler}" ${lab_flags} -Oz -mno-sse -fno-builtin -c "${m17}/kernel.cpp" -o kernel.obj
 COMMAND "${efi_linker}" /subsystem:native /entry:start /nodefaultlib /machine:x64 /dynamicbase /timestamp:0 /out:lab-kernel.efi kernel.obj lab.lib
 COMMAND "${probe_dir}/auth/release/sign.exe" m17
 WORKING_DIRECTORY "${PROJECT_BINARY_DIR}/m17"
 DEPENDS boot-lab/signed.inc boot-lab/auth/release/sign.exe "${m17}/lab.def" "${m17}/kernel.cpp" "${m17}/boot_handoff.hpp" m18/live.hpp m18/resident.hpp m19/guest.hpp m19/device.hpp m17/drawing.hpp m18/rounds.inc m20/abi.hpp VERBATIM)
target_sources(xsx PRIVATE "${PROJECT_BINARY_DIR}/m17/signed.inc")
add_test(NAME m17 COMMAND xsx m17-test)
if(EXISTS "${PROJECT_BINARY_DIR}/recovery.ntfs")
 add_test(NAME m17_recovery COMMAND xsx m17-integration "${PROJECT_BINARY_DIR}/recovery.ntfs")
endif()
file(MAKE_DIRECTORY "${PROJECT_BINARY_DIR}/m18")
if(EXISTS "${PROJECT_BINARY_DIR}/recovery.ntfs")
 add_test(NAME m18_cold_boot COMMAND xsx m18-test)
 set_tests_properties(m18_cold_boot PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" TIMEOUT 270)
endif()
file(MAKE_DIRECTORY "${PROJECT_BINARY_DIR}/m19")
if(EXISTS "${PROJECT_BINARY_DIR}/recovery.ntfs")
 add_test(NAME m19_platform COMMAND xsx m19-test)
 set_tests_properties(m19_platform PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" TIMEOUT 270 RESOURCE_LOCK lab_ssd)
 set_tests_properties(m18_cold_boot PROPERTIES RESOURCE_LOCK lab_ssd)
endif()

file(MAKE_DIRECTORY "${PROJECT_BINARY_DIR}/m20")
add_custom_command(OUTPUT m20/signed.inc
 COMMAND "${assembler}" ${guest_flags} -Os -mno-red-zone -fno-builtin -fno-asynchronous-unwind-tables -c "${PROJECT_SOURCE_DIR}/m20/stage.cpp" -o stage.o
 COMMAND "${ldlinux}" --oformat=binary -T "${PROJECT_SOURCE_DIR}/m20/stage.ld" stage.o -o lab-kernel.efi
 COMMAND "${probe_dir}/auth/release/sign.exe"
 WORKING_DIRECTORY "${PROJECT_BINARY_DIR}/m20"
 DEPENDS boot-lab/auth/release/sign.exe m20/stage.cpp m20/stage.ld m20/abi.hpp m21/launch.hpp m21/abi.hpp m17/boot_handoff.hpp m17/drawing.hpp m18/live.hpp m18/rounds.inc m19/guest.hpp m19/device.hpp VERBATIM)
target_sources(xsx PRIVATE "${PROJECT_BINARY_DIR}/m20/signed.inc")
add_test(NAME m20_chain COMMAND xsx m20-test)
set_tests_properties(m20_chain PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" TIMEOUT 270 RESOURCE_LOCK lab_ssd)

file(MAKE_DIRECTORY "${PROJECT_BINARY_DIR}/m21")
add_custom_command(OUTPUT m21/signed.inc
 COMMAND "${assembler}" ${guest_flags} -Os -mno-red-zone -fno-builtin -fno-asynchronous-unwind-tables -c "${PROJECT_SOURCE_DIR}/m21/services.cpp" -o services.o
 COMMAND "${ldlinux}" --oformat=binary -T "${PROJECT_SOURCE_DIR}/m21/services.ld" services.o -o lab-kernel.efi
 COMMAND "${probe_dir}/auth/release/sign.exe"
 WORKING_DIRECTORY "${PROJECT_BINARY_DIR}/m21"
 DEPENDS boot-lab/auth/release/sign.exe m21/services.cpp m21/services.ld m21/abi.hpp m17/boot_handoff.hpp m17/drawing.hpp m18/live.hpp m18/rounds.inc m19/guest.hpp m19/device.hpp VERBATIM)
target_sources(xsx PRIVATE "${PROJECT_BINARY_DIR}/m21/signed.inc")
add_test(NAME m21_chain COMMAND xsx m21-test)
set_tests_properties(m21_chain PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" TIMEOUT 270 RESOURCE_LOCK lab_ssd)
if(EXISTS "${PROJECT_BINARY_DIR}/recovery.ntfs")
 add_test(NAME m21_recovery_decision COMMAND "${CMAKE_COMMAND}" "-DAPP=$<TARGET_FILE:xsx>"
  "-DMEDIA=${PROJECT_BINARY_DIR}/recovery.ntfs" "-DINVALID_KEY=${PROJECT_BINARY_DIR}/m21/lab-kernel.pub"
  -P "${PROJECT_SOURCE_DIR}/m21/check_recovery.cmake")
endif()
add_executable(xsx_uefi m22/whp.cpp)
target_compile_features(xsx_uefi PRIVATE cxx_std_23)
target_link_libraries(xsx_uefi PRIVATE WinHvPlatform WinHvEmulation)

if(EXISTS "${PROJECT_BINARY_DIR}/m22/fw.bin" AND EXISTS "${PROJECT_BINARY_DIR}/pe/sata.img"
   AND EXISTS "${PROJECT_BINARY_DIR}/m22/edk/usr/share/OVMF/OVMF.fd")
 add_test(NAME m22_desktop COMMAND xsx_uefi --smoke)
 set_tests_properties(m22_desktop PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" TIMEOUT 90)
endif()
add_executable(xsx23 m23/whp.cpp)
target_compile_features(xsx23 PRIVATE cxx_std_23)
target_link_libraries(xsx23 PRIVATE WinHvPlatform WinHvEmulation)
if(EXISTS "${PROJECT_BINARY_DIR}/m23/fw.bin" AND EXISTS "${PROJECT_BINARY_DIR}/pe/sata.img"
   AND EXISTS "${PROJECT_BINARY_DIR}/recovery.ntfs" AND EXISTS "${PROJECT_BINARY_DIR}/m22/edk/usr/share/OVMF/OVMF.fd")
 add_test(NAME m23_test_disk COMMAND python "${PROJECT_SOURCE_DIR}/m23/ssd.py" --smoke)
 set_tests_properties(m23_test_disk PROPERTIES FIXTURES_SETUP m23disk)
 add_test(NAME m23_desktop COMMAND xsx23 --smoke)
 set_tests_properties(m23_desktop PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" TIMEOUT 90 FIXTURES_REQUIRED m23disk)
endif()
add_test(NAME m25_provider COMMAND xsx m25-test)
add_test(NAME m27_handoff COMMAND xsx m27-test)
set_tests_properties(m27_handoff PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" TIMEOUT 180)
set_tests_properties(m25_provider m27_handoff PROPERTIES RESOURCE_LOCK research_ssd)
set_tests_properties(m25_provider PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" TIMEOUT 180)
