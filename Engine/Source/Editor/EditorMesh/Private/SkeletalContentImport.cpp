#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletalContentImport.h"
#include "Extensions/MeshEditorExtensions.h"

#include "EditorMeshLog.h"
#include "MeshFileImport.h"

#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Import/ImportProgress.h>
#include <EditorFramework/Import/ImportReport.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <MeshTools/Import/MeshFileReaderRegistry.h>
#include <MeshTools/Import/MorphTargetImport.h>
#include <MeshTools/Import/SkeletalContentImport.h>
#include <MeshTools/Import/SkeletalSkinImport.h>
#include <MeshTools/MeshSectionEditing.h>

#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AssetDatabase/AssetService.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/ScopeExit.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/Path.h>
#include <Localization/Loc.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>
#include <MeshSource/MeshSource.h>
#include <Object/ObjectRegistry.h>
#include <UiCore/Element.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral ChooseGeometryText =
    Loc("MeshEditor.ContentImport.ChooseGeometry", "Choose a file to import geometry");
constexpr TextLiteral ChooseSkinText =
    Loc("MeshEditor.ContentImport.ChooseSkin", "Choose a file to import skinning weights");
constexpr TextLiteral GeometrySucceededText =
    Loc("MeshEditor.ContentImport.GeometrySucceeded", "Geometry imported successfully!");
constexpr TextLiteral SkinSucceededText =
    Loc("MeshEditor.ContentImport.SkinSucceeded", "Skinning weights imported successfully!");
constexpr TextLiteral ContentFailedTitleText =
    Loc("MeshEditor.ContentImport.FailedTitle", "Reimport Content");
constexpr TextLiteral GeometryFailedText =
    Loc("MeshEditor.ContentImport.GeometryFailed", "Failed to import the geometry: {Reason}.");
constexpr TextLiteral SkinFailedText =
    Loc("MeshEditor.ContentImport.SkinFailed", "Failed to import the skinning weights: {Reason}.");
constexpr TextLiteral NoSkinToKeepText =
    Loc("MeshEditor.ContentImport.NoSkinToKeep", "LOD0 of the mesh has no skin weights to keep");
constexpr TextLiteral NoGeometryToKeepText =
    Loc("MeshEditor.ContentImport.NoGeometryToKeep", "LOD0 of the mesh has no geometry to keep");
constexpr TextLiteral FileNoBonesText =
    Loc("MeshEditor.ContentImport.NoBones", "the file has no bones");
constexpr TextLiteral NoWeightsText =
    Loc("MeshEditor.ContentImport.NoWeights", "the file has no skin weights");
constexpr TextLiteral NoTrianglesText =
    Loc("MeshEditor.ContentImport.NoTriangles", "the file has no triangles");
constexpr TextLiteral InvalidBonesText = Loc("MeshEditor.ContentImport.InvalidBones",
                                             "the bones of the file are not valid (''{Bone}'')");
constexpr TextLiteral InvalidHierarchyText =
    Loc("MeshEditor.ContentImport.InvalidHierarchy", "the bones of the file are not valid");
constexpr TextLiteral LodBoneText =
    Loc("MeshEditor.ContentImport.LodBone",
        "the file has no bone ''{Bone}'', which LOD{Lod} of the mesh uses");
constexpr TextLiteral SkinSocketBoneText =
    Loc("MeshEditor.ContentImport.SocketBone",
        "the file has no bone ''{Bone}'', which the socket ''{Owner}'' uses");
constexpr TextLiteral ClothBoneText =
    Loc("MeshEditor.ContentImport.ClothBone",
        "the file has no bone ''{Bone}'', which the clothing ''{Owner}'' uses");
constexpr TextLiteral SkeletonMismatchText =
    Loc("MeshEditor.ContentImport.SkeletonMismatch",
        "the bone ''{Bone}'' of the file does not match the skeleton of the mesh");
constexpr TextLiteral HierarchyMismatchText =
    Loc("MeshEditor.ContentImport.HierarchyMismatch",
        "the bones of the file do not match the skeleton of the mesh");
