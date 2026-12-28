// 굽기 LOD 빌드와 LOD 공유 UV 대조 시험이다(Docs/Design/Ignis 14.8.4·14.8.7절 IG3d): 쿠킹과 같은
// LOD 입력 선택(원본 없는 LOD는 기준 LOD에서 만들기), half UV 반올림(useFullPrecisionUVs 거짓), 쓸
// LOD 없음 거부, CompareSharedLodLightmapUvs의 같음·2% 비틀기·0.5% 비틀기와 인자 오류.
#include "MeshToolsTestSupport.h"
#include "../../../Runtime/MeshSource/Tests/MeshSourceTestSupport.h"

#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <Core/Math/Float16.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <MeshTools/LightmapUvLodCompare.h>
#include <MeshTools/StaticMeshBakeLods.h>
#include <MeshTools/StaticMeshLodAdjustment.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectRegistryOptions.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace static_mesh_bake_lods_tests_file {

namespace {

// Mesh 타입을 등록한 에디터 Registry와 정적 메시 하나를 담은 에디터 패키지다(원본 bulk는 메모리).
struct BakeLodScene {
    BakeLodScene() noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          sourceBulk(allocator) {
        ready = RegisterMeshTypes(registration).IsOk() && names.Initialize().IsOk();
        RegistryOptions options;
        options.names = &names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{0x42414b45ull, 1}, options);
        if (made) {
            editor = Move(made.Value());
        }

        ready = ready && editor.Get() != nullptr;
    }

    ~BakeLodScene() noexcept {
        package.Reset();
        editor.Reset();
        CHECK(registration.Unregister());
    }

    // 사각형 원본 LOD lodCount개의 정적 메시를 만든다. uvScale > 0이면 평면 UV 채널 하나를 둔다.
    bool Make(uint32 lodCount, float uvScale) noexcept {
        const ObjectAccessContext access = editor->OwnerAccess();
        auto made =
            NewPackage(*editor, access, AssetId{Guid{0x42414b45ull, 1}}, PackageKind::Editor);
        if (!made) {
            return false;
        }

        package = Move(made.Value());
        auto created =
            editor->NewObject<StaticMesh>(access, TypeIdOf<StaticMesh>(), package.Handle(), "");
        if (!created) {
            return false;
        }

        mesh = created.Value().Handle();
        MeshSource quad(allocator);
        if (!mesh_source_test::BuildQuad(quad)) {
            return false;
        }

        if (uvScale > 0.0f && mesh_tools_test::PlanarUvs(quad, uvScale) == MeshNoAttribute) {
            return false;
        }

        return Edit([&](StaticMesh& value) noexcept {
            if (!editor->AddElement(access, mesh, value.materialSlots)) {
                return false;
            }

            for (uint32 index = 0; index < lodCount; ++index) {
                StaticMeshSourceLod lod(allocator);
                lod.hasSource = true;
                if (!quad.Store(sourceBulk, names, lod.source) ||
                    !value.sourceLods.TryPushBack(Move(lod))) {
                    return false;
                }
            }

            return true;
        });
    }

    template <class Fn>
    bool Edit(Fn&& fn) noexcept {
        auto borrowed = editor->ResolveForWrite<StaticMesh>(editor->OwnerAccess(), mesh);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        return value && fn(*value.Value());
    }

    // 굽기 LOD를 빌드한다.
    ErrorCode Build(Array<StaticMeshBuildResult>& lods) noexcept {
        ErrorCode error = ErrorCode::None;
        const bool visited = Edit([&](StaticMesh& value) noexcept {
            auto built = BuildStaticMeshBakeLods(value, sourceBulk, names, {}, lods);
            error = built ? ErrorCode::None : built.Error();
            return true;
        });
        return visited ? error : ErrorCode::NotFound;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    MemoryBulkSource sourceBulk;
    UniquePtr<ObjectRegistry> editor;
    RootRef<Package> package;
    ObjectHandle mesh{};
    bool ready = false;
};

// n × n 정점 평면 격자 LOD다(한 변 100 cm, UV 채널 하나 = 위치 / 100).
StaticMeshBuildResult GridLod(Allocator& allocator, uint32 n) noexcept {
    StaticMeshBuildResult lod(allocator);
    lod.texCoordChannels = 1;
    const float step = 100.0f / static_cast<float>(n - 1);
    for (uint32 y = 0; y < n; ++y) {
        for (uint32 x = 0; x < n; ++x) {
            const Vec3 position(static_cast<float>(x) * step, static_cast<float>(y) * step, 0.0f);
            CHECK(lod.positions.TryPushBack(position).IsOk());
            CHECK(lod.texCoords.TryPushBack(Vec2(position.x / 100.0f, position.y / 100.0f)).IsOk());
        }
    }

    for (uint32 y = 0; y + 1 < n; ++y) {
        for (uint32 x = 0; x + 1 < n; ++x) {
            const uint32 a = y * n + x;
            const uint32 corners[6] = {a, a + 1, a + n + 1, a, a + n + 1, a + n};
            for (const uint32 corner : corners) {
                CHECK(lod.indices.TryPushBack(corner).IsOk());
            }
        }
    }

    return lod;
}

} // namespace

