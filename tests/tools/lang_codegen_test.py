#!/usr/bin/env python3
"""lang codegen + .rbc emitter: opcodes, backpatching, pool, header, CRC."""
import os, struct, sys, zlib
os.chdir(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(os.getcwd(), "tools", "suota"))
from sr08_suota import lang  # noqa: E402
from sr08_suota.lang import rbc  # noqa: E402

# --- the canonical example: header right, CRC valid, exact opcodes ---
blob = lang.compile("local x = 2 + 3")
assert blob[:4] == b"RBC1"
assert blob[4] == 1 and blob[5] == 0
globals_count, max_stack, code_len, const_count, crc = struct.unpack_from("<HHHHI", blob, 6)
assert globals_count == 1 and const_count == 0
assert crc == zlib.crc32(blob[18:]) & 0xFFFFFFFF
assert rbc.disasm(blob) == [
    "PUSH_I8 2", "PUSH_I8 3", "ADD", "STORE_GLOBAL 0", "HALT",
]

# --- while: backpatched forward + backward jumps ---
blob = lang.compile("local x = 0\nwhile x < 3 do x = x + 1 end")
assert rbc.disasm(blob) == [
    "PUSH_I8 0", "STORE_GLOBAL 0",
    "LOAD_GLOBAL 0", "PUSH_I8 3", "LT", "JMP_IF_FALSE 26",
    "LOAD_GLOBAL 0", "PUSH_I8 1", "ADD", "STORE_GLOBAL 0", "JMP 5",
    "HALT",
]

# --- if/elseif/else: arm falls through to end, not into the next arm ---
blob = lang.compile(
    "local x, y = 1, 0\n"
    "if x == 1 then y = 1 elseif x == 2 then y = 2 else y = 3 end")
ops = rbc.disasm(blob)
jifs = [o for o in ops if o.startswith("JMP_IF_FALSE")]
assert len(jifs) == 2, ops
end = rbc.disasm_offsets(blob)[ops.index("HALT")]  # arm-ends jump to HALT
assert f"JMP {end}" in ops, (ops, end)

# --- strings land in the pool; ints out of i8 range too; pool dedups ---
blob = lang.compile('local a, b = "HI", "HI"\nlocal n = 1000')
assert rbc.disasm(blob) == [
    "PUSH_CONST 0", "PUSH_CONST 0", "STORE_GLOBAL 1", "STORE_GLOBAL 0",
    "PUSH_CONST 1", "STORE_GLOBAL 2", "HALT",
]
assert rbc.pool_entries(blob) == [("str", "HI"), ("int", 1000)]

# --- FOREVER is the u32 sentinel, carried as int bits ---
blob = lang.compile("local e = FOREVER")
assert rbc.pool_entries(blob) == [("int", -1)]  # 0xFFFFFFFF as i32

# --- function calls: offsets backpatched, args become locals ---
blob = lang.compile("local function f(n)\n  return n + 1\nend\nlocal x = f(4)")
ops = rbc.disasm(blob)
call = [o for o in ops if o.startswith("CALL_FN")][0]
target = int(call.split()[1])
assert call.endswith(" 1")            # argc 1
assert ops[ops.index("HALT") + 1].startswith("LOAD_LOCAL"), ops
# the call target is exactly the first op after HALT (the function body)
offs = rbc.disasm_offsets(blob)
assert offs[ops.index("HALT") + 1] == target, (ops, offs, target)

# --- and/or short-circuit compiles to jumps, no AND/OR opcode exists ---
ops = rbc.disasm(lang.compile("local a = 1\nlocal b = a and 2 or 3"))
assert not any(o.startswith(("AND", "OR")) for o in ops), ops
assert any(o.startswith("JMP_IF_FALSE") for o in ops)

# --- unary minus on a literal folds into the push ---
assert "PUSH_I8 -7" in rbc.disasm(lang.compile("local x = -7"))

# --- multiple assignment evaluates all, then assigns in reverse (swap works) ---
ops = rbc.disasm(lang.compile("local a, b = 1, 2\na, b = b, a"))
tail = ops[-5:]
assert tail == ["LOAD_GLOBAL 1", "LOAD_GLOBAL 0",
                "STORE_GLOBAL 1", "STORE_GLOBAL 0", "HALT"], ops

# --- void builtins in statement position leave nothing; value ones POP ---
ops = rbc.disasm(lang.compile("power(1)\npoll_gesture()"))
assert ops == ["PUSH_I8 1", "SYSCALL 1 1", "SYSCALL 10 0", "POP", "HALT"], ops

# --- the pc->line table: one pair per statement-line change, sorted ---
blob = lang.compile("local a = 1\nlocal b = 2")
entries = rbc.line_entries(blob)
assert [ln for _, ln in entries] == [1, 2], entries
offs = [o for o, _ in entries]
assert offs == sorted(offs) and offs[0] == 0, entries
# a function body re-anchors; offsets stay globally ascending
blob = lang.compile("local function f(n)\n  return n + 1\nend\nlocal x = f(4)")
offs = [o for o, _ in rbc.line_entries(blob)]
assert offs == sorted(offs) and len(offs) == len(set(offs)), offs

# --- non-ASCII string literals are rejected (7-seg font is ASCII) ---
try:
    lang.compile('local s = "héllo"')
    assert False
except lang.LangError as e:
    assert "ASCII" in str(e)

print("lang_codegen_test: codegen + emitter green")
