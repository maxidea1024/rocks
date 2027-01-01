#include "ShaderSourceTestSupport.h"

#include <Base/InitializerList.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Text/String.h>
#include <ShaderCompiler/ShaderSourceCache.h>
#include <ShaderCompiler/ShaderSourceLocations.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace shader_source_layout_tests_file {

using namespace rocks::shader;
using namespace rocks::shader_source_test;

// 컴파일할 글의 꼴과 진단 위치 되돌리기(Docs/Design/ShaderSystem 16.10절 SSD123–SSD125) 시험이다.
// 도구를 부르지 않는다(실제 컴파일러의 진단은 ShaderSourceLayoutCompileTests.cpp).

// Compact 글의 첫 줄이다.
constexpr char Head[] = "#line 1 \"/Engine/Generated/CompactSource.rsh\"\n";

ShaderSourceStatus RunLayout(const Case& test, ShaderSourceLayout layout, PreprocessedShader& out,
                             ShaderSourceCache* cache = nullptr,
                             Span<const ShaderGeneratedInclude> generated = {}) noexcept {
    return PreprocessShader(test.tree, Entry, Span<const ShaderDefine>(), out, {}, generated, cache,
                            layout);
}

// source를 Compact로 전처리한 글이 Head 뒤의 expected인가.
bool ExpectCompact(const char* tag, StringView source, StringView expected) noexcept {
    Case test;
    String full(TestAllocator());
    if (!test.Make(tag) || !test.File("Main.rsf", source) || !full.TryAssign(Head) ||
        !full.TryAppend(expected)) {
        return false;
    }

    const ShaderSourceStatus status = RunLayout(test, ShaderSourceLayout::Compact, test.shader);
    PrintStatus(tag, status);
    return static_cast<bool>(status) && Same(test.shader, full.View());
}

// 두 원문의 Compact 글이 같은가.
bool SameCompact(StringView left, StringView right) noexcept {
    Case first;
    Case second;
    if (!first.Make("left") || !second.Make("right") || !first.File("Main.rsf", left) ||
        !second.File("Main.rsf", right) ||
        !RunLayout(first, ShaderSourceLayout::Compact, first.shader) ||
        !RunLayout(second, ShaderSourceLayout::Compact, second.shader)) {
        fprintf(stderr, "cannot preprocess the sources to compare\n");
        return false;
    }

    return first.shader.text.View() == second.shader.text.View();
}

constexpr char BaseSource[] = "#define SCALE 2\n"
                              "#pragma pack_matrix(row_major)\n"
                              "float4 Main(float a : A) : SV_Target\n"
                              "{\n"
                              "    return a * SCALE; // comment\n"
                              "}\n";

