// 스플라인으로 휘는 메시의 굽기 추출 시험이다(Docs/Design/Ignis 14.8.8절, EngineRuntime
// 46.7절): 휜 정점과 방향, 그대로인 UV·색·섹션, 할당, 모양 번호와 나눠 쓰기, 만든 순서와 관계없음,
// 거울상 삼각형, 빠지는 컴포넌트, 장면 파일 왕복. 지문은 BakeFingerprintTests.cpp,
// 편집기의 판정은 IgnisValidityTests.cpp에 있다.
#include "ExtractBothWays.h"
#include "IgnisSplineMeshFixture.h"

using namespace rocks;
namespace bake_spline_mesh_tests_file {

using namespace rocks::ignis_test;
using namespace rocks::ignis_extract_test;

namespace {

constexpr float DirectionTolerance = 1.0e-4f;
constexpr float PositionTolerance = 1.0e-2f;
constexpr usize TriangleCorners = 3;

bool NearPoint(const Vec3& value, const Vec3& expected, float tolerance) noexcept {
    const bool same = Near(value.x, expected.x, tolerance) &&
                      Near(value.y, expected.y, tolerance) && Near(value.z, expected.z, tolerance);
    return same;
}

template <class T>
bool SameValues(const Array<T>& left, const Array<T>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index] == right[index])) {
            return false;
        }
    }

    return true;
}

// 곧은 모양의 메시다(Cornell box의 면들이 쓴다).
const BakeMesh* StraightMesh(const BakeExtractResult& result, AssetId asset) noexcept {
    for (const BakeMesh& mesh : result.scene.meshes) {
        if (mesh.asset == asset && mesh.variant == 0 && mesh.lod == 0) {
            return &mesh;
        }
    }

    return nullptr;
}

const BakeMesh* MeshOf(const BakeExtractResult& result, const LightBakeKey& key) noexcept {
    const BakeInstance* instance = FindInstance(result, key);
    return instance != nullptr ? &result.scene.meshes[instance->mesh] : nullptr;
}

// 정점의 상자다(컴포넌트의 곡선이 메시를 맞추는 상자).
ComponentBounds BoxOf(const BakeMesh& mesh) noexcept {
    Vec3 low = mesh.positions[0];
    Vec3 high = low;
    for (const Vec3& position : mesh.positions) {
        low = Vec3(math::Min(low.x, position.x), math::Min(low.y, position.y),
                   math::Min(low.z, position.z));
        high = Vec3(math::Max(high.x, position.x), math::Max(high.y, position.y),
                    math::Max(high.z, position.z));
    }

    ComponentBounds bounds;
    bounds.origin = (Vec3d(low) + Vec3d(high)) * 0.5;
    bounds.boxExtent = (Vec3d(high) - Vec3d(low)) * 0.5;
    bounds.sphereRadius = bounds.boxExtent.Length();
    return bounds;
}

Result<SplineMeshCurve> CurveOf(Fixture& fixture, ObjectHandle spline,
                                const BakeMesh& straight) noexcept {
    const ComponentBounds box = BoxOf(straight);
    return fixture.GetWorld().With<SplineMeshComponent>(
        spline, [&](SplineMeshComponent& value) noexcept { return value.CurveFor(box, box); });
}

Vec3 BinormalOf(const BakeMesh& mesh, usize vertex) noexcept {
    const Vec4& tangent = mesh.tangents[vertex];
    return Cross(mesh.normals[vertex], Vec3(tangent.x, tangent.y, tangent.z)) * tangent.w;
}

// 삼각형의 감김과 정점 법선이 같은 쪽을 향하는지의 부호다.
float FacingOf(const BakeMesh& mesh, usize first) noexcept {
    const uint32 a = mesh.indices[first];
    const uint32 b = mesh.indices[first + 1];
    const uint32 c = mesh.indices[first + 2];
    const Vec3 face =
        Cross(mesh.positions[b] - mesh.positions[a], mesh.positions[c] - mesh.positions[a]);
    const Vec3 normal = mesh.normals[a] + mesh.normals[b] + mesh.normals[c];
    return Dot(face, normal);
}

} // namespace

