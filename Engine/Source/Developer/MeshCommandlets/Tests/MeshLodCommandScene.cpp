#include "MeshLodCommandScene.h"

#include <AssetCommandlets/AssetEditCommandlet.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Containers/Array.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshSource/MeshSource.h>
#include <MeshTools/MeshSectionEditing.h>
#include <Platform/File.h>
#include <ProductAssetHooks/ProductAssetHooks.h>
#include <TestSupport/Test.h>

namespace rocks::commandlet_test {

using namespace rocks::commandlet_host;

namespace {

constexpr StringView ReaderModules[] = {"GltfImporter"};

// 위치 셋과 법선 셋(모두 +Z)이다.
constexpr StringView TriangleBuffer = "AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA"
                                      "AAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/";

} // namespace

MeshLodCommandScene::MeshLodCommandScene(const char* tag) noexcept
    : project(tag), captured(allocator), projectArgument(allocator) {
    assets.allocator = &allocator;
    assets.modules = &test::ProcessModules();
    assets.importers = {&RegisterGltfImporters, &importers};
    assets.typeHooks.registerHooks = &RegisterProductTypeHooks;
    context.assets = &assets;
    context.readerModules = ReaderModules;
    ready = project.ready && projectArgument.TryAssign("--project=") &&
            projectArgument.TryAppend(project.root.Root());
}

bool MeshLodCommandScene::WriteGltf(StringView file, std::initializer_list<StringView> sections,
                                    bool hasNormals) noexcept {
    StringBuilder<> materials(allocator);
    StringBuilder<> primitives(allocator);
    usize index = 0;
    const StringView normal = hasNormals ? StringView(", \"NORMAL\": 1") : StringView();
    for (const StringView section : sections) {
        const StringView comma = index == 0 ? StringView() : StringView(", ");
        if (!materials.TryAppendFormat("{}{{\"name\": \"{}\"}}", comma, section) ||
            !primitives.TryAppendFormat(
                "{}{{\"attributes\": {{\"POSITION\": 0{}}}, \"material\": {}}}", comma, normal,
                index)) {
            return false;
        }

        ++index;
    }

    StringBuilder<> text(allocator);
    return text.TryAppendFormat(
               "{{\"asset\": {{\"version\": \"2.0\"}},\n"
               "\"buffers\": [{{\"uri\": \"data:application/octet-stream;base64,{}\", "
               "\"byteLength\": 72}}],\n"
               "\"bufferViews\": [{{\"buffer\": 0, \"byteLength\": 36}}, "
               "{{\"buffer\": 0, \"byteOffset\": 36, \"byteLength\": 36}}],\n"
               "\"accessors\": [{{\"bufferView\": 0, \"componentType\": 5126, \"count\": 3, "
               "\"type\": \"VEC3\", \"min\": [0, 0, 0], \"max\": [1, 1, 0]}}, "
               "{{\"bufferView\": 1, \"componentType\": 5126, \"count\": 3, "
               "\"type\": \"VEC3\"}}],\n"
               "\"materials\": [{}],\n\"meshes\": [{{\"primitives\": [{}]}}]}}\n",
               TriangleBuffer, materials.View(), primitives.View()) &&
           project.WriteFile(file, text.View());
}

int32 MeshLodCommandScene::Call(Command command, void* commandContext,
                                Span<const StringView> args) noexcept {
    captured.out.Clear();
    captured.error.Clear();
    Array<StringView> all(allocator);
    if (!all.TryAppend(args) || !all.TryPushBack(projectArgument.View())) {
        return -1;
    }

    CommandletOutput output = captured.Output();
    auto code = command(commandContext, all.View(), output);
    return code ? code.Value() : -1;
}

bool MeshLodCommandScene::ImportMesh(StringView path, StringView file) noexcept {
    auto source = TryFormat(allocator, "{}/{}", project.root.Root(), file);
    if (!source) {
        return false;
    }

    const StringView args[] = {path, source.Value().View()};
    return Call(&RunAssetImportCommand, &assets, args) == 0;
}

bool MeshLodCommandScene::MakeAsset(StringView type, StringView path) noexcept {
    const StringView args[] = {type, path};
    return Call(&RunAssetNewCommand, &assets, args) == 0;
}

bool MeshLodCommandScene::Reimport(StringView path) noexcept {
    const StringView args[] = {path};
    return Call(&RunAssetReimportCommand, &assets, args) == 0;
}

bool MeshLodCommandScene::Set(StringView path,
                              std::initializer_list<StringView> assignments) noexcept {
    Array<StringView> args(allocator);
    return args.TryPushBack(path) &&
           args.TryAppend(Span<const StringView>(assignments.begin(), assignments.size())) &&
           Call(&RunAssetSetCommand, &assets, args.View()) == 0;
}

int32 MeshLodCommandScene::ImportLod(StringView path, StringView lod, StringView file) noexcept {
    auto source = TryFormat(allocator, "{}/{}", project.root.Root(), file);
    return source ? Run({path, lod, source.Value().View()}) : -1;
}

int32 MeshLodCommandScene::Run(std::initializer_list<StringView> given) noexcept {
    return Call(&RunMeshLodImportCommand, &context,
                Span<const StringView>(given.begin(), given.size()));
}

bool MeshLodCommandScene::Read(StringView path, uint32 lod, SavedMesh& out) noexcept {
    EditSession session(assets);
    auto failure = Result<int32>::Success(1);
    CommandletOutput output = captured.Output();
    AssetId id;
    if (!OpenSession(output, allocator, "lod-test", project.root.Root(), StringView(), StringView(),
                     false, session, failure) ||
        !ResolveAssetArgument(output, allocator, "lod-test", session, path, id, failure)) {
        return false;
    }

    EditorPackageSet& packages = session.service->Packages();
    ObjectRegistry& registry = packages.Registry();
    auto package = packages.Open(id);
    auto handle = package ? registry.FindChild(packages.Access(), package.Value(), "")
                          : Result<ObjectHandle>::Failure(package.Error());
    if (!handle) {
        return false;
    }

    auto meshBorrow = registry.Resolve<StaticMesh>(packages.Access(), handle.Value());
    auto packageBorrow = registry.Resolve<Package>(packages.Access(), package.Value());
    if (!meshBorrow || !packageBorrow) {
        return false;
    }

    auto meshValue = meshBorrow.Value().Get();
    auto packageValue = packageBorrow.Value().Get();
    if (!meshValue || !packageValue) {
        return false;
    }

    const StaticMesh& mesh = *meshValue.Value();
    NamePool& names = session.types.Names();
    out.lodCount = mesh.sourceLods.Size();
    if (lod >= out.lodCount) {
        return false;
    }

    const StaticMeshSourceLod& source = mesh.sourceLods[lod];
    MeshSource data(allocator);
    Array<StringView> groups(allocator);
    if (!data.Load(source.source, *packageValue.Value(), names) ||
        !ReadGroupSlotNames(data, groups)) {
        return false;
    }

    out.triangles = data.Count(MeshElement::Triangle);
    out.screenSize = source.screenSize.defaultValue;
    out.recomputesNormals = source.build.recomputeNormals;
    out.recomputesTangents = source.build.recomputeTangents;
    out.importedWithBase = source.importedWithBase;
    bool done = static_cast<bool>(out.file.TryAssign(source.importFile.path.View()));
    out.slots.Clear();
    for (usize slot = 0; slot < mesh.materialSlots.Size(); ++slot) {
        auto name = names.Acquire(mesh.materialSlots[slot].slotName);
        done = done && name && (slot == 0 || out.slots.TryAppend(",")) &&
               out.slots.TryAppend(name.Value().View());
    }

    out.shadows.Clear();
    out.entries.Clear();
    for (uint32 section = 0; section < groups.Size(); ++section) {
        const bool casts = StaticMeshSectionInfoForEdit(mesh, lod, section).castShadow;
        done = done && out.shadows.TryAppend(casts ? "1" : "0");
        for (usize entry = 0; entry < mesh.sectionInfo.Size(); ++entry) {
            const MeshSectionInfoEntry& info = mesh.sectionInfo[entry];
            if (info.lod == static_cast<int32>(lod) &&
                info.section == static_cast<int32>(section)) {
                done = done && out.entries.TryPushBack(entry);
            }
        }
    }

    return done;
}

bool MeshLodCommandScene::ReadBytes(StringView file, String& out) noexcept {
    auto path = TryFormat(allocator, "{}/Content/{}", project.root.Root(), file);
    platform::File opened;
    uint64 size = 0;
    if (!path ||
        !opened.Open(platform::PhysicalFileSystem(), path.Value().Data(), path.Value().ByteCount(),
                     platform::FileOpenMode::ReadExisting) ||
        !opened.Size(size)) {
        return false;
    }

    Array<char> bytes(allocator);
    return bytes.TryResize(static_cast<usize>(size)) &&
           opened.ReadExact(bytes.Data(), bytes.Size()).status &&
           out.TryAssign(StringView(bytes.Data(), bytes.Size()));
}

bool MeshLodCommandScene::HasOutput(StringView text) const noexcept {
    return StringView(captured.out.View()).Contains(text);
}

bool MeshLodCommandScene::HasError(StringView text) const noexcept {
    const bool isFound = StringView(captured.error.View()).Contains(text);
    if (!isFound) {
        printf("%.*s", static_cast<int>(captured.error.ByteCount()), captured.error.Data());
    }

    return isFound;
}

} // namespace rocks::commandlet_test
