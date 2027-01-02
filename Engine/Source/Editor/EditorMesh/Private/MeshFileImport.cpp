#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshFileImport.h"

#include "EditorMeshLog.h"

#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Import/ImportFileDialog.h>
#include <EditorFramework/Import/ImportReport.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <MeshTools/Import/MeshFileReaderRegistry.h>
#include <MeshTools/Import/MeshLodImport.h>
#include <MeshTools/Import/MorphTargetImport.h>
#include <MeshTools/MeshSectionEditing.h>

#include <AssetDatabase/AssetImporter.h>
#include <AssetDatabase/AssetService.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/Path.h>
#include <Localization/Loc.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshSourceLod.h>
#include <MeshSource/MeshSource.h>
#include <UiCore/Element.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral FileFilterText = Loc("MeshEditor.LodImport.FileFilter", "All model files");
constexpr TextLiteral NoMeshText = Loc("MeshEditor.LodImport.NoMesh", "the file has no triangles");
constexpr TextLiteral UnnamedText = Loc("MeshEditor.LodImport.NoName", "None");
// 성공 알림이 머무는 시간이다(UE FbxMeshUtils.cpp ExpireDuration 5초).
constexpr float MeshImportNoticeSeconds = 5.0f;

usize SourceLodCount(const MeshView& view) noexcept {
    return view.staticMesh != nullptr ? view.staticMesh->sourceLods.Size()
                                      : view.skeletalMesh->sourceLods.Size();
}

// 섹션을 정하는 원본이다(없으면 null).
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

// 처음 보일 폴더로 쓸 수 있는 경로인지다. 상대 경로는 현재 폴더 기준의 엉뚱한 곳을 가리킨다.
bool HasFixedRoot(StringView path) noexcept {
    const auto root = Path::Root(path);
    return root && root.Value() != PathRoot::Relative;
}

bool LacksAttribute(const MeshSource& source, StringView name) noexcept {
    return source.FindAttribute(MeshElement::Corner, name) == MeshNoAttribute;
}

// 파일을 스킨 메시로 읽을지다.
Result<bool> ReadsSkinned(const MeshFileReader& reader, MeshFileUse use,
                          const MeshFile& file) noexcept {
    if (use != MeshFileUse::Geometry || reader.inspect == nullptr) {
        return Result<bool>::Success(use == MeshFileUse::Skinned);
    }

    if (file.file.sources.IsEmpty()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    AssetImportInspection inspection(file.mesh.source.GetAllocator());
    return reader.inspect(file.file.sources[0], inspection);
}

} // namespace

Text MeshImportFailure(StringView subject, StringView path, ErrorCode error,
                       AssetDiagnosticCode code) noexcept {
    Log::Error(LogEditorMesh,
               "{Subject} could not be imported from '{Path}' ({Error}, {Diagnostic})", subject,
               path, ErrorCodeName(error), StringView(AssetDiagnosticName(code)));
    return ImportFailureReasonText(error, code);
}

