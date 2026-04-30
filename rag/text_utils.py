import re
import unicodedata

STOP_WORDS = frozenset({
    "the", "a", "an", "is", "are", "was", "were", "be", "been", "being",
    "have", "has", "had", "do", "does", "did", "will", "would", "shall",
    "should", "may", "might", "must", "can", "could", "about", "above",
    "after", "again", "against", "all", "also", "and", "any", "aren",
    "because", "before", "below", "between", "both", "but", "by", "com",
    "could", "did", "does", "don", "down", "each", "else", "ever", "few",
    "for", "from", "get", "got", "had", "has", "have", "her", "here",
    "hers", "herself", "him", "himself", "his", "how", "however", "http",
    "if", "in", "into", "its", "itself", "just", "let", "like", "make",
    "many", "me", "might", "more", "most", "much", "must", "my", "myself",
    "never", "no", "nor", "not", "now", "of", "off", "often", "on",
    "once", "only", "or", "other", "our", "ours", "ourselves", "out",
    "over", "own", "part", "per", "perhaps", "put", "quite", "rather",
    "re", "said", "same", "see", "seem", "she", "should", "show", "side",
    "since", "so", "some", "still", "such", "take", "than", "that", "the",
    "their", "them", "then", "there", "therefore", "these", "they", "this",
    "those", "though", "through", "to", "too", "under", "until", "up",
    "upon", "us", "use", "used", "using", "very", "want", "we", "well",
    "were", "what", "when", "where", "which", "while", "who", "whom",
    "why", "with", "within", "without", "work", "would", "www", "yet",
    "you", "your", "yours", "yourself", "page", "figure", "chapter",
    "section", "exercise", "example", "table", "see", "also", "note",
})

# ---------------------------------------------------------------------------
# Unicode -> clean ASCII mapping for PDF extraction noise
# ---------------------------------------------------------------------------
_UNICODE_MAP = {
    # Ligatures (the #1 source of "?" noise in PDFs)
    "\ufb00": "ff",   "\ufb01": "fi",   "\ufb02": "fl",
    "\ufb03": "ffi",  "\ufb04": "ffl",  "\ufb05": "st",
    "\ufb06": "st",

    # Math operators & relations
    "\u2212": "-",     "\u2013": "-",     "\u2014": "--",
    "\u2264": "<=",    "\u2265": ">=",    "\u2260": "!=",
    "\u2248": "~=",    "\u2261": "===",
    "\u2190": "<-",    "\u2192": "->",    "\u21d2": "=>",
    "\u00d7": "*",     "\u00b7": "*",     "\u2217": "*",
    "\u00f7": "/",     "\u2208": " in ",  "\u2209": " not in ",
    "\u2282": " subset ",   "\u2286": " subset= ",
    "\u222a": " union ",    "\u2229": " intersect ",
    "\u2205": "empty",      "\u221e": "infinity",
    "\u221a": "sqrt",       "\u2211": "sum",
    "\u220f": "product",    "\u222b": "integral",

    # Brackets / delimiters
    "\u2308": "ceil(",  "\u2309": ")",
    "\u230a": "floor(", "\u230b": ")",
    "\u27e8": "<",      "\u27e9": ">",
    "\u2018": "'",      "\u2019": "'",
    "\u201c": '"',      "\u201d": '"',
    "\u2026": "...",

    # Greek letters (common in CS / math texts)
    "\u03b1": "alpha",  "\u03b2": "beta",   "\u03b3": "gamma",
    "\u03b4": "delta",  "\u03b5": "epsilon", "\u03b6": "zeta",
    "\u03b7": "eta",    "\u03b8": "theta",  "\u03b9": "iota",
    "\u03ba": "kappa",  "\u03bb": "lambda", "\u03bc": "mu",
    "\u03bd": "nu",     "\u03be": "xi",     "\u03c0": "pi",
    "\u03c1": "rho",    "\u03c3": "sigma",  "\u03c4": "tau",
    "\u03c6": "phi",    "\u03c8": "psi",    "\u03c9": "omega",
    "\u0394": "Delta",  "\u0398": "Theta",  "\u03a3": "Sigma",
    "\u03a9": "Omega",  "\u03a6": "Phi",

    # Misc
    "\u00a0": " ",      # non-breaking space
    "\u200b": "",       # zero-width space
    "\u00b1": "+-",     # plus-minus
    "\u2032": "'",      # prime
    "\u2033": "''",     # double prime
}

# Build a single-pass translation table + regex for the multi-char keys
_TRANS_TABLE = str.maketrans({k: v for k, v in _UNICODE_MAP.items() if len(k) == 1})
_MULTI_CHAR_RE = re.compile(
    "|".join(re.escape(k) for k in _UNICODE_MAP if len(k) > 1)
) if any(len(k) > 1 for k in _UNICODE_MAP) else None


def clean_page_text(raw: str) -> str:
    """
    Remove PDF extraction noise from a page of text.

    Handles: broken ligatures, math symbols, hyphenated line-breaks,
    excessive whitespace, and stray control characters.
    """
    text = raw

    # 1. Apply explicit Unicode replacements (ligatures, math, Greek)
    text = text.translate(_TRANS_TABLE)
    if _MULTI_CHAR_RE:
        text = _MULTI_CHAR_RE.sub(lambda m: _UNICODE_MAP[m.group()], text)

    # 2. Normalize remaining Unicode to closest ASCII via NFKD decomposition
    #    e.g. "é" -> "e", "ñ" -> "n"
    text = unicodedata.normalize("NFKD", text)
    text = text.encode("ascii", errors="ignore").decode("ascii")

    # 3. Fix hyphenated words split across lines: "effi-\ncient" -> "efficient"
    text = re.sub(r"(\w)-\s*\n\s*(\w)", r"\1\2", text)

    # 4. Collapse runs of whitespace/blank-lines but keep paragraph structure
    text = re.sub(r"[ \t]+", " ", text)           # horizontal runs -> single space
    text = re.sub(r"\n{3,}", "\n\n", text)         # 3+ newlines -> double
    text = re.sub(r"(?<!\n)\n(?!\n)", " ", text)   # single newlines -> space (join lines)
    text = re.sub(r" {2,}", " ", text)             # clean up any double spaces

    # 5. Remove stray isolated symbols that are extraction artifacts
    text = re.sub(r"\s\?\s", " ", text)            # lone question marks (broken symbols)
    text = re.sub(r"\b[?\x00-\x08\x0e-\x1f]+\b", "", text)  # control chars

    return text.strip()


def tokenize(text):
    """Lowercase, extract alphanumeric tokens, remove stop words."""
    words = re.findall(r'[a-z][a-z0-9]{2,}', text.lower())
    return [w for w in words if w not in STOP_WORDS]


def escape_for_lsmql(text):
    """Escape a string so it can be safely placed inside LSMQL double-quotes."""
    text = text.replace('\\', '\\\\')
    text = text.replace('"', '\\"')
    text = text.replace('\n', '\\n')
    text = text.replace('\r', '\\r')
    text = text.replace('\t', '\\t')
    return text
