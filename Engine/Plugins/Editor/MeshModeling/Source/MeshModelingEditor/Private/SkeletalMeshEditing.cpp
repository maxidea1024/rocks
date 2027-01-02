#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletalMeshEditing.h"

#include "MeshModelingEditorLog.h"
#include "MeshModelingWorkers.h"
#include "SkeletalMeshSourceHash.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <DynamicMeshFramework/MeshSourceCarry.h>
#include <DynamicMeshFramework/MeshSourceConversion.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionToken.h>
#include <EditorMesh/MeshEditorHost.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportView.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/EditableText.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Object/ObjectRegistry.h>
#include <PlatformWindow/Clipboard.h>
#include <SkeletonView/SkeletonItemRef.h>
#include <SkeletonView/SkeletonModel.h>
#include <SkeletonView/SkeletonSelection.h>

namespace rocks::editor {

namespace {

constexpr StringView ApplyTitle = "Apply Mesh";
constexpr StringView DiscardTitle = "Discard Mesh Changes";

} // namespace

SkeletalMeshEditing::SkeletalMeshEditing(Allocator& allocator, MeshEditorHost& host,
                                         MeshToolRegistry& registry,
                                         MeshModelingWorkers& workers) noexcept
    : allocator_(allocator), host_(host), workers_(workers),
      edited_(allocator, host.Document().History()), original_(allocator), bones_(allocator),
      colors_(allocator), shown_(allocator), session_(allocator, registry, *this) {
    edited_.SetOnChanged(Delegate<void()>::CreateLambda([this]() noexcept { OnEditedChanged(); }));
}

SkeletalMeshEditing::~SkeletalMeshEditing() noexcept {
    // 부서지는 동안의 알림은 받을 쪽이 없다.
    changed_.Unbind();
    settle_.Unbind();
    (void)host_.BoneSelection().OnChanged().Remove(picked_);
    (void)host_.OnSkeletonChanged().Remove(skeletonChanged_);
    if (UnappliedCount() != 0) {
        Log::Warning(LogMeshModelingEditor,
                     "{Count} mesh changes of LOD {Lod} were dropped without being applied",
                     UnappliedCount(), lod_);
    }
}

Result<void> SkeletalMeshEditing::Open() noexcept {
    if (auto opened = session_.Open(); !opened) {
        return opened;
    }

    if (auto listening = ListenToBones(); !listening) {
        return listening;
    }

    // 실패는 Warning으로 남고, 에셋이 바뀌면 다시 읽는다.
    (void)Sync();
    return Result<void>::Success();
}

Result<void> SkeletalMeshEditing::ListenToBones() noexcept {
    auto picked =
        host_.BoneSelection().OnChanged().TryAddLambda([this]() noexcept { OnBonePicked(); });
    if (!picked) {
        return Result<void>::Failure(picked.Error());
    }

    picked_ = picked.Value();
    // 본이 사라져 고른 것이 빠질 때는 고르기가 알리지 않는다.
    auto changed = host_.OnSkeletonChanged().TryAddLambda([this]() noexcept { OnBonePicked(); });
    if (!changed) {
        return Result<void>::Failure(changed.Error());
    }

    skeletonChanged_ = changed.Value();
    notedBone_ = CurrentBone();
    return Result<void>::Success();
}

void SkeletalMeshEditing::OnBonePicked() noexcept {
    const Optional<uint32> bone = CurrentBone();
    if (bone != notedBone_) {
        notedBone_ = bone;
        session_.NoteCurrentBone();
    }
}

const DynamicMesh& SkeletalMeshEditing::ShownMesh() const noexcept {
    return preview_ != nullptr ? *preview_ : edited_.Mesh();
}

Result<void> SkeletalMeshEditing::SetEnabled(bool enabled) noexcept {
    if (enabled == enabled_) {
        return Result<void>::Success();
    }

    if (!enabled) {
        if (session_.IsActive() || UnappliedCount() != 0) {
            return Result<void>::Failure(ErrorCode::Busy);
        }

        if (auto unloaded = Unload(); !unloaded) {
            return unloaded;
        }
    }

    enabled_ = enabled;
    checked_ = false;
    failed_ = false;
    NoteChanged();
    return enabled ? Sync() : Result<void>::Success();
}

void SkeletalMeshEditing::Tick(double seconds) noexcept {
    (void)Sync();
    if (session_.NeedsTick()) {
        session_.Tick(seconds);
    }
}

Result<void> SkeletalMeshEditing::Sync() noexcept {
    if (!enabled_) {
        return Result<void>::Success();
    }

    // 도구가 켜진 동안 창은 LOD를 바꾸지 않는다. 그래도 바뀌었으면 도구가 끝난 뒤에 따라간다.
    const uint32 lod = session_.IsActive() ? lod_ : host_.Lod();
    if (checked_ && host_.Document().Revision() == documentRevision_ && lod == checkedLod_) {
        return Result<void>::Success();
    }

    if (auto idle = History().CheckIdle(); !idle) {
        return idle;
    }

    // 같은 실패를 프레임마다 되풀이하지 않는다.
    auto synced = SyncLod(lod);
    if (synced || synced.Error() != ErrorCode::Busy) {
        documentRevision_ = host_.Document().Revision();
        checkedLod_ = lod;
        checked_ = true;
    }

    return synced;
}

Result<void> SkeletalMeshEditing::SyncLod(uint32 lod) noexcept {
    if (lod != lod_) {
        // 앞 LOD의 변경은 적용하고 떠난다. 적용하지 못하면 사본을 그대로 두고 다음에 다시 한다.
        if (UnappliedCount() != 0) {
            if (auto applied = Apply(); !applied) {
                return applied;
            }
        }

        failed_ = false;
        return Load(lod);
    }

    if (!host_.CanEditLod(lod)) {
        return loaded_ ? Load(lod) : Result<void>::Success();
    }

    auto hash = HashSkeletalMeshSource(host_, lod);
    if (!hash) {
        return Result<void>::Failure(hash.Error());
    }

    if (hash.Value() == edited_.SourceHash() && (loaded_ || failed_)) {
        return Result<void>::Success();
    }

    return Load(lod);
}

Result<void> SkeletalMeshEditing::Load(uint32 lod) noexcept {
    // 켜진 도구는 옛 사본의 번호를 쥐고 있다.
    if (session_.IsActive()) {
        if (auto ended =
                session_.End(session_.HasAccept() ? MeshToolEnd::Cancel : MeshToolEnd::Complete);
            !ended) {
            return ended;
        }

        if (session_.IsActive()) {
            return Result<void>::Failure(ErrorCode::Busy);
        }
    }

    if (const uint32 dropped = UnappliedCount(); dropped != 0) {
        Log::Warning(LogMeshModelingEditor,
                     "LOD {Lod} was changed outside the mesh tools; {Count} mesh changes that were "
                     "not applied are dropped",
                     lod_, dropped);
    }

    if (auto unloaded = Unload(); !unloaded) {
        return unloaded;
    }

    lod_ = lod;
    if (!host_.CanEditLod(lod)) {
        NoteChanged();
        return Result<void>::Success();
    }

    auto hash = HashSkeletalMeshSource(host_, lod);
    MeshSource source(allocator_);
    BoneHierarchy bones(allocator_);
    DynamicMesh mesh(allocator_);
    MeshReadReport report;
    Result<void> read =
        hash ? host_.ReadLodSource(lod, source) : Result<void>::Failure(hash.Error());
    if (read) {
        read = ReadMeshSource(source, {}, mesh, report);
    }

    if (read) {
        read = CopyBones(bones);
    }

    if (read) {
        read = edited_.Load(Move(mesh), hash.Value());
    }

    if (!read) {
        Log::Warning(LogMeshModelingEditor,
                     "LOD {Lod} could not be opened for the mesh tools ({Error})", lod,
                     ErrorCodeName(read.Error()));
        // 원본이 바뀔 때까지 다시 읽지 않는다.
        if (hash) {
            DynamicMesh none(allocator_);
            if (auto marked = edited_.Load(Move(none), hash.Value()); marked) {
                failed_ = true;
                NoteChanged();
                return Result<void>::Success();
            }
        }

        NoteChanged();
        return read;
    }

    if (report.removedTriangles != 0 || report.splitTriangles != 0 || report.fixedValues != 0) {
        Log::Warning(LogMeshModelingEditor,
                     "LOD {Lod} was repaired for the mesh tools: {Removed} triangles removed, "
                     "{Split} split from shared edges, {Fixed} values fixed",
                     lod, report.removedTriangles, report.splitTriangles, report.fixedValues);
    }

    original_ = Move(source);
    bones_ = Move(bones);
    loaded_ = true;
    OnBonePicked();
    NoteChanged();
    return Result<void>::Success();
}

Result<void> SkeletalMeshEditing::Unload() noexcept {
    DynamicMesh none(allocator_);
    if (auto emptied = edited_.Load(Move(none)); !emptied) {
        return emptied;
    }

    original_ = MeshSource(allocator_);
    bones_ = BoneHierarchy(allocator_);
    preview_ = nullptr;
    (void)ShowVertexColors({});
    loaded_ = false;
    failed_ = false;
    NoteChanged();
    return Result<void>::Success();
}

Result<void> SkeletalMeshEditing::CopyBones(BoneHierarchy& bones) const noexcept {
    TransactionHistory& history = host_.Document().History();
    auto resolved = history.Registry().Resolve<SkeletalMesh>(history.Access(), host_.Mesh());
    if (!resolved) {
        return Result<void>::Failure(resolved.Error());
    }

    auto mesh = resolved.Value().Get();
    return mesh ? CopyBoneHierarchy(mesh.Value()->bones, bones)
                : Result<void>::Failure(mesh.Error());
}

Result<void> SkeletalMeshEditing::FinishAndApply() noexcept {
    if (session_.IsActive()) {
        if (auto ended = session_.EndIfAble(true); !ended) {
            return ended;
        }

        if (session_.IsActive()) {
            return Result<void>::Failure(ErrorCode::Busy);
        }
    }

    return Apply();
}

Result<void> SkeletalMeshEditing::Apply() noexcept {
    if (UnappliedCount() == 0) {
        return Result<void>::Success();
    }

    auto token = History().BeginToken(ApplyTitle);
    if (!token) {
        return Result<void>::Failure(token.Error());
    }

    if (auto applied = ApplyToAsset(); !applied) {
        (void)token.Value().Cancel();
        return applied;
    }

    return token.Value().End();
}

Result<void> SkeletalMeshEditing::Discard() noexcept {
    if (session_.IsActive() && session_.HasAccept()) {
        if (auto ended = session_.End(MeshToolEnd::Cancel); !ended) {
            return ended;
        }

        if (session_.IsActive()) {
            return Result<void>::Failure(ErrorCode::Busy);
        }
    }

    return loaded_ ? edited_.Discard(DiscardTitle) : Result<void>::Success();
}

TransactionHistory& SkeletalMeshEditing::History() noexcept {
    return host_.Document().History();
}

Result<void> SkeletalMeshEditing::Commit(DynamicMesh&& mesh) noexcept {
    return loaded_ ? edited_.Commit(Move(mesh)) : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> SkeletalMeshEditing::ApplyToAsset() noexcept {
    if (UnappliedCount() == 0) {
        return Result<void>::Success();
    }

    auto written = WriteAsset();
    if (!written) {
        Log::Error(LogMeshModelingEditor,
                   "The mesh changes of LOD {Lod} could not be applied ({Error})", lod_,
                   ErrorCodeName(written.Error()));
    }

    return written;
}

Result<void> SkeletalMeshEditing::WriteAsset() noexcept {
    // 밖에서 바뀐 원본을 덮어쓰지 않는다. 다음 Sync가 사본을 새로 읽는다.
    auto current = HashSkeletalMeshSource(host_, lod_);
    if (!current) {
        return Result<void>::Failure(current.Error());
    }

    if (current.Value() != edited_.SourceHash()) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    Array<StringView> slots(allocator_);
    Array<uint32> lost(allocator_);
    MeshSource written(allocator_);
    auto done = ReadMaterialSlotNames(original_, slots);
    if (done) {
        done = WriteMeshSource(edited_.Mesh(), {.materialSlotNames = slots.View()}, written);
    }

    if (done) {
        done = CarryMeshSourceAttributes(original_, edited_.Mesh(), written, lost);
    }

    if (done) {
        done = host_.WriteLodSource(lod_, written);
    }

    if (!done) {
        return done;
    }

    // 여기서 실패하면 에셋은 이미 새 원본이다. 다음 Sync가 해시로 알아채고 사본을 새로 읽는다.
    auto hash = HashSkeletalMeshSource(host_, lod_);
    if (!hash) {
        return Result<void>::Failure(hash.Error());
    }

    if (auto noted = edited_.NoteApplied(hash.Value()); !noted) {
        return noted;
    }

    if (!lost.IsEmpty()) {
        Log::Warning(LogMeshModelingEditor,
                     "{Count} attributes of LOD {Lod} could not be kept: no triangle that had them "
                     "is left",
                     lost.Size(), lod_);
    }

    return Result<void>::Success();
}

void SkeletalMeshEditing::SettleEdits(bool keeps) noexcept {
    (void)settle_.ExecuteIfBound(keeps);
}

ObjectHandle SkeletalMeshEditing::SettingsOuter() const noexcept {
    const AssetDocument* const asset = host_.Document().AsAssetDocument();
    return asset != nullptr ? asset->Package() : ObjectHandle{};
}

const BoneHierarchy* SkeletalMeshEditing::Bones() const noexcept {
    return loaded_ && !bones_.bones.IsEmpty() ? &bones_ : nullptr;
}

Optional<uint32> SkeletalMeshEditing::CurrentBone() const noexcept {
    const Span<const SkeletonItemRef> picked = host_.BoneSelection().Items();
    if (!loaded_ || picked.IsEmpty() || picked[picked.Size() - 1].kind != SkeletonItemKind::Bone) {
        return {};
    }

    // 메시의 본은 항목 번호가 곧 본 번호다. 스켈레톤에만 있는 본은 그 뒤에 있다.
    const uint32 item = host_.Skeleton().Find(picked[picked.Size() - 1]);
    return item < bones_.bones.Size() ? Optional<uint32>(item) : Optional<uint32>();
}

Result<void> SkeletalMeshEditing::ReadSelectedBones(Array<uint32>& bones) const noexcept {
    bones.Clear();
    for (const SkeletonItemRef& picked : host_.BoneSelection().Items()) {
        const uint32 item = picked.kind == SkeletonItemKind::Bone && loaded_
                                ? host_.Skeleton().Find(picked)
                                : InvalidMeshId;
        if (item < bones_.bones.Size()) {
            if (auto added = bones.TryPushBack(item); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

void SkeletalMeshEditing::SelectBone(uint32 bone) noexcept {
    if (!loaded_ || bone >= bones_.bones.Size()) {
        return;
    }

    // 고르기가 바뀌면 본 목록이 그 본으로 스스로 간다.
    if (auto selected = host_.BoneSelection().SelectOne(
            {.kind = SkeletonItemKind::Bone, .name = bones_.bones[bone].name});
        !selected) {
        Log::Warning(LogMeshModelingEditor, "The bone could not be selected ({Error})",
                     ErrorCodeName(selected.Error()));
    }
}

Result<void> SkeletalMeshEditing::ReadClipboardText(String& text) const noexcept {
    return platform::ReadClipboardText(text);
}

Result<void> SkeletalMeshEditing::WriteClipboardText(StringView text) noexcept {
    return platform::WriteClipboardText(text);
}

EditorPreviewViewport* SkeletalMeshEditing::Viewport() noexcept {
    return &host_.Viewport();
}

Result<WorkerScheduler*> SkeletalMeshEditing::Workers() noexcept {
    return workers_.Get();
}

void SkeletalMeshEditing::ShowNotice(const Text& notice) noexcept {
    notice_ = notice.Clone();
    NoteChanged();
}

void SkeletalMeshEditing::ShowPointerText(const Text& text, const Vec2d& pixel) noexcept {
    if (text.IsEmpty() && pointerText_.IsEmpty()) {
        return;
    }

    pointerText_ = text.Clone();
    pointerTextPlace_ = pixel;
    NoteChanged();
}

void SkeletalMeshEditing::ShowPreview(const DynamicMesh* mesh) noexcept {
    preview_ = mesh;
    NoteShown();
}

Result<void> SkeletalMeshEditing::ShowVertexColors(Span<const LinearColor> colors) noexcept {
    if (colors.IsEmpty() && colors_.IsEmpty()) {
        return Result<void>::Success();
    }

    if (!colors.IsEmpty() && colors.Size() != ShownMesh().VertexIdLimit()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 지우는 것은 실패하지 않는다.
    colors_.Clear();
    auto copied = colors_.TryAppend(colors);
    ++colorRevision_;
    host_.Viewport().View().RequestRedraw();
    return copied;
}

Result<void> SkeletalMeshEditing::NoteShownWeights(Span<const uint32> vertices) noexcept {
    host_.Viewport().View().RequestRedraw();
    return shown_.AddWeights(vertices);
}

Result<void> SkeletalMeshEditing::UpdateVertexColors(Span<const uint32> vertices,
                                                     Span<const LinearColor> colors) noexcept {
    if (colors_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (vertices.Size() != colors.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < vertices.Size(); ++index) {
        if (vertices[index] >= colors_.Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        colors_[vertices[index]] = colors[index];
    }

    host_.Viewport().View().RequestRedraw();
    return shown_.AddColors(vertices);
}

Result<uint64> SkeletalMeshEditing::ReadShownPositions(uint64 revision, Array<Vec3d>& positions,
                                                       Array<uint32>& moved) const noexcept {
    return shown_.Read(revision, positions, moved);
}

void SkeletalMeshEditing::FocusViewport() noexcept {
    EditorViewportView& view = host_.Viewport().View();
    ui::Application* const application = ui::Application::Find(view);
    if (application == nullptr) {
        return;
    }

    const uint32 user = application->LastInputUser();
    const SharedPtr<ui::Element> focused = application->GetFocus(user);
    if (focused && (focused.Get() == &view || focused->IsA<ui::EditableText>())) {
        return;
    }

    // 창이 아직 붙지 않았거나 닫히는 중이면 옮길 곳이 없다.
    (void)application->SetFocus(user, view);
}

void SkeletalMeshEditing::RequestUpdate() noexcept {
    host_.Viewport().View().RequestRedraw();
    NoteChanged();
}

void SkeletalMeshEditing::OnEditedChanged() noexcept {
    if (edited_.SourceHash() != source_) {
        source_ = edited_.SourceHash();
        ++sourceRevision_;
    }

    NoteShown();
}

void SkeletalMeshEditing::NoteChanged() noexcept {
    (void)changed_.ExecuteIfBound();
}

void SkeletalMeshEditing::NoteShown() noexcept {
    shown_.Reset();
    ++shownRevision_;
    host_.Viewport().View().RequestRedraw();
    NoteChanged();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