TEST(ShaderSourceLayout_CommentsAndSpacingKeepTheText) {
    const char* const same[] = {
        // 주석의 글, 온 줄 주석, 여러 줄 주석, 빈 줄, 들여쓰기, 공백의 길이, CRLF, 줄 이음.
        "#define SCALE 2\n#pragma pack_matrix(row_major)\nfloat4 Main(float a : A) : "
        "SV_Target\n{\n    return a * SCALE; // another\n}\n",
        "// header\n// second\n#define SCALE 2\n#pragma pack_matrix(row_major)\nfloat4 Main(float "
        "a : A) : SV_Target\n{\n    return a * SCALE;\n}\n",
        "/* one\n two\n three */\n#define SCALE 2\n\n\n\n\n\n\n\n\n\n\n\n\n#pragma "
        "pack_matrix(row_major)\n\nfloat4 Main(float a : A) : SV_Target\n\n{\n\n    return a * "
        "SCALE;\n\n}\n\n\n",
        "  #define SCALE 2\n\t#pragma pack_matrix(row_major)   \n\tfloat4 Main(float a : A) : "
        "SV_Target\n\t{\n\t\treturn a * SCALE;\n\t}\n",
        "#define SCALE 2\n#pragma pack_matrix(row_major)\nfloat4   Main(float \t a : A)  :  "
        "SV_Target\n{\nreturn /* inner */ a * SCALE;\n}",
        "#define SCALE 2\r\n#pragma pack_matrix(row_major)\r\nfloat4 Main(float a : A) : "
        "SV_Target\r\n{\r\n    return a * SCALE; // comment\r\n}\r\n",
        "#define SCALE 2 // note\n#pragma pack_matrix(row_major)\nfloat4 Main(float a : A) : "
        "\\\n  SV_Target\n{\n    return a * SCALE;\n}\n",
        "#define SCALE 2\n#pragma pack_matrix(row_major)\nfloat4 Main(float a : A) : "
        "SV_Target\n{\n    return a /* one\n two */ * SCALE;\n}\n",
    };
    for (usize index = 0; index < sizeof(same) / sizeof(same[0]); ++index) {
        const bool matched = SameCompact(BaseSource, same[index]);
        CHECK(matched);
        if (!matched) {
            fprintf(stderr, "source %zu changed the compact text\n", static_cast<size_t>(index));
        }
    }

    const char* const different[] = {
        // 토큰 하나, 매크로 값 하나, #pragma 하나, 문자열이 아닌 이름 하나.
        "#define SCALE 2\n#pragma pack_matrix(row_major)\nfloat4 Main(float a : A) : "
        "SV_Target\n{\n    return a + SCALE;\n}\n",
        "#define SCALE 3\n#pragma pack_matrix(row_major)\nfloat4 Main(float a : A) : "
        "SV_Target\n{\n    return a * SCALE;\n}\n",
        "#define SCALE 2\n#pragma pack_matrix(column_major)\nfloat4 Main(float a : A) : "
        "SV_Target\n{\n    return a * SCALE;\n}\n",
        "#define SCALE 2\nfloat4 Main(float a : A) : SV_Target\n{\n    return a * SCALE;\n}\n",
        "#define SCALE 2\n#pragma pack_matrix(row_major)\nfloat4 Main(float b : A) : "
        "SV_Target\n{\n    return b * SCALE;\n}\n",
    };
    for (const char* source : different) {
        CHECK(!SameCompact(BaseSource, source));
    }

    // 문자열 안의 공백과 주석 표기는 글이다.
    CHECK(!SameCompact("string s = \"a b\";\n", "string s = \"a  b\";\n"));
    CHECK(!SameCompact("string s = \"a\";\n", "string s = \"a//\";\n"));
}

TEST(ShaderSourceLayout_CompactWritesOneLinePerLogicalLine) {
    Case empty;
    REQUIRE(empty.Make("compactempty"));
    REQUIRE(empty.File("Main.rsf", "// only a comment\n\n"));
    REQUIRE(RunLayout(empty, ShaderSourceLayout::Compact, empty.shader));
    CHECK(empty.shader.text.IsEmpty());

    CHECK(ExpectCompact("lines",
                        "\n\n  int a;\n\n\tint   b ;  // end\n#if 0\nint no;\n#endif\nint c;",
                        "int a;\nint b ;\nint c;\n"));
    // 줄 이음과 여러 줄 주석은 한 줄이다.
    CHECK(ExpectCompact("splice", "int \\\n  a;\nint /* x\ny */ b;\n", "int a;\nint b;\n"));
    // 여러 줄에 걸친 호출의 결과는 이름이 있는 줄에 있고 뒤의 토큰은 새 줄이다.
    CHECK(ExpectCompact("call", "#define F(x, y) x+y\nint a = F(1,\n  2\n) ; int b;\nint c;\n",
                        "int a = 1+2\n; int b;\nint c;\n"));
    // __LINE__·__FILE__은 원래 줄과 경로다.
    CHECK(ExpectCompact("line", "\n\nint a = __LINE__;\nstring f = __FILE__;\n",
                        "int a = 3;\nstring f = \"/Plugin/Test/Main.rsf\";\n"));
}

