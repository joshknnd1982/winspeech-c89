#include <stdint.h>
int h_init(const char *dllpath);
uint32_t call32(uint32_t fn, int n, const uint32_t *args);
uint32_t h_export(const char *name);
void *h_alloc(uint32_t n);
void h_free(void *p);
uint32_t h_size(void *p);
extern uint32_t (*h_callback)(uint32_t *args);
uint32_t h_callback_addr(void);
