if(NOT EXISTS "${BINARY}")
    message(FATAL_ERROR "Firmware binary was not generated: ${BINARY}")
endif()

file(SIZE "${BINARY}" BINARY_SIZE)
math(EXPR APP_FLASH_SIZE "${FLASH_SIZE} - ${RESERVED_SIZE}")
if(BINARY_SIZE GREATER APP_FLASH_SIZE)
    message(FATAL_ERROR
        "Firmware is ${BINARY_SIZE} bytes, exceeding the ${APP_FLASH_SIZE}-byte "
        "application region. The final ${RESERVED_SIZE} bytes are reserved for presets."
    )
endif()
