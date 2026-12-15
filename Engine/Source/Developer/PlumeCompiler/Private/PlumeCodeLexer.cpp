#include "PlumeCodeLexer.h"

#include <Base/NumericLimits.h>
#include <Core/Text/NumberText.h>
#include <Platform/Memory.h>
#include <PlumeCompiler/PlumeCodeParse.h>

// Plume 코드 어휘 분석이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.9-OptimizeAndCode.ko.md
// PU4d3 어휘·구현 세부).
namespace rocks::plume_compiler_detail {

namespace {

constexpr uint32 LexInt32MinBits = 0x80000000u;
constexpr uint64 LexInt32MaxValue = static_cast<uint64>(NumericLimits<int32>::Max());
constexpr uint32 LexHexBase = 16;
constexpr uint8 LexContinuationMask = 0xC0;
constexpr uint8 LexContinuationBits = 0x80;
constexpr uint8 LexTwoByteMask = 0xE0;
constexpr uint8 LexTwoByteBits = 0xC0;
constexpr uint8 LexThreeByteMask = 0xF0;
constexpr uint8 LexThreeByteBits = 0xE0;
constexpr uint8 LexFourByteMask = 0xF8;
constexpr uint8 LexFourByteBits = 0xF0;
constexpr char LexMatrixSeparator = 'x';
constexpr char LexMinVectorDigit = '1';
constexpr char LexMaxVectorDigit = '4';

// 받는 숫자 타입 바탕(벡터 2–4)과 행렬 하나다(6.12.9절 type 문법).
constexpr StringView LexSupportedBases[] = {"float", "int", "bool", "half"};
constexpr StringView LexSupportedMatrix = "float4x4";
// 받지 않는 숫자 타입 바탕이다(스칼라·벡터·행렬 꼴 모두 CodeUnsupported — 크기 붙은 _t 꼴 포함).
constexpr StringView LexNumericBases[] = {
    "float",      "int",        "bool",     "half",     "uint",      "double",    "dword",
    "min16float", "min10float", "min16int", "min12int", "min16uint", "float16_t", "float32_t",
    "float64_t",  "int16_t",    "int32_t",  "int64_t",  "uint16_t",  "uint32_t",  "uint64_t"};
// 받지 않는 낱말이다(PUD74 — subject 그 낱말): 흐름, 선언·저장·보간 수식어, 리소스·객체 타입,
// C++ 꼴 낱말.
constexpr StringView LexUnsupportedWords[] = {"return",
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
                                              "RaytracingAccelerationStructure"};
// 받지 않는 낱말 머리다(Texture1D·RWTexture2DArray·TextureCube 등).
constexpr StringView LexUnsupportedPrefixes[] = {"Texture", "RWTexture", "RasterizerOrdered"};

struct LexSymbol {
    StringView text;
    PlumeCodeTokenKind kind;
    PlumeCodeOperator operation;
};

// 긴 기호부터 맞춘다.
constexpr LexSymbol LexSymbols[] = {
    {"<<=", PlumeCodeTokenKind::Operator, PlumeCodeOperator::ShiftLeftAssign},
    {">>=", PlumeCodeTokenKind::Operator, PlumeCodeOperator::ShiftRightAssign},
    {"<=", PlumeCodeTokenKind::Operator, PlumeCodeOperator::LessEqual},
    {">=", PlumeCodeTokenKind::Operator, PlumeCodeOperator::GreaterEqual},
    {"==", PlumeCodeTokenKind::Operator, PlumeCodeOperator::Equal},
    {"!=", PlumeCodeTokenKind::Operator, PlumeCodeOperator::NotEqual},
    {"&&", PlumeCodeTokenKind::Operator, PlumeCodeOperator::LogicalAnd},
    {"||", PlumeCodeTokenKind::Operator, PlumeCodeOperator::LogicalOr},
    {"<<", PlumeCodeTokenKind::Operator, PlumeCodeOperator::ShiftLeft},
    {">>", PlumeCodeTokenKind::Operator, PlumeCodeOperator::ShiftRight},
    {"+=", PlumeCodeTokenKind::Operator, PlumeCodeOperator::AddAssign},
    {"-=", PlumeCodeTokenKind::Operator, PlumeCodeOperator::SubtractAssign},
    {"*=", PlumeCodeTokenKind::Operator, PlumeCodeOperator::MultiplyAssign},
    {"/=", PlumeCodeTokenKind::Operator, PlumeCodeOperator::DivideAssign},
    {"%=", PlumeCodeTokenKind::Operator, PlumeCodeOperator::RemainderAssign},
    {"&=", PlumeCodeTokenKind::Operator, PlumeCodeOperator::BitAndAssign},
    {"|=", PlumeCodeTokenKind::Operator, PlumeCodeOperator::BitOrAssign},
    {"^=", PlumeCodeTokenKind::Operator, PlumeCodeOperator::BitXorAssign},
    {"++", PlumeCodeTokenKind::Operator, PlumeCodeOperator::Increment},
    {"--", PlumeCodeTokenKind::Operator, PlumeCodeOperator::Decrement},
    {"=", PlumeCodeTokenKind::Operator, PlumeCodeOperator::Assign},
    {"+", PlumeCodeTokenKind::Operator, PlumeCodeOperator::Add},
    {"-", PlumeCodeTokenKind::Operator, PlumeCodeOperator::Subtract},
    {"*", PlumeCodeTokenKind::Operator, PlumeCodeOperator::Multiply},
    {"/", PlumeCodeTokenKind::Operator, PlumeCodeOperator::Divide},
    {"%", PlumeCodeTokenKind::Operator, PlumeCodeOperator::Remainder},
    {"<", PlumeCodeTokenKind::Operator, PlumeCodeOperator::Less},
    {">", PlumeCodeTokenKind::Operator, PlumeCodeOperator::Greater},
    {"&", PlumeCodeTokenKind::Operator, PlumeCodeOperator::BitAnd},
    {"|", PlumeCodeTokenKind::Operator, PlumeCodeOperator::BitOr},
    {"^", PlumeCodeTokenKind::Operator, PlumeCodeOperator::BitXor},
    {"!", PlumeCodeTokenKind::Operator, PlumeCodeOperator::LogicalNot},
    {"~", PlumeCodeTokenKind::Operator, PlumeCodeOperator::BitNot},
    {"(", PlumeCodeTokenKind::LeftParen, PlumeCodeOperator::None},
    {")", PlumeCodeTokenKind::RightParen, PlumeCodeOperator::None},
    {"{", PlumeCodeTokenKind::LeftBrace, PlumeCodeOperator::None},
    {"}", PlumeCodeTokenKind::RightBrace, PlumeCodeOperator::None},
    {"[", PlumeCodeTokenKind::LeftBracket, PlumeCodeOperator::None},
    {"]", PlumeCodeTokenKind::RightBracket, PlumeCodeOperator::None},
    {";", PlumeCodeTokenKind::Semicolon, PlumeCodeOperator::None},
    {",", PlumeCodeTokenKind::Comma, PlumeCodeOperator::None},
    {".", PlumeCodeTokenKind::Dot, PlumeCodeOperator::None},
    {"?", PlumeCodeTokenKind::Question, PlumeCodeOperator::None},
    {":", PlumeCodeTokenKind::Colon, PlumeCodeOperator::None}};

bool LexIsDigit(char character) noexcept {
    return character >= '0' && character <= '9';
}

bool LexIsHexDigit(char character) noexcept {
    return LexIsDigit(character) || (character >= 'a' && character <= 'f') ||
           (character >= 'A' && character <= 'F');
}

bool LexIsNameStart(char character) noexcept {
    return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
           character == '_';
}

bool LexIsNameChar(char character) noexcept {
    return LexIsNameStart(character) || LexIsDigit(character);
}

bool LexIsVectorDigit(char character) noexcept {
    return character >= LexMinVectorDigit && character <= LexMaxVectorDigit;
}

// rest가 ""·"N"·"NxM"(1–4)인가. columns·rows는 벡터 크기·행렬 꼴이다(""이면 0).
bool LexShapeSuffix(StringView rest, uint32& rows, uint32& columns) noexcept {
    rows = 0;
    columns = 0;
    const char* data = rest.Data();
    if (rest.IsEmpty()) {
        return true;
    }

    if (!LexIsVectorDigit(data[0])) {
        return false;
    }

    rows = static_cast<uint32>(data[0] - '0');
    if (rest.ByteCount() == 1) {
        return true;
    }

    if (rest.ByteCount() != 3 || data[1] != LexMatrixSeparator || !LexIsVectorDigit(data[2])) {
        return false;
    }

    columns = static_cast<uint32>(data[2] - '0');
    return true;
}

bool LexStartsWith(StringView text, StringView prefix) noexcept {
    return text.ByteCount() >= prefix.ByteCount() &&
           text.SliceBytes(0, prefix.ByteCount()) == prefix;
}

PlumeCodeTokenKind LexClassifyWord(StringView word) noexcept {
    if (word == "const") {
        return PlumeCodeTokenKind::ConstWord;
    }

    if (word == "if") {
        return PlumeCodeTokenKind::IfWord;
    }

    if (word == "else") {
        return PlumeCodeTokenKind::ElseWord;
    }

    if (word == "for") {
        return PlumeCodeTokenKind::ForWord;
    }

    if (word == "true") {
        return PlumeCodeTokenKind::TrueWord;
    }

    if (word == "false") {
        return PlumeCodeTokenKind::FalseWord;
    }

    if (word == LexSupportedMatrix) {
        return PlumeCodeTokenKind::TypeWord;
    }

    for (const StringView base : LexNumericBases) {
        uint32 rows = 0;
        uint32 columns = 0;
        if (!LexStartsWith(word, base) ||
            !LexShapeSuffix(word.SliceBytes(base.ByteCount(), word.ByteCount() - base.ByteCount()),
                            rows, columns)) {
            continue;
        }

        bool supported = false;
        for (const StringView accepted : LexSupportedBases) {
            supported = supported || accepted == base;
        }

        // 받는 꼴: 스칼라와 2–4 벡터(1 벡터·행렬은 float4x4만 — 위에서 걸렀다).
        constexpr uint32 LexMinVector = 2;
        if (supported && columns == 0 && (rows == 0 || rows >= LexMinVector)) {
            return PlumeCodeTokenKind::TypeWord;
        }

        return PlumeCodeTokenKind::UnsupportedWord;
    }

    for (const StringView unsupported : LexUnsupportedWords) {
        if (word == unsupported) {
            return PlumeCodeTokenKind::UnsupportedWord;
        }
    }

    for (const StringView prefix : LexUnsupportedPrefixes) {
        if (LexStartsWith(word, prefix)) {
            return PlumeCodeTokenKind::UnsupportedWord;
        }
    }

    return PlumeCodeTokenKind::Name;
}

// 원문을 byte로 걸으며 줄·열을 센다(줄 끝 \n·\r\n·단독 \r, 열은 코드 포인트 — 이어지는 byte는
// 세지 않는다).
class LexCursor {
public:
    explicit LexCursor(StringView code) noexcept : code_(code) {
    }

