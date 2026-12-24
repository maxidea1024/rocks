#include <WorldIntegration/Rendering/RenderSceneConnection.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <RenderBase/RenderBufferUpload.h>
#include <WorldIntegration/Meshes/SceneMesh.h>

#include "SceneMeshRecord.h"

// 장면 연결의 실행 중 메시다(Docs/Design/UiToolkit 53.11.7절 UH6e2): 첫 사용자 때 버퍼를 올리고,
// 마지막 사용자가 놓으면 제거가 받아들여진 뒤의 lane 표지에서 버퍼를 놓는다.
namespace rocks {

namespace {

constexpr LogCategory LogRenderSceneMeshes{"WorldIntegration.RenderScene"};

} // namespace

Result<render::RenderHandle>
RenderSceneConnection::UploadSceneMesh(const SceneMesh& mesh) noexcept {
    using Uploaded = Result<render::RenderHandle>;
    const Span<const uint8> bytes = mesh.BufferBytes();
    auto blob = render::RenderBlob::TryAllocate(
        allocator_, static_cast<usize>(render::MeshBufferSize(bytes.Size())));
    if (!blob) {
        return Uploaded::Failure(blob.Error());
    }

    const Span<uint8> data = blob.Value().MutableView();
    platform::MemoryZero(data.Data(), data.Size());
    platform::MemoryCopy(data.Data(), bytes.Data(), bytes.Size());
    auto handle = lane_.ReserveHandle(render::RenderResourceKind::Buffer);
    if (!handle) {
        return handle;
    }

    // 게시한 작업은 이 메시를 추가하는 packet보다 먼저 끝난다. 생성이 실패하면 렌더러가 그 메시를
    // 그리지 않고 장치 오류는 업로드 작업이 남긴다.
    render::RenderBufferUpload upload;
    upload.handle = handle.Value();
    upload.desc.size = data.Size();
    upload.desc.usage =
        graphics::BufferUsage::Vertex | graphics::BufferUsage::Index | render::MeshBufferReadUsage;
    upload.bytes = Move(blob.Value());
    if (auto posted = lane_.PostResource(Move(upload), &render::CreateRenderBufferOnLane);
        !posted) {
        RetireSceneMeshBuffer(handle.Value());
        return Uploaded::Failure(posted.Error());
    }

    return handle;
}

void RenderSceneConnection::RetireSceneMeshBuffer(render::RenderHandle buffer) noexcept {
    if (auto retired = lane_.Retire(buffer); !retired) {
        Log::Warning(LogRenderSceneMeshes, "Scene mesh buffer could not be retired: {Error}",
                     ErrorCodeName(retired.Error()));
    }
}

Result<render::RenderMeshId>
RenderSceneConnection::UseSceneMesh(const SharedPtr<SceneMesh>& mesh) noexcept {
    using Used = Result<render::RenderMeshId>;
    if (!mesh) {
        return Used::Failure(ErrorCode::InvalidArgument);
    }

    if (SharedPtr<SceneMeshRecord>* existing = sceneMeshes_.Find(mesh.Get())) {
        ++(*existing)->users;
        return Used::Success(render::RenderMeshId{(*existing)->slot});
    }

    auto slot = Allocate(meshSlots_);
    if (!slot) {
        return Used::Failure(slot.Error());
    }

    auto buffer = UploadSceneMesh(*mesh);
    if (!buffer) {
        Free(meshSlots_, slot.Value());
        return Used::Failure(buffer.Error());
    }

    auto record =
        SharedPtr<SceneMeshRecord>::TryMake(allocator_, mesh, slot.Value(), buffer.Value());
    ErrorCode error = record ? ErrorCode::None : record.Error();
    if (record) {
        record.Value()->users = 1;
        const SceneMesh* const key = mesh.Get();
        if (auto inserted = sceneMeshes_.Insert(key, record.Value()); !inserted) {
            error = inserted.Error();
        }
    }

    if (error != ErrorCode::None) {
        RetireSceneMeshBuffer(buffer.Value());
        Free(meshSlots_, slot.Value());
        return Used::Failure(error);
    }

    return Used::Success(render::RenderMeshId{slot.Value()});
}

void RenderSceneConnection::UnuseSceneMesh(const SceneMesh& mesh) noexcept {
    // BuildFrame과 Commit 사이에는 게임 코드가 돌지 않는다(Unuse와 같은 계약).
    if (buildOpen_) {
        Log::Fatal(LogRenderSceneMeshes, "A scene mesh was released between BuildFrame and Commit");
    }

    // 사용자가 0이 된 기록은 다음 BuildFrame이 지운다(RetireUnusedSceneMeshes).
    if (SharedPtr<SceneMeshRecord>* found = sceneMeshes_.Find(&mesh)) {
        --(*found)->users;
    }
}

void RenderSceneConnection::RetireUnusedSceneMeshes() noexcept {
    (void)sceneMeshes_.EraseIf([this](const SceneMesh* const&,
                                      const SharedPtr<SceneMeshRecord>& record) noexcept -> bool {
        if (record->users != 0) {
            return false;
        }

        if (!record->added) {
            // 렌더러에 보낸 적이 없다 — 바로 놓는다.
            Free(meshSlots_, record->slot);
            RetireSceneMeshBuffer(record->buffer);
            return true;
        }

        Retiring entry;
        entry.kind = RetiringKind::SceneMesh;
        entry.slot = record->slot;
        entry.removeNeeded = true;
        entry.sceneMesh = record;
        if (!releases_.TryPushBack(entry)) {
            Log::Fatal(LogRenderSceneMeshes, "Render scene could not queue a scene mesh removal");
        }

        return true;
    });
}

bool RenderSceneConnection::IsSceneMeshSendable(const SceneMesh& mesh) const noexcept {
    const SharedPtr<SceneMeshRecord>* record = sceneMeshes_.Find(&mesh);
    return record != nullptr && ((*record)->added || (*record)->addInFlight);
}

usize RenderSceneConnection::PrepareSceneMeshes() noexcept {
    usize adds = 0;
    sceneMeshes_.ForEach(
        [&adds](const SceneMesh* const&, SharedPtr<SceneMeshRecord>& record) noexcept {
            record->addInFlight = !record->added;
            adds += record->addInFlight ? 1u : 0u;
        });
    return adds;
}

void RenderSceneConnection::FillSceneMeshes(Span<render::RenderMeshAdd> adds) const noexcept {
    usize add = 0;
    sceneMeshes_.ForEach([&](const SceneMesh* const&,
                             const SharedPtr<SceneMeshRecord>& record) noexcept {
        if (record->addInFlight) {
            adds[add++] = render::RenderMeshAdd{render::RenderMeshId{record->slot}, record->desc};
        }
    });
}

void RenderSceneConnection::CommitSceneMeshes(bool accepted) noexcept {
    sceneMeshes_.ForEach(
        [accepted](const SceneMesh* const&, SharedPtr<SceneMeshRecord>& record) noexcept {
            record->added = record->added || (accepted && record->addInFlight);
            record->addInFlight = false;
        });
}

void RenderSceneConnection::ReleaseSceneMeshes() noexcept {
    sceneMeshes_.ForEach(
        [this](const SceneMesh* const&, SharedPtr<SceneMeshRecord>& record) noexcept {
            RetireSceneMeshBuffer(record->buffer);
        });
    sceneMeshes_.Clear();
}

} // namespace rocks
