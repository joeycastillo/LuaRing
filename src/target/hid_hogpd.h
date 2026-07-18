// hid_hogpd.h — the app-glue the SDK doesn't ship for its own hogpd
// profile: DB creation, enable-on-connect, the emit path, ladder feeds.
#ifndef SR08_HID_HOGPD_H
#define SR08_HID_HOGPD_H

#include <stdbool.h>
#include <stdint.h>

void hid_hogpd_create_db(void);              // call from app db-init chain
void hid_hogpd_enable(uint8_t conidx);       // call on connection
void hid_hogpd_disconnected(void);           // ladder -> 0
void hid_hogpd_encrypted(void);              // Task 10: link encrypted -> ladder base 2
// Route HOGPD_* messages from the catch-rest handler; returns true if consumed.
bool hid_hogpd_handle_msg(uint16_t msgid, const void *param);

// 9.6 trapdoor: the ONE adv-start seam. Re-applies the latched HID/console
// identity before every advertising start. Both .default_operation_adv
// and app_wakeup_cb must route through here (never default_advertise_operation).
void hid_hogpd_advertise_operation(void);

#endif
