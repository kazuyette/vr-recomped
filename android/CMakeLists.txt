# Virtua Racing module (librd_virtuaracing.so), built from the decomp project.
#   VR_DIR      decomp\VirtuaRacing (sources, VERSION)
#   VR_TCC_DIR  libtcc for Android arm64 (libtcc.h + libtcc.a), made by VR_DIR/tools/tcc_android.sh;
#               default VR_DIR/android/tcc-arm64
# The module holds no code of the game (1.4.4): the PC launcher puts the program it translated from the player's vr.zip
# (gen_all_pc.c, tgp_prog.h) in the .rdpack, and the module compiles it in memory with libtcc at start (pc/vr_jeu.c).
# The ROM set (vr.zip) is read in place at run time.
file(READ "${VR_DIR}/VERSION" VR_VERSION)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${VR_DIR}/VERSION")
string(STRIP "${VR_VERSION}" VR_VERSION)
set(P "${VR_DIR}/pc")
set(S "${VR_DIR}/pc/son")
if(NOT VR_TCC_DIR)
    set(VR_TCC_DIR "${VR_DIR}/android/tcc-arm64")
endif()
if(NOT EXISTS "${VR_TCC_DIR}/libtcc.a")
    message(FATAL_ERROR "Virtua Racing: no libtcc for Android in ${VR_TCC_DIR}: run sh ${VR_DIR}/tools/tcc_android.sh <NDK folder>")
endif()
# the headers the translated program includes, built into the module as text (tools/entetes.py)
find_program(VR_PYTHON NAMES python3 python REQUIRED)
set(ENTETES "${CMAKE_CURRENT_BINARY_DIR}/vr_jeu_entetes.h")
add_custom_command(OUTPUT "${ENTETES}"
    COMMAND "${VR_PYTHON}" "${VR_DIR}/tools/entetes.py" "${VR_DIR}/recomp/v60hal.h" "${VR_DIR}/recomp/pclog.h"
            "${VR_DIR}/tgp/tgp.h" "${ENTETES}"
    DEPENDS "${VR_DIR}/tools/entetes.py" "${VR_DIR}/recomp/v60hal.h" "${VR_DIR}/recomp/pclog.h" "${VR_DIR}/tgp/tgp.h")
add_library(rd_virtuaracing SHARED "${ENTETES}"
    ${P}/vr_jeu.c ${VR_DIR}/recomp/v60hal.c ${VR_DIR}/recomp/machine.c ${VR_DIR}/recomp/pont.c
    ${VR_DIR}/tgp/tgp.c
    ${P}/vr_machine.c ${P}/vr_rendu.c ${P}/vr_distance.c ${P}/vr_reseau.c ${P}/vr_romset.c ${P}/vr_gles.c ${P}/vr_rt.c
    ${S}/musashi/m68kcpu.c ${S}/musashi/m68kops.c ${S}/musashi/m68kdasm.c ${S}/musashi/softfloat/softfloat.c
    ${S}/ymfm/ymfm_opn.cpp ${S}/ymfm/ymfm_adpcm.cpp ${S}/ymfm/ymfm_ssg.cpp ${S}/vr_ym.cpp ${S}/vr_son.c ${S}/vr_mpcm.c
    ${VR_DIR}/src/port/main_android.c)
target_include_directories(rd_virtuaracing PRIVATE "${P}" "${VR_DIR}/recomp" "${VR_DIR}/tgp" "${S}" "${S}/musashi"
    "${VR_TCC_DIR}" "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_definitions(rd_virtuaracing PRIVATE VR_VERSION="${VR_VERSION}"
    AVEC_TGP V60_VOLATILE V60_ECRITURE V60_PCJEU V60_SANS_JOURNAL VR_BIBLIO VR_JEU_EXTERNE)
# same results as the PC build: no fused multiply-add, signed char (checked frame by frame under qemu, 2026-09-29;
# the translated program compiled by libtcc for arm64 too, 2026-11-28)
target_compile_options(rd_virtuaracing PRIVATE -O2 -w -fno-strict-aliasing -ffp-contract=off -fsigned-char
    $<$<COMPILE_LANGUAGE:CXX>:-std=c++14>)
target_link_libraries(rd_virtuaracing "${VR_TCC_DIR}/libtcc.a" EGL GLESv3 log m dl)
target_link_options(rd_virtuaracing PRIVATE -Wl,-z,max-page-size=16384)
message(STATUS "Virtua Racing module ${VR_VERSION} (game code compiled at start by libtcc): ${VR_DIR}")
