"""Tree-walking codegen: expressions push exactly one value, statements
push none. if/while backpatch forward jumps; and/or lower to jumps;
guest-function calls backpatch through a fixup table (forward calls
work). The operand-stack high-water mark is tracked per body; the header
gets main + sum of function maxes (sound for any non-recursive chain,
capped at the VM's arena — recursion is the runtime trap's job)."""
from . import ast, rbc
from .check import VM_LOCALS_MAX, check
from .lexer import LangError
from .parser import parse

VM_STACK_MAX = 64  # mirrors src/vm/vm.h


def compile_source(source):
    chunk = parse(source)
    info = check(chunk)
    return _Codegen(info).emit(chunk)


class _Codegen:
    def __init__(self, info):
        self.info = info
        self.code = bytearray()
        self.pool = []          # [('int', v) | ('str', s)]
        self.pool_index = {}
        self.fixups = []        # (code position of a u16, function name)
        self.lines = []         # (code_off, source_line), sorted by emission
        self.last_line = None
        self.cur = 0            # operand-stack height, current body
        self.max = 0

    # -- emission plumbing -------------------------------------------

    def op(self, name):
        self.code.append(rbc.opcode(name))

    def u8(self, v):
        self.code.append(v & 0xFF)

    def u16(self, v):
        self.code += bytes((v & 0xFF, (v >> 8) & 0xFF))

    def jump(self, name):
        """Emit a jump with a placeholder target; returns the patch site."""
        self.op(name)
        site = len(self.code)
        self.u16(0)
        return site

    def patch(self, site, target=None):
        target = len(self.code) if target is None else target
        self.code[site] = target & 0xFF
        self.code[site + 1] = (target >> 8) & 0xFF

    def push(self, n=1):
        self.cur += n
        self.max = max(self.max, self.cur)

    def pop(self, n=1):
        self.cur -= n
        assert self.cur >= 0, "codegen stack accounting bug"

    def const_index(self, tag, value):
        key = (tag, value)
        if key not in self.pool_index:
            self.pool_index[key] = len(self.pool)
            self.pool.append(key)
        return self.pool_index[key]

    # -- top level ---------------------------------------------------

    def emit(self, chunk):
        for st in chunk.stmts:
            if not isinstance(st, ast.FuncDecl):
                self.stat(st)
        self.op("HALT")
        main_max = self.max

        body_maxes = []
        for name, fi in self.info.funcs.items():
            fi.code_off = len(self.code)
            self.cur = 0
            self.max = 0
            self.last_line = None   # a fresh region: re-anchor the line table
            for st in fi.body:
                if not isinstance(st, ast.FuncDecl):
                    self.stat(st)
            self.op("RET")   # falling off the end returns nil
            body_maxes.append(self.max)

        for site, name in self.fixups:
            self.patch(site, self.info.funcs[name].code_off)

        max_stack = min(VM_STACK_MAX, main_max + sum(body_maxes))
        return rbc.pack(len(self.info.globals), max_stack,
                        rbc.pack_pool(self.pool), self.code, self.lines)

    # -- statements --------------------------------------------------

    def stat(self, st):
        # The pc->line table: one pair whenever the source line changes.
        # FuncDecls emit nothing where they stand, so they record nothing
        # (a pair would share its offset with the next statement's).
        if not isinstance(st, ast.FuncDecl) and st.line and st.line != self.last_line:
            self.lines.append((len(self.code), st.line))
            self.last_line = st.line
        if isinstance(st, (ast.Local, ast.Assign)):
            names = st.names if isinstance(st, ast.Local) else st.targets
            for e in st.exprs:
                self.expr(e)
            for _ in range(len(names) - len(st.exprs)):
                self.op("PUSH_NIL")
                self.push()
            # values are on the stack left-to-right; assign right-to-left
            for kind, slot in reversed(self.info.resolve(st)):
                self.op("STORE_LOCAL" if kind == "local" else "STORE_GLOBAL")
                (self.u8 if kind == "local" else self.u16)(slot)
                self.pop()
        elif isinstance(st, ast.If):
            end_sites = []
            for i, (cond, block) in enumerate(zip(st.conds, st.blocks)):
                self.expr(cond)
                self.pop()
                nxt = self.jump("JMP_IF_FALSE")
                for s in block:
                    self.stat(s)
                is_last_arm = (i == len(st.conds) - 1) and not st.else_block
                if not is_last_arm:
                    end_sites.append(self.jump("JMP"))
                self.patch(nxt)
            if st.else_block:
                for s in st.else_block:
                    self.stat(s)
            for site in end_sites:
                self.patch(site)
        elif isinstance(st, ast.While):
            top = len(self.code)
            self.expr(st.cond)
            self.pop()
            out = self.jump("JMP_IF_FALSE")
            for s in st.body:
                self.stat(s)
            self.op("JMP")
            self.u16(top)
            self.patch(out)
        elif isinstance(st, ast.Return):
            if st.exprs:
                self.expr(st.exprs[0])
                self.pop()
            else:
                self.op("PUSH_NIL")
            self.op("RET")
        elif isinstance(st, ast.ExprStat):
            if self.call(st.call):
                self.op("POP")
                self.pop()
        elif isinstance(st, ast.FuncDecl):
            pass  # declarations emit nothing where they stand
        else:
            raise LangError(f"unhandled statement {type(st).__name__}", st.line)

    # -- expressions (each leaves exactly one value) -----------------

    def expr(self, e):
        if isinstance(e, ast.Num):
            self.push_int(e.value, e.line)
        elif isinstance(e, ast.Str):
            if not all(ord(c) < 128 for c in e.value):
                raise LangError("string literals must be ASCII (7-seg font)", e.line)
            self.op("PUSH_CONST")
            self.u16(self.const_index("str", e.value))
            self.push()
        elif isinstance(e, ast.Bool):
            self.op("PUSH_TRUE" if e.value else "PUSH_FALSE")
            self.push()
        elif isinstance(e, ast.Nil):
            self.op("PUSH_NIL")
            self.push()
        elif isinstance(e, ast.Name):
            kind, payload = self.info.resolve(e)
            if kind == "const":
                self.push_int(payload, e.line)
            elif kind == "local":
                self.op("LOAD_LOCAL")
                self.u8(payload)
                self.push()
            else:
                self.op("LOAD_GLOBAL")
                self.u16(payload)
                self.push()
        elif isinstance(e, ast.Call):
            self.call(e)
        elif isinstance(e, ast.BinOp):
            self.binop(e)
        elif isinstance(e, ast.UnOp):
            if e.op == "-" and isinstance(e.operand, ast.Num):
                self.push_int(-e.operand.value, e.line)   # fold -literal
            elif e.op == "-":
                self.push_int(0, e.line)
                self.expr(e.operand)
                self.op("SUB")
                self.pop()
            else:
                self.expr(e.operand)
                self.op("NOT")
        else:
            raise LangError(f"unhandled expression {type(e).__name__}", e.line)

    def push_int(self, v, line):
        if not (-(1 << 31) <= v < (1 << 32)):
            raise LangError("integer literal out of range", line)
        if -128 <= v <= 127:
            self.op("PUSH_I8")
            self.code += v.to_bytes(1, "little", signed=True)
        else:
            self.op("PUSH_CONST")
            self.u16(self.const_index("int", v & 0xFFFFFFFF))
        self.push()

    _BINOPS = {"+": "ADD", "-": "SUB", "*": "MUL", "//": "DIV", "%": "MOD",
               "==": "EQ", "~=": "NE", "<": "LT", "<=": "LE",
               ">": "GT", ">=": "GE", "..": "CONCAT"}

    def binop(self, e):
        if e.op in ("and", "or"):
            self.expr(e.lhs)
            self.op("DUP")
            self.push()
            if e.op == "and":
                self.pop()                       # JMP_IF_FALSE pops the dup
                end = self.jump("JMP_IF_FALSE")
                self.op("POP")                   # drop lhs, take rhs
                self.pop()
                self.expr(e.rhs)
                self.patch(end)
            else:
                self.pop()
                rhs = self.jump("JMP_IF_FALSE")
                end = self.jump("JMP")
                self.patch(rhs)
                self.op("POP")
                self.pop()
                self.expr(e.rhs)
                self.patch(end)
            return
        self.expr(e.lhs)
        self.expr(e.rhs)
        self.op(self._BINOPS[e.op])
        self.pop()  # two in, one out

    def call(self, call):
        """Emit a call; returns True if it left a value on the stack."""
        for a in call.args:
            self.expr(a)
        res = self.info.resolve(call)
        if res[0] == "builtin":
            _, index, returns_value = res
            self.op("SYSCALL")
            self.u8(index)
            self.u8(len(call.args))
            self.pop(len(call.args))
            if returns_value:
                self.push()
            return returns_value
        _, name = res
        self.op("CALL_FN")
        self.fixups.append((len(self.code), name))
        self.u16(0)
        self.u8(len(call.args))
        self.pop(len(call.args))
        self.push()    # RET always delivers one value
        return True
