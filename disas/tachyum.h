
/*----------------------------------------------*/
/*      print one TACHYUM operand               */
/*----------------------------------------------*/
static inline ADDR
print_reg_operand(char **buf, OPC_64_t xopc, Operand_Reg_Type ot, Operand_Reg_Size sz)
{
    uint8_t val = 0; // XXX - Why is init needed since switch covers all cases?

    switch (ot) {
    case T_OP_RA: val = get_F_REG_A(xopc.xopc); break;
    case T_OP_RB: val = get_F_REG_B(xopc.xopc); break;
    case T_OP_RD: val = get_F_REG_D(xopc.xopc); break;
    case T_OP_RP: val = get_F_REG_P(xopc.xopc); break;
    case T_OP_RH: val = get_F_REG_H(xopc.xopc); break;
    case T_OP_RX: val = get_F_REG_X(xopc.xopc); break;
    case T_OP_RY: val = get_F_REG_Y(xopc.xopc); break;
    }

    switch (sz) {
    case Wn:  *buf += sprintf(*buf, "w%u",  val);	break;
    case Sn:  *buf += sprintf(*buf, "s%u",  val);	break;
    case Zn:  *buf += sprintf(*buf, "z%u",  val);	break;
    case Bn:  *buf += sprintf(*buf, "b%u",  val);	break;
    case Hn:  *buf += sprintf(*buf, "h%u",  val);	break;
    case Nn:  *buf += sprintf(*buf, "n%u",  val);	break;
    case Ln:  *buf += sprintf(*buf, "l%u",  val);	break;
    case Xn:  *buf += sprintf(*buf, "x%u",  val);	break;
    case THn: *buf += sprintf(*buf, "th%u", val);	break;
    case OFn: *buf += sprintf(*buf, "of%u", val);	break;
    case OGn: *buf += sprintf(*buf, "og%u", val);	break;
    case Fn:  *buf += sprintf(*buf, "f%u",  val);	break;
    case Dn:  *buf += sprintf(*buf, "d%u",  val);	break;
    case Qn:  *buf += sprintf(*buf, "q%u",  val);	break;
    case BBn: *buf += sprintf(*buf, "bb%u", val);	break;
    case BDn: *buf += sprintf(*buf, "bd%u", val);	break;
    case BQn: *buf += sprintf(*buf, "bq%u", val);	break;
    case BFn: *buf += sprintf(*buf, "bf%u", val);	break;
    case Vn:  *buf += sprintf(*buf, "v%u",  val);	break;
    case Pn:  *buf += sprintf(*buf, "%c%u", val & 8 ? 'm' : 'p', val & 7); break;
    case Sp: {
	    // XXX - Maybe put "unknown" string in spr_names[CSR_ERROR]?
	    uint8_t spr = spr_tab[get_F_REG_B(xopc.xopc)][val];

	    if (spr != CSR_ERROR)
		*buf += sprintf(*buf, "%s", spr_names[spr]);
	    else
		*buf += sprintf(*buf, "%s", "unknown");
	    break;
    }
    case Rn:
	    if (val == TACHYUM_SP_REG)
		*buf += sprintf(*buf, "sp");
	    else if (val == TACHYUM_TP_REG)
		*buf += sprintf(*buf, "tp");
	    else if (val == TACHYUM_RA_REG)
		*buf += sprintf(*buf, "ra");
	    else
		*buf += sprintf(*buf, "r%u", val);
	    break;
    default: *buf += sprintf(*buf, "?%u", val); break;
    }
    return (ADDR)-1;
}

