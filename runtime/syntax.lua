-- Built-in language definitions. Add your own with nn.syntax{...} in init.lua.
local S = nn.syntax

S {
  name = "c", extensions = { "c", "h" },
  keywords = { "if", "else", "for", "while", "do", "switch", "case", "default", "break", "continue",
    "return", "goto", "sizeof", "typedef", "struct", "union", "enum", "static", "extern", "const",
    "volatile", "register", "inline", "restrict", "_Generic", "_Static_assert", "_Alignof", "_Noreturn" },
  types = { "int", "char", "short", "long", "float", "double", "void", "signed", "unsigned", "bool",
    "size_t", "ssize_t", "int8_t", "int16_t", "int32_t", "int64_t", "uint8_t", "uint16_t", "uint32_t",
    "uint64_t", "intptr_t", "uintptr_t", "ptrdiff_t", "FILE", "_Bool" },
  constants = { "NULL", "true", "false", "EOF", "stdin", "stdout", "stderr" },
  line_comment = "//", block_comment = { "/*", "*/" }, preprocessor = "#", comment = "//",
}

S {
  name = "cpp", extensions = { "cpp", "cc", "cxx", "hpp", "hh", "hxx", "ino" },
  keywords = { "if", "else", "for", "while", "do", "switch", "case", "default", "break", "continue",
    "return", "goto", "sizeof", "typedef", "struct", "union", "enum", "static", "extern", "const",
    "volatile", "inline", "class", "public", "private", "protected", "virtual", "override", "final",
    "namespace", "using", "template", "typename", "new", "delete", "try", "catch", "throw", "this",
    "operator", "friend", "constexpr", "consteval", "noexcept", "decltype", "explicit", "mutable",
    "static_cast", "dynamic_cast", "reinterpret_cast", "const_cast", "co_await", "co_return", "co_yield",
    "concept", "requires", "export", "import", "module" },
  types = { "int", "char", "short", "long", "float", "double", "void", "signed", "unsigned", "bool",
    "auto", "size_t", "string", "vector", "map", "unordered_map", "set", "unique_ptr", "shared_ptr",
    "int8_t", "int16_t", "int32_t", "int64_t", "uint8_t", "uint16_t", "uint32_t", "uint64_t", "wchar_t" },
  constants = { "nullptr", "NULL", "true", "false" },
  line_comment = "//", block_comment = { "/*", "*/" }, preprocessor = "#", comment = "//",
}

S {
  name = "python", extensions = { "py", "pyw", "pyi" }, shebang = { "python" },
  keywords = { "and", "as", "assert", "async", "await", "break", "class", "continue", "def", "del",
    "elif", "else", "except", "finally", "for", "from", "global", "if", "import", "in", "is", "lambda",
    "nonlocal", "not", "or", "pass", "raise", "return", "try", "while", "with", "yield", "match", "case" },
  types = { "int", "float", "str", "bytes", "bool", "list", "dict", "set", "tuple", "object", "type",
    "complex", "frozenset", "bytearray" },
  constants = { "None", "True", "False", "self", "cls", "__name__", "__init__" },
  line_comment = "#", multiline_strings = { '"""', "'''" }, comment = "#",
}

S {
  name = "lua", extensions = { "lua" }, shebang = { "lua" },
  keywords = { "and", "break", "do", "else", "elseif", "end", "for", "function", "goto", "if", "in",
    "local", "not", "or", "repeat", "return", "then", "until", "while" },
  constants = { "nil", "true", "false", "self", "_G", "_ENV" },
  types = { "string", "table", "math", "io", "os", "coroutine", "utf8", "debug", "nn" },
  line_comment = "--", block_comment = { "--[[", "]]" }, comment = "--",
}

