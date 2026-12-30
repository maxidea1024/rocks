#pragma once

#include <AssetRuntime/CookedManifest.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>

// 원천 기록 정리다(Docs/Design/AssetSystem 22.4절 5 "AS5d 세부" Initialize 거르기·쿠킹 5 병합).
// 공개 API가 아니다.
namespace rocks::detail {

// record 항목 중 drop[i]가 0이 아닌 것을 뺀다. 뺀 항목을 Hard 의존이나 bundle 구성원으로 가리키는
// 항목도 전이적으로 함께 뺀다(ValidateCookedManifest의 Hard 대상 규칙 — 남는 기록이 늘 유효하다).
// 전이는 역방향 표(대상 → 참조자)로 큐 한 번에 돈다(준비마다 부른다 — O(항목 + 의존·구성원 수 ·
// log 항목)). verified가 비지 않았으면 기록 항목과 같은 수의 표지 배열로 보고 같은 칸을 함께
// 뺀다. 전체 콘텐츠 해시는 뺀 것이 없어도 남은 항목으로 다시 구한다. 뺀 수를 돌려준다. drop은
// record 항목 수와 같아야 한다(호출자 계약). 오류: 역방향 표의 할당 실패(그때
// record·drop·verified는 그대로다).
Result<usize> DropCookRecordEntries(CookedManifest& record, Span<uint8> drop,
                                    Array<uint8>& verified) noexcept;

// record의 머리 칸(profileId·세 설정 해시·shaderSettings·cookerVersion·cookedBy·backends)을 header
// 값으로 덮는다(항목·artifact는 그대로 — AS5d2 세부 "기록 머리 맞추기"). 오류: 할당 실패(그때
// record 머리는 일부만 바뀐다 — Initialize가 원천째 버린다).
Result<void> AlignCookRecordHeader(CookedManifest& record, const CookedManifest& header) noexcept;

// record에 쿠킹 결과 cooked(id 오름차순 — 게시기 항목의 복사본)를 합친 새 기록을 out·outVerified에
// 만든다(22.4절 5 쿠킹 5 병합). out·outVerified는 비어 있어야 한다(호출자 계약).
// - cooked 항목은 같은 id의 기록 항목을 덮거나 새로 들어가고, verified 표지는 1이다.
// - 남는 기록 항목의 표지는 verified 값이다(비었으면 0).
// - cooked 항목과 경로 힌트의 경로 키가 같은 다른 id의 기록 항목(지움·이름 바꿈·경로 재사용의 옛
//   항목 — cooked 키를 정렬해 이진 탐색한다)과, 그것을 Hard·bundle로 가리키는 항목을 전이적으로
//   뺀다(DropCookRecordEntries).
// - 머리는 header 값이다(AlignCookRecordHeader).
// 뺀 수를 돌려준다. 경로 키를 만들 수 없는 경로 힌트는 겹치지 않는 것으로 본다. 오류: 할당
// 실패(out은 부분 값 — 호출자가 버린다. record는 그대로다).
Result<usize> MergeCookRecord(Allocator& allocator, const CookedManifest& record,
                              Span<const uint8> verified, Span<const CookedManifestEntry> cooked,
                              const CookedManifest& header, CookedManifest& out,
                              Array<uint8>& outVerified) noexcept;

} // namespace rocks::detail
