/*
 * Fast-path lowering for VLUT (x86 vpternlog).  Many ternary truth tables are
 * really a 1- or 2-input bitwise expression -- exactly the fused op pairs the
 * hardware VLUT is meant to collapse, e.g. (a & b) | c.  For those we emit a
 * couple of native gvec bitwise ops (vand/vor speed) instead of the general
 * per-lane minterm helper.  Only immediates that reduce to <= 2 gvec ops get a
 * recipe, so the emitted code stays tiny and never approaches the per-TB
 * code-size limit that rules out a full 8-minterm gvec expansion.
 *
 * A recipe is matched purely by truth table, computed the same way the ISA
 * indexes the immediate: result bit = imm[(a << 2) | (b << 1) | c], with
 * a = srca (RA), b = srcb (RB), c = srcc (RX).
 *
 * This header carries only the recipe data and the pure-C table builder; the
 * gvec emission lives in translate.c (it needs vec_full_reg_offset()).
 */

typedef enum {
    VBOP_AND, VBOP_OR, VBOP_XOR, VBOP_ANDC, VBOP_ORC, VBOP_NAND, VBOP_NOR, VBOP_EQV
} VlutBop;
#define VLUT_NBOP 8

typedef enum {
    VR_NONE, VR_CONST, VR_MOV, VR_NOT, VR_1OP, VR_BITSEL, VR_2OP
} VlutRecKind;

typedef struct {
    uint8_t kind;       /* VlutRecKind */
    uint8_t op0, op1;   /* VlutBop: inner, outer */
    uint8_t s0, s1, s2; /* source select: 0 = a (RA), 1 = b (RB), 2 = c (RX) */
    uint8_t tfirst;     /* 2op: 1 => op1(inner, s2), 0 => op1(s2, inner) */
} VlutRecipe;

VlutRecipe vlut_recipe[256];

static inline unsigned vlut_bop_eval(unsigned op, unsigned x, unsigned y)
{
    switch (op) {
    case VBOP_AND:  return  (x &  y) & 1;
    case VBOP_OR:   return  (x |  y) & 1;
    case VBOP_XOR:  return  (x ^  y) & 1;
    case VBOP_ANDC: return  (x & ~y) & 1;
    case VBOP_ORC:  return  (x | ~y) & 1;
    case VBOP_NAND: return (~(x &  y)) & 1;
    case VBOP_NOR:  return (~(x |  y)) & 1;
    case VBOP_EQV:  return (~(x ^  y)) & 1;
    }
    return 0;
}

static inline unsigned vlut_recipe_tt(const VlutRecipe *r)
{
    unsigned tt = 0;

    for (unsigned m = 0; m < 8; m++) {
        unsigned s[3] = { (m >> 2) & 1, (m >> 1) & 1, m & 1 };
        unsigned v;

        switch (r->kind) {
        case VR_CONST:
            v = r->op0;
            break;
        case VR_MOV:
            v = s[r->s0];
            break;
        case VR_NOT:
            v = ~s[r->s0];
            break;
        case VR_1OP:
            v = vlut_bop_eval(r->op0, s[r->s0], s[r->s1]);
            break;
        case VR_BITSEL:
            v = s[r->s0] ? s[r->s1] : s[r->s2];
            break;
        case VR_2OP: {
            unsigned t = vlut_bop_eval(r->op0, s[r->s0], s[r->s1]);
            v = r->tfirst ? vlut_bop_eval(r->op1, t, s[r->s2])
                          : vlut_bop_eval(r->op1, s[r->s2], t);
            break;
        }
        default:
            v = 0;
        }
        tt |= (v & 1) << m;
    }
    return tt;
}

/* Claim the truth-table slot for r, but only if still empty (cheaper recipes
 * are offered first, so they win). */
static inline void vlut_try(VlutRecipe r)
{
    unsigned tt = vlut_recipe_tt(&r);

    if (vlut_recipe[tt].kind == VR_NONE) {
        vlut_recipe[tt] = r;
    }
}

static void create_vlut_fastpath(void)
{
    /* ordered source pairs (distinct), for the asymmetric ops */
    static const uint8_t pair[6][2] = {
        {0, 1}, {1, 0}, {0, 2}, {2, 0}, {1, 2}, {2, 1}
    };
    /* {s0, s1, s2}: which single source is the outer operand (s2) */
    static const uint8_t perm[3][3] = { {0, 1, 2}, {0, 2, 1}, {1, 2, 0} };

    /* 1 gvec op: constant (dup_imm) and single-source copy / complement */
    vlut_try((VlutRecipe){ VR_CONST, 0, 0, 0, 0, 0, 0 });
    vlut_try((VlutRecipe){ VR_CONST, 1, 0, 0, 0, 0, 0 });
    for (unsigned si = 0; si < 3; si++) {
        vlut_try((VlutRecipe){ VR_MOV, 0, 0, si, 0, 0, 0 });
        vlut_try((VlutRecipe){ VR_NOT, 0, 0, si, 0, 0, 0 });
    }

    /* 1 gvec op: result = op(si, sj), third source ignored */
    for (unsigned op = 0; op < VLUT_NBOP; op++) {
        for (unsigned p = 0; p < 6; p++) {
            vlut_try((VlutRecipe){ VR_1OP, op, 0, pair[p][0], pair[p][1], 0, 0 });
        }
    }

    /* 1 gvec op: bitsel, sel ? then : else */
    for (unsigned sel = 0; sel < 3; sel++) {
        unsigned x = (sel + 1) % 3, y = (sel + 2) % 3;
        vlut_try((VlutRecipe){ VR_BITSEL, 0, 0, sel, x, y, 0 });
        vlut_try((VlutRecipe){ VR_BITSEL, 0, 0, sel, y, x, 0 });
    }

    /* 2 gvec ops: t = op0(s0, s1); result = op1(t, s2) or op1(s2, t) */
    for (unsigned op0 = 0; op0 < VLUT_NBOP; op0++) {
        for (unsigned op1 = 0; op1 < VLUT_NBOP; op1++) {
            for (unsigned pm = 0; pm < 3; pm++) {
                for (unsigned io = 0; io < 2; io++) {   /* inner operand order */
                    for (unsigned tf = 0; tf < 2; tf++) {   /* outer order */
                        unsigned s0 = perm[pm][io ? 1 : 0];
                        unsigned s1 = perm[pm][io ? 0 : 1];
                        unsigned s2 = perm[pm][2];
                        vlut_try((VlutRecipe){ VR_2OP, op0, op1, s0, s1, s2, tf });
                    }
                }
            }
        }
    }
}