    bool AtEnd() const noexcept {
        return position_ >= code_.ByteCount();
    }

    char Peek(usize ahead = 0) const noexcept {
        const usize at = position_ + ahead;
        return at < code_.ByteCount() ? code_.Data()[at] : '\0';
    }

    usize Position() const noexcept {
        return position_;
    }

    uint32 Line() const noexcept {
        return line_;
    }

    uint32 Column() const noexcept {
        return count_ + 1;
    }

    bool LineHasToken() const noexcept {
        return lineHasToken_;
    }

    void MarkToken() noexcept {
        lineHasToken_ = true;
    }

    void Step() noexcept {
        const char character = code_.Data()[position_];
        ++position_;
        if (character == '\n' || character == '\r') {
            if (character == '\r' && Peek() == '\n') {
                ++position_;
            }

            ++line_;
            count_ = 0;
            lineHasToken_ = false;
            return;
        }

        if ((static_cast<uint8>(character) & LexContinuationMask) != LexContinuationBits) {
            ++count_;
        }
    }

    void Step(usize bytes) noexcept {
        for (usize index = 0; index < bytes && !AtEnd(); ++index) {
            Step();
        }
    }

    StringView Slice(usize start) const noexcept {
        return code_.SliceBytes(start, position_ - start);
    }

private:
    StringView code_;
    usize position_ = 0;
    uint32 line_ = 1;
    uint32 count_ = 0;
    bool lineHasToken_ = false;
};

// 코드 포인트 하나의 byte 수(잘못된 lead byte는 1)다.
usize LexCodePointBytes(char lead) noexcept {
    const uint8 byte = static_cast<uint8>(lead);
    if ((byte & LexTwoByteMask) == LexTwoByteBits) {
        return 2;
    }

    if ((byte & LexThreeByteMask) == LexThreeByteBits) {
        return 3;
    }

    return (byte & LexFourByteMask) == LexFourByteBits ? 4 : 1;
}

class LexState {
public:
    LexState(StringView code, Array<PlumeCodeToken>& out) noexcept : cursor_(code), out_(out) {
    }

