#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Localization/TextContext.h>

// 키 보기 데이터다(Docs/Design/Localization 7.8절 "키 보기 구현 규칙" — 개발 빌드의 Ctrl+Alt+K
// 툴팁). 화면 문구 하나가 어느 번역 항목들로 지어졌고 그 항목이 지금 언어에서 어떤 상태인지
// 알려 준다. UI(UiFramework TextKeyViewer)가 줄을 짓는다.
namespace rocks {

// 키 보기가 한 문구에서 보이는 부분 수의 상한이다(툴팁 줄 수).
inline constexpr usize TextKeyViewMaxParts = 8;

// 번역 대상 부분 하나의 지금 상태다.
enum class TextKeyState : uint8 {
    Source,     // 원문 언어 문맥이다(원문이 정상으로 보인다)
    Pseudo,     // pseudo 언어 문맥이다(8.5절 — 원문을 바꿔 보인다)
    Translated, // 맞는 확정 번역이 보인다
    Unaccepted, // 맞는 번역이 보이지만 확정 전이다(미리보기에만 보인다)
    Stale,      // 같은 항목의 번역이 있으나 다른 원문 기준이라 원문이 보인다
    Missing,    // 번역이 없어 원문이 보인다
    Invalid     // 맞는 번역의 서식 문법이 틀려 원문이 보인다
};

// 상태 이름(`source`·`pseudo`·`translated`·`unaccepted`·`stale`·`missing`·`invalid`)이다. 영어
// 그대로 보인다(번역하지 않는 진단 표시). 반환 뷰는 정적 문자열이라 프로세스 끝까지 유효하다.
// 열거 밖 값은 계약 위반(Fatal)이다.
//
// 사용 예:
//   line.Append(TextKeyStateName(TextKeyState::Stale)); // "stale"
ROCKS_LOCALIZATION_API StringView TextKeyStateName(TextKeyState state) noexcept;

// text를 지은 번역 대상 부분(Localized·코드 문구 노드)마다 그 노드를 공유한 Text 하나를 out
// 끝에 넣는다.
//
// - 차례: 깊이 우선이고 서식 문구는 패턴 먼저, 그다음 Format에 넘긴 인자 순(패턴 안 자리 순이
//   아니다)이다.
// - 같은 노드는 이 호출 안에서 한 번만 걷는다(Format 노드도 — 같은 Text를 여러 인자로 공유한
//   이력이 지수로 불어나지 않는다). out에 미리 있던 Text와는 비교하지 않는다.
// - FromValue·Invariant·숫자 노드는 넣지 않는다(부분이 없을 수 있다). 무효 Text는 아무것도 넣지
//   않는다.
// - maxParts개를 넣은 뒤 새 부분이 또 나오면 멈추고 참(잘림)을 돌려준다. 이미 넣은 노드가 다시
//   나오는 것은 잘림이 아니다.
// - 부분은 ReadTextKeyPart로 키(코드 문구)·id를 읽고 DescribeTextKeyPart로 상태를 본다.
//   부분 Text는 노드를 공유해 쥐므로 text보다 오래 살아도 된다.
// - 걷기의 방문 기록은 out의 allocator를 잠깐 쓴다.
//
// 오류: maxParts 0이나 깊이가 TextResolveLimits 기본 maxDepth를 넘음 InvalidArgument, 노드 방문과
// 중복 비교가 기본 maxWork를 넘음 CapacityExceeded, 할당 실패는 그 오류(out은 그때까지 넣은 것을
// 쥔다).
//
// 사용 예:
//   Array<Text> parts(allocator);
//   auto collected = CollectTextKeyParts(label.BoundText(), parts, TextKeyViewMaxParts);
//   if (collected && collected.Value()) { /* 끝에 "…and more" */ }
ROCKS_LOCALIZATION_API Result<bool> CollectTextKeyParts(const Text& text, Array<Text>& out,
                                                        usize maxParts) noexcept;

// 부분 하나의 정체다(키 보기 줄 — Docs/Design/Localization 7.8절). 저장 형태와 따로 읽는다:
// 메타데이터 문구(6.2절)는 저장하지 않지만 키 보기에는 보인다.
struct TextKeyPartIdentity {
    TextId id;
    // 코드 문구(Loc·CodeLiteral)의 키다. 에셋 문구·메타데이터는 비어 있다. part가 사는 동안
    // 유효하다(part의 노드를 빌린다).
    StringView key;
    // 리플렉션 메타데이터 문구(Text::Metadata)인지다.
    bool metadata = false;
};

// CollectTextKeyParts가 준 부분 part의 id·키·메타데이터 여부를 out에 둔다. 할당하지 않는다.
// 오류: part가 번역 대상 노드가 아님(빈 Text·Invariant 등) InvalidArgument(out은 그대로).
//
// 사용 예:
//   TextKeyPartIdentity identity;
//   if (ReadTextKeyPart(parts[0], identity)) { /* identity.key가 비면 id로 보인다 */ }
ROCKS_LOCALIZATION_API Result<void> ReadTextKeyPart(const Text& part,
                                                    TextKeyPartIdentity& out) noexcept;

// CollectTextKeyParts가 준 부분 part의 context에서의 상태다(보통 provider.Acquire()).
//
// - pseudo 문맥이면 Pseudo, 빈 사슬(원문 언어)이면 Source다.
// - 그 밖에는 part를 context로 풀어 진단으로 정한다: 번역이 없으면 Missing(context 언어가 원문
//   언어 SourceTextCulture의 변형 — en-GB 등 — 이면 원문이 정상이라 Source), 같은 TextId의 다른
//   revision만 있으면 Stale, 고른 번역의 문법이 틀리면 Invalid, 고른 번역이 확정 전
//   (CatalogEntry::unaccepted)이면 Unaccepted, 아니면 Translated다. 사슬 앞 단계의 확정 번역이
//   뒤 단계의 확정 전 항목을 가린다(해석이 고른 번역 기준).
// - 상태와 해석이 같은 snapshot에서 나오므로 다른 스레드가 언어를 바꿔도 어긋나지 않는다.
// - 풀기는 문맥의 관찰자에게 못 찾은 번역을 알린다(화면에 보일 때와 같다).
//
// 오류: part가 번역 대상 노드가 아님(빈 Text·Invariant 등) InvalidArgument, 해석 오류(무효
// context InvalidArgument, 한도, 할당 실패).
//
// 사용 예:
//   const TextContextSnapshot context = provider.Acquire();
//   auto state = DescribeTextKeyPart(parts[0], context);
//   if (state) { line.Append(TextKeyStateName(state.Value())); }
ROCKS_LOCALIZATION_API Result<TextKeyState>
DescribeTextKeyPart(const Text& part, const TextContextSnapshot& context) noexcept;

} // namespace rocks