S {
  name = "javascript", extensions = { "js", "mjs", "cjs", "jsx" }, shebang = { "node" },
  keywords = { "break", "case", "catch", "class", "const", "continue", "debugger", "default", "delete",
    "do", "else", "export", "extends", "finally", "for", "function", "if", "import", "in", "instanceof",
    "let", "new", "return", "super", "switch", "this", "throw", "try", "typeof", "var", "void", "while",
    "with", "yield", "async", "await", "of", "static", "get", "set", "from" },
  constants = { "true", "false", "null", "undefined", "NaN", "Infinity" },
  types = { "Array", "Object", "String", "Number", "Boolean", "Promise", "Map", "Set", "Date", "RegExp", "Error", "JSON", "Math" },
  line_comment = "//", block_comment = { "/*", "*/" }, strings = "\"'`", comment = "//",
}

S {
  name = "typescript", extensions = { "ts", "tsx", "mts", "cts" },
  keywords = { "break", "case", "catch", "class", "const", "continue", "debugger", "default", "delete",
    "do", "else", "export", "extends", "finally", "for", "function", "if", "import", "in", "instanceof",
    "let", "new", "return", "super", "switch", "this", "throw", "try", "typeof", "var", "void", "while",
    "with", "yield", "async", "await", "of", "static", "get", "set", "from", "interface", "type", "enum",
    "implements", "namespace", "declare", "abstract", "readonly", "private", "public", "protected", "as",
    "keyof", "infer", "is", "satisfies" },
  constants = { "true", "false", "null", "undefined", "NaN", "Infinity" },
  types = { "string", "number", "boolean", "any", "unknown", "never", "object", "symbol", "bigint",
    "Array", "Promise", "Record", "Partial", "Readonly", "Map", "Set" },
  line_comment = "//", block_comment = { "/*", "*/" }, strings = "\"'`", comment = "//",
}

S {
  name = "rust", extensions = { "rs" },
  keywords = { "as", "async", "await", "break", "const", "continue", "crate", "dyn", "else", "enum",
    "extern", "fn", "for", "if", "impl", "in", "let", "loop", "match", "mod", "move", "mut", "pub",
    "ref", "return", "static", "struct", "super", "trait", "type", "unsafe", "use", "where", "while", "macro_rules" },
  types = { "i8", "i16", "i32", "i64", "i128", "isize", "u8", "u16", "u32", "u64", "u128", "usize",
    "f32", "f64", "bool", "char", "str", "String", "Vec", "Option", "Result", "Box", "Rc", "Arc", "Self", "HashMap" },
  constants = { "true", "false", "None", "Some", "Ok", "Err", "self" },
  line_comment = "//", block_comment = { "/*", "*/" }, strings = "\"", comment = "//",
}

S {
  name = "go", extensions = { "go" },
  keywords = { "break", "case", "chan", "const", "continue", "default", "defer", "else", "fallthrough",
    "for", "func", "go", "goto", "if", "import", "interface", "map", "package", "range", "return",
    "select", "struct", "switch", "type", "var" },
  types = { "bool", "byte", "complex64", "complex128", "error", "float32", "float64", "int", "int8",
    "int16", "int32", "int64", "rune", "string", "uint", "uint8", "uint16", "uint32", "uint64", "uintptr", "any" },
  constants = { "true", "false", "nil", "iota" },
  line_comment = "//", block_comment = { "/*", "*/" }, strings = "\"'`", comment = "//",
}

S {
  name = "sh", extensions = { "sh", "bash", "zsh" }, filenames = { ".bashrc", ".zshrc", ".profile", ".bash_profile" },
  shebang = { "sh", "bash", "zsh" },
  keywords = { "if", "then", "else", "elif", "fi", "for", "while", "until", "do", "done", "case", "esac",
    "in", "function", "return", "local", "export", "readonly", "declare", "select", "break", "continue", "exit", "source" },
  constants = { "true", "false" },
  types = { "echo", "printf", "cd", "test", "read", "set", "unset", "shift", "eval", "exec", "trap" },
  line_comment = "#", comment = "#", functions = false,
}

S {
  name = "json", extensions = { "json", "jsonc" },
  constants = { "true", "false", "null" },
  line_comment = "//", strings = "\"", functions = false, comment = "//",
}

S {
  name = "yaml", extensions = { "yaml", "yml" },
  constants = { "true", "false", "null", "yes", "no", "on", "off" },
  line_comment = "#", functions = false, comment = "#",
}

