// user_custs_config.h -- the custom-profile function table, declared.
// The SDK includes this header by name from app.c, app_customs.c and
// app_default_handlers.c whenever BLE_CUSTOM_SERVER is on; they consume the
// cust_prf_funcs[] symbol (db-create walk at app.c:229, enable at app.c:310,
// lookup in app_customs.c custs_get_func_callbacks). The definition lives in
// user_custs1_def.c.
#ifndef _USER_CUSTS_CONFIG_H_
#define _USER_CUSTS_CONFIG_H_

#include "app_prf_types.h"

extern const struct cust_prf_func_callbacks cust_prf_funcs[];

#endif
