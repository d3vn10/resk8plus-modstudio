# Third-party dependency integration (zlib, lz4, zstd, DirectX 12, DXTex, vgmstream, WebM, JSON).
# Phase 1 keeps these optional/interface-backed so the project builds cleanly offline.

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
