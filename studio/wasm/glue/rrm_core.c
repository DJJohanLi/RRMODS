/* The library's constructor, called when Studio boots (host.c). */
void sim_core_start(void);
void sim_core_start(void) { rrm_init(); }
