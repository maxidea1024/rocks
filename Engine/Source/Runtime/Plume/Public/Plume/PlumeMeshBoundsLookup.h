#pragma once

#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/ObjectRefs.h>
#include <Plume/PlumeMeshBoundsResult.h>

namespace rocks {

// 메시 렌더러 경계 서술이 메시 경계를 얻는 자리다(Docs/Design/Plume/10-Renderers/
// 10.14-Pu7RibbonMeshLight.ko.md 10.14.6절, PUD220). 런타임 실행 설정 읽기는 Registry의
// StaticMesh를 열어 구현하고, 편집기 미리보기(PU17)는 메시를 그릴 때 쓰는 render data로 구현해
// 넘긴다. Plume은 찾기 결과를 고치지 않는다.
//
// 사용 예:
//   class MyLookup final : public PlumeMeshBoundsLookup {
//   public:
//       PlumeMeshBoundsResult Find(const ObjectRef<StaticMesh>& mesh) const noexcept override;
//   };
//
// 스레드: 경계 서술을 만드는 스레드(자산 Registry 소유 스레드)에서 부른다.
class PlumeMeshBoundsLookup {
public:
    virtual ~PlumeMeshBoundsLookup() noexcept = default;

    // mesh의 확장 경계를 찾는다. 비지 않은 ref만 받는다(빈 ref는 부르는 쪽이 거른다).
    virtual PlumeMeshBoundsResult Find(const ObjectRef<StaticMesh>& mesh) const noexcept = 0;
};

} // namespace rocks
