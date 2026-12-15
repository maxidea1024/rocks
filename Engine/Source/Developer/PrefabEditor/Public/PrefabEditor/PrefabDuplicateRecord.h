#pragma once

#include <AssetRuntime/AssetTypeHooks.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <World/EntityRemap.h>

namespace rocks {

// prefab 묶음 복제 기록의 kind다(AssetDuplicateGroup::Record — Docs/Design/Prefab/
// 31-GroupDuplicate.ko.md 16.39.2절 G6). PrefabAsset 기록 hook(RegisterPrefabAssetHooks)이 만든다.
inline constexpr Guid PrefabDuplicateRecordKind{0x5052454644555052ull, 1};

// 묶음 원본 prefab 하나의 복제 기록이다(사본을 쓰기 전에도 센다 — 복제 hook과 같은 계산이다).
// 레벨·prefab 사본이 묶음 prefab의 인스턴스를 놓으면 이 대응으로 놓은 인스턴스의 Entity·주소를
// 사본 기준으로 바꾼다(G7).
//
// 사용 예(다른 복제 hook 안):
//   auto found = context.group->Record(prototype, PrefabDuplicateRecordKind);
//   if (!found) { return Result<void>::Failure(found.Error()); }
//   const auto& record = static_cast<const PrefabDuplicateRecord&>(*found.Value());
//   // record.nodes·record.entities는 from 정렬 표다(이분 탐색 — 표 밖이면 그대로 둔다).
//
// 수명: 묶음(AssetDuplicateGroup)이 쥔다.
class PrefabDuplicateRecord final : public AssetDuplicateRecord {
public:
    explicit PrefabDuplicateRecord(Allocator& allocator) noexcept
        : nodes(allocator), entities(allocator) {
    }

    // 원형 NodeGuid 대응이다(옛 → 새, 선언 subobject 포함 — from 정렬·중복 없음). variant·본문 없는
    // prefab은 비었다.
    Array<EntityRemap> nodes;
    // 원형 지역 Entity 대응이다(옛 → 새 — 본문 Actor와 중첩 펼친 값, from 정렬·중복 없음).
    // variant는 비었다.
    Array<EntityRemap> entities;
    // 사본의 Editor 구성 해석 키다(ComputePrefabResolvedRevision — 기준·참조 prefab이 묶음에 있으면
    // 그 기록의 키로 센다). 사본을 놓은 배치의 baseRevision이 이 값이다(G7). 바꿀 것이 없는 사본은
    // 원본 키와 같다.
    ContentHash resolvedRevision{};
    // 원본의 지금 Editor 구성 해석 키다(G6 걷기의 뿌리 키). 원본을 놓은 레벨 배치의 baseRevision이
    // 이 값과 같으면(낡지 않음) 사본 배치의 baseRevision을 resolvedRevision으로 쓴다(G9 PA1f3c1).
    ContentHash sourceRevision{};
};

} // namespace rocks
