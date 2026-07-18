"""The checker — the subset boundary and the scope resolver.

Top-level locals are script globals (arena global slots, declaration
order); function bodies get their own local slots (params first). A name
never resolves to an enclosing *function's* local — that path is the
closure-capture rejection. Everything the static VM can't honor raises
LangError with the subset message; sloppier-than-Lua strictness (implicit
globals, builtin shadowing) raises plain LangErrors.
"""
from dataclasses import dataclass, field

from . import ast
from .lexer import LangError, subset_error

# Mirrors src/vm/rbc.h RBC_SYS_* and src/vm/vm.h arena caps.
# name -> (syscall index, arity, returns_value)
BUILTINS = {
    "show":         (0,  1, False),
    "power":        (1,  1, False),
    "hour":         (2,  0, True),
    "minute":       (3,  0, True),
    "second":       (4,  0, True),
    "year":         (5,  0, True),
    "month":        (6,  0, True),
    "day":          (7,  0, True),
    "millis":       (8,  0, True),
    "battery":      (9,  0, True),
    "poll_gesture": (10, 0, True),
    "text_ready":   (11, 0, True),
    "get_text":     (12, 0, True),
    "sleep":        (13, 1, False),
    "len":          (14, 1, True),
    "sub":          (15, 3, True),
    "i2c_read":     (16, 2, True),
    "i2c_write":    (17, 3, True),
    "p30":          (18, 0, True),
    "hid":          (19, 3, True),
    "ble":          (20, 0, True),
    "ble_event":    (21, 0, True),
}

CONSTS = {"NONE": 0, "TAP": 1, "LONG_TAP": 2, "FOREVER": 0xFFFFFFFF}

# Literal-argument ranges (spec S4): the checker rejects what it can see
# at compile time; computed values are the VM's SYSCALL trap at runtime.
LITERAL_RANGES = {
    "i2c_read":  ((0, 127), (0, 255)),
    "i2c_write": ((0, 127), (0, 255), (0, 255)),
    "hid":       ((0, 1), (0, 255), (0, 255)),
}

VM_GLOBALS_MAX = 64
VM_LOCALS_MAX = 16


def _literal_int(node):
    """The integer value of a literal call argument, folding a leading
    unary minus (so a negative literal like -1 is caught by the range
    check, not mistaken for a computed value). None when the argument
    isn't a compile-time integer literal — those are the VM's SYSCALL
    trap at runtime (spec S4)."""
    if isinstance(node, ast.Num) and not node.is_float:
        return node.value
    if (isinstance(node, ast.UnOp) and node.op == "-"
            and isinstance(node.operand, ast.Num) and not node.operand.is_float):
        return -node.operand.value
    return None


@dataclass
class FuncInfo:
    name: str
    params: list
    body: list
    line: int
    slots: dict = field(default_factory=dict)   # local name -> slot
    nslots: int = 0
    code_off: int = -1                          # backfilled by codegen


@dataclass
class ScopeInfo:
    globals: dict = field(default_factory=dict)  # name -> slot
    funcs: dict = field(default_factory=dict)    # name -> FuncInfo
    res: dict = field(default_factory=dict)      # id(node) -> resolution

    def resolve(self, node):
        return self.res[id(node)]


def check(chunk):
    return _Checker().run(chunk)


