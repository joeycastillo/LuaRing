"""The .rbc on-wire format, Python side — mirrors src/vm/rbc.h byte for
byte (a disagreement fails silently later; change both together).
Little-endian throughout. CRC is zlib.crc32: the same reflected
0xEDB88320 as vm.c's rbc_crc32 and tools/make_bin_ota.py."""
import struct
import zlib

MAGIC = b"RBC1"
VERSION = 1
HEADER_SIZE = 18

# opcode name -> (byte, operand widths in bytes, signedness for disasm)
OPS = {
    "PUSH_I8":       (0x01, [("i8",)]),
    "PUSH_CONST":    (0x02, [("u16",)]),
    "PUSH_NIL":      (0x03, []),
    "PUSH_TRUE":     (0x04, []),
    "PUSH_FALSE":    (0x05, []),
    "POP":           (0x06, []),
    "DUP":           (0x07, []),
    "LOAD_GLOBAL":   (0x10, [("u16",)]),
    "STORE_GLOBAL":  (0x11, [("u16",)]),
    "LOAD_LOCAL":    (0x12, [("u8",)]),
    "STORE_LOCAL":   (0x13, [("u8",)]),
    "ADD":           (0x20, []),
    "SUB":           (0x21, []),
    "MUL":           (0x22, []),
    "DIV":           (0x23, []),
    "MOD":           (0x24, []),
    "EQ":            (0x28, []),
    "NE":            (0x29, []),
    "LT":            (0x2A, []),
    "LE":            (0x2B, []),
    "GT":            (0x2C, []),
    "GE":            (0x2D, []),
    "NOT":           (0x32, []),
    "CONCAT":        (0x33, []),
    "JMP":           (0x40, [("u16",)]),
    "JMP_IF_FALSE":  (0x41, [("u16",)]),
    "CALL_FN":       (0x50, [("u16",), ("u8",)]),
    "RET":           (0x51, []),
    "SYSCALL":       (0x52, [("u8",), ("u8",)]),
    "HALT":          (0x53, []),
}
_BY_BYTE = {v[0]: (k, v[1]) for k, v in OPS.items()}

CONST_INT = 0
CONST_STR = 1


def opcode(name):
    return OPS[name][0]


def pack(globals_count, max_stack, pool_bytes, code, lines=()):
    """lines: sorted (code_off, source_line) pairs — the pc->line table,
    mandatory in the format (0 pairs legal), sitting between pool and code."""
    table = struct.pack("<H", len(lines))
    for off, ln in lines:
        table += struct.pack("<HH", off, ln)
    body = bytes(pool_bytes) + table + bytes(code)
    crc = zlib.crc32(body) & 0xFFFFFFFF
    header = MAGIC + struct.pack(
        "<BBHHHHI", VERSION, 0, globals_count, max_stack,
        len(code), _count_pool(pool_bytes), crc)
    assert len(header) == HEADER_SIZE
    return header + body


def pack_pool(entries):
    """entries: list of ('int', i32) | ('str', str). Returns bytes."""
    out = bytearray()
    for tag, value in entries:
        if tag == "int":
            out.append(CONST_INT)
            out += struct.pack("<I", value & 0xFFFFFFFF)
        else:
            data = value.encode("ascii")
            out.append(CONST_STR)
            out += struct.pack("<H", len(data))
            out += data
    return bytes(out)


def _count_pool(pool_bytes):
    count = 0
    i = 0
    while i < len(pool_bytes):
        tag = pool_bytes[i]
        i += 1
        if tag == CONST_INT:
            i += 4
        else:
            (n,) = struct.unpack_from("<H", pool_bytes, i)
            i += 2 + n
        count += 1
    return count


def _split(blob):
    """-> (pool, line_pairs, code): walk the pool by the header's count,
    then the line table; code is the remainder (must be code_len)."""
    assert blob[:4] == MAGIC, "bad magic"
    (version, _flags, _globals, _maxstk, code_len, nconst, _crc) = \
        struct.unpack_from("<BBHHHHI", blob, 4)
    assert version == VERSION, "bad version"
    body = blob[HEADER_SIZE:]
    i = 0
    for _ in range(nconst):
        tag = body[i]
        i += 1
        if tag == CONST_INT:
            i += 4
        else:
            (n,) = struct.unpack_from("<H", body, i)
            i += 2 + n
    pool = body[:i]
    (npairs,) = struct.unpack_from("<H", body, i)
    i += 2
    pairs = [struct.unpack_from("<HH", body, i + 4 * k) for k in range(npairs)]
    i += 4 * npairs
    code = body[i:]
    assert len(code) == code_len, "layout mismatch"
    return pool, pairs, code


def pool_entries(blob):
    """Decode the constant pool: [('int', i32) | ('str', str), ...]."""
    pool, _, _ = _split(blob)
    out = []
    i = 0
    while i < len(pool):
        tag = pool[i]
        i += 1
        if tag == CONST_INT:
            (v,) = struct.unpack_from("<i", pool, i)
            out.append(("int", v))
            i += 4
        else:
            (n,) = struct.unpack_from("<H", pool, i)
            out.append(("str", pool[i + 2:i + 2 + n].decode("ascii")))
            i += 2 + n
    return out


def line_entries(blob):
    """The pc->line table: [(code_off, source_line), ...] as emitted."""
    _, pairs, _ = _split(blob)
    return pairs


def _walk(blob):
    _, _, code = _split(blob)
    i = 0
    while i < len(code):
        off = i
        name, operands = _BY_BYTE[code[i]]
        i += 1
        vals = []
        for (kind,) in operands:
            if kind == "u8":
                vals.append(code[i])
                i += 1
            elif kind == "i8":
                vals.append(struct.unpack_from("<b", code, i)[0])
                i += 1
            else:
                vals.append(struct.unpack_from("<H", code, i)[0])
                i += 2
        yield off, name, vals


def disasm(blob):
    """['PUSH_I8 2', 'ADD', ...] — jump/call targets absolute."""
    return [" ".join([name] + [str(v) for v in vals])
            for _, name, vals in _walk(blob)]


def disasm_offsets(blob):
    """The code offset of each disasm() line."""
    return [off for off, _, _ in _walk(blob)]
