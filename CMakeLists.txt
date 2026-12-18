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
target_include_directories(xsx PRIVATE ${ds}/include)
target_link_libraries(xsx PRIVATE WinHvPlatform dxgi d3d12 ${ds}/lib/x64/dstorage.lib)
add_custom_command(TARGET xsx POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_directory ${ds}/bin/x64 $<TARGET_FILE_DIR:xsx>)
enable_testing()
foreach(mode scheduler gpu storage guest long64 protect smp devices apic watchdog eight paging displaydisk)
 add_test(NAME ${mode} COMMAND xsx ${mode})
endforeach()
set_tests_properties(guest long64 protect smp devices apic watchdog eight paging displaydisk PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 10)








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
 COMMAND "${assembler}" ${guest_flags} -c "${PROJECT_SOURCE_DIR}/shell_init.cpp" -o shell_init.o
 COMMAND "${ldlinux}" -static --build-id=none -o shell_init.elf shell_init.o
 COMMAND "${PROJECT_BINARY_DIR}/image.exe" shell "${CMAKE_COMMAND}"
 DEPENDS gpu_client.cpp xsx_gpu.h shell_init.cpp images_tool image.exe "${PROJECT_BINARY_DIR}/busybox.deb" VERBATIM)
target_sources(xsx PRIVATE ${PROJECT_BINARY_DIR}/shell.inc)
add_custom_command(TARGET xsx POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different "${PROJECT_BINARY_DIR}/shell.cpio" $<TARGET_FILE_DIR:xsx>)
add_test(NAME virtqueue COMMAND xsx virtqueue)
set_tests_properties(linux8 PROPERTIES SKIP_RETURN_CODE 77)

target_link_libraries(xsx PRIVATE d3dcompiler)
add_test(NAME linux7 COMMAND xsx linux7-test)
set_tests_properties(linux7 PROPERTIES TIMEOUT 40 SKIP_RETURN_CODE 77)
set_tests_properties(linux8 linux7 PROPERTIES RESOURCE_LOCK m6test)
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
 DEPENDS recovery_guest.cpp recovery_layout.hpp recovery.ld embed.cmake VERBATIM)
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
add_test(NAME signature_pss COMMAND xvd_signature_test)
set_tests_properties(signature_pss PROPERTIES TIMEOUT 45)
add_test(NAME lab_handoff COMMAND xsx --xbox --handoff-test)
set_tests_properties(lab_handoff PROPERTIES TIMEOUT 25)

