#pragma once

#include "IgnisExtractFixture.h"

#include <Core/Math/Transform.h>
#include <MeshTools/MeshAssemblyBuilder.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

// 부품을 붙인 조립 메시의 굽기 시험 지원이다(Docs/Design/Ignis 14.8.9절).
namespace rocks::ignis_extract_test {

inline constexpr uint64 AssemblyVariant = 0x100;
inline constexpr uint64 AssemblyPartVariant = 0x101;
inline constexpr uint64 AssemblyHeightVariant = 0x102;
// 파일을 쥐거나 지우는 시험이 쓰는 이름이다(/Game/Ignis/ 아래).
inline constexpr StringView AssemblyPartName = "AssemblyPart";
inline constexpr StringView AssemblyHeightName = "AssemblyHeight";
// 한 변이 1 cm인 바탕에서 떨어진 자리다.
inline constexpr Vec3d AssemblyPartPlace(2.0, 0.0, 0.0);
inline constexpr usize CubeTriangles = 12;
inline constexpr uint32 HeightSize = 4;
inline constexpr float HeightMagnitude = 0.25f;

struct AssemblyMeshSpec {
    // 바탕의 원본 LOD 수다. 0이면 부품만 있다.
    uint32 baseLods = 1;
    // 참이면 부품에 원본이 없다.
    bool emptyPart = false;
    // 참이면 부품을 높이 그림으로 민다.
    bool displacedPart = false;
    BakeTestUvs partUvs = BakeTestUvs::CubeFaces;
    Transform place{Quatd::Identity(), AssemblyPartPlace, Vec3d::One()};
};

struct AssemblyMeshAssets {
    AssetId root;
    AssetId part;
    // 밀지 않으면 비어 있다.
    AssetId height;
};

inline Result<ObjectHandle> MainObject(EditorPackageSet& packages, AssetId id) noexcept {
    auto package = packages.Open(id);
    return package ? packages.Registry().FindChild(packages.Access(), package.Value(), "")
                   : Result<ObjectHandle>::Failure(package.Error());
}

// owner에 part를 place에 붙인다.
inline bool AttachPart(EditorPackageSet& packages, AssetId owner, AssetId part,
                       const Transform& place) noexcept {
    auto mesh = MainObject(packages, owner);
    auto added = MainObject(packages, part);
    if (!mesh || !added) {
        return false;
    }

    MeshAssemblyBuilder builder(packages.Registry(), packages.Access(), mesh.Value());
    auto number = builder.AddPart(added.Value(), MeshAssemblySlotMerge::SameIndex);
    return number && builder.AddAttachment(number.Value(), place) &&
           EditAsset<StaticMesh>(packages, owner, [](StaticMesh& value) noexcept {
               value.virtualGeometry.enabled = true;
           });
}

// mesh의 첫 슬롯을 height로 민다.
inline bool DisplaceMesh(EditorPackageSet& packages, AssetId mesh, AssetId height) noexcept {
    auto target = MainObject(packages, mesh);
    auto texture = MainObject(packages, height);
    if (!target || !texture) {
        return false;
    }

    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    bool isSet = false;
    return EditAsset<StaticMesh>(
               packages, mesh,
               [&](StaticMesh& value) noexcept {
                   value.virtualGeometry.enabled = true;
                   value.virtualGeometry.trimRelativeError = 0.02f;
                   if (!registry.AddElement(access, target.Value(), value.displacementMaps)) {
                       return;
                   }

                   MeshDisplacementMap& map = value.displacementMaps[0];
                   map.magnitude = HeightMagnitude;
                   isSet = registry
                               .SetElementReference(access, target.Value(), value.displacementMaps,
                                                    0, map.texture, texture.Value())
                               .IsOk();
               }) &&
           isSet;
}

// mesh에서 높이 그림의 칸을 모두 없앤다.
inline bool StopDisplacing(Fixture& fixture, AssetId mesh) noexcept {
    auto target = MainObject(fixture.set, mesh);
    if (!target) {
        return false;
    }

    ObjectRegistry& registry = fixture.set.Registry();
    bool isCleared = false;
    return EditAsset<StaticMesh>(fixture, mesh,
                                 [&](StaticMesh& value) noexcept {
                                     isCleared =
                                         registry
                                             .ClearElements(fixture.set.Access(), target.Value(),
                                                            value.displacementMaps)
                                             .IsOk();
                                 }) &&
           isCleared;
}

// 칸마다 높이가 다른 그림이다.
inline Result<AssetId> MakeHeightTexture(Fixture& fixture) noexcept {
    LinearColor texels[HeightSize * HeightSize];
    for (uint32 index = 0; index < HeightSize * HeightSize; ++index) {
        const float value = static_cast<float>((index * 7) % 16) / 15.0f;
        texels[index] = LinearColor(value, value, value, 1.0f);
    }

    BakeTestTextureSpec spec;
    spec.path = "/Game/Ignis/AssemblyHeight";
    spec.variant = AssemblyHeightVariant;
    spec.plainTexture2D = true;
    spec.size = HeightSize;
    spec.slices = 1;
    spec.texels = Span<const LinearColor>(texels, HeightSize * HeightSize);
    auto made = MakeBakeTestTexture(fixture.set, Seed, spec);
    if (made && !EditAsset<Texture>(fixture, made.Value(),
                                    [](Texture& texture) noexcept { texture.srgb = 0; })) {
        return Result<AssetId>::Failure(ErrorCode::InvalidArgument);
    }

    return made;
}

// 육면체에 부품 하나를 붙인 메시와 그 부품을 만든다.
inline bool MakeAssemblyMesh(Fixture& fixture, AssemblyMeshAssets& out,
                             const AssemblyMeshSpec& spec = {}) noexcept {
    BakeTestMeshSpec part;
    part.path = "/Game/Ignis/AssemblyPart";
    part.variant = AssemblyPartVariant;
    part.emptySources = spec.emptyPart;
    part.uvs = spec.partUvs;
    BakeTestMeshSpec root;
    root.path = "/Game/Ignis/AssemblyRoot";
    root.variant = AssemblyVariant;
    root.sourceLods = spec.baseLods;
    auto madePart = MakeBakeTestMesh(fixture.set, Seed, part);
    auto madeRoot = MakeBakeTestMesh(fixture.set, Seed, root);
    if (!madePart || !madeRoot) {
        return false;
    }

    out.part = madePart.Value();
    out.root = madeRoot.Value();
    if (spec.displacedPart) {
        auto height = MakeHeightTexture(fixture);
        if (!height || !DisplaceMesh(fixture.set, out.part, height.Value())) {
            return false;
        }

        out.height = height.Value();
    }

    return AttachPart(fixture.set, out.root, out.part, spec.place);
}

// 원본이 없던 LOD 0에 육면체를 넣는다.
inline bool GiveSource(Fixture& fixture, AssetId mesh) noexcept {
    MeshSourceData source(fixture.env.allocator);
    if (!ignis_test::detail::StoreCube(fixture.set, mesh, BakeTestUvs::CubeFaces, false, source)) {
        return false;
    }

    return EditAsset<StaticMesh>(fixture, mesh, [&](StaticMesh& value) noexcept {
        value.sourceLods[0].hasSource = true;
        value.sourceLods[0].source = Move(source);
    });
}

inline bool ScaleSource(Fixture& fixture, AssetId mesh, double scale) noexcept {
    return EditAsset<StaticMesh>(fixture, mesh, [scale](StaticMesh& value) noexcept {
        value.sourceLods[0].build.buildScale = Vec3d(scale, scale, scale);
    });
}

inline bool UseMesh(Fixture& fixture, CornellPart part, AssetId mesh) noexcept {
    SoftObjectRef<StaticMesh> reference(fixture.env.allocator);
    return reference.TryAssign(mesh, "").IsOk() &&
           fixture.EditPart(part, [&](StaticMeshComponent& component) noexcept {
               return component.SetStaticMesh(reference);
           });
}

inline const BakeMesh* FindMesh(const BakeExtractResult& result, AssetId asset) noexcept {
    for (const BakeMesh& mesh : result.scene.meshes) {
        if (mesh.asset == asset) {
            return &mesh;
        }
    }

    return nullptr;
}

inline usize TriangleCount(const BakeMesh* mesh) noexcept {
    return mesh != nullptr ? mesh->indices.Size() / 3 : 0;
}

} // namespace rocks::ignis_extract_test
