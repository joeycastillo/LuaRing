#!/usr/bin/env python3
"""lang lexer+parser: Lua-subset grammar to AST, syntax errors with lines."""
import os, sys
os.chdir(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(os.getcwd(), "tools", "suota"))
from sr08_suota import lang  # noqa: E402
from sr08_suota.lang import ast  # noqa: E402

# --- expressions build the right tree ---
c = lang.parse("local x = 1 + 2")
assert isinstance(c, ast.Chunk) and len(c.stmts) == 1
loc = c.stmts[0]
assert isinstance(loc, ast.Local) and loc.names == ["x"]
assert loc.exprs == [ast.BinOp("+", ast.Num(1), ast.Num(2))]

# precedence: * binds over +; comparisons over and; concat under + (real Lua)
c = lang.parse("local x = 1 + 2 * 3")
assert c.stmts[0].exprs == [ast.BinOp("+", ast.Num(1), ast.BinOp("*", ast.Num(2), ast.Num(3)))]
c = lang.parse('local s = "a" .. 1 + 2')
assert c.stmts[0].exprs == [ast.BinOp("..", ast.Str("a"), ast.BinOp("+", ast.Num(1), ast.Num(2)))]
c = lang.parse('local s = "a" .. "b" .. "c"')  # .. is right-associative
assert c.stmts[0].exprs == [ast.BinOp("..", ast.Str("a"), ast.BinOp("..", ast.Str("b"), ast.Str("c")))]
c = lang.parse("local b = 1 < 2 and not nil")
assert c.stmts[0].exprs == [ast.BinOp("and", ast.BinOp("<", ast.Num(1), ast.Num(2)),
                                     ast.UnOp("not", ast.Nil()))]

# --- statements ---
c = lang.parse("if a then b() end")
i = c.stmts[0]
assert isinstance(i, ast.If) and len(i.conds) == 1
assert i.conds[0] == ast.Name("a")
assert i.blocks[0] == [ast.ExprStat(ast.Call("b", []))]
assert i.else_block is None

c = lang.parse("if a then x = 1 elseif b then x = 2 else x = 3 end")
i = c.stmts[0]
assert len(i.conds) == 2 and len(i.blocks) == 2 and i.else_block is not None

c = lang.parse("while true do step() end")
w = c.stmts[0]
assert isinstance(w, ast.While) and w.cond == ast.Bool(True)

c = lang.parse("local a, b = 1, 2")
assert c.stmts[0].names == ["a", "b"] and c.stmts[0].exprs == [ast.Num(1), ast.Num(2)]

c = lang.parse("local function pad2(n)\n  return n\nend")
f = c.stmts[0]
assert isinstance(f, ast.FuncDecl) and f.name == "pad2" and f.params == ["n"] and f.is_local
assert f.body == [ast.Return([ast.Name("n")])]

c = lang.parse("x = millis() - last  -- a comment\n")
a = c.stmts[0]
assert isinstance(a, ast.Assign) and a.targets == ["x"]

c = lang.parse("show(pad2(hour()) .. \" \" .. pad2(minute()))")
assert isinstance(c.stmts[0], ast.ExprStat)

# --- syntax errors carry line numbers ---
try:
    lang.parse("local = ")
    assert False, "expected LangError"
except lang.LangError as e:
    assert e.line == 1

try:
    lang.parse("local x = 1\nlocal = ")
    assert False, "expected LangError"
except lang.LangError as e:
    assert e.line == 2

# --- out-of-subset syntax is a clean rejection, not a crash ---
for src, what in [
    ("for i = 1, 10 do end", "for"),
    ("local t = {1, 2}", "table"),
    ("local s = x.y", "field"),
    ("x:method()", "method"),
    ("local f = function() end", "function expression"),
]:
    try:
        lang.parse(src)
        assert False, f"expected LangError for {what}"
    except lang.LangError as e:
        assert "not supported in the ring subset" in str(e), (what, str(e))

print("lang_parser_test: lexer+parser green")
