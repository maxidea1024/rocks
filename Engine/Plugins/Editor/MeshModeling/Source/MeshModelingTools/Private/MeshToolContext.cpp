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

Result<void> MeshToolContext::BeginGesture(StringView title) noexcept {
    return session_.BeginGesture(title);
}

void MeshToolContext::EndGesture() noexcept {
    session_.EndGesture();
}

bool MeshToolContext::HasGesture() const noexcept {
    return session_.gesture_.IsOpen();
}

Result<void> MeshToolContext::EditSetting(StringView field, float value,
                                          StringView title) noexcept {
    FieldValue written(GetAllocator());
    written.kind = ValueKind::Float32;
    written.float32 = value;
    return session_.EditSetting(field, written, title);
}

Result<void> MeshToolContext::EditEnumSetting(StringView field, TypeId type, int64 value,
                                              StringView title) noexcept {
    FieldValue written(GetAllocator());
    written.kind = ValueKind::Enum;
    written.signedInteger = value;
    written.type = type;
    return session_.EditSetting(field, written, title);
}

Result<void> MeshToolContext::ReadSelectedBones(Array<uint32>& bones) const noexcept {
    return session_.host_.ReadSelectedBones(bones);
}

void MeshToolContext::SelectBone(uint32 bone) noexcept {
    session_.host_.SelectBone(bone);
}

Result<void> MeshToolContext::ReadClipboardText(String& text) const noexcept {
    return session_.host_.ReadClipboardText(text);
}

Result<void> MeshToolContext::WriteClipboardText(StringView text) noexcept {
    return session_.host_.WriteClipboardText(text);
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

Result<void> MeshToolContext::NoteShownWeights(Span<const uint32> vertices) noexcept {
    return session_.host_.NoteShownWeights(vertices);
}

Result<void> MeshToolContext::UpdateVertexColors(Span<const uint32> vertices,
                                                 Span<const LinearColor> colors) noexcept {
    return session_.host_.UpdateVertexColors(vertices, colors);
}

Result<uint64> MeshToolContext::ReadShownPositions(uint64 revision, Array<Vec3d>& positions,
                                                   Array<uint32>& moved) const noexcept {
    return session_.host_.ReadShownPositions(revision, positions, moved);
}

void MeshToolContext::FocusViewport() noexcept {
    session_.host_.FocusViewport();
}

void MeshToolContext::ShowNotice(const Text& notice) noexcept {
    session_.host_.ShowNotice(notice);
}

void MeshToolContext::ShowPointerText(const Text& text, const Vec2d& pixel) noexcept {
    session_.host_.ShowPointerText(text, pixel);
}

void MeshToolContext::RequestUpdate() noexcept {
    session_.host_.RequestUpdate();
}

} // namespace rocks::editor
