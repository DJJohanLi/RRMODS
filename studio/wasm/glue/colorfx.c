/* Studio's read-only label for the current Color FX bank and button.
 * Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
 */
EXPORT(studio_color_fx_name) const char *studio_color_fx_name(int slot)
{
    if (slot < 0 || slot >= CFX_NSLOT) return "";
    if (g_cfx.n && !g_cfx.paused) {
        int kind = g_cfx.kind[g_cfx.bank][slot];
        if (kind > 0 && kind < CFXK_N) return CFX_KINDNAME[kind];
    }
    return CFX_SLOTNAME[slot];
}
