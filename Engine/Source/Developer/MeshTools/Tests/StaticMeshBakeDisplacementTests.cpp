#include "MeshToolsTestSupport.h"
#include "StaticMeshCookScene.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <Core/Math/Float16.h>
#include <MeshTools/StaticMeshBakeDisplacement.h>
#include <MeshTools/StaticMeshBakeInput.h>
#include <MeshTools/StaticMeshBakeLods.h>
#include <MeshTools/StaticMeshBakeShapeKey.h>
#include <MeshTools/StaticMeshLodAdjustment.h>
#include <MeshTools/StaticMeshPacking.h>
#include <MeshTools/StaticMeshVertexOrder.h>
#include <Platform/Memory.h>
#include <Task/WorkerScheduler.h>

// 높이 그림으로 미는 보통 메시의 굽기 모양이다(Docs/Design/Ignis 14.8.10절): 쿠킹한 LOD와의 대조,
// 읽기와 빌드 나누기, 모양 키, 오류.
using namespace rocks;
namespace static_mesh_bake_displacement_tests_file {

using namespace rocks::test::static_mesh_cook_test;

namespace {

constexpr float Radius = 50.0f;
constexpr uint32 Segments = 48;
constexpr uint32 Rings = 24;
constexpr uint32 SphereTriangles = Segments * (Rings - 1) * 2;
constexpr uint32 MapWidth = 32;
constexpr uint32 MapHeight = 16;
constexpr float Magnitude = 4.0f;
constexpr float Center = 0.5f;
constexpr uint64 HeightOffset = 100;

bool AddSphere(CookScene& scene, StaticMeshSourceLod& lod) noexcept {
    MeshSource sphere(scene.allocator);
    lod.hasSource = true;
    return mesh_tools_test::BuildUvSphere(sphere, Radius, Segments, Rings) &&
           sphere.Store(scene.sourceBulk, scene.names, lod.source).IsOk();
}

// 울퉁불퉁한 높이다. 양쪽 끝의 열이 같아 구의 이음매에서도 값이 이어진다.
bool FillHeights(Array<float>& out) noexcept {
    for (uint32 y = 0; y < MapHeight; ++y) {
        for (uint32 x = 0; x < MapWidth; ++x) {
            const bool low = x != 0 && x + 1 != MapWidth && ((x / 4 + y / 4) & 1) != 0;
            if (!out.TryPushBack(low ? 0.0f : 1.0f)) {
                return false;
            }
        }
    }

    return true;
}

// 높이 그림으로 미는 구 하나다. 대체 메시는 원본보다 훨씬 거칠다.
bool MakeDisplaced(CookScene& scene, uint64 id) noexcept {
    Array<float> heights(scene.allocator);
    scene.profile.polyte = true;
    return scene.Make(id) && FillHeights(heights) &&
           scene.MakeHeightTexture(id + HeightOffset, MapWidth, MapHeight, heights.View()) &&
           scene.Edit([&](StaticMesh& value) noexcept {
               value.virtualGeometry.enabled = true;
               value.virtualGeometry.trimRelativeError = 0.02f;
               return AddSphere(scene, value.sourceLods[0]);
           }) &&
           scene.SetDisplacement(0, scene.otherTexture, Magnitude, Center);
}

// 높이 그림의 원본은 읽은 목록에 있는 것만 주는 원본이다.
class SceneBulks final : public PackageBulkSource {
public:
    SceneBulks(CookScene& scene, const StaticMeshBakeInput& input,
               const StaticMeshBakeDisplacement& displacement) noexcept
        : scene_(scene), own_(scene.allocator), heights_(scene.allocator) {
        CHECK(input.ListBulks(own_));
        CHECK(displacement.ListBulks(heights_));
    }

    Result<Span<const uint8>> ReadBulk(const BulkDataRef& ref) noexcept override {
        for (const BulkDataRef& bulk : own_) {
            if (bulk == ref) {
                return scene_.sourceBulk.ReadBulk(ref);
            }
        }

        for (const StaticMeshBakeBulk& bulk : heights_) {
            if (bulk.ref == ref && bulk.package == scene_.otherAsset) {
                return scene_.otherBulk.ReadBulk(ref);
            }
        }

        return Result<Span<const uint8>>::Failure(ErrorCode::NotFound);
    }

private:
    CookScene& scene_;
    Array<BulkDataRef> own_;
    Array<StaticMeshBakeBulk> heights_;
};

struct ReadResult {
    explicit ReadResult(Allocator& allocator) noexcept
        : displacement(allocator), input(allocator), dependencies(allocator) {
    }