TEST(ShaderSourceLayout_CompactKeepsTokensApart) {
    // 원문의 공백이 있던 자리와, 붙으면 다른 토큰이 되는 자리에만 공백이 남는다.
    CHECK(ExpectCompact("operators", "a+ +b; a++b; a- -b; x> >y; a/ /b; a+b;\n",
                        "a+ +b; a++b; a- -b; x> >y; a/ /b; a+b;\n"));
    CHECK(ExpectCompact("numbers", "1 .x; 0x3e +1; return x; 1 u; 1.0f;\n",
                        "1 .x; 0x3e +1; return x; 1 u; 1.0f;\n"));
    CHECK(ExpectCompact("expanded",
                        "#define P +\n#define N -1\n#define X 0x3e\n#define G >\n#define S /\n"
                        "int a = 1 P+2;\nint b = -N;\nint c = X+1;\nint d = X-1;\nx G> y;\nS* z;\n",
                        "int a = 1 + +2;\nint b = - -1;\nint c = 0x3e +1;\nint d = 0x3e -1;\n"
                        "x > > y;\n/ * z;\n"));
    // 숫자 뒤의 점도 그 숫자에 이어지므로 뗀다.
    CHECK(ExpectCompact("suffix", "#define W 0x00ffu\nuint2 a = W.xx;\nfloat b = 1.0f .x;\n",
                        "uint2 a = 0x00ffu .xx;\nfloat b = 1.0f .x;\n"));
    // 두 꼴 모두 전처리 숫자 뒤의 부호를 뗀다.
    CHECK(Expect("signs",
                 "#define X 0x3e\n#define E 1e\nint a = X+1;\nint b = E-1;\nint c = 2+1;\n",
                 "#line 3 \"/Plugin/Test/Main.rsf\"\nint a = 0x3e +1;\nint b = 1e -1;\nint c = "
                 "2+1;\n"));
    // 줄이 이어지지 않는 두 토큰은 줄이 나눠져 있다.
    CHECK(ExpectCompact("lineends", "a\n+\n+\nb\n", "a\n+\n+\nb\n"));
}

TEST(ShaderSourceLayout_CompactKeepsPragmasOnTheirLines) {
    CHECK(ExpectCompact("pragma",
                        "int a;   \n   #pragma warning( disable : 3571 )  // why\nint b;\n",
                        "int a;\n#pragma warning( disable : 3571 )\nint b;\n"));
    CHECK(ExpectCompact("first", "#pragma pack_matrix(row_major)\n#pragma   other\n",
                        "#pragma pack_matrix(row_major)\n#pragma   other\n"));
    // 줄 끝의 '\' 뒤에 공백이 있으면 줄 이음이 아니지만 컴파일러는 줄 이음으로 읽는다. 빈 줄이
    // 그것을 받는다.
    CHECK(ExpectCompact("backslash", "int a; \\ \n#pragma once_more\nint b; \\ \nint c;\n",
                        "int a; \\\n\n#pragma once_more\nint b; \\\n\nint c;\n"));
}

// 글에서 찾은 자리다.
struct FoundPlace {
    char path[MaxShaderVirtualPathBytes] = {};
    uint32 line = 0;
    uint32 column = 0;
};

// "#line <줄> \"<경로>\""를 읽는다.
void ReadLineDirective(StringView row, uint32& line, FoundPlace& out) noexcept {
    usize at = strlen("#line ");
    line = 0;
    for (; row.Data()[at] != ' '; ++at) {
        line = line * 10 + static_cast<uint32>(row.Data()[at] - '0');
    }

    // 공백과 여는 따옴표 뒤부터 닫는 따옴표 앞까지다.
    at += 2;
    snprintf(out.path, sizeof(out.path), "%.*s", static_cast<int>(row.ByteCount() - at - 1),
             row.Data() + at);
}