// 정점과 세 방향이 컴포넌트의 곡선이 준 값이고, 나머지 자료와 할당은 정적 메시와 같다. 장면 원점은
// 휜 자리를 따른다.
TEST(SplineMeshBake_BendsVertices) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    BakeExtractResult before;
    REQUIRE(fixture.Extract(before).IsOk());
    const ObjectHandle spline = SpawnSplineMesh(fixture, fixture.scene, RampSpline(), 1);
    REQUIRE(!spline.IsNull());

    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    REQUIRE(result.status == BakeExtractStatus::Ok);
    CHECK(result.scene.instances.Size() == before.scene.instances.Size() + 1);
    CHECK(result.scene.allocations.Size() == before.scene.allocations.Size() + 1);
    CHECK(result.diagnostics.Size() == before.diagnostics.Size());
    CHECK(result.scene.origin.x > before.scene.origin.x);

    const BakeInstance* instance = FindInstance(result, fixture.KeyOf(spline));
    REQUIRE(instance != nullptr);
    CHECK(ResolutionOf(result, *instance) ==
          static_cast<uint32>(StaticMeshDefaultLightMapResolution));
    CHECK(!HasFlag(*instance, BakeInstanceFlags::OccluderOnly));
    const BakeMesh* straight = StraightMesh(result, fixture.mesh);
    REQUIRE(straight != nullptr);
    const BakeMesh& bent = result.scene.meshes[instance->mesh];
    CHECK(bent.asset == fixture.mesh && bent.variant == 1 && bent.lod == 0);
    CHECK(SameValues(bent.uv0, straight->uv0) &&
          SameValues(bent.lightmapUvs, straight->lightmapUvs));
    CHECK(SameValues(bent.colors, straight->colors) &&
          SameValues(bent.indices, straight->indices) &&
          SameValues(bent.sections, straight->sections));
    CHECK(!bent.lightmapUvs.IsEmpty());

    auto curve = CurveOf(fixture, spline, *straight);
    REQUIRE(static_cast<bool>(curve));
    REQUIRE(bent.positions.Size() == straight->positions.Size());
    for (usize vertex = 0; vertex < bent.positions.Size(); ++vertex) {
        const Vec3d position(straight->positions[vertex]);
        const auto bentDirection = [&](const Vec3& direction) noexcept {
            return Vec3(curve.Value().DeformDirection(position.x, Vec3d(direction)));
        };
        const Vec4& tangent = bent.tangents[vertex];
        const Vec4& source = straight->tangents[vertex];
        CHECK(NearPoint(bent.positions[vertex], Vec3(curve.Value().DeformPoint(position)),
                        PositionTolerance));
        CHECK(NearPoint(bent.normals[vertex], bentDirection(straight->normals[vertex]),
                        DirectionTolerance));
        CHECK(NearPoint(Vec3(tangent.x, tangent.y, tangent.z),
                        bentDirection(Vec3(source.x, source.y, source.z)), DirectionTolerance));
        CHECK(NearPoint(BinormalOf(bent, vertex), bentDirection(BinormalOf(*straight, vertex)),
                        DirectionTolerance));
    }
}

// 배율의 부호와 경계의 방향이 어떻게 섞여도 삼각형의 앞면은 정점 법선과 같은 쪽이고 쌍법선은 곡선이
// 준 방향이다.
TEST(SplineMeshBake_KeepsFacing) {
    struct Case {
        Vec2d scale;
        bool isReversed;
        bool isMirrored;
    };

    const Case cases[] = {
        {Vec2d(200.0, 20.0), false, false}, {Vec2d(-200.0, 20.0), false, true},
        {Vec2d(200.0, -20.0), false, true}, {Vec2d(-200.0, -20.0), false, false},
        {Vec2d(200.0, 20.0), true, true},   {Vec2d(-200.0, 20.0), true, false},
    };
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    // 휘지 않은 직선 구간이라 면의 법선이 정점 법선과 나란하다.
    SplineMeshParams params;
    params.startTangent = params.endTangent = params.endPos = Vec3d(1000.0, 0.0, 0.0);
    const ObjectHandle spline = SpawnSplineMesh(fixture, fixture.scene, params, 1);
    REQUIRE(!spline.IsNull());
    for (const Case& entry : cases) {
        params.startScale = params.endScale = entry.scale;
        REQUIRE(fixture.Edit<SplineMeshComponent>(
            spline, [&](SplineMeshComponent& value) noexcept -> Result<void> {
                if (auto set = value.SetSplineBoundaries(entry.isReversed ? 0.5f : -0.5f,
                                                         entry.isReversed ? -0.5f : 0.5f);
                    !set) {
                    return set;
                }

                return value.SetSpline(params);
            }));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        const BakeMesh* straight = StraightMesh(result, fixture.mesh);
        const BakeMesh* bent = MeshOf(result, fixture.KeyOf(spline));
        REQUIRE(straight != nullptr && bent != nullptr);
        CHECK(SameValues(bent->indices, straight->indices) != entry.isMirrored);
        REQUIRE(bent->indices.Size() == straight->indices.Size());
        for (usize first = 0; first < bent->indices.Size(); first += TriangleCorners) {
            CHECK(FacingOf(*bent, first) * FacingOf(*straight, first) > 0.0f);
        }

        auto curve = CurveOf(fixture, spline, *straight);
        REQUIRE(static_cast<bool>(curve));
        for (usize vertex = 0; vertex < bent->positions.Size(); ++vertex) {
            const Vec3d expected =
                curve.Value().DeformDirection(static_cast<double>(straight->positions[vertex].x),
                                              Vec3d(BinormalOf(*straight, vertex)));
            CHECK(NearPoint(BinormalOf(*bent, vertex), Vec3(expected), DirectionTolerance));
        }
    }
}

