#include <MeshTools/Import/InterchangeMesh.h>
#include <MeshTools/SkeletalMeshImport.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>

namespace rocks::mesh_import {

Result<void> InterchangeMesh::Triangle(uint32 a, uint32 b, uint32 c) noexcept {
    // 정점마다 코너 하나를 같은 번호로 만든다. 인접 삼각형의 변은 한 번만 저장한다.
    const uint32 vertices[] = {a, b, c};
    constexpr usize sides = 3;
    for (usize i = 0; i < sides; ++i) {
        uint32 x = vertices[i], y = vertices[(i + 1) % sides];
        if (x >= source.Positions().Size() || y >= source.Positions().Size()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        if (x == y) {
            continue;
        }

        constexpr uint32 indexBits = sizeof(uint32) * 8;
        uint64 key = (uint64(x < y ? x : y) << indexBits) | (x < y ? y : x);
        if (!edges.Find(key)) {
            auto edge = source.AddEdge(x, y);
            if (!edge) {
                return Result<void>::Failure(edge.Error());
            }

            auto inserted = edges.Insert(key, edge.Value());
            if (!inserted) {
                return Result<void>::Failure(inserted.Error());
            }
        }
    }

    auto polygon = source.AddPolygon(vertices, 0);
    if (!polygon) {
        return Result<void>::Failure(polygon.Error());
    }

    auto tri = source.AddTriangle(a, b, c, polygon.Value());
    return tri ? Result<void>::Success() : Result<void>::Failure(tri.Error());
}

Result<void> ImportInterchange(AssetImportContext& context, TypeId type, MeshReader read) noexcept {
    InterchangeMesh mesh(context.Registry().ObjectAllocator());
    mesh.skinned = type == TypeIdOf<SkeletalMesh>();
    auto group = mesh.source.AddPolygonGroup();
    if (!group) {
        return Result<void>::Failure(group.Error());
    }

    auto slotKey = mesh.source.AddAttribute(
        MeshElement::PolygonGroup, MeshAttributeName::MaterialSlotName, MeshValueType::Name, 1);
    if (!slotKey) {
        return Result<void>::Failure(slotKey.Error());
    }

    if (auto named = mesh.source.SetNameValue(slotKey.Value(), 0, group.Value(), "Default");
        !named) {
        return named;
    }

    auto result = read(context.Sources(), mesh);
    if (!result) {
        const auto code = result.Error() == ErrorCode::Unsupported
                              ? AssetDiagnosticCode::UnsupportedSourceFormat
                              : AssetDiagnosticCode::InvalidSource;
        return context.Fail(code, result.Error());
    }

    if (mesh.discardedAttributes) {
        if (auto warned = context.Warn(AssetDiagnosticCode::UnsupportedSetting); !warned) {
            return warned;
        }
    }

    StaticMeshImportLod lod;
    lod.source = &mesh.source;
    lod.screenSize = 1;
    lod.build.recomputeNormals =
        mesh.missingNormals ||
        mesh.source.FindAttribute(MeshElement::Corner, MeshAttributeName::Normal) ==
            MeshNoAttribute;

    StaticMeshImportSlot slot;
    slot.slotName = slot.importedSlotName = "Default";

    StaticMeshImportSpec spec;
    spec.lods = {&lod, 1};
    spec.slots = {&slot, 1};

    auto output = context.Output({}, type);
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    if (mesh.skinned) {
        SkeletalMeshImportLod skinLod;
        skinLod.source = &mesh.source;
        skinLod.build.recomputeNormals = lod.build.recomputeNormals;
        skinLod.screenSize = 1;
        SkeletalMeshImportSpec skinSpec;
        skinSpec.bones = mesh.bones.View();
        skinSpec.slots = spec.slots;
        skinSpec.lods = {&skinLod, 1};
        return ImportSkeletalMesh(context, output.Value(), skinSpec);
    }

    return ImportStaticMesh(context, output.Value(), spec);
}

} // namespace rocks::mesh_import
