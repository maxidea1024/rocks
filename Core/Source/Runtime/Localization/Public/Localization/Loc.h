#pragma once

#include <Localization/Text.h>
#include <Localization/TextKey.h>
#include <Platform/Memory.h>

// 코드에 쓰는 화면 문구다(Docs/Design/Localization 4장). 번역할 문구는 Loc("키", "원문"), 번역하지
// 않는 고정 문구는 Invariant("원문"), 실행 중 값은 Text::FromValue로 만든다.
//
// 사용 예:
//   menu.AddEntry(Loc("Transform.Copy", "Copy"), copyAction);
//   Loc("Hud.Ok", "OK", {.note = "Confirm button on the pause menu.", .maxChars = 8})
//   constexpr TextLiteral EmptyThemeText = Loc("ColorTheme.Empty", "No Colors Added Yet");
//   Text title = Loc("Asset.Title", "Asset {Name}").Format({{"Name", name}});
//   MakePlainLabel(allocator, shaper, Invariant("X"), fontSize);
//
// rocks namespace 밖의 코드는 rocks::Loc을 쓰거나 함수 안에서 using rocks::Loc;을 쓴다(cpp의
// namespace 범위 using 선언은 유니티 빌드 규칙으로 금지).
namespace rocks {

// 코드 문구 원문의 최대 byte 수다(4.5절 — 실행 중 값의 상한 MaxTextSourceBytes보다 훨씬 작다).
inline constexpr usize MaxTextLiteralBytes = 4096;

// 번역자 메모의 최대 byte 수다.
inline constexpr usize MaxTextNoteBytes = 512;

// LocInfo::maxChars의 최대값이다.
inline constexpr uint32 MaxTextMaxChars = 4096;

// 번역자에게 주는 정보다. Loc이 컴파일 때 검사만 하고 실행 파일에 담지 않는다(수집 도구가 소스에서
// 읽는다). 지정 초기화와 리터럴 값으로만 쓴다.
//
// 사용 예:
//   Loc("File.Open", "Open", {.note = "Verb. Opens a file."})
struct LocInfo {
    // 문맥 설명(영어)이다. 쓰인 화면, 품사, 인자 값의 예. 없으면 nullptr.
    const char* note = nullptr;
    // 번역문 글자 수(코드포인트) 한도다. 0이면 없음.
    uint32 maxChars = 0;
};

namespace detail {

// Loc·Invariant가 규칙 위반을 컴파일 오류로 알리는 표지 함수다. constexpr이 아니므로 상수 평가
// 중에 부르면 컴파일이 실패하고 진단에 이 함수 이름이 그대로 나온다(LogCategory와 같은 방식).
// 인자는 문제가 있는 byte 위치다. Loc·Invariant가 consteval이라 런타임에 부를 일이 없다.
inline void LocError_NotNullTerminated() noexcept {
}

inline void LocError_EmptyKey() noexcept {
}

inline void LocError_KeyEmptySegment(usize byteIndex) noexcept {
    (void)byteIndex;
}

inline void LocError_KeyInvalidCharacter(usize byteIndex) noexcept {
    (void)byteIndex;
}

inline void LocError_EmptySource() noexcept {
}

inline void LocError_SourceContainsNul(usize byteIndex) noexcept {
    (void)byteIndex;
}

inline void LocError_NoteTooLong() noexcept {
}

inline void LocError_MaxCharsTooLarge() noexcept {
}

// 원문 글자 수(서식 자리 제외 — 선택 인자는 가장 긴 case)가 maxChars를 넘는다.
inline void LocError_SourceLongerThanMaxChars(usize sourceChars) noexcept {
    (void)sourceChars;
}

// 서식 문법 오류다(5.2절). 인자는 오류를 알아챈 원문 byte 위치다.
inline void LocError_PatternUnmatchedCloseBrace(usize byteIndex) noexcept {
    (void)byteIndex;
}

inline void LocError_PatternUnclosedArgument(usize byteIndex) noexcept {
    (void)byteIndex;
}

inline void LocError_PatternInvalidArgumentName(usize byteIndex) noexcept {
    (void)byteIndex;
}

inline void LocError_PatternInvalidArgumentSyntax(usize byteIndex) noexcept {
    (void)byteIndex;
}

inline void LocError_PatternUnknownArgumentType(usize byteIndex) noexcept {
    (void)byteIndex;
}

inline void LocError_PatternInvalidNumberStyle(usize byteIndex) noexcept {
    (void)byteIndex;
}

inline void LocError_PatternInvalidDateTimeStyle(usize byteIndex) noexcept {
    (void)byteIndex;
}

inline void LocError_PatternInvalidSelector(usize byteIndex) noexcept {
    (void)byteIndex;
}

inline void LocError_PatternDuplicateSelector(usize byteIndex) noexcept {
    (void)byteIndex;
}

inline void LocError_PatternMissingCaseBody(usize byteIndex) noexcept {
    (void)byteIndex;
}

inline void LocError_PatternUnclosedCase(usize byteIndex) noexcept {
    (void)byteIndex;
}

inline void LocError_PatternMissingOtherCase(usize byteIndex) noexcept {
    (void)byteIndex;
}

inline void LocError_PatternTooManyCases(usize byteIndex) noexcept {
    (void)byteIndex;
}

inline void LocError_PatternTooDeep(usize byteIndex) noexcept {
    (void)byteIndex;
}

inline void LocError_PatternInvalidJosaParticle(usize byteIndex) noexcept {
    (void)byteIndex;
}

inline void LocError_PatternTooManyArguments(usize byteIndex) noexcept {
    (void)byteIndex;
}

inline void LocError_PatternConflictingArgumentKinds(usize byteIndex) noexcept {
    (void)byteIndex;
}

// 검사기의 내부 상태(작은 칸 넘침·멈춤)가 그대로 나왔다 — 문법 오류가 아니라 검사기 회귀다.
inline void LocError_PatternInternal(usize byteIndex) noexcept {
    (void)byteIndex;
}

// 컴파일 시간 메모: 상수 평가기는 루프 한 바퀴가 비싸다(clang 22 — Loc 1만 개에서 원문 byte를 한
// 번 훑는 것만으로 1초 넘게 는다, Docs/Design/Localization 11장 LZ1b 측정). 그래서 원문은 훑지
// 않는다: NUL은 내장 strlen(CStringLength — 해석 루프가 아니다)으로 보고, UTF-8은 첫 intern 때
// 검사한다(잘못된 UTF-8은 \x 이스케이프로만 생긴다 — 소스의 잘못된 인코딩은 컴파일러가 -Werror로
// 막는다). 짧은 키만 루프로 본다.

// 리터럴 배열의 끝이 NUL인지 본다(끝 NUL 하나만 원문 밖이다).
template <usize Bytes>
consteval void CheckTextLiteralTerminator(const char (&text)[Bytes]) noexcept {
    if (text[Bytes - 1] != '\0') {
        LocError_NotNullTerminated();
    }
}

// 키 문법(4.3절): Segment ('.' Segment)*, Segment = [A-Za-z0-9_]+. bytes는 끝 NUL을 뺀 길이다.
consteval void CheckTextKey(const char* key, usize bytes) noexcept {
    if (bytes == 0) {
        LocError_EmptyKey();
        return;
    }

    bool segmentStart = true;
    for (usize index = 0; index < bytes; ++index) {
        const char value = key[index];
        if (value == '.') {
            if (segmentStart) {
                LocError_KeyEmptySegment(index);
            }

            segmentStart = true;
            continue;
        }

        // 부호 없는 뺄셈 하나로 범위를 본다(비교 수가 곧 평가 비용이다).
        if (static_cast<uint8>(value - 'a') > 25 && static_cast<uint8>(value - 'A') > 25 &&
            static_cast<uint8>(value - '0') > 9 && value != '_') {
            LocError_KeyInvalidCharacter(index);
        }

        segmentStart = false;
    }

    if (segmentStart) {
        LocError_KeyEmptySegment(bytes);
    }
}

// 원문: 비어 있지 않음, NUL 없음. UTF-8은 첫 intern(실행 중 — Fatal)과 수집 도구가, 서식 문법은
// CheckLocPattern이 본다.
consteval void CheckTextLiteralSource(const char* source, usize bytes) noexcept {
    if (bytes == 0) {
        LocError_EmptySource();
    }

    if (const usize length = platform::CStringLength(source); length != bytes) {
        LocError_SourceContainsNul(length);
    }
}

// 서식 문법 오류를 그 표지 함수로 알린다.
consteval void ReportTextPatternFailure(TextPatternFailure failure) noexcept {
    switch (failure.error) {
    case TextPatternError::None:
        break;
    case TextPatternError::Stopped:
    case TextPatternError::ScratchFull:
        LocError_PatternInternal(failure.offset);
        break;
    case TextPatternError::UnmatchedCloseBrace:
        LocError_PatternUnmatchedCloseBrace(failure.offset);
        break;
    case TextPatternError::UnclosedArgument:
        LocError_PatternUnclosedArgument(failure.offset);
        break;
    case TextPatternError::InvalidArgumentName:
        LocError_PatternInvalidArgumentName(failure.offset);
        break;
    case TextPatternError::InvalidArgumentSyntax:
        LocError_PatternInvalidArgumentSyntax(failure.offset);
        break;
    case TextPatternError::UnknownArgumentType:
        LocError_PatternUnknownArgumentType(failure.offset);
        break;
    case TextPatternError::InvalidNumberStyle:
        LocError_PatternInvalidNumberStyle(failure.offset);
        break;
    case TextPatternError::InvalidDateTimeStyle:
        LocError_PatternInvalidDateTimeStyle(failure.offset);
        break;
    case TextPatternError::InvalidSelector:
        LocError_PatternInvalidSelector(failure.offset);
        break;
    case TextPatternError::DuplicateSelector:
        LocError_PatternDuplicateSelector(failure.offset);
        break;
    case TextPatternError::MissingCaseBody:
        LocError_PatternMissingCaseBody(failure.offset);
        break;
    case TextPatternError::UnclosedCase:
        LocError_PatternUnclosedCase(failure.offset);
        break;
    case TextPatternError::MissingOtherCase:
        LocError_PatternMissingOtherCase(failure.offset);
        break;
    case TextPatternError::TooManyCases:
        LocError_PatternTooManyCases(failure.offset);
        break;
    case TextPatternError::TooDeep:
        LocError_PatternTooDeep(failure.offset);
        break;
    case TextPatternError::InvalidJosaParticle:
        LocError_PatternInvalidJosaParticle(failure.offset);
        break;
    case TextPatternError::TooManyArguments:
        LocError_PatternTooManyArguments(failure.offset);
        break;
    case TextPatternError::ConflictingArgumentKinds:
        LocError_PatternConflictingArgumentKinds(failure.offset);
        break;
    }
}

// Loc 원문의 서식 문법(5.2절)과 글자 수 한도를 본다. 원문에 { 나 } 가 없으면 문법 오류가 있을 수
// 없어 훑지 않는다(내장 memchr — 해석 루프 없음). maxChars가 있으면 글자 수를 세려고 늘 읽는다.
consteval void CheckLocPattern(const char* source, usize bytes, uint32 maxChars) noexcept {
    const bool braces = platform::FindByte(source, '{', bytes) != nullptr ||
                        platform::FindByte(source, '}', bytes) != nullptr;
    if (!braces && maxChars == 0) {
        return;
    }

    usize chars = 0;
    const TextPatternFailure failure =
        ValidateTextPattern(StringView(source, bytes), maxChars != 0 ? &chars : nullptr);
    if (failure.Failed()) {
        ReportTextPatternFailure(failure);
        return;
    }

    if (maxChars != 0 && chars > maxChars) {
        LocError_SourceLongerThanMaxChars(chars);
    }
}

// 메모(NUL 종료 문자열)의 길이와 글자 수 한도. 메모의 UTF-8은 수집 도구가 본다(실행 파일에 남지
// 않는다). maxChars와 원문 글자 수의 대조는 CheckLocPattern이 한다.
consteval void CheckLocInfo(const LocInfo& info) noexcept {
    if (info.note && platform::CStringLength(info.note) > MaxTextNoteBytes) {
        LocError_NoteTooLong();
    }

    if (info.maxChars > MaxTextMaxChars) {
        LocError_MaxCharsTooLarge();
    }
}

} // namespace detail

class TextLiteral;

template <usize KeyBytes, usize SourceBytes>
consteval TextLiteral Loc(const char (&key)[KeyBytes], const char (&source)[SourceBytes],
                          LocInfo info = {}) noexcept;

template <usize SourceBytes>
consteval TextLiteral Invariant(const char (&source)[SourceBytes]) noexcept;

namespace detail {

// 코드 문구 리터럴의 intern 노드를 Text로 돌려준다(4.4절 — TextIntern.cpp). key·source는
// TextLiteral의 Key()·Source()이고 정적 저장소를 가리켜야 한다(주소가 빠른 길의 열쇠다). key의
// 데이터가 null이면 Invariant다. 같은 리터럴의 두 번째 변환부터는 찾기만 하고 할당하지 않는다.
// Fatal: 원문이 유효 UTF-8이 아님(첫 변환 때 검사 — LD28), 할당 실패.
ROCKS_LOCALIZATION_API Text InternTextLiteral(StringView key, StringView source) noexcept;

} // namespace detail

// 코드에 쓴 문구 하나다(Docs/Design/Localization 4.2절). Loc·Invariant만 만들 수 있다(생성자가
// private이고 두 함수가 friend다). 그래서 실행 중 문자열로 TextLiteral을 만들 수 없고, 모든
// TextLiteral은 컴파일 때 검사를 거친 문자열 리터럴을 가리킨다. 값은 포인터와 길이뿐이라 복사가
// 싸다.
//
// Text로는 암묵 변환된다(intern 표 — 4.4절): 처음 변환이 key·원문을 문구 allocator에 복사한 노드를
// 만들고, 그 뒤로는 찾기만 한다. 노드는 프로세스 끝까지 살므로 모듈을 내려도 Text가 유효하다.
//
// 사용 예:
//   Text label = Loc("Shell.Save", "Save");
//   widget.SetToolTip(Loc("Shell.SaveToolTip", "Save the current level."));
class TextLiteral {
public:
    // 키다. Invariant이면 비어 있다(데이터도 null).
    constexpr StringView Key() const noexcept {
        return StringView(key_, keyBytes_);
    }