    StaticMeshBakeDisplacement displacement;
    StaticMeshBakeInput input;
    Array<AssetId> dependencies;
    AssetDiagnostic failure;
    ErrorCode error = ErrorCode::None;
};

bool ReadHeights(CookScene& scene, ReadResult& out, bool opens = true) noexcept {
    CookOut diagnostics(scene.allocator);
    SceneDependencies opener(scene);
    CookContext context = scene.MakeContext(diagnostics, opens ? &opener : nullptr);
    auto read =
        ReadStaticMeshBakeDisplacement(context, scene.mesh, out.displacement, out.dependencies);
    CHECK(diagnostics.warnings.IsEmpty());
    out.failure = diagnostics.failure;
    out.error = read ? ErrorCode::None : read.Error();
    return read.IsOk();
}

bool Read(CookScene& scene, ReadResult& out) noexcept {
    return ReadHeights(scene, out) && scene.Edit([&](StaticMesh& value) noexcept {
        return ReadStaticMeshBakeInput(value, scene.names, {}, out.input, &out.displacement).IsOk();
    });
}

ContentHash KeyOf(CookScene& scene) noexcept {
    ReadResult read(scene.allocator);
    ContentHash key;
    CHECK(ReadHeights(scene, read));
    CHECK(scene.Edit([&](StaticMesh& value) noexcept {
        auto made = ComputeStaticMeshBakeShapeKey(*scene.editor, scene.EditorAccess(), value, {},
                                                  &read.displacement);
        key = made ? made.Value() : ContentHash{};
        return made.IsOk();
    }));
    return key;
}

template <typename T>
bool Same(const Array<T>& left, const Array<T>& right) noexcept {
    return left.Size() == right.Size() &&
           (left.IsEmpty() ||
            platform::MemoryEquals(left.Data(), right.Data(), left.Size() * sizeof(T)));
}

bool Same(const Array<StaticMeshBuildResult>& left,
          const Array<StaticMeshBuildResult>& right) noexcept {
    bool same = left.Size() == right.Size();
    for (usize lod = 0; same && lod < left.Size(); ++lod) {
        const StaticMeshBuildResult& a = left[lod];
        const StaticMeshBuildResult& b = right[lod];
        same = Same(a.positions, b.positions) && Same(a.normals, b.normals) &&
               Same(a.tangents, b.tangents) && Same(a.texCoords, b.texCoords) &&
               Same(a.indices, b.indices) && a.bounds.boxMin == b.bounds.boxMin &&
               a.bounds.boxMax == b.bounds.boxMax && a.bounds.sphereRadius == b.bounds.sphereRadius;
    }

    return same;
}

bool Build(CookScene& scene, const ReadResult& read, Array<StaticMeshBuildResult>& out,
           const StaticMeshBakeBuildOptions& options = {}) noexcept {
    SceneBulks bulks(scene, read.input, read.displacement);
    return BuildStaticMeshBakeLods(read.input, bulks, scene.names, out, options).IsOk();
}

// 굽기 LOD를 쿠킹처럼 차례를 바꿔 담으면 쿠킹한 LOD의 덩어리와 bit까지 같은지다.
bool MatchesCooked(CookScene& scene, const Package& package, const StaticMeshRenderLod& cooked,
                   StaticMeshBuildResult& lod, const MeshBuildSettings& settings) noexcept {
    Array<uint8> bytes(scene.allocator);
    StaticMeshRenderLod packed(scene.allocator);
    auto expected = package.BulkBytes(cooked.data);
    return expected && OptimizeStaticMeshOrder(lod, scene.allocator) &&
           PackStaticMeshLod(lod, settings, {}, MeshColorFormat::Bgra8Unorm, bytes, packed) &&
           bytes.Size() == expected.Value().Size() &&
           platform::MemoryEquals(bytes.Data(), expected.Value().Data(), bytes.Size());
}

uint32 TriangleCount(const StaticMeshRenderLod& lod) noexcept {
    uint32 count = 0;
    for (const MeshRenderSection& section : lod.sections) {
        count += section.triangleCount;
    }

    return count;
}

bool AddReduced(CookScene& scene, StaticMesh& value, int32 baseLod, bool hasSource) noexcept {
    StaticMeshSourceLod lod(scene.allocator);
    lod.reduction.percentTriangles = 0.5f;
    lod.reduction.baseLod = baseLod;
    return (!hasSource || AddSphere(scene, lod)) && value.sourceLods.TryPushBack(Move(lod)).IsOk();
}

const StaticMesh* Cook(CookScene& scene, CookOut& out, Loaded& loaded) noexcept {
    StaticMeshCookProcessor processor;
    SceneDependencies opener(scene);
    return scene.Cook(processor, out, nullptr, false, &opener) &&
                   scene.Load(out.sink.Bytes(), loaded)
               ? scene.LoadedMesh(loaded)
               : nullptr;
}

} // namespace

// LOD 0은 쿠킹한 Polyte의 가장 자세한 단계이고 뒤 LOD는 쿠킹한 것과 같다: LOD 0을 줄인 것, 그것을
// 또 줄인 것, 밀지 않는 제 원본, 원본이 있지만 LOD 0을 줄이는 것.
TEST(StaticMeshBakeDisplacement_MatchesTheCook) {
    CookScene scene;
    REQUIRE((scene.ready && MakeDisplaced(scene, 200)));
    REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
        StaticMeshSourceLod own(scene.allocator);
        return AddReduced(scene, value, 0, false) && AddReduced(scene, value, 1, false) &&
               AddSphere(scene, own) && value.sourceLods.TryPushBack(Move(own)).IsOk() &&
               AddReduced(scene, value, 0, true);
    }));
    CookOut out(scene.allocator);
    Loaded loaded;
    const StaticMesh* mesh = Cook(scene, out, loaded);
    REQUIRE((mesh != nullptr && mesh->polyte.IsPresent()));
    const Package* package = scene.LoadedPackage(loaded);
    REQUIRE((package != nullptr && mesh->renderData.lods.Size() == 5));

    ReadResult read(scene.allocator);
    REQUIRE(Read(scene, read));
    CHECK((read.dependencies.Size() == 1 && read.dependencies[0] == scene.otherAsset));
    Array<StaticMeshBuildResult> lods(scene.allocator);
    StaticMeshBuildResult base(scene.allocator);
    StaticMeshBakeBuildOptions options;
    options.reductionBase = &base;
    REQUIRE(Build(scene, read, lods, options));
    REQUIRE(lods.Size() == 5);
    const usize finest = lods[0].indices.Size() / 3;
    CHECK(finest == mesh->polyte.triangleCount);
    CHECK((finest > SphereTriangles && finest > TriangleCount(mesh->renderData.lods[0])));
    CHECK(base.indices.Size() / 3 == TriangleCount(mesh->renderData.lods[0]));
    CHECK((lods[0].bounds.boxMin == mesh->renderData.box.min &&
           lods[0].bounds.boxMax == mesh->renderData.box.max));
    CHECK(lods[0].bounds.sphereRadius == mesh->renderData.sphereRadius);
    CHECK(lods[3].indices.Size() / 3 == SphereTriangles);
    REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
        for (usize lod = 1; lod < lods.Size(); ++lod) {
            CHECK(MatchesCooked(scene, *package, mesh->renderData.lods[lod], lods[lod],
                                value.sourceLods[lod].build));
        }

        return true;
    }));
}

