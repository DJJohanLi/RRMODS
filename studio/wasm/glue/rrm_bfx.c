/* Stock Beat FX execute slots: the core's own table names them. */
void sim_stock_bfx(void);
void sim_stock_bfx(void)
{
    for (int i = 0; i < NB; i++) POKE(BFX[i].slot, BFX[i].orig);
}
