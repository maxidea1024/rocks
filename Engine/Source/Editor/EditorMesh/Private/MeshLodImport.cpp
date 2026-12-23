#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshLodImport.h"

#include "EditorMeshLog.h"

#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Import/ImportProgress.h>
#include <EditorFramework/Import/ImportReport.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <MeshTools/Import/InterchangeMesh.h>
#include <MeshTools/Import/MeshFileReaderRegistry.h>
#include <MeshTools/Import/MeshLodImport.h>
#include <MeshTools/Import/SkeletalMeshLodImport.h>
#include <MeshTools/MeshSectionEditing.h>

#include <AssetDatabase/AssetImportFile.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/AssetSourceRoots.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/ScopeExit.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshSourceLod.h>
#include <MeshSource/MeshSource.h>
#include <Object/ObjectRegistry.h>
#include <UiCore/Element.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace {

// 파일 물음의 글이다(UE FbxMeshUtils.cpp ImportMeshLODDialog, StaticMeshEditorTools.cpp 4107행).
constexpr TextLiteral ChooseFileTitleText =
    Loc("MeshEditor.LodImport.ChooseFile", "Choose a file to import a custom LOD for LOD{Lod}");
constexpr TextLiteral RecordFileTitleText =
    Loc("MeshEditor.LodImport.RecordFile", "Source import file picker...");
constexpr TextLiteral FileFilterText = Loc("MeshEditor.LodImport.FileFilter", "All model files");
// 결과 글이다(성공은 UE FbxMeshUtils.cpp LODImportSuccessful — UE 실패 까닭은 로그에만 있다).
constexpr TextLiteral SucceededText =
    Loc("MeshEditor.LodImport.Succeeded", "Mesh for LOD {Lod} imported successfully!");
constexpr TextLiteral ManySucceededText =
    Loc("MeshEditor.LodImport.ManySucceeded", "Meshes for {Count} LODs imported successfully!");
constexpr TextLiteral FailedTitleText = Loc("MeshEditor.LodImport.FailedTitle", "LOD Import");
constexpr TextLiteral ManyFailedText =
    Loc("MeshEditor.LodImport.ManyFailed", "Failed to reimport the custom LODs: {Reason}.");
constexpr TextLiteral RecordFailedText = Loc(
    "MeshEditor.LodImport.RecordFailed", "Failed to set the source file of LOD{Lod}: {Reason}.");
constexpr TextLiteral FailedText =
    Loc("MeshEditor.LodImport.Failed", "Failed to import LOD{Lod}: {Reason}.");
constexpr TextLiteral LodsChangedText =
    Loc("MeshEditor.LodImport.LodsChanged", "the LODs of the mesh changed while choosing the file");
constexpr TextLiteral NoMeshText = Loc("MeshEditor.LodImport.NoMesh", "the file has no triangles");
constexpr TextLiteral NoBonesText = Loc("MeshEditor.LodImport.NoBones", "the file has no bones");
constexpr TextLiteral RootBoneText =
    Loc("MeshEditor.LodImport.RootBone",
        "the root bone is ''{Bone}'' in the file but ''{Expected}'' in the mesh");
constexpr TextLiteral MissingBoneText =
    Loc("MeshEditor.LodImport.MissingBone", "the mesh has no bone named ''{Bone}''");
constexpr TextLiteral BoneParentText =
    Loc("MeshEditor.LodImport.BoneParent",
        "the parent of the bone ''{Bone}'' is ''{Found}'' in the file but ''{Expected}'' in the "
        "mesh");
constexpr TextLiteral SocketBoneText =
    Loc("MeshEditor.LodImport.SocketBone",
        "the file has no bone ''{Bone}'', which the socket ''{Socket}'' uses");
// 실패한 LOD마다 한 줄이다.
constexpr TextLiteral NextLineText = Invariant("{Lines}\n{Line}");
constexpr TextLiteral UnnamedText = Loc("MeshEditor.LodImport.NoName", "None");
// 성공 알림이 머무는 시간이다(UE FbxMeshUtils.cpp ExpireDuration 5초).
constexpr float ImportNoticeSeconds = 5.0f;
constexpr StringView SetSourceFileTitle = "Set Source Import Filename";

// 메시의 LOD lod 기록을 빌려 준다(정적·스킨 공용).
MeshLodImportFile& ImportFileOf(const MeshView& view, uint32 lod) noexcept {
    return view.staticMesh != nullptr ? view.staticMesh->sourceLods[lod].importFile
                                      : view.skeletalMesh->sourceLods[lod].importFile;
}

usize LodCountOf(const MeshView& view) noexcept {
    return view.staticMesh != nullptr ? view.staticMesh->sourceLods.Size()
                                      : view.skeletalMesh->sourceLods.Size();
}

const MeshSourceData* SectionDataOf(const MeshView& view, uint32 lod) noexcept {
    return view.staticMesh != nullptr ? SectionSourceOf(*view.staticMesh, lod)
                                      : SectionSourceOf(*view.skeletalMesh, lod);
}

