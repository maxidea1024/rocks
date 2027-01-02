#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MorphTargetImport.h"
#include "../Extensions/MeshEditorExtensions.h"

#include "../EditorMeshLog.h"
#include "../MeshFileImport.h"
#include "MorphTargetState.h"

#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Import/ImportProgress.h>
#include <EditorFramework/Import/ImportReport.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <MeshTools/Import/MeshFileReaderRegistry.h>
#include <MeshTools/Import/MeshLodImport.h>
#include <MeshTools/Import/MorphShapeImport.h>
#include <MeshTools/Import/MorphTargetImport.h>
#include <MeshTools/MorphTargetEditing.h>

#include <AssetDatabase/AssetService.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/Unicode.h>
#include <Localization/Loc.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>
#include <MeshSource/MeshSource.h>
#include <Object/ObjectRegistry.h>
#include <UiCore/Element.h>

namespace rocks::editor {

namespace morph_target_import_file {

namespace {

constexpr TextLiteral ChooseFileText =
    Loc("MorphTargets.Import.ChooseFile", "Choose a file to import a morph target for LOD{Lod}");
constexpr TextLiteral SucceededText =
    Loc("MorphTargets.Import.Succeeded", "Morph target imported successfully!");
constexpr TextLiteral FailedTitleText =
    Loc("MorphTargets.Import.FailedTitle", "Import Morph Target");
constexpr TextLiteral FailedText =
    Loc("MorphTargets.Import.Failed",
        "Failed to import the morph target ''{Name}'' for LOD{Lod}: {Reason}.");
constexpr TextLiteral UnnamedFailedText = Loc(
    "MorphTargets.Import.UnnamedFailed", "Failed to import a morph target for LOD{Lod}: {Reason}.");
constexpr TextLiteral NextLineText = Loc("MorphTargets.Import.NextLine", "{Lines}\n{Line}");
constexpr TextLiteral TopologyText =
    Loc("MorphTargets.Import.Topology", "the file must have the same topology as LOD {Lod}");
constexpr TextLiteral NoSourceText =
    Loc("MorphTargets.Import.NoSource", "LOD {Lod} of the mesh has no source geometry");
constexpr TextLiteral FileNameText =
    Loc("MorphTargets.Import.FileName", "the file name cannot be used as a morph target name");

constexpr StringView Subject = "The morph target";
constexpr StringView ImportTitle = "Import Morph Target";

// 까닭들을 줄마다 이어 하나로 만든다. 반씩 이어서 글의 깊이가 푸는 상한을 넘지 않게 한다.
Text JoinLines(Span<const Text> lines) noexcept {
    if (lines.Size() <= 1) {
        return lines.IsEmpty() ? Text() : lines[0].Clone();
    }

    const usize half = lines.Size() / 2;
    return NextLineText.Format(
        {{"Lines", JoinLines(Span<const Text>(lines.Data(), half))},
         {"Line", JoinLines(Span<const Text>(lines.Data() + half, lines.Size() - half))}});
}

} // namespace

} // namespace morph_target_import_file

using namespace morph_target_import_file;

MorphTargetImport::MorphTargetImport(Allocator& allocator) noexcept
    : allocator_(allocator), batch_(allocator) {
}

MorphTargetImport::~MorphTargetImport() noexcept {
    Release();
}

Result<void> MorphTargetImport::Start(StartArgs&& args) noexcept {
    if (args.document == nullptr || args.commands == nullptr || args.mesh.IsNull() || !args.state) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (target_.IsSet()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    document_ = args.document;
    state_ = Move(args.state);
    assets_ = args.assets;
    readers_ = args.readers;
    window_ = args.window;
    extensions_ = args.extensions;
    target_.Set(MeshEditorKind::Skeletal, *args.document, *args.commands, args.mesh);
    return Result<void>::Success();
}

void MorphTargetImport::SetElement(const SharedPtr<ui::Element>& element) noexcept {
    element_ = WeakPtr<ui::Element>(element);
}

void MorphTargetImport::SetPresenter(ImportFileDialog::Presenter&& presenter) noexcept {
    // 대화상자는 처음 물을 때 만든다. 이미 있으면 그것에 바로 건다.
    if (dialog_) {
        dialog_->SetPresenter(Move(presenter));
        return;
    }

    presenter_ = Move(presenter);
}

void MorphTargetImport::SetOnImported(ImportedCallback&& imported) noexcept {
    imported_ = Move(imported);
}

void MorphTargetImport::Release() noexcept {
    // 떠 있는 물음은 그 task가 대화상자를 쥔 채 끝낸다. 결과는 문서가 없으므로 버린다.
    target_.Reset();
    extensions_ = nullptr;
    document_ = nullptr;
    state_.Reset();
    assets_ = nullptr;
    readers_ = nullptr;
    window_ = nullptr;
    imported_.Unbind();
    dialog_.Reset();
    batch_ = Batch(allocator_);
}

// ---- 상태 ----

bool MorphTargetImport::IsBusy() const noexcept {
    return batch_.active || (dialog_ && dialog_->IsPending());
}

bool MorphTargetImport::CanWrite() const noexcept {
    return target_.CanEdit() && assets_ != nullptr && assets_->CanImport() && readers_ != nullptr &&
           !readers_->Readers().IsEmpty();
}

bool MorphTargetImport::CanImport() const noexcept {
    return !IsBusy() && CanWrite();
}

// ---- 차례 ----

Result<void> MorphTargetImport::Import(Span<const Name> targets, uint32 lod,
                                       AssetReimportMode mode) noexcept {
    if (!target_.IsSet()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (IsBusy()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!CanWrite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Batch batch(allocator_);
    if (auto copied = batch.targets.TryAppend(targets); !copied) {
        return copied;
    }

    if (auto made = EnsureDialog(); !made) {
        return made;
    }

    batch.lod = lod;
    batch.mode = mode;
    batch.active = true;
    batch_ = Move(batch);
    Continue();
    return Result<void>::Success();
}

Result<void> MorphTargetImport::EnsureDialog() noexcept {
    if (dialog_) {
        return Result<void>::Success();
    }

    // 임포터 표는 쓰지 않는다. 읽을 수 있는 확장자를 요청마다 준다(10.14절 6).
    auto dialog = SharedPtr<ImportFileDialog>::TryMake(allocator_, allocator_, nullptr, nullptr);
    if (!dialog) {
        return Result<void>::Failure(dialog.Error());
    }

    dialog.Value()->SetOnPicked(ImportFileDialog::PickedCallback::CreateWeak(
        SharedFromThis(), &MorphTargetImport::OnPicked));
    if (presenter_.IsBound()) {
        dialog.Value()->SetPresenter(Move(presenter_));
    }

    dialog_ = Move(dialog.Value());
    return Result<void>::Success();
}

Result<void> MorphTargetImport::FindRecorded(Name target, String& out,
                                             bool& exists) const noexcept {
    exists = false;
    MeshLodImportFile record(allocator_);
    auto read = target_.Visit(
        false, MeshVisitor::CreateLambda([&](const MeshView& view) noexcept -> Result<bool> {
            const auto& lods = view.skeletalMesh->sourceLods;
            const SkeletalMeshMorphFile* const from = batch_.lod < lods.Size() && !target.IsNone()
                                                          ? FindMorphFile(lods[batch_.lod], target)
                                                          : nullptr;
            if (from == nullptr) {
                return Result<bool>::Success(false);
            }

            return record.root.TryAssign(from->file.root.View()) &&
                           record.path.TryAssign(from->file.path.View())
                       ? Result<bool>::Success(false)
                       : Result<bool>::Failure(ErrorCode::OutOfMemory);
        }));
    if (!read || record.path.IsEmpty()) {
        return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
    }

    auto resolved =
        assets_->Service().ResolveImportFile(record.root.View(), record.path.View(), out, &exists);
    if (resolved || resolved.Error() == ErrorCode::OutOfMemory) {
        return resolved;
    }

    // 다른 기기의 루트일 수 있다. 기록은 그대로 두고 새 파일을 묻게 한다.
    Log::Info(LogEditorMesh,
              "The file of the morph target ('{Root}', '{Path}') was not located "
              "({Error})",
              record.root.View(), record.path.View(), ErrorCodeName(resolved.Error()));
    exists = false;
    return out.TryAssign(record.path.View());
}

void MorphTargetImport::Continue() noexcept {
    while (batch_.active && batch_.next < batch_.Count()) {
        const Name target = batch_.TargetAt(batch_.next++);
        // 파일을 묻는 동안(취소했어도) 쓸 수 없게 되었을 수 있다.
        if (!CanWrite()) {
            Log::Warning(LogEditorMesh, "The remaining morph targets can no longer be imported");
            const Text reason =
                ImportFailureReasonText(ErrorCode::InvalidArgument, AssetDiagnosticCode::None);
            AddFailure(target, reason);
            while (batch_.next < batch_.Count()) {
                AddFailure(batch_.TargetAt(batch_.next++), reason);
            }

            break;
        }

        String recorded(allocator_);
        bool exists = false;
        if (auto found = FindRecorded(target, recorded, exists); !found) {
            Log::Error(LogEditorMesh, "The file of a morph target could not be read ({Error})",
                       ErrorCodeName(found.Error()));
            AddFailure(target, ImportFailureReasonText(found.Error(), AssetDiagnosticCode::None));
        } else if (batch_.mode == AssetReimportMode::Recorded && exists) {
            Run(target, recorded.View());
        } else if (Ask(target, recorded.View())) {
            // 답이 오면 OnPicked가 이어 간다.
            return;
        }
    }

    Finish();
}

void MorphTargetImport::Finish() noexcept {
    // 알림이 창을 닫아 이 객체를 놓을 수 있다. 그때 window_는 null이다.
    const SharedPtr<MorphTargetImport> self = SharedFromThis();
    const Batch done = Move(batch_);
    batch_ = Batch(allocator_);
    if (done.imported != 0) {
        NotifyMeshImport(allocator_, window_, Text(SucceededText), done.warnings);
    }

    if (!done.failures.IsEmpty() && window_ != nullptr) {
        window_->ShowError(Text(FailedTitleText), JoinLines(done.failures.View()));
    }
}

// ---- 파일 정하기 ----

bool MorphTargetImport::Ask(Name target, StringView recorded) noexcept {
    asked_ = target;
    auto opened =
        AskMeshFile(allocator_, dialog_, element_.Lock(), *readers_,
                    ChooseFileText.Format({{"Lod", static_cast<int64>(batch_.lod)}}), recorded);
    if (opened) {
        return true;
    }

    Log::Warning(LogEditorMesh, "The file dialog for a morph target could not open ({Error})",
                 ErrorCodeName(opened.Error()));
    AddFailure(target, ImportFailureReasonText(opened.Error(), AssetDiagnosticCode::None));
    return false;
}

void MorphTargetImport::OnPicked(const Result<bool>& chosen, Span<const String> files) noexcept {
    // 묻는 동안 창 내용을 놓았다.
    if (!batch_.active) {
        return;
    }

    if (!chosen || (chosen.Value() && !files.IsEmpty() && !CanWrite())) {
        const ErrorCode error = chosen ? ErrorCode::InvalidArgument : chosen.Error();
        Log::Warning(LogEditorMesh, "The file chosen for a morph target was not used ({Error})",
                     ErrorCodeName(error));
        AddFailure(asked_, ImportFailureReasonText(error, AssetDiagnosticCode::None));
    } else if (chosen.Value() && !files.IsEmpty()) {
        Run(asked_, files[0].View());
    }

    Continue();
}

// ---- 임포트 ----

void MorphTargetImport::Run(Name target, StringView path) noexcept {
    const TransactionHistory& history = document_->History();
    if (!history.CheckIdle() || !history.CheckCommandEntry()) {
        Log::Warning(LogEditorMesh, "A morph target was not imported because another edit is open");
        AddFailure(target, ImportEditOpenReasonText());
        return;
    }

    if (extensions_ != nullptr && !extensions_->BeforeMeshEdit(ImportTitle)) {
        AddFailure(target, ImportMeshEditsReasonText());
        return;
    }

    String name(allocator_);
    Text reason;
    const auto named =
        target.IsNone() ? NameFromFile(path, name, reason) : state_->AppendName(target, name);
    if (!named) {
        if (reason.IsEmpty()) {
            reason = MeshImportFailure(Subject, path, named.Error());
        }

        AddFailure(target, reason);
        return;
    }

    auto done = Result<usize>::Success(0);
    {
        ImportProgress progress(ImportProgressKind::Import, 1, 0, progressWarned_);
        progress.EnterItem(name.View());
        done = Perform(name.View(), path, reason);
    }

    if (!done) {
        AddFailure(name.View(), reason);
        return;
    }

    Log::Info(LogEditorMesh, "The morph target '{Morph}' of LOD {Lod} was imported from '{Path}'",
              name.View(), batch_.lod, path);
    ++batch_.imported;
    batch_.warnings += done.Value();
    if (target.IsNone()) {
        const auto added = document_->History().Registry().Names()->TryIntern(name.View());
        if (added) {
            (void)imported_.ExecuteIfBound(added.Value());
        }
    }
}

Result<void> MorphTargetImport::NameFromFile(StringView path, String& out,
                                             Text& reason) const noexcept {
    const auto base = Path::BaseFileName(path);
    if (!base) {
        return Result<void>::Failure(base.Error());
    }

    // 맥에서 만든 파일의 이름은 분해된 글자일 수 있다. Name 필드는 NFC만 저장한다.
    StringBuilder<> normalized(allocator_);
    auto copied = TryNormalize(NormalizationForm::NFC, base.Value().TrimAscii(), normalized);
    if (copied) {
        copied = out.TryAssign(normalized.View());
    }

    if (!copied && copied.Error() == ErrorCode::OutOfMemory) {
        return copied;
    }

    NamePool& names = *document_->History().Registry().Names();
    auto valid = target_.Visit(
        false, MeshVisitor::CreateLambda([&out](const MeshView& view) noexcept -> Result<bool> {
            const auto checked = ValidateMorphTargetName(*view.skeletalMesh, out.View());
            return checked ? Result<bool>::Success(false) : Result<bool>::Failure(checked.Error());
        }));
    if (!valid) {
        if (valid.Error() == ErrorCode::InvalidArgument) {
            Log::Error(LogEditorMesh,
                       "The morph target was not imported: the file name of '{Path}' cannot be "
                       "used as a morph target name",
                       path);
            reason = Text(FileNameText);
        }

        return Result<void>::Failure(valid.Error());
    }

    const auto name = names.TryIntern(out.View());
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    // 다른 LOD의 표기와 어긋나지 않게 있던 morph의 표기를 쓴다.
    if (const MorphTargetInfo* const known = state_->Find(name.Value()); known != nullptr) {
        out.Clear();
        return state_->AppendName(known->entry.name, out);
    }

    return Result<void>::Success();
}

Result<usize> MorphTargetImport::Perform(StringView name, StringView path, Text& reason) noexcept {
    const auto failed = [path, &reason](ErrorCode error) noexcept {
        reason = MeshImportFailure(Subject, path, error);
        return Result<usize>::Failure(error);
    };

    MeshFile file(allocator_);
    if (auto read =
            ReadMeshFile(*assets_, *readers_, MeshFileUse::Geometry, Subject, path, file, reason);
        !read) {
        return Result<usize>::Failure(read.Error());
    }

    const uint32 lod = batch_.lod;
    const auto lodArgument = static_cast<int64>(lod);
    MorphTargetBase base;
    if (auto found = target_.Visit(
            false, MeshVisitor::CreateLambda([lod, &base](const MeshView& view) noexcept {
                base = FindMorphTargetBase(*view.skeletalMesh, lod);
                return Result<bool>::Success(false);
            }));
        !found) {
        return failed(found.Error());
    }

    if (base.source == nullptr) {
        (void)failed(ErrorCode::NotFound);
        reason = NoSourceText.Format({{"Lod", lodArgument}});
        return Result<usize>::Failure(ErrorCode::NotFound);
    }

    // 원본 열기는 Borrow 밖이다(패키지 읽기가 같은 Registry를 쓴다).
    MeshSource source(allocator_);
    if (auto loaded = target_.LoadSource(*base.source, source); !loaded) {
        return failed(loaded.Error());
    }

    MorphShapeIssue issue = MorphShapeIssue::None;
    const MorphShapeNormals normals = !base.normals                ? MorphShapeNormals::Ignore
                                      : file.mesh.generatedNormals ? MorphShapeNormals::Generated
                                                                   : MorphShapeNormals::Authored;
    if (auto written = WriteMorphShape(file.mesh.source, name, normals, source, &issue); !written) {
        if (issue == MorphShapeIssue::None) {
            return failed(written.Error());
        }

        Log::Error(LogEditorMesh,
                   "The morph target '{Morph}' was not imported from '{Path}': {Problem} differs "
                   "from LOD {Lod} ({Vertices} vertices in the file, {Expected} in the LOD)",
                   name, path,
                   issue == MorphShapeIssue::VertexCount ? StringView("the vertex count")
                                                         : StringView("the polygon layout"),
                   lod, file.mesh.source.Count(MeshElement::Vertex),
                   source.Count(MeshElement::Vertex));
        reason = TopologyText.Format({{"Lod", lodArgument}});
        return Result<usize>::Failure(written.Error());
    }

    const auto target = document_->History().Registry().Names()->TryIntern(name);
    if (!target) {
        return failed(target.Error());
    }

    const uint32 moved = CountMorphVertices(source, name);
    if (auto written = Write(file, source, target.Value()); !written) {
        return failed(written.Error());
    }

    if (moved == 0) {
        Log::Warning(LogEditorMesh,
                     "The morph target '{Morph}' moves no vertex: '{Path}' has the same shape as "
                     "LOD {Lod}",
                     name, path, lod);
    }

    // 형상만 쓰므로 파일에서 빠진 속성은 알리지 않는다.
    file.mesh.discardedAttributes = false;
    return Result<usize>::Success((moved == 0 ? 1 : 0) + ReportMeshFile(Subject, path, file, true));
}

Result<void> MorphTargetImport::Write(const MeshFile& file, const MeshSource& source,
                                      Name target) noexcept {
    TransactionHistory& history = document_->History();
    ObjectRegistry& registry = history.Registry();
    EditorPackageSet& packages = assets_->Packages();
    const AssetId id = document_->AsAssetDocument()->GetAssetId();

    // 메시가 가질 값이므로 객체 저장소에서 만든다.
    Allocator& objects = registry.ObjectAllocator();
    MeshLodImportFile record(objects);
    auto done = record.root.TryAssign(file.file.location.root.View());
    if (done) {
        done = record.path.TryAssign(file.file.location.relative.View());
    }

    MeshSourceData staged(objects);
    if (done) {
        done = StageMeshSource(packages, id, source, *registry.Names(), staged);
    }

    if (!done) {
        return done;
    }

    MeshSourceData refs(allocator_);
    done = CopyMeshSourceRefs(staged, refs);
    if (!done) {
        UnstageMeshSource(packages, id, staged);
        return done;
    }

    const uint32 lod = batch_.lod;
    const auto apply = MeshVisitor::CreateLambda([&, lod](const MeshView& view) noexcept {
        auto imported =
            ImportMorphTarget(*view.skeletalMesh, lod, target, Move(staged), Move(record));
        return imported ? Result<bool>::Success(true) : Result<bool>::Failure(imported.Error());
    });
    const ObjectHandle mesh = target_.Mesh();
    bool reverted = false;
    done = EditRecorded(history, packages, ImportTitle, Span<const ObjectHandle>(&mesh, 1),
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

// ---- 알림 ----

void MorphTargetImport::AddFailure(StringView name, const Text& reason) noexcept {
    const auto lod = static_cast<int64>(batch_.lod);
    Text line = name.IsEmpty()
                    ? UnnamedFailedText.Format({{"Lod", lod}, {"Reason", reason}})
                    : FailedText.Format(
                          {{"Name", Text::FromValue(name)}, {"Lod", lod}, {"Reason", reason}});
    if (!batch_.failures.TryPushBack(Move(line))) {
        Log::Warning(LogEditorMesh, "A failed morph target import could not be listed");
    }
}

void MorphTargetImport::AddFailure(Name target, const Text& reason) noexcept {
    String name(allocator_);
    if (!target.IsNone() && !state_->AppendName(target, name)) {
        name.Clear();
    }

    AddFailure(name.View(), reason);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
