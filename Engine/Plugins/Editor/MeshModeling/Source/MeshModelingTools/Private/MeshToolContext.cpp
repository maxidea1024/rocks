#include <Core/Move.h>
#include <DynamicMesh/DynamicMesh.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Localization/Text.h>
#include <MeshModelingTools/MeshToolContext.h>
#include <MeshModelingTools/MeshToolHost.h>
#include <MeshModelingTools/MeshToolSession.h>

namespace rocks::editor {

Allocator& MeshToolContext::GetAllocator() const noexcept {
    return session_.allocator_;
}

const DynamicMesh& MeshToolContext::Mesh() const noexcept {
    return session_.host_.Mesh();
}

const BoneHierarchy* MeshToolContext::Bones() const noexcept {
    return session_.host_.Bones();
}

Optional<uint32> MeshToolContext::CurrentBone() const noexcept {
    return session_.host_.CurrentBone();
}

EditorPreviewViewport* MeshToolContext::Viewport() const noexcept {
    return session_.host_.Viewport();
}

Result<WorkerScheduler*> MeshToolContext::Workers() const noexcept {
    return session_.host_.Workers();
}

ObjectHandle MeshToolContext::Settings() const noexcept {
    return session_.Settings();
}

ObjectRegistry& MeshToolContext::Objects() const noexcept {
    return session_.host_.History().Registry();
}

Result<void> MeshToolContext::Record(UniquePtr<MeshToolChange>& change, StringView title) noexcept {
    // 빈 변경은 세션이 도구를 켠 기록에 쓴다.
    if (change == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return session_.RecordStep(change, title);
}

Result<void> MeshToolContext::Commit(DynamicMesh&& mesh, StringView title) noexcept {
    return session_.CommitMesh(Move(mesh), title);
}

void MeshToolContext::ShowPreview(const DynamicMesh* mesh) noexcept {
    session_.host_.ShowPreview(mesh);
}

Result<void> MeshToolContext::ShowVertexColors(Span<const LinearColor> colors) noexcept {
    return session_.host_.ShowVertexColors(colors);
}

void MeshToolContext::ShowNotice(const Text& notice) noexcept {
    session_.host_.ShowNotice(notice);
}

void MeshToolContext::RequestUpdate() noexcept {
    session_.host_.RequestUpdate();
}

} // namespace rocks::editor