// 읽은 뒤에는 메시와 텍스처가 바뀌어도 같고, scheduler가 있어도 같다. 줄이는 LOD가 없으면 대체
// 메시를 주지 않는다.
TEST(StaticMeshBakeDisplacement_BuildsAfterTheMeshChanges) {
    CookScene scene;
    REQUIRE((scene.ready && MakeDisplaced(scene, 201)));
    ReadResult read(scene.allocator);
    REQUIRE(Read(scene, read));
    Array<StaticMeshBuildResult> before(scene.allocator);
    REQUIRE(Build(scene, read, before));
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.sourceLods.Clear();
        value.virtualGeometry = VirtualGeometrySettings{};
        return true;
    }));
    REQUIRE(scene.EditTexture([](Texture2D& value) noexcept {
        value.source = TextureSource{};
        return true;
    }));
    WorkerScheduler scheduler(scene.allocator);
    REQUIRE(scheduler.Start({.workerCount = 2}));
    StaticMeshBuildResult base(scene.allocator);
    StaticMeshBakeBuildOptions options;
    options.scheduler = &scheduler;
    options.scratch = &scene.allocator;
    options.reductionBase = &base;
    Array<StaticMeshBuildResult> after(scene.allocator);
    REQUIRE(Build(scene, read, after, options));
    CHECK((before[0].indices.Size() / 3 > SphereTriangles && Same(before, after)));
    CHECK(base.indices.IsEmpty());
}

