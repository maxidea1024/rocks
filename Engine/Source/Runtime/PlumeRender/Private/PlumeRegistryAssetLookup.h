#pragma once

#include <PlumeRender/PlumeRenderAssetLookup.h>

#include "PlumeRegistryAssetMeshInfo.h"

namespace rocks {

class World;

// PlumeRenderAssetLookup의 기본 구현이다(Docs/Design/Plume/10-Renderers/10.18-Pu6cRenderData.ko.md
// 10.18.6절). World의 ComponentAssetLoader가 가진 에셋 매니저 Registry에서 객체 타입을 보고
// outermost Package id를 에셋 id로 쓴다(StaticMeshPortResolve와 같은 길). 로더·매니저가 없는
// World에서는 늘 null id다(부르는 쪽이 렌더러마다 한 번 알린다).
//
// 수명: World보다 짧게 산다(PlumeSceneSubsystem이 가진다). 스레드: World 게임 스레드 전용이다.
class ROCKS_PLUMERENDER_API PlumeRegistryAssetLookup final : public PlumeRenderAssetLookup {
public:
    explicit PlumeRegistryAssetLookup(World& world) noexcept : world_(world), meshInfo_(world) {
    }

    AssetId MaterialAsset(ObjectHandle object) const noexcept override;
    AssetId TextureAsset(ObjectHandle object) const noexcept override;
    AssetId MeshAsset(ObjectHandle object) const noexcept override;
    Result<AssetLease> AcquireMeshLease(AssetId asset) const noexcept override;
    const PlumeMeshRenderInfoLookup& MeshInfo() const noexcept override {
        return meshInfo_;
    }

private:
    World& world_;
    PlumeRegistryAssetMeshInfo meshInfo_;
};

} // namespace rocks
