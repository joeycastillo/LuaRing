/* sr16/explorer/explorer_handler.h */
#ifndef EXPLORER_HANDLER_H
#define EXPLORER_HANDLER_H
#include <stdint.h>

#define EXPLORER_VERSION 0x01u

typedef struct {
    uint8_t (*read8)(uint32_t addr);
    void    (*notify)(const void *buf, uint32_t len);
    uint32_t max_notify;
} explorer_ctx;

/* Handle one control-channel payload. Reproduces the stock echo, then
 * dispatches our 'P'-namespaced sub-commands. Total: never writes memory,
 * never branches on read data, never faults on its own logic. */
void explorer_handle(const explorer_ctx *ctx, const uint8_t *payload, uint32_t len);

#endif
