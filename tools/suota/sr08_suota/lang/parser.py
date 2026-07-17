"""Recursive-descent parser, Pratt for expressions.

Accepts Lua grammar for everything in the subset; grammar the static VM
can't honor at all (tables, methods, field access, anonymous functions)
is rejected right here with the subset message. Semantic rejections
(floats, closures, unknown names) are the checker's job.
"""
from . import ast
from .lexer import LangError, Token, lex, subset_error

# Binding powers, matching real Lua: or < and < compare < .. < +- < */
_BP = {
    "or": 1, "and": 2,
    "==": 3, "~=": 3, "<": 3, "<=": 3, ">": 3, ">=": 3,
    "..": 4,
    "+": 5, "-": 5,
    "*": 6, "/": 6, "//": 6, "%": 6,
}
_RIGHT_ASSOC = {".."}
_UNARY_BP = 7

_BLOCK_ENDS = {"end", "else", "elseif"}


def parse(source):
    return _Parser(lex(source)).chunk()


class _Parser:
    def __init__(self, toks):
        self.toks = toks
        self.i = 0

    # -- token plumbing ----------------------------------------------

    def peek(self, ahead=0):
        return self.toks[min(self.i + ahead, len(self.toks) - 1)]

    def advance(self):
        t = self.toks[self.i]
        if t.kind != "eof":
            self.i += 1
        return t

    def check(self, kind, value=None):
        t = self.peek()
        return t.kind == kind and (value is None or t.value == value)

    def accept(self, kind, value=None):
        if self.check(kind, value):
            return self.advance()
        return None

    def expect(self, kind, value=None, what=None):
        t = self.peek()
        if not self.check(kind, value):
            want = what or value or kind
            got = "end of file" if t.kind == "eof" else repr(t.value)
            raise LangError(f"expected {want}, got {got}", t.line)
        return self.advance()

    # -- statements --------------------------------------------------

    def chunk(self):
        line = self.peek().line
        stmts = self.block(terminators=())
        self.expect("eof", what="end of file")
        return ast.Chunk(stmts, line=line)

    def block(self, terminators=_BLOCK_ENDS):
        stmts = []
        while True:
            t = self.peek()
            if t.kind == "eof" or (t.kind == "kw" and t.value in terminators):
                return stmts
            if self.accept("op", ";"):
                continue
            stmts.append(self.statement())

    def statement(self):
        t = self.peek()
        if t.kind == "kw":
            if t.value == "local":
                return self.local_stat()
            if t.value == "function":
                return self.func_decl(is_local=False)
            if t.value == "if":
                return self.if_stat()
            if t.value == "while":
                return self.while_stat()
            if t.value == "return":
                return self.return_stat()
            raise LangError(f"unexpected '{t.value}'", t.line)
        if t.kind == "name":
            return self.name_stat()
        got = "end of file" if t.kind == "eof" else repr(t.value)
        raise LangError(f"expected a statement, got {got}", t.line)

    def local_stat(self):
        line = self.expect("kw", "local").line
        if self.check("kw", "function"):
            return self.func_decl(is_local=True, line=line)
        names = [self.expect("name", what="a name").value]
        while self.accept("op", ","):
            names.append(self.expect("name", what="a name").value)
        exprs = []
        if self.accept("op", "="):
            exprs = self.expr_list()
        return ast.Local(names, exprs, line=line)

    def func_decl(self, is_local, line=None):
        t = self.expect("kw", "function")
        line = line if line is not None else t.line
        name = self.expect("name", what="a function name").value
        if self.check("op", ".") or self.check("op", ":"):
            raise subset_error("method or table function names", self.peek().line)
        self.expect("op", "(")
        params = []
        if self.check("name"):
            params.append(self.advance().value)
            while self.accept("op", ","):
                params.append(self.expect("name", what="a parameter").value)
        self.expect("op", ")")
        body = self.block()
        self.expect("kw", "end")
        return ast.FuncDecl(name, params, body, is_local, line=line)

    def if_stat(self):
        line = self.expect("kw", "if").line
        conds = [self.expr()]
        self.expect("kw", "then")
        blocks = [self.block()]
        else_block = None
        while True:
            if self.accept("kw", "elseif"):
                conds.append(self.expr())
                self.expect("kw", "then")
                blocks.append(self.block())
                continue
            if self.accept("kw", "else"):
                else_block = self.block(terminators=("end",))
            break
        self.expect("kw", "end")
        return ast.If(conds, blocks, else_block, line=line)

    def while_stat(self):
        line = self.expect("kw", "while").line
        cond = self.expr()
        self.expect("kw", "do")
        body = self.block(terminators=("end",))
        self.expect("kw", "end")
        return ast.While(cond, body, line=line)

    def return_stat(self):
        line = self.expect("kw", "return").line
        exprs = []
        t = self.peek()
        if not (t.kind == "eof" or (t.kind == "kw" and t.value in _BLOCK_ENDS)
                or self.check("op", ";")):
            exprs = self.expr_list()
        return ast.Return(exprs, line=line)

    def name_stat(self):
        t = self.expect("name")
        nxt = self.peek()
        if nxt.kind == "op" and nxt.value == "(":
            call = self.call_suffix(t.value, t.line)
            self.reject_suffix()
            return ast.ExprStat(call, line=t.line)
        if nxt.kind == "op" and nxt.value in (".", "[", ":"):
            self.reject_suffix()
        if nxt.kind == "op" and nxt.value in (",", "="):
            targets = [t.value]
            while self.accept("op", ","):
                targets.append(self.expect("name", what="a name").value)
            self.expect("op", "=")
            return ast.Assign(targets, self.expr_list(), line=t.line)
        got = "end of file" if nxt.kind == "eof" else repr(nxt.value)
        raise LangError(f"expected a call or assignment, got {got}", t.line)

    # -- expressions -------------------------------------------------

    def expr_list(self):
        exprs = [self.expr()]
        while self.accept("op", ","):
            exprs.append(self.expr())
        return exprs

    def expr(self, min_bp=1):
        left = self.unary()
        while True:
            t = self.peek()
            op = None
            if t.kind == "op" and t.value in _BP:
                op = t.value
            elif t.kind == "kw" and t.value in ("and", "or"):
                op = t.value
            if op is None or _BP[op] < min_bp:
                return left
            self.advance()
            next_bp = _BP[op] if op in _RIGHT_ASSOC else _BP[op] + 1
            right = self.expr(next_bp)
            left = ast.BinOp(op, left, right, line=t.line)

    def unary(self):
        t = self.peek()
        if t.kind == "kw" and t.value == "not":
            self.advance()
            return ast.UnOp("not", self.expr(_UNARY_BP), line=t.line)
        if t.kind == "op" and t.value == "-":
            self.advance()
            return ast.UnOp("-", self.expr(_UNARY_BP), line=t.line)
        return self.primary()

    def primary(self):
        t = self.peek()
        if t.kind == "number":
            self.advance()
            value, is_float = t.value
            return ast.Num(value, is_float, line=t.line)
        if t.kind == "string":
            self.advance()
            return ast.Str(t.value, line=t.line)
        if t.kind == "kw":
            if t.value == "nil":
                self.advance()
                return ast.Nil(line=t.line)
            if t.value in ("true", "false"):
                self.advance()
                return ast.Bool(t.value == "true", line=t.line)
            if t.value == "function":
                raise subset_error("function expressions", t.line)
            raise LangError(f"unexpected '{t.value}'", t.line)
        if t.kind == "name":
            self.advance()
            if self.check("op", "("):
                node = self.call_suffix(t.value, t.line)
            else:
                node = ast.Name(t.value, line=t.line)
            self.reject_suffix()
            return node
        if t.kind == "op":
            if t.value == "(":
                self.advance()
                inner = self.expr()
                self.expect("op", ")")
                self.reject_suffix()
                return inner
            if t.value == "{":
                raise subset_error("table constructors", t.line)
            if t.value == "#":
                raise subset_error("the # operator (use len())", t.line)
        got = "end of file" if t.kind == "eof" else repr(t.value)
        raise LangError(f"expected an expression, got {got}", t.line)

    def call_suffix(self, name, line):
        self.expect("op", "(")
        args = []
        if not self.check("op", ")"):
            args = self.expr_list()
        self.expect("op", ")")
        return ast.Call(name, args, line=line)

    def reject_suffix(self):
        t = self.peek()
        if t.kind != "op":
            return
        if t.value == ".":
            raise subset_error("field access (tables and the string library)", t.line)
        if t.value == "[":
            raise subset_error("table indexing", t.line)
        if t.value == ":":
            raise subset_error("method calls", t.line)
        if t.value == "(":
            raise subset_error("calling a call's result", t.line)
