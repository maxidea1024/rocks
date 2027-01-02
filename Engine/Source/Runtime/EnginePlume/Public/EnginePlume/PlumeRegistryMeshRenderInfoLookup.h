#pragma once

#include <Plume/PlumeMeshRenderInfoLookup.h>

namespace rocks {

class ObjectRegistry;

// 메시 목록 풀이(PlumeResolveMeshEntries)에 넘기는 런타임 메시 그리기 정보 찾기다(Docs/Design/
// Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md 10.17.6절). Registry의 StaticMesh를 잠깐 열어:
// - render LOD가 있으면 Found와 LOD 수·minLod.defaultValue·섹션이 쓰는 머티리얼 슬롯,
// - LOD가 없으면 NoRenderData(편집 패키지 메시),
// - null handle이거나 열기가 NotFound·StaleHandle·Destroyed·TypeMismatch를 알리면 NotFound,
// - 그 밖의 열기 오류(OutOfMemory·Busy·WrongThread 등)는 그 오류다.
// IsMaterial은 MaterialBase로, IsLiveMesh는 StaticMesh로 열리면 참이다.
//
// 사용 예:
//   PlumeRegistryMeshRenderInfoLookup lookup(registry);
//   input.lookup = &lookup;
//   if (auto resolved = PlumeResolveMeshEntries(input, entries); !resolved) { ... }
//
// 수명: registry를 빌린다. Find·IsMaterial은 객체를 잠깐 열고 바로 놓는다(Registry 소유 스레드).
class ROCKS_ENGINEPLUME_API PlumeRegistryMeshRenderInfoLookup final
    : public PlumeMeshRenderInfoLookup {
public:
    explicit PlumeRegistryMeshRenderInfoLookup(ObjectRegistry& registry) noexcept
        : registry_(registry) {
    }

    Result<PlumeMeshRenderInfoStatus> Find(ObjectHandle mesh,
                                           PlumeMeshRenderInfo& out) const noexcept override;
    bool IsMaterial(ObjectHandle object) const noexcept override;
    bool IsLiveMesh(ObjectHandle mesh) const noexcept override;

private:
    ObjectRegistry& registry_;
};

} // namespace rocks