    Result<void> Run() noexcept {
        while (true) {
            SkipSpaceAndComments();
            if (closed_) {
                if (auto pushed = Push(pending_); !pushed) {
                    return pushed;
                }

                break;
            }

            if (cursor_.AtEnd()) {
                break;
            }

            if (auto pushed = Next(); !pushed) {
                return pushed;
            }
        }

        PlumeCodeToken end;
        end.kind = PlumeCodeTokenKind::End;
        end.text = "end of code";
        end.line = endLine_ != 0 ? endLine_ : cursor_.Line();
        end.column = endLine_ != 0 ? endColumn_ : cursor_.Column();
        return Push(end);
    }

private:
    Result<void> Push(const PlumeCodeToken& token) noexcept {
        return out_.TryPushBack(token);
    }

    void SkipSpaceAndComments() noexcept {
        while (!cursor_.AtEnd()) {
            const char character = cursor_.Peek();
            if (character == ' ' || character == '\t' || character == '\n' || character == '\r' ||
                character == '\v' || character == '\f') {
                cursor_.Step();
                continue;
            }

            if (character == '/' && cursor_.Peek(1) == '/') {
                while (!cursor_.AtEnd() && cursor_.Peek() != '\n' && cursor_.Peek() != '\r') {
                    if (cursor_.Peek() == '\\' &&
                        (cursor_.Peek(1) == '\n' || cursor_.Peek(1) == '\r')) {
                        // 줄 이음은 전처리 단계라 받지 않는다(HLSL은 다음 줄까지 주석이다).
                        return;
                    }

                    cursor_.Step();
                }

                continue;
            }

            if (character == '/' && cursor_.Peek(1) == '*') {
                if (!SkipBlockComment()) {
                    return;
                }

                continue;
            }

            return;
        }
    }