// 라이트맵 UV는 밀기 전에 만들어 보간한다. 그 채널로 밀 수도 있다. LOD 0의 UV는 반올림하지 않는다.
TEST(StaticMeshBakeDisplacement_KeepsLightmapUvs) {
    CookScene scene;
    REQUIRE((scene.ready && MakeDisplaced(scene, 202)));
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.sourceLods[0].build.generateLightmapUVs = true;
        value.sourceLods[0].build.srcLightmapIndex = 0;
        value.sourceLods[0].build.dstLightmapIndex = 1;
        value.virtualGeometry.displacementUvChannel = 1;
        return true;
    }));
    ReadResult read(scene.allocator);
    REQUIRE(Read(scene, read));
    Array<StaticMeshBuildResult> lods(scene.allocator);
    REQUIRE(Build(scene, read, lods));
    const StaticMeshBuildResult& lod = lods[0];
    CHECK((lod.texCoordChannels == 2 && lod.indices.Size() / 3 > SphereTriangles));
    CHECK(lod.texCoords.Size() == lod.positions.Size() * 2);
    bool isRounded = true;
    for (const Vec2& uv : lod.texCoords) {
        isRounded = isRounded && uv.x == Float16::FromFloat(uv.x).ToFloat();
    }

    CHECK(!isRounded);
}

// 계층을 만들 수 없는 메시는 쿠킹처럼 밀기 전 모양과 그 상자다. 높이 그림을 쓰는 섹션이 없어도
// 같다.
TEST(StaticMeshBakeDisplacement_KeepsTheMeshWithoutThePolyte) {
    CookScene scene;
    REQUIRE((scene.ready && MakeDisplaced(scene, 203)));
    constexpr double HugeScale = 1.0e13;
    REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
        value.sourceLods[0].build.buildScale = Vec3d(HugeScale, HugeScale, HugeScale);
        return true;
    }));
    CookOut out(scene.allocator);
    Loaded loaded;
    const StaticMesh* mesh = Cook(scene, out, loaded);
    REQUIRE((mesh != nullptr && !mesh->polyte.IsPresent()));
    ReadResult read(scene.allocator);
    REQUIRE(Read(scene, read));
    Array<StaticMeshBuildResult> lods(scene.allocator);
    REQUIRE(Build(scene, read, lods));
    CHECK(lods[0].indices.Size() / 3 == SphereTriangles);
    CHECK(lods[0].bounds.boxMax == mesh->renderData.box.max);

    REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
        value.sourceLods[0].build.buildScale = Vec3d::One();
        return scene.editor->AddElement(scene.EditorAccess(), scene.mesh, value.materialSlots)
            .IsOk();
    }));
    REQUIRE((scene.SetDisplacement(1, scene.otherTexture, Magnitude, Center) &&
             scene.SetDisplacement(0, ObjectHandle{}, Magnitude, Center)));
    ReadResult unused(scene.allocator);
    REQUIRE((Read(scene, unused) && !unused.displacement.IsEmpty()));
    REQUIRE(Build(scene, unused, lods));
    CHECK(lods[0].indices.Size() / 3 == SphereTriangles);
}

// 미는 메시에 높이 그림을 주지 않으면 밀기 전 모양이나 그 키를 주지 않는다. 밀지 않는 메시는 높이
// 그림과 관계없다.
TEST(StaticMeshBakeDisplacement_NeedsTheMaps) {
    CookScene scene;
    REQUIRE((scene.ready && MakeDisplaced(scene, 204)));
    const StaticMeshBakeDisplacement empty(scene.allocator);
    StaticMeshBakeInput input(scene.allocator);
    Array<StaticMeshBuildResult> lods(scene.allocator);
    ContentHash plain;
    REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
        for (const StaticMeshBakeDisplacement* missing :
             {static_cast<const StaticMeshBakeDisplacement*>(nullptr), &empty}) {
            CHECK(ReadStaticMeshBakeInput(value, scene.names, {}, input, missing).Error() ==
                  ErrorCode::InvalidArgument);
            auto key = ComputeStaticMeshBakeShapeKey(*scene.editor, scene.EditorAccess(), value, {},
                                                     missing);
            CHECK((!key && key.Error() == ErrorCode::InvalidArgument));
        }

        CHECK(BuildStaticMeshBakeLods(value, scene.sourceBulk, scene.names, {}, lods).Error() ==
              ErrorCode::Unsupported);
        value.virtualGeometry.enabled = false;
        auto key = ComputeStaticMeshBakeShapeKey(*scene.editor, scene.EditorAccess(), value, {});
        plain = key ? key.Value() : ContentHash{};
        return key && ReadStaticMeshBakeInput(value, scene.names, {}, input) &&
               BuildStaticMeshBakeLods(value, scene.sourceBulk, scene.names, {}, lods);
    }));
    CHECK(lods[0].indices.Size() / 3 == SphereTriangles);
    // 끈 메시는 텍스처를 열지 않는다.
    ReadResult read(scene.allocator);
    REQUIRE(ReadHeights(scene, read, false));
    CHECK((read.displacement.IsEmpty() && read.dependencies.IsEmpty()));
    CHECK(KeyOf(scene) == plain);
}