// 글에서 name이 나오는 첫 자리의 (경로, 줄, 열)을 #line을 따라 구한다.
bool Locate(StringView text, StringView name, FoundPlace& out) noexcept {
    uint32 line = 0;
    usize start = 0;
    while (start < text.ByteCount()) {
        usize end = start;
        while (end < text.ByteCount() && text.Data()[end] != '\n') {
            ++end;
        }

        const StringView row(text.Data() + start, end - start);
        if (row.StartsWith("#line ", StringComparison::CaseSensitive)) {
            ReadLineDirective(row, line, out);
        } else {
            const usize at = row.Find(name, StringComparison::CaseSensitive);
            if (at != StringView::NotFound) {
                out.line = line;
                out.column = static_cast<uint32>(at) + 1;
                return true;
            }

            ++line;
        }

        start = end + 1;
    }

    return false;
}

// 진단 위치 시험의 원문이다. 표시할 이름은 글에 한 번씩만 나온다.
struct LocationCase {
    bool Make(const char* tag) noexcept {
        return test.Make(tag) &&
               test.File("Main.rsf", "// comment\n"
                                     "#include \"Lib/Part.rsh\"\n"
                                     "#define CALL(a, b) callee(a, b)\n"
                                     "\n"
                                     "int   mainOnly ;  /* note */ int second;\n"
                                     "int x = CALL(firstArgument,\n"
                                     "             secondArgument) + afterCall;\n"
                                     "#include \"Lib/Generated.rsh\"\n"
                                     "int last;\n") &&
               test.File("Lib/Part.rsh", "#pragma once\n\n\n\n\n\n\n\n\n\n\n\n\n/* long */   int "
                                         "headerOnly;\n");
    }

    // layout의 글이다.
    bool Run(ShaderSourceLayout layout, PreprocessedShader& out) noexcept {
        const ShaderSourceStatus status = RunLayout(test, layout, out, cache, Generated());
        PrintStatus("locations", status);
        return static_cast<bool>(status);
    }

    Span<const ShaderGeneratedInclude> Generated() const noexcept {
        return Span<const ShaderGeneratedInclude>(&generated, 1);
    }

    ShaderLocationSource Source(const PreprocessedShader& compact) const noexcept {
        ShaderLocationSource source;
        source.tree = &test.tree;
        source.entryPath = Entry;
        source.generated = Generated();
        source.cache = cache;
        source.textHash = ContentHasher::Hash(Span<const uint8>(
            reinterpret_cast<const uint8*>(compact.text.Data()), compact.text.ByteCount()));
        return source;
    }

    Case test;
    ShaderGeneratedInclude generated{"/Plugin/Test/Lib/Generated.rsh", StringView(),
                                     "// generated\n\n  int memoryOnly;\n"};
    ShaderSourceCache* cache = nullptr;
};

