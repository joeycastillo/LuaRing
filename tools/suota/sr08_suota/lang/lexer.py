"""Hand-written lexer for the Lua subset."""
from collections import namedtuple


class LangError(Exception):
    """A compile-time rejection, always with a line number."""

    def __init__(self, msg, line):
        super().__init__(f"line {line}: {msg}")
        self.msg = msg
        self.line = line


def subset_error(construct, line):
    return LangError(f"not supported in the ring subset: {construct}", line)


# kind: 'name' | 'number' | 'string' | 'kw' | 'op' | 'eof'
# number tokens carry (value, is_float) so floats survive to the checker.
Token = namedtuple("Token", "kind value line")

KEYWORDS = {
    "local", "function", "if", "then", "elseif", "else", "while", "do",
    "end", "return", "and", "or", "not", "true", "false", "nil",
}

# Real Lua words with no meaning in the subset: reject at the word, since
# they can only ever appear as syntax we don't implement.
RESERVED = {"for", "repeat", "until", "break", "in", "goto"}

_TWO_CHAR = {"==", "~=", "<=", ">=", "//", ".."}
_ONE_CHAR = set("+-*/%<>=(),;{}[].:#")

_ESCAPES = {"n": "\n", "t": "\t", "r": "\r", "\\": "\\", '"': '"', "'": "'", "0": "\0"}


def lex(source):
    toks = []
    line = 1
    i = 0
    n = len(source)

    while i < n:
        c = source[i]

        if c == "\n":
            line += 1
            i += 1
            continue
        if c in " \t\r":
            i += 1
            continue

        # comments: -- to end of line, or --[[ ... ]] blocks
        if source.startswith("--", i):
            if source.startswith("--[[", i):
                end = source.find("]]", i + 4)
                if end < 0:
                    raise LangError("unterminated block comment", line)
                line += source.count("\n", i, end)
                i = end + 2
            else:
                nl = source.find("\n", i)
                i = n if nl < 0 else nl
            continue

        if c.isalpha() or c == "_":
            j = i
            while j < n and (source[j].isalnum() or source[j] == "_"):
                j += 1
            word = source[i:j]
            if word in RESERVED:
                raise subset_error(f"'{word}'", line)
            kind = "kw" if word in KEYWORDS else "name"
            toks.append(Token(kind, word, line))
            i = j
            continue

        if c.isdigit() or (c == "." and i + 1 < n and source[i + 1].isdigit()):
            i, tok = _lex_number(source, i, line)
            toks.append(tok)
            continue

        if c in "'\"":
            i, tok = _lex_string(source, i, line)
            toks.append(tok)
            continue

        two = source[i:i + 2]
        if two in _TWO_CHAR:
            toks.append(Token("op", two, line))
            i += 2
            continue
        if c in _ONE_CHAR:
            toks.append(Token("op", c, line))
            i += 1
            continue

        raise LangError(f"unexpected character {c!r}", line)

    toks.append(Token("eof", None, line))
    return toks


def _lex_number(source, i, line):
    n = len(source)
    if source.startswith(("0x", "0X"), i):
        j = i + 2
        while j < n and source[j] in "0123456789abcdefABCDEF":
            j += 1
        if j == i + 2:
            raise LangError("malformed hex number", line)
        return j, Token("number", (int(source[i:j], 16), False), line)

    j = i
    is_float = False
    while j < n and source[j].isdigit():
        j += 1
    # a '.' starts a fraction only when a digit follows ('..' is concat)
    if j < n and source[j] == "." and j + 1 < n and source[j + 1].isdigit():
        is_float = True
        j += 1
        while j < n and source[j].isdigit():
            j += 1
    if j < n and source[j] in "eE":
        k = j + 1
        if k < n and source[k] in "+-":
            k += 1
        if k < n and source[k].isdigit():
            is_float = True
            j = k
            while j < n and source[j].isdigit():
                j += 1
    text = source[i:j]
    value = float(text) if is_float else int(text)
    return j, Token("number", (value, is_float), line)


def _lex_string(source, i, line):
    quote = source[i]
    n = len(source)
    j = i + 1
    out = []
    while j < n:
        c = source[j]
        if c == quote:
            return j + 1, Token("string", "".join(out), line)
        if c == "\n":
            raise LangError("unterminated string", line)
        if c == "\\":
            if j + 1 >= n:
                break
            esc = source[j + 1]
            if esc not in _ESCAPES:
                raise LangError(f"unknown escape \\{esc}", line)
            out.append(_ESCAPES[esc])
            j += 2
            continue
        out.append(c)
        j += 1
    raise LangError("unterminated string", line)