// 같은 메시의 다른 모양은 번호가 다르고, 값이 같은 컴포넌트는 메시를 나눠 쓴다. World에 넣은 순서가
// 달라도 장면이 같다.
TEST(SplineMeshBake_SharesShapes) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    const SplineMeshParams ramp = RampSpline();
    SplineMeshParams turned = ramp;
    turned.endRoll = 0.9;
    REQUIRE(!SpawnSplineMesh(fixture, fixture.scene, ramp, 1).IsNull());
    REQUIRE(!SpawnSplineMesh(fixture, fixture.scene, turned, 2).IsNull());
    REQUIRE(!SpawnSplineMesh(fixture, fixture.scene, ramp, 3).IsNull());
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    REQUIRE(result.status == BakeExtractStatus::Ok);
    REQUIRE(result.scene.meshes.Size() == 3);
    for (uint32 index = 0; index < result.scene.meshes.Size(); ++index) {
        CHECK(result.scene.meshes[index].asset == fixture.mesh);
        CHECK(result.scene.meshes[index].variant == index);
    }

    TestWorld reversed(fixture.env, 2);
    REQUIRE(reversed.Ready());
    REQUIRE(!SpawnSplineMesh(fixture, reversed, ramp, 3).IsNull());
    const ObjectHandle second = SpawnSplineMesh(fixture, reversed, turned, 2);
    REQUIRE(!second.IsNull());
    const ObjectHandle first = SpawnSplineMesh(fixture, reversed, ramp, 1);
    REQUIRE(!first.IsNull());
    CornellBoxOptions options;
    options.reverseOrder = true;
    REQUIRE(fixture.BuildIn(reversed, options));
    BakeExtractResult other;
    REQUIRE(fixture.ExtractIn(reversed, other).IsOk());
    CHECK(RevisionOf(other) == RevisionOf(result));

    // 셋 가운데 둘이 메시 하나를 쓴다.
    uint32 uses[3] = {};
    for (const BakeInstance& instance : result.scene.instances) {
        ++uses[instance.mesh];
    }

    CHECK(uses[0] == CornellInstances && uses[1] + uses[2] == 3 && uses[1] != 0 && uses[2] != 0);
}

// 메시의 진단은 휜 모양이 몇이든 메시마다 한 번이다. LOD를 나눠 쓰지 않는 메시는 LOD마다 휜다.
TEST(SplineMeshBake_LodsAndDiagnostics) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    BakeTestMeshSpec spec;
    spec.sourceLods = 2;
    // 라이트맵 UV를 만들지 않아 면마다 겹친다(IGN003).
    spec.generateLightmapUvs = false;
    spec.lightMapCoordinateIndex = 0;
    auto made = MakeBakeTestMesh(fixture.set, Seed, spec);
    REQUIRE(static_cast<bool>(made));
    fixture.mesh = made.Value();
    const ObjectHandle first = SpawnSplineMesh(fixture, fixture.scene, RampSpline(), 1);
    REQUIRE(!first.IsNull());
    BakeExtractResult one;
    REQUIRE(fixture.Extract(one).IsOk());
    SplineMeshParams turned = RampSpline();
    turned.endRoll = 0.9;
    REQUIRE(!SpawnSplineMesh(fixture, fixture.scene, turned, 2).IsNull());

    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    CHECK(CountCode(one, IgnisDiagnosticCode::LightmapUvOverlap) > 0);
    CHECK(CountCode(result, IgnisDiagnosticCode::LightmapUvOverlap) ==
          CountCode(one, IgnisDiagnosticCode::LightmapUvOverlap));
    // 곧은 메시는 쓰는 인스턴스가 없어 장면에 없다. 모양 번호는 1부터다.
    REQUIRE(result.scene.meshes.Size() == 4);
    for (uint32 index = 0; index < result.scene.meshes.Size(); ++index) {
        CHECK(result.scene.meshes[index].variant == 1 + index / 2);
        CHECK(result.scene.meshes[index].lod == index % 2);
    }

    CHECK(InstanceCount(result, fixture.KeyOf(first)) == 2);
}