    // 닫히지 않은 주석이면 Error 낱말을 남기고 거기서 끝낸다(false).
    bool SkipBlockComment() noexcept {
        const usize start = cursor_.Position();
        const uint32 line = cursor_.Line();
        const uint32 column = cursor_.Column();
        const bool lineHadToken = cursor_.LineHasToken();
        cursor_.Step(2);
        while (!cursor_.AtEnd()) {
            if (cursor_.Peek() == '*' && cursor_.Peek(1) == '/') {
                cursor_.Step(2);
                // 주석은 공백 하나라 줄을 넘어도 논리 줄은 주석 앞 줄에서 이어진다.
                if (lineHadToken) {
                    cursor_.MarkToken();
                }

                return true;
            }

            cursor_.Step();
        }

        PlumeCodeToken token;
        token.kind = PlumeCodeTokenKind::Error;
        token.code = PlumeCompileMessageCode::CodeSyntax;
        token.text = cursor_.Slice(start).SliceBytes(0, 2);
        token.line = line;
        token.column = column;
        endLine_ = cursor_.Line();
        endColumn_ = cursor_.Column();
        closed_ = true;
        pending_ = token;
        return false;
    }

    Result<void> Next() noexcept {
        PlumeCodeToken token;
        token.line = cursor_.Line();
        token.column = cursor_.Column();
        const bool lineStart = !cursor_.LineHasToken();
        cursor_.MarkToken();
        const usize start = cursor_.Position();
        const char character = cursor_.Peek();
        if (LexIsNameStart(character)) {
            while (LexIsNameChar(cursor_.Peek())) {
                cursor_.Step();
            }

            token.text = cursor_.Slice(start);
            if (token.text.ByteCount() > PlumeCodeMaxNameBytes) {
                token.kind = PlumeCodeTokenKind::Error;
                token.code = PlumeCompileMessageCode::CodeSyntax;
            } else {
                token.kind = LexClassifyWord(token.text);
            }

            return Push(token);
        }

        if (LexIsDigit(character) || (character == '.' && LexIsDigit(cursor_.Peek(1)))) {
            Number(start, token);
            return Push(token);
        }

        if (character == '"') {
            String(start, token);
            return Push(token);
        }

        if (character == '\\' &&
            (cursor_.Peek(1) == '\n' || cursor_.Peek(1) == '\r' || cursor_.Peek(1) == '\0')) {
            cursor_.Step();
            token.text = cursor_.Slice(start);
            token.kind = PlumeCodeTokenKind::Error;
            // 줄 이음(전처리)이다.
            token.code = PlumeCompileMessageCode::CodeUnsupported;
            return Push(token);
        }

        if (character == '#') {
            cursor_.Step();
            token.text = cursor_.Slice(start);
            token.kind = PlumeCodeTokenKind::Error;
            // 줄 첫 '#'은 전처리 지시다.
            token.code = lineStart ? PlumeCompileMessageCode::CodeUnsupported
                                   : PlumeCompileMessageCode::CodeSyntax;
            return Push(token);
        }

        for (const LexSymbol& symbol : LexSymbols) {
            bool matches = true;
            for (usize index = 0; index < symbol.text.ByteCount() && matches; ++index) {
                matches = cursor_.Peek(index) == symbol.text.Data()[index];
            }

            if (matches) {
                cursor_.Step(symbol.text.ByteCount());
                token.text = cursor_.Slice(start);
                token.kind = symbol.kind;
                token.operation = symbol.operation;
                return Push(token);
            }
        }

        // 그 밖 문자(비ASCII 포함 — 코드 포인트 하나).
        cursor_.Step(LexCodePointBytes(character));
        token.text = cursor_.Slice(start);
        token.kind = PlumeCodeTokenKind::Error;
        token.code = PlumeCompileMessageCode::CodeSyntax;
        return Push(token);
    }

