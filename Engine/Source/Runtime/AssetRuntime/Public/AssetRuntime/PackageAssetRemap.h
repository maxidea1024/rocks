#pragma once

#include <Core/Containers/Span.h>
#include <Object/AssetId.h>

namespace rocks {

// 복제 쓰기의 참조 바꾸기 한 쌍이다(AssetSystem 7.1절 26 A2k — Advanced Copy). from을 가리키는
// import·Soft 값을 to로 쓴다. 표는 from 오름차순(GuidLess)·중복 없음이다(writer
// PackageWriteOptions::referenceRemap, 값 그래프 본문 Soft 다시 쓰기 WorldBodySoftRewrite, 묶음
// 복제 문맥 AssetDuplicateGroup이 같은 표를 쓴다 — Docs/Design/Prefab/31-GroupDuplicate.ko.md
// 16.39.2절 G1·G3).
struct PackageAssetRemap {
    AssetId from{};
    AssetId to{};
};

// 표(from 오름차순)에서 asset의 바꿀 id다. 표에 없으면 asset 그대로다(이분 탐색 — 표가 정렬되지
// 않았으면 결과가 틀린다, 정렬은 표를 만든 쪽 계약이다). 어느 스레드에서나 부른다.
//
// 사용 예:
//   const PackageAssetRemap table[] = {{original, copy}};
//   AssetId shown = RemapPackageAssetId(table, value);   // value == original이면 copy
ROCKS_ASSETRUNTIME_API AssetId RemapPackageAssetId(Span<const PackageAssetRemap> table,
                                                   AssetId asset) noexcept;

} // namespace rocks