// 원본이 있는 LOD의 원본이다(없으면 null).
const MeshSourceData* SourceDataOf(const MeshView& view, uint32 lod) noexcept {
    if (view.staticMesh != nullptr) {
        const StaticMeshSourceLod& source = view.staticMesh->sourceLods[lod];
        return source.hasSource ? &source.source : nullptr;
    }

    const SkeletalMeshSourceLod& source = view.skeletalMesh->sourceLods[lod];
    return source.hasSource ? &source.source : nullptr;
}

// bulk 참조만 복사한다(쓰기가 원본 값을 옮긴 뒤 실패해도 뗄 수 있게).
Result<void> CopyRefs(const MeshSourceData& from, MeshSourceData& to) noexcept {
    to.topology = from.topology;
    return to.attributes.TryAppend(from.attributes.View());
}

// 처음 보일 폴더로 쓸 수 있는 경로인지다. 상대 경로는 현재 폴더 기준의 엉뚱한 곳을 가리킨다.
bool HasFixedRoot(StringView path) noexcept {
    const auto root = Path::Root(path);
    return root && root.Value() != PathRoot::Relative;
}

bool LacksAttribute(const MeshSource& source, StringView name) noexcept {
    return source.FindAttribute(MeshElement::Corner, name) == MeshNoAttribute;
}

} // namespace

MeshLodImport::MeshLodImport(Allocator& allocator) noexcept : allocator_(allocator) {
}

MeshLodImport::~MeshLodImport() noexcept {
    Release();
}

