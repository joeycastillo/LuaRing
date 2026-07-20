/*
 * par2860_rom.h — derived "black-box" ABI for the PixArt PAR2860 boot ROM.
 *
 * The 24 KB mask ROM (mapped at 0x00000000) holds the HAL / BLE stack / flash+OTA
 * routines. We do NOT have its contents, but the stock firmware (ring_2.5.5.bin, XIP
 * @0x10000000) calls into it at fixed addresses, so we treat it as a library with a
 * known ABI: entry addresses + signatures INFERRED from the app's call sites (Ghidra).
 *
 * Provenance: reverse-engineered 2026-07-19 from ring_2.5.5.bin. See
 * PAR2860_MCU_REFERENCE.md and PAR2860_SUPERVISOR_SPEC.md. The decompiled
 * functions and the reasoning behind every signature below are in
 * PAR2860_GHIDRA_NOTES.md (with the scripts + captures under research/par2860-ghidra/).
 *
 * CONFIDENCE:  [C] confirmed (resolved pointer + decompiled use)   [I] inferred sig
 *              [?] address only, role unknown.   ALL signatures are UNVERIFIED on
 *              hardware — verify with the supervisor's call_rom/peek before trusting.
 *
 * Addresses INCLUDE the Thumb bit (bit0=1), i.e. call as Thumb code pointers.
 */
#ifndef PAR2860_ROM_H
#define PAR2860_ROM_H
#include <stdint.h>

/* ---- Memory map (confirmed from firmware + PAR2801 family datasheet) ---- */
#define PAR2860_ROM_BASE    0x00000000u   /* 24 KB mask ROM; reset vectors + HAL/BLE  */
#define PAR2860_ROM_SIZE    0x00006000u
#define PAR2860_FLASH_BASE  0x10000000u   /* XIP app; ~512 KB. Vector table @ base    */
#define PAR2860_SRAM_BASE   0x20000000u   /* 32 KB; .data @0x20002000, SP=0x20007D78  */
#define PAR2860_SRAM_SIZE   0x00008000u
/* MMIO: mostly ROM-populated into the SRAM handles below. Direct MMIO seen:
 *   0x40020000 radio/LL timer, 0x40030000/0x50001000/0x50010000 RF-PHY, PPB @0xE000E000 */

/* ---- Generic call helper: cast a ROM address to a typed function pointer ---- */
#define ROM_CALL(addr, ret, ...) ((ret (*)(__VA_ARGS__))(addr))

/* ==== Named ROM entry points (resolved from app function-pointer tables) ==== */
/* Flash / NVM (bounds-checked by the app-side gateway FUN_1001f9ac, NOT here). */
#define ROM_FLASH_READ    0x00005359u  /* [C] (uint32 addr, uint32 len, void* dst); IRQ-mask around it. 30x used */
#define ROM_FLASH_WRITE   0x00005443u  /* [C] (uint32 addr, void* src?);  program/erase. Call with IRQs disabled */

/* BLE stack (used by pairing/bond handler FUN_10002378; exact args INFERRED). */
#define ROM_BLE_FN_B05    0x00000B05u  /* [I] (int)        ble op, small-int arg (state/enable?)          */
#define ROM_BLE_FN_114D   0x0000114Du  /* [I] (int,int)    ble op                                          */
#define ROM_BLE_FN_3EA1   0x00003EA1u  /* [I] ble op (19x used — common; adv/att send candidate)          */
#define ROM_BLE_FN_19D9   0x000019D9u  /* [I] ble op                                                      */
#define ROM_BLE_FN_2219   0x00002219u  /* [I] (void* a, void* b)  ble op                                  */
#define ROM_BLE_FN_4833   0x00004833u  /* [?] ble-adjacent                                                */

/* ==== SRAM "HAL handle" structs (base pointers populated by ROM at boot) ==== */
/* Our firmware can read/call through these AFTER ROM boot has run (it always does). */
#define HDL_GPIO          0x200020F4u  /* [C] +0x04 dir, +0x08 out, [+0x0C]+4 in, +8 edge,
                                              [+0x10]+0x10 int-mask, +0x18 int-status(w1c). GPIO IRQ=12 */