TEST(ShaderSourceLocations_RestoresEveryDiagnosticShape) {
    LocationCase locations;
    REQUIRE(locations.Make("locations"));
    PreprocessedShader compact(TestAllocator());
    PreprocessedShader original(TestAllocator());
    REQUIRE(locations.Run(ShaderSourceLayout::Compact, compact) &&
            locations.Run(ShaderSourceLayout::SourceLines, original));
    const ShaderLocationSource source = locations.Source(compact);

    for (const char* name : {"headerOnly", "mainOnly", "second", "firstArgument", "secondArgument",
                             "afterCall", "memoryOnly", "last"}) {
        FoundPlace from;
        FoundPlace to;
        REQUIRE(Locate(compact.text.View(), name, from) && Locate(original.text.View(), name, to));
        CHECK(strcmp(from.path, CompactShaderSourcePath) == 0);
        const unsigned tail = static_cast<unsigned>(strlen(name)) - 1;
        char given[1024];
        char expected[1024];
        // 한 글 안에 네 꼴과 이름 끝(토큰의 처음이 아닌 열)을 모두 둔다.
        const char format[] = "FXC: %s(%u,%u-%u): error X1: bad %s\n%s:%u:%u: error: bad\n    "
                              "snippet 3:4\n    ^\n%s(%u,%u): note: from %s:%u:%u: and %s(%u,%u)\n";
        snprintf(given, sizeof(given), format, from.path, from.line, from.column,
                 from.column + tail, name, from.path, from.line, from.column, from.path, from.line,
                 from.column + tail + 1, from.path, from.line, from.column, from.path, from.line,
                 from.column + 2);
        snprintf(expected, sizeof(expected), format, to.path, to.line, to.column, to.column + tail,
                 name, to.path, to.line, to.column, to.path, to.line, to.column + tail + 1, to.path,
                 to.line, to.column, to.path, to.line, to.column + 2);
        String diagnostics(TestAllocator());
        REQUIRE(diagnostics.TryAssign(given));
        CHECK(HasCompactShaderLocations(diagnostics.View()));
        REQUIRE(RestoreShaderLocations(source, diagnostics));
        const bool matched = diagnostics.View() == StringView(expected);
        CHECK(matched);
        if (!matched) {
            fprintf(stderr, "%s\n--- expected ---\n%s--- actual ---\n%s", name, expected,
                    diagnostics.Data());
        }
    }

    // 열이 없는 꼴은 그 줄의 첫 토큰이 있는 줄이고, 파일 끝은 마지막 토큰의 다음 줄이다.
    FoundPlace from;
    REQUIRE(Locate(compact.text.View(), "last", from));
    char text[512];
    snprintf(text, sizeof(text), "%s(%u): error: a\n%s:%u: error: b\n%s(%u,1): error: eof",
             from.path, from.line, from.path, from.line, from.path, from.line + 1);
    String lines(TestAllocator());
    REQUIRE(lines.TryAssign(text));
    REQUIRE(RestoreShaderLocations(source, lines));
    CHECK(lines.View() == StringView("/Plugin/Test/Main.rsf(9): error: a\n"
                                     "/Plugin/Test/Main.rsf:9: error: b\n"
                                     "/Plugin/Test/Main.rsf(10,1): error: eof"));
}

TEST(ShaderSourceLocations_RestoresIndentedPragmas) {
    LocationCase locations;
    REQUIRE(locations.Make("pragmas"));
    REQUIRE(locations.test.File("Main.rsf", "int a;\n\n   #pragma   bogusName\nint b;\n"));
    PreprocessedShader compact(TestAllocator());
    REQUIRE(locations.Run(ShaderSourceLayout::Compact, compact));
    String diagnostics(TestAllocator());
    REQUIRE(diagnostics.TryAssign("/Engine/Generated/CompactSource.rsh(2,1): warning: whole\n"
                                  "/Engine/Generated/CompactSource.rsh(2,11): warning: name\n"));
    REQUIRE(RestoreShaderLocations(locations.Source(compact), diagnostics));
    CHECK(diagnostics.View() == StringView("/Plugin/Test/Main.rsf(3,4): warning: whole\n"
                                           "/Plugin/Test/Main.rsf(3,14): warning: name\n"));
}

