#pragma once

#include <Plume/PlumeMeshRenderInfoLookup.h>

namespace rocks {

class World;

// 기본 에셋 찾기(PlumeRegistryAssetLookup)가 주는 메시 정보 찾기다(Docs/Design/Plume/10-Renderers/
// 10.21-Pu7eRenderConnection.ko.md 10.21.5절). 부를 때마다 World 에셋 매니저 Registry로
// PlumeRegistryMeshRenderInfoLookup과 같은 값을 낸다. 매니저가 없는 World에서는 모든 메시가
// NotFound(풀이가 메시마다 Warning 한 번)이고 IsMaterial·IsLiveMesh는 거짓이다.
//
// 사용 예:
//   PlumeRegistryAssetMeshInfo info(world);
//   input.lookup = &info;
//
// 수명: World보다 짧게 산다. 스레드: World 게임 스레드 전용이다.
class ROCKS_PLUMERENDER_API PlumeRegistryAssetMeshInfo final : public PlumeMeshRenderInfoLookup {
public:
    explicit PlumeRegistryAssetMeshInfo(World& world) noexcept : world_(world) {
    }

    Result<PlumeMeshRenderInfoStatus> Find(ObjectHandle mesh,
                                           PlumeMeshRenderInfo& out) const noexcept override;
    bool IsMaterial(ObjectHandle object) const noexcept override;
    bool IsLiveMesh(ObjectHandle mesh) const noexcept override;

private:
    World& world_;
};

} // namespace rocks