static inline ADDR
print_imm_operand(char **buf, OPC_64_t xopc, Operand_Imm_Type ot, ADDR pc)
{
    U64 val;
    I64 sval;

    bool ximm_pref = xopc.ximm_word != 0;

    switch (ot) {
    // XXX - move other code which checks for IMPLICIT_SCAL here?
    case T_OP_IMPLICIT_SCAL:
    case T_OP_IMPLICIT_SCALE1:
    case T_OP_IMPLICIT_PC:
    case T_OP_IMPLICIT_RA_DEF:
    case T_OP_IMPLICIT_RA_USE:
    case T_OP_UIMM23:
	break;

    // XXX - Is SCAL case ever reached?
    case T_OP_SCAL:
        val = __get_OP_SCAL(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%lu", val);
        break;

    case T_OP_UIMM2:
        val = __get_OP_UIMM2(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%lu", val);
        break;

    case T_OP_UIMM2b:
        val = __get_OP_UIMM2b(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%lu", val);
        break;

    case T_OP_UIMM3:
        val = __get_OP_UIMM3(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%lu", val);
        break;

    case T_OP_UIMM4:
        val = __get_OP_UIMM4(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%lu", val);
        break;

    case T_OP_SH_4:
        val = __get_OP_SH_4(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%lu", val);
        break;

    case T_OP_SH_8:
        val = __get_OP_SH_8(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%lu", val);
        break;

    case T_OP_CBR_UIMM6:
        val = __get_OP_CBR_UIMM6(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%lu", val);
        break;

    case T_OP_HI_UIMM6:
        val = __get_OP_HI_UIMM6(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%lu", val);
        break;

    case T_OP_UIMM4p:
        val = __get_OP_UIMM4p(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%lu", val);
        break;

    case T_OP_SIMM5d:
        sval = __get_OP_SIMM5d(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%ld", sval);
        break;

    case T_OP_SIMM5a:
        sval = __get_OP_SIMM5a(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%ld", sval);
        break;

    case T_OP_UIMM5a:
        val = __get_OP_UIMM5a(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "c%lu", val);
        break;

    case T_OP_UIMM5b:
        val = __get_OP_UIMM5b(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%lu", val);
        break;

    case T_OP_UIMM5x:
        val = __get_OP_UIMM5x(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "c%lu", val);
        break;

    case T_OP_UIMM6:
        val = __get_OP_UIMM6(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%lu", val);
        break;

    case T_OP_UIMM6b:
        val = __get_OP_UIMM6b(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%lu", val);
        break;

    case T_OP_UIMM16:
        val = __get_OP_UIMM16(xopc.xopc, ximm_pref);
	if (ximm_pref)
	    *buf += sprintf(*buf, "`");
        *buf += sprintf(*buf, "%#lx", val);
        break;

    case T_OP_SHL_8:
    case T_OP_SHL_4:
	val = get_OP_SHL_8(xopc.xopc, ximm_pref);
	*buf += sprintf(*buf, "%lu", val);
	break;

    case T_OP_VFILL:
	sval = __get_OP_VFILL(xopc.xopc, ximm_pref);
	if (ximm_pref)
	    *buf += sprintf(*buf, "`");
	*buf += sprintf(*buf, "%ld", sval);
	break;

    case T_OP_CBR_SIMM:
	sval = __get_OP_CBR_SIMM(xopc.xopc, ximm_pref);
	if (ximm_pref)
	    *buf += sprintf(*buf, "`");
	*buf += sprintf(*buf, "%ld", sval);
	break;

    case T_OP_CBR_SIMM2_1:
        sval = __get_OP_CBR_SIMM2_1(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%ld", sval);
        break;

    case T_OP_CBR_SIMM2_1x:
        sval = __get_OP_CBR_SIMM2_1x(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%ld", sval);
        break;

    case T_OP_CBR_SIMM2_2:
	val = __get_OP_CBR_SIMM2_2(xopc.xopc, true);
	*buf += sprintf(*buf, "`%ld", val);
	break;

    case T_OP_CBR_SIMM2_2x:
	val = __get_OP_CBR_SIMM2_2x(xopc.xopc, true);
	*buf += sprintf(*buf, "`%ld", val);
	break;

    case T_OP_CBR_UIMM:
	val = __get_OP_CBR_UIMM(xopc.xopc, ximm_pref);
	if (ximm_pref)
	    *buf += sprintf(*buf, "`");
	*buf += sprintf(*buf, "%lu", val);
	break;

    case T_OP_CBR_UIMM2_1:
        val = __get_OP_CBR_UIMM2_1(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%lu", val);
        break;

    case T_OP_CBR_UIMM2_2:
	val = __get_OP_CBR_UIMM2_2(xopc.xopc, true);
	*buf += sprintf(*buf, "`%lu", val);
	break;

    case T_OP_CBR_UIMM2_2x:
	val = __get_OP_CBR_UIMM2_2x(xopc.xopc, true);
	*buf += sprintf(*buf, "`%lu", val);
	break;

    case T_OP_SIMM5:
        sval = __get_OP_SIMM5(xopc.xopc, ximm_pref);
        if (ximm_pref)
            *buf += sprintf(*buf, "`");
        *buf += sprintf(*buf, "%ld", sval);
        break;

    case T_OP_SIMM8:
        sval = __get_OP_SIMM8(xopc.xopc, ximm_pref);
        if (ximm_pref)
            *buf += sprintf(*buf, "`");
        *buf += sprintf(*buf, "%ld", sval);
        break;

    case T_OP_SIMM8c:
        sval = __get_OP_SIMM8c(xopc.xopc, ximm_pref);
        if (ximm_pref)
            *buf += sprintf(*buf, "`");
        *buf += sprintf(*buf, "%ld", sval);
        break;

    case T_OP_SIMM10:
        sval = __get_OP_SIMM10(xopc.xopc, ximm_pref);
        if (ximm_pref)
            *buf += sprintf(*buf, "`");
        *buf += sprintf(*buf, "%ld", sval);
        break;

    case T_OP_ALU_UIMM8:
        val = __get_OP_ALU_UIMM8(xopc.xopc, ximm_pref);
        if (ximm_pref)
            *buf += sprintf(*buf, "`");
        *buf += sprintf(*buf, "%lu", val);
        break;

    case T_OP_VPU_UIMM8:
        val = __get_OP_VPU_UIMM8(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%lu", val);
        break;

    case T_OP_VPU_UIMM12:
        val = __get_OP_VPU_UIMM12(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%lu", val);
        break;

    case T_OP_VPU_UIMM24:
        val = __get_OP_VPU_UIMM24(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%lu", val);
        break;

    case T_OP_VPU_SIMM28:
        val = __get_OP_VPU_SIMM28(xopc.xopc, ximm_pref);
        if (ximm_pref)
            *buf += sprintf(*buf, "`");
        *buf += sprintf(*buf, "%ld", val);
        break;

    case T_OP_ALU_UIMM:
        val = __get_OP_ALU_UIMM(xopc.xopc, ximm_pref);
        if (ximm_pref)
            *buf += sprintf(*buf, "`");
        *buf += sprintf(*buf, "%lu", val);
        break;

    case T_OP_ALU_UIMM2_2:
        sval = __get_OP_ALU_UIMM2_2(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%lu", sval);
        break;

    case T_OP_ALU_SIMM:
        sval = __get_OP_ALU_SIMM(xopc.xopc, ximm_pref);
        if (ximm_pref)
            *buf += sprintf(*buf, "`");
        *buf += sprintf(*buf, "%ld", sval);
        break;

    case T_OP_ALU_SIMM2_1:
        sval = __get_OP_ALU_SIMM2_1(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%ld", sval);
        break;

    case T_OP_ALU_SIMM2_2:
        sval = __get_OP_ALU_SIMM2_2(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%ld", sval);
        break;

    case T_OP_SIMM13x:
        sval = __get_OP_SIMM13x(xopc.xopc, ximm_pref);
        if (ximm_pref)
            *buf += sprintf(*buf, "`");
        *buf += sprintf(*buf, "%ld", sval);
        break;

    case T_OP_XSIMM3:
        val = __get_OP_XSIMM3(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%ld", val);
        break;

    case T_OP_XUIMM4:
        val = __get_OP_XUIMM4(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%lu", val);
        break;

    case T_OP_XUIMM5:
        val = __get_OP_XUIMM5(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%lu", val);
        break;

    case T_OP_XUIMM6:
        val = __get_OP_XUIMM6(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%lu", val);
        break;

    case T_OP_XUIMM8:
        val = __get_OP_XUIMM8(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%lu", val);
        break;

    case T_OP_XUIMM23:
        val = __get_OP_XUIMM23(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%lu", val);
        break;

    case T_OP_XSIMM18:
        sval = __get_OP_XSIMM18(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%ld", sval);
        break;

    case T_OP_XSIMM23:
        sval = __get_OP_XSIMM23(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%ld", sval);
        break;

    case T_OP_MEMOFS1: {
        sval = __get_OP_MEMOFS1(xopc.xopc, ximm_pref);
        if (ximm_pref || sval) {
            bool sign = sval < 0;
            sval = sign ? -sval : sval;
            *buf += sprintf(*buf, "%c%s%ld", sign ? '-' : '+', ximm_pref ? "`" : "" , sval);
        }
        break;
    }

    case T_OP_CMEMOFS1: {
        val = __get_OP_CMEMOFS1(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "`%ld", val);
        break;
    }

    case T_OP_VMEMOFS1: {
        sval = __get_OP_VMEMOFS1(xopc.xopc, ximm_pref);
        if (ximm_pref || sval) {
            bool sign = sval < 0;
            sval = sign ? -sval : sval;
            *buf += sprintf(*buf, "%c%s%ld", sign ? '-' : '+', ximm_pref ? "`" : "" , sval);
        }
        break;
    }

    case T_OP_MEMOFS2: {
        sval = __get_OP_MEMOFS2(xopc.xopc, ximm_pref);
        if (ximm_pref || sval) {
            bool sign = sval < 0;
            sval = sign ? -sval : sval;
            *buf += sprintf(*buf, "%c%s%ld", sign ? '-' : '+', ximm_pref ? "`" : "" , sval);
        }
        break;
    }

    case T_OP_CMEMOFS2: {
        val = __get_OP_CMEMOFS2(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "`%ld", val);
        break;
    }

    case T_OP_VMEMOFS2: {
        sval = __get_OP_VMEMOFS2(xopc.xopc, ximm_pref);
        if (ximm_pref || sval) {
            bool sign = sval < 0;
            sval = sign ? -sval : sval;
            *buf += sprintf(*buf, "%c%s%ld", sign ? '-' : '+', ximm_pref ? "`" : "" , sval);
        }
        break;
    }

    case T_OP_MEMOFS4: {
        sval = __get_OP_MEMOFS4(xopc.xopc, ximm_pref);
        if (ximm_pref || sval) {
            bool sign = sval < 0;
            sval = sign ? -sval : sval;
            *buf += sprintf(*buf, "%c%s%ld", sign ? '-' : '+', ximm_pref ? "`" : "" , sval);
        }
        break;
    }

    case T_OP_CMEMOFS4:
	val = __get_OP_CMEMOFS4(xopc.xopc, true);
	*buf += sprintf(*buf, "`%ld", val);
	break;

    case T_OP_VMEMOFS4: {
        sval = __get_OP_VMEMOFS4(xopc.xopc, ximm_pref);
        if (ximm_pref || sval) {
            bool sign = sval < 0;
            sval = sign ? -sval : sval;
            *buf += sprintf(*buf, "%c%s%ld", sign ? '-' : '+', ximm_pref ? "`" : "" , sval);
        }
        break;
    }

    case T_OP_MEMOFS8: {
        sval = __get_OP_MEMOFS8(xopc.xopc, ximm_pref);
        if (ximm_pref || sval) {
            bool sign = sval < 0;
            sval = sign ? -sval : sval;
            *buf += sprintf(*buf, "%c%s%ld", sign ? '-' : '+', ximm_pref ? "`" : "" , sval);
        }
        break;
    }

    case T_OP_CMEMOFS8:
	val = __get_OP_CMEMOFS8(xopc.xopc, true);
	*buf += sprintf(*buf, "`%ld", val);
	break;

    case T_OP_VMEMOFS8: {
        sval = __get_OP_VMEMOFS8(xopc.xopc, ximm_pref);
        if (ximm_pref || sval) {
            bool sign = sval < 0;
            sval = sign ? -sval : sval;
            *buf += sprintf(*buf, "%c%s%ld", sign ? '-' : '+', ximm_pref ? "`" : "" , sval);
        }
        break;
    }

    case T_OP_VOFS:
        sval = __get_OP_VOFS(xopc.xopc, ximm_pref);
        if (ximm_pref || sval) {
            bool sign = sval < 0;
            sval = sign ? -sval : sval;
            *buf += sprintf(*buf, "%c%s%ld", sign ? '-' : '+', ximm_pref ? "`" : "" , sval);
        }
        break;

    case T_OP_VMEMOFS16:
        sval = __get_OP_VMEMOFS16(xopc.xopc, ximm_pref);
        if (ximm_pref || sval) {
            bool sign = sval < 0;
            sval = sign ? -sval : sval;
            *buf += sprintf(*buf, "%c%s%ld", sign ? '-' : '+', ximm_pref ? "`" : "" , sval);
        }
        break;

    case T_OP_VMEMOFS32:
        sval = __get_OP_VMEMOFS32(xopc.xopc, ximm_pref);
        if (ximm_pref || sval) {
            bool sign = sval < 0;
            sval = sign ? -sval : sval;
            *buf += sprintf(*buf, "%c%s%ld", sign ? '-' : '+', ximm_pref ? "`" : "" , sval);
        }
        break;

    case T_OP_VMEMOFS64:
        sval = __get_OP_VMEMOFS64(xopc.xopc, ximm_pref);
        if (ximm_pref || sval) {
            bool sign = sval < 0;
            sval = sign ? -sval : sval;
            *buf += sprintf(*buf, "%c%s%ld", sign ? '-' : '+', ximm_pref ? "`" : "" , sval);
        }
        break;

    case T_OP_VMEMOFS128:
        sval = __get_OP_VMEMOFS128(xopc.xopc, ximm_pref);
        if (ximm_pref || sval) {
            bool sign = sval < 0;
            sval = sign ? -sval : sval;
            *buf += sprintf(*buf, "%c%s%ld", sign ? '-' : '+', ximm_pref ? "`" : "" , sval);
        }
        break;

    case T_OP_ATOFS:
        sval = __get_OP_ATOFS(xopc.xopc, ximm_pref);
        if (ximm_pref) {
          //if (sval) {
              bool sign = sval < 0;
              sval = sign ? -sval : sval;
              *buf += sprintf(*buf, "%c`%ld", sign ? '-' : '+', sval);
          //}
        }
        break;

    case T_OP_SIMM18:
        if (ximm_pref)
            *buf += sprintf(*buf, "`");
        val = __get_OP_SIMM18(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%ld", val);
        break;

    case T_OP_SIMM18x:
        if (ximm_pref)
            *buf += sprintf(*buf, "`");
        sval = __get_OP_SIMM18x(xopc.xopc, ximm_pref);
        *buf += sprintf(*buf, "%ld", sval);
        break;

    case T_OP_RELOFS1:
        if (ximm_pref)
            *buf += sprintf(*buf, "`");
	sval = __get_OP_RELOFS1(xopc.xopc, ximm_pref);
	if (sval >= 0)
	    *buf += sprintf(*buf, "%#lx", sval);
	else
	    *buf += sprintf(*buf, "-%#lx", -sval);
	return (pc & ~7) + sval;

    case T_OP_RELOFS2:
        if (ximm_pref)
            *buf += sprintf(*buf, "`");
	sval = __get_OP_RELOFS2(xopc.xopc, ximm_pref);
	if (sval >= 0)
	    *buf += sprintf(*buf, "%#lx", sval);
	else
	    *buf += sprintf(*buf, "-%#lx", -sval);
	return (pc & ~7) + sval;

    case T_OP_RELOFS4:
        if (ximm_pref)
            *buf += sprintf(*buf, "`");
	sval = __get_OP_RELOFS4(xopc.xopc, ximm_pref);
	if (sval >= 0)
	    *buf += sprintf(*buf, "%#lx", sval);
	else
	    *buf += sprintf(*buf, "-%#lx", -sval);
	return (pc & ~7) + sval;

    case T_OP_RELOFS8:
        if (ximm_pref)
            *buf += sprintf(*buf, "`");
	sval = __get_OP_RELOFS8(xopc.xopc, ximm_pref);
	if (sval >= 0)
	    *buf += sprintf(*buf, "%#lx", sval);
	else
	    *buf += sprintf(*buf, "-%#lx", -sval);
	return (pc & ~7) + sval;

    case T_OP_RELOFS16:
        if (ximm_pref)
            *buf += sprintf(*buf, "`");
	sval = __get_OP_RELOFS16(xopc.xopc, ximm_pref);
	if (sval >= 0)
	    *buf += sprintf(*buf, "%#lx", sval);
	else
	    *buf += sprintf(*buf, "-%#lx", -sval);
	return (pc & ~7) + sval;

    case T_OP_SIMM31:
	val = __get_OP_SIMM31(xopc.xopc, true);
	*buf += sprintf(*buf, "`%ld", val);
	break;

    case T_OP_SIMM31x:
	val = __get_OP_SIMM31x(xopc.xopc, true);
	*buf += sprintf(*buf, "`%ld", val);
	break;

    case T_OP_PCREL1_OFS:
#ifdef PSEUDO_RELATIVE_PC_RELATIVE
	val = get_pcrel1_target(pc, xopc, ximm_pref);
	if (val < pc)
	    *buf += sprintf(*buf, "-%#lx", pc - val);
	else
	    *buf += sprintf(*buf, "%#lx", val - pc);
	return val;
#else
        if (ximm_pref)
            *buf += sprintf(*buf, "`");
	sval = __get_OP_RELOFS1(xopc.xopc, ximm_pref);
	if (sval < 0)
	    *buf += sprintf(*buf, "-%#lx", -sval);
	else
	    *buf += sprintf(*buf, "%#lx", sval);
	return (pc & ~7) + sval;
#endif

    case T_OP_PCREL2_OFS:
#ifdef PSEUDO_RELATIVE_PC_RELATIVE
	val = get_pcrel2_target(pc, xopc, ximm_pref);
	if (val < pc)
	    *buf += sprintf(*buf, "-%#lx", pc - val);
	else
	    *buf += sprintf(*buf, "%#lx", val - pc);
	return val;
#else
        if (ximm_pref)
            *buf += sprintf(*buf, "`");
	sval = __get_OP_RELOFS2(xopc.xopc, ximm_pref);
	if (sval < 0)
	    *buf += sprintf(*buf, "-%#lx", -sval);
	else
	    *buf += sprintf(*buf, "%#lx", sval);
	return (pc & ~7) + sval;
#endif

    case T_OP_PCREL4_OFS:
#ifdef PSEUDO_RELATIVE_PC_RELATIVE
	val = get_pcrel4_target(pc, xopc, ximm_pref);
	if (val < pc)
	    *buf += sprintf(*buf, "-%#lx", pc - val);
	else
	    *buf += sprintf(*buf, "%#lx", val - pc);
	return val;
#else
        if (ximm_pref)
            *buf += sprintf(*buf, "`");
	sval = __get_OP_RELOFS4(xopc.xopc, ximm_pref);
	if (sval < 0)
	    *buf += sprintf(*buf, "-%#lx", -sval);
	else
	    *buf += sprintf(*buf, "%#lx", sval);
	return (pc & ~7) + sval;
#endif

    case T_OP_PCREL8_OFS:
#ifdef PSEUDO_RELATIVE_PC_RELATIVE
	val = get_pcrel8_target(pc, xopc, ximm_pref);
	if (val < pc)
	    *buf += sprintf(*buf, "-%#lx", pc - val);
	else
	    *buf += sprintf(*buf, "%#lx", val - pc);
	return val;
#else
        if (ximm_pref)
            *buf += sprintf(*buf, "`");
	sval = __get_OP_RELOFS8(xopc.xopc, ximm_pref);
	if (sval < 0)
	    *buf += sprintf(*buf, "-%#lx", -sval);
	else
	    *buf += sprintf(*buf, "%#lx", sval);
	return (pc & ~7) + sval;
#endif

    case T_OP_CBR_OFS:
	val = get_cbr_target(pc, xopc, ximm_pref);
	if (ximm_pref)
	    *buf += sprintf(*buf, "`");
	*buf += sprintf(*buf, "%#lx", val);
	return val;

    case T_OP_JSR_OFS:
	val = get_jsr_target(pc, (OPC_32_t)xopc.opc);
	*buf += sprintf(*buf, "%#lx", val);
	return val;

    case T_OP_JMP_OFS:
	val = get_jmp_target(pc, (OPC_32_t)xopc.opc);
	*buf += sprintf(*buf, "%#lx", val);
	return val;

    case T_OP_LAST:
    // XXX - should these be operands?
    case T_OP_PCREL1_ABS:
    case T_OP_PCREL2_ABS:
    case T_OP_PCREL4_ABS:
    case T_OP_PCREL8_ABS:
    case T_OP_PCREL_REL:
    case T_OP_CBR_ABS:
    case T_OP_CBR_REL:
    case T_OP_JMP_ABS:
    case T_OP_JMP_REL:
    case T_OP_JSR_ABS:
    case T_OP_JSR_REL:
	assert(0);
    }
    return (ADDR)-1;
}

#define OP_IS_REG(i)   TACHYUM_IS_OP_REG(i, insn->proto)
#define OP_REG_TYPE(i) TACHYUM_GET_OP_REG_TYPE(i, insn->proto)
#define OP_REG_SIZE(i) TACHYUM_GET_OP_REG_SIZE(i, insn->proto)
#define OP_IMM_TYPE(i) TACHYUM_GET_OP_IMM_TYPE(i, insn->proto)

#define OP_IS_RA(i)        (OP_IS_REG(i) && OP_REG_TYPE(i) == T_OP_RA)
#define OP_IS_RB(i)        (OP_IS_REG(i) && OP_REG_TYPE(i) == T_OP_RB)

#define OP_IS_RELOFS(i)     (!OP_IS_REG(i) && \
            (OP_IMM_TYPE(i) == T_OP_IMPLICIT_PC || \
             OP_IMM_TYPE(i) == T_OP_PCREL1_OFS  || \
             OP_IMM_TYPE(i) == T_OP_PCREL2_OFS  || \
             OP_IMM_TYPE(i) == T_OP_PCREL4_OFS  || \
             OP_IMM_TYPE(i) == T_OP_PCREL8_OFS  || \
             OP_IMM_TYPE(i) == T_OP_RELOFS1     || \
             OP_IMM_TYPE(i) == T_OP_RELOFS2     || \
             OP_IMM_TYPE(i) == T_OP_RELOFS4     || \
             OP_IMM_TYPE(i) == T_OP_RELOFS8))
#define OP_IS_MEMOFS(i)     (!OP_IS_REG(i) && \
            (OP_IMM_TYPE(i) == T_OP_MEMOFS1  || \
             OP_IMM_TYPE(i) == T_OP_CMEMOFS1 || \
             OP_IMM_TYPE(i) == T_OP_VMEMOFS1 || \
             OP_IMM_TYPE(i) == T_OP_MEMOFS2  || \
             OP_IMM_TYPE(i) == T_OP_CMEMOFS2 || \
             OP_IMM_TYPE(i) == T_OP_VMEMOFS2 || \
             OP_IMM_TYPE(i) == T_OP_MEMOFS4  || \
             OP_IMM_TYPE(i) == T_OP_VMEMOFS4 || \
             OP_IMM_TYPE(i) == T_OP_MEMOFS8  || \
             OP_IMM_TYPE(i) == T_OP_VMEMOFS8))
#define OP_IS_BASEOFS(i)     (!OP_IS_REG(i) && \
            (OP_IMM_TYPE(i) == T_OP_MEMOFS1  || \
             OP_IMM_TYPE(i) == T_OP_MEMOFS2  || \
             OP_IMM_TYPE(i) == T_OP_MEMOFS4  || \
             OP_IMM_TYPE(i) == T_OP_VMEMOFS1 || \
             OP_IMM_TYPE(i) == T_OP_VMEMOFS2 || \
             OP_IMM_TYPE(i) == T_OP_VMEMOFS4 || \
             OP_IMM_TYPE(i) == T_OP_ATOFS))
#define OP_IS_SCAL(i)          (!OP_IS_REG(i) && OP_IMM_TYPE(i) == T_OP_SCAL)
#define OP_IS_IMPLICIT_SCAL(i) (!OP_IS_REG(i) && OP_IMM_TYPE(i) == T_OP_IMPLICIT_SCAL)
#define OP_IS_IMPLICIT_SCALE1(i) (!OP_IS_REG(i) && OP_IMM_TYPE(i) == T_OP_IMPLICIT_SCALE1)
#define OP_IS_BASE(i)     (OP_IS_RA(i))

#if TARGET_ISA_HAS_MEMJUMPS
static inline void
print_address_specifier_jump(char **buf, OPC_64_t xopc, const TACHYUM_itab *insn, int scale, unsigned *i)
{
    *buf += sprintf(*buf, "\t[");
    for (; *i < insn->num_ops; (*i)++)
	if (OP_IS_REG(*i))
	    print_reg_operand(buf, xopc, OP_REG_TYPE(*i), OP_REG_SIZE(*i));
	else if (OP_IMM_TYPE(*i) == T_OP_IMPLICIT_SCAL)
	    *buf += sprintf(*buf, "*%d", scale);
	else if (OP_IS_SCAL(*i)) {
	    U8 sc = get_F_IMM2(xopc.xopc);
	    if (sc)
	        *buf += sprintf(*buf, "*%d+", 1 << sc);
	    else
	        *buf += sprintf(*buf, "+");
	} else
	    print_imm_operand(buf, xopc, OP_IMM_TYPE(*i), 0);
    *buf += sprintf(*buf, "]");
}
#endif

static inline ADDR
print_address_specifier(char **buf, OPC_64_t xopc, const TACHYUM_itab *insn, ADDR pc, unsigned *i)
{
    *buf += sprintf(*buf, "[");

    if (OP_IS_RELOFS(*i)) { // pc-relative ld/st
	if (OP_IMM_TYPE(*i) == T_OP_IMPLICIT_PC) {
	    *buf += sprintf(*buf, "pc");
	    (*i)++;
	    if (OP_IS_REG(*i)) {
		*buf += sprintf(*buf, "+");
		print_reg_operand(buf, xopc, OP_REG_TYPE(*i), OP_REG_SIZE(*i));
		*buf += sprintf(*buf, "]");
		return (ADDR)-1;
	    }
	}
	ADDR vma = print_imm_operand(buf, xopc, OP_IMM_TYPE(*i), pc);
	*buf += sprintf(*buf, "]");
	return vma;
    }

    assert(OP_IS_RA(*i) || OP_IS_RB(*i));
    print_reg_operand(buf, xopc, OP_REG_TYPE(*i), OP_REG_SIZE(*i));
    (*i)++;

    if (OP_IS_SCAL(*i)) {
	(*i)++;
	U8 scale = get_F_IMM2(xopc.xopc);
	if (scale)
	    *buf += sprintf(*buf, "*%d", 1 << scale);
    } else if (OP_IS_IMPLICIT_SCAL(*i)) {
	char mem_size;

	// XXX - come up with a better way to handle size 16
	if (insn->iname[0] == 'f')
	    if (insn->iname[1] == 'l' && insn->iname[3] == '_')
		switch (insn->iname[4]) {
		case 'o': mem_size = '1'; break;
		case 'b': mem_size = '2'; break;
		case 'f': mem_size = '4'; break;
		case 'd': mem_size = '8'; break;
		default: assert(0);
		}
	    else if (insn->iname[1] == 's' && insn->iname[3] == '_')
		switch (insn->iname[4] == 'x' ? insn->iname[7] : insn->iname[8]) {
		case 'o': mem_size = '1'; break;
		case 'b': mem_size = '2'; break;
		case 'f': mem_size = '4'; break;
		case 'd': mem_size = '8'; break;
		default: assert(0);
		}
	    else
		mem_size = insn->iname[3] == '1' ? '6' : insn->iname[3];
	else if (insn->iname[2] == 's' || insn->iname[2] == 'i')
	    switch (insn->iname[3]) {
	    case 'b': mem_size = '1'; break;
	    case 'h': mem_size = '2'; break;
	    case 'w': mem_size = '4'; break;
	    case 'l': mem_size = '8'; break;
	    default: assert(0);
	    }
	else
	    mem_size = insn->iname[2];
	assert(mem_size == '1' || mem_size == '2' || mem_size == '4' || mem_size == '8' || mem_size == '6');
	if (mem_size == '6')
	    *buf += sprintf(*buf, "*16");
	else
	    *buf += sprintf(*buf, "*%c", mem_size);
	(*i)++;
	assert(OP_IS_MEMOFS(*i));
    } else if (OP_IS_IMPLICIT_SCALE1(*i))
	(*i)++;
    if (OP_IS_REG(*i)) {
	*buf += sprintf(*buf, OP_IS_REG(*i-1) ? ", " : "+");
	print_reg_operand(buf, xopc, OP_REG_TYPE(*i), OP_REG_SIZE(*i));
    } else {
	if (OP_IMM_TYPE(*i) == T_OP_CMEMOFS1 ||
	    OP_IMM_TYPE(*i) == T_OP_CMEMOFS2 ||
	    OP_IMM_TYPE(*i) == T_OP_CMEMOFS4 ||
	    OP_IMM_TYPE(*i) == T_OP_CMEMOFS8)
	    *buf += sprintf(*buf, "+");
	else if (OP_IMM_TYPE(*i) == T_OP_UIMM5a)
	    *buf += sprintf(*buf, ", ");
	print_imm_operand(buf, xopc, OP_IMM_TYPE(*i), 0);
    }
    *buf += sprintf(*buf, "]");
    return (ADDR)-1;
}

/* Returns the operand # for the address operand if there is one
   and TACHYUM_MAX_OPS if not
 */
static unsigned get_address_operand(const TACHYUM_itab *insn)
{
    switch (insn->unit) {
    case UNIT_LD:
    case UNIT_ST:
    case UNIT_ATOMIC:
    case UNIT_ATOMIC_STORE:
	for (unsigned i = 0; i < insn->num_ops; i++)
	    if (OP_IS_RELOFS(i) || OP_IS_RA(i) || OP_IS_RB(i))
		return i;
	// XXX - assert?
	break;
    default:
	for (unsigned i = 0; i < insn->num_ops; i++) {
	    if (OP_IS_BASEOFS(i) && OP_IS_BASE(i-1))
		return i-1;
#if 0
	    if (OP_IS_BASEOFS(i) && OP_IS_IMPLICIT_SCAL(i-1) && OP_IS_RA(i-2))
		return i-2;
#endif
	}
	break;
    }
    return TACHYUM_MAX_OPS;
}

static ADDR
disas_insn(ADDR pc, OPC_64_t xopc, char *buf)
{
    const TACHYUM_itab *insn = find_insn(xopc.ximm_opc, xopc.opc);
    ADDR vma = (ADDR)-1;

    if (insn) {
	buf += sprintf(buf, "%s", insn->gname ? : insn->iname);

	if (insn->unit == UNIT_PREFIX) {
	    return 0;
	}

	unsigned address_operand = get_address_operand(insn);

	for (unsigned i = 0; i < insn->num_ops; i++) {
#if TARGET_ISA_HAS_MEMJUMPS
	    if (insn->op == INSN_JSRM   ||
		insn->op == INSN_JSRXI  ||
		insn->op == INSN_JSRSXI ||
		insn->op == INSN_JSRZXI ||
		insn->op == INSN_JSRLPC ||
		insn->op == INSN_JMPM   ||
		insn->op == INSN_JMPXI  ||
		insn->op == INSN_JMPSXI ||
		insn->op == INSN_JMPZXI ||
		insn->op == INSN_JMPLPC ||
		insn->op == INSN_JSRLR  ||
		insn->op == INSN_JSRLZ  ||
		insn->op == INSN_JSRLS  ||
		insn->op == INSN_JMPLR  ||
		insn->op == INSN_JMPLZ  ||
		insn->op == INSN_JMPLS) {
		print_address_specifier_jump(&buf, xopc, insn, 8, &i);
		continue;
	    }
	    if (insn->op == INSN_JSRW    ||
		insn->op == INSN_JSRWXI  ||
		insn->op == INSN_JSRWSXI ||
		insn->op == INSN_JSRWZXI ||
		insn->op == INSN_JSRWPC  ||
		insn->op == INSN_JMPW    ||
		insn->op == INSN_JMPWXI  ||
		insn->op == INSN_JMPWSXI ||
		insn->op == INSN_JMPWZXI ||
		insn->op == INSN_JMPWPC  ||
		insn->op == INSN_JSRWR   ||
		insn->op == INSN_JSRWZ   ||
		insn->op == INSN_JSRWS   ||
		insn->op == INSN_JMPWR   ||
		insn->op == INSN_JMPWZ   ||
		insn->op == INSN_JMPWS) {
		print_address_specifier_jump(&buf, xopc, insn, 4, &i);
		continue;
	    }
#endif
	    buf += sprintf(buf, i ? ", " : "\t");

	    ADDR ret;
	    if (i == address_operand)
		ret = print_address_specifier(&buf, xopc, insn, pc, &i);
	    else if (OP_IS_REG(i))
		ret = print_reg_operand(&buf, xopc, OP_REG_TYPE(i), OP_REG_SIZE(i));
	    else
		ret = print_imm_operand(&buf, xopc, OP_IMM_TYPE(i), pc);
	    if (ret != (ADDR)-1)
		vma = ret;
	}
	if (insn->unit == UNIT_CBRANCH ||
	    insn->op == INSN_LA ||
	    insn->op == INSN_JMP ||
	    insn->op == INSN_JSR)
	    return vma;
	//return (ADDR)-1;
	return vma;
    } else {
	sprintf(buf, "\t*unknown(%.8x)", xopc.word);
	return 0;
    }
}
