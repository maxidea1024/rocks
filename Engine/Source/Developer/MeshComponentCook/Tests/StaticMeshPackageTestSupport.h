#pragma once

#include "../../../Runtime/MeshSource/Tests/MeshSourceTestSupport.h"
#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <PhysicsAssets/SimpleCollision.h>
#include <stdio.h>

// 정적 메시 에디터 패키지를 메모리 프로젝트에 만드는 시험 도구다. 메시를 쿠킹하는 시험들이 쓴다
// (SplineMeshCookTestSupport.h, TerrainTools의 spline 메시 쿠킹 시험).
namespace rocks::test::spline_mesh_cook {

using namespace rocks::editor_set_test;

// 메시는 x 0–100, y 0–100의 사각형이다(BuildQuad). 충돌 상자는 그 위아래 5 cm다.
inline constexpr double QuadSide = 100.0;
inline constexpr double QuadBoxHalfHeight = 5.0;
// 정적 메시 패키지 하나의 내용이다.
struct SplineCookMesh {
    uint64 id = 0;
    // 복잡 충돌 메시다(앞에서 만든 것). 0이면 없다.
    uint64 complex = 0;
    // 충돌 LOD다.
    int32 lodForCollision = 0;
    // LOD마다 y 배율이다. 0이면 그 LOD가 없다.
    double scaleY[2] = {1.0, 0.0};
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

        const bool filled = WithBorrow<StaticMesh>(registry, asset, [&](StaticMesh& mesh) noexcept {
            return Fill(desc, quad, bulk, asset, mesh);
        });
        PackageWriteOptions options = EditorOptions();
        options.bulkSource = &bulk;
        const Array<uint8> bytes = Write(env_.allocator, registry, owner, options);
        const bool listed = built_.TryPushBack(BuiltMesh{desc.id, asset}).IsOk();
        char file[64];
        (void)snprintf(file, sizeof(file), "%sMesh%llu.rasset", folder_,
                       static_cast<unsigned long long>(desc.id));
        return listed && filled && !bytes.IsEmpty() && files_.AddFile(file, bytes.View());
    }

private:
    // 만든 메시다. 뒤의 메시가 복잡 충돌 메시로 찾는다.
    struct BuiltMesh {
        uint64 id = 0;
        ObjectHandle asset{};
    };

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

        return filled;
    }

    // 앞에서 만든 패키지의 메시를 복잡 충돌 메시로 단다.
    bool SetComplex(uint64 id, ObjectHandle asset, StaticMesh& mesh) noexcept {
        ObjectRegistry& registry = *env_.source;
        for (const BuiltMesh& mine : built_) {
            if (mine.id == id) {
                return registry
                    .SetReference(registry.OwnerAccess(), asset, mesh.complexCollisionMesh,
                                  mine.asset)
                    .IsOk();
            }
        }

        return false;
    }

    AssetEnv& env_;
    MemoryFileSystem& files_;
    const char* folder_;
    Array<RootRef<Package>> packages_;
    Array<BuiltMesh> built_;
};

} // namespace rocks::test::spline_mesh_cook
