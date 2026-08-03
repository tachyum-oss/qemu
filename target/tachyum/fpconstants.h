#ifndef TARGET_TACHYUM_FPCONSTANTS_H
#define TARGET_TACHYUM_FPCONSTANTS_H

typedef enum {
    FP_CONST_ONE,
    FP_CONST_LN2,
    FP_CONST_EXP2_C2,
    FP_CONST_EXP2_C3,
    FP_CONST_EXP2_C4,
    FP_CONST_EXP2_C5,
    FP_CONST_EXP2_C6,
    FP_CONST_EXP2_C7,
    FP_CONST_EXP2_C8,
    FP_CONST_RLN2,
    FP_CONST_TWO,
    FP_CONST_THREE,
    FP_CONST_HALF,
    FP_CONST_PI,
    FP_CONST_PI_2,
    FP_CONST_PI_4,
    FP_CONST_SIN_C1,
    FP_CONST_SIN_C2,
    FP_CONST_SIN_C3,
    FP_CONST_SIN_C4,
    FP_CONST_SIN_C5,
    FP_CONST_SIN_C6,
    FP_CONST_COS_C2,
    FP_CONST_COS_C3,
    FP_CONST_COS_C4,
    FP_CONST_COS_C5,
    FP_CONST_COS_C6,
    FP_CONST_COS_C7,
    FP_CONST_1_PI,
    FP_CONST_PI_3,
    FP_CONST_1_3,
    FP_CONST_E,
    FP_CONST_MAX = 32
} fp_const_t;

static const uint64_t fpC_dfi[FP_CONST_MAX] = {
    0x3ff0000000000000, // FP_CONST_ONE               1 Taylor series
    0x3fe62e42fefa39ef, // FP_CONST_LN2        0.693147 Taylor series ln(2)
    0x3fcebfbdff82c58f, // FP_CONST_EXP2_C2    0.240227 Taylor series ln(2)^2/2!
    0x3fac6b08d704a0c0, // FP_CONST_EXP2_C3   0.0555041 Taylor series ln(2)^3/3!
    0x3f83b2ab6fba4e77, // FP_CONST_EXP2_C4  0.00961813 Taylor series ln(2)^4/4!
    0x3f55d87fe78a6731, // FP_CONST_EXP2_C5  0.00133336 Taylor series ln(2)^5/5!
    0x3f2430912f86c787, // FP_CONST_EXP2_C6 0.000154035 Taylor series ln(2)^6/6!
    0x3eeffcbfc588b0c7, // FP_CONST_EXP2_C7 1.52527e-05 Taylor series ln(2)^7/7!
    0x3eb62c0223a5c824, // FP_CONST_EXP2_C8 1.32155e-06 Taylor series ln(2)^8/8!
    0x3ff71547652b82fe, // FP_CONST_RLN2         1.4427 Precondition x to calculate (e**x) using (2.0**x) algorithm
    0x4000000000000000, // FP_CONST_TWO               2 Newton-Raphson to improve the calculated value of 1/x
    0x4008000000000000, // FP_CONST_THREE             3 Newton-Raphson to improve the calculated value of 1/sqrt(x)
    0x3fe0000000000000, // FP_CONST_HALF            0.5 Term used by Goldschmidt sqrt corrections
    0x400921fb54442d18, // FP_CONST_PI                  Pi
    0x3ff921fb54442d18, // FP_CONST_PI_2                Pi/2
    0x3fe921fb54442d18, // FP_CONST_PI_4                Pi/4
    0x3fc5555555555555, // FP_CONST_SIN_C1              1/3!
    0x3f81111111111111, // FP_CONST_SIN_C2              1/5!
    0x3f2a01a01a01a01a, // FP_CONST_SIN_C3              1/7!
    0x3ec71de3a556c734, // FP_CONST_SIN_C4              1/9!
    0x3e5ae64567f544e4, // FP_CONST_SIN_C5              1/11!
    0x3de6124613a86d09, // FP_CONST_SIN_C6              1/13!
    0x3fa5555555555555, // FP_CONST_COS_C2              1/4!
    0x3f56c16c16c16c17, // FP_CONST_COS_C3              1/6!
    0x3efa01a01a01a01a, // FP_CONST_COS_C4              1/8!
    0x3e927e4fb7789f5c, // FP_CONST_COS_C5              1/10!
    0x3e21eed8eff8d898, // FP_CONST_COS_C6              1/12!
    0x3da93974a8c07c9d, // FP_CONST_COS_C7              1/14!
    0x3fd45f306dc9c883, // FP_CONST_1_PI                1/Pi
    0x3ff0c152382d7365, // FP_CONST_PI_3                Pi/3
    0x3fd5555555555555, // FP_CONST_1_3                 1/3
    0x4005bf0a8b145769  // FP_CONST_E                   e
};

static const double* const fpC_df = (double*)fpC_dfi;

static inline uint64_t get_fp64_constant_imm(uint64_t index)
{
  assert(index < FP_CONST_MAX);
  return fpC_dfi[index];
}

