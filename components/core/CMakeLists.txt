idf_component_register(
    SRCS "src/amiga_disk.cpp" "src/cover_names.cpp" "src/disk_service.cpp" "src/gotek_link.cpp" "src/host_name.cpp" "src/kept_disk.cpp" "src/library.cpp" "src/listing.cpp" "src/picture.cpp" "src/protected_image.cpp" "src/virtual_volume.cpp" "src/web_login.cpp" "src/zip.cpp"
    INCLUDE_DIRS "include"
    REQUIRES pthread
    PRIV_REQUIRES esp_rom)
