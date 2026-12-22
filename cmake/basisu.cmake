# src/xuastc.cpp includes Basis Universal's transcoder, with the options of needle-tools/image-3d's src/xuastc/source.json.
add_library(basisu STATIC ${BASISU_DIR}/zstd/zstddeclib.c)
target_include_directories(basisu PUBLIC ${BASISU_DIR}/transcoder)
target_compile_options(basisu PRIVATE -w -ffunction-sections -fdata-sections)
set_source_files_properties(src/xuastc.cpp PROPERTIES
	COMPILE_DEFINITIONS "BASISD_SUPPORT_ATC=0;BASISD_SUPPORT_PVRTC1=0;BASISD_SUPPORT_PVRTC2=0;BASISD_SUPPORT_FXT1=0;BASISD_SUPPORT_ETC2_EAC_RG11=0"
	COMPILE_OPTIONS "-w;-ffunction-sections;-fdata-sections;-fno-strict-aliasing")
if(TARGET sandbox_api)
	target_compile_options(basisu PRIVATE $<TARGET_PROPERTY:sandbox_api,INTERFACE_COMPILE_OPTIONS>)
endif()
