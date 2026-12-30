#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <LevelAssets/LevelAsset.h>
#include <Object/AssetId.h>

// LevelAsset::componentData 행 표의 순서·찾기·형식 검사다(Docs/Design/LevelPackage/
// 07-ComponentData.ko.md 7.2절). 키는 (entity (high, low), subPath byte) 순이다. 에디터 저장·열기와
// 쿠킹·로드가 같은 규칙을 쓴다.
//
// 사용 예(열기 전 형식 검사):
//   if (auto checked = CheckLevelComponentDataTable(asset->componentData.View(), levelId);
//       !checked) {
//       return checked;   // CorruptData — 진단 CorruptPackage
//   }
//   const LevelComponentData* row =
//       FindLevelComponentData(asset->componentData.View(), entity, subPath);
namespace rocks {

// 두 키의 순서다(음수: left가 앞, 0: 같음, 양수: left가 뒤).
ROCKS_LEVELASSETS_API int CompareLevelComponentKey(const Guid& leftEntity, StringView leftPath,
                                                   const Guid& rightEntity,
                                                   StringView rightPath) noexcept;

// 행 정렬 비교다(키 순).
ROCKS_LEVELASSETS_API bool LevelComponentDataLess(const LevelComponentData& left,
                                                  const LevelComponentData& right) noexcept;

// 키 순으로 정렬된 rows에서 (entity, subPath) 행이다(없으면 null — 이분 탐색).
ROCKS_LEVELASSETS_API const LevelComponentData*
FindLevelComponentData(Span<const LevelComponentData> rows, const Guid& entity,
                       StringView subPath) noexcept;

// rows의 형식을 본다: 키가 늘 올라감(같은 키 둘·정렬 위반), 행 수 ≤ MaxLevelObjects, 행 raw byte
// (codec None이면 data.rawBytes, Zstd면 rawBytes) ≤ MaxLevelBodyBytes, codec 값이 알려진 값, None
// codec의 rawBytes 0, 빈 data의 rawBytes 0, head의 길이 ≤ MaxHeadBytes와 푼 byte 수. 위반이면 첫
// 위반을 Error 로그(level·행 색인)로 알리고 CorruptData다(열기·로드는 진단 CorruptPackage).
ROCKS_LEVELASSETS_API Result<void> CheckLevelComponentDataTable(Span<const LevelComponentData> rows,
                                                                AssetId level) noexcept;

} // namespace rocks
