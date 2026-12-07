idf_component_register(SRCS "linux_boot.c" "tiny_jffs2_reader.c"
                       INCLUDE_DIRS ""
                       # esp_psram must be listed: the project is a MINIMAL_BUILD,
                       # and without it CONFIG_SPIRAM silently doesn't exist
                       PRIV_REQUIRES esp_partition esp_psram esp_rom soc)
