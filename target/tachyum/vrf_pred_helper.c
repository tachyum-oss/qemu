#include "qemu/osdep.h"
#include "qemu/log.h"
#include "cpu.h"
#include "qemu/host-utils.h"
#include "accel/tcg/cpu-ldst.h"
#include "tcg/tcg-gvec-desc.h"
#include "exec/helper-proto.h"
#include "math_helper.h"
#include "predicate.h"

/*
 * helper-proto.h above already pulled this family's table in decl mode.
 * That include self-cleaned its macros, so no #undef wall is needed here.
 */
#define GEN_VEC_HELPER_DEFINES
#include "vrf-pred.h.inc"
