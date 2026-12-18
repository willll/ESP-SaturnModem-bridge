idf_component_register(SRCS "main.c" "netlink.c" INCLUDE_DIRS ".")
# idf.py flash also writes data/ (PlatformIO: pio run -t uploadfs)
spiffs_create_partition_image(spiffs ../data FLASH_IN_PROJECT)
