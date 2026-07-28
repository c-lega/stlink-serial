# combine.cmake - concatenate bootloader and application into one image.
#
# The bootloader is padded with 0xFF up to BOOT_SIZE so the application
# starts at exactly the offset its linker script expects. Run via
# `cmake -P`; see the `combined` target in the top-level CMakeLists.txt.
#
# CMake cannot write binary files, so the actual work is done with objcopy:
# --pad-to extends the bootloader image to the region size, and the two
# pieces are then concatenated as Intel HEX before being converted back.

foreach(var BOOT_BIN APP_BIN OUT_BIN BOOT_SIZE OBJCOPY)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "combine.cmake: ${var} not set")
    endif()
endforeach()

file(SIZE "${BOOT_BIN}" boot_bytes)
file(SIZE "${APP_BIN}"  app_bytes)

if(boot_bytes GREATER BOOT_SIZE)
    message(FATAL_ERROR
        "Bootloader is ${boot_bytes} bytes, which exceeds the ${BOOT_SIZE}-byte "
        "region reserved for it. It would overlap the application.")
endif()

get_filename_component(out_dir "${OUT_BIN}" DIRECTORY)

# Pad the bootloader out to the full region with erased-flash value.
execute_process(
    COMMAND ${OBJCOPY} -I binary -O binary
            --pad-to=${BOOT_SIZE} --gap-fill=0xFF
            "${BOOT_BIN}" "${out_dir}/boot_padded.bin"
    RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
    message(FATAL_ERROR "combine.cmake: objcopy padding failed (${rc})")
endif()

# Concatenate. `cmake -E cat` copies bytes verbatim, so the padded
# bootloader followed by the application yields the exact flash image.
file(REMOVE "${OUT_BIN}")
execute_process(
    COMMAND ${CMAKE_COMMAND} -E cat
            "${out_dir}/boot_padded.bin" "${APP_BIN}"
    OUTPUT_FILE "${OUT_BIN}"
    RESULT_VARIABLE rc
)
if(NOT rc EQUAL 0)
    message(FATAL_ERROR "combine.cmake: concatenation failed (${rc})")
endif()

file(REMOVE "${out_dir}/boot_padded.bin")

file(SIZE "${OUT_BIN}" total_bytes)
math(EXPR pad_bytes "${BOOT_SIZE} - ${boot_bytes}")

message(STATUS
    "combined.bin: bootloader ${boot_bytes} B + pad ${pad_bytes} B "
    "+ application ${app_bytes} B = ${total_bytes} B")
