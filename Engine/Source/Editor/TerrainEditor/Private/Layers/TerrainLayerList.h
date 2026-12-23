#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainLayerEntry.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/World/TerrainTargetLayerOrdering.h>

namespace rocks {

class TerrainEditorWorldService;
class TerrainMaterialLayers;
class TerrainToolTarget;
class World;

// 대상 지형의 Target Layers 목록이다(Docs/Design/Terrain 8.10.5절 — UE Target Layers 패널의 자료).
// 줄마다의 값과 보이는 차례, 거르기를 갖는다. 지형을 바꾸지 않는다(바꾸는 것은
// TerrainPaintLayerEditing이다).
//
// 사용 예:
//   list.SetFilter("grass");
//   if (list.Refresh(settings.showsUnusedLayers)) {
//       for (const TerrainLayerEntry& entry : list.Entries()) { ... }
//   }
//
// 수명: 빌린 셋이 더 오래 산다. 거르는 글은 모드가 켜진 동안 남고 저장하지 않는다. 게임 스레드
// 전용이다.
class TerrainLayerList final {
public:
    TerrainLayerList(const TerrainToolTarget& target, TerrainEditorWorldService& service,
                     TerrainMaterialLayers& materialLayers) noexcept
        : target_(target), service_(service), materialLayers_(materialLayers) {
    }

    TerrainLayerList(const TerrainLayerList&) = delete;
    TerrainLayerList& operator=(const TerrainLayerList&) = delete;

    // 지금 지형에서 다시 읽는다. 대상이나 주인이 없으면 빈 목록이다. 처음 보는 layer info와
    // 머티리얼의 패키지를 연다. layer info를 읽지 못하면 없는 것으로 보인다. 오류(목록은 빈다):
    // 할당 실패.
    Result<void> Refresh(bool showsUnused) noexcept;

    // 구멍 layer를 뺀 모든 칠 layer다. 보이는 차례이고, 걸러진 것도 든다(isShown이 거짓). 다음
    // Refresh까지 유효하다.
    Span<const TerrainLayerEntry> Entries() const noexcept {
        return entries_.View();
    }
    // Entries와 같은 차례의 이름들이다.
    Span<const Name> Order() const noexcept {
        return order_.View();
    }
    // 이름의 항목이다. 없으면 null이다.
    const TerrainLayerEntry* Find(Name layer) const noexcept;
    usize ShownCount() const noexcept;
    // layer info가 없는 layer가 있는지다.
    bool HasMissingInfo() const noexcept;
    // 머티리얼에 목록에 없는 layer가 있는지다.
    bool HasUnlisted() const noexcept {
        return hasUnlisted_;
    }

    // 지형에 저장된 차례다.
    const TerrainTargetLayerOrdering& Ordering() const noexcept {
        return ordering_;
    }

    // 이름을 거르는 글이다. 다음 Refresh부터 듣는다. 오류: 할당 실패(앞의 글이 남는다).
    Result<void> SetFilter(StringView text) noexcept {
        return filter_.TryAssign(text);
    }
    StringView Filter() const noexcept {
        return filter_.View();
    }

    // entry의 layer info에서 hasLayerInfo, 섞기 방식과 묶음, 표시 색을 채운다. 읽지 못하면 그대로
    // 두고 성공이다. 오류: 할당 실패.
    static Result<void> ReadInfo(World& world, TerrainEditorWorldService& service,
                                 TerrainLayerEntry& entry) noexcept;

private:
    // 지형의 목록을 더한 차례로 읽는다.
    Result<void> Read(Array<TerrainLayerEntry>& out) noexcept;
    // layer info와 edit layer에서 읽는 값을 채운다.
    Result<void> ReadBlend(TerrainLayerEntry& entry) noexcept;
    // 병합 결과에 칠이 있는 layer info다.
    Result<void> CollectPainted(Array<AssetId>& out) const noexcept;

    const TerrainToolTarget& target_;
    TerrainEditorWorldService& service_;
    TerrainMaterialLayers& materialLayers_;
    Array<TerrainLayerEntry> entries_{TerrainAllocator()};
    Array<Name> order_{TerrainAllocator()};
    TerrainTargetLayerOrdering ordering_;
    String filter_{TerrainAllocator()};
    bool hasUnlisted_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
