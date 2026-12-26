#include <TestSupport/Test.h>
#include <Core/Text/String.h>
#include <Localization/TextMemory.h>
#include <Localization/Loc.h>
#include <Localization/TextKey.h>
#include <LocalizationTools/CodeTextScan.h>

// C++ 코드 문구 lexer(Docs/Design/Localization 7.3절 "LZ3h 구현 규칙", 10.3절 "C++ lexer"):
// 건너뛰는 곳, 다른 이름·선언, 리터럴 열·이스케이프·LocInfo, 오류와 위치.
using namespace rocks;

namespace code_text_scan_tests_file {

namespace {

CodeTextScanResult Scan(StringView text) {
    CodeTextScanResult result;
    CHECK(ScanCodeTexts(text, result));
    return result;
}

// prefix + count개의 filler + suffix다.
String Repeat(StringView prefix, StringView filler, usize count, StringView suffix) {
    String text(TextAllocator());
    CHECK(text.TryAssign(prefix));
    for (usize index = 0; index < count; ++index) {
        CHECK(text.TryAppend(filler));
    }

    CHECK(text.TryAppend(suffix));
    return text;
}

// 오류 하나뿐이고 위치·메시지 앞부분이 맞는지 본다.
void CheckSingleError(StringView text, uint32 line, uint32 column, StringView message) {
    const CodeTextScanResult result = Scan(text);
    CHECK(result.texts.IsEmpty());
    CHECK(result.errors.Size() == 1);
    if (result.errors.Size() != 1) {
        return;
    }

    CHECK(result.errors[0].line == line);
    CHECK(result.errors[0].column == column);
    CHECK(result.errors[0].message.View().StartsWith(message, StringComparison::CaseSensitive));
}

} // namespace

TEST(CodeTextScan_FindsLocWithPosition) {
    const CodeTextScanResult result =
        Scan("void F() {\n    menu.Add(Loc(\"Transform.Copy\", \"Copy\"));\n}\n");
    CHECK(result.errors.IsEmpty());
    CHECK(result.texts.Size() == 1);
    if (result.texts.Size() != 1) {
        return;
    }

    const ScannedCodeText& text = result.texts[0];
    CHECK(text.kind == ScannedCodeTextKind::Loc);
    CHECK(text.key.View() == "Transform.Copy");
    CHECK(text.source.View() == "Copy");
    CHECK(text.note.View().IsEmpty());
    CHECK(text.maxChars == 0);
    CHECK(text.line == 2);
    CHECK(text.column == 14);
}

TEST(CodeTextScan_SkipsCommentsStringsAndRawStrings) {
    const CodeTextScanResult result = Scan("// Loc(\"A.B\", \"x\")\n"
                                           "/* Loc(\"A.B\", \"x\")\n   Loc(\"A.B\", \"x\") */\n"
                                           "auto s = \"Loc(\\\"A.B\\\", \\\"x\\\")\";\n"
                                           "char c = '\"'; char d = '\\'';\n"
                                           "auto r = R\"x(Loc(\"A.B\", \"y\") )\" )x\";\n"
                                           "auto w = u8R\"(Loc(\"A.B\", \"z\"))\";\n"
                                           "auto t = Loc(\"A.Last\", \"Last\");\n");
    CHECK(result.errors.IsEmpty());
    CHECK(result.texts.Size() == 1);
    if (result.texts.Size() == 1) {
        CHECK(result.texts[0].key.View() == "A.Last");
        CHECK(result.texts[0].line == 8);
    }
}

TEST(CodeTextScan_DigitSeparatorsDoNotStartCharLiterals) {
    const CodeTextScanResult result =
        Scan("int n = 1'000'000; double d = 1.5e+3; auto x = Loc(\"A.B\", \"Ok\");\n");
    CHECK(result.errors.IsEmpty());
    CHECK(result.texts.Size() == 1);
}

TEST(CodeTextScan_SkipsPreprocessorLines) {
    const CodeTextScanResult result = Scan("#include <Localization/Loc.h>\n"
                                           "  #  if defined(Loc)\n"
                                           "#pragma message(\"Loc(\\\"A.B\\\")\")\n"
                                           "#endif\n"
                                           "#error don't use Loc(\n"
                                           "auto x = Loc(\"A.B\", \"Ok\");\n");
    CHECK(result.errors.IsEmpty());
    CHECK(result.texts.Size() == 1);
    if (result.texts.Size() == 1) {
        CHECK(result.texts[0].line == 6);
    }
}

TEST(CodeTextScan_LocInsideMacroDefinitionIsAnError) {
    CheckSingleError("#define TEXT_OF(x) Loc(\"A.B\", x)\n", 1, 20,
                     "Loc inside a macro definition");
    CheckSingleError("#define TEXT_OF \\\n    Invariant(\"x\")\nint y;\n", 2, 5,
                     "Invariant inside a macro definition");

    // 매크로 이름(`Loc_H`·`Loc(k, s)`)이나 `Loc` 뒤 `(`가 아니면 오류가 아니다.
    const CodeTextScanResult names =
        Scan("#define USE_LOC Loc\n#define Loc_H 1\n#define Loc(k, s) Make(k, s)\n");
    CHECK(names.errors.IsEmpty());

    // CRLF 이어짐과 BOM 뒤 첫 줄의 전처리 줄.
    CheckSingleError("#define TEXT_OF \\\r\n  Loc(\"A.B\", \"x\")\r\n", 2, 3,
                     "Loc inside a macro definition");
    CheckSingleError("\xEF\xBB\xBF#define T Loc(\"A.B\", x)\n", 1, 11,
                     "Loc inside a macro definition");
}

TEST(CodeTextScan_IgnoresOtherNames) {
    const CodeTextScanResult result = Scan("obj.Loc(\"A.B\", \"x\");\n"
                                           "ptr->Loc(\"A.B\", \"x\");\n"
                                           "other::Loc(\"A.B\", \"x\");\n"
                                           "Text::Invariant(\"x\");\n"
                                           "using rocks::Loc;\n"
                                           "rocks::Loc(\"A.Qualified\", \"q\");\n"
                                           "::rocks::Invariant(\"global\");\n");
    CHECK(result.errors.IsEmpty());
    CHECK(result.texts.Size() == 2);
    if (result.texts.Size() == 2) {
        CHECK(result.texts[0].key.View() == "A.Qualified");
        CHECK(result.texts[1].kind == ScannedCodeTextKind::Invariant);
        CHECK(result.texts[1].source.View() == "global");
        CHECK(result.texts[1].key.View().IsEmpty());
    }
}

TEST(CodeTextScan_SkipsDeclarationsButReadsReturn) {
    const CodeTextScanResult result =
        Scan("template <usize K, usize S>\n"
             "consteval TextLiteral Loc(const char (&key)[K], const char (&source)[S],\n"
             "                          LocInfo info = {});\n"
             "friend consteval TextLiteral Invariant(const char (&source)[S]);\n"
             "std::array<int, 2> Loc(int value);\n"
             "TextLiteral F() { return Loc(\"A.Returned\", \"r\"); }\n"
             "TextLiteral G(bool b) { if (b) { return Invariant(\"i\"); } else return "
             "Loc(\"A.Else\", \"e\"); }\n");
    CHECK(result.errors.IsEmpty());
    CHECK(result.texts.Size() == 3);
    if (result.texts.Size() == 3) {
        CHECK(result.texts[0].key.View() == "A.Returned");
        CHECK(result.texts[1].source.View() == "i");
        CHECK(result.texts[2].key.View() == "A.Else");
    }
}

TEST(CodeTextScan_ConcatenatesNeighborLiterals) {
    const CodeTextScanResult result = Scan("Loc(\"A.\" \"B\",\n"
                                           "    \"Hello, \" R\"d(wor\"ld)d\"\n"
                                           "    // between\n"
                                           "    \"!\");\n");
    CHECK(result.errors.IsEmpty());
    CHECK(result.texts.Size() == 1);
    if (result.texts.Size() == 1) {
        CHECK(result.texts[0].key.View() == "A.B");
        CHECK(result.texts[0].source.View() == "Hello, wor\"ld!");
    }
}

TEST(CodeTextScan_DecodesEscapes) {
    const CodeTextScanResult result = Scan(
        "Loc(\"A.B\", \"q\\\" b\\\\ n\\n t\\t x\\x41 o\\101 \\? \\' u\\u00e9 U\\U0001F600\");");
    CHECK(result.errors.IsEmpty());
    CHECK(result.texts.Size() == 1);
    if (result.texts.Size() == 1) {
        CHECK(result.texts[0].source.View() ==
              "q\" b\\ n\n t\t xA oA ? ' u\xC3\xA9 U\xF0\x9F\x98\x80");
    }
}

TEST(CodeTextScan_RawStringKeepsLineBreaksWithoutCarriageReturns) {
    const CodeTextScanResult result =
        Scan("Loc(\"A.B\", R\"(one\r\ntwo)\");\r\nauto x = Loc(\"A.C\", \"c\");\r\n");
    CHECK(result.errors.IsEmpty());
    CHECK(result.texts.Size() == 2);
    if (result.texts.Size() == 2) {
        CHECK(result.texts[0].source.View() == "one\ntwo");
        CHECK(result.texts[1].line == 3);
        CHECK(result.texts[1].column == 10);
    }
}

TEST(CodeTextScan_ReadsLocInfo) {
    const CodeTextScanResult result =
        Scan("Loc(\"A.One\", \"One\", {.note = \"Verb.\" \" Opens.\", .maxChars = 0x10});\n"
             "Loc(\"A.Two\", \"Two\", LocInfo{.maxChars = 1'0u});\n"
             "Loc(\"A.Three\", \"Three\", rocks::LocInfo{});\n"
             "Loc(\"A.Four\", \"Four\", {.note = \"only\",});\n"
             "Loc(\"A.Five\", \"Five\", {.maxChars = 010});\n");
    CHECK(result.errors.IsEmpty());
    CHECK(result.texts.Size() == 5);
    if (result.texts.Size() != 5) {
        return;
    }

    CHECK(result.texts[0].note.View() == "Verb. Opens.");
    CHECK(result.texts[0].maxChars == 16);
    CHECK(result.texts[1].note.View().IsEmpty());
    CHECK(result.texts[1].maxChars == 10);
    CHECK(result.texts[2].maxChars == 0);
    CHECK(result.texts[3].note.View() == "only");
    CHECK(result.texts[4].maxChars == 8);
}

// 빌드 규칙(C#)의 묶음 문구다(6.6절): 이름 붙은 인자, C#의 보간 문자열과 주석을 지나간다.
TEST(CodeTextScan_ReadsBuildRules) {
    const CodeTextScanResult result = Scan(
        "using static Rocks.Build.PackageText;\n"
        "/// <summary>Loc(\"A.No\", \"no\")</summary>\n"
        "PrivateDefines = [$\"GL={(openGl ? 1 : 0)}\", $\"X={(a ? \"b\" : \"c\")}\"],\n"
        "PackageText name = Loc(\"A.Name\", \"Name\", note: \"Under the icon.\", maxChars: 12);\n"
        "new IosPackage(\"com.a.b\", DisplayName: name, Usage: Loc(\"A.Use\", \"Use\"))\n"
        "Loc(\"A.Max\", \"Max\", maxChars: 5);\n");
    CHECK(result.errors.IsEmpty());
    CHECK(result.texts.Size() == 3);
    if (result.texts.Size() == 3) {
        CHECK(result.texts[0].key.View() == "A.Name");
        CHECK(result.texts[0].note.View() == "Under the icon.");
        CHECK(result.texts[0].maxChars == 12);
        CHECK(result.texts[1].key.View() == "A.Use");
        CHECK(result.texts[2].maxChars == 5);
    }

    // 식 본문·switch 식·람다의 `=>` 뒤와 한정한 이름이다. 다른 타입의 Loc은 아니다.
    const CodeTextScanResult arrows =
        Scan("static PackageText AppName => Loc(\"B.Arrow\", \"Arrow\");\n"
             "name = platform switch { NativePlatform.IOS => Loc(\"B.Switch\", \"Switch\") };\n"
             "PackageText a = PackageText.Loc(\"B.Type\", \"Type\");\n"
             "PackageText b = Rocks.Build.PackageText.Loc(\"B.Full\", \"Full\");\n"
             "Other.Loc(\"B.No\", \"No\");\n");
    CHECK(arrows.errors.IsEmpty());
    CHECK(arrows.texts.Size() == 4);
    if (arrows.texts.Size() == 4) {
        CHECK(arrows.texts[0].key.View() == "B.Arrow");
        CHECK(arrows.texts[1].key.View() == "B.Switch");
        CHECK(arrows.texts[2].key.View() == "B.Type");
        CHECK(arrows.texts[3].key.View() == "B.Full");
    }

    CheckSingleError("Loc(\"A.B\", \"S\", note: \"a\", note: \"b\");", 1, 28,
                     "LocInfo field note appears twice");
    CheckSingleError("Loc(\"A.B\", \"S\", note: text);", 1, 23,
                     "LocInfo note of Loc is not a string literal");
    CheckSingleError("Loc(\"A.B\", \"S\", maxChars: 5, hint: 1);", 1, 30,
                     "unknown LocInfo field of Loc");
    CheckSingleError("Loc(\"A.B\", \"S\", note = \"a\");", 1, 22, "expected ':'");
}

TEST(CodeTextScan_NonLiteralArgumentsAreErrors) {
    CheckSingleError("auto t = Loc(kKey, \"S\");", 1, 14,
                     "argument 1 (key) of Loc is not a string literal");
    CheckSingleError("auto t = Loc(\"A.B\", source);", 1, 21,
                     "argument 2 (source) of Loc is not a string literal");
    CheckSingleError("auto t = Loc(u8\"A.B\", \"S\");", 1, 14,
                     "argument 1 (key) of Loc is not a plain string literal");
    CheckSingleError("auto t = Loc(\"A.B\", \"S\"_sv);", 1, 21,
                     "argument 2 (source) of Loc is not a plain string literal");
    CheckSingleError("auto t = Invariant(text);", 1, 20,
                     "argument 1 (source) of Invariant is not a string literal");
    CheckSingleError("auto t = Loc(\"A.B\", \"S\", info);", 1, 26,
                     "argument 3 of Loc is not a LocInfo initializer");
    CheckSingleError("auto t = Loc(\"A.B\", \"S\", {\"n\", 3});", 1, 27,
                     "LocInfo of Loc must use designated initializers");
    CheckSingleError("auto t = Loc(\"A.B\", \"S\", {.hint = \"n\"});", 1, 28,
                     "unknown LocInfo field of Loc");
    CheckSingleError("auto t = Loc(\"A.B\", \"S\", {.note = \"a\", .note = \"b\"});", 1, 41,
                     "LocInfo field note appears twice");
    CheckSingleError("auto t = Loc(\"A.B\", \"S\", {.note = kNote});", 1, 35,
                     "LocInfo note of Loc is not a string literal");
    CheckSingleError("auto t = Loc(\"A.B\", \"S\", {.maxChars = kMax});", 1, 39,
                     "LocInfo maxChars of Loc is not an integer literal");
    CheckSingleError("auto t = Loc(\"A.B\", \"S\" + 1);", 1, 25, "expected ')' to close the call");
    CheckSingleError("auto t = Loc(\"A.B\", \"S\"", 1, 10, "the Loc call is not closed");
}

TEST(CodeTextScan_ValueChecksMatchCompileTimeRules) {
    CheckSingleError("Loc(\"A..B\", \"S\");", 1, 5, "the key is not a valid text key");
    CheckSingleError("Loc(\"A.B\", \"\");", 1, 12, "the source text is empty");
    CheckSingleError("Loc(\"A.B\", \"a\\0b\");", 1, 12, "the source text contains NUL");
    CheckSingleError("Loc(\"A.B\", \"a\\xff\");", 1, 12, "the source text is not valid UTF-8");
    CheckSingleError("Loc(\"A.B\", \"{Name\");", 1, 12, "the source text has a format error");
    CheckSingleError("Loc(\"A.B\", \"Hello\", {.maxChars = 3});", 1, 34,
                     "the source text has 5 characters, more than maxChars 3");
    CheckSingleError("Loc(\"A.B\", \"S\", {.maxChars = 4097});", 1, 30,
                     "LocInfo maxChars of Loc is larger than 4096");
    CheckSingleError("Loc(\"A.B\", \"S\", {.note = \"\\xc3\"});", 1, 26,
                     "the LocInfo note is not valid UTF-8");
    CheckSingleError("Loc(\"A.B\", \"S\", {.note = \"a\\0\"});", 1, 26,
                     "the LocInfo note contains NUL");
    CheckSingleError("Loc(\"A.B\", \"\\x\");", 1, 12, "the \\x escape has no hexadecimal digits");
    CheckSingleError("Loc(\"A.B\", \"\\x100\");", 1, 12, "the \\x escape is larger than 0xff");
    CheckSingleError("Loc(\"A.B\", \"\\uD800\");", 1, 12,
                     "the \\u escape is not a Unicode scalar value");
    CheckSingleError("Loc(\"A.B\", \"\\u12\");", 1, 12,
                     "the \\u escape needs 4 hexadecimal digits");
    CheckSingleError("Loc(\"A.B\", \"\\q\");", 1, 12, "unknown escape sequence '\\q'");

    // Invariant은 서식 문법을 보지 않는다(글자 그대로 — 5.2절).
    const CodeTextScanResult invariant = Scan("Invariant(\"{Name\");");
    CHECK(invariant.errors.IsEmpty());
    CHECK(invariant.texts.Size() == 1);
}

TEST(CodeTextScan_LengthLimitsAreErrors) {
    const String note =
        Repeat("Loc(\"A.B\", \"S\", {.note = \"", "n", MaxTextNoteBytes + 1, "\"});");
    CheckSingleError(note.View(), 1, 26, "the LocInfo note is longer than 512 bytes");
    const String source = Repeat("Loc(\"A.B\", \"", "s", MaxTextLiteralBytes + 1, "\");");
    CheckSingleError(source.View(), 1, 12, "the source text is longer than 4096 bytes");
    const String key = Repeat("Loc(\"A.", "k", MaxTextKeyBytes - 1, "\", \"S\");");
    CheckSingleError(key.View(), 1, 5, "the key is not a valid text key");

    // 한도 그대로는 받는다.
    const String longest = Repeat("Loc(\"A.", "k", MaxTextKeyBytes - 2, "\", \"S\");");
    const CodeTextScanResult fits = Scan(longest.View());
    CHECK(fits.errors.IsEmpty());
    CHECK(fits.texts.Size() == 1);
}

TEST(CodeTextScan_EndOfFileInsideTokensIsSafe) {
    const StringView quiet[] = {"/* Loc(\"A.B\", \"x\")",
                                "auto s = \"Loc(",
                                "char c = 'L",
                                "auto r = R\"abc",
                                "auto r = R\"x(Loc(\"A.B\", \"y\")",
                                "int x; \\",
                                "auto t = Loc",
                                "Loc",
                                ""};
    for (const StringView text : quiet) {
        const CodeTextScanResult result = Scan(text);
        CHECK(result.errors.IsEmpty());
        CHECK(result.texts.IsEmpty());
    }

    CheckSingleError("auto t = Loc(", 1, 10, "the Loc call is not closed");
    CheckSingleError("Loc(\"A.B\", \"open", 1, 12,
                     "argument 2 (source) of Loc is not a closed string literal");
}

TEST(CodeTextScan_LineContinuations) {
    const CodeTextScanResult code = Scan("int a = 1; \\\nauto t = Loc(\"A.B\", \"x\");\n");
    CHECK(code.errors.IsEmpty());
    CHECK(code.texts.Size() == 1);
    if (code.texts.Size() == 1) {
        CHECK(code.texts[0].line == 2);
    }

    const CodeTextScanResult literal = Scan("Loc(\"A.B\", \"a\\\nb\");\nLoc(\"A.C\", \"c\");\n");
    CHECK(literal.errors.IsEmpty());
    CHECK(literal.texts.Size() == 2);
    if (literal.texts.Size() == 2) {
        CHECK(literal.texts[0].source.View() == "ab");
        CHECK(literal.texts[1].line == 3);
    }

    // `\`로 끝나는 줄 주석은 다음 줄도 주석이다.
    const CodeTextScanResult comment =
        Scan("// note \\\nLoc(\"A.B\", \"x\");\nLoc(\"A.C\", \"y\");\n");
    CHECK(comment.errors.IsEmpty());
    CHECK(comment.texts.Size() == 1);
    if (comment.texts.Size() == 1) {
        CHECK(comment.texts[0].key.View() == "A.C");
        CHECK(comment.texts[0].line == 3);
    }
}

TEST(CodeTextScan_KeywordsQualifiedCallsAndIntegers) {
    const CodeTextScanResult result =
        Scan("case 1: throw Loc(\"A.Thrown\", \"t\");\n"
             "co_return Loc(\"A.Co\", \"c\");\n"
             "do Invariant(\"d\"); while (false);\n"
             "::rocks::Loc(\"A.Global\", \"g\", {.maxChars = 0b101});\n");
    CHECK(result.errors.IsEmpty());
    CHECK(result.texts.Size() == 4);
    if (result.texts.Size() == 4) {
        CHECK(result.texts[0].key.View() == "A.Thrown");
        CHECK(result.texts[1].key.View() == "A.Co");
        CHECK(result.texts[2].source.View() == "d");
        CHECK(result.texts[3].key.View() == "A.Global");
        CHECK(result.texts[3].maxChars == 5);
    }

    CheckSingleError("Loc(\"A.B\", \"\\U00110000\");", 1, 12,
                     "the \\U escape is not a Unicode scalar value");
    CheckSingleError("Loc(\"A.B\", \"\\\xC3\xA9\");", 1, 12,
                     "unknown escape sequence: '\\' followed by byte 195");
}

TEST(CodeTextScan_PreprocessorLineInsideACallIsAnError) {
    const CodeTextScanResult result = Scan("Loc(\"A.B\",\n"
                                           "#if PLATFORM_MAC\n"
                                           "    \"Command\"\n"
                                           "#else\n"
                                           "    \"Control\"\n"
                                           "#endif\n"
                                           ");\n"
                                           "Loc(\"A.C\", \"c\")\n"
                                           "#endif\n");
    CHECK(result.errors.Size() == 1);
    if (result.errors.Size() == 1) {
        CHECK(result.errors[0].line == 2);
        CHECK(result.errors[0].column == 1);
        CHECK(result.errors[0].message.View().StartsWith(
            "a preprocessor line inside a Loc call cannot be collected",
            StringComparison::CaseSensitive));
    }

    CHECK(result.texts.Size() == 1);
    if (result.texts.Size() == 1) {
        CHECK(result.texts[0].key.View() == "A.C");
    }
}

TEST(CodeTextScan_ContinuesAfterAnError) {
    const CodeTextScanResult result = Scan("Loc(key(\"x\"), \"S\", {.note = (\"a\")});\n"
                                           "Loc(\"A.After\", \"After\");\n");
    CHECK(result.errors.Size() == 1);
    CHECK(result.texts.Size() == 1);
    if (result.texts.Size() == 1) {
        CHECK(result.texts[0].key.View() == "A.After");
    }
}

} // namespace code_text_scan_tests_file