static const uint32_t fpC_sfi[FP_CONST_MAX] = {
    0x3f800000,         // FP_CONST_ONE               1 Taylor series
    0x3f317218,         // FP_CONST_LN2        0.693147 Taylor series ln(2)
    0x3e75fdf0,         // FP_CONST_EXP2_C2    0.240227 Taylor series ln(2)^2/2!
    0x3d635847,         // FP_CONST_EXP2_C3   0.0555041 Taylor series ln(2)^3/3!
    0x3c1d955b,         // FP_CONST_EXP2_C4  0.00961813 Taylor series ln(2)^4/4!
    0x3aaec3ff,         // FP_CONST_EXP2_C5  0.00133336 Taylor series ln(2)^5/5!
    0x39218489,         // FP_CONST_EXP2_C6 0.000154035 Taylor series ln(2)^6/6!
    0x377fe5fe,         // FP_CONST_EXP2_C7 1.52527e-05 Taylor series ln(2)^7/7!
    0x35b16011,         // FP_CONST_EXP2_C8 1.32155e-06 Taylor series ln(2)^8/8!
    0x3fb8aa3b,         // FP_CONST_RLN2         1.4427 Precondition x to calculate (e**x) using (2.0**x) algorithm
    0x40000000,         // FP_CONST_TWO               2 Newton-Raphson to improve the calculated value of 1/x
    0x40400000,         // FP_CONST_THREE             3 Newton-Raphson to improve the calculated value of 1/sqrt(x)
    0x3f000000,         // FP_CONST_HALF            0.5 Term used by Goldschmidt sqrt corrections
    0x40490fdb,         // FP_CONST_PI                  Pi
    0x3fc90fdb,         // FP_CONST_PI_2                Pi/2
    0x3f490fdb,         // FP_CONST_PI_4                Pi/4
    0x3e2aaaab,         // FP_CONST_SIN_C1              1/3!
    0x3c088889,         // FP_CONST_SIN_C2              1/5!
    0x39500d01,         // FP_CONST_SIN_C3              1/7!
    0x3638ef1d,         // FP_CONST_SIN_C4              1/9!
    0x32d7322b,         // FP_CONST_SIN_C5              1/11!
    0x2f309231,         // FP_CONST_SIN_C6              1/13!
    0x3d2aaaab,         // FP_CONST_COS_C2              1/4!
    0x3ab60b61,         // FP_CONST_COS_C3              1/6!
    0x37d00d01,         // FP_CONST_COS_C4              1/8!
    0x3493f27e,         // FP_CONST_COS_C5              1/10!
    0x310f76c7,         // FP_CONST_COS_C6              1/12!
    0x2d49cba5,         // FP_CONST_COS_C7              1/14!
    0x3ea2f983,         // FP_CONST_1_PI                1/Pi
    0x3f860a92,         // FP_CONST_PI_3                Pi/3
    0x3eaaaaab,         // FP_CONST_1_3                 1/3
    0x402df854          // FP_CONST_E                   e
};

static const float* const fpC_sf = (float*)fpC_sfi;

static inline uint32_t get_fp32_constant_imm(uint64_t index)
{
  assert(index < FP_CONST_MAX);
  return fpC_sfi[index];
}

static const uint16_t fpC_bfi[FP_CONST_MAX] = {
    0x3f80,         // FP_CONST_ONE               1 Taylor series
    0x3f31,         // FP_CONST_LN2        0.693147 Taylor series ln(2)
    0x3e76,         // FP_CONST_EXP2_C2    0.240227 Taylor series ln(2)^2/2!
    0x3d63,         // FP_CONST_EXP2_C3   0.0555041 Taylor series ln(2)^3/3!
    0x3c1e,         // FP_CONST_EXP2_C4  0.00961813 Taylor series ln(2)^4/4!
    0x3aaf,         // FP_CONST_EXP2_C5  0.00133336 Taylor series ln(2)^5/5!
    0x3922,         // FP_CONST_EXP2_C6 0.000154035 Taylor series ln(2)^6/6!
    0x3780,         // FP_CONST_EXP2_C7 1.52527e-05 Taylor series ln(2)^7/7!
    0x35b1,         // FP_CONST_EXP2_C8 1.32155e-06 Taylor series ln(2)^8/8!
    0x3fb9,         // FP_CONST_RLN2         1.4427 Precondition x to calculate (e**x) using (2.0**x) algorithm
    0x4000,         // FP_CONST_TWO               2 Newton-Raphson to improve the calculated value of 1/x
    0x4040,         // FP_CONST_THREE             3 Newton-Raphson to improve the calculated value of 1/sqrt(x)
    0x3f00,         // FP_CONST_HALF            0.5 Term used by Goldschmidt sqrt corrections
    0x4049,         // FP_CONST_PI                  Pi
    0x3fc9,         // FP_CONST_PI_2                Pi/2
    0x3f49,         // FP_CONST_PI_4                Pi/4
    0x3e2b,         // FP_CONST_SIN_C1              1/3!
    0x3c09,         // FP_CONST_SIN_C2              1/5!
    0x3950,         // FP_CONST_SIN_C3              1/7!
    0x3639,         // FP_CONST_SIN_C4              1/9!
    0x32d7,         // FP_CONST_SIN_C5              1/11!
    0x2f31,         // FP_CONST_SIN_C6              1/13!
    0x3d2b,         // FP_CONST_COS_C2              1/4!
    0x3ab6,         // FP_CONST_COS_C3              1/6!
    0x37d0,         // FP_CONST_COS_C4              1/8!
    0x3494,         // FP_CONST_COS_C5              1/10!
    0x310f,         // FP_CONST_COS_C6              1/12!
    0x2d4a,         // FP_CONST_COS_C7              1/14!
    0x3ea3,         // FP_CONST_1_PI                1/Pi
    0x3f86,         // FP_CONST_PI_3                Pi/3
    0x3eab,         // FP_CONST_1_3                 1/3
    0x402e          // FP_CONST_E                   e
};

static const float* const fpC_bf = (float*)fpC_bfi;

static inline uint16_t get_fp16_constant_imm(uint64_t index)
{
  assert(index < FP_CONST_MAX);
  return fpC_bfi[index];
}

#endif /* TARGET_TACHYUM_FPCONSTANTS_H */
