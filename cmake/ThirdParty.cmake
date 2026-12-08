# Third-party dependency integration (zlib, lz4, zstd, DirectX 12, DXTex, vgmstream, WebM, JSON).
# Phase 1 keeps these optional/interface-backed so the project builds cleanly offline.

option(RESKATE_ENABLE_CAS_CODECS "Enable zlib, LZ4 and Zstandard CAS decoding" OFF)
if(RESKATE_ENABLE_CAS_CODECS)
    find_package(ZLIB 1.2.9 REQUIRED)
    find_package(lz4 CONFIG REQUIRED)
    find_package(zstd CONFIG REQUIRED)
    add_library(reskate_cas_codecs INTERFACE)
    target_link_libraries(reskate_cas_codecs INTERFACE ZLIB::ZLIB lz4::lz4 zstd::libzstd)
    target_compile_definitions(reskate_cas_codecs INTERFACE RESKATE_ENABLE_CAS_CODECS)
endif()

add_library(reskate_dx12 INTERFACE)
if(WIN32)
    target_link_libraries(reskate_dx12 INTERFACE
        d3d12
        dxgi
        dxguid
        user32
        shell32
        ole32
    )
endif()
