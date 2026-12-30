#include <PlumeTestFixtures/PlumeCompilerTestEnv.h>

#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <PlumeCompiler/PlumeCodeParse.h>
#include <PlumeCompiler/PlumeCodeTreeText.h>

#include <stdio.h>
#include <TestSupport/Test.h>

// Plume 코드 구문 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.9-OptimizeAndCode.ko.md
// PU4d3, 06.12.10절 PU4d3 목록): 어휘(수 꼴·접미사·주석·기호), 문법 우선순위·결합 golden(나무 글),
// 식 꼴, 위치(줄 끝·탭·비ASCII 열), 음성 위치 golden, 처음 오류 하나.
namespace rocks::plume_compiler_test {

namespace {

constexpr uint32 CodeUnsupportedNumber =
    static_cast<uint32>(PlumeCompileMessageCode::CodeUnsupported);
constexpr uint32 CodeInt32MinBits = 0x80000000u;
// 받지 않는 낱말 표 전부와 숫자 타입 꼴(벡터·행렬·_t 꼴)이다.
constexpr StringView CodeUnsupportedWordList[] = {"return",
                                                  "while",
                                                  "do",
                                                  "switch",
                                                  "case",
                                                  "default",
                                                  "break",
                                                  "continue",
                                                  "discard",
                                                  "goto",
                                                  "struct",
                                                  "class",
                                                  "interface",
                                                  "enum",
                                                  "union",
                                                  "namespace",
                                                  "template",
                                                  "typename",
                                                  "typedef",
                                                  "export",
                                                  "this",
                                                  "static",
                                                  "groupshared",
                                                  "uniform",
                                                  "extern",
                                                  "volatile",
                                                  "inline",
                                                  "in",
                                                  "out",
                                                  "inout",
                                                  "precise",
                                                  "shared",
                                                  "unsigned",
                                                  "snorm",
                                                  "unorm",
                                                  "row_major",
                                                  "column_major",
                                                  "nointerpolation",
                                                  "linear",
                                                  "centroid",
                                                  "noperspective",
                                                  "sample",
                                                  "packoffset",
                                                  "register",
                                                  "cbuffer",
                                                  "tbuffer",
                                                  "matrix",
                                                  "vector",
                                                  "string",
                                                  "sampler",
                                                  "sampler1D",
                                                  "sampler2D",
                                                  "sampler3D",
                                                  "samplerCUBE",
                                                  "SamplerState",
                                                  "SamplerComparisonState",
                                                  "void",
                                                  "Buffer",
                                                  "RWBuffer",
                                                  "StructuredBuffer",
                                                  "RWStructuredBuffer",
                                                  "AppendStructuredBuffer",
                                                  "ConsumeStructuredBuffer",
                                                  "ByteAddressBuffer",
                                                  "RWByteAddressBuffer",
                                                  "ConstantBuffer",
                                                  "RaytracingAccelerationStructure",
                                                  "Texture2D",
                                                  "Texture2DArray",
                                                  "TextureCube",
                                                  "RWTexture3D",
                                                  "RasterizerOrderedTexture2D",
                                                  "uint",
                                                  "uint2",
                                                  "uint4x4",
                                                  "double",
                                                  "double3",
                                                  "dword",
                                                  "min16float",
                                                  "min16float2",
                                                  "min10float",
                                                  "min16int",
                                                  "min12int",
                                                  "min16uint",
                                                  "float16_t",
                                                  "float16_t3",
                                                  "float32_t",
                                                  "float64_t",
                                                  "int16_t",
                                                  "int32_t",
                                                  "int64_t",
                                                  "int64_t2",
                                                  "uint16_t",
                                                  "uint32_t",
                                                  "uint64_t",
                                                  "float3x3",
                                                  "half4x4",
                                                  "int1",
                                                  "float1",
                                                  "float1x4",
                                                  "bool2x2"};

PlumeCodeTree CodeParse(StringView code, PlumeCodeForm form = PlumeCodeForm::Auto) noexcept {
    auto tree = ParsePlumeCode(code, form, TestAllocator());
    Need(static_cast<bool>(tree), "ParsePlumeCode failed");
    return Move(tree.Value());
}

// 원문의 나무 글이 expected인가(다르면 실제 글을 stderr에 쓴다).
bool CodeTreeIs(StringView code, StringView expected) noexcept {
    const PlumeCodeTree tree = CodeParse(code);
    StringBuilder<> text(TestAllocator());
    Need(static_cast<bool>(WritePlumeCodeTreeText(tree, text)), "tree text failed");
    if (text.View() == expected) {
        return true;
    }

    fprintf(stderr, "Plume code tree mismatch for:\n%.*s\nactual:\n%.*s\n",
            static_cast<int>(code.ByteCount()), code.Data(),
            static_cast<int>(text.View().ByteCount()), text.View().Data());
    return false;
}

// 결함이 하나이고 code·subject·자리가 맞는가.
bool CodeErrorIs(StringView code, PlumeCompileMessageCode expected, StringView subject, uint32 line,
                 uint32 column, PlumeCodeForm form = PlumeCodeForm::Auto) noexcept {
    const PlumeCodeTree tree = CodeParse(code, form);
    if (tree.diagnostics.Size() == 1 && tree.root == PlumeCodeNoNode &&
        tree.diagnostics[0].code == expected && tree.diagnostics[0].subject == subject &&
        tree.diagnostics[0].line == line && tree.diagnostics[0].column == column) {
        return true;
    }

    fprintf(stderr, "Plume code error mismatch for: %.*s\n", static_cast<int>(code.ByteCount()),
            code.Data());
    if (!tree.diagnostics.IsEmpty()) {
        const PlumeCodeDiagnostic& actual = tree.diagnostics[0];
        fprintf(stderr, "actual: code %u '%.*s' @%u:%u\n", static_cast<uint32>(actual.code),
                static_cast<int>(actual.subject.ByteCount()), actual.subject.Data(), actual.line,
                actual.column);
    }

    return false;
}

// 식 꼴 원문의 식 마디(뿌리의 자식)다.
const PlumeCodeNode& CodeExpressionNode(const PlumeCodeTree& tree) noexcept {
    Need(tree.diagnostics.IsEmpty() && tree.root != PlumeCodeNoNode, "code has errors");
    const PlumeCodeNode& root = tree.nodes[tree.root];
    Need(root.kind == PlumeCodeNodeKind::Expression && root.childCount == 1, "not an expression");
    return tree.nodes[tree.children[root.firstChild]];
}

bool CodeLiteralIs(StringView code, PlumeCodeNodeKind kind, uint32 literal) noexcept {
    const PlumeCodeTree tree = CodeParse(code);
    const PlumeCodeNode& node = CodeExpressionNode(tree);
    if (node.kind == kind && node.literal == literal) {
        return true;
    }

    fprintf(stderr, "Plume code literal mismatch for: %.*s (0x%08X)\n",
            static_cast<int>(code.ByteCount()), code.Data(), node.literal);
    return false;
}

} // namespace

TEST(PlumeCompiler_CodeArithmeticPrecedence) {
    // * 가 + 보다 먼저 묶이고 같은 단계는 왼쪽 결합이다.
    CHECK(CodeTreeIs("x = a + b * c - d;", "Body @1:1\n"
                                           "  Assign = @1:1\n"
                                           "    Name \"x\" @1:1\n"
                                           "    Binary - @1:5\n"
                                           "      Binary + @1:5\n"
                                           "        Name \"a\" @1:5\n"
                                           "        Binary * @1:9\n"
                                           "          Name \"b\" @1:9\n"
                                           "          Name \"c\" @1:13\n"
                                           "      Name \"d\" @1:17\n"));
}

TEST(PlumeCompiler_CodeBinaryLevels) {
    // 낮은 단계부터 높은 단계로 쓰면 오른쪽으로 깊고, 반대로 쓰면 왼쪽으로 깊다(단계 열 전부).
    CHECK(CodeTreeIs("a || b && c | d ^ e & f == g < h << i",
                     "Expression @1:1\n"
                     "  Binary || @1:1\n"
                     "    Name \"a\" @1:1\n"
                     "    Binary && @1:6\n"
                     "      Name \"b\" @1:6\n"
                     "      Binary | @1:11\n"
                     "        Name \"c\" @1:11\n"
                     "        Binary ^ @1:15\n"
                     "          Name \"d\" @1:15\n"
                     "          Binary & @1:19\n"
                     "            Name \"e\" @1:19\n"
                     "            Binary == @1:23\n"
                     "              Name \"f\" @1:23\n"
                     "              Binary < @1:28\n"
                     "                Name \"g\" @1:28\n"
                     "                Binary << @1:32\n"
                     "                  Name \"h\" @1:32\n"
                     "                  Name \"i\" @1:37\n"));
    CHECK(CodeTreeIs("a << b < c == d & e ^ f | g && h || i", "Expression @1:1\n"
                                                              "  Binary || @1:1\n"
                                                              "    Binary && @1:1\n"
                                                              "      Binary | @1:1\n"
                                                              "        Binary ^ @1:1\n"
                                                              "          Binary & @1:1\n"
                                                              "            Binary == @1:1\n"
                                                              "              Binary < @1:1\n"
                                                              "                Binary << @1:1\n"
                                                              "                  Name \"a\" @1:1\n"
                                                              "                  Name \"b\" @1:6\n"
                                                              "                Name \"c\" @1:10\n"
                                                              "              Name \"d\" @1:15\n"
                                                              "            Name \"e\" @1:19\n"
                                                              "          Name \"f\" @1:23\n"
                                                              "        Name \"g\" @1:27\n"
                                                              "      Name \"h\" @1:32\n"
                                                              "    Name \"i\" @1:37\n"));
    // 같은 단계의 나머지 연산자.
    CHECK(CodeTreeIs("a % b / c != d >= e > f <= g >> h", "Expression @1:1\n"
                                                          "  Binary != @1:1\n"
                                                          "    Binary / @1:1\n"
                                                          "      Binary % @1:1\n"
                                                          "        Name \"a\" @1:1\n"
                                                          "        Name \"b\" @1:5\n"
                                                          "      Name \"c\" @1:9\n"
                                                          "    Binary <= @1:14\n"
                                                          "      Binary > @1:14\n"
                                                          "        Binary >= @1:14\n"
                                                          "          Name \"d\" @1:14\n"
                                                          "          Name \"e\" @1:19\n"
                                                          "        Name \"f\" @1:23\n"
                                                          "      Binary >> @1:28\n"
                                                          "        Name \"g\" @1:28\n"
                                                          "        Name \"h\" @1:33\n"));
}

TEST(PlumeCompiler_CodeUnaryCastConditional) {
    // 삼항은 오른쪽 결합, 단항은 겹치고, 캐스트는 후위 식(멤버·index)에 붙는다.
    CHECK(CodeTreeIs("a ? -b : c ? ~!d : (float)e.x[0]",
                     "Expression @1:1\n"
                     "  Conditional @1:1\n"
                     "    Name \"a\" @1:1\n"
                     "    Unary - @1:5\n"
                     "      Name \"b\" @1:6\n"
                     "    Conditional @1:10\n"
                     "      Name \"c\" @1:10\n"
                     "      Unary ~ @1:14\n"
                     "        Unary ! @1:15\n"
                     "          Name \"d\" @1:16\n"
                     "      Cast \"float\" @1:20\n"
                     "        Index @1:27\n"
                     "          Member \"x\" @1:27\n"
                     "            Name \"e\" @1:27\n"
                     "          IntLiteral literal 0x00000000 @1:31\n"));
    // 단항 +와 괄호(괄호는 마디를 만들지 않는다).
    CHECK(CodeTreeIs("+(a - b) * c", "Expression @1:1\n"
                                     "  Binary * @1:1\n"
                                     "    Unary + @1:1\n"
                                     "      Binary - @1:3\n"
                                     "        Name \"a\" @1:3\n"
                                     "        Name \"b\" @1:7\n"
                                     "    Name \"c\" @1:12\n"));
}

TEST(PlumeCompiler_CodeCallsAndLiterals) {
    CHECK(CodeTreeIs("f(1, 2.5, true) + float3(0x10, .5f, false).y",
                     "Expression @1:1\n"
                     "  Binary + @1:1\n"
                     "    Call \"f\" @1:1\n"
                     "      IntLiteral literal 0x00000001 @1:3\n"
                     "      FloatLiteral literal 0x40200000 @1:6\n"
                     "      BoolLiteral literal 0x00000001 @1:11\n"
                     "    Member \"y\" @1:19\n"
                     "      Construct \"float3\" @1:19\n"
                     "        IntLiteral literal 0x00000010 @1:26\n"
                     "        FloatLiteral literal 0x3F000000 @1:32\n"
                     "        BoolLiteral literal 0x00000000 @1:37\n"));
    // 인자 없는 호출.
    CHECK(CodeTreeIs("g()", "Expression @1:1\n"
                            "  Call \"g\" @1:1\n"));
}

TEST(PlumeCompiler_CodeStatements) {
    CHECK(CodeTreeIs("const float2 a = 1, b;\n"
                     "int i;\n"
                     "if (a.x > 0) { b.y -= 1; } else ;\n"
                     "for (int k = 0; k < 4; ++k) v[k] <<= 1;\n"
                     "for (i = 0; ; i++) ;",
                     "Body @1:1\n"
                     "  ConstDeclaration \"float2\" @1:1\n"
                     "    Declarator \"a\" @1:14\n"
                     "      IntLiteral literal 0x00000001 @1:18\n"
                     "    Declarator \"b\" @1:21\n"
                     "  Declaration \"int\" @2:1\n"
                     "    Declarator \"i\" @2:5\n"
                     "  If @3:1\n"
                     "    Binary > @3:5\n"
                     "      Member \"x\" @3:5\n"
                     "        Name \"a\" @3:5\n"
                     "      IntLiteral literal 0x00000000 @3:11\n"
                     "    Block @3:14\n"
                     "      Assign -= @3:16\n"
                     "        Member \"y\" @3:16\n"
                     "          Name \"b\" @3:16\n"
                     "        IntLiteral literal 0x00000001 @3:23\n"
                     "    Empty @3:33\n"
                     "  For @4:1\n"
                     "    Declaration \"int\" @4:6\n"
                     "      Declarator \"k\" @4:10\n"
                     "        IntLiteral literal 0x00000000 @4:14\n"
                     "    Binary < @4:17\n"
                     "      Name \"k\" @4:17\n"
                     "      IntLiteral literal 0x00000004 @4:21\n"
                     "    Step ++ @4:24\n"
                     "      Name \"k\" @4:26\n"
                     "    Assign <<= @4:29\n"
                     "      Index @4:29\n"
                     "        Name \"v\" @4:29\n"
                     "        Name \"k\" @4:31\n"
                     "      IntLiteral literal 0x00000001 @4:38\n"
                     "  For @5:1\n"
                     "    Assign = @5:6\n"
                     "      Name \"i\" @5:6\n"
                     "      IntLiteral literal 0x00000000 @5:10\n"
                     "    Empty @5:13\n"
                     "    Step ++ @5:15\n"
                     "      Name \"i\" @5:15\n"
                     "    Empty @5:20\n"));
    // 빈 몸과 주석뿐인 몸은 문장 없는 Body다.
    CHECK(CodeTreeIs("", "Body @1:1\n"));
    CHECK(CodeTreeIs("  // only\n/* comment */", "Body @1:1\n"));
    // 중첩 블록·뒤 감소·if 뒤 문장.
    CHECK(CodeTreeIs("{ { x--; } if (c) y = 2; }",
                     "Body @1:1\n"
                     "  Block @1:1\n"
                     "    Block @1:3\n"
                     "      Step -- @1:5\n"
                     "        Name \"x\" @1:5\n"
                     "    If @1:12\n"
                     "      Name \"c\" @1:16\n"
                     "      Assign = @1:19\n"
                     "        Name \"y\" @1:19\n"
                     "        IntLiteral literal 0x00000002 @1:23\n"));
}

TEST(PlumeCompiler_CodeAssignOperators) {
    // 대입 연산자 11개.
    struct AssignCase {
        StringView code;
        PlumeCodeOperator operation;
        StringView symbol;
    };

    const AssignCase cases[] = {{"x = 1;", PlumeCodeOperator::Assign, "="},
                                {"x += 1;", PlumeCodeOperator::AddAssign, "+="},
                                {"x -= 1;", PlumeCodeOperator::SubtractAssign, "-="},
                                {"x *= 1;", PlumeCodeOperator::MultiplyAssign, "*="},
                                {"x /= 1;", PlumeCodeOperator::DivideAssign, "/="},
                                {"x %= 1;", PlumeCodeOperator::RemainderAssign, "%="},
                                {"x &= 1;", PlumeCodeOperator::BitAndAssign, "&="},
                                {"x |= 1;", PlumeCodeOperator::BitOrAssign, "|="},
                                {"x ^= 1;", PlumeCodeOperator::BitXorAssign, "^="},
                                {"x <<= 1;", PlumeCodeOperator::ShiftLeftAssign, "<<="},
                                {"x >>= 1;", PlumeCodeOperator::ShiftRightAssign, ">>="}};
    for (const AssignCase& entry : cases) {
        const PlumeCodeTree tree = CodeParse(entry.code);
        REQUIRE(tree.diagnostics.IsEmpty());
        const PlumeCodeNode& body = tree.nodes[tree.root];
        REQUIRE(body.childCount == 1);
        const PlumeCodeNode& assign = tree.nodes[tree.children[body.firstChild]];
        CHECK(assign.kind == PlumeCodeNodeKind::Assign);
        CHECK(assign.operation == entry.operation);
        CHECK(assign.text == entry.symbol);
        CHECK(PlumeCodeOperatorText(entry.operation) == entry.symbol);
    }
}

TEST(PlumeCompiler_CodeNumbers) {
    // 정수: 십진·16진 경계, HLSL의 -2147483648.
    CHECK(CodeLiteralIs("0", PlumeCodeNodeKind::IntLiteral, 0));
    CHECK(CodeLiteralIs("2147483647", PlumeCodeNodeKind::IntLiteral, 0x7FFFFFFFu));
    CHECK(CodeLiteralIs("-2147483648", PlumeCodeNodeKind::IntLiteral, CodeInt32MinBits));
    CHECK(CodeLiteralIs("- 2147483648", PlumeCodeNodeKind::IntLiteral, CodeInt32MinBits));
    CHECK(CodeLiteralIs("0xFFFFFFFF", PlumeCodeNodeKind::IntLiteral, 0xFFFFFFFFu));
    CHECK(CodeLiteralIs("0X1a", PlumeCodeNodeKind::IntLiteral, 0x1Au));
    CHECK(CodeLiteralIs("0x00000000000F", PlumeCodeNodeKind::IntLiteral, 0xFu));
    {
        const PlumeCodeTree tree = CodeParse("-2147483648");
        CHECK(CodeExpressionNode(tree).text == "-2147483648");
    }

    // 실수: 꼴 전부와 접미사.
    CHECK(CodeLiteralIs("1.0", PlumeCodeNodeKind::FloatLiteral, FloatBits(1.0f)));
    CHECK(CodeLiteralIs(".5", PlumeCodeNodeKind::FloatLiteral, FloatBits(0.5f)));
    CHECK(CodeLiteralIs("1.", PlumeCodeNodeKind::FloatLiteral, FloatBits(1.0f)));
    CHECK(CodeLiteralIs("1e3", PlumeCodeNodeKind::FloatLiteral, FloatBits(1000.0f)));
    CHECK(CodeLiteralIs("1E+2", PlumeCodeNodeKind::FloatLiteral, FloatBits(100.0f)));
    CHECK(CodeLiteralIs("1.5e-3", PlumeCodeNodeKind::FloatLiteral, FloatBits(1.5e-3f)));
    CHECK(CodeLiteralIs("01.5", PlumeCodeNodeKind::FloatLiteral, FloatBits(1.5f)));
    for (const StringView suffixed :
         {StringView("2.5f"), StringView("2.5F"), StringView("2.5h"), StringView("2.5H")}) {
        CHECK(CodeLiteralIs(suffixed, PlumeCodeNodeKind::FloatLiteral, FloatBits(2.5f)));
    }

    // 가장 가까운 float(0.1).
    CHECK(CodeLiteralIs("0.1", PlumeCodeNodeKind::FloatLiteral, FloatBits(0.1f)));
}

TEST(PlumeCompiler_CodeNumberErrors) {
    const PlumeCompileMessageCode syntax = PlumeCompileMessageCode::CodeSyntax;
    const PlumeCompileMessageCode unsupported = PlumeCompileMessageCode::CodeUnsupported;
    CHECK(CodeErrorIs("x = 2147483649;", syntax, "2147483649", 1, 5));
    CHECK(CodeErrorIs("x = 2147483648;", syntax, "2147483648", 1, 5));
    CHECK(CodeErrorIs("x = -(2147483648);", syntax, "2147483648", 1, 7));
    CHECK(CodeErrorIs("x = 0x100000000;", syntax, "0x100000000", 1, 5));
    CHECK(CodeErrorIs("x = 0x;", syntax, "0x", 1, 5));
    CHECK(CodeErrorIs("x = 3u;", unsupported, "3u", 1, 5));
    CHECK(CodeErrorIs("x = 0x1L;", unsupported, "0x1L", 1, 5));
    CHECK(CodeErrorIs("x = 1U;", unsupported, "1U", 1, 5));
    CHECK(CodeErrorIs("x = 1ul;", unsupported, "1ul", 1, 5));
    CHECK(CodeErrorIs("x = 1l;", unsupported, "1l", 1, 5));
    // 실수 l·L은 double 리터럴이다.
    CHECK(CodeErrorIs("x = 1.5l;", unsupported, "1.5l", 1, 5));
    CHECK(CodeErrorIs("x = 2.0L;", unsupported, "2.0L", 1, 5));
    CHECK(CodeErrorIs("x = 1f;", syntax, "1f", 1, 5));
    CHECK(CodeErrorIs("x = 1.5q;", syntax, "1.5q", 1, 5));
    CHECK(CodeErrorIs("x = 1e;", syntax, "1e", 1, 5));
    CHECK(CodeErrorIs("x = 017;", unsupported, "017", 1, 5));
    CHECK(CodeErrorIs("x = 1e39;", syntax, "1e39", 1, 5));
}

TEST(PlumeCompiler_CodePositions) {
    // 주석을 건너뛰고, 줄 끝 \n·\r\n·단독 \r은 한 줄씩이다.
    CHECK(CodeTreeIs("/* c */ a // tail\n + b", "Expression @1:9\n"
                                                "  Binary + @1:9\n"
                                                "    Name \"a\" @1:9\n"
                                                "    Name \"b\" @2:4\n"));
    CHECK(CodeTreeIs("a\r\n+\rb\n* c", "Expression @1:1\n"
                                       "  Binary + @1:1\n"
                                       "    Name \"a\" @1:1\n"
                                       "    Binary * @3:1\n"
                                       "      Name \"b\" @3:1\n"
                                       "      Name \"c\" @4:3\n"));
    // 열은 코드 포인트 수다(é·한은 한 열씩, 탭도 한 열).
    CHECK(CodeTreeIs("/*\xC3\xA9\xED\x95\x9C*/\tx", "Expression @1:8\n"
                                                    "  Name \"x\" @1:8\n"));
    // 여러 줄 주석 안 줄 끝도 센다.
    CHECK(CodeTreeIs("/*\r\n\r*/ y", "Expression @3:4\n"
                                     "  Name \"y\" @3:4\n"));
}

TEST(PlumeCompiler_CodeLexicalErrors) {
    const PlumeCompileMessageCode syntax = PlumeCompileMessageCode::CodeSyntax;
    const PlumeCompileMessageCode unsupported = PlumeCompileMessageCode::CodeUnsupported;
    CHECK(CodeErrorIs("a = 1;\n  /* never", syntax, "/*", 2, 3));
    CHECK(CodeErrorIs("x = \"s\";", unsupported, "\"s\"", 1, 5));
    // 문자열은 줄 끝에서 닫히지 않은 것이 된다.
    CHECK(CodeErrorIs("x = \"open\n;", syntax, "\"", 1, 5));
    CHECK(CodeErrorIs("  #define X\nx = 1;", unsupported, "#", 1, 3));
    CHECK(CodeErrorIs("x = #;", syntax, "#", 1, 5));
    CHECK(CodeErrorIs("x = a @ b;", syntax, "@", 1, 7));
    CHECK(CodeErrorIs("x = \xC3\xA9;", syntax, "\xC3\xA9", 1, 5));
    // 오류 글 줄(code 번호, 따옴표 안 subject).
    StringBuilder<> expected(TestAllocator());
    Need(static_cast<bool>(
             expected.TryAppendFormat("error {} \"\\\"s\\\"\" @1:5\n", CodeUnsupportedNumber)),
         "expected text failed");
    CHECK(CodeTreeIs("x = \"s\";", expected.View()));
}

TEST(PlumeCompiler_CodeUnsupportedWords) {
    // 받지 않는 낱말은 문장 자리에서 CodeUnsupported(subject 그 낱말)다.
    for (const StringView word : CodeUnsupportedWordList) {
        StringBuilder<> code(TestAllocator());
        Need(static_cast<bool>(code.TryAppendFormat("{} x;", word)), "code text failed");
        CHECK(CodeErrorIs(code.View(), PlumeCompileMessageCode::CodeUnsupported, word, 1, 1));
    }

    // 식 자리의 받지 않는 타입 낱말(캐스트·생성자 꼴).
    CHECK(CodeErrorIs("x = (uint)y;", PlumeCompileMessageCode::CodeUnsupported, "uint", 1, 6));
    CHECK(CodeErrorIs("x = uint(y);", PlumeCompileMessageCode::CodeUnsupported, "uint", 1, 5));
    CHECK(
        CodeErrorIs("unsigned int x;", PlumeCompileMessageCode::CodeUnsupported, "unsigned", 1, 1));

    // 받는 타입 낱말은 선언이 된다.
    for (const StringView type :
         {StringView("float"), StringView("float2"), StringView("float3"), StringView("float4"),
          StringView("float4x4"), StringView("int"), StringView("int2"), StringView("int3"),
          StringView("int4"), StringView("bool"), StringView("bool2"), StringView("bool3"),
          StringView("bool4"), StringView("half"), StringView("half2"), StringView("half3"),
          StringView("half4")}) {
        StringBuilder<> code(TestAllocator());
        Need(static_cast<bool>(code.TryAppendFormat("{} x;", type)), "code text failed");
        const PlumeCodeTree tree = CodeParse(code.View());
        REQUIRE(tree.diagnostics.IsEmpty());
        const PlumeCodeNode& body = tree.nodes[tree.root];
        REQUIRE(body.childCount == 1);
        CHECK(tree.nodes[tree.children[body.firstChild]].kind == PlumeCodeNodeKind::Declaration);
        CHECK(tree.nodes[tree.children[body.firstChild]].text == type);
    }
}

TEST(PlumeCompiler_CodeGrammarErrors) {
    const PlumeCompileMessageCode syntax = PlumeCompileMessageCode::CodeSyntax;
    const PlumeCompileMessageCode unsupported = PlumeCompileMessageCode::CodeUnsupported;
    // 식 안 증감·대입(부수 효과 — PUD74).
    CHECK(CodeErrorIs("x = a && b++;", unsupported, "++", 1, 11));
    CHECK(CodeErrorIs("x = ++a;", unsupported, "++", 1, 5));
    CHECK(CodeErrorIs("x = --a;", unsupported, "--", 1, 5));
    CHECK(CodeErrorIs("if (a = b) ;", unsupported, "=", 1, 7));
    CHECK(CodeErrorIs("x = 1", unsupported, "=", 1, 3));
    // 식 문장(대입이 아닌 식 하나).
    const PlumeCompileMessageCode statement = PlumeCompileMessageCode::CodeExpressionStatement;
    CHECK(CodeErrorIs("f(x);", statement, "f", 1, 1));
    CHECK(CodeErrorIs("a + b;", statement, "a", 1, 1));
    CHECK(CodeErrorIs("1;", statement, "1", 1, 1));
    CHECK(CodeErrorIs("-a;", statement, "-", 1, 1));
    CHECK(CodeErrorIs("float3(1, 2, 3);", statement, "float3", 1, 1));
    CHECK(CodeErrorIs("v[0] < 1;", statement, "v", 1, 1));
    // 식 안 뒤 증감.
    CHECK(CodeErrorIs("a++ + 1;", unsupported, "++", 1, 2));
    // 메서드 꼴 호출(식 안·문장 자리).
    CHECK(CodeErrorIs("x = a.b(1);", unsupported, "(", 1, 8));
    CHECK(CodeErrorIs("a.b(1);", unsupported, "(", 1, 4));
    // 함수 정의.
    CHECK(CodeErrorIs("float f(float x) { x = 1; }", unsupported, "(", 1, 8));
    // 쉼표 연산자.
    CHECK(CodeErrorIs("a = 1, b = 2;", unsupported, ",", 1, 6));
    CHECK(CodeErrorIs("for (i = 0, j = 0; i < 1; ++i) ;", unsupported, ",", 1, 11));
    CHECK(CodeErrorIs("x = (a, b);", unsupported, ",", 1, 7));
    // 이항 뒤 2147483648은 int32를 넘는다.
    CHECK(CodeErrorIs("x = a - 2147483648;", syntax, "2147483648", 1, 9));
    // 배열 선언.
    CHECK(CodeErrorIs("float a[3];", unsupported, "[", 1, 8));
    // 짝 없는 괄호·중괄호.
    CHECK(CodeErrorIs("x = (a + b;", syntax, ";", 1, 11));
    CHECK(CodeErrorIs("x = a);", syntax, ")", 1, 6));
    CHECK(CodeErrorIs("{ x = 1;", syntax, "end of code", 1, 9));
    CHECK(CodeErrorIs("x = 1; }", syntax, "}", 1, 8));
    // 그 밖 문법 결함.
    CHECK(CodeErrorIs("else;", syntax, "else", 1, 1));
    CHECK(CodeErrorIs("x = float;", syntax, "float", 1, 5));
    CHECK(CodeErrorIs("x = a ? b;", syntax, ";", 1, 10));
    CHECK(CodeErrorIs("x y;", syntax, "y", 1, 3));
    CHECK(CodeErrorIs("float;", syntax, ";", 1, 6));
    CHECK(CodeErrorIs("a.1 = 2;", syntax, ".1", 1, 2));
}

TEST(PlumeCompiler_CodeNameLength) {
    // 이름 길이 상한은 255 byte다.
    for (const usize length : {PlumeCodeMaxNameBytes, PlumeCodeMaxNameBytes + 1}) {
        StringBuilder<> code(TestAllocator());
        Need(static_cast<bool>(code.TryAppend("x = ")), "code text failed");
        Need(static_cast<bool>(code.TryAppendRepeated('n', length)), "code text failed");
        Need(static_cast<bool>(code.TryAppendAscii(';')), "code text failed");
        const PlumeCodeTree tree = CodeParse(code.View());
        if (length == PlumeCodeMaxNameBytes) {
            CHECK(tree.diagnostics.IsEmpty());
            continue;
        }

        REQUIRE(tree.diagnostics.Size() == 1);
        CHECK(tree.diagnostics[0].code == PlumeCompileMessageCode::CodeSyntax);
        CHECK(tree.diagnostics[0].subject.ByteCount() == length);
        CHECK(tree.diagnostics[0].column == 5);
    }
}

TEST(PlumeCompiler_CodeDepthLimit) {
    // 괄호 중첩 256은 되고 257은 CodeUnsupported(257번째 '(')다.
    for (const uint32 depth : {PlumeCodeMaxDepth, PlumeCodeMaxDepth + 1}) {
        StringBuilder<> code(TestAllocator());
        Need(static_cast<bool>(code.TryAppendRepeated('(', depth)), "code text failed");
        Need(static_cast<bool>(code.TryAppendAscii('x')), "code text failed");
        Need(static_cast<bool>(code.TryAppendRepeated(')', depth)), "code text failed");
        const PlumeCodeTree tree = CodeParse(code.View());
        if (depth == PlumeCodeMaxDepth) {
            CHECK(tree.diagnostics.IsEmpty());
            CHECK(CodeExpressionNode(tree).kind == PlumeCodeNodeKind::Name);
            continue;
        }

        REQUIRE(tree.diagnostics.Size() == 1);
        CHECK(tree.diagnostics[0].code == PlumeCompileMessageCode::CodeTooDeep);
        CHECK(tree.diagnostics[0].subject == "(");
        CHECK(tree.diagnostics[0].column == depth);
    }

    // 깊이마다 이항 단계 전부를 거치는 가장 비싼 사슬도 상한까지 된다(파서 frame 수가 이항
    // 연산 수와 무관하다).
    {
        StringBuilder<> code(TestAllocator());
        for (uint32 index = 0; index < PlumeCodeMaxDepth; ++index) {
            Need(static_cast<bool>(code.TryAppend("a||a&&a|a^a&a==a<a<<a+a*(")), "code failed");
        }

        Need(static_cast<bool>(code.TryAppendAscii('a')), "code text failed");
        Need(static_cast<bool>(code.TryAppendRepeated(')', PlumeCodeMaxDepth)), "code failed");
        CHECK(CodeParse(code.View()).diagnostics.IsEmpty());
    }

    // 블록·단항·if·삼항도 깊이 하나씩이다(상한 + 1번째에서 CodeTooDeep).
    struct DepthCase {
        StringView open;
        StringView close;
        StringView subject;
        uint32 offset;
    };

    const DepthCase cases[] = {{"{", "}", "{", 0},
                               {"- ", "x", "-", 0},
                               {"if (a) ", ";", "if", 0},
                               {"a ? b : ", "c", "?", 2}};
    for (const DepthCase& entry : cases) {
        StringBuilder<> code(TestAllocator());
        for (uint32 index = 0; index <= PlumeCodeMaxDepth; ++index) {
            Need(static_cast<bool>(code.TryAppend(entry.open)), "code text failed");
        }

        if (entry.open == "{") {
            Need(static_cast<bool>(code.TryAppendRepeated('}', PlumeCodeMaxDepth + 1)),
                 "code text failed");
        } else {
            Need(static_cast<bool>(code.TryAppend(entry.close)), "code text failed");
        }

        const uint32 column =
            static_cast<uint32>(entry.open.ByteCount()) * PlumeCodeMaxDepth + 1 + entry.offset;
        CHECK(CodeErrorIs(code.View(), PlumeCompileMessageCode::CodeTooDeep, entry.subject, 1,
                          column));
    }
}

TEST(PlumeCompiler_CodeLongExpressionText) {
    // 왼쪽으로 깊은 긴 식은 깊이 상한과 무관하고, 나무 글 쓰기도 명시 stack이라 깊이 1000을 쓴다.
    constexpr usize CodeLongTerms = 1000;
    StringBuilder<> code(TestAllocator());
    for (usize index = 0; index < CodeLongTerms; ++index) {
        Need(static_cast<bool>(code.TryAppend(index == 0 ? "a" : " + a")), "code text failed");
    }

    const PlumeCodeTree tree = CodeParse(code.View());
    REQUIRE(tree.diagnostics.IsEmpty());
    StringBuilder<> text(TestAllocator());
    REQUIRE(static_cast<bool>(WritePlumeCodeTreeText(tree, text)));
    usize lines = 0;
    for (const char character : text.View()) {
        lines += character == '\n' ? 1 : 0;
    }

    // 뿌리 + 이항 999 + 이름 1000.
    CHECK(lines == 1 + (CodeLongTerms - 1) + CodeLongTerms);
}

TEST(PlumeCompiler_CodeForms) {
    // 꼴을 정하면 그 꼴로 파싱하고, 고른 꼴은 결함이 있어도 나무에 남는다.
    {
        const PlumeCodeTree tree = CodeParse("a", PlumeCodeForm::Auto);
        CHECK(tree.form == PlumeCodeForm::Expression);
        CHECK(tree.diagnostics.IsEmpty());
    }

    {
        const PlumeCodeTree tree = CodeParse("a;", PlumeCodeForm::Auto);
        CHECK(tree.form == PlumeCodeForm::Body);
        CHECK(tree.diagnostics.Size() == 1);
    }

    {
        const PlumeCodeTree tree = CodeParse("", PlumeCodeForm::Expression);
        CHECK(tree.form == PlumeCodeForm::Expression);
        CHECK(tree.diagnostics.Size() == 1);
    }

    const PlumeCompileMessageCode syntax = PlumeCompileMessageCode::CodeSyntax;
    // 문장 몸에서 ';'가 빠지면 끝에서 CodeSyntax, 식 하나는 식 문장이다.
    CHECK(CodeErrorIs("x = 1", syntax, "end of code", 1, 6, PlumeCodeForm::Body));
    CHECK(CodeErrorIs("if (a) b = 1", syntax, "end of code", 1, 13, PlumeCodeForm::Body));
    CHECK(CodeErrorIs("a + b", PlumeCompileMessageCode::CodeExpressionStatement, "a", 1, 1,
                      PlumeCodeForm::Body));
    // 식 꼴에서 ';'·문장은 CodeSyntax다.
    CHECK(CodeErrorIs("a + b;", syntax, ";", 1, 6, PlumeCodeForm::Expression));
    CHECK(CodeErrorIs("{ a }", syntax, "{", 1, 1, PlumeCodeForm::Expression));
    CHECK(CodeErrorIs("", syntax, "end of code", 1, 1, PlumeCodeForm::Expression));
    // Auto에서 ';'가 빠진 문장은 식 꼴로 파싱된다(편집기 미리 보기만 Auto를 쓴다).
    CHECK(CodeErrorIs("if (a) b = 1", syntax, "if", 1, 1));
    // 빈 문장 몸.
    CHECK(CodeTreeIs("", "Body @1:1\n"));
}

TEST(PlumeCompiler_CodeTargets) {
    // 대상은 이름 뒤 멤버·index 사슬이다(쓸 수 있는지는 PU4d4가 판정한다).
    CHECK(CodeTreeIs("v[i].x = 1;", "Body @1:1\n"
                                    "  Assign = @1:1\n"
                                    "    Member \"x\" @1:1\n"
                                    "      Index @1:1\n"
                                    "        Name \"v\" @1:1\n"
                                    "        Name \"i\" @1:3\n"
                                    "    IntLiteral literal 0x00000001 @1:10\n"));
    CHECK(CodeTreeIs("m[1][2] = x;", "Body @1:1\n"
                                     "  Assign = @1:1\n"
                                     "    Index @1:1\n"
                                     "      Index @1:1\n"
                                     "        Name \"m\" @1:1\n"
                                     "        IntLiteral literal 0x00000001 @1:3\n"
                                     "      IntLiteral literal 0x00000002 @1:6\n"
                                     "    Name \"x\" @1:11\n"));
    CHECK(CodeParse("a.b[0].c += 1;").diagnostics.IsEmpty());
}

TEST(PlumeCompiler_CodePreprocessorEdges) {
    const PlumeCompileMessageCode syntax = PlumeCompileMessageCode::CodeSyntax;
    const PlumeCompileMessageCode unsupported = PlumeCompileMessageCode::CodeUnsupported;
    // 줄 이음은 전처리라 받지 않는다(줄 주석 끝의 줄 이음 — HLSL은 다음 줄도 주석이다).
    CHECK(CodeErrorIs("x = 1; // note \\\ny = 2;", unsupported, "\\", 1, 16));
    CHECK(CodeErrorIs("x = a \\\n+ b;", unsupported, "\\", 1, 7));
    // 같은 줄 주석 뒤 '#'은 줄 첫 낱말(전처리 지시)이다.
    CHECK(CodeErrorIs("/* c */ #define X\nx = 1;", unsupported, "#", 1, 9));
    // 여러 줄 주석은 논리 줄을 잇는다: 낱말 뒤 주석 다음 '#'은 줄 첫 낱말이 아니다.
    CHECK(CodeErrorIs("x = a /*\n*/ #;", syntax, "#", 2, 4));
    // 식 꼴 안 닫히지 않은 주석.
    CHECK(CodeErrorIs("a + /* b", syntax, "/*", 1, 5));
}

TEST(PlumeCompiler_CodeFirstErrorOnly) {
    // 뒤 어휘 결함(1u)보다 앞 문법 결함(';')이 먼저다. 결함은 하나만 남는다.
    CHECK(CodeErrorIs("x = ;\ny = 1u;", PlumeCompileMessageCode::CodeSyntax, ";", 1, 5));
    CHECK(
        CodeErrorIs("x = 1;\ny = 1u; z = ;", PlumeCompileMessageCode::CodeUnsupported, "1u", 2, 5));
}

} // namespace rocks::plume_compiler_test
