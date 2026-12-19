/* Stock words of the playhead code: the module's own table names them. */
void sim_stock_screen(void);
void sim_stock_screen(void)
{
    for (int i = 0; i < NPH; i++) POKE(PH[i].addr, PH[i].stock);
    for (unsigned i = 0; i < sizeof PH_KEEP / sizeof *PH_KEEP; i++) POKE(PH_KEEP[i][0], PH_KEEP[i][1]);
}
