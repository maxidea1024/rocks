#include <Core/Memory/FrameArena.h>
#include <WorldIntegration/Meshes/SceneMesh.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

// 실행 중 메시의 변경을 packet에 싣는다(Docs/Design/DynamicMesh 4.4절). 컴포넌트는 메시만 바꾸고,
// 장면이 판 번호를 견줘 렌더러가 모르는 것을 찾는다. 정점 자체는 연결이 올린다.
namespace rocks {

Result<void> RenderSceneSubsystem::AllocateSceneMeshChanges(FrameArena& arena,
                                                            SceneMeshChanges& out) const noexcept {
    usize bounds = 0;
    usize sections = 0;
    for (const Primitive& primitive : primitives_) {
        if (!primitive.sceneMesh) {
            continue;
        }

        ++bounds;
        if (primitive.addSent &&
            primitive.visibilityRevisionSent != primitive.sceneMesh->VisibilityRevision()) {
            sections += primitive.sceneMesh->SectionCount();
        }
    }

    auto boundsArray = arena.TryNewArray<render::RenderInstanceBoundsUpdate>(bounds);
    auto visibilityArray = arena.TryNewArray<render::RenderSectionVisibilityUpdate>(sections);
    if (!boundsArray || !visibilityArray) {
        return Result<void>::Failure(!boundsArray ? boundsArray.Error() : visibilityArray.Error());
    }

    out.bounds = boundsArray.Value();
    out.visibility = visibilityArray.Value();
    return Result<void>::Success();
}

void RenderSceneSubsystem::AppendSceneMeshChanges(Primitive& primitive,
                                                  SceneMeshChanges& out) const noexcept {
    const SceneMesh& mesh = *primitive.sceneMesh;
    // 올리지 못한 정점은 아직 그려지지 않는다. 다시 보낸 프레임에 bounds를 실어야 그림자 캐시와
    // Realtime이 꺼진 뷰포트가 새 정점으로 다시 그린다.
    const uint64 uploaded = connection_->UploadedSceneMeshVertices(mesh);
    primitive.vertexRevisionInFlight = uploaded;
    primitive.visibilityRevisionInFlight = mesh.VisibilityRevision();
    primitive.sceneMeshInFlight = true;

    // 렌더 메시의 bounds는 메시를 더할 때의 것이다. 새 인스턴스도 그 뒤에 바뀐 정점이 있으면 지금
    // bounds를 함께 싣는다.
    const uint64 vertexRevision = primitive.addSent ? primitive.vertexRevisionSent : 0;
    if (uploaded != vertexRevision) {
        out.bounds[out.boundsCount++] = {primitive.instance, mesh.RenderBounds()};
    }

    // 새 인스턴스의 숨긴 section은 추가에 싣는다.
    if (primitive.addSent && primitive.visibilityRevisionSent != mesh.VisibilityRevision()) {
        for (uint32 section = 0; section < mesh.SectionCount(); ++section) {
            out.visibility[out.visibilityCount++] = {primitive.instance, section,
                                                     mesh.IsSectionVisible(section)};
        }
    }
}

Result<Span<const uint32>> RenderSceneSubsystem::HiddenSections(FrameArena& arena,
                                                                const SceneMesh& mesh) noexcept {
    usize count = 0;
    for (uint32 section = 0; section < mesh.SectionCount(); ++section) {
        count += mesh.IsSectionVisible(section) ? 0u : 1u;
    }

    auto hidden = arena.TryNewArray<uint32>(count);
    if (!hidden) {
        return Result<Span<const uint32>>::Failure(hidden.Error());
    }

    usize at = 0;
    for (uint32 section = 0; section < mesh.SectionCount(); ++section) {
        if (!mesh.IsSectionVisible(section)) {
            hidden.Value()[at++] = section;
        }
    }

    return Result<Span<const uint32>>::Success(
        Span<const uint32>(hidden.Value().Data(), hidden.Value().Size()));
}

} // namespace rocks
