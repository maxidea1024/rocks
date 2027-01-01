#pragma once

#include "../../../Runtime/MeshSource/Tests/MeshSourceTestSupport.h"
#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"
#include "../../MeshTools/Tests/MeshToolsTestSupport.h"

#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <PhysicsAssets/SimpleCollision.h>
#include <Texture/Texture.generated.h>
#include <stdio.h>

// 정적 메시 에디터 패키지를 메모리 프로젝트에 만드는 시험 도구다. 메시를 쿠킹하는 시험들이 쓴다
// (SplineMeshCookTestSupport.h, TerrainTools의 spline 메시 쿠킹 시험).
namespace rocks::test::spline_mesh_cook {

using namespace rocks::editor_set_test;

// 메시는 x 0–100, y 0–100의 사각형이다(BuildQuad). 충돌 상자는 그 위아래 5 cm다.
inline constexpr double QuadSide = 100.0;
inline constexpr double QuadBoxHalfHeight = 5.0;
// SplineCookMesh::heights가 사각형을 앞면인 아래로 미는 크기다(cm).
inline constexpr float QuadPush = 20.0f;
// 정적 메시 패키지 하나의 내용이다.
struct SplineCookMesh {
    uint64 id = 0;
    // 복잡 충돌 메시다(앞에서 만든 것). 0이면 없다.
    uint64 complex = 0;
    // 충돌 LOD다.
    int32 lodForCollision = 0;
    // LOD마다 y 배율이다. 0이면 그 LOD가 없다.
    double scaleY[2] = {1.0, 0.0};
    // 높이 그림의 에셋 id다. 0이 아니면 고르게 1인 높이 텍스처의 패키지도 만들고, 그것으로 LOD 0을
    // QuadPush만큼 민다.
    uint64 heights = 0;
    bool hasBox = true;
    // 물리가 거부하는 껍질(한 점) 하나를 상자 뒤에 둔다.
    bool hasBadHull = false;
    CollisionComplexity complexity = CollisionComplexity::Default;
    const char* profile = "";
};

// SplineCookMesh들을 패키지 파일로 쓴다. 메시의 id가 에셋 id다.
//
// 사용 예:
//   StaticMeshPackageWriter writer(env, files, "Content/");
//   REQUIRE(writer.Add(road));                          // Content/Mesh<id>.rasset
class StaticMeshPackageWriter {
public:
    // folder는 files의 뿌리에서 본 폴더고, 비었거나 '/'로 끝난다. 상수 문자열이어야 한다.
    StaticMeshPackageWriter(AssetEnv& env, MemoryFileSystem& files, const char* folder) noexcept
        : env_(env), files_(files), folder_(folder), packages_(env.allocator),
          built_(env.allocator) {
    }

    // 메시 패키지 하나를 만들어 folder에 둔다. 복잡 충돌 메시는 쓰는 메시보다 먼저 더한다.
    bool Add(const SplineCookMesh& desc) noexcept {
        if (desc.heights != 0 && !AddHeights(desc.heights)) {
            return false;
        }

        ObjectRegistry& registry = *env_.source;
        const ObjectAccessContext access = registry.OwnerAccess();
        auto package = NewPackage(registry, access, FixedId(desc.id), PackageKind::Editor);
        if (!package) {
            return false;
        }

        const ObjectHandle owner = package.Value().Handle();
        const ObjectHandle asset = Make<StaticMesh>(registry, IdOf<StaticMesh>(), owner, "");
        MemoryBulkSource bulk(env_.allocator);
        MeshSource quad(env_.allocator);
        if (asset.IsNull() || !packages_.TryPushBack(Move(package.Value())) ||
            !mesh_source_test::BuildQuad(quad)) {
            return false;
        }

        // 높이 그림을 읽을 UV다.
        if (desc.heights != 0 &&
            mesh_tools_test::PlanarUvs(quad, static_cast<float>(QuadSide)) == MeshNoAttribute) {
            return false;
        }

        const bool filled = WithBorrow<StaticMesh>(registry, asset, [&](StaticMesh& mesh) noexcept {
            return Fill(desc, quad, bulk, asset, mesh);
        });
        PackageWriteOptions options = EditorOptions();
        options.bulkSource = &bulk;
        const bool listed = built_.TryPushBack(BuiltAsset{desc.id, asset}).IsOk();
        return listed && filled && AddFile("Mesh", desc.id, owner, options);
    }

private:
    // 만든 에셋이다. 뒤의 메시가 복잡 충돌 메시로, 메시가 높이 그림으로 찾는다.
    struct BuiltAsset {
        uint64 id = 0;
        ObjectHandle asset{};
    };

    bool AddFile(const char* prefix, uint64 id, ObjectHandle package,
                 const PackageWriteOptions& options) noexcept {
        const Array<uint8> bytes = Write(env_.allocator, *env_.source, package, options);
        char file[64];
        (void)snprintf(file, sizeof(file), "%s%s%llu.rasset", folder_, prefix,
                       static_cast<unsigned long long>(id));
        return !bytes.IsEmpty() && files_.AddFile(file, bytes.View());
    }