Result<void> ReadMeshFile(EditorAssetSession& assets, const MeshFileReaderRegistry& readers,
                          MeshFileUse use, StringView subject, StringView path, MeshFile& out,
                          Text& reason) noexcept {
    const auto failed = [&](ErrorCode error, AssetDiagnosticCode code) noexcept {
        reason = MeshImportFailure(subject, path, error, code);
        return Result<void>::Failure(error);
    };

    const MeshFileReader* reader = readers.Find(path);
    if (reader == nullptr) {
        return failed(ErrorCode::Unsupported, AssetDiagnosticCode::UnsupportedSourceFormat);
    }

    AssetDiagnostic diagnostic;
    if (auto got = assets.Service().ReadImportFile(path, out.file, &diagnostic); !got) {
        return failed(got.Error(), diagnostic.code);
    }

    auto skinned = ReadsSkinned(*reader, use, out);
    auto parsed = Result<void>::Success();
    if (skinned) {
        out.mesh.skinned = skinned.Value();
        parsed = reader->read(out.file.sources.View(), out.mesh);
    } else {
        parsed = Result<void>::Failure(skinned.Error());
    }

    if (!parsed) {
        return failed(parsed.Error(), parsed.Error() == ErrorCode::Unsupported
                                          ? AssetDiagnosticCode::UnsupportedSourceFormat
                                          : AssetDiagnosticCode::InvalidSource);
    }

    if (out.mesh.source.Count(MeshElement::Triangle) == 0) {
        Log::Error(LogEditorMesh, "{Subject} could not be imported: '{Path}' has no triangles",
                   subject, path);
        reason = Text(NoMeshText);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

usize ReportMeshFile(StringView subject, StringView path, const MeshFile& file,
                     bool recorded) noexcept {
    if (recorded && file.file.location.absolute) {
        Log::Info(LogEditorMesh,
                  "'{Path}' is outside the project source folders; {Subject} keeps the absolute "
                  "path",
                  path, subject);
    }

    if (!file.mesh.discardedAttributes) {
        return 0;
    }

    Log::Warning(LogEditorMesh,
                 "Some vertex attributes of '{Path}' are not supported and were left out", path);
    return 1;
}

Result<void> DescribeMeshInput(const MeshFile& file, bool record,
                               MeshLodImportInput& input) noexcept {
    const mesh_import::InterchangeMesh& mesh = file.mesh;
    input.recomputeNormals = LacksAttribute(mesh.source, MeshAttributeName::Normal);
    input.recomputeTangents = input.recomputeNormals || mesh.missingTangents ||
                              LacksAttribute(mesh.source, MeshAttributeName::Tangent);
    if (!record) {
        return Result<void>::Success();
    }

    if (auto root = input.file.root.TryAssign(file.file.location.root.View()); !root) {
        return root;
    }

    return input.file.path.TryAssign(file.file.location.relative.View());
}

Result<void> ReadMeshLod(const MeshEditTarget& target, uint32 lod, PreviousSourceUse use,
                         MeshSource& source, bool& hasSource, Array<String>& groups) noexcept {
    // 원본 열기는 Borrow 밖이다(패키지 읽기가 같은 Registry를 쓴다).
    hasSource = false;
    const MeshSourceData* sections = nullptr;
    const MeshSourceData* data = nullptr;
    auto found = target.Visit(false, MeshVisitor::CreateLambda([&](const MeshView& view) noexcept {
                                  if (lod < SourceLodCount(view)) {
                                      sections = SectionDataOf(view, lod);
                                      data = SourceDataOf(view, lod);
                                  }

                                  return Result<bool>::Success(false);
                              }));
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    const auto load = [&](const MeshSourceData& from) noexcept -> Result<bool> {
        auto loaded = target.LoadSource(from, source);
        if (loaded || loaded.Error() == ErrorCode::OutOfMemory) {
            return loaded ? Result<bool>::Success(true) : Result<bool>::Failure(loaded.Error());
        }

        if (use == PreviousSourceUse::Required) {
            Log::Error(LogEditorMesh, "The source of LOD {Lod} could not be read ({Error})", lod,
                       ErrorCodeName(loaded.Error()));
            return Result<bool>::Failure(loaded.Error());
        }

        Log::Warning(LogEditorMesh,
                     "The previous source of LOD {Lod} could not be read ({Error}); its section "
                     "settings and skin weights are not kept",
                     lod, ErrorCodeName(loaded.Error()));
        return Result<bool>::Success(false);
    };

    Allocator& allocator = groups.GetAllocator();
    if (sections != nullptr) {
        auto loaded = load(*sections);
        if (!loaded) {
            return Result<void>::Failure(loaded.Error());
        }

        Array<StringView> views(allocator);
        if (loaded.Value()) {
            if (auto read = ReadGroupSlotNames(source, views); !read) {
                return read;
            }
        }

        for (const StringView view : views) {
            String copy(allocator);
            if (!copy.TryAssign(view) || !groups.TryPushBack(Move(copy))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        hasSource = loaded.Value() && data == sections;
    }

    // 줄여 구운 LOD의 섹션은 구운 원본의 것이고, 가중치와 프로필은 임포트한 원본의 것이다.
    if (data != nullptr && data != sections) {
        auto loaded = load(*data);
        if (!loaded) {
            return Result<void>::Failure(loaded.Error());
        }

        hasSource = loaded.Value();
    }

    return Result<void>::Success();
}

Result<void> ViewNames(Span<const String> names, Array<StringView>& out) noexcept {
    for (const String& name : names) {
        if (auto added = out.TryPushBack(name.View()); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> CopyMeshSourceRefs(const MeshSourceData& from, MeshSourceData& to) noexcept {
    to.topology = from.topology;
    return to.attributes.TryAppend(from.attributes.View());
}

Result<void> AskMeshFile(Allocator& allocator, const SharedPtr<ImportFileDialog>& dialog,
                         const SharedPtr<ui::Element>& element,
                         const MeshFileReaderRegistry& readers, Text&& title,
                         StringView recorded) noexcept {
    if (!element) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Array<StringView> extensions(allocator);
    for (const MeshFileReader& reader : readers.Readers()) {
        if (auto added = extensions.TryAppend(reader.extensions); !added) {
            return added;
        }
    }

    const auto folder = Path::Parent(recorded);
    ImportFileDialogRequest request;
    request.title = Move(title);
    request.directory = folder && HasFixedRoot(folder.Value()) ? folder.Value() : StringView();
    request.extensions = extensions.View();
    request.filterName = Text(FileFilterText);
    return ImportFileDialog::Open(dialog, *element, Move(request));
}

void NotifyMeshImport(Allocator& allocator, AssetEditorWindow* window, Text&& text,
                      usize warnings) noexcept {
    if (window == nullptr) {
        return;
    }

    ui::NotificationInfo notice(allocator);
    notice.text = Move(text);
    notice.expireDuration = MeshImportNoticeSeconds;
    notice.defaultState = ui::NotificationCompletionState::Success;
    if (warnings != 0) {
        notice.subText = ImportWarningsText(warnings);
    }

    window->Notify(Move(notice), warnings != 0);
}

Text MeshNameText(NamePool& names, Name name) noexcept {
    if (name.IsNone()) {
        return Text(UnnamedText);
    }

    auto lease = names.Acquire(name);
    return lease ? Text::FromValue(lease.Value().View()) : Text(UnnamedText);
}

StringView MeshNameForLog(NamePool& names, Name name, String& buffer) noexcept {
    if (name.IsNone()) {
        return "None";
    }

    auto lease = names.Acquire(name);
    return lease && buffer.TryAssign(lease.Value().View()) ? buffer.View() : StringView("?");
}

void WarnUnboundCloths(Allocator& allocator, const MeshEditTarget& target, NamePool& names,
                       Span<const LostClothBinding> cloths) noexcept {
    for (const LostClothBinding& binding : cloths) {
        const uint32 cloth = binding.cloth;
        Name name;
        (void)target.Visit(
            false, MeshVisitor::CreateLambda([cloth, &name](const MeshView& view) noexcept {
                if (view.skeletalMesh != nullptr && cloth < view.skeletalMesh->clothing.Size()) {
                    name = view.skeletalMesh->clothing[cloth].name;
                }

                return Result<bool>::Success(false);
            }));
        WarnUnboundCloth(allocator, names, name, binding.lod);
    }
}

void WarnUnboundCloth(Allocator& allocator, NamePool& names, Name cloth, uint32 lod) noexcept {
    String text(allocator);
    Log::Warning(LogEditorMesh,
                 "The clothing '{Cloth}' is no longer bound to LOD {Lod}: the LOD has no section "
                 "it can use",
                 MeshNameForLog(names, cloth, text), lod);
}

Result<void> CarryImportedMorphs(const MeshEditTarget& target, NamePool& names, uint32 lod,
                                 MeshSource& source, CarriedMorphs& out) noexcept {
    // 원본 열기는 Borrow 밖이다.
    const MeshSourceData* base = nullptr;
    bool any = false;
    auto found = target.Visit(false, MeshVisitor::CreateLambda([&](const MeshView& view) noexcept {
                                  const SkeletalMesh* const mesh = view.skeletalMesh;
                                  if (mesh != nullptr && lod < mesh->sourceLods.Size()) {
                                      any = !mesh->sourceLods[lod].morphFiles.IsEmpty();
                                      base = FindMorphTargetBase(*mesh, lod).source;
                                  }

                                  return Result<bool>::Success(false);
                              }));
    if (!found || !any) {
        return found ? Result<void>::Success() : Result<void>::Failure(found.Error());
    }

    MeshSource previous(source.GetAllocator());
    const auto loaded = base != nullptr ? target.LoadSource(*base, previous)
                                        : Result<void>::Failure(ErrorCode::NotFound);
    if (!loaded && loaded.Error() == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(loaded.Error());
    }

    auto carried = target.Visit(
        false, MeshVisitor::CreateLambda([&](const MeshView& view) noexcept -> Result<bool> {
            if (view.skeletalMesh == nullptr || lod >= view.skeletalMesh->sourceLods.Size()) {
                return Result<bool>::Success(false);
            }

            const auto& files = view.skeletalMesh->sourceLods[lod].morphFiles;
            if (loaded) {
                auto done = CarryMorphTargets(files.View(), previous, names, source, out);
                return done ? Result<bool>::Success(false) : Result<bool>::Failure(done.Error());
            }

            for (const SkeletalMeshMorphFile& file : files) {
                if (auto added = out.dropped.TryPushBack(file.morph); !added) {
                    return Result<bool>::Failure(added.Error());
                }
            }

            return Result<bool>::Success(false);
        }));
    return carried ? Result<void>::Success() : Result<void>::Failure(carried.Error());
}

void WarnDroppedMorphs(Allocator& allocator, NamePool& names, uint32 lod,
                       Span<const Name> morphs) noexcept {
    for (const Name morph : morphs) {
        String text(allocator);
        Log::Warning(LogEditorMesh,
                     "The morph target '{Morph}' that was imported to LOD {Lod} from its own file "
                     "was removed: the new source has a different topology or the previous source "
                     "could not be used",
                     MeshNameForLog(names, morph, text), lod);
    }
}

Text ImportMeshEditsReasonText() noexcept {
    return Text(Loc("MeshEditor.Import.MeshEditsNotApplied",
                    "the edits of the mesh tools could not be applied first"));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
