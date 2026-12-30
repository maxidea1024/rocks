#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditLayerEntry.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Terrain/EditLayers/TerrainToolTargetType.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

class TerrainToolTarget;

// 대상 지형의 edit layer 목록이다(Docs/Design/Terrain 8.11.2절 — UE Edit Layers 패널의 자료). 위
// layer부터다. 지형을 바꾸지 않는다(바꾸는 것은 TerrainEditLayerEditing이다).
//
// 사용 예:
//   TerrainEditLayerList list(target);
//   if (list.Refresh(TerrainToolTargetType::Heightmap)) {
//       for (const TerrainEditLayerEntry& entry : list.Entries()) { ... }
//   }
//
// 수명: target이 더 오래 산다. 게임 스레드 전용이다.
class TerrainEditLayerList final {
public:
    explicit TerrainEditLayerList(const TerrainToolTarget& target) noexcept : target_(target) {
    }

    TerrainEditLayerList(const TerrainEditLayerList&) = delete;
    TerrainEditLayerList& operator=(const TerrainEditLayerList&) = delete;

    // 지금 지형에서 다시 읽는다. type은 알파를 읽을 대상이다. 대상 지형이나 주인이 없으면 빈
    // 목록이다. 오류(Error 로그, 목록은 빈다): layer를 읽지 못한 오류, 할당 실패.
    Result<void> Refresh(TerrainToolTargetType type) noexcept;

    // 다음 Refresh까지 유효하다.
    Span<const TerrainEditLayerEntry> Entries() const noexcept {
        return entries_.View();
    }
    // layer의 항목이다. 없으면 null이다.
    const TerrainEditLayerEntry* Find(const Guid& layer) const noexcept;
    // layer 바로 아래의 항목이다. 맨 아래거나 없는 layer면 null이다.
    const TerrainEditLayerEntry* Below(const Guid& layer) const noexcept;
    // 맨 아래 layer의 항목이다. 빈 목록이면 null이다.
    const TerrainEditLayerEntry* Bottom() const noexcept {
        return entries_.IsEmpty() ? nullptr : &entries_[entries_.Size() - 1];
    }

private:
    Result<void> Read(TerrainToolTargetType type) noexcept;
    Result<void> ReadEntry(ObjectHandle layer, TerrainToolTargetType type) noexcept;

    const TerrainToolTarget& target_;
    Array<TerrainEditLayerEntry> entries_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
