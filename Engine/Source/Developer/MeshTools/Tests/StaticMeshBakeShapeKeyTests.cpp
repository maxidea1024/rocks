// 정적 메시 굽기 모양 키 시험이다(Docs/Design/Ignis 14.9.10절 "메시 모양 키" — IG4b1): 원본·빌드
// 설정·라이트맵 칸에 바뀌고, 모양을 바꾸지 않는 칸에는 바뀌지 않는다. 다른 에셋이라도 같은 모양이면
// 같은 키다.
#include "MeshToolsTestSupport.h"
#include "../../../Runtime/MeshSource/Tests/MeshSourceTestSupport.h"

#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshTools/StaticMeshBakeShapeKey.h>
#include <MeshTools/StaticMeshLodAdjustment.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectRegistryOptions.h>
#include <TargetProfiles/MeshLodGroup.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace static_mesh_bake_shape_key_tests_file {

namespace {

constexpr int32 NewResolution = 256;

// 메시 하나를 담은 에디터 패키지다(원본은 메모리 bulk).
struct ShapeKeyScene {
    ShapeKeyScene() noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          sourceBulk(allocator) {
        ready = RegisterMeshTypes(registration).IsOk() && names.Initialize().IsOk();
        RegistryOptions options;
        options.names = &names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{0x53484150ull, 1}, options);
        if (made) {
            editor = Move(made.Value());
        }

        ready = ready && editor.Get() != nullptr && Make(0, first) && Make(1, second);
    }

    ~ShapeKeyScene() noexcept {
        packages[0].Reset();
        packages[1].Reset();
        editor.Reset();
        CHECK(registration.Unregister());
    }

    // 사각형 원본 LOD 하나인 메시를 index 번 패키지에 만든다.
    bool Make(uint32 index, ObjectHandle& out) noexcept {
        const ObjectAccessContext access = editor->OwnerAccess();
        auto made = NewPackage(*editor, access, AssetId{Guid{0x53484150ull, index + 1}},
                               PackageKind::Editor);
        if (!made) {
            return false;
        }

        packages[index] = Move(made.Value());
        auto created = editor->NewObject<StaticMesh>(access, TypeIdOf<StaticMesh>(),
                                                     packages[index].Handle(), "");
        if (!created) {
            return false;
        }

        out = created.Value().Handle();
        return AddSource(out);
    }

    bool AddSource(ObjectHandle mesh) noexcept {
        MeshSource quad(allocator);
        if (!mesh_source_test::BuildQuad(quad)) {
            return false;
        }

        return Edit(mesh, [&](StaticMesh& value) noexcept {
            StaticMeshSourceLod lod(allocator);
            lod.hasSource = true;
            return quad.Store(sourceBulk, names, lod.source) &&
                   value.sourceLods.TryPushBack(Move(lod));
        });
    }

    template <class Fn>
    bool Edit(ObjectHandle mesh, Fn&& fn) noexcept {
        auto borrowed = editor->ResolveForWrite<StaticMesh>(editor->OwnerAccess(), mesh);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        return value && fn(*value.Value());
    }

    ContentHash Key(ObjectHandle mesh, const MeshLodGroup* group = nullptr) noexcept {
        ContentHash key;
        const bool computed = Edit(mesh, [&](StaticMesh& value) noexcept {
            auto made = ComputeStaticMeshBakeShapeKey(*editor, editor->OwnerAccess(), value,
                                                      StaticMeshLodAdjustment{group});
            if (made) {
                key = made.Value();
            }

            return static_cast<bool>(made);
        });
        CHECK(computed);
        return key;
    }

    ContentHash UvKey(ObjectHandle mesh) noexcept {
        ContentHash key;
        const bool computed = Edit(mesh, [&](StaticMesh& value) noexcept {
            auto made = ComputeStaticMeshLightmapUvKey(*editor, editor->OwnerAccess(), value,
                                                       StaticMeshLodAdjustment{});
            key = made ? made.Value() : ContentHash{};
            return static_cast<bool>(made);
        });
        CHECK(computed);
        return key;
    }

    // edit 뒤의 키가 앞과 같은지다.
    template <class Fn>
    bool KeepsKey(Fn&& edit) noexcept {
        const ContentHash before = Key(first);
        const bool edited = Edit(first, [&](StaticMesh& value) noexcept {
            edit(value);
            return true;
        });
        CHECK(edited);
        return Key(first) == before;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    MemoryBulkSource sourceBulk;
    UniquePtr<ObjectRegistry> editor;
    RootRef<Package> packages[2];
    ObjectHandle first{};
    ObjectHandle second{};
    bool ready = false;
};

} // namespace