S {
  name = "toml", extensions = { "toml" },
  constants = { "true", "false" },
  line_comment = "#", functions = false, comment = "#", multiline_strings = { '"""', "'''" },
}

S {
  name = "make", filenames = { "Makefile", "makefile", "GNUmakefile" }, extensions = { "mk", "mak" },
  keywords = { "ifeq", "ifneq", "ifdef", "ifndef", "else", "endif", "include", "define", "endef", "export", "override" },
  types = { ".PHONY", "$@", "$<", "$^" },
  line_comment = "#", functions = false, strings = "", comment = "#",
}

S {
  name = "html", extensions = { "html", "htm", "xml", "svg" },
  block_comment = { "<!--", "-->" }, strings = "\"'", functions = false, numbers = false,
}

S {
  name = "css", extensions = { "css", "scss", "less" },
  keywords = { "important", "media", "import", "keyframes", "font-face", "supports" },
  block_comment = { "/*", "*/" }, strings = "\"'", functions = true,
}

S {
  name = "java", extensions = { "java", "kt" },
  keywords = { "abstract", "assert", "break", "case", "catch", "class", "continue", "default", "do",
    "else", "enum", "extends", "final", "finally", "for", "if", "implements", "import", "instanceof",
    "interface", "native", "new", "package", "private", "protected", "public", "return", "static",
    "super", "switch", "synchronized", "this", "throw", "throws", "try", "var", "void", "while",
    "fun", "val", "when", "object", "record", "sealed", "permits" },
  types = { "boolean", "byte", "char", "double", "float", "int", "long", "short", "String", "Integer", "List", "Map" },
  constants = { "true", "false", "null" },
  line_comment = "//", block_comment = { "/*", "*/" }, comment = "//",
}

S {
  name = "sql", extensions = { "sql" },
  keywords = { "select", "from", "where", "insert", "into", "values", "update", "set", "delete", "create",
    "table", "drop", "alter", "index", "join", "left", "right", "inner", "outer", "on", "group", "by",
    "order", "having", "limit", "and", "or", "not", "null", "as", "distinct", "union", "primary", "key",
    "SELECT", "FROM", "WHERE", "INSERT", "INTO", "VALUES", "UPDATE", "SET", "DELETE", "CREATE", "TABLE",
    "DROP", "ALTER", "INDEX", "JOIN", "LEFT", "RIGHT", "INNER", "OUTER", "ON", "GROUP", "BY", "ORDER",
    "HAVING", "LIMIT", "AND", "OR", "NOT", "NULL", "AS", "DISTINCT", "UNION", "PRIMARY", "KEY" },
  types = { "int", "integer", "text", "varchar", "boolean", "real", "blob", "INT", "INTEGER", "TEXT", "VARCHAR", "BOOLEAN", "REAL" },
  line_comment = "--", block_comment = { "/*", "*/" }, comment = "--",
}

S {
  name = "ruby", extensions = { "rb" }, shebang = { "ruby" },
  keywords = { "def", "end", "if", "elsif", "else", "unless", "while", "until", "for", "in", "do",
    "return", "class", "module", "begin", "rescue", "ensure", "yield", "then", "case", "when", "require", "attr_accessor" },
  constants = { "nil", "true", "false", "self" },
  line_comment = "#", comment = "#",
}

S {
  name = "markdown", extensions = { "md", "markdown" },
  block_comment = { "```", "```" }, strings = "`", numbers = false, functions = false,
}

S {
  name = "diff", extensions = { "diff", "patch" },
  line_comment = "-", strings = "", numbers = false, functions = false,
}

S {
  name = "dockerfile", filenames = { "Dockerfile", "Containerfile" },
  keywords = { "FROM", "RUN", "CMD", "LABEL", "EXPOSE", "ENV", "ADD", "COPY", "ENTRYPOINT", "VOLUME",
    "USER", "WORKDIR", "ARG", "ONBUILD", "STOPSIGNAL", "HEALTHCHECK", "SHELL", "AS" },
  line_comment = "#", functions = false, comment = "#",
}
