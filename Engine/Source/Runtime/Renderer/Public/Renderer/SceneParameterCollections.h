#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <RenderData/RenderParameterCollectionUpdate.h>
#include <Renderer/RenderMaterialCollectionValues.h>

namespace rocks::render {

struct RenderMaterial;

// 장면 하나가 가진 파라미터 컬렉션 값이다(Docs/Design/MaterialSystem 9.9절 — UE
// FScene::ParameterCollections). 게임의 World가 바꾼 값이 프레임 packet으로 온다. 값이 바뀌면 그
// 값을 읽는 머티리얼로 만들어 둔 것(그림자 깊이, voxel, 카드)을 다시 만들도록 번호를 올린다.
//
// 사용 예(렌더러):
//   if (auto reserved = collections.Reserve(changes.parameterCollectionUpdates); !reserved) { ... }
//   collections.Apply(changes.parameterCollectionUpdates);
//   const RenderMaterialCollectionValues* values = collections.Find(asset, layout);
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API SceneParameterCollections {
public:
    explicit SceneParameterCollections(Allocator& allocator) noexcept;

    // updates를 적용할 자리를 마련한다. 오류: 할당 실패(가진 값은 그대로다).
    Result<void> Reserve(Span<const RenderParameterCollectionUpdate> updates) noexcept;

    // Reserve한 updates를 적용한다. 값과 배치가 그대로인 것은 바뀐 것이 아니다.
    void Apply(Span<const RenderParameterCollectionUpdate> updates) noexcept;

    // 배치가 layout인 값이다. 없으면 null이고 머티리얼의 기본값을 읽는다.
    const RenderMaterialCollectionValues* Find(AssetId collection,
                                               ContentHash layout) const noexcept;

    Span<const RenderMaterialCollectionValues> All() const noexcept {
        return collections_.View();
    }

    // ClearChanged 뒤에 바뀐 컬렉션이 있는가다.
    bool HasChanged() const noexcept {
        return revision_ != seenRevision_;
    }

    // ClearChanged 뒤에 바뀐 컬렉션을 material이 읽는가다.
    bool HasChanged(const RenderMaterial& material) const noexcept;

    void ClearChanged() noexcept {
        seenRevision_ = revision_;
    }

    // 값이 바뀔 때마다 오르는 장면 전체의 번호다.
    uint64 Revision() const noexcept {
        return revision_;
    }

    // materialRevision에 material이 이 장면에서 읽는 컬렉션의 번호를 섞는다. 머티리얼의 번호로
    // 다시 만들지 정하는 캐시가 쓴다. 장면의 값을 읽지 않으면 materialRevision 그대로다.
    uint64 MixRevision(const RenderMaterial& material, uint64 materialRevision) const noexcept;

private:
    RenderMaterialCollectionValues* FindAsset(AssetId collection) noexcept;

    Allocator* allocator_;
    // 컬렉션마다 하나다. World가 쓰는 컬렉션은 몇 개뿐이라 차례로 찾는다.
    Array<RenderMaterialCollectionValues> collections_;
    uint64 revision_ = 0;
    uint64 seenRevision_ = 0;
};

} // namespace rocks::render