    // 고르게 1인 높이 텍스처 패키지다.
    bool AddHeights(uint64 id) noexcept {
        constexpr uint32 Side = 4;
        ObjectRegistry& registry = *env_.source;
        const ObjectAccessContext access = registry.OwnerAccess();
        auto package = NewPackage(registry, access, FixedId(id), PackageKind::Editor);
        if (!package) {
            return false;
        }

        const ObjectHandle owner = package.Value().Handle();
        const ObjectHandle asset = Make<Texture2D>(registry, IdOf<Texture2D>(), owner, "");
        float heights[Side * Side];
        for (float& height : heights) {
            height = 1.0f;
        }

        MemoryBulkSource bulk(env_.allocator);
        auto source = bulk.AddCopy(
            Span<const uint8>(reinterpret_cast<const uint8*>(heights), sizeof(heights)));
        if (asset.IsNull() || !source || !packages_.TryPushBack(Move(package.Value()))) {
            return false;
        }

        const bool filled =
            WithBorrow<Texture2D>(registry, asset, [&](Texture2D& texture) noexcept {
                texture.srgb = 0;
                texture.source.format = TextureSourceFormat::R32F;
                texture.source.sizeX = Side;
                texture.source.sizeY = Side;
                texture.source.numSlices = 1;
                texture.source.bulk = source.Value();
                return true;
            });
        PackageWriteOptions options = EditorOptions();
        options.bulkSource = &bulk;
        return filled && built_.TryPushBack(BuiltAsset{id, asset}).IsOk() &&
               AddFile("Heights", id, owner, options);
    }

    bool Fill(const SplineCookMesh& desc, const MeshSource& quad, MemoryBulkSource& bulk,
              ObjectHandle asset, StaticMesh& mesh) noexcept {
        ObjectRegistry& registry = *env_.source;
        const ObjectAccessContext access = registry.OwnerAccess();
        bool filled = registry.AddElement(access, asset, mesh.materialSlots).IsOk();
        for (const double scale : desc.scaleY) {
            if (scale == 0.0) {
                continue;
            }

            StaticMeshSourceLod lod(env_.allocator);
            lod.hasSource = true;
            lod.build.buildScale = Vec3d(1.0, scale, 1.0);
            filled = filled && quad.Store(bulk, env_.names, lod.source).IsOk() &&
                     mesh.sourceLods.TryPushBack(Move(lod)).IsOk();
        }

        if (desc.hasBox) {
            CollisionBox box;
            box.center = Vec3d(QuadSide * 0.5, QuadSide * 0.5, 0.0);
            box.size = Vec3d(QuadSide, QuadSide, QuadBoxHalfHeight * 2.0);
            filled = filled && mesh.simpleCollision.boxes.TryPushBack(box).IsOk();
        }

        if (desc.hasBadHull) {
            ConvexGeometry geometry(env_.allocator);
            CollisionConvex convex;
            filled = filled && geometry.vertices.TryResize(4).IsOk() &&
                     StoreConvexGeometry(geometry, bulk, convex).IsOk() &&
                     mesh.simpleCollision.convexes.TryPushBack(convex).IsOk();
        }

        mesh.lodForCollision = desc.lodForCollision;
        mesh.complexity = desc.complexity;
        filled = filled && mesh.defaultCollision.profileName.TryAssign(desc.profile).IsOk();
        if (desc.complex != 0) {
            filled = filled && SetComplex(desc.complex, asset, mesh);
        }

        if (desc.heights != 0) {
            filled = filled && SetHeights(desc.heights, asset, mesh);
        }

        return filled;
    }

    // 앞에서 만든 에셋이다. 없으면 null이다.
    ObjectHandle Built(uint64 id) const noexcept {
        for (const BuiltAsset& mine : built_) {
            if (mine.id == id) {
                return mine.asset;
            }
        }

        return ObjectHandle{};
    }

    // 앞에서 만든 패키지의 메시를 복잡 충돌 메시로 단다.
    bool SetComplex(uint64 id, ObjectHandle asset, StaticMesh& mesh) noexcept {
        ObjectRegistry& registry = *env_.source;
        const ObjectHandle complex = Built(id);
        return !complex.IsNull() &&
               registry
                   .SetReference(registry.OwnerAccess(), asset, mesh.complexCollisionMesh, complex)
                   .IsOk();
    }

    // 앞에서 만든 텍스처로 슬롯 0을 민다.
    bool SetHeights(uint64 id, ObjectHandle asset, StaticMesh& mesh) noexcept {
        ObjectRegistry& registry = *env_.source;
        const ObjectAccessContext access = registry.OwnerAccess();
        const ObjectHandle heights = Built(id);
        if (heights.IsNull() || !registry.AddElement(access, asset, mesh.displacementMaps)) {
            return false;
        }

        mesh.virtualGeometry.enabled = true;
        mesh.virtualGeometry.trimRelativeError = 0.02f;
        MeshDisplacementMap& map = mesh.displacementMaps[0];
        map.magnitude = QuadPush;
        map.center = 0.0f;
        return registry
            .SetElementReference(access, asset, mesh.displacementMaps, 0, map.texture, heights)
            .IsOk();
    }

    AssetEnv& env_;
    MemoryFileSystem& files_;
    const char* folder_;
    Array<RootRef<Package>> packages_;
    Array<BuiltAsset> built_;
};

} // namespace rocks::test::spline_mesh_cook
