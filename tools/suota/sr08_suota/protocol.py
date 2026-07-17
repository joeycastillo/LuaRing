"""SUOTA protocol constants and pure helpers.

Every constant is pinned to the vendored SDK - the source of truth:
  UUIDs:    Firmware_src/sdk/ble_stack/profiles/suota/suotar/src/suotar.c:62-73
            (stored there as LSB-first byte arrays; canonical strings here)
  commands: Firmware_src/sdk/app_modules/api/app_suotar.h:296-320
  statuses: Firmware_src/sdk/ble_stack/profiles/suota/suotar/api/suotar.h:156-177
  GPIO map: Firmware_src/sdk/app_modules/src/app_suotar/app_suotar.c:418-425

Pure stdlib. Tested by tests/tools/suota_protocol_test.py.
"""
import struct

# ATT_SVC_SUOTAR: SIG-assigned 16-bit 0xFEF5, expanded to the base UUID
SERVICE_UUID = "0000fef5-0000-1000-8000-00805f9b34fb"
MEM_DEV_UUID = "8082caa8-41a6-4021-91c6-56f9b954cc34"                # SUOTA_MEM_DEV_UUID
GPIO_MAP_UUID = "724249f0-5ec3-4b5f-8804-42345af08651"               # SUOTA_GPIO_MAP_UUID
MEM_INFO_UUID = "6c53db25-47a1-45fe-a022-7c92fb334fd4"               # SUOTA_MEM_INFO_UUID
PATCH_LEN_UUID = "9d84b9a3-000c-49d8-9183-855b673fda31"              # SUOTA_PATCH_LEN_UUID
PATCH_DATA_UUID = "457871e8-d516-4ca1-9116-57d0b17b9cb2"             # SUOTA_PATCH_DATA_UUID
SERV_STATUS_UUID = "5f78df94-798c-46f5-990a-b3eb6a065c88"            # SUOTA_SERV_STATUS_UUID
VERSION_UUID = "64b4e8b5-0de5-401b-a21d-acc8db3b913a"                # SUOTA >= 1.3 only
PATCH_DATA_CHAR_SIZE_UUID = "42c3dfdd-77be-4d9c-8454-8f875267fb3b"   # SUOTA >= 1.3 only
MTU_UUID = "b7de1eea-823d-43bb-a3af-c4903dfce23c"                    # SUOTA >= 1.3 only

# app_suotar.h:296-320 - MEM_DEV top byte: memory device type or command
IMG_SPI_FLASH = 0x13     # SUOTAR_IMG_SPI_FLASH: image transfer to SPI flash
CMD_REBOOT = 0xFD        # SUOTAR_REBOOT (disconnects, then resets - app_suotar.c:237-249)
CMD_IMG_END = 0xFE       # SUOTAR_IMG_END
CMD_SERVICE_EXIT = 0xFF  # SUOTAR_MEM_SERVICE_EXIT: graceful abort

# SR08 SPI flash pins: MISO P0_5, MOSI P0_6, CS P0_3, SCK P0_0, packed per
# app_suotar.c:418-425 as MSB->LSB bytes MISO, MOSI, CS, SCK, each (port<<4)|pin.
# (Pinout_SR08_by_ATC1441.txt swaps MISO/MOSI - known erratum; the code is right.)
SR08_GPIO_MAP = 0x05060300

# suotar.h:156-177
STATUS_NAMES = {
    0x01: "SRV_STARTED",
    0x02: "CMP_OK",
    0x03: "SRV_EXIT",
    0x04: "CRC_ERR",
    0x05: "PATCH_LEN_ERR",
    0x06: "EXT_MEM_WRITE_ERR",
    0x07: "INT_MEM_ERR",
    0x08: "INVAL_MEM_TYPE",
    0x09: "APP_ERROR",
    0x10: "IMG_STARTED",
    0x11: "INVAL_IMG_BANK",
    0x12: "INVAL_IMG_HDR",
    0x13: "INVAL_IMG_SIZE",
    0x14: "INVAL_PRODUCT_HDR",
    0x15: "SAME_IMG_ERR",
    0x16: "EXT_MEM_READ_ERR",
}
STATUS_SRV_STARTED = 0x01
STATUS_CMP_OK = 0x02
STATUS_CRC_ERR = 0x04
STATUS_IMG_STARTED = 0x10
ERROR_STATUSES = frozenset(STATUS_NAMES) - {STATUS_SRV_STARTED, STATUS_CMP_OK, STATUS_IMG_STARTED}


def decode_status(code: int) -> str:
    return STATUS_NAMES.get(code, f"UNKNOWN_0x{code:02X}")


def is_error(code: int) -> bool:
    # Unknown codes count as errors: this is a diagnostic tool, surface loudly.
    return code in ERROR_STATUSES or code not in STATUS_NAMES


def mem_dev_word(bank: int) -> bytes:
    """MEM_DEV write starting an SPI-flash image transfer; bank 0 = oldest (app_suotar.c:181-195)."""
    if bank not in (0, 1, 2):
        raise ValueError(f"bank must be 0 (oldest), 1, or 2 - got {bank}")
    return struct.pack("<I", (IMG_SPI_FLASH << 24) | bank)


def gpio_map_word() -> bytes:
    return struct.pack("<I", SR08_GPIO_MAP)


def command_word(cmd: int) -> bytes:
    return struct.pack("<I", cmd << 24)


def patch_len_value(n: int) -> bytes:
    if not 1 <= n <= 0xFFFF:
        raise ValueError(f"patch length out of range: {n}")
    return struct.pack("<H", n)


def iter_blocks(data: bytes, block_size: int):
    """Yield (offset, block) covering data; only the final block may be short."""
    if not data:
        raise ValueError("empty image")
    if block_size < 1:
        raise ValueError(f"block size must be positive - got {block_size}")
    for offset in range(0, len(data), block_size):
        yield offset, data[offset:offset + block_size]


def chunks(block: bytes, chunk_size: int):
    """Slice one block into write-without-response payloads."""
    for i in range(0, len(block), chunk_size):
        yield block[i:i + chunk_size]
