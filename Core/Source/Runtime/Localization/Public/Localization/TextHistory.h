#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Localization/Text.h>

// 조합 문구(Text::Format·Integer·ToUpper·ToLower가 만든 이력)를 byte로 싣고
// 되살린다(Docs/Design/Localization 4.9절 "LZ7 구현 규칙" — UE FText 직렬화가 FTextHistory를 싣는
// 자리). 푼 글자가 아니라 이력을 실으므로 읽은 쪽이 자기 언어로 다시 푼다: 서버가 보낸 "{Player}
// joined"를 클라이언트가 한국어로 보이고, 세이브 파일의 문구가 언어를 바꾼 뒤에도 맞게 보인다.
//
// 잎 문구(빈 Text·Invariant·Localized·코드 문구)는 이 형식이 아니라 Text::TryGetPersistentForm의
// 형태로 저장한다. 리플렉션 codec(wire Text)이 둘을 갈라 쓰므로, ROCKS_PROPERTY Text를 저장하는
// 코드는 이 헤더를 직접 부르지 않아도 된다. 자기 형식을 쓰는 쪽(네트워크 복제 등)이 부른다.
// 네트워크 상대가 보낸 이력은 ReadTextHistory가 아니라 Localization/ReceivedText.h로 읽는다.
//
// byte 문법(little-endian): 노드 = 표지 u8 + 내용. 1 Invariant(원문), 2 Localized(id high·low u64,
// revision u64, 원문), 3 CodeLiteral(키 길이 u8 + 키, 저장 당시 원문), 4 Format(pattern 노드, 인자
// 수 u8, 인자마다 이름 길이 u8 + 이름 + 값 노드), 5 Integer(i64), 6·7·8 숫자 인자(i64·u64·double
// 비트), 9·10 UTC·벽시계 시각 인자(i64 tick), 11 기간 인자, 12·13 금액 인자, 14·15 대문자·소문자
// (원본 노드). 원문은 길이 u32 + UTF-8이다. 뿌리는 4·5·14·15, pattern은 1·2·3만이고 6–13은 인자
// 자리에만, 14·15의 원본은 1–5·14·15만 온다(원문이 빈 1은 안 된다).
namespace rocks {

// 이력의 최대 깊이다(뿌리 = 1, pattern과 인자는 한 단계 아래 — ResolveText가 받는 최대 깊이와
// 같다).
inline constexpr uint32 MaxTextHistoryDepth = 64;

// 이력의 최대 노드 수다. 여러 자리가 공유하는 노드는 자리마다 센다(byte에는 나무로 펴 쓰므로,
// 공유가 겹친 이력이 지수로 커지는 것을 막는다).
inline constexpr uint32 MaxTextHistoryNodes = 1024;

// 이력 하나의 최대 byte 수다(TextCreateLimits의 기본 원문 한도와 같다).
inline constexpr usize MaxTextHistoryBytes = usize{1} << 20;

// text가 조합 문구(Format·Integer·대소문자 이력)인지 본다. 거짓이면 TryGetPersistentForm의 잎
// 형태이거나 저장하지 않는 메타데이터 문구다.
//
// 사용 예:
//   if (IsComposedText(text)) { written = WriteTextHistory(text, bytes); }
ROCKS_LOCALIZATION_API bool IsComposedText(const Text& text) noexcept;

// 조합 문구 text의 이력을 out 끝에 붙인다. 인자로 넘긴 Text와 숫자의 종류(정수·실수), 코드 문구의
// 키가 그대로 남는다. text는 바꾸지 않고, 코드 문구는 지금 원문을 함께 적는다(읽는 쪽에 키가 없을
// 때 보인다). 오류: 조합 문구가 아니거나 이력 안에 메타데이터 문구(Text::Metadata)가 있으면
// Unsupported, 깊이·노드 수·byte 한도를 넘으면 CapacityExceeded, 할당 실패는 그 오류다. 실패하면
// out은 호출 전 그대로다.
//
// 사용 예:
//   Text line = Text::Format(Loc("Game.Joined", "{Player} joined"), {{"Player", name}});
//   Array<uint8> bytes(allocator);
//   if (auto written = WriteTextHistory(line, bytes); !written) { return written; }
ROCKS_LOCALIZATION_API Result<void> WriteTextHistory(const Text& text, Array<uint8>& out) noexcept;

// bytes가 온전한 이력 하나인지 Text를 만들지 않고 본다(두 단계로 복원하는 쪽의 1단계). 성공한
// bytes를 ReadTextHistory에 넘기면 할당 실패 말고는 실패하지 않는다. 할당하지 않는다.
// 오류: 문법에 맞지 않거나 잘렸거나 남는 byte가 있으면 CorruptData, 한도를 넘으면
// CapacityExceeded다.
ROCKS_LOCALIZATION_API Result<void> CheckTextHistory(Span<const uint8> bytes) noexcept;

// bytes의 이력으로 Text를 만든다. bytes는 호출 동안만 빌린다. 믿을 수 없는 byte(손상된
// 세이브 파일 등)를 넘겨도 된다 — 틀리면 오류이고 Fatal이 아니다. 네트워크에서 받은 byte는
// ReadReceivedTextHistory(Localization/ReceivedText.h)로 읽는다: 이 함수는 없는 키를 알리므로
// 상대가 지어낸 키가 로그와 알린 키 기록에 남는다.
//
// 코드 문구는 키로 지금 원문을 찾는다(Text::CodeLiteral과 같다). 그래서 저장한 뒤 코드에서
// pattern의 인자를 바꿨으면 저장된 인자와 어긋날 수 있는데, 그대로 만든다: 값이 없는 자리는
// `{Name}`으로 보이고 TextResolveDiagnostics::missingArguments로 세며, 남는 인자는 보이지 않는다.
// 오류: CheckTextHistory의 오류와 할당 실패(시험 override)다.
//
// 사용 예:
//   auto line = ReadTextHistory(bytes.View());
//   if (!line) { return Result<void>::Failure(line.Error()); }
//   label.BindText(line.Value());
ROCKS_LOCALIZATION_API Result<Text> ReadTextHistory(Span<const uint8> bytes) noexcept;

} // namespace rocks
