#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

class TerrainEditorWorldService;
class TerrainToolTarget;

// 대상 지형의 머티리얼이 쓰는 칠 layer의 이름들이다(Docs/Design/Terrain 8.10.4절, 8.10.5절 — UE
// ALandscapeProxy::RetrieveTargetLayerNamesFromMaterials). 지형, 구역, component와 LOD의 머티리얼을
// 모두 본다. 읽은 이름을 적어 두고, 머티리얼의 목록이나 에셋 패키지가 바뀌면 다시 읽는다.
//
// 사용 예:
//   if (auto names = layers.Names()) {
//       const bool isUsed = names.Value().Contains(grass);
//   }
//
// 수명: 빌린 둘이 더 오래 산다. 게임 스레드 전용이다.
class TerrainMaterialLayers final {
public:
    TerrainMaterialLayers(const TerrainToolTarget& target,
                          TerrainEditorWorldService& service) noexcept
        : target_(target), service_(service) {
    }

    TerrainMaterialLayers(const TerrainMaterialLayers&) = delete;
    TerrainMaterialLayers& operator=(const TerrainMaterialLayers&) = delete;

    // 겹치지 않는 이름들이다. 빈 이름과 구멍 layer는 뺀다. 다음 Names까지 유효하다. 처음 보는
    // 머티리얼의 패키지를 연다. 읽지 못한 머티리얼은 건너뛰고 다음에 다시
    // 읽는다. Warning은 읽지 못하는 동안 한 번이다. 오류: 할당 실패, World에 이름 pool이 없으면
    // NotReady.
    Result<Span<const Name>> Names() noexcept;
    // 지형 대신 materials의 칠 layer다(아직 없는 지형의 머티리얼). 나머지는 Names와 같다. 한
    // 객체에서 둘을 섞어 부르면 그때마다 다시 읽는다.
    Result<Span<const Name>> NamesOf(Span<const AssetId> materials) noexcept;
    // 마지막 Names나 NamesOf에서 layer를 쓰는 첫 머티리얼이다. 지형 Actor, 구역, component 순이다.
    // 없으면 null이다.
    AssetId MaterialOf(Name layer) const noexcept;

private:
    // 앞에 읽은 것과 다르면 다시 읽는다.
    Result<Span<const Name>> Update(Array<AssetId>&& materials) noexcept;
    // 지형이 쓰는 머티리얼을 겹치지 않게 담는다.
    Result<void> CollectMaterials(Array<AssetId>& out) const noexcept;
    // materials_의 이름을 다시 읽는다.
    Result<void> Read() noexcept;

    const TerrainToolTarget& target_;
    TerrainEditorWorldService& service_;
    // names_를 읽은 머티리얼과 패키지의 번호다.
    Array<AssetId> materials_{TerrainAllocator()};
    Array<Name> names_{TerrainAllocator()};
    // names_와 같은 차례로, 그 이름을 처음 본 머티리얼이다.
    Array<AssetId> sources_{TerrainAllocator()};
    // 마지막 읽기에서 읽지 못한 머티리얼이다.
    Array<AssetId> failed_{TerrainAllocator()};
    uint64 packagesRevision_ = 0;
    bool isRead_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