    void SkipDigits(bool hex) noexcept {
        while (hex ? LexIsHexDigit(cursor_.Peek()) : LexIsDigit(cursor_.Peek())) {
            cursor_.Step();
        }
    }

    void Number(usize start, PlumeCodeToken& token) noexcept {
        token.kind = PlumeCodeTokenKind::Error;
        token.code = PlumeCompileMessageCode::CodeSyntax;
        if (cursor_.Peek() == '0' && (cursor_.Peek(1) == 'x' || cursor_.Peek(1) == 'X')) {
            cursor_.Step(2);
            const usize digitsStart = cursor_.Position();
            SkipDigits(true);
            const StringView digits = cursor_.Slice(digitsStart);
            const usize suffixStart = cursor_.Position();
            while (LexIsNameChar(cursor_.Peek())) {
                cursor_.Step();
            }

            token.text = cursor_.Slice(start);
            const StringView suffix = cursor_.Slice(suffixStart);
            if (digits.IsEmpty()) {
                return;
            }

            if (!suffix.IsEmpty()) {
                token.code = IntegerSuffix(suffix) ? PlumeCompileMessageCode::CodeUnsupported
                                                   : PlumeCompileMessageCode::CodeSyntax;
                return;
            }

            // 16진은 32 bit 그대로다(넘으면 CodeSyntax).
            auto value = TryParseUInt32(digits, LexHexBase);
            if (!value) {
                return;
            }

            token.kind = PlumeCodeTokenKind::Int;
            token.literal = value.Value();
            return;
        }

        SkipDigits(false);
        const usize integerEnd = cursor_.Position();
        bool real = false;
        if (cursor_.Peek() == '.') {
            real = true;
            cursor_.Step();
            SkipDigits(false);
        }

        const char exponent = cursor_.Peek();
        if ((exponent == 'e' || exponent == 'E') &&
            (LexIsDigit(cursor_.Peek(1)) ||
             ((cursor_.Peek(1) == '+' || cursor_.Peek(1) == '-') && LexIsDigit(cursor_.Peek(2))))) {
            real = true;
            cursor_.Step(2);
            SkipDigits(false);
        }

        const StringView body = cursor_.Slice(start);
        const usize suffixStart = cursor_.Position();
        while (LexIsNameChar(cursor_.Peek())) {
            cursor_.Step();
        }

        token.text = cursor_.Slice(start);
        const StringView suffix = cursor_.Slice(suffixStart);
        if (real) {
            const bool floatSuffix = suffix.ByteCount() == 1 && (suffix == "f" || suffix == "F" ||
                                                                 suffix == "h" || suffix == "H");
            if (!suffix.IsEmpty() && !floatSuffix) {
                // l·L은 double 리터럴이다(double은 받지 않는다).
                if (suffix == "l" || suffix == "L") {
                    token.code = PlumeCompileMessageCode::CodeUnsupported;
                }

                return;
            }

            auto value = TryParseFloat(body);
            if (!value) {
                // float로 넘치는 실수다(HLSL은 경고와 무한대).
                return;
            }

            const float parsed = value.Value();
            platform::MemoryCopy(&token.literal, &parsed, sizeof(parsed));
            token.kind = PlumeCodeTokenKind::Float;
            return;
        }

        if (!suffix.IsEmpty()) {
            token.code = IntegerSuffix(suffix) ? PlumeCompileMessageCode::CodeUnsupported
                                               : PlumeCompileMessageCode::CodeSyntax;
            return;
        }

        const StringView digits = body.SliceBytes(0, integerEnd - start);
        if (digits.ByteCount() > 1 && digits.Data()[0] == '0') {
            // 앞자리 0 십진(HLSL은 8진)이다.
            token.code = PlumeCompileMessageCode::CodeUnsupported;
            return;
        }

        auto value = TryParseUInt64(digits);
        if (!value || value.Value() > LexInt32MaxValue + 1) {
            return;
        }

        token.kind = value.Value() > LexInt32MaxValue ? PlumeCodeTokenKind::IntNegativeOnly
                                                      : PlumeCodeTokenKind::Int;
        token.literal =
            value.Value() > LexInt32MaxValue ? LexInt32MinBits : static_cast<uint32>(value.Value());
    }