#define HDL_RTC           0x20002180u  /* [C] [+0x04]+0x18 = packed BCD {sec,min,hour,wday}. RTC IRQ=2 */
#define HDL_NVM_PART      0x20002558u  /* [C] +0x24 partition base (BE), +0x10 limit (BE) — flash bounds */
#define HDL_HR_RING       0x200023E0u  /* [C] 25-slot x 6-byte HR ring (SpO2 @0x200023D4)              */
#define DISP_STATE        0x200020F4u  /* [C] display struct shares GPIO desc; [0]=display-RAM ptr, +0x34 seg->pixel map */

/* App-side helpers worth reusing/copying (in flash, not ROM): */
#define APP_FLASH_ERASE_GATEWAY  0x1001F9ACu /* bounds-check + ROM_FLASH_WRITE, IRQ-masked (safe pattern) */
#define APP_GPIO_READ            0x100163E8u /* returns (port>>pin)&1 via HDL_GPIO */
#define APP_GPIO_WRITE           0x10016414u
#define APP_REG_BUS_WRITE        0x100195C4u /* write_reg(reg,val) -> internal bus, slave 0x88 */
#define APP_RTC_READ_BCD         0x10020050u
/* Device-control channel + BLE TX (from FUN_1000D21C, an UNDOCUMENTED ASCII command channel): */
#define APP_CTRL_HANDLER         0x1000D21Cu /* keyed on payload[0]: 'B'=reboot,'U'=OTA-entry,'f'=..  */
#define APP_REBOOT_SYSRESET      0x1000D2CCu /* 'B' path: SYSRESETREQ (0x05FA0004 -> AIRCR+0xC), spin  */
#define APP_OTA_ENTER            0x1001E930u /* [I] 'U' path: OTA/update-entry hook (verify lands in ROM DFU) */
#define APP_BLE_NOTIFY           0x10013CF8u /* [C] send/notify wrapper -> FUN_10013C84(buf,len,..) = TX */
#define APP_BLE_SEND             0x10013C84u /* [C] the actual BLE send primitive (use this for supervisor PEEK) */

/*
 * FULL ROM entry-point table (78 direct call targets, Thumb addrs, with app-side xref
 * counts). Most are UNIDENTIFIED — the supervisor's call_rom/peek is how we probe them.
 * Sorted by address; (n) = number of app call sites.
 */
static const struct { uint32_t addr; uint16_t xrefs; } par2860_rom_entries[] = {
  {0x0855,1},{0x0A3D,1},{0x0AF5,15},{0x0B05,3},{0x0B4D,2},{0x0CCD,2},{0x0E11,1},{0x0F2D,9},
  {0x1067,1},{0x114D,4},{0x1201,2},{0x12AD,3},{0x1305,1},{0x13E7,3},{0x1527,2},{0x1679,3},
  {0x16A3,1},{0x16CF,2},{0x1979,5},{0x199D,1},{0x19D9,2},{0x1E8B,1},{0x1F21,1},{0x20CF,1},
  {0x2219,1},{0x22C9,1},{0x2395,1},{0x23BB,2},{0x2627,5},{0x27C1,1},{0x28C9,15},{0x2B89,2},
  {0x2D4B,1},{0x3039,1},{0x383F,1},{0x3AFB,1},{0x3C99,15},{0x3CB9,3},{0x3D79,1},{0x3DD7,1},
  {0x3E69,1},{0x3EA1,19},{0x3FFF,1},{0x4225,1},{0x4233,1},{0x42AB,1},{0x42B3,1},{0x432D,1},
  {0x4345,1},{0x442F,2},{0x44A5,2},{0x44BB,1},{0x451D,1},{0x46F7,1},{0x4707,2},{0x4713,1},
  {0x473D,1},{0x4833,1},{0x4A7B,1},{0x4E05,2},{0x4E2B,3},{0x4E55,2},{0x5359,30},{0x53C1,1},
  {0x5443,1},{0x5515,1},{0x5561,4},{0x55ED,3},{0x5605,1},{0x569D,1},{0x5749,2},{0x577F,1},
  {0x579F,2},{0x57B1,3},{0x5B5D,1},{0x5F47,1},{0x5FED,2},{0x5FFB,2},
};
#define PAR2860_ROM_ENTRY_COUNT (sizeof(par2860_rom_entries)/sizeof(par2860_rom_entries[0]))

#endif /* PAR2860_ROM_H */
