#pragma once

#include <Core/Result.h>
#include <Core/Text/Json.h>
#include <Localization/Text.h>

// 문구를 사람이 읽고 고칠 수 있는 JSON 값으로 쓰고 읽는다(Docs/Design/Localization 4.9절 "LZ17 구현
// 규칙" — UE FTextStringHelper가 FText를 `LOCGEN_…` 글자로 쓰고 읽는 자리). 리플렉션
// JSON(ReflectionText의 ExportJson·ImportJson)이 쓰므로 ROCKS_PROPERTY Text는 이 헤더를 직접 부르지
// 않아도 된다. 자기 JSON 형식에 문구를 담는 쪽이 부른다. 크기·속도가 중요한 저장과 전송은 byte
// 형식(Localization/TextHistory.h)을 쓴다.
//
// 표기(객체의 멤버는 적힌 것과 정확히 같아야 한다):
//   빈 Text            null
//   Invariant          "글자"
//   Localized          {"id": "<36자 소문자>", "revision": 3, "source": "원문"}
//   코드 문구(Loc)      {"key": "Game.Joined", "source": "{Player} joined"}
//   Text::Format       {"format": <잎 문구>, "args": {"Player": "Mina", "Count": {"int64": 3}}}
//   Text::Integer      {"integer": 3}
//   ToUpper·ToLower    {"upper": <문구>}, {"lower": <문구>}
//   Format 인자에만     {"int64": -3}, {"uint64": 3}, {"double": 1.5}(비유한은 "nan"·"inf"·"-inf",
//                      Json5 문서면 NaN·Infinity·-Infinity도 읽는다),
//                      {"utcTime": "2026-12-26T03:04:05Z"}, {"wallTime": "2026-12-26T03:04:05"},
//                      {"duration": "01:30:00"}, {"currency": "USD", "amount": 1.5},
//                      {"currency": "USD", "minorUnits": 150, "digits": 2}
namespace rocks {

// 문구 JSON 하나를 읽은 보고다(ReadTextJson의 출력).
struct TextJsonReport {
    // 읽기를 거부한 까닭의 짧은 영어 설명이다(정적 문자열). 비면 값이 틀린 것이 아니다(성공이거나
    // 할당 실패).
    StringView problem;
    // problem이 가리키는 값의 위치다(problem이 비면 뜻이 없다).
    JsonPosition position;
    // 읽은 문구의 크기다: 잎은 글자 멤버의 byte 수, 조합 문구는 이력 byte 수(TextHistory.h). 입력
    // 크기 한도를 세는 쪽이 쓴다. 실패하면 0이다.
    usize inputBytes = 0;
};

// text를 writer의 다음 값으로 쓴다(객체 안이면 Key를 부른 뒤). 조합 문구는 푼 글자가 아니라 이력을
// 쓰므로 읽은 쪽이 자기 언어로 다시 푼다. NaN은 부호·payload 없이 "nan"이고 빈 평문
// (Text::FromValue(""))은 ""라 빈 Text로 읽힌다. 그 밖의 값은 다시 읽으면 비트까지 같다. text는
// 바꾸지 않는다.
// 오류: 메타데이터 문구(Text::Metadata)거나 이력 안에 있으면 Unsupported, 이력이 TextHistory.h의
// 한도를 넘거나 writer의 중첩 한도를 넘으면 CapacityExceeded, 그 밖은 writer·할당의 오류다.
// 실패하면 writer에 쓰다 만 내용이 남을 수 있다(그 출력은 버린다).
//
// 사용 예:
//   Result<void> written = writer.Key("title");
//   if (written) { written = WriteTextJson(title, writer); }
ROCKS_LOCALIZATION_API Result<void> WriteTextJson(const Text& text, JsonWriter& writer) noexcept;

// WriteTextJson이 쓴(또는 사람이 고친) value를 문구로 읽는다. 빈 문자열과 null은 빈 Text다. 코드
// 문구는 키로 지금 원문을 찾는다(Text::CodeLiteral — 이 프로세스에 없는 키는 한 번 알리고 적힌
// 원문을 쓴다). pattern과 인자는 대조하지 않는다: 없는 인자는 `{Name}`으로 보인다(ReadTextHistory와
// 같다). value의 문서는 호출 동안만 살아 있으면 된다. 네트워크 상대가 보낸 JSON에는 쓰지 않는다
// (키를 지어낼 수 있다 — Localization/ReceivedText.h).
// 오류: 표기가 틀리면 InvalidArgument, TextHistory.h의 한도를 넘으면 CapacityExceeded이고 둘 다
// report.problem·position이 까닭과 자리다. 할당 실패(시험 override)는 그 오류이고 problem이 비어
// 있다. 전제: value.IsValid()(아니면 Fatal).
//
// 사용 예:
//   TextJsonReport report;
//   auto title = ReadTextJson(document.Root().Find("title"), report);
//   if (!title && !report.problem.IsEmpty()) {
//       Report(report.position.line, report.position.column, report.problem);
//   }
ROCKS_LOCALIZATION_API Result<Text> ReadTextJson(JsonValue value, TextJsonReport& report) noexcept;

} // namespace rocks