    // 정수 접미사(u·U·l·L 조합)인가.
    static bool IntegerSuffix(StringView suffix) noexcept {
        for (const char character : suffix) {
            if (character != 'u' && character != 'U' && character != 'l' && character != 'L') {
                return false;
            }
        }

        return true;
    }

    // 문자열은 PU7 포트 호출 전에는 CodeUnsupported(닫히지 않으면 CodeSyntax, subject '"')다.
    void String(usize start, PlumeCodeToken& token) noexcept {
        token.kind = PlumeCodeTokenKind::Error;
        cursor_.Step();
        while (!cursor_.AtEnd() && cursor_.Peek() != '"' && cursor_.Peek() != '\n' &&
               cursor_.Peek() != '\r') {
            if (cursor_.Peek() == '\\' && cursor_.Peek(1) != '\n' && cursor_.Peek(1) != '\r') {
                cursor_.Step();
            }

            cursor_.Step();
        }

        if (cursor_.Peek() != '"') {
            token.code = PlumeCompileMessageCode::CodeSyntax;
            token.text = cursor_.Slice(start).SliceBytes(0, 1);
            return;
        }

        cursor_.Step();
        token.code = PlumeCompileMessageCode::CodeUnsupported;
        token.text = cursor_.Slice(start);
    }

    LexCursor cursor_;
    Array<PlumeCodeToken>& out_;
    // 닫히지 않은 주석의 Error 낱말이다(closed_면 마지막 낱말).
    PlumeCodeToken pending_;
    bool closed_ = false;
    uint32 endLine_ = 0;
    uint32 endColumn_ = 0;
};

} // namespace

Result<void> LexPlumeCode(StringView code, Array<PlumeCodeToken>& out) noexcept {
    LexState state(code, out);
    return state.Run();
}

} // namespace rocks::plume_compiler_detail
