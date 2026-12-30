#pragma once

#include <Plume/PlumeMeshBoundsLookup.h>

namespace rocks {

class ObjectRegistry;

// 실행 설정 읽기(ReadPlumeSystemRuntimeData)가 Mesh 렌더러 경계 서술에 넘기는 메시 경계 찾기다
// (Docs/Design/Plume/10-Renderers/10.14-Pu7RibbonMeshLight.ko.md 10.14.6절, PUD220). Registry의
// StaticMesh를 열어:
// - render data LOD가 있으면 Found와 확장 경계(StaticMeshExtendedBounds — UE GetBounds),
// - LOD가 없으면 NoRenderData(편집 패키지 메시),
// - null handle이거나 열기가 없음(NotFound)·없어짐(StaleHandle·Destroyed)·StaticMesh 아님
//   (TypeMismatch)을 알리면 NotFound,
// - 그 밖의 열기 오류(OutOfMemory·Busy·WrongThread 등)는 Failed와 그 오류다(경계 서술이 돌려준다).
//
// 사용 예:
//   PlumeRegistryMeshBoundsLookup meshBounds(registry);
//   input.meshBounds = &meshBounds;
//   auto made = MakePlumeSystemRuntimeData(compiled, input, allocator);
//
// 수명: registry를 빌린다. Find는 메시를 잠깐 열고 바로 놓는다(자산 범위 안에서만 부른다).
class ROCKS_ENGINEPLUME_API PlumeRegistryMeshBoundsLookup final : public PlumeMeshBoundsLookup {
public:
    explicit PlumeRegistryMeshBoundsLookup(ObjectRegistry& registry) noexcept
        : registry_(registry) {
    }

    PlumeMeshBoundsResult Find(const ObjectRef<StaticMesh>& mesh) const noexcept override;

private:
    ObjectRegistry& registry_;
};

} // namespace rocks