// 민 모양을 바꾸는 값마다 키가 달라지고 되돌리면 같다. 정밀도에는 그대로이고, 대체 메시의 설정은
// LOD 0을 줄이는 LOD가 있을 때만 든다.
TEST(StaticMeshBakeDisplacement_ShapeKey) {
    CookScene scene;
    REQUIRE((scene.ready && MakeDisplaced(scene, 205)));
    ContentHash first = KeyOf(scene);
    CHECK(first != ContentHash{});
    using Change = void (*)(StaticMesh&) noexcept;
    const auto changes = [&](Change change, Change undo) noexcept {
        const auto apply = [&](Change edit) noexcept {
            CHECK(scene.Edit([&](StaticMesh& value) noexcept {
                edit(value);
                return true;
            }));
        };
        apply(change);
        const ContentHash changed = KeyOf(scene);
        apply(undo);
        CHECK(KeyOf(scene) == first);
        return changed != first;
    };
    const Change fallback[] = {
        [](StaticMesh& value) noexcept { value.virtualGeometry.fallbackRelativeError = 3.0f; },
        [](StaticMesh& value) noexcept { value.virtualGeometry.fallbackRelativeError = 1.0f; }};
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.virtualGeometry.fallbackRelativeError = 1.0f;
        return true;
    }));
    CHECK(changes(
        [](StaticMesh& value) noexcept { value.displacementMaps[0].magnitude = 3.0f; },
        [](StaticMesh& value) noexcept { value.displacementMaps[0].magnitude = Magnitude; }));
    CHECK(changes([](StaticMesh& value) noexcept { value.displacementMaps[0].center = 0.0f; },
                  [](StaticMesh& value) noexcept { value.displacementMaps[0].center = Center; }));
    CHECK(changes(
        [](StaticMesh& value) noexcept { value.virtualGeometry.trimRelativeError = 0.03f; },
        [](StaticMesh& value) noexcept { value.virtualGeometry.trimRelativeError = 0.02f; }));
    CHECK(changes(
        [](StaticMesh& value) noexcept { value.virtualGeometry.displacementUvChannel = 1; },
        [](StaticMesh& value) noexcept { value.virtualGeometry.displacementUvChannel = 0; }));
    CHECK(changes(
        [](StaticMesh& value) noexcept { value.virtualGeometry.keepPercentTriangles = 0.5f; },
        [](StaticMesh& value) noexcept { value.virtualGeometry.keepPercentTriangles = 1.0f; }));
    CHECK(changes(
        [](StaticMesh& value) noexcept {
            value.virtualGeometry.shapePreservation = VirtualGeometryShapePreservation::Voxelize;
        },
        [](StaticMesh& value) noexcept {
            value.virtualGeometry.shapePreservation = VirtualGeometryShapePreservation::None;
        }));
    CHECK(!changes([](StaticMesh& value) noexcept { value.virtualGeometry.positionPrecision = 3; },
                   [](StaticMesh& value) noexcept {
                       value.virtualGeometry.positionPrecision =
                           VirtualGeometrySettings{}.positionPrecision;
                   }));
    CHECK(!changes(fallback[0], fallback[1]));

    // 텍스처의 원본과 주소 방식이다.
    REQUIRE(scene.EditTexture([](Texture2D& value) noexcept {
        value.addressX = TextureAddress::Clamp;
        return true;
    }));
    CHECK(KeyOf(scene) != first);
    REQUIRE(scene.EditTexture([](Texture2D& value) noexcept {
        value.addressX = TextureAddress::Wrap;
        return true;
    }));
    CHECK(KeyOf(scene) == first);
    const float flat[] = {1.0f};
    REQUIRE(scene.SetHeights(1, 1, flat));
    CHECK(KeyOf(scene) != first);

    // LOD 0을 줄이는 LOD가 있으면 대체 메시가 그 LOD의 바탕이다.
    REQUIRE(
        scene.Edit([&](StaticMesh& value) noexcept { return AddReduced(scene, value, 0, false); }));
    first = KeyOf(scene);
    CHECK(changes(fallback[0], fallback[1]));
}

