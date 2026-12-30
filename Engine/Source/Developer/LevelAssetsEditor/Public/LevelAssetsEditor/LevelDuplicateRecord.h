#pragma once

#include <AssetRuntime/AssetTypeHooks.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <World/EntityRemap.h>

namespace rocks {

// 레벨 묶음 복제 기록의 kind다(AssetDuplicateGroup::Record — Docs/Design/Prefab/
// 31-GroupDuplicate.ko.md 16.39.2절 G9). LevelAsset 기록 hook(RegisterLevelAssetHooks)이 만든다.
inline constexpr Guid LevelDuplicateRecordKind{0x4c45564c44555052ull, 1};

// 묶음 원본 레벨 하나의 복제 기록이다(사본을 쓰기 전에도 원본에서 센다 — 복제 hook과 같은 다시
// 매기기다). 다른 레벨 사본이 이 레벨의 Actor·배치 펼친 값을 가리키면(entityLevels 행) 이 대응으로
// 값을 이 레벨 사본의 Entity로 바꾼다.
//
// 사용 예(다른 복제 hook 안):
//   auto found = context.group->Record(level, LevelDuplicateRecordKind);
//   if (!found) { return Result<void>::Failure(found.Error()); }
//   const auto& record = static_cast<const LevelDuplicateRecord&>(*found.Value());
//   // record.entities는 from (high, low) 정렬 표다(이분 탐색 — 표 밖이면 그대로 둔다).
//
// 수명: 묶음(AssetDuplicateGroup)이 쥔다.
class LevelDuplicateRecord final : public AssetDuplicateRecord {
public:
    explicit LevelDuplicateRecord(Allocator& allocator) noexcept : entities(allocator) {
    }

    // 레벨 지역 Entity 대응이다(옛 → 새 — Actor와 배치 펼친 값, from 정렬·중복 없음). 다른 레벨 값
    // 대응은 담지 않는다(그래서 레벨 기록끼리 서로 찾지 않는다 — 순환 없음).
    Array<EntityRemap> entities;
};

} // namespace rocks