TEST(ShaderSourceLocations_KeepsWhatItCannotRestore) {
    LocationCase locations;
    REQUIRE(locations.Make("keep"));
    PreprocessedShader compact(TestAllocator());
    REQUIRE(locations.Run(ShaderSourceLayout::Compact, compact));
    ShaderLocationSource source = locations.Source(compact);

    // 되돌릴 이름이 없으면 그대로다.
    String plain(TestAllocator());
    REQUIRE(plain.TryAssign("/Plugin/Test/Main.rsf:3:1: error: x\n"));
    CHECK(!HasCompactShaderLocations(plain.View()));
    REQUIRE(RestoreShaderLocations(source, plain));
    CHECK(plain.View() == StringView("/Plugin/Test/Main.rsf:3:1: error: x\n"));

    // 표 밖의 줄과 위치가 아닌 이름은 그대로 두고 알린다.
    String outside(TestAllocator());
    REQUIRE(outside.TryAssign("/Engine/Generated/CompactSource.rsh:900:1: error: x\n"
                              "in /Engine/Generated/CompactSource.rsh"));
    REQUIRE(RestoreShaderLocations(source, outside));
    CHECK(outside.View() ==
          StringView("/Engine/Generated/CompactSource.rsh:900:1: error: x\n"
                     "in /Engine/Generated/CompactSource.rsh\n"
                     "note: some locations in /Engine/Generated/CompactSource.rsh could not be "
                     "restored\n"));

    // 그사이 파일이 바뀌었고 캐시가 없으면 바꾸지 않고 알린다.
    REQUIRE(locations.test.File("Lib/Part.rsh", "#pragma once\nint replaced;\n"));
    String changed(TestAllocator());
    REQUIRE(changed.TryAssign("/Engine/Generated/CompactSource.rsh:1:5: error: x"));
    REQUIRE(RestoreShaderLocations(source, changed));
    CHECK(changed.View().StartsWith("/Engine/Generated/CompactSource.rsh:1:5: error: x\nnote: the "
                                    "shader source could not be preprocessed again",
                                    StringComparison::CaseSensitive));

    source.tree = nullptr;
    CHECK(RestoreShaderLocations(source, changed).Error() == ErrorCode::InvalidArgument);
}

TEST(ShaderSourceLocations_UsesTheCompiledTextWhenAFileChanged) {
    // 컴파일에 쓴 캐시를 주면 그사이 헤더를 고쳤어도 컴파일한 글의 자리다.
    LocationCase locations;
    REQUIRE(locations.Make("editing"));
    ShaderSourceCache cache(locations.test.tree, TestAllocator());
    locations.cache = &cache;
    PreprocessedShader compact(TestAllocator());
    REQUIRE(locations.Run(ShaderSourceLayout::Compact, compact));
    REQUIRE(locations.test.File("Lib/Part.rsh", "int moved;\nint headerOnly;\n"));
    String diagnostics(TestAllocator());
    REQUIRE(diagnostics.TryAssign("/Engine/Generated/CompactSource.rsh:1:5: error: x\n"));
    REQUIRE(RestoreShaderLocations(locations.Source(compact), diagnostics));
    CHECK(diagnostics.View() == StringView("/Plugin/Test/Lib/Part.rsh:14:9: error: x\n"));
}

// 캐시를 나눠 쓴 결과와 따로 만든 결과가 같은가(두 꼴 모두).
bool SameWithCache(const Case& test, ShaderSourceCache& cache,
                   Span<const ShaderGeneratedInclude> generated = {}) noexcept {
    for (const ShaderSourceLayout layout :
         {ShaderSourceLayout::SourceLines, ShaderSourceLayout::Compact}) {
        PreprocessedShader alone(TestAllocator());
        PreprocessedShader shared(TestAllocator());
        const ShaderSourceStatus expected = RunLayout(test, layout, alone, nullptr, generated);
        const ShaderSourceStatus actual = RunLayout(test, layout, shared, &cache, generated);
        if (expected.code != actual.code || expected.line != actual.line ||
            strcmp(expected.path, actual.path) != 0 ||
            strcmp(expected.message, actual.message) != 0 ||
            alone.text.View() != shared.text.View() ||
            alone.includes.Size() != shared.includes.Size()) {
            PrintStatus("alone", expected);
            PrintStatus("shared", actual);
            return false;
        }
    }

    return true;
}

