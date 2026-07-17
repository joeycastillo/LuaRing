"""The ring's Lua-subset compiler: lex -> parse -> check -> codegen -> .rbc.

Source files are real .lua; only the static/no-heap fragment is accepted
(the checker is the subset boundary). The .rbc format mirrors src/vm/rbc.h
byte for byte — change both sides together.
"""
from .lexer import LangError
from .parser import parse
from .check import check
from .codegen import compile_source as compile  # noqa: A001 - lang.compile is the API

__all__ = ["LangError", "parse", "check", "compile"]