constexpr TextLiteral VirtualBoneNameText =
    Loc("MeshEditor.ContentImport.VirtualBoneName",
        "the skeleton already has a virtual bone named ''{Bone}''");

constexpr StringView GeometrySubject = "The geometry";
constexpr StringView SkinSubject = "The skinning weights";
constexpr StringView GeometryTitle = "Reimport Geometry";
constexpr StringView SkinTitle = "Reimport Skinning Weights";

constexpr StringView SubjectOf(SkeletalMeshContent content) noexcept {
    return content == SkeletalMeshContent::Geometry ? GeometrySubject : SkinSubject;
}

// 로그에 쓰는 까닭의 이름이다.
StringView SkinIssueForLog(SkeletalSkinIssue issue) noexcept {
    switch (issue) {
    case SkeletalSkinIssue::None:
        break;
    case SkeletalSkinIssue::NoBones:
        return "the file has no bones";
    case SkeletalSkinIssue::NoWeights:
        return "the file has no skin weights";
    case SkeletalSkinIssue::NoTriangles:
        return "the file has no triangles";
    case SkeletalSkinIssue::InvalidBones:
        return "the bones of the file are not valid";
    case SkeletalSkinIssue::LodBone:
        return "the file lacks a bone that a LOD uses";
    case SkeletalSkinIssue::SocketBone:
        return "the file lacks the bone of a socket";
    case SkeletalSkinIssue::ClothBone:
        return "the file lacks a bone of the clothing";
    case SkeletalSkinIssue::SkeletonMismatch:
        return "the bones do not match the skeleton";
    case SkeletalSkinIssue::VirtualBoneName:
        return "a virtual bone has the same name";
    }

    return "unknown";
}

// content의 기록이다(All은 기록이 없다).
const MeshLodImportFile* RecordOf(const SkeletalMesh& mesh, SkeletalMeshContent content) noexcept {
    switch (content) {
    case SkeletalMeshContent::Geometry:
        return &mesh.contentSources.geometry;
    case SkeletalMeshContent::SkinWeights:
        return &mesh.contentSources.skinWeights;
    case SkeletalMeshContent::All:
        break;
    }

    return nullptr;
}

} // namespace

