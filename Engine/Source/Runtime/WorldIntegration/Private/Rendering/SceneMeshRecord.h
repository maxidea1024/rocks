#pragma once

#include <Core/Containers/SlotArray.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/RenderMeshDesc.h>
#include <WorldIntegration/Meshes/SceneMesh.h>

namespace rocks {

// 장면 연결이 SceneMesh 하나마다 갖는 렌더 쪽 상태다(Docs/Design/UiToolkit 53.11.7절 UH6e2). desc의
// span은 이 객체와 mesh를 가리키므로 옮기거나 복사하지 않는다.
struct SceneMeshRecord {
    SceneMeshRecord(SharedPtr<SceneMesh> source, SlotHandle meshSlot,
                    render::RenderHandle meshBuffer) noexcept
        : mesh(Move(source)), slot(meshSlot), buffer(meshBuffer),
          desc(mesh->MakeRenderDesc(render::RenderBufferRef{meshBuffer.slot}, streams)),
          uploadedVertices(mesh->VertexRevision()) {
    }

    SceneMeshRecord(const SceneMeshRecord&) = delete;
    SceneMeshRecord& operator=(const SceneMeshRecord&) = delete;

    SharedPtr<SceneMesh> mesh;
    SlotHandle slot;
    render::RenderHandle buffer;
    render::RenderVertexStreamDesc streams[SceneMesh::MaxStreams];
    render::RenderMeshDesc desc;
    // 버퍼에 올린 정점의 판 번호다(SceneMesh::VertexRevision).
    uint64 uploadedVertices;
    // 정점을 올리지 못했다고 알렸다. 성공할 때까지 다시 알리지 않는다.
    bool updateFailed = false;
    uint32 users = 0;
    // 렌더러에 추가가 갔다(받아들여짐).
    bool added = false;
    // 이번 BuildFrame에 추가를 실었다.
    bool addInFlight = false;
};

} // namespace rocks
