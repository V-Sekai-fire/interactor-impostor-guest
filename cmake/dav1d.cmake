# dav1d without meson: the portable C decoder at 8 bits per component, single threaded, no assembly.
set(DAV1D_COMMON cdf cpu ctx data decode dequant_tables getbits intra_edge itx_1d lf_mask lib log mem msac obu pal picture qm ref refmvs scan tables thread_task warpmv wedge)
set(DAV1D_PER_DEPTH cdef_apply cdef fg_apply filmgrain ipred_prepare ipred itx lf_apply loopfilter looprestoration lr_apply mc recon)
list(TRANSFORM DAV1D_COMMON REPLACE "(.+)" "${DAV1D_DIR}/src/\\1.c")
list(TRANSFORM DAV1D_PER_DEPTH REPLACE "(.+)" "${DAV1D_DIR}/src/\\1_tmpl.c")

add_library(dav1d STATIC ${DAV1D_COMMON} ${DAV1D_PER_DEPTH})
set_target_properties(dav1d PROPERTIES C_STANDARD 11 C_EXTENSIONS ON)
set_source_files_properties(${DAV1D_PER_DEPTH} PROPERTIES COMPILE_DEFINITIONS BITDEPTH=8)
target_include_directories(dav1d PRIVATE ${CMAKE_CURRENT_LIST_DIR}/dav1d ${DAV1D_DIR} PUBLIC ${DAV1D_DIR}/include)
target_compile_options(dav1d PRIVATE -w -ffunction-sections -fdata-sections)
if(TARGET sandbox_api)
	target_compile_options(dav1d PRIVATE $<TARGET_PROPERTY:sandbox_api,INTERFACE_COMPILE_OPTIONS>)
endif()