Result<void> MeshLodImport::Start(const StartArgs& args) noexcept {
    if (args.document == nullptr || args.commands == nullptr || args.mesh.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    kind_ = args.kind;
    document_ = args.document;
    assets_ = args.assets;
    readers_ = args.readers;
    window_ = args.window;
    target_.Set(args.kind, *args.document, *args.commands, args.mesh);
    return Result<void>::Success();
}

void MeshLodImport::SetElement(const SharedPtr<ui::Element>& element) noexcept {
    element_ = WeakPtr<ui::Element>(element);
}

void MeshLodImport::SetPresenter(ImportFileDialog::Presenter&& presenter) noexcept {
    // 대화상자는 처음 물을 때 만든다. 이미 있으면 그것에 바로 건다.
    if (dialog_) {
        dialog_->SetPresenter(Move(presenter));
        return;
    }

    presenter_ = Move(presenter);
}

void MeshLodImport::Release() noexcept {
    // 떠 있는 물음은 그 task가 대화상자를 쥔 채 끝낸다. 결과는 문서가 없으므로 버린다.
    target_.Reset();
    document_ = nullptr;
    assets_ = nullptr;
    readers_ = nullptr;
    window_ = nullptr;
    dialog_.Reset();
    batch_ = Batch{};
}

// ---- 상태 ----

bool MeshLodImport::IsBusy() const noexcept {
    return running_ || batch_.active || (dialog_ && dialog_->IsPending());
}

bool MeshLodImport::CanWrite() const noexcept {
    return target_.CanEdit() && assets_ != nullptr && assets_->CanImport() && readers_ != nullptr &&
           !readers_->Readers().IsEmpty();
}

bool MeshLodImport::CanImport() const noexcept {
    return !IsBusy() && CanWrite();
}

uint32 MeshLodImport::MaxLods() const noexcept {
    return kind_ == MeshEditorKind::Skeletal ? SkeletalMeshMaxLods : StaticMeshMaxLods;
}

Result<uint32> MeshLodImport::LodCount() const noexcept {
    uint32 count = 0;
    auto read =
        target_.Visit(false, MeshVisitor::CreateLambda([&count](const MeshView& view) noexcept {
                          count = static_cast<uint32>(LodCountOf(view));
                          return Result<bool>::Success(false);
                      }));
    return read ? Result<uint32>::Success(count) : Result<uint32>::Failure(read.Error());
}

Result<void> MeshLodImport::CheckStart(uint32 lod, uint32 lodLimit) const noexcept {
    if (!target_.IsSet()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (IsBusy()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    return CanImport() && lod > 0 && lod < lodLimit
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> MeshLodImport::FindRecorded(uint32 lod, String& out, bool* exists) const noexcept {
    out.Clear();
    if (exists != nullptr) {
        *exists = false;
    }

    MeshLodImportFile file(allocator_);
    auto read =
        target_.Visit(false, MeshVisitor::CreateLambda([lod, &file](const MeshView& view) noexcept {
                          if (lod >= LodCountOf(view)) {
                              return Result<bool>::Failure(ErrorCode::InvalidArgument);
                          }

                          const MeshLodImportFile& recorded = ImportFileOf(view, lod);
                          return file.root.TryAssign(recorded.root.View()) &&
                                         file.path.TryAssign(recorded.path.View())
                                     ? Result<bool>::Success(false)
                                     : Result<bool>::Failure(ErrorCode::OutOfMemory);
                      }));
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    if (file.path.IsEmpty() || assets_ == nullptr) {
        return out.TryAssign(file.path.View());
    }

    auto resolved =
        assets_->Service().ResolveImportFile(file.root.View(), file.path.View(), out, exists);
    if (resolved || resolved.Error() == ErrorCode::OutOfMemory) {
        return resolved;
    }

    // 다른 기기의 루트일 수 있다. 기록은 그대로 두고 새 파일을 묻게 한다.
    Log::Info(LogEditorMesh,
              "The source file of LOD {Lod} ('{Root}', '{Path}') could not be located ({Error})",
              lod, file.root.View(), file.path.View(), ErrorCodeName(resolved.Error()));
    return out.TryAssign(file.path.View());
}

Result<void> MeshLodImport::SourceFile(uint32 lod, String& out) const noexcept {
    return FindRecorded(lod, out, nullptr);
}

// ---- 파일 정하기 ----

Result<uint32> MeshLodImport::CheckTarget(uint32 lod) const noexcept {
    if (auto ready = CheckStart(lod, MaxLods()); !ready) {
        return Result<uint32>::Failure(ready.Error());
    }

    auto count = LodCount();
    if (count && lod > count.Value()) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    return count;
}

Result<void> MeshLodImport::ImportFile(uint32 lod, StringView path) noexcept {
    if (auto count = CheckTarget(lod); !count) {
        return Result<void>::Failure(count.Error());
    }

    Run(lod, path);
    return Result<void>::Success();
}

Result<void> MeshLodImport::Import(uint32 lod, MeshLodImportMode mode) noexcept {
    auto count = CheckTarget(lod);
    if (!count) {
        return Result<void>::Failure(count.Error());
    }

    if (auto made = EnsureDialog(); !made) {
        return made;
    }

    String recorded(allocator_);
    bool exists = false;
    if (lod < count.Value()) {
        if (auto found = FindRecorded(lod, recorded, &exists); !found) {
            return found;
        }
    }

    if (mode == MeshLodImportMode::Recorded && exists) {
        Run(lod, recorded.View());
    } else {
        AskFile(Question::Import, lod, count.Value(), recorded.View());
    }

    return Result<void>::Success();
}

Result<void> MeshLodImport::BrowseSourceFile(uint32 lod) noexcept {
    auto count = LodCount();
    if (!count) {
        return Result<void>::Failure(count.Error());
    }

    if (auto ready = CheckStart(lod, count.Value()); !ready) {
        return ready;
    }

    if (auto made = EnsureDialog(); !made) {
        return made;
    }

    String recorded(allocator_);
    if (auto found = SourceFile(lod, recorded); !found) {
        return found;
    }

    AskFile(Question::Record, lod, count.Value(), recorded.View());
    return Result<void>::Success();
}

Result<void> MeshLodImport::EnsureDialog() noexcept {
    if (dialog_) {
        return Result<void>::Success();
    }

    // 임포터 표는 쓰지 않는다 — 읽을 수 있는 확장자를 요청마다 준다(10.14절 6).
    auto dialog = SharedPtr<ImportFileDialog>::TryMake(allocator_, allocator_, nullptr, nullptr);
    if (!dialog) {
        return Result<void>::Failure(dialog.Error());
    }

    dialog.Value()->SetOnPicked(
        ImportFileDialog::PickedCallback::CreateWeak(SharedFromThis(), &MeshLodImport::OnPicked));
    if (presenter_.IsBound()) {
        dialog.Value()->SetPresenter(Move(presenter_));
    }

    dialog_ = Move(dialog.Value());
    return Result<void>::Success();
}

void MeshLodImport::AskFile(Question question, uint32 lod, uint32 lodCount,
                            StringView recorded) noexcept {
    question_ = question;
    askedLod_ = lod;
    askedCount_ = lodCount;

    const SharedPtr<ui::Element> element = element_.Lock();
    Array<StringView> extensions(allocator_);
    Result<void> opened =
        element ? Result<void>::Success() : Result<void>::Failure(ErrorCode::NotReady);
    for (const MeshFileReader& reader : readers_->Readers()) {
        if (opened) {
            opened = extensions.TryAppend(reader.extensions);
        }
    }

    if (opened) {
        const auto folder = Path::Parent(recorded);
        ImportFileDialogRequest request;
        request.title = question == Question::Import ? ChooseFileTitleText.Format({{"Lod", lod}})
                                                     : Text(RecordFileTitleText);
        request.directory = folder && HasFixedRoot(folder.Value()) ? folder.Value() : StringView();
        request.extensions = extensions.View();
        request.filterName = Text(FileFilterText);
        opened = ImportFileDialog::Open(dialog_, *element, Move(request));
    }

    if (!opened) {
        Log::Warning(LogEditorMesh, "The file dialog for LOD {Lod} could not open ({Error})", lod,
                     ErrorCodeName(opened.Error()));
        ShowQuestionFailure(lod,
                            ImportFailureReasonText(opened.Error(), AssetDiagnosticCode::None));
    }
}

void MeshLodImport::OnPicked(const Result<bool>& chosen, Span<const String> files) noexcept {
    // 묻는 동안 창 내용을 놓았다.
    if (!target_.IsSet()) {
        return;
    }

    UsePicked(chosen, files);
    if (batch_.active) {
        ContinueBatch();
    }
}

void MeshLodImport::UsePicked(const Result<bool>& chosen, Span<const String> files) noexcept {
    const uint32 lod = askedLod_;
    if (!chosen) {
        Log::Warning(LogEditorMesh, "The file dialog for LOD {Lod} failed ({Error})", lod,
                     ErrorCodeName(chosen.Error()));
        ShowQuestionFailure(lod,
                            ImportFailureReasonText(chosen.Error(), AssetDiagnosticCode::None));
        return;
    }

    // 취소는 아무것도 하지 않는다.
    if (!chosen.Value() || files.IsEmpty()) {
        return;
    }

    // 고르는 동안 읽기 전용이 되거나 LOD가 늘고 줄었을 수 있다(그 번호가 다른 LOD다).
    auto count = LodCount();
    if (!CanWrite() || !count) {
        const ErrorCode error = count ? ErrorCode::InvalidArgument : count.Error();
        Log::Warning(LogEditorMesh, "LOD {Lod} can no longer be changed ({Error})", lod,
                     ErrorCodeName(error));
        StopBatch();
        ShowQuestionFailure(lod, ImportFailureReasonText(error, AssetDiagnosticCode::None));
        return;
    }

    if (count.Value() != askedCount_) {
        Log::Warning(LogEditorMesh,
                     "The file chosen for LOD {Lod} was not used because the LODs of the mesh "
                     "changed while it was being chosen",
                     lod);
        ShowQuestionFailure(lod, Text(LodsChangedText));
        StopBatch();
        return;
    }

    if (question_ == Question::Record) {
        if (auto written = WriteSourceFile(lod, files[0].View()); !written) {
            ShowQuestionFailure(
                lod, ImportFailureReasonText(written.Error(), AssetDiagnosticCode::None));
        }

        return;
    }

    Run(lod, files[0].View());
}

bool MeshLodImport::SetSourceFile(uint32 lod, StringView path) noexcept {
    return WriteSourceFile(lod, path).IsOk();
}

Result<void> MeshLodImport::WriteSourceFile(uint32 lod, StringView path) noexcept {
    AssetSourceLocation location(allocator_);
    if (!path.IsEmpty()) {
        auto located = assets_ != nullptr ? assets_->Service().LocateImportFile(path, location)
                                          : Result<void>::Failure(ErrorCode::NotReady);
        if (!located) {
            Log::Warning(LogEditorMesh,
                         "'{Path}' cannot be the source file of LOD {Lod} ({Error}); use an "
                         "absolute path",
                         path, lod, ErrorCodeName(located.Error()));
            return located;
        }

        if (location.absolute) {
            Log::Info(LogEditorMesh,
                      "'{Path}' is outside the project source folders; LOD {Lod} keeps the "
                      "absolute path",
                      path, lod);
        }
    }

    const StringView fields[] = {"sourceLods"};
    return target_.Edit(
        fields, SetSourceFileTitle,
        MeshVisitor::CreateLambda([lod, &location](const MeshView& view) noexcept -> Result<bool> {
            if (lod == 0 || lod >= LodCountOf(view)) {
                return Result<bool>::Failure(ErrorCode::InvalidArgument);
            }

            MeshLodImportFile& file = ImportFileOf(view, lod);
            if (file.root.View() == location.root.View() &&
                file.path.View() == location.relative.View()) {
                return Result<bool>::Success(false);
            }

            return file.root.TryAssign(location.root.View()) &&
                           file.path.TryAssign(location.relative.View())
                       ? Result<bool>::Success(true)
                       : Result<bool>::Failure(ErrorCode::OutOfMemory);
        }));
}

// ---- 따로 넣은 LOD 모두 ----

Result<bool> MeshLodImport::IsCustomLod(uint32 lod) const noexcept {
    return target_.Visit(
        false, MeshVisitor::CreateLambda([lod](const MeshView& view) noexcept -> Result<bool> {
            if (lod >= LodCountOf(view)) {
                return Result<bool>::Success(false);
            }

            if (view.staticMesh != nullptr) {
                const StaticMeshSourceLod& source = view.staticMesh->sourceLods[lod];
                return Result<bool>::Success(!source.importedWithBase &&
                                             !IsStaticMeshLodGenerated(source));
            }

            const SkeletalMeshSourceLod& source = view.skeletalMesh->sourceLods[lod];
            return Result<bool>::Success(
                !source.importedWithBase &&
                !IsSkeletalMeshLodGenerated(source, static_cast<int32>(lod)));
        }));
}

Result<void> MeshLodImport::ImportCustomLods() noexcept {
    auto started = StartBatch();
    if (started) {
        ContinueBatch();
        return started;
    }

    // 기본 메시는 이미 바뀐 뒤라, LOD가 옛 것으로 남았음을 창으로 알린다.
    if (started.Error() != ErrorCode::NotReady && window_ != nullptr) {
        window_->ShowError(
            Text(FailedTitleText),
            ManyFailedText.Format(
                {{"Reason", ImportFailureReasonText(started.Error(), AssetDiagnosticCode::None)}}));
    }

    return started;
}

Result<void> MeshLodImport::StartBatch() noexcept {
    if (!target_.IsSet()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (IsBusy()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!CanWrite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto count = LodCount();
    if (!count) {
        return Result<void>::Failure(count.Error());
    }

    if (auto made = EnsureDialog(); !made) {
        return made;
    }

    batch_ = Batch{};
    batch_.active = true;
    batch_.count = count.Value();
    return Result<void>::Success();
}

void MeshLodImport::StopBatch() noexcept {
    batch_.next = batch_.count;
}

void MeshLodImport::CheckBatch() noexcept {
    if (batch_.next >= batch_.count) {
        return;
    }

    auto count = LodCount();
    if (count && count.Value() == batch_.count && CanWrite()) {
        return;
    }

    const uint32 lod = batch_.next;
    if (count && count.Value() != batch_.count) {
        Log::Warning(LogEditorMesh,
                     "The remaining custom LODs from LOD {Lod} were not reimported because the "
                     "LODs of the mesh changed",
                     lod);
        ShowFailure(lod, Text(LodsChangedText));
    } else {
        const ErrorCode error = count ? ErrorCode::InvalidArgument : count.Error();
        Log::Warning(LogEditorMesh,
                     "The remaining custom LODs from LOD {Lod} can no longer be changed ({Error})",
                     lod, ErrorCodeName(error));
        ShowFailure(lod, ImportFailureReasonText(error, AssetDiagnosticCode::None));
    }

    StopBatch();
}

void MeshLodImport::ContinueBatch() noexcept {
    // 파일을 묻는 동안(취소했어도) LOD가 바뀌거나 쓸 수 없게 되었을 수 있다.
    CheckBatch();
    while (batch_.next < batch_.count) {
        const uint32 lod = batch_.next++;
        String recorded(allocator_);
        bool exists = false;
        auto custom = IsCustomLod(lod);
        auto found = custom && custom.Value() ? FindRecorded(lod, recorded, &exists)
                                              : Result<void>::Success();
        if (!custom || !found) {
            const ErrorCode error = custom ? found.Error() : custom.Error();
            Log::Error(LogEditorMesh, "LOD {Lod} could not be reimported ({Error})", lod,
                       ErrorCodeName(error));
            ShowFailure(lod, ImportFailureReasonText(error, AssetDiagnosticCode::None));
            continue;
        }

        if (!custom.Value()) {
            continue;
        }

        if (exists) {
            Run(lod, recorded.View());
            continue;
        }

        // 답이 오면 OnPicked가 이어 간다. 열지 못했으면 까닭을 모아 두고 다음으로 간다.
        AskFile(Question::Import, lod, batch_.count, recorded.View());
        if (dialog_->IsPending()) {
            return;
        }
    }

    FinishBatch();
}

void MeshLodImport::FinishBatch() noexcept {
    const Batch done = Move(batch_);
    batch_ = Batch{};
    if (done.imported == 1) {
        PostSuccess(SucceededText.Format({{"Lod", done.lastImported}}), done.warnings);
    } else if (done.imported > 1) {
        PostSuccess(ManySucceededText.Format({{"Count", done.imported}}), done.warnings);
    }

    if (!done.failures.IsEmpty() && window_ != nullptr) {
        window_->ShowError(Text(FailedTitleText), done.failures);
    }
}

// ---- 임포트 ----

void MeshLodImport::Run(uint32 lod, StringView path) noexcept {
    running_ = true;
    ROCKS_ON_SCOPE_EXIT {
        running_ = false;
    };

    // 열린 Transaction 안에서 쓰면 바깥 기록에 섞이고, 실패했을 때 바깥 편집까지 취소한다.
    const TransactionHistory& history = document_->History();
    if (!history.CheckIdle() || !history.CheckCommandEntry()) {
        Log::Warning(LogEditorMesh, "LOD {Lod} was not imported because another edit is open", lod);
        ShowFailure(lod, ImportEditOpenReasonText());
        return;
    }

    Outcome outcome;
    {
        ImportProgress progress(ImportProgressKind::Import, 1, 0, progressWarned_);
        auto name = Path::BaseFileName(path);
        progress.EnterItem(name ? name.Value() : path);
        outcome = Perform(lod, path);
        progress.FinishItem();
    }

    if (!outcome.reason.IsEmpty()) {
        ShowFailure(lod, outcome.reason);
        return;
    }

    Log::Info(LogEditorMesh, "LOD {Lod} was imported from '{Path}'", lod, path);
    NotifySuccess(lod, outcome.warnings);
}

MeshLodImport::Outcome MeshLodImport::Perform(uint32 lod, StringView path) noexcept {
    const auto failed = [lod, path](ErrorCode error,
                                    AssetDiagnosticCode code = AssetDiagnosticCode::None) noexcept {
        Log::Error(LogEditorMesh,
                   "LOD {Lod} could not be imported from '{Path}' ({Error}, {Diagnostic})", lod,
                   path, ErrorCodeName(error), StringView(AssetDiagnosticName(code)));
        Outcome outcome;
        outcome.reason = ImportFailureReasonText(error, code);
        return outcome;
    };

    const MeshFileReader* reader = readers_->Find(path);
    if (reader == nullptr) {
        return failed(ErrorCode::Unsupported, AssetDiagnosticCode::UnsupportedSourceFormat);
    }

    AssetImportFile file(allocator_);
    AssetDiagnostic diagnostic;
    if (auto got = assets_->Service().ReadImportFile(path, file, &diagnostic); !got) {
        return failed(got.Error(), diagnostic.code);
    }

    mesh_import::InterchangeMesh read(allocator_);
    read.skinned = kind_ == MeshEditorKind::Skeletal;
    if (auto parsed = reader->read(file.sources.View(), read); !parsed) {
        return failed(parsed.Error(), parsed.Error() == ErrorCode::Unsupported
                                          ? AssetDiagnosticCode::UnsupportedSourceFormat
                                          : AssetDiagnosticCode::InvalidSource);
    }

    if (read.source.Count(MeshElement::Triangle) == 0) {
        Log::Error(LogEditorMesh, "LOD {Lod} could not be imported: '{Path}' has no triangles", lod,
                   path);
        Outcome outcome;
        outcome.reason = Text(NoMeshText);
        return outcome;
    }

    MeshSource previous(allocator_);
    bool hasPrevious = false;
    Array<String> previousNames(allocator_);
    if (auto got = ReadPrevious(lod, previous, hasPrevious, previousNames); !got) {
        return failed(got.Error());
    }

    ObjectRegistry& registry = document_->History().Registry();
    Array<Name> dropped(allocator_);
    if (read.skinned) {
        SkeletalLodDiagnostic problem;
        auto ready = target_.Visit(
            false, MeshVisitor::CreateLambda([&](const MeshView& view) noexcept -> Result<bool> {
                auto prepared = PrepareSkeletalLodSource(
                    *view.skeletalMesh, read.bones.View(), hasPrevious ? &previous : nullptr,
                    *registry.Names(), read.source, dropped, &problem);
                return prepared ? Result<bool>::Success(false)
                                : Result<bool>::Failure(prepared.Error());
            }));
        if (!ready) {
            Outcome outcome = failed(ready.Error());
            if (problem.issue != SkeletalLodIssue::None) {
                outcome.reason = BoneReason(problem);
            }

            return outcome;
        }
    }

    Array<StringView> groups(allocator_);
    Array<StringView> previousGroups(allocator_);
    if (auto named = ReadGroupSlotNames(read.source, groups); !named) {
        return failed(named.Error());
    }

    for (const String& name : previousNames) {
        if (auto added = previousGroups.TryPushBack(name.View()); !added) {
            return failed(added.Error());
        }
    }

    Array<uint32> unbound(allocator_);
    if (auto written = Write(lod, read, groups.View(), previousGroups.View(), file, unbound);
        !written) {
        return failed(written.Error());
    }

    if (file.location.absolute) {
        Log::Info(LogEditorMesh,
                  "'{Path}' is outside the project source folders; LOD {Lod} keeps the absolute "
                  "path",
                  path, lod);
    }

    if (read.discardedAttributes) {
        Log::Warning(LogEditorMesh,
                     "Some vertex attributes of '{Path}' are not supported and were left out",
                     path);
    }

    WarnDropped(lod, dropped.View(), unbound.View());
    Outcome outcome;
    outcome.warnings = dropped.Size() + unbound.Size() + (read.discardedAttributes ? 1 : 0);
    return outcome;
}

Result<void> MeshLodImport::ReadPrevious(uint32 lod, MeshSource& previous, bool& hasPrevious,
                                         Array<String>& names) const noexcept {
    // 원본 열기는 Borrow 밖이다(패키지 읽기가 같은 Registry를 쓴다).
    const MeshSourceData* sections = nullptr;
    const MeshSourceData* source = nullptr;
    auto found = target_.Visit(false, MeshVisitor::CreateLambda([&](const MeshView& view) noexcept {
                                   if (lod < LodCountOf(view)) {
                                       sections = SectionDataOf(view, lod);
                                       source = SourceDataOf(view, lod);
                                   }

                                   return Result<bool>::Success(false);
                               }));
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    // 읽지 못하는 옛 원본은 없는 것으로 본다. 섹션 설정과 프로필을 옮기지 못할 뿐이다.
    const auto load = [&](const MeshSourceData& data) noexcept -> Result<bool> {
        auto loaded = target_.LoadSource(data, previous);
        if (loaded || loaded.Error() == ErrorCode::OutOfMemory) {
            return loaded ? Result<bool>::Success(true) : Result<bool>::Failure(loaded.Error());
        }

        Log::Warning(LogEditorMesh,
                     "The previous source of LOD {Lod} could not be read ({Error}); its section "
                     "settings and skin weight profiles are not kept",
                     lod, ErrorCodeName(loaded.Error()));
        return Result<bool>::Success(false);
    };

    if (sections != nullptr) {
        auto loaded = load(*sections);
        if (!loaded) {
            return Result<void>::Failure(loaded.Error());
        }

        Array<StringView> views(allocator_);
        if (loaded.Value()) {
            if (auto read = ReadGroupSlotNames(previous, views); !read) {
                return read;
            }
        }

        for (const StringView view : views) {
            String copy(allocator_);
            if (!copy.TryAssign(view) || !names.TryPushBack(Move(copy))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        hasPrevious = loaded.Value() && source == sections;
    }

    // 줄여 구운 LOD의 섹션은 구운 원본의 것이고, 프로필은 임포트한 원본의 것이다.
    if (source != nullptr && source != sections) {
        auto loaded = load(*source);
        if (!loaded) {
            return Result<void>::Failure(loaded.Error());
        }

        hasPrevious = loaded.Value();
    }

    return Result<void>::Success();
}

Result<void> MeshLodImport::Write(uint32 lod, const mesh_import::InterchangeMesh& read,
                                  Span<const StringView> groups,
                                  Span<const StringView> previousGroups,
                                  const AssetImportFile& file, Array<uint32>& unbound) noexcept {
    TransactionHistory& history = document_->History();
    ObjectRegistry& registry = history.Registry();
    NamePool& names = *registry.Names();
    EditorPackageSet& packages = assets_->Packages();
    const AssetId id = document_->AsAssetDocument()->GetAssetId();

    // 메시가 가질 값이므로 객체 저장소에서 만든다.
    Allocator& objects = registry.ObjectAllocator();
    MeshLodImportInput input{.source = MeshSourceData(objects),
                             .groups = groups,
                             .previousGroups = previousGroups,
                             .file = MeshLodImportFile(objects)};
    input.recomputeNormals =
        read.missingNormals || LacksAttribute(read.source, MeshAttributeName::Normal);
    input.recomputeTangents = input.recomputeNormals || read.missingTangents ||
                              LacksAttribute(read.source, MeshAttributeName::Tangent);
    if (!input.file.root.TryAssign(file.location.root.View()) ||
        !input.file.path.TryAssign(file.location.relative.View())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    StringBuilder<> title(allocator_);
    if (auto written = title.TryAppendFormat("Import LOD {}", lod); !written) {
        return written;
    }

    if (auto staged = StageMeshSource(packages, id, read.source, names, input.source); !staged) {
        return staged;
    }

    MeshSourceData refs(allocator_);
    auto done = CopyRefs(input.source, refs);
    if (!done) {
        UnstageMeshSource(packages, id, input.source);
        return done;
    }

    // 쓰기가 도중에 실패하면 통째로 취소한다(명령만으로는 고친 일부가 기록에 남는다).
    auto begun = history.Begin(title.View());
    if (!begun) {
        UnstageMeshSource(packages, id, refs);
        return Result<void>::Failure(begun.Error());
    }

    const StringView fields[] = {"sourceLods", "materialSlots", "sectionInfo", "clothing"};
    const usize fieldCount = kind_ == MeshEditorKind::Skeletal ? 4 : 3;
    const MeshLodImportContext context{registry, history.Access(), target_.Mesh(), names};
    done = target_.Edit(
        Span<const StringView>(fields, fieldCount), title.View(),
        MeshVisitor::CreateLambda([&](const MeshView& view) noexcept -> Result<bool> {
            auto imported =
                view.staticMesh != nullptr
                    ? ImportStaticMeshLod(*view.staticMesh, context, lod, Move(input))
                    : ImportSkeletalMeshLod(*view.skeletalMesh, context, lod, Move(input), unbound);
            return imported ? Result<bool>::Success(true) : Result<bool>::Failure(imported.Error());
        }));
    if (done) {
        if (auto ended = history.End(begun.Value()); !ended) {
            Log::Error(LogEditorMesh, "The LOD import transaction could not be closed ({Error})",
                       ErrorCodeName(ended.Error()));
        }

        return done;
    }

    auto canceled = history.Cancel(begun.Value());
    if (canceled && canceled.Value().objects.failed == 0 && !canceled.Value().incomplete) {
        UnstageMeshSource(packages, id, refs);
        return done;
    }

    // 메시가 새 원본을 가리킬 수 있으므로 bulk를 남긴다. 열어 둔 Transaction은 닫는다.
    Log::Error(LogEditorMesh, "The failed import of LOD {Lod} could not be reverted ({Error})", lod,
               ErrorCodeName(canceled ? canceled.Value().objects.firstError : canceled.Error()));
    if (!canceled) {
        (void)history.End(begun.Value());
    }

    return done;
}

// ---- 알림 ----

Text MeshLodImport::NameText(Name name) const noexcept {
    if (name.IsNone()) {
        return Text(UnnamedText);
    }

    auto lease = document_->History().Registry().Names()->Acquire(name);
    return lease ? Text::FromValue(lease.Value().View()) : Text(UnnamedText);
}

Text MeshLodImport::BoneReason(const SkeletalLodDiagnostic& problem) const noexcept {
    switch (problem.issue) {
    case SkeletalLodIssue::None:
    case SkeletalLodIssue::NoBones:
        return Text(NoBonesText);
    case SkeletalLodIssue::RootBone:
        return RootBoneText.Format(
            {{"Bone", NameText(problem.bone)}, {"Expected", NameText(problem.expected)}});
    case SkeletalLodIssue::MissingBone:
        return MissingBoneText.Format({{"Bone", NameText(problem.bone)}});
    case SkeletalLodIssue::BoneParent:
        return BoneParentText.Format({{"Bone", NameText(problem.bone)},
                                      {"Found", NameText(problem.found)},
                                      {"Expected", NameText(problem.expected)}});
    case SkeletalLodIssue::SocketBone:
        return SocketBoneText.Format(
            {{"Bone", NameText(problem.bone)}, {"Socket", NameText(problem.found)}});
    }

    return Text(NoBonesText);
}

void MeshLodImport::WarnDropped(uint32 lod, Span<const Name> profiles,
                                Span<const uint32> cloths) noexcept {
    NamePool& names = *document_->History().Registry().Names();
    const auto nameOf = [&names](Name name, String& out) noexcept {
        auto lease = names.Acquire(name);
        return lease && out.TryAssign(lease.Value().View()) ? out.View() : StringView("?");
    };
    for (const Name profile : profiles) {
        String text(allocator_);
        Log::Warning(LogEditorMesh,
                     "The skin weight profile '{Profile}' of LOD {Lod} was removed: the new source "
                     "has a different vertex count and no profile of that name",
                     nameOf(profile, text), lod);
    }

    for (const uint32 cloth : cloths) {
        Name name;
        (void)target_.Visit(
            false, MeshVisitor::CreateLambda([cloth, &name](const MeshView& view) noexcept {
                if (view.skeletalMesh != nullptr && cloth < view.skeletalMesh->clothing.Size()) {
                    name = view.skeletalMesh->clothing[cloth].name;
                }

                return Result<bool>::Success(false);
            }));
        String text(allocator_);
        Log::Warning(
            LogEditorMesh,
            "The clothing '{Cloth}' is no longer bound to LOD {Lod}: the new source has no "
            "section it can use",
            nameOf(name, text), lod);
    }
}

void MeshLodImport::NotifySuccess(uint32 lod, usize warnings) noexcept {
    if (batch_.active) {
        ++batch_.imported;
        batch_.lastImported = lod;
        batch_.warnings += warnings;
        return;
    }

    PostSuccess(SucceededText.Format({{"Lod", lod}}), warnings);
}

void MeshLodImport::PostSuccess(Text&& text, usize warnings) noexcept {
    if (window_ == nullptr) {
        return;
    }

    ui::NotificationInfo notice(allocator_);
    notice.text = Move(text);
    notice.expireDuration = ImportNoticeSeconds;
    notice.defaultState = ui::NotificationCompletionState::Success;
    if (warnings != 0) {
        notice.subText = ImportWarningsText(warnings);
    }

    window_->Notify(Move(notice), warnings != 0);
}

void MeshLodImport::ShowFailure(uint32 lod, const Text& reason) noexcept {
    Text line = FailedText.Format({{"Lod", lod}, {"Reason", reason}});
    if (batch_.active) {
        batch_.failures = batch_.failures.IsEmpty()
                              ? Move(line)
                              : NextLineText.Format({{"Lines", batch_.failures}, {"Line", line}});
        return;
    }

    if (window_ != nullptr) {
        window_->ShowError(Text(FailedTitleText), line);
    }
}

void MeshLodImport::ShowQuestionFailure(uint32 lod, const Text& reason) noexcept {
    if (question_ == Question::Import) {
        ShowFailure(lod, reason);
    } else if (window_ != nullptr) {
        window_->ShowError(Text(FailedTitleText),
                           RecordFailedText.Format({{"Lod", lod}, {"Reason", reason}}));
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
