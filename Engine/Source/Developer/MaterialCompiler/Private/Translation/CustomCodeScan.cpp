#include "CustomCodeScan.h"

#include "CustomCodeReader.h"

// Custom HLSL V13 토큰 검사다(Docs/Design/MaterialSystem 6.13절 MS2f5).
namespace rocks::material::detail {

namespace {

constexpr StringView CustomForbiddenWords[CustomForbiddenWordCount] = {
    "register", "cbuffer", "tbuffer", "groupshared", "static", "_Pragma", "__pragma"};

// 생성 원문의 텍스처 이름 앞부분이다(MaterialSourceWriter가 slot 번호를 붙인다).
constexpr StringView CustomGeneratedTexturePrefix = "MaterialTexture";

bool IsScanIdentifierStart(char character) noexcept {
    return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
           character == '_';
}

// 생성 원문이 텍스처에 붙인 이름(MaterialTexture<번호>…)인가다.
bool NamesGeneratedTexture(StringView word) noexcept {
    const usize prefix = CustomGeneratedTexturePrefix.ByteCount();
    return word.StartsWith(CustomGeneratedTexturePrefix, StringComparison::CaseSensitive) &&
           word.ByteCount() > prefix && word.Data()[prefix] >= '0' && word.Data()[prefix] <= '9';
}

} // namespace

StringView CustomForbiddenWord(usize index) noexcept {
    return index < CustomForbiddenWordCount ? CustomForbiddenWords[index] : StringView();
}

bool IsCustomIdentifierPart(char character) noexcept {
    return IsScanIdentifierStart(character) || (character >= '0' && character <= '9');
}

bool IsCustomLineEnd(char character) noexcept {
    return character == '\n' || character == '\r';
}

bool IsCustomIdentifier(StringView text) noexcept {
    if (text.IsEmpty() || !IsScanIdentifierStart(text.Data()[0])) {
        return false;
    }

    for (usize at = 1; at < text.ByteCount(); ++at) {
        if (!IsCustomIdentifierPart(text.Data()[at])) {
            return false;
        }
    }

    return true;
}

void ScanCustomCode(StringView code, CustomCodeScan& scan) noexcept {
    const char* text = code.Data();
    const usize size = code.ByteCount();
    // 지금 보는 문자 앞이 \ 와 공백뿐인가다.
    bool afterBackslash = false;
    for (usize at = 0; at < size; ++at) {
        const char character = text[at];
        scan.lineContinuation =
            scan.lineContinuation || (afterBackslash && IsCustomLineEnd(character));
        const bool blank =
            character == ' ' || character == '\t' || character == '\v' || character == '\f';
        afterBackslash = character == '\\' || (afterBackslash && blank);
    }

    int64 depth = 0;
    // # 를 본 뒤 지시 이름(다음 식별자)을 기다리는가.
    bool afterHash = false;
    // 식별자 clip 바로 뒤의 토큰인가.
    bool afterClip = false;
    CustomCodeReader reader(code);
    for (CustomCodeToken token = reader.Next(); token.kind != CustomCodeTokenKind::End;
         token = reader.Next()) {
        if (token.kind == CustomCodeTokenKind::Word) {
            if (afterHash) {
                scan.directiveName = token.text;
            }

            for (usize index = 0; index < CustomForbiddenWordCount; ++index) {
                scan.words[index] = scan.words[index] || token.text == CustomForbiddenWords[index];
            }

            scan.discardWord = scan.discardWord || token.IsWord("discard");
            if (scan.generatedTexture.IsEmpty() && NamesGeneratedTexture(token.text)) {
                scan.generatedTexture = token.text;
            }
        }

        scan.clipCall = scan.clipCall || (afterClip && token.IsSymbol('('));
        afterClip = token.IsWord("clip");
        // 첫 # 만 이름을 기록한다(## 연산자·지시 모두 막는다).
        afterHash = token.IsSymbol('#') && !scan.directive;
        scan.directive = scan.directive || token.IsSymbol('#');
        depth += token.IsSymbol('{') ? 1 : 0;
        depth -= token.IsSymbol('}') ? 1 : 0;
        scan.closesBody = scan.closesBody || depth < 0;
    }

    scan.comment = reader.SawComment();
    scan.unterminatedComment = reader.SawUnterminatedComment();
    scan.unterminatedString = reader.SawUnterminatedString();
    scan.leavesOpen = depth > 0;
}

} // namespace rocks::material::detail
