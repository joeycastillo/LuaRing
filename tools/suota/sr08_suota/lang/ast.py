"""AST nodes for the Lua subset. `line` rides along for diagnostics but
never takes part in equality, so tests compare shapes plainly."""
from dataclasses import dataclass, field
from typing import Optional, Union


def _line():
    return field(default=0, compare=False)


@dataclass
class Node:
    pass


# -- expressions ------------------------------------------------------

@dataclass
class Num(Node):
    value: Union[int, float]
    is_float: bool = False          # floats parse, the checker rejects them
    line: int = _line()


@dataclass
class Str(Node):
    value: str
    line: int = _line()


@dataclass
class Bool(Node):
    value: bool
    line: int = _line()


@dataclass
class Nil(Node):
    line: int = _line()


@dataclass
class Name(Node):
    ident: str
    line: int = _line()


@dataclass
class Call(Node):
    name: str                        # calls are by name only in the subset
    args: list
    line: int = _line()


@dataclass
class BinOp(Node):
    op: str
    lhs: Node
    rhs: Node
    line: int = _line()


@dataclass
class UnOp(Node):
    op: str                          # 'not' | '-'
    operand: Node
    line: int = _line()


# -- statements -------------------------------------------------------

@dataclass
class Local(Node):
    names: list
    exprs: list
    line: int = _line()


@dataclass
class Assign(Node):
    targets: list                    # names only — no table fields
    exprs: list
    line: int = _line()


@dataclass
class If(Node):
    conds: list                      # one per if/elseif arm
    blocks: list
    else_block: Optional[list]
    line: int = _line()


@dataclass
class While(Node):
    cond: Node
    body: list
    line: int = _line()


@dataclass
class FuncDecl(Node):
    name: str
    params: list
    body: list
    is_local: bool
    line: int = _line()


@dataclass
class Return(Node):
    exprs: list
    line: int = _line()


@dataclass
class ExprStat(Node):
    call: Call
    line: int = _line()


@dataclass
class Chunk(Node):
    stmts: list
    line: int = _line()