    // 원문(영어)이다. 끝 NUL을 포함하지 않으며 정적 저장소를 가리킨다. UTF-8은 첫 Text 변환 때
    // 검사하므로(LD28) 변환 전에 이 값을 바로 표시하거나 저장하지 않는다(Text로 바꿔 쓴다).
    constexpr StringView Source() const noexcept {
        return StringView(source_, sourceBytes_);
    }

    // 번역하지 않는 고정 문구(Invariant)인지다.
    constexpr bool IsInvariant() const noexcept {
        return key_ == nullptr;
    }

    // intern 노드를 가리키는 Text다(할당 없음 — 첫 변환만 노드를 만든다).
    operator Text() const noexcept {
        return detail::InternTextLiteral(Key(), Source());
    }

    // 인자를 넣은 Text다(Text::Format과 같은 계약 — 인자 이름 집합이 원문과 같아야 하고, 어기면
    // 코드 버그라 Fatal이다. 원문의 인자 목록은 intern 때 한 번 모아 둔다).
    //
    // 사용 예:
    //   Text line = Loc("Asset.Count", "{Count} assets").Format({{"Count", count}});
    template <usize Count>
    Text Format(const TextArgument (&arguments)[Count]) const noexcept {
        return Text::Format(detail::InternTextLiteral(Key(), Source()),
                            Span<const TextArgument>(arguments, Count));
    }