class _Checker:
    def __init__(self):
        self.info = ScopeInfo()
        # scope chain of function frames, innermost last; [] = top level
        self.frames = []

    def run(self, chunk):
        # Pass 1: collect every function (so forward calls resolve) and
        # every top-level local (globals, declaration order).
        self._collect_block(chunk.stmts)
        # Pass 2: resolve the main body, then each function body.
        for st in chunk.stmts:
            self._stat(st)
        return self.info

    # -- pass 1 ------------------------------------------------------

    def _collect_block(self, stmts):
        for st in stmts:
            if isinstance(st, ast.FuncDecl):
                self._register_func(st)
            elif isinstance(st, ast.Local):
                for name in st.names:
                    self._declare_global(name, st.line)
            elif isinstance(st, ast.If):
                for b in st.blocks:
                    self._collect_block(b)
                if st.else_block:
                    self._collect_block(st.else_block)
            elif isinstance(st, ast.While):
                self._collect_block(st.body)

    def _register_func(self, fd):
        self._reject_reserved_name(fd.name, fd.line)
        if fd.name in self.info.funcs:
            raise LangError(f"duplicate function name '{fd.name}'", fd.line)
        if fd.name in self.info.globals:
            raise LangError(f"'{fd.name}' is already a variable", fd.line)
        fi = FuncInfo(fd.name, fd.params, fd.body, fd.line)
        for p in fd.params:
            self._reject_reserved_name(p, fd.line)
            if p in fi.slots:
                raise LangError(f"duplicate parameter '{p}'", fd.line)
            fi.slots[p] = fi.nslots
            fi.nslots += 1
        self.info.funcs[fd.name] = fi

    def _declare_global(self, name, line):
        self._reject_reserved_name(name, line)
        if name in self.info.funcs:
            raise LangError(f"'{name}' is already a function", line)
        if name not in self.info.globals:
            if len(self.info.globals) >= VM_GLOBALS_MAX:
                raise LangError(f"too many script globals (max {VM_GLOBALS_MAX})", line)
            self.info.globals[name] = len(self.info.globals)

    def _reject_reserved_name(self, name, line):
        if name in BUILTINS:
            raise LangError(f"'{name}' shadows a builtin", line)
        if name in CONSTS:
            raise LangError(f"'{name}' shadows a predefined constant", line)

    # -- pass 2: statements ------------------------------------------

    def _stat(self, st):
        if isinstance(st, ast.Local):
            if len(st.exprs) > len(st.names):
                raise LangError("more values than names in local", st.line)
            for e in st.exprs:
                self._expr(e)
            self.info.res[id(st)] = [self._target(n, st.line, declare=True)
                                     for n in st.names]
        elif isinstance(st, ast.Assign):
            if len(st.exprs) > len(st.targets):
                raise LangError("more values than names in assignment", st.line)
            for e in st.exprs:
                self._expr(e)
            self.info.res[id(st)] = [self._target(n, st.line, declare=False)
                                     for n in st.targets]
        elif isinstance(st, ast.If):
            for cond, block in zip(st.conds, st.blocks):
                self._expr(cond)
                for s in block:
                    self._stat(s)
            if st.else_block:
                for s in st.else_block:
                    self._stat(s)
        elif isinstance(st, ast.While):
            self._expr(st.cond)
            for s in st.body:
                self._stat(s)
        elif isinstance(st, ast.Return):
            if len(st.exprs) > 1:
                raise LangError("multiple return values", st.line)
            for e in st.exprs:
                self._expr(e)
        elif isinstance(st, ast.ExprStat):
            self._call(st.call, value_position=False)
        elif isinstance(st, ast.FuncDecl):
            self._func_body(st)
        else:
            raise LangError(f"unhandled statement {type(st).__name__}", st.line)

    def _func_body(self, fd):
        if self.frames:
            # nested declaration: register it (flat namespace), then check
            # its body one frame deeper so capture is detectable
            self._register_func(fd)
        fi = self.info.funcs[fd.name]
        self.frames.append(fi)
        for s in fd.body:
            self._stat(s)
        self.frames.pop()

    def _target(self, name, line, declare):
        """Resolve an assignment/local target to ('local'|'global', slot)."""
        if name in CONSTS:
            raise LangError(f"assignment to a constant '{name}'", line)
        if name in BUILTINS:
            raise LangError(f"'{name}' shadows a builtin", line)
        if name in self.info.funcs:
            raise LangError(f"assignment to a function '{name}'", line)
        if self.frames:
            fi = self.frames[-1]
            if name in fi.slots:
                return ("local", fi.slots[name])
            self._reject_capture(name, line)
            if declare:
                if fi.nslots >= VM_LOCALS_MAX:
                    raise LangError(f"too many locals in '{fi.name}' (max {VM_LOCALS_MAX})", line)
                fi.slots[name] = fi.nslots
                fi.nslots += 1
                return ("local", fi.slots[name])
            if name in self.info.globals:
                return ("global", self.info.globals[name])
            raise LangError(f"assignment to undeclared name '{name}' "
                            "(declare it with local at top level)", line)
        # top level: pass 1 declared every local already
        if name in self.info.globals:
            return ("global", self.info.globals[name])
        if declare:
            self._declare_global(name, line)
            return ("global", self.info.globals[name])
        raise LangError(f"assignment to undeclared name '{name}' "
                        "(declare it with local at top level)", line)

    def _reject_capture(self, name, line):
        for outer in self.frames[:-1]:
            if name in outer.slots:
                raise subset_error(
                    f"a closure capturing a containing function's local ('{name}')", line)

    # -- pass 2: expressions -----------------------------------------

    def _expr(self, e):
        if isinstance(e, ast.Num):
            if e.is_float:
                raise subset_error("float literals (integers only)", e.line)
        elif isinstance(e, (ast.Str, ast.Bool, ast.Nil)):
            pass
        elif isinstance(e, ast.Name):
            self.info.res[id(e)] = self._value_name(e.ident, e.line)
        elif isinstance(e, ast.Call):
            self._call(e, value_position=True)
        elif isinstance(e, ast.BinOp):
            if e.op == "/":
                raise subset_error("float division '/' (use '//')", e.line)
            self._expr(e.lhs)
            self._expr(e.rhs)
        elif isinstance(e, ast.UnOp):
            self._expr(e.operand)
        else:
            raise LangError(f"unhandled expression {type(e).__name__}", e.line)

    def _value_name(self, name, line):
        if self.frames:
            fi = self.frames[-1]
            if name in fi.slots:
                return ("local", fi.slots[name])
            self._reject_capture(name, line)
        if name in CONSTS:
            return ("const", CONSTS[name])
        if name in self.info.globals:
            return ("global", self.info.globals[name])
        if name in BUILTINS:
            raise LangError(f"builtin '{name}' used as a value (call it)", line)
        if name in self.info.funcs:
            raise LangError(f"function '{name}' used as a value (call it)", line)
        raise LangError(f"unknown name '{name}'", line)

    def _call(self, call, value_position):
        for a in call.args:
            self._expr(a)
        name = call.name
        if name == "require":
            raise subset_error("'require'", call.line)
        if name in BUILTINS:
            index, arity, returns_value = BUILTINS[name]
            if len(call.args) != arity:
                raise LangError(
                    f"{name}() takes {arity} argument{'s' if arity != 1 else ''}, "
                    f"got {len(call.args)}", call.line)
            if value_position and not returns_value:
                raise LangError(f"{name}() returns no value", call.line)
            for arg, (lo, hi) in zip(call.args, LITERAL_RANGES.get(name, ())):
                lit = _literal_int(arg)
                if lit is not None and not lo <= lit <= hi:
                    raise LangError(
                        f"{name}() argument {lit} out of range {lo}..{hi}",
                        arg.line)
            self.info.res[id(call)] = ("builtin", index, returns_value)
            return
        if name in self.info.funcs:
            fi = self.info.funcs[name]
            if len(call.args) != len(fi.params):
                raise LangError(
                    f"{name}() takes {len(fi.params)} argument"
                    f"{'s' if len(fi.params) != 1 else ''}, got {len(call.args)}",
                    call.line)
            self.info.res[id(call)] = ("func", name)
            return
        if name in self.info.globals or (self.frames and name in self.frames[-1].slots):
            raise LangError(f"'{name}' is not a function", call.line)
        raise LangError(f"unknown function '{name}'", call.line)
