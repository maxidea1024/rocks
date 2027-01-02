#include "MeshLodImportRun.h"

#include <AssetCommandlets/ContinueCommand.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshCommandlets/MeshLodImportCommandlet.h>
#include <MeshSource/MeshSource.h>
#include <MeshTools/Import/MeshFileReaderRegistry.h>
#include <MeshTools/MeshSectionEditing.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>

namespace rocks::commandlet_host {

namespace {

constexpr int32 Failed = 1;

// 명령이 고치는 메시의 필드다.
constexpr StringView EditedFields[] = {"sourceLods", "materialSlots", "sectionInfo"};
constexpr usize EditedFieldCount = sizeof(EditedFields) / sizeof(EditedFields[0]);

Result<int32> Continue() noexcept {
    return Result<int32>::Success(ContinueCommand);
}

// EditObjects가 부르는 쓰기의 상태다.
struct LodWrite {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    NamePool& names;
    uint32 lod;
    MeshLodImportInput& input;
};

EditWrite WriteMeshLod(void* user, ObjectHandle object, uint32) noexcept {
    LodWrite& write = *static_cast<LodWrite*>(user);
    auto borrow = write.registry.ResolveForWrite<StaticMesh>(write.access, object);
    if (!borrow) {
        return EditWrite{EditWriteState::NotWritten, false, borrow.Error()};
    }

    auto mesh = borrow.Value().Get();
    if (!mesh) {
        return EditWrite{EditWriteState::NotWritten, false, mesh.Error()};
    }

    const MeshLodImportContext context{write.registry, write.access, object, write.names};
    auto imported = ImportStaticMeshLod(*mesh.Value(), context, write.lod, Move(write.input));
    // 실패하면 일부를 고친 뒤일 수 있다. 명령은 저장하지 않고 끝난다.
    return imported ? EditWrite{EditWriteState::Written, true, ErrorCode::None}
                    : EditWrite{EditWriteState::Partial, true, imported.Error()};
}

Result<void> ViewNames(Span<const String> names, Array<StringView>& out) noexcept {
    for (const String& name : names) {
        if (auto added = out.TryPushBack(name.View()); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace

MeshLodImportRun::MeshLodImportRun(EditSession& session, Span<const StringView> readerModules,
                                   const MeshLodImportArguments& arguments,
                                   CommandletOutput& output) noexcept
    : session_(session), readerModules_(readerModules), arguments_(arguments), output_(output),
      allocator_(*session.context->allocator), file_(allocator_), read_(allocator_),
      previousGroups_(allocator_) {
}

Result<int32> MeshLodImportRun::Run() noexcept {
    using Step = Result<int32> (MeshLodImportRun::*)() noexcept;
    constexpr Step Steps[] = {&MeshLodImportRun::OpenMesh, &MeshLodImportRun::ReadSource,
                              &MeshLodImportRun::ReadPreviousSections, &MeshLodImportRun::WriteLod};
    for (const Step step : Steps) {
        auto code = (this->*step)();
        if (!code || code.Value() != ContinueCommand) {
            return code;
        }
    }

    return SaveMesh();
}

Result<int32> MeshLodImportRun::Refuse(ErrorCode error, StringView target,
                                       StringView reason) noexcept {
    return error == ErrorCode::OutOfMemory
               ? Result<int32>::Failure(error)
               : Fail(output_, allocator_, MeshLodImportName, Failed, "{}: {}: {}",
                      ErrorCodeName(error), target, reason);
}

Result<int32> MeshLodImportRun::Warn(StringView target, StringView reason) noexcept {
    return Fail(output_, allocator_, MeshLodImportName, 0, "{}: warning: {}", target, reason);
}

template <typename Use>
Result<void> MeshLodImportRun::VisitMesh(Use use) noexcept {
    EditorPackageSet& packages = session_.service->Packages();
    auto borrow = packages.Registry().Resolve<StaticMesh>(packages.Access(), mesh_);
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    auto mesh = borrow.Value().Get();
    if (!mesh) {
        return Result<void>::Failure(mesh.Error());
    }

    use(*mesh.Value());
    return Result<void>::Success();
}

Result<int32> MeshLodImportRun::OpenMesh() noexcept {
    auto failure = Result<int32>::Success(Failed);
    if (!ResolveAssetArgument(output_, allocator_, MeshLodImportName, session_, arguments_.mesh,
                              id_, failure)) {
        return failure;
    }

    EditorPackageSet& packages = session_.service->Packages();
    AssetDiagnostic diagnostic;
    auto package = packages.Open(id_, &session_.warnings, &diagnostic);
    auto ready =
        package ? packages.CheckWritable(id_, &diagnostic) : Result<void>::Failure(package.Error());
    // 여는 동안의 경고는 뒤에서 실패해도 보이게 여기서 쓴다. 저장할 때의 경고와 겹치지 않게 비운다.
    if (auto warned = WriteWarnings(output_, allocator_, MeshLodImportName, session_.warnings);
        !warned) {
        return warned;
    }

    session_.warnings.Clear();

    if (!ready) {
        return WriteFailure(output_, allocator_, MeshLodImportName, arguments_.mesh,
                            session_.diagnostics, diagnostic, ready.Error());
    }

    package_ = package.Value();
    auto asset = packages.Registry().FindChild(packages.Access(), package_, "");
    if (!asset) {
        return Refuse(asset.Error(), arguments_.mesh, "the package has no asset");
    }

    mesh_ = asset.Value();
    auto visited = VisitMesh([&](const StaticMesh& mesh) noexcept {
        lodCount_ = static_cast<uint32>(mesh.sourceLods.Size());
        hasLodGroup_ = !mesh.lodGroup.IsNone();
    });
    if (!visited) {
        // 다른 타입의 에셋(스켈레탈 메시도)은 받지 않는 입력이다(10.15절 6).
        const ErrorCode error =
            visited.Error() == ErrorCode::TypeMismatch ? ErrorCode::Unsupported : visited.Error();
        return Refuse(error, arguments_.mesh, "the asset is not a static mesh");
    }

    return arguments_.lod <= lodCount_
               ? Continue()
               : Fail(output_, allocator_, MeshLodImportName, Failed,
                      "{}: {}: the mesh has {} LODs, so LOD {} cannot be added yet",
                      ErrorCodeName(ErrorCode::InvalidArgument), arguments_.mesh, lodCount_,
                      arguments_.lod);
}

bool MeshLodImportRun::FindReaders(const MeshFileReaderRegistry*& out,
                                   Result<int32>& failure) noexcept {
    ModuleLoader& modules = *session_.context->modules;
    for (const StringView module : readerModules_) {
        const ModuleLoadReport loaded = modules.Load(module);
        if (!loaded.IsOk()) {
            const ErrorCode error =
                loaded.error != ErrorCode::None ? loaded.error : ErrorCode::Unsupported;
            failure = Refuse(error, module, "cannot start the module");
            return false;
        }
    }

    out = modules.Services().Find<MeshFileReaderRegistry>();
    if (out == nullptr) {
        failure = Refuse(ErrorCode::NotFound, arguments_.source, "no mesh file reader is loaded");
    }

    return out != nullptr;
}

Result<int32> MeshLodImportRun::ReadSource() noexcept {
    const MeshFileReaderRegistry* readers = nullptr;
    auto failure = Result<int32>::Success(Failed);
    if (!FindReaders(readers, failure)) {
        return failure;
    }

    AssetDiagnostic diagnostic;
    const auto failed = [&](AssetDiagnosticCode code, ErrorCode error) noexcept {
        diagnostic.code = code;
        return WriteFailure(output_, allocator_, MeshLodImportName, arguments_.source,
                            session_.diagnostics, diagnostic, error);
    };

    const MeshFileReader* reader = readers->Find(arguments_.source);
    if (reader == nullptr) {
        return failed(AssetDiagnosticCode::UnsupportedSourceFormat, ErrorCode::Unsupported);
    }

    auto path = AbsoluteCommandPath(allocator_, arguments_.source);
    if (!path) {
        return Refuse(path.Error(), arguments_.source, "cannot make the path absolute");
    }

    if (auto got = session_.service->ReadImportFile(path.Value().View(), file_, &diagnostic);
        !got) {
        return failed(diagnostic.code, got.Error());
    }

    if (auto parsed = reader->read(file_.sources.View(), read_); !parsed) {
        return failed(parsed.Error() == ErrorCode::Unsupported
                          ? AssetDiagnosticCode::UnsupportedSourceFormat
                          : AssetDiagnosticCode::InvalidSource,
                      parsed.Error());
    }

    return read_.source.Count(MeshElement::Triangle) != 0
               ? Continue()
               : Refuse(ErrorCode::InvalidArgument, arguments_.source, "the file has no triangles");
}

Result<int32> MeshLodImportRun::ReadPreviousSections() noexcept {
    if (arguments_.lod == lodCount_) {
        return Continue();
    }

    EditorPackageSet& packages = session_.service->Packages();
    ObjectRegistry& registry = packages.Registry();
    MeshSource source(allocator_);
    auto loaded = Result<void>::Success();
    bool hasSource = false;
    auto visited = VisitMesh([&](const StaticMesh& mesh) noexcept {
        const MeshSourceData* data = SectionSourceOf(mesh, arguments_.lod);
        hasSource = data != nullptr;
        if (!hasSource) {
            return;
        }

        auto borrow = registry.Resolve<Package>(packages.Access(), package_);
        auto package = borrow ? borrow.Value().Get() : Result<Package*>::Failure(borrow.Error());
        loaded = package ? source.Load(*data, *package.Value(), session_.types.Names())
                         : Result<void>::Failure(package.Error());
    });
    if (!visited) {
        return Refuse(visited.Error(), arguments_.mesh, "the mesh cannot be read");
    }

    if (!loaded) {
        // 섹션 값은 잇지 못해도 LOD는 넣을 수 있다(편집기와 같다).
        if (loaded.Error() == ErrorCode::OutOfMemory) {
            return Result<int32>::Failure(loaded.Error());
        }

        auto warned = Warn(arguments_.mesh, "the previous source of the LOD cannot be read; the "
                                            "values of its sections are not kept");
        return warned ? Continue() : Move(warned);
    }

    if (!hasSource) {
        return Continue();
    }

    Array<StringView> names(allocator_);
    if (auto named = ReadGroupSlotNames(source, names); !named) {
        return Result<int32>::Failure(named.Error());
    }

    for (const StringView name : names) {
        String copy(allocator_);
        if (!copy.TryAssign(name) || !previousGroups_.TryPushBack(Move(copy))) {
            return Result<int32>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Continue();
}

Result<int32> MeshLodImportRun::WriteLod() noexcept {
    EditorPackageSet& packages = session_.service->Packages();
    ObjectRegistry& registry = packages.Registry();
    NamePool& names = session_.types.Names();
    Array<StringView> groups(allocator_);
    Array<StringView> previousGroups(allocator_);
    if (auto named = ReadGroupSlotNames(read_.source, groups); !named) {
        return Result<int32>::Failure(named.Error());
    }

    if (auto viewed = ViewNames(previousGroups_.View(), previousGroups); !viewed) {
        return Result<int32>::Failure(viewed.Error());
    }

    // 메시가 가질 값이므로 객체 저장소에서 만든다.
    Allocator& objects = registry.ObjectAllocator();
    MeshLodImportInput input{.source = MeshSourceData(objects),
                             .groups = groups.View(),
                             .previousGroups = previousGroups.View(),
                             .file = MeshLodImportFile(objects)};
    DescribeImportedNormals(read_, input);
    if (!input.file.root.TryAssign(file_.location.root.View()) ||
        !input.file.path.TryAssign(file_.location.relative.View())) {
        return Result<int32>::Failure(ErrorCode::OutOfMemory);
    }

    PropertyPathBuffer paths[EditedFieldCount];
    EditItem items[EditedFieldCount];
    {
        auto type = registry.AcquireType(packages.Access(), mesh_);
        for (usize index = 0; index < EditedFieldCount; ++index) {
            auto parsed = type ? ParsePropertyPath(type.Value(), EditedFields[index], paths[index])
                               : Result<void>::Failure(type.Error());
            if (!parsed) {
                return Refuse(parsed.Error(), arguments_.mesh, "the mesh fields cannot be found");
            }

            items[index] = EditItem{paths[index].View(), EditChangeKind::Committed};
        }
    }

    if (auto staged = StageMeshSource(packages, id_, read_.source, names, input.source); !staged) {
        return Refuse(staged.Error(), arguments_.source, "the mesh data cannot be stored");
    }

    // 여기서부터 실패하면 저장하지 않고 끝난다. 둔 bulk는 세션과 함께 사라진다.
    LodWrite write{registry, packages.Access(), names, arguments_.lod, input};
    const ObjectHandle target[] = {mesh_};
    auto edited = EditObjects(registry, packages.Access(), {target, items, EditOrigin::Tool},
                              &WriteMeshLod, &write);
    const ErrorCode error = edited ? edited.Value().firstError : edited.Error();
    if (error != ErrorCode::None) {
        return Refuse(error, arguments_.mesh, "the LOD cannot be written");
    }

    for (const PropertyPathBuffer& path : paths) {
        if (auto recorded =
                packages.RecordOverride(mesh_, Span<const PathStep>(path.steps, path.count));
            !recorded) {
            return Refuse(recorded.Error(), arguments_.mesh, "the edit cannot be recorded");
        }
    }

    return Continue();
}

Result<int32> MeshLodImportRun::SaveMesh() noexcept {
    EditorPackageSet& packages = session_.service->Packages();
    AssetDiagnostic diagnostic;
    auto saved = packages.MarkDirty(id_);
    if (saved) {
        saved =
            packages.Save(id_, session_.lock, EditorSaveOptions{}, &session_.warnings, &diagnostic);
    }

    if (auto warned = WriteWarnings(output_, allocator_, MeshLodImportName, session_.warnings);
        !warned) {
        return warned;
    }

    if (!saved) {
        return WriteFailure(output_, allocator_, MeshLodImportName, arguments_.mesh,
                            session_.diagnostics, diagnostic, saved.Error());
    }

    struct Notice {
        bool applies;
        StringView target;
        StringView text;
    };

    const Notice notices[] = {
        {read_.discardedAttributes, arguments_.source,
         "some vertex attributes are not supported and were left out"},
        {file_.location.absolute, arguments_.source,
         "the file is outside the project source folders; the mesh keeps the absolute path"},
        {hasLodGroup_ && arguments_.lod < lodCount_, arguments_.mesh,
         "the LOD group of the mesh can make this LOD again when the mesh is cooked"}};
    for (const Notice& notice : notices) {
        if (!notice.applies) {
            continue;
        }

        if (auto warned = Warn(notice.target, notice.text); !warned) {
            return warned;
        }
    }

    auto entry = session_.service->Index().FindById(id_);
    StringBuilder<LineBytes> line(allocator_);
    if (auto formatted =
            line.TryAppendFormat("{}: {} {}\n", MeshLodImportName,
                                 entry ? entry.Value()->path.View() : arguments_.mesh, id_);
        !formatted) {
        return Result<int32>::Failure(formatted.Error());
    }

    if (auto written = Write(output_, CommandletStream::Output, line.View(), 0); !written) {
        return written;
    }

    return FlushCache(output_, allocator_, MeshLodImportName, session_);
}

} // namespace rocks::commandlet_host