    Text Format(Span<const TextArgument> arguments) const noexcept {
        return Text::Format(detail::InternTextLiteral(Key(), Source()), arguments);
    }

private:
    constexpr TextLiteral(const char* key, usize keyBytes, const char* source,
                          usize sourceBytes) noexcept
        : key_(key), source_(source), keyBytes_(static_cast<uint32>(keyBytes)),
          sourceBytes_(static_cast<uint32>(sourceBytes)) {
    }

    const char* key_ = nullptr;
    const char* source_ = nullptr;
    uint32 keyBytes_ = 0;
    uint32 sourceBytes_ = 0;

    template <usize KeyBytes, usize SourceBytes>
    friend consteval TextLiteral Loc(const char (&key)[KeyBytes], const char (&source)[SourceBytes],
                                     LocInfo info) noexcept;

    template <usize SourceBytes>
    friend consteval TextLiteral Invariant(const char (&source)[SourceBytes]) noexcept;
};

// 번역할 코드 문구다. key는 문구의 정체성(TextId — 4.3절)이고 source는 영어 원문이다. 둘 다 문자열
// 리터럴이어야 하며 규칙 위반은 컴파일 오류다(4.5절 — 진단에 detail::LocError_* 이름이 나온다).
// - key: Segment ('.' Segment)*, Segment = [A-Za-z0-9_]+, MaxTextKeyBytes 이하. 첫 segment는 영역
//   (Transform·Shell·Hud …), 나머지는 PascalCase를 권한다.
// - source: 비어 있지 않음, NUL 없음, MaxTextLiteralBytes 이하. 유효 UTF-8이어야 한다(첫 변환 때
//   검사 — 아니면 Fatal. 컴파일 시간을 아끼려고 컴파일 때 원문 byte를 훑지 않는다).
// - info: 번역자 메모(MaxTextNoteBytes 이하, 유효 UTF-8은 수집 도구가 본다)와 글자 수 한도
//   (MaxTextMaxChars 이하).
template <usize KeyBytes, usize SourceBytes>
consteval TextLiteral Loc(const char (&key)[KeyBytes], const char (&source)[SourceBytes],
                          LocInfo info) noexcept {
    static_assert(KeyBytes - 1 <= MaxTextKeyBytes, "Text key exceeds MaxTextKeyBytes");
    static_assert(SourceBytes - 1 <= MaxTextLiteralBytes,
                  "Text source exceeds MaxTextLiteralBytes");
    detail::CheckTextLiteralTerminator(key);
    detail::CheckTextLiteralTerminator(source);
    detail::CheckTextKey(key, KeyBytes - 1);
    detail::CheckTextLiteralSource(source, SourceBytes - 1);
    detail::CheckLocInfo(info);
    detail::CheckLocPattern(source, SourceBytes - 1, info.maxChars);
    return TextLiteral(key, KeyBytes - 1, source, SourceBytes - 1);
}

// 번역하지 않는 고정 문구다(기호, 제품 이름, 단위 표기 등). source는 비어 있지 않은 리터럴이고
// NUL이 없으며 MaxTextLiteralBytes 이하다. 유효 UTF-8이어야 한다(첫 변환 때 검사 — 아니면 Fatal).
// 서식 문법으로 읽지 않는다(글자 그대로 — 5.2절).
template <usize SourceBytes>
consteval TextLiteral Invariant(const char (&source)[SourceBytes]) noexcept {
    static_assert(SourceBytes - 1 <= MaxTextLiteralBytes,
                  "Text source exceeds MaxTextLiteralBytes");
    detail::CheckTextLiteralTerminator(source);
    detail::CheckTextLiteralSource(source, SourceBytes - 1);
    return TextLiteral(nullptr, 0, source, SourceBytes - 1);
}

inline TextArgumentValue::TextArgumentValue(const TextLiteral& value) noexcept
    : kind_(Kind::Literal), literalKey_(value.Key()), literalSource_(value.Source()) {
}

} // namespace rocks
