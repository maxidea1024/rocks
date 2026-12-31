#include <ToolElements/Code/CodeLanguage.h>

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <ToolElements/Code/CFamilyTokenizer.h>
#include <ToolElements/Code/HlslTokenizer.h>
#include <ToolElements/Code/JsonTokenizer.h>
#include <ToolElements/Code/YamlTokenizer.h>

namespace rocks::ui {

namespace {

constexpr StringView CppKeywords[] = {"alignas",
                                      "alignof",
                                      "asm",
                                      "auto",
                                      "break",
                                      "case",
                                      "catch",
                                      "class",
                                      "co_await",
                                      "co_return",
                                      "co_yield",
                                      "concept",
                                      "const",
                                      "const_cast",
                                      "consteval",
                                      "constexpr",
                                      "constinit",
                                      "continue",
                                      "decltype",
                                      "default",
                                      "delete",
                                      "do",
                                      "dynamic_cast",
                                      "else",
                                      "enum",
                                      "explicit",
                                      "export",
                                      "extern",
                                      "false",
                                      "final",
                                      "for",
                                      "friend",
                                      "goto",
                                      "if",
                                      "inline",
                                      "mutable",
                                      "namespace",
                                      "new",
                                      "noexcept",
                                      "nullptr",
                                      "operator",
                                      "override",
                                      "private",
                                      "protected",
                                      "public",
                                      "register",
                                      "reinterpret_cast",
                                      "requires",
                                      "return",
                                      "sizeof",
                                      "static",
                                      "static_assert",
                                      "static_cast",
                                      "struct",
                                      "switch",
                                      "template",
                                      "this",
                                      "thread_local",
                                      "throw",
                                      "true",
                                      "try",
                                      "typedef",
                                      "typeid",
                                      "typename",
                                      "union",
                                      "using",
                                      "virtual",
                                      "volatile",
                                      "while"};

constexpr StringView CppTypes[] = {
    "bool",     "char",       "char8_t", "char16_t", "char32_t", "double",    "float",
    "int",      "long",       "short",   "signed",   "unsigned", "void",      "wchar_t",
    "size_t",   "int8_t",     "int16_t", "int32_t",  "int64_t",  "uint8_t",   "uint16_t",
    "uint32_t", "uint64_t",   "int8",    "int16",    "int32",    "int64",     "uint8",
    "uint16",   "uint32",     "uint64",  "usize",    "Vec2",     "Vec3",      "Vec4",
    "Quat",     "StringView", "String",  "Array",    "Result",   "SharedPtr", "WeakPtr"};

constexpr StringView CSharpKeywords[] = {
    "abstract",  "as",      "async",     "await",     "base",     "break",      "case",
    "catch",     "checked", "class",     "const",     "continue", "default",    "delegate",
    "do",        "else",    "enum",      "event",     "explicit", "extern",     "false",
    "finally",   "fixed",   "for",       "foreach",   "get",      "goto",       "if",
    "implicit",  "in",      "init",      "interface", "internal", "is",         "lock",
    "namespace", "new",     "null",      "operator",  "out",      "override",   "params",
    "partial",   "private", "protected", "public",    "readonly", "record",     "ref",
    "required",  "return",  "sealed",    "set",       "sizeof",   "stackalloc", "static",
    "struct",    "switch",  "this",      "throw",     "true",     "try",        "typeof",
    "unchecked", "unsafe",  "using",     "value",     "var",      "virtual",    "volatile",
    "when",      "where",   "while",     "with",      "yield"};

constexpr StringView CSharpTypes[] = {
    "bool",  "byte",   "char",  "decimal", "double",     "dynamic", "float",  "int",
    "long",  "nint",   "nuint", "object",  "sbyte",      "short",   "string", "uint",
    "ulong", "ushort", "void",  "List",    "Dictionary", "Task",    "Span",   "ReadOnlySpan"};

using MadeTokenizer = Result<SharedPtr<const CodeTokenizer>>;

template <usize Count>
bool IsAnyOf(StringView language, const StringView (&names)[Count]) noexcept {
    for (const StringView name : names) {
        if (EqualsIgnoringAsciiCase(language, name)) {
            return true;
        }
    }

    return false;
}

MadeTokenizer MakeCFamily(Allocator& allocator, const CFamilyTokenizer::Args& args) noexcept {
    auto made = SharedPtr<CFamilyTokenizer>::TryMake(allocator, allocator);
    if (!made) {
        return MadeTokenizer::Failure(made.Error());
    }

    if (auto ready = made.Value()->Initialize(args); !ready) {
        return MadeTokenizer::Failure(ready.Error());
    }

    return MadeTokenizer::Success(SharedPtr<const CodeTokenizer>(Move(made.Value())));
}

} // namespace

Result<SharedPtr<const CodeTokenizer>> MakeCodeTokenizer(Allocator& allocator,
                                                         StringView language) noexcept {
    if (IsAnyOf(language, {"json", "jsonc", "json5"})) {
        return MakeJsonTokenizer(allocator);
    }

    if (IsAnyOf(language, {"yaml", "yml"})) {
        return MakeYamlTokenizer(allocator);
    }

    if (IsAnyOf(language, {"hlsl"})) {
        return MakeHlslTokenizer(allocator);
    }

    if (IsAnyOf(language, {"c", "h", "cpp", "hpp", "c++"})) {
        return MakeCFamily(allocator, {.keywords = CppKeywords, .types = CppTypes});
    }

    if (IsAnyOf(language, {"cs", "csharp", "c#"})) {
        return MakeCFamily(allocator, {.keywords = CSharpKeywords, .types = CSharpTypes});
    }

    return MadeTokenizer::Success({});
}

} // namespace rocks::ui
