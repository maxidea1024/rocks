#pragma once

#include <AssetRuntime/CookedManifest.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>

// 원천 기록 정리다(Docs/Design/AssetSystem 22.4절 5 "AS5d 세부" Initialize 거르기·쿠킹 5 병합).
// 공개 API가 아니다.
namespace rocks::detail {

// record 항목 중 drop[i]가 0이 아닌 것을 뺀다. 뺀 항목을 Hard 의존이나 bundle 구성원으로 가리키는
// 항목도 고정점까지 함께 뺀다(ValidateCookedManifest의 Hard 대상 규칙 — 남는 기록이 늘 유효하다).
// verified가 비지 않았으면 기록 항목과 같은 수의 표지 배열로 보고 같은 칸을 함께 뺀다. 할당하지
// 않는다(제자리 이동). 뺀 수를 돌려준다. drop은 record 항목 수와 같아야 한다(호출자 계약).
usize DropCookRecordEntries(CookedManifest& record, Span<uint8> drop,
                            Array<uint8>& verified) noexcept;

// record의 머리 칸(profileId·세 설정 해시·shaderSettings·cookerVersion·cookedBy·backends)을 header
// 값으로 덮는다(항목·artifact는 그대로 — AS5d2 세부 "기록 머리 맞추기"). 오류: 할당 실패(그때
// record 머리는 일부만 바뀐다 — Initialize가 원천째 버린다).
Result<void> AlignCookRecordHeader(CookedManifest& record, const CookedManifest& header) noexcept;

} // namespace rocks::detail
