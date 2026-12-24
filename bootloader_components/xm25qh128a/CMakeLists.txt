idf_component_register(SRCS "xm25qh128a.c" REQUIRES bootloader_support)
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=bootloader_flash_xmc_startup")