SkeletalContentImport::SkeletalContentImport(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

SkeletalContentImport::~SkeletalContentImport() noexcept {
    Release();
}

Result<void> SkeletalContentImport::Start(const StartArgs& args) noexcept {
    if (args.document == nullptr || args.commands == nullptr || args.mesh.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    document_ = args.document;
    assets_ = args.assets;
    readers_ = args.readers;
    window_ = args.window;
    extensions_ = args.extensions;
    reimport_ = args.reimport;
    target_.Set(MeshEditorKind::Skeletal, *args.document, *args.commands, args.mesh);
    return Result<void>::Success();
}

void SkeletalContentImport::SetElement(const SharedPtr<ui::Element>& element) noexcept {
    element_ = WeakPtr<ui::Element>(element);
}

void SkeletalContentImport::SetPresenter(ImportFileDialog::Presenter&& presenter) noexcept {
    // 대화상자는 처음 물을 때 만든다. 이미 있으면 그것에 바로 건다.
    if (dialog_) {
        dialog_->SetPresenter(Move(presenter));
        return;
    }

    presenter_ = Move(presenter);
}

void SkeletalContentImport::Release() noexcept {
    // 떠 있는 물음은 그 task가 대화상자를 쥔 채 끝낸다. 결과는 문서가 없으므로 버린다.
    target_.Reset();
    extensions_ = nullptr;
    document_ = nullptr;
    assets_ = nullptr;
    readers_ = nullptr;
    window_ = nullptr;
    reimport_ = nullptr;
    dialog_.Reset();
    done_.Unbind();
}

// ---- 상태 ----

bool SkeletalContentImport::IsBusy() const noexcept {
    return running_ || (dialog_ && dialog_->IsPending());
}

bool SkeletalContentImport::CanWrite() const noexcept {
    return target_.CanEdit() && assets_ != nullptr && assets_->CanImport() && readers_ != nullptr &&
           !readers_->Readers().IsEmpty();
}

bool SkeletalContentImport::CanImport() const noexcept {
    return !IsBusy() && CanWrite();
}

Result<void> SkeletalContentImport::CheckStart(SkeletalMeshContent content) const noexcept {
    if (!target_.IsSet()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (IsBusy()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    return CanWrite() && content != SkeletalMeshContent::All
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<SkeletalContentImport::Sources> SkeletalContentImport::ReadSources() const noexcept {
    Sources sources;
    auto read = target_.Visit(
        false, MeshVisitor::CreateLambda([&sources](const MeshView& view) noexcept {
            const SkeletalMeshContentSources& from = view.skeletalMesh->contentSources;
            sources.separate = !from.geometry.path.IsEmpty() || !from.skinWeights.path.IsEmpty();
            sources.last = from.last;
            return Result<bool>::Success(false);
        }));
    return read ? Result<Sources>::Success(sources) : Result<Sources>::Failure(read.Error());
}

Result<void> SkeletalContentImport::FindFile(SkeletalMeshContent content,
                                             FoundFile& out) const noexcept {
    MeshLodImportFile record(allocator_);
    auto read =
        target_.Visit(false, MeshVisitor::CreateLambda(
                                 [content, &record](const MeshView& view) noexcept -> Result<bool> {
                                     const MeshLodImportFile* from =
                                         RecordOf(*view.skeletalMesh, content);
                                     if (from == nullptr) {
                                         return Result<bool>::Success(false);
                                     }

                                     return record.root.TryAssign(from->root.View()) &&
                                                    record.path.TryAssign(from->path.View())
                                                ? Result<bool>::Success(false)
                                                : Result<bool>::Failure(ErrorCode::OutOfMemory);
                                 }));
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    out.own = !record.path.IsEmpty();
    if (!out.own) {
        return reimport_ != nullptr ? reimport_->SourceFile(out.path, out.exists)
                                    : Result<void>::Success();
    }

    if (assets_ != nullptr) {
        auto resolved = assets_->Service().ResolveImportFile(record.root.View(), record.path.View(),
                                                             out.path, &out.exists);
        if (resolved || resolved.Error() == ErrorCode::OutOfMemory) {
            return resolved;
        }

        // 다른 기기의 루트일 수 있다. 기록은 그대로 두고 새 파일을 묻게 한다.
        Log::Info(LogEditorMesh,
                  "The file of '{Subject}' ('{Root}', '{Path}') was not located ({Error})",
                  SubjectOf(content), record.root.View(), record.path.View(),
                  ErrorCodeName(resolved.Error()));
    }

    out.exists = false;
    return out.path.TryAssign(record.path.View());
}

Result<void> SkeletalContentImport::SourceFile(SkeletalMeshContent content,
                                               String& out) const noexcept {
    FoundFile found(allocator_);
    if (auto done = FindFile(content, found); !done) {
        return done;
    }

    return out.TryAssign(found.path.View());
}

// ---- 파일 정하기 ----

Result<void> SkeletalContentImport::Import(SkeletalMeshContent content, AssetReimportMode mode,
                                           DoneCallback&& done) noexcept {
    if (auto ready = CheckStart(content); !ready) {
        return ready;
    }

    if (auto made = EnsureDialog(); !made) {
        return made;
    }

    FoundFile found(allocator_);
    if (auto located = FindFile(content, found); !located) {
        return located;
    }

    done_ = Move(done);
    if (mode == AssetReimportMode::Recorded && found.exists) {
        Finish(Run(content, found.path.View(), found.own));
    } else if (!AskFile(content, found.path.View())) {
        Finish(false);
    }

    return Result<void>::Success();
}

Result<void> SkeletalContentImport::ImportFile(SkeletalMeshContent content,
                                               StringView path) noexcept {
    if (auto ready = CheckStart(content); !ready) {
        return ready;
    }

    (void)Run(content, path, true);
    return Result<void>::Success();
}

Result<void> SkeletalContentImport::EnsureDialog() noexcept {
    if (dialog_) {
        return Result<void>::Success();
    }

    // 임포터 표는 쓰지 않는다 — 읽을 수 있는 확장자를 요청마다 준다(10.14절 6).
    auto dialog = SharedPtr<ImportFileDialog>::TryMake(allocator_, allocator_, nullptr, nullptr);
    if (!dialog) {
        return Result<void>::Failure(dialog.Error());
    }

    dialog.Value()->SetOnPicked(ImportFileDialog::PickedCallback::CreateWeak(
        SharedFromThis(), &SkeletalContentImport::OnPicked));
    if (presenter_.IsBound()) {
        dialog.Value()->SetPresenter(Move(presenter_));
    }

    dialog_ = Move(dialog.Value());
    return Result<void>::Success();
}

bool SkeletalContentImport::AskFile(SkeletalMeshContent content, StringView recorded) noexcept {
    asked_ = content;
    auto opened = AskMeshFile(
        allocator_, dialog_, element_.Lock(), *readers_,
        Text(content == SkeletalMeshContent::Geometry ? ChooseGeometryText : ChooseSkinText),
        recorded);
    if (opened) {
        return true;
    }

    Log::Warning(LogEditorMesh, "The file dialog for '{Subject}' could not open ({Error})",
                 SubjectOf(content), ErrorCodeName(opened.Error()));
    ShowFailure(content, ImportFailureReasonText(opened.Error(), AssetDiagnosticCode::None));
    return false;
}

void SkeletalContentImport::OnPicked(const Result<bool>& chosen,
                                     Span<const String> files) noexcept {
    // 묻는 동안 창 내용을 놓았다.
    if (target_.IsSet()) {
        Finish(UsePicked(chosen, files));
    }
}

bool SkeletalContentImport::UsePicked(const Result<bool>& chosen,
                                      Span<const String> files) noexcept {
    // 취소는 아무것도 하지 않는다.
    if (chosen && (!chosen.Value() || files.IsEmpty())) {
        return false;
    }

    // 고르는 동안 읽기 전용이 되었을 수 있다.
    if (!chosen || !CanWrite()) {
        const ErrorCode error = chosen ? ErrorCode::InvalidArgument : chosen.Error();
        Log::Warning(LogEditorMesh, "The file chosen for '{Subject}' was not used ({Error})",
                     SubjectOf(asked_), ErrorCodeName(error));
        ShowFailure(asked_, ImportFailureReasonText(error, AssetDiagnosticCode::None));
        return false;
    }

    return Run(asked_, files[0].View(), true);
}

// ---- 임포트 ----

bool SkeletalContentImport::Run(SkeletalMeshContent content, StringView path,
                                bool record) noexcept {
    running_ = true;
    ROCKS_ON_SCOPE_EXIT {
        running_ = false;
    };

    const TransactionHistory& history = document_->History();
    if (!history.CheckIdle() || !history.CheckCommandEntry()) {
        Log::Warning(LogEditorMesh, "{Subject} was not imported because another edit is open",
                     SubjectOf(content));
        ShowFailure(content, ImportEditOpenReasonText());
        return false;
    }

    if (extensions_ != nullptr && !extensions_->BeforeMeshEdit(SubjectOf(content))) {
        ShowFailure(content, ImportMeshEditsReasonText());
        return false;
    }

    const bool geometry = content == SkeletalMeshContent::Geometry;
    Text reason;
    Result<usize> done = Result<usize>::Success(0);
    {
        ImportProgress progress(ImportProgressKind::Import, 1, 0, progressWarned_);
        auto name = Path::BaseFileName(path);
        progress.EnterItem(name ? name.Value() : path);
        done = geometry ? ImportGeometry(path, record, reason) : ImportSkin(path, record, reason);
    }

    if (!done) {
        ShowFailure(content, reason);
        return false;
    }

    Log::Info(LogEditorMesh, "{Subject} was imported from '{Path}'", SubjectOf(content), path);
    NotifyMeshImport(allocator_, window_,
                     Text(geometry ? GeometrySucceededText : SkinSucceededText), done.Value());
    return true;
}

Result<usize> SkeletalContentImport::ImportGeometry(StringView path, bool record,
                                                    Text& reason) noexcept {
    const auto failed = [path, &reason](ErrorCode error) noexcept {
        reason = MeshImportFailure(GeometrySubject, path, error);
        return Result<usize>::Failure(error);
    };

    MeshFile file(allocator_);
    if (auto read = ReadMeshFile(*assets_, *readers_, MeshFileUse::Geometry, GeometrySubject, path,
                                 file, reason);
        !read) {
        return Result<usize>::Failure(read.Error());
    }

    MeshSource previous(allocator_);
    bool hasPrevious = false;
    Array<String> names(allocator_);
    if (auto got =
            ReadMeshLod(target_, 0, PreviousSourceUse::Required, previous, hasPrevious, names);
        !got) {
        return failed(got.Error());
    }

    if (!hasPrevious || previous.FindAttribute(MeshElement::Vertex,
                                               MeshAttributeName::SkinWeights) == MeshNoAttribute) {
        Log::Error(LogEditorMesh,
                   "{Subject} could not be imported from '{Path}': LOD 0 of the mesh has no skin "
                   "weights to keep",
                   GeometrySubject, path);
        reason = Text(NoSkinToKeepText);
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    auto unmatched = PrepareSkeletalGeometry(previous, file.mesh.source);
    if (!unmatched) {
        return failed(unmatched.Error());
    }

    NamePool& pool = *document_->History().Registry().Names();
    CarriedMorphs morphs(allocator_);
    Array<StringView> previousGroups(allocator_);
    Array<LostClothBinding> lost(allocator_);
    auto done = CarryImportedMorphs(target_, pool, 0, file.mesh.source, morphs);
    if (done) {
        done = ViewNames(names.View(), previousGroups);
    }

    if (done) {
        done = WriteGeometry(file, record, previousGroups.View(), morphs.kept.View(), lost);
    }

    if (!done) {
        return failed(done.Error());
    }

    if (unmatched.Value() != 0) {
        Log::Warning(LogEditorMesh,
                     "{Count} vertices of '{Path}' are too far from the previous geometry and "
                     "follow the root bone",
                     unmatched.Value(), path);
    }

    WarnDroppedMorphs(allocator_, pool, 0, morphs.dropped.View());
    WarnUnboundCloths(allocator_, target_, pool, lost.View());
    return Result<usize>::Success(morphs.dropped.Size() + lost.Size() +
                                  (unmatched.Value() != 0 ? 1 : 0) +
                                  ReportMeshFile(GeometrySubject, path, file, record));
}

Result<void> SkeletalContentImport::WriteGeometry(const MeshFile& file, bool record,
                                                  Span<const StringView> previousGroups,
                                                  Span<const Name> keptMorphs,
                                                  Array<LostClothBinding>& lost) noexcept {
    TransactionHistory& history = document_->History();
    ObjectRegistry& registry = history.Registry();
    NamePool& names = *registry.Names();
    EditorPackageSet& packages = assets_->Packages();
    const AssetId id = document_->AsAssetDocument()->GetAssetId();

    Array<StringView> groups(allocator_);
    if (auto named = ReadGroupSlotNames(file.mesh.source, groups); !named) {
        return named;
    }

    // 메시가 가질 값이므로 객체 저장소에서 만든다.
    Allocator& objects = registry.ObjectAllocator();
    MeshLodImportInput input{.source = MeshSourceData(objects),
                             .groups = groups.View(),
                             .previousGroups = previousGroups,
                             .file = MeshLodImportFile(objects),
                             .keptMorphs = keptMorphs};
    if (auto described = DescribeMeshInput(file, record, input); !described) {
        return described;
    }

    if (auto staged = StageMeshSource(packages, id, file.mesh.source, names, input.source);
        !staged) {
        return staged;
    }

    MeshSourceData refs(allocator_);
    auto done = CopyMeshSourceRefs(input.source, refs);
    if (!done) {
        UnstageMeshSource(packages, id, input.source);
        return done;
    }

    const ObjectHandle mesh = target_.Mesh();
    const MeshLodImportContext context{registry, history.Access(), mesh, names};
    const auto apply = MeshVisitor::CreateLambda([&](const MeshView& view) noexcept {
        auto imported = ImportSkeletalGeometry(*view.skeletalMesh, context, Move(input), lost);
        return imported ? Result<bool>::Success(true) : Result<bool>::Failure(imported.Error());
    });
    bool reverted = false;
    done = EditRecorded(history, packages, GeometryTitle, Span<const ObjectHandle>(&mesh, 1),
                        RecordedWrite::CreateLambda([this, &apply]() noexcept {
                            auto visited = target_.Visit(true, apply);
                            return visited ? Result<void>::Success()
                                           : Result<void>::Failure(visited.Error());
                        }),
                        &reverted);
    // 되돌리지 못했으면 메시가 새 원본을 가리킬 수 있으므로 bulk를 남긴다.
    if (!done && reverted) {
        UnstageMeshSource(packages, id, refs);
    }

    return done;
}

Result<void> SkeletalContentImport::LoadLods(SkeletalSkinPlan& plan) const noexcept {
    // 원본 열기는 Borrow 밖이다(패키지 읽기가 같은 Registry를 쓴다).
    struct Row {
        uint32 lod = 0;
        const MeshSourceData* source = nullptr;
        const MeshSourceData* baked = nullptr;
    };

    Array<Row> rows(allocator_);
    auto found = target_.Visit(
        false, MeshVisitor::CreateLambda([&rows](const MeshView& view) noexcept -> Result<bool> {
            const auto& lods = view.skeletalMesh->sourceLods;
            for (usize index = 0; index < lods.Size(); ++index) {
                const SkeletalMeshSourceLod& lod = lods[index];
                const Row row{.lod = static_cast<uint32>(index),
                              .source = lod.hasSource ? &lod.source : nullptr,
                              .baked = lod.hasBakedSource ? &lod.bakedSource : nullptr};
                if (row.source == nullptr && row.baked == nullptr) {
                    continue;
                }

                if (auto added = rows.TryPushBack(row); !added) {
                    return Result<bool>::Failure(added.Error());
                }
            }

            return Result<bool>::Success(false);
        }));
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    for (const Row& row : rows) {
        SkeletalSkinLod lod(allocator_);
        lod.lod = row.lod;
        lod.hasSource = row.source != nullptr;
        lod.hasBakedSource = row.baked != nullptr;
        auto loaded = row.source != nullptr ? target_.LoadSource(*row.source, lod.source)
                                            : Result<void>::Success();
        if (loaded && row.baked != nullptr) {
            loaded = target_.LoadSource(*row.baked, lod.bakedSource);
        }

        // 읽지 못하는 LOD를 두면 그 본 번호가 새 본과 어긋난다.
        if (!loaded) {
            Log::Error(LogEditorMesh, "The source of LOD {Lod} could not be read ({Error})",
                       row.lod, ErrorCodeName(loaded.Error()));
            return loaded;
        }

        if (auto added = plan.lods.TryPushBack(Move(lod)); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

Result<usize> SkeletalContentImport::ImportSkin(StringView path, bool record,
                                                Text& reason) noexcept {
    const auto failed = [path, &reason](ErrorCode error) noexcept {
        reason = MeshImportFailure(SkinSubject, path, error);
        return Result<usize>::Failure(error);
    };

    MeshFile file(allocator_);
    if (auto read = ReadMeshFile(*assets_, *readers_, MeshFileUse::Skinned, SkinSubject, path, file,
                                 reason);
        !read) {
        return Result<usize>::Failure(read.Error());
    }

    TransactionHistory& history = document_->History();
    ObjectRegistry& registry = history.Registry();
    NamePool& names = *registry.Names();
    SkeletalSkinPlan plan(registry.ObjectAllocator());
    if (auto loaded = LoadLods(plan); !loaded) {
        return failed(loaded.Error());
    }

    if (plan.lods.IsEmpty() || plan.lods[0].lod != 0 || !plan.lods[0].hasSource) {
        Log::Error(LogEditorMesh,
                   "{Subject} could not be imported from '{Path}': LOD 0 of the mesh has no "
                   "geometry to keep",
                   SkinSubject, path);
        reason = Text(NoGeometryToKeepText);
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    ObjectHandle skeleton;
    SkeletalSkinDiagnostic problem;
    const auto planSkin = [&](const MeshView& view) noexcept -> Result<bool> {
        const auto planWith = [&](const Skeleton* value) noexcept {
            auto made = PlanSkeletalSkin(*view.skeletalMesh, value, file.mesh.bones.View(),
                                         file.mesh.source, names, plan, &problem);
            return made ? Result<bool>::Success(false) : Result<bool>::Failure(made.Error());
        };
        skeleton = view.skeletalMesh->skeleton.Handle();
        if (skeleton.IsNull()) {
            return planWith(nullptr);
        }

        auto borrowed = registry.Resolve<Skeleton>(history.Access(), skeleton);
        if (!borrowed) {
            return Result<bool>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        return value ? planWith(value.Value()) : Result<bool>::Failure(value.Error());
    };
    auto planned =
        target_.Visit(false, MeshVisitor::CreateLambda([&planSkin](const MeshView& view) noexcept {
                          return planSkin(view);
                      }));
    if (!planned) {
        if (problem.issue == SkeletalSkinIssue::None) {
            return failed(planned.Error());
        }

        LogSkinProblem(path, problem);
        reason = SkinReason(problem);
        return Result<usize>::Failure(planned.Error());
    }

    const uint32 unmatched = plan.unmatched;
    if (auto written = WriteSkin(file, record, skeleton, plan); !written) {
        return failed(written.Error());
    }

    if (unmatched != 0) {
        Log::Warning(LogEditorMesh,
                     "{Count} vertices of the mesh are too far from the geometry of '{Path}' and "
                     "follow the root bone",
                     unmatched, path);
    }

    return Result<usize>::Success((unmatched != 0 ? 1 : 0) +
                                  ReportMeshFile(SkinSubject, path, file, record));
}

Result<void> SkeletalContentImport::WriteSkin(const MeshFile& file, bool record,
                                              ObjectHandle skeleton,
                                              SkeletalSkinPlan& plan) noexcept {
    TransactionHistory& history = document_->History();
    ObjectRegistry& registry = history.Registry();
    NamePool& names = *registry.Names();
    EditorPackageSet& packages = assets_->Packages();
    const AssetId id = document_->AsAssetDocument()->GetAssetId();

    Allocator& objects = registry.ObjectAllocator();
    MeshLodImportFile source(objects);
    if (record) {
        if (auto root = source.root.TryAssign(file.file.location.root.View()); !root) {
            return root;
        }

        if (auto path = source.path.TryAssign(file.file.location.relative.View()); !path) {
            return path;
        }
    }

    StagedSkeletalSkin staged(objects);
    if (auto put = StageSkeletalSkin(packages, id, plan, names, staged); !put) {
        return put;
    }

    // 더할 본이 있을 때만 스켈레톤도 고친다.
    const bool grows = plan.addedBones != 0;
    const ObjectHandle targets[] = {target_.Mesh(), skeleton};
    const auto apply = [&](Skeleton* value) noexcept {
        auto visited =
            target_.Visit(true, MeshVisitor::CreateLambda([&](const MeshView& view) noexcept {
                              auto applied = ApplySkeletalSkin(*view.skeletalMesh, value, names,
                                                               Move(plan), staged, Move(source));
                              return applied ? Result<bool>::Success(true)
                                             : Result<bool>::Failure(applied.Error());
                          }));
        return visited ? Result<void>::Success() : Result<void>::Failure(visited.Error());
    };
    bool reverted = false;
    auto done =
        EditRecorded(history, packages, SkinTitle, Span<const ObjectHandle>(targets, grows ? 2 : 1),
                     RecordedWrite::CreateLambda([&]() noexcept -> Result<void> {
                         if (!grows) {
                             return apply(nullptr);
                         }

                         auto borrowed =
                             registry.ResolveForWrite<Skeleton>(history.Access(), skeleton);
                         if (!borrowed) {
                             return Result<void>::Failure(borrowed.Error());
                         }

                         auto value = borrowed.Value().Get();
                         return value ? apply(value.Value()) : Result<void>::Failure(value.Error());
                     }),
                     &reverted);
    // 되돌리지 못했으면 메시가 새 원본을 가리킬 수 있으므로 bulk를 남긴다.
    if (!done && reverted) {
        UnstageSkeletalSkin(packages, id, staged);
    }

    return done;
}

// ---- 알림 ----

void SkeletalContentImport::LogSkinProblem(StringView path,
                                           const SkeletalSkinDiagnostic& problem) const noexcept {
    NamePool& names = *document_->History().Registry().Names();
    String bone(allocator_);
    String owner(allocator_);
    Log::Error(LogEditorMesh,
               "{Subject} could not be imported from '{Path}': {Issue} (bone '{Bone}', used by "
               "'{Owner}', LOD {Lod})",
               SkinSubject, path, SkinIssueForLog(problem.issue),
               MeshNameForLog(names, problem.bone, bone),
               MeshNameForLog(names, problem.owner, owner), problem.lod);
}

Text SkeletalContentImport::SkinReason(const SkeletalSkinDiagnostic& problem) const noexcept {
    NamePool& names = *document_->History().Registry().Names();
    const Text bone = MeshNameText(names, problem.bone);
    const Text owner = MeshNameText(names, problem.owner);
    switch (problem.issue) {
    case SkeletalSkinIssue::None:
    case SkeletalSkinIssue::NoBones:
        break;
    case SkeletalSkinIssue::NoWeights:
        return Text(NoWeightsText);
    case SkeletalSkinIssue::NoTriangles:
        return Text(NoTrianglesText);
    case SkeletalSkinIssue::InvalidBones:
        return problem.bone.IsNone() ? Text(InvalidHierarchyText)
                                     : InvalidBonesText.Format({{"Bone", bone}});
    case SkeletalSkinIssue::LodBone:
        return LodBoneText.Format({{"Bone", bone}, {"Lod", problem.lod}});
    case SkeletalSkinIssue::SocketBone:
        return SkinSocketBoneText.Format({{"Bone", bone}, {"Owner", owner}});
    case SkeletalSkinIssue::ClothBone:
        return ClothBoneText.Format({{"Bone", bone}, {"Owner", owner}});
    case SkeletalSkinIssue::SkeletonMismatch:
        return problem.bone.IsNone() ? Text(HierarchyMismatchText)
                                     : SkeletonMismatchText.Format({{"Bone", bone}});
    case SkeletalSkinIssue::VirtualBoneName:
        return VirtualBoneNameText.Format({{"Bone", bone}});
    }

    return Text(FileNoBonesText);
}

void SkeletalContentImport::Finish(bool imported) noexcept {
    DoneCallback done = Move(done_);
    (void)done.ExecuteIfBound(imported);
}

void SkeletalContentImport::ShowFailure(SkeletalMeshContent content, const Text& reason) noexcept {
    if (window_ != nullptr) {
        window_->ShowError(
            Text(ContentFailedTitleText),
            (content == SkeletalMeshContent::Geometry ? GeometryFailedText : SkinFailedText)
                .Format({{"Reason", reason}}));
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
