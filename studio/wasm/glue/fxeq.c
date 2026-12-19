/* Stock Color FX execute slots: the module's own table names them. */
void sim_stock_fxeq(void);
void sim_stock_fxeq(void)
{
    for (int i = 0; i < NW; i++) POKE(W[i].slot, W[i].orig);
}