TEST(ShaderSourceCache_LexedSourcesKeepErrorsInOrder) {
    struct ErrorCase {
        const char* source;
        ShaderSourceError code;
        uint32 line;
    };

    const ErrorCase cases[] = {
        // 줄 읽기의 오류는 앞 줄의 오류 뒤에 난다.
        {"int a;\n#error first\n/* open\n", ShaderSourceError::ErrorDirective, 2},
        {"int a;\n/* open\n#error late\n", ShaderSourceError::UnterminatedComment, 2},
        {"#if 0\nstring s = \"open;\n#endif\nstring t = \"open;\n",
         ShaderSourceError::UnterminatedLiteral, 4},
        // 활성 갈래 바로 뒤의 #elif와 식을 계산하는 #elif는 나눈다. 이미 고른 뒤의 비활성
        // 갈래에서는
        // 나누지 않는다.
        {"#if 0\n#elif \"open\nint a;\n#endif\n", ShaderSourceError::UnterminatedLiteral, 2},
        {"#if 1\n#elif \"open\n#endif\n", ShaderSourceError::UnterminatedLiteral, 2},
        {"#if 1\n#elif 0\n#elif \"open\n#endif\n#error reached\n",
         ShaderSourceError::ErrorDirective, 5},
        // 짝이 맞지 않는 조건은 건너뛰지 않고 본다.
        {"#if 0\n#else\n#elif 1\n#endif\n", ShaderSourceError::UnbalancedConditional, 3},
        {"#if 0\n#if 1\n#endif\n", ShaderSourceError::UnbalancedConditional, 1},
        {"#if 0\n#endif\n#endif\n", ShaderSourceError::UnbalancedConditional, 3},
        {"int a;\nint b = __DATE__;\n", ShaderSourceError::NondeterministicMacro, 2},
        // 붙이기가 토큰 하나를 만들지 못하면 매크로를 부른 줄이다.
        {"#define JOIN(x) + ## x\nint a;\nint b = JOIN(3);\n", ShaderSourceError::InvalidPaste, 3},
    };
    for (const ErrorCase& each : cases) {
        CHECK(ExpectError("lexed", each.source, each.code, each.line));
        Case test;
        REQUIRE(test.Make("lexedcache"));
        REQUIRE(test.File("Main.rsf", each.source));
        ShaderSourceCache cache(test.tree, TestAllocator());
        CHECK(SameWithCache(test, cache) && SameWithCache(test, cache));
    }
}

TEST(ShaderSourceCache_KeepsPerRunStateOutOfTheSharedEntries) {
    Case test;
    REQUIRE(test.Make("sharedstate"));
    // once 없이 잇달아 두 번 include한 파일, 붙이기로 만든 이름, job의 정의에만 있는 이름이다.
    REQUIRE(test.File("Main.rsf", "#include \"Twice.rsh\"\n"
                                  "#include \"Twice.rsh\"\n"
                                  "#include \"Once.rsh\"\n"
                                  "#include \"Once.rsh\"\n"
                                  "#define JOIN(a, b) a ## b\n"
                                  "#define madeName 7\n"
                                  "int c = JOIN(made, Name);\n"
                                  "int d = JOB_VALUE;\n"));
    REQUIRE(test.File("Twice.rsh", "int twice;\n"));
    REQUIRE(test.File("Once.rsh", "#pragma once\nint once;\n"));
    ShaderSourceCache cache(test.tree, TestAllocator());
    CHECK(SameWithCache(test, cache) && SameWithCache(test, cache));

    for (const char* value : {"1", "2"}) {
        const ShaderDefine define{"JOB_VALUE", value};
        PreprocessedShader out(TestAllocator());
        REQUIRE(PreprocessShader(test.tree, Entry, Span<const ShaderDefine>(&define, 1), out, {},
                                 {}, &cache, ShaderSourceLayout::Compact));
        char expected[256];
        snprintf(expected, sizeof(expected),
                 "%sint twice;\nint twice;\nint once;\nint c = 7;\nint d = %s;\n", Head, value);
        CHECK(Same(out, expected));
    }
}

