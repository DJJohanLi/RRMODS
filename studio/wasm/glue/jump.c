/* Stock words of the engine functions pages 3 and 4 use (rr108.h PLJ_CHECKS). */
void sim_stock_jump(void);
void sim_stock_jump(void)
{
    static const uint32_t GET[] = { A_PE_GETPOS, A_PE_ISLOOP, A_PE_ISPLAY, A_PE_ISSLIPON };
    static const struct { uint32_t a, w; } CHECKS[] = PLJ_CHECKS;
    for (unsigned i = 0; i < sizeof GET / sizeof *GET; i++) { POKE(GET[i], PE_GET_W0); POKE(GET[i] + 4, PE_GET_W1); }
    POKE(A_PL_SETPOS, PL_SETPOS_W0); POKE(A_PL_SETPOS + 4, PL_SETPOS_W1);
    POKE(A_PL_BEATPOS, PL_BEATPOS_W0); POKE(A_PL_BEATPOS + 4, PL_BEATPOS_W1);
    POKE(A_PL_QBPM, PL_QBPM_W0); POKE(A_PL_QBPM + 4, PL_QBPM_W1);
    POKE(A_PL_TOTLEN, PL_TOTLEN_W0); POKE(A_PL_TOTLEN + 4, PL_TOTLEN_W1);
    for (unsigned i = 0; i < sizeof CHECKS / sizeof *CHECKS; i++) POKE(CHECKS[i].a, CHECKS[i].w);
}
/* The beat jump page RRMODS has on for a deck: 0 the player's own, 3 or 4. */
EXPORT(studio_jump_page) int studio_jump_page(int d) { return d == 0 || d == 1 ? g_j[d].bank3 : 0; }