// 14.8.4절: 굽기 LOD는 쿠킹과 같은 입력 선택이다 — 만들 수 없는 LOD를 빼고 쿠킹 LOD 순서로 담는다.
TEST(StaticMeshBakeLods_FollowCookLodSelection) {
    BakeLodScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(3, 0.0f));
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.sourceLods[1].hasSource = false;
        return true;
    }));
    Array<StaticMeshBuildResult> lods(scene.allocator);
    REQUIRE(scene.Build(lods) == ErrorCode::None);
    // 원본 없는 LOD 1은 LOD 0의 사본이다.
    REQUIRE(lods.Size() == 3);
    CHECK(lods[0].VertexCount() == 4 && lods[1].VertexCount() == 4 && lods[2].VertexCount() == 4);
    CHECK(lods[0].indices.Size() == 6 && lods[1].indices.Size() == 6);

    // LOD 0과 그것을 줄일 LOD 1을 뺀다.
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.sourceLods[0].hasSource = false;
        return true;
    }));
    REQUIRE(scene.Build(lods) == ErrorCode::None);
    CHECK(lods.Size() == 1);

    // 쓸 LOD가 없으면 InvalidArgument이고 out은 그대로다.
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        for (StaticMeshSourceLod& lod : value.sourceLods) {
            lod.hasSource = false;
        }

        return true;
    }));
    CHECK(scene.Build(lods) == ErrorCode::InvalidArgument);
    CHECK(lods.Size() == 1);
}

// 14.8.4절: useFullPrecisionUVs 거짓이면 UV가 half 반올림 값이다(쿠킹 저장과 같다).
TEST(StaticMeshBakeLods_HalfPrecisionUvs) {
    BakeLodScene scene;
    REQUIRE(scene.ready);
    // 100 / 0.3337 같은 값은 half로 정확히 나타낼 수 없다.
    REQUIRE(scene.Make(1, 0.3337f));
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.sourceLods[0].build.useFullPrecisionUVs = true;
        return true;
    }));
    Array<StaticMeshBuildResult> full(scene.allocator);
    REQUIRE(scene.Build(full) == ErrorCode::None);
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.sourceLods[0].build.useFullPrecisionUVs = false;
        return true;
    }));
    Array<StaticMeshBuildResult> half(scene.allocator);
    REQUIRE(scene.Build(half) == ErrorCode::None);
    REQUIRE(full.Size() == 1 && half.Size() == 1);
    REQUIRE(full[0].texCoords.Size() == half[0].texCoords.Size());
    REQUIRE(!full[0].texCoords.IsEmpty());
    bool changed = false;
    for (usize index = 0; index < full[0].texCoords.Size(); ++index) {
        const Vec2 exact = full[0].texCoords[index];
        const Vec2 rounded(Float16::FromFloat(exact.x).ToFloat(),
                           Float16::FromFloat(exact.y).ToFloat());
        CHECK(half[0].texCoords[index] == rounded);
        changed = changed || !(rounded == exact);
    }

    CHECK(changed);
}