TEST(ShaderSourceCache_MemorySourcesAreFoundByTheirContents) {
    Case test;
    REQUIRE(test.Make("memorysource"));
    REQUIRE(test.File("Main.rsf", "#include \"/Engine/Generated/Material.rsh\"\nint tail;\n"));
    ShaderSourceCache cache(test.tree, TestAllocator());
    // 같은 버퍼(같은 주소, 같은 길이)에 다른 내용을 둔다.
    char buffer[] = "int a;\n";
    const ShaderGeneratedInclude generated{"/Engine/Generated/Material.rsh", StringView(),
                                           StringView(buffer)};
    const Span<const ShaderGeneratedInclude> includes(&generated, 1);
    CHECK(SameWithCache(test, cache, includes));
    const usize entries = cache.EntryCount();
    CHECK(SameWithCache(test, cache, includes) && cache.EntryCount() == entries);
    buffer[4] = 'b';
    CHECK(SameWithCache(test, cache, includes) && cache.EntryCount() == entries + 1);
    PreprocessedShader out(TestAllocator());
    REQUIRE(RunLayout(test, ShaderSourceLayout::Compact, out, &cache, includes));
    char expected[128];
    snprintf(expected, sizeof(expected), "%sint b;\nint tail;\n", Head);
    CHECK(Same(out, expected));
}

TEST(ShaderSourceCache_WorksPastItsMemoryLimit) {
    LocationCase locations;
    REQUIRE(locations.Make("smallcache"));
    // 아무것도 넣을 수 없는 캐시와 일부만 들어가는 캐시다. 결과와 진단의 위치는 같다.
    for (const usize limit : {usize{1}, usize{20000}}) {
        ShaderSourceCache cache(locations.test.tree, TestAllocator(), MaxShaderSourceFileBytes,
                                limit);
        CHECK(SameWithCache(locations.test, cache, locations.Generated()) &&
              SameWithCache(locations.test, cache, locations.Generated()));
        CHECK(cache.MemoryBytes() <= limit);
        CHECK(limit != 1 || cache.EntryCount() == 0);
        locations.cache = &cache;
        PreprocessedShader compact(TestAllocator());
        REQUIRE(locations.Run(ShaderSourceLayout::Compact, compact));
        String diagnostics(TestAllocator());
        // 둘째 줄부터는 앞줄과 같은 파일이다. 캐시에 넣지 않은 원문은 위치를 쓸 때 이미 없다.
        REQUIRE(diagnostics.TryAssign("/Engine/Generated/CompactSource.rsh(1,5): error: x\n"
                                      "/Engine/Generated/CompactSource.rsh(2,5): error: y\n"
                                      "/Engine/Generated/CompactSource.rsh(3,5): error: z\n"));
        REQUIRE(RestoreShaderLocations(locations.Source(compact), diagnostics));
        CHECK(diagnostics.View() == StringView("/Plugin/Test/Lib/Part.rsh(14,9): error: x\n"
                                               "/Plugin/Test/Main.rsf(5,7): error: y\n"
                                               "/Plugin/Test/Main.rsf(6,5): error: z\n"));
    }
}

TEST(ShaderPreprocess_ExpansionLimitCountsOneConditionAtATime) {
    // 조건 하나의 전개는 한도보다 훨씬 작고, 모두 더하면 한도를 넘는다.
    constexpr uint32 Conditions = 400;
    String source(TestAllocator());
    REQUIRE(source.TryAssign("#define LONG (1 + 1 + 1 + 1 + 1 + 1)\n"));
    for (uint32 index = 0; index < Conditions; ++index) {
        REQUIRE(source.TryAppend("#if LONG\n#endif\n"));
    }

    REQUIRE(source.TryAppend("int a;\n"));
    Case test;
    REQUIRE(test.Make("conditions"));
    REQUIRE(test.File("Main.rsf", source.View()));
    ShaderPreprocessLimits limits;
    limits.outputBytes = 2048;
    const ShaderSourceStatus status =
        PreprocessShader(test.tree, Entry, Span<const ShaderDefine>(), test.shader, limits);
    PrintStatus("conditions", status);
    CHECK(status);
}

} // namespace shader_source_layout_tests_file
