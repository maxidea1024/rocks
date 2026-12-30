#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Loc.h>
#include <SparksCompiler/SyntaxTree.h>

// `Loc` 호출의 구문 규칙이다. 타입 검사(CheckLocalized.cpp)와 구문 수집(LocCalls.cpp)이 함께 쓴다.
// 키·원문이 이름 없는 문자열 리터럴이라는 규칙과 예약 라벨이 두 곳에서 달라지지 않게 한다.

namespace rocks::sparks::detail {

inline constexpr StringView LocCallName = "Loc";

// 번역자용 예약 라벨이다(Localization 6.3절 — 서식 인자 이름으로 쓸 수 없다).
inline constexpr StringView LocNoteLabel = "Note";
inline constexpr StringView LocMaxCharsLabel = "MaxChars";

// `MaxChars`의 상한이다(코드 문구 원문의 상한과 같다).
inline constexpr uint64 MaxLocMaxChars = MaxTextLiteralBytes;

// 이름 없는 앞 인자(키·원문)의 수다.
inline constexpr usize LocLeadingArguments = 2;

// 진단 문장 하나다.
struct LocFormMessage {
    StringView message;
    StringView explanation;
    StringView fix;
};

inline constexpr LocFormMessage LocCountMessage{"'Loc' takes a key and a source text.", "",
                                                "Write it as in 'Loc(\"Hud.Title\", \"Title\")'."};
inline constexpr LocFormMessage LocKeyFormMessage{
    "'Loc' takes the key as a string literal without interpolation.",
    "The key names the text for translators and is checked when compiling.",
    "Write it as in 'Loc(\"Hud.Title\", \"Title\")'."};
inline constexpr LocFormMessage LocSourceFormMessage{
    "'Loc' takes the source text as a string literal without interpolation.",
    "The source text is what translators translate, so it is written in the source; values go in "
    "named arguments.",
    "Write it as in 'Loc(\"Hud.Hp\", \"HP {Current}\", Current: hp)'."};
inline constexpr LocFormMessage LocNoteFormMessage{
    "'Note' takes a string literal without interpolation.",
    "The note is shown to translators and is read when compiling.",
    "Write it as in 'Note: \"Pause menu button.\"'."};

// node가 보간 없는 문자열 리터럴(`"..."`·`@"..."`)인지다. NoNode는 거짓이다.
bool IsPlainStringNode(const SyntaxTree& tree, uint32 node) noexcept;

// 보간 없는 문자열 리터럴 node의 값(escape를 푼 UTF-8)을 out에 둔다(out을 먼저 비운다). text는
// tree를 만든 파일의 원문이다. 실패: 할당 실패.
Result<void> DecodeStringNode(StringView text, const SyntaxTree& tree, uint32 node,
                              Array<char>& out) noexcept;

} // namespace rocks::sparks::detail