// 14.8.7절: 같은 UV면 거짓, 정점 2%를 3 texel 비틀면 참, 0.5%만 비틀면 거짓이다.
TEST(StaticMeshBakeLods_SharedLodUvComparison) {
    SystemAllocator allocator;
    constexpr uint32 Side = 21;
    constexpr int32 Resolution = 64;
    const StaticMeshBuildResult lod0 = GridLod(allocator, Side);
    StaticMeshBuildResult same = GridLod(allocator, Side);
    auto equal = CompareSharedLodLightmapUvs(lod0, same, 0, Resolution);
    REQUIRE(equal);
    CHECK(!equal.Value());

    // 441 정점의 2%를 넘는 9개, 0.5%보다 적은 2개를 3 texel 옮긴다.
    const float shift = 3.0f / static_cast<float>(Resolution);
    const auto twisted = [&](uint32 count) noexcept {
        StaticMeshBuildResult lodK = GridLod(allocator, Side);
        for (uint32 index = 0; index < count; ++index) {
            lodK.texCoords[index * 37].x += shift;
        }

        auto compared = CompareSharedLodLightmapUvs(lod0, lodK, 0, Resolution);
        CHECK(compared);
        return compared && compared.Value();
    };
    CHECK(twisted(9));
    CHECK(!twisted(2));

    // 다른 위치의 정점(격자 가운데를 지나는 축소 LOD)도 가장 가까운 표면 점으로 대조한다.
    StaticMeshBuildResult coarse = GridLod(allocator, 3);
    auto coarseEqual = CompareSharedLodLightmapUvs(lod0, coarse, 0, Resolution);
    REQUIRE(coarseEqual);
    CHECK(!coarseEqual.Value());

    // 인자 오류: 해상도 0, 채널 밖, 삼각형 없는 lod0.
    CHECK(CompareSharedLodLightmapUvs(lod0, same, 0, 0).Error() == ErrorCode::InvalidArgument);
    CHECK(CompareSharedLodLightmapUvs(lod0, same, 1, Resolution).Error() ==
          ErrorCode::InvalidArgument);
    StaticMeshBuildResult empty(allocator);
    empty.texCoordChannels = 1;
    CHECK(CompareSharedLodLightmapUvs(empty, same, 0, Resolution).Error() ==
          ErrorCode::InvalidArgument);
}

// UV 이음매의 정점은 여러 면에 똑같이 가깝다. 자기 면의 UV와 맞으면 불일치가 아니고, 어느 면과도
// 맞지 않으면 불일치다. 앞면과 뒷면이 겹친 판이라 모든 정점이 이음매와 같다.
TEST(StaticMeshBakeLods_SharedLodUvComparisonAtSeams) {
    SystemAllocator allocator;
    constexpr uint32 Side = 21;
    constexpr int32 Resolution = 64;
    const auto twoSided = [&]() noexcept {
        StaticMeshBuildResult lod = GridLod(allocator, Side);
        const uint32 vertices = lod.VertexCount();
        const usize corners = lod.indices.Size();
        for (Vec2& uv : lod.texCoords) {
            uv.x *= 0.5f;
        }

        for (uint32 vertex = 0; vertex < vertices; ++vertex) {
            const Vec3 position = lod.positions[vertex];
            const Vec2 uv = lod.texCoords[vertex];
            CHECK(lod.positions.TryPushBack(position).IsOk());
            CHECK(lod.texCoords.TryPushBack(Vec2(uv.x + 0.5f, uv.y)).IsOk());
        }

        for (usize corner = 0; corner < corners; ++corner) {
            const uint32 vertex = lod.indices[corner] + vertices;
            CHECK(lod.indices.TryPushBack(vertex).IsOk());
        }

        return lod;
    };

    const StaticMeshBuildResult lod0 = twoSided();
    StaticMeshBuildResult lodK = twoSided();
    auto equal = CompareSharedLodLightmapUvs(lod0, lodK, 0, Resolution);
    REQUIRE(equal);
    CHECK(!equal.Value());

    // 882 정점의 1%를 넘는 18개를 어느 면의 것도 아닌 UV로 옮긴다.
    constexpr uint32 Moved = 18;
    for (uint32 index = 0; index < Moved; ++index) {
        lodK.texCoords[index * 37].y += 3.0f / static_cast<float>(Resolution);
    }

    auto moved = CompareSharedLodLightmapUvs(lod0, lodK, 0, Resolution);
    REQUIRE(moved);
    CHECK(moved.Value());
}

} // namespace static_mesh_bake_lods_tests_file