// 보이지 않거나 메시가 없으면 빠진다. 굽지 않는 Movable은 하늘에 쓰지 않으면 없다. 메시 원본이
// 없으면 정적 메시처럼 막는다.
TEST(SplineMeshBake_Inclusion) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    const ObjectHandle spline = SpawnSplineMesh(fixture, fixture.scene, RampSpline(), 1);
    REQUIRE(!spline.IsNull());
    const auto isBaked = [&]() noexcept {
        BakeExtractResult result;
        CHECK(fixture.Extract(result).IsOk() && result.status == BakeExtractStatus::Ok);
        return InstanceCount(result, fixture.KeyOf(spline)) != 0;
    };
    CHECK(isBaked());
    REQUIRE(fixture.Edit<SplineMeshComponent>(
        spline, [](SplineMeshComponent& value) noexcept { value.SetVisibility(false); }));
    CHECK(!isBaked());
    REQUIRE(fixture.Edit<SplineMeshComponent>(spline, [](SplineMeshComponent& value) noexcept {
        value.SetVisibility(true);
        value.SetMobility(ComponentMobility::Movable);
    }));
    CHECK(!isBaked());

    const SoftObjectRef<StaticMesh> none(fixture.env.allocator);
    REQUIRE(fixture.Edit<SplineMeshComponent>(spline, [&](SplineMeshComponent& value) noexcept {
        value.SetMobility(ComponentMobility::Static);
        return value.SetStaticMesh(none);
    }));
    CHECK(!isBaked());

    const ObjectHandle broken =
        SpawnSplineMesh(fixture, fixture.scene, RampSpline(), 2, MissingMesh);
    REQUIRE(!broken.IsNull());
    BakeExtractResult blocked;
    REQUIRE(fixture.Extract(blocked).IsOk());
    CHECK(blocked.status == BakeExtractStatus::Blocked);
    CHECK(HasDiagnostic(blocked, IgnisDiagnosticCode::MeshSourceUnavailable, 1,
                        IgnisDiagnosticSeverity::Error, fixture.KeyOf(broken)));
}

// 장면 파일을 쓰고 읽으면 모양 번호와 휜 정점이 그대로다. scheduler로 나눠 휘어도 결과가 같다.
TEST(SplineMeshBake_SceneFileAndScheduler) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    for (uint64 id = 1; id <= 8; ++id) {
        SplineMeshParams params = RampSpline();
        params.endRoll = static_cast<double>(id) * 0.1;
        REQUIRE(!SpawnSplineMesh(fixture, fixture.scene, params, id).IsNull());
    }

    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    REQUIRE(result.status == BakeExtractStatus::Ok);
    REQUIRE(result.scene.meshes.Size() == 9);
    Array<uint8> bytes(fixture.env.allocator);
    REQUIRE(WriteBakeScene(result.scene, bytes).IsOk());
    BakeScene loaded(fixture.env.allocator);
    REQUIRE(ReadBakeScene(bytes.View(), loaded).IsOk());
    REQUIRE(loaded.meshes.Size() == 9);
    CHECK(loaded.meshes[8].variant == 8);
    CHECK(SameValues(loaded.meshes[8].positions, result.scene.meshes[8].positions));

    WorkerSchedulerConfig config;
    config.workerCount = TestWorkerCount;
    WorkerScheduler scheduler(fixture.env.allocator);
    REQUIRE(scheduler.Start(config));
    BakeExtractOptions options = fixture.Options();
    options.scheduler = &scheduler;
    BakeExtractResult shared;
    REQUIRE(ExtractBothWays(fixture.GetWorld(), options, shared, fixture.cache).IsOk());
    REQUIRE(scheduler.Shutdown());
    CHECK(RevisionOf(shared) == RevisionOf(result));
}

} // namespace bake_spline_mesh_tests_file