// 섹션 정보가 없는 메시는 슬롯을 이름으로 찾는다. 이름의 차례만 바꿔도 다른 높이 그림을 쓴다.
TEST(StaticMeshBakeDisplacement_ShapeKeySlots) {
    CookScene scene;
    REQUIRE((scene.ready && MakeDisplaced(scene, 206)));
    auto left = scene.names.TryIntern("Left");
    auto right = scene.names.TryIntern("Right");
    REQUIRE((left && right));
    const auto name = [&](Name one, Name other) noexcept {
        return scene.Edit([&](StaticMesh& value) noexcept {
            value.materialSlots[0].importedSlotName = one;
            value.materialSlots[1].importedSlotName = other;
            return true;
        });
    };
    REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
        return scene.editor->AddElement(scene.EditorAccess(), scene.mesh, value.materialSlots)
            .IsOk();
    }));
    REQUIRE(name(left.Value(), right.Value()));
    const ContentHash first = KeyOf(scene);
    REQUIRE(name(right.Value(), left.Value()));
    CHECK(KeyOf(scene) != first);
    REQUIRE(name(left.Value(), right.Value()));
    CHECK(KeyOf(scene) == first);
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        MeshSectionInfoEntry entry;
        entry.info.materialIndex = 1;
        return value.sectionInfo.TryPushBack(entry).IsOk();
    }));
    CHECK(KeyOf(scene) != first);
}

// 쿠킹이 실패하는 높이 그림은 굽기도 실패한다. 열지 못한 텍스처도 읽은 에셋에 남는다.
TEST(StaticMeshBakeDisplacement_Failures) {
    CookScene scene;
    REQUIRE((scene.ready && MakeDisplaced(scene, 207)));
    ReadResult closed(scene.allocator);
    CHECK((!ReadHeights(scene, closed, false) && closed.displacement.IsEmpty()));
    CHECK((closed.failure.code == AssetDiagnosticCode::MissingDependency &&
           closed.failure.related == scene.otherAsset));

    for (const int32 channel : {-1, 7}) {
        REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
            value.virtualGeometry.displacementUvChannel = channel;
            return true;
        }));
        ReadResult read(scene.allocator);
        REQUIRE(Read(scene, read));
        SceneBulks bulks(scene, read.input, read.displacement);
        Array<StaticMeshBuildResult> lods(scene.allocator);
        MeshDiagnostic failure;
        uint32 failedLod = MeshNoIndex;
        StaticMeshBakeBuildOptions options;
        options.failure = &failure;
        options.failedLod = &failedLod;
        auto built = BuildStaticMeshBakeLods(read.input, bulks, scene.names, lods, options);
        CHECK((!built && built.Error() == ErrorCode::InvalidArgument && lods.IsEmpty()));
        CHECK((failure.code == AssetDiagnosticCode::InvalidSetting && failedLod == 0));
    }

    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.virtualGeometry.displacementUvChannel = 0;
        value.virtualGeometry.shapePreservation = VirtualGeometryShapePreservation::Voxelize;
        value.virtualGeometry.numRays = -1;
        return true;
    }));
    ReadResult voxels(scene.allocator);
    CHECK((!ReadHeights(scene, voxels) &&
           voxels.failure.code == AssetDiagnosticCode::InvalidSetting));
    REQUIRE((scene.SetHeights(0, 0, {})));
    ReadResult empty(scene.allocator);
    CHECK((!ReadHeights(scene, empty) && empty.failure.related == scene.otherAsset &&
           empty.failure.code == AssetDiagnosticCode::InvalidSource));
    CHECK((empty.dependencies.Size() == 1 && empty.dependencies[0] == scene.otherAsset));
}

} // namespace static_mesh_bake_displacement_tests_file
