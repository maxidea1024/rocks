#include <Core/Memory/FrameArena.h>
#include <WorldIntegration/Meshes/SceneMesh.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

// 실행 중 메시의 변경을 packet에 싣는다(Docs/Design/DynamicMesh 4.4절). 컴포넌트는 메시만 바꾸고,
// 장면이 판 번호를 견줘 렌더러가 모르는 것을 찾는다. 정점 자체는 연결이 올린다.
namespace rocks {

uint64 RenderSceneSubsystem::Primitive::VisibilityRevision() const noexcept {
    return sceneMesh ? sceneMesh->VisibilityRevision() : 0;
}

Result<void> RenderSceneSubsystem::AllocateSceneMeshChanges(FrameArena& arena,
                                                            SceneMeshChanges& out) const noexcept {
    // 입자 행(Plume 10.18.3절)의 bounds 갱신도 같은 목록에 싣는다.
    usize count = ParticleBoundsCapacity();
    for (const Primitive& primitive : primitives_) {
        count += primitive.sceneMesh ? 1u : 0u;
    }

    auto bounds = arena.TryNewArray<render::RenderInstanceBoundsUpdate>(count);
    if (!bounds) {
        return Result<void>::Failure(bounds.Error());
    }

    out.bounds = bounds.Value();
    return Result<void>::Success();
}

void RenderSceneSubsystem::AppendSceneMeshChanges(Primitive& primitive,
                                                  SceneMeshChanges& out) const noexcept {
    const SceneMesh& mesh = *primitive.sceneMesh;
    // 올리지 못한 정점은 아직 그려지지 않는다. 다시 보낸 프레임에 bounds를 실어야 그림자 캐시와
    // Realtime이 꺼진 뷰포트가 새 정점으로 다시 그린다.
    const uint64 uploaded = connection_->UploadedSceneMeshVertices(mesh);
    primitive.vertexRevisionInFlight = uploaded;
    primitive.sceneMeshInFlight = true;

    // 렌더 메시의 bounds는 메시를 더할 때의 것이다. 새 인스턴스도 그 뒤에 바뀐 정점이 있으면 지금
    // bounds를 함께 싣는다.
    const uint64 vertexRevision = primitive.addSent ? primitive.vertexRevisionSent : 0;
    if (uploaded != vertexRevision) {
        out.bounds[out.boundsCount++] = {primitive.instance, mesh.RenderBounds()};
    }
}

} // namespace rocks