// 구운 자리가 맞는지는 해상도와 좌표 번호에 닿지 않는다.
TEST(StaticMeshBakeShapeKey_UvKeyIgnoresResolution) {
    ShapeKeyScene scene;
    REQUIRE(scene.ready);
    const ContentHash first = scene.UvKey(scene.first);
    CHECK((!(first == ContentHash{}) && first == scene.UvKey(scene.second)));
    REQUIRE(scene.Edit(scene.first, [](StaticMesh& mesh) noexcept {
        mesh.lightMapResolution = NewResolution;
        mesh.lightMapCoordinateIndex = 1;
        // 정점과 UV에 닿지 않는 빌드 설정이다.
        MeshBuildSettings& build = mesh.sourceLods[0].build;
        build.distanceFieldResolutionScale = 2.0f;
        build.generateDistanceFieldAsIfTwoSided = true;
        build.maxRadiaMeshCards = 4;
        build.buildReversedIndexBuffer = false;
        build.useHighPrecisionTangentBasis = true;
        build.supportFaceRemap = true;
        return true;
    }));
    CHECK(scene.UvKey(scene.first) == first);
    CHECK(!(scene.Key(scene.first) == scene.Key(scene.second)));

    REQUIRE(scene.Edit(scene.first, [](StaticMesh& mesh) noexcept {
        mesh.sourceLods[0].build.minLightmapResolution = NewResolution;
        return true;
    }));
    CHECK(!(scene.UvKey(scene.first) == first));
}

TEST(StaticMeshBakeShapeKey_Values) {
    ShapeKeyScene scene;
    REQUIRE(scene.ready);
    CHECK(!(scene.Key(scene.first) == ContentHash{}));
    CHECK(scene.Key(scene.first) == scene.Key(scene.second));

    // 라이트맵이 맞는지에 닿는 값이다.
    CHECK(!scene.KeepsKey(
        [](StaticMesh& mesh) noexcept { mesh.lightMapResolution = NewResolution; }));
    CHECK(!scene.KeepsKey([](StaticMesh& mesh) noexcept { mesh.lightMapCoordinateIndex = 1; }));
    CHECK(!scene.KeepsKey([](StaticMesh& mesh) noexcept {
        mesh.sourceLods[0].build.minLightmapResolution = NewResolution;
    }));
    CHECK(!scene.KeepsKey([](StaticMesh& mesh) noexcept {
        mesh.sourceLods[0].build.buildScale = Vec3d(1.0, 1.0, 2.0);
    }));
    const ContentHash oneLod = scene.Key(scene.first);
    REQUIRE(scene.AddSource(scene.first));
    CHECK(!(scene.Key(scene.first) == oneLod));

    // 축소 설정은 줄이는 LOD에서만 모양이다.
    CHECK(scene.KeepsKey(
        [](StaticMesh& mesh) noexcept { mesh.sourceLods[1].reduction.weldingThreshold = 0.5f; }));
    CHECK(!scene.KeepsKey(
        [](StaticMesh& mesh) noexcept { mesh.sourceLods[1].reduction.percentTriangles = 0.5f; }));
    CHECK(!scene.KeepsKey(
        [](StaticMesh& mesh) noexcept { mesh.sourceLods[1].reduction.weldingThreshold = 1.0f; }));

    // 슬롯과 section 정보는 모양이 아니다.
    const ContentHash before = scene.Key(scene.first);
    const ObjectAccessContext access = scene.editor->OwnerAccess();
    const bool slotted = scene.Edit(scene.first, [&](StaticMesh& mesh) noexcept {
        return static_cast<bool>(scene.editor->AddElement(access, scene.first, mesh.materialSlots));
    });
    REQUIRE(slotted);
    CHECK(scene.Key(scene.first) == before);
    CHECK(scene.KeepsKey([](StaticMesh& mesh) noexcept {
        MeshSectionInfoEntry entry;
        entry.info.castShadow = false;
        CHECK(mesh.sectionInfo.TryPushBack(entry));
    }));
}

// LOD 그룹의 보정이 LOD를 줄이거나 줄이는 정도를 바꾸면 키가 바뀐다. 모양을 바꾸지 않는 보정과
// 기본값은 상관없다.
TEST(StaticMeshBakeShapeKey_LodGroup) {
    ShapeKeyScene scene;
    REQUIRE(scene.ready);
    const ContentHash plain = scene.Key(scene.first);
    MeshLodGroup group(scene.allocator);
    group.lodCount = 4;
    group.basePercentTriangles = 0.5f;
    group.pixelErrorBias = 4.0f;
    CHECK(scene.Key(scene.first, &group) == plain);
    group.basePercentTrianglesScale = 0.5f;
    const ContentHash half = scene.Key(scene.first, &group);
    CHECK(!(half == plain));
    group.basePercentTrianglesScale = 0.25f;
    const ContentHash quarter = scene.Key(scene.first, &group);
    CHECK(!(quarter == plain) && !(quarter == half));
}

} // namespace static_mesh_bake_shape_key_tests_file
