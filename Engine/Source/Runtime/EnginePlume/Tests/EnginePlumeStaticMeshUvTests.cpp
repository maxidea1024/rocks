#include <AssetRuntime/AssetManager.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Error.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/PlumeStaticMeshSourceMode.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshLodVertices.h>
#include <Mesh/Tests/StaticMeshLodTestSupport.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "../Private/PlumeMeshUvMapping.h"
#include "../Private/PlumeUvMappingCache.h"
#include "../Private/PlumeUvTriangleSearch.h"
#include "../Private/StaticMeshPortNames.h"
#include "EnginePlumeStaticMeshScene.h"
#include "EnginePlumeStaticMeshWorld.h"

// PU8g3c StaticMesh 포트 UV 찾기 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.20.9-Pu8g3UvMapping.ko.md "VM 함수"·"World 캐시"). 함수 셋은 손으로 쓴 UV 사각형 LOD의
// 매핑을 장면 인스턴스 칸에 두고 VM 프로그램 하나로 부른다. tick의 매핑 열기·캐시 공유·정리는
// 쿠킹 메시를 로드하는 World 틀에서 본다. 트리 자체의 값은 EnginePlumeUvLookupGoldenTests.cpp가
// UE 기준값과 bit로 견준다.
namespace engine_plume_static_mesh_uv_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_static_mesh_test;
using namespace rocks::engine_plume_static_mesh_world_test;
using Mode = PlumeStaticMeshSourceMode;
using plume_compiler_test::PlumeCompilerTestLogs;

constexpr StringView RowsWarning = "Plume port StaticMeshPort of system {System}: BuildUvMapping "
                                   "rows disagree on UvSet - using {UvSet}";
constexpr StringView UvSetWarning =
    "Plume port StaticMeshPort of system {System} cannot build a UV mapping for UV set {UvSet} - "
    "mesh {Mesh} has {Count} UV channels";
constexpr uint32 UvMeshVertices = 4;
constexpr uint32 UvMeshTriangles = 3;
constexpr uint32 UvMeshElements = 2;
constexpr float UvTolerance = 1.0e-4f;
constexpr float BaryTolerance = 1.0e-6f;
constexpr uint32 LookupOutputs = 5;

// UV 사각형 LOD다: 정점 넷(UV (0, 0)·(1, 0)·(1, 1)·(0, 1)), 삼각형 0(0-1-2 — 대각선 아래)·1(0-2-3 —
// 위)과 꼭짓점이 한 정점인 퇴화 삼각형 2(트리에 들지 않음). UV 채널 하나다.
struct UvMesh {
    UvMesh() noexcept : mesh(SceneAllocator()), bytes(SceneAllocator()) {
        constexpr float Uvs[UvMeshVertices][2] = {
            {0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}};
        constexpr uint32 Indices[UvMeshTriangles * 3] = {0, 1, 2, 0, 2, 3, 1, 1, 1};
        LodVertex vertices[UvMeshVertices];
        for (uint32 vertex = 0; vertex < UvMeshVertices; ++vertex) {
            vertices[vertex].position = Vec3(10.0f * Uvs[vertex][0], 10.0f * Uvs[vertex][1], 0.0f);
            vertices[vertex].uvs[0] = Vec2(Uvs[vertex][0], Uvs[vertex][1]);
        }

        auto lod = mesh.renderData.lods.TryEmplaceBack(mesh.renderData.lods.GetAllocator());
        if (!lod || !WriteLod(*lod.Value(), bytes, Span<const LodVertex>(vertices),
                              Span<const uint32>(Indices), LodLayout{})) {
            return;
        }

        MeshRenderSection section;
        section.triangleCount = UvMeshTriangles;
        section.maxVertex = UvMeshVertices - 1;
        if (!lod.Value()->sections.TryPushBack(section)) {
            return;
        }

        auto opened = StaticMeshLodVertices::Open(mesh.renderData, 0, bytes.View());
        if (!opened) {
            return;
        }

        lodVertices.Emplace(opened.Value());
    }

    // UV 셋 0의 매핑이다(lease 없음 — 이 값이 byte를 쥔다). 실패하면 빈 포인터다.
    SharedPtr<const PlumeMeshUvMapping> Mapping() const noexcept {
        if (!lodVertices.HasValue()) {
            return {};
        }

        auto made = SharedPtr<PlumeMeshUvMapping>::TryMake(SceneAllocator(), SceneAllocator(),
                                                           AssetLease(), *lodVertices, 0);
        if (!made || !made.Value()->Build()) {
            return {};
        }

        return SharedPtr<const PlumeMeshUvMapping>(Move(made.Value()));
    }

    StaticMesh mesh;
    Array<uint8> bytes;
    Optional<StaticMeshLodVertices> lodVertices;
};

uint32 BoolBits(bool value) noexcept {
    return value ? static_cast<uint32>(SceneVmTrue) : 0u;
}

// 찾은 결과 한 행이 (triangle, bary)인가다(못 찾으면 triangle −1·좌표 0·IsValid 거짓).
bool Lookup(const SceneVmResult& result, int32 row, int32 triangle, const Vec3& bary) noexcept {
    const Vec3 got = result.Vec(row, 1);
    return result.Int(row, 0) == triangle && math::Abs(got.x - bary.x) <= BaryTolerance &&
           math::Abs(got.y - bary.y) <= BaryTolerance &&
           math::Abs(got.z - bary.z) <= BaryTolerance &&
           result.Int(row, 4) == (triangle == PlumeUvNoTriangle ? 0 : SceneVmTrue);
}

// GetTriangleCoordAtUV 입력 한 행이다(Enabled·UV·Tolerance).
void AtRow(uint32* bits, bool enabled, float u, float v, float tolerance) noexcept {
    bits[0] = BoolBits(enabled);
    bits[1] = FloatBits(u);
    bits[2] = FloatBits(v);
    bits[3] = FloatBits(tolerance);
}

// GetTriangleCoordInAabb 입력 한 행이다(Enabled·UvMin·UvMax).
void InRow(uint32* bits, bool enabled, float minU, float minV, float maxU, float maxV) noexcept {
    bits[0] = BoolBits(enabled);
    bits[1] = FloatBits(minU);
    bits[2] = FloatBits(minV);
    bits[3] = FloatBits(maxU);
    bits[4] = FloatBits(maxV);
}

// UV 찾기 함수 function을 부르는 컴파일 결과다(시스템 갱신 스크립트의 포트 0 — 근원 0).
struct UvLookupCompiled {
    explicit UvLookupCompiled(
        Allocator& allocator,
        StringView function = static_mesh_port::GetTriangleCoordAtUV) noexcept {
        auto port = compiled.systemUpdate.ports.TryEmplaceBack(allocator);
        auto external = compiled.systemUpdate.externals.TryEmplaceBack(allocator);
        ready = port && external && external.Value()->function.TryAssign(function);
        if (ready) {
            external.Value()->port = 0;
        }
    }

    PlumeCompiledSystemData compiled;
    bool ready = false;
};

// 로드를 마치고 다시 만든다(메시 준비 뒤 초기화).
bool Load(StaticMeshWorldRig& rig, MeshPortInstance& port) noexcept {
    if (!rig.Settle()) {
        return false;
    }

    if (port.Tick()) {
        port.Rebuild();
    }

    return port.MeshValid();
}

// 매핑이 만들어지고 퇴화 삼각형은 트리에 들지 않는다.
TEST(EnginePlumeStaticMeshUv_Mapping) {
    UvMesh uv;
    REQUIRE(uv.lodVertices.HasValue());
    auto mapping = uv.Mapping();
    REQUIRE(mapping);
    CHECK(mapping->UvSet() == 0);
    CHECK(mapping->Tree().ElementCount() == UvMeshElements);
    Vec3d bary(7.0, 7.0, 7.0);
    CHECK(mapping->FindAt(Vec2d(0.75, 0.25), UvTolerance, bary) == 0);
    CHECK((bary.x == 0.25 && bary.y == 0.5 && bary.z == 0.25));
}

// GetTriangleCoordAtUV: 삼각형 둘·못 찾음·Enabled 거짓·대각선 위 점(허용치 0이면 못 찾음 — 좌표
// 최소 0이 −0보다 크지 않다, 1e-4면 첫 삼각형). 매핑이 없으면 모든 행이 −1·0·거짓이다.
TEST(EnginePlumeStaticMeshUv_AtUv) {
    UvMesh uv;
    StaticMeshScene scene;
    REQUIRE(scene.ready);
    StaticMeshSceneState state(scene);
    REQUIRE(state.ready);
    constexpr int32 Rows = 6;
    constexpr uint32 Inputs = 4;
    uint32 bits[Rows * Inputs];
    AtRow(bits + 0 * Inputs, true, 0.75f, 0.25f, UvTolerance);
    AtRow(bits + 1 * Inputs, true, 0.25f, 0.75f, UvTolerance);
    AtRow(bits + 2 * Inputs, true, 2.0f, 2.0f, UvTolerance);
    AtRow(bits + 3 * Inputs, false, 0.75f, 0.25f, UvTolerance);
    AtRow(bits + 4 * Inputs, true, 0.5f, 0.5f, 0.0f);
    AtRow(bits + 5 * Inputs, true, 0.5f, 0.5f, UvTolerance);
    const Span<const uint32> inputs(bits);

    // 매핑 없음(BuildUvMapping 전 — UE UvMapping null).
    SceneVmResult none =
        RunSceneFunction(state, static_mesh_port::GetTriangleCoordAtUV, inputs, Rows);
    REQUIRE(none.ran);
    REQUIRE(none.outputs == LookupOutputs);
    for (int32 row = 0; row < Rows; ++row) {
        CHECK(Lookup(none, row, PlumeUvNoTriangle, Vec3(0.0f, 0.0f, 0.0f)));
    }

    state.state.uvMapping = uv.Mapping();
    REQUIRE(state.state.uvMapping);
    SceneVmResult found =
        RunSceneFunction(state, static_mesh_port::GetTriangleCoordAtUV, inputs, Rows);
    REQUIRE(found.ran);
    CHECK(Lookup(found, 0, 0, Vec3(0.25f, 0.5f, 0.25f)));
    CHECK(Lookup(found, 1, 1, Vec3(0.25f, 0.25f, 0.5f)));
    CHECK(Lookup(found, 2, PlumeUvNoTriangle, Vec3(0.0f, 0.0f, 0.0f)));
    CHECK(Lookup(found, 3, PlumeUvNoTriangle, Vec3(0.0f, 0.0f, 0.0f)));
    CHECK(Lookup(found, 4, PlumeUvNoTriangle, Vec3(0.0f, 0.0f, 0.0f)));
    CHECK(Lookup(found, 5, 0, Vec3(0.5f, 0.0f, 0.5f)));
}

// GetTriangleCoordInAabb: box마다 겹치는 첫 삼각형과 box 중심 좌표, 겹침 없음·Enabled 거짓은
// −1이다.
TEST(EnginePlumeStaticMeshUv_InAabb) {
    UvMesh uv;
    StaticMeshScene scene;
    REQUIRE(scene.ready);
    StaticMeshSceneState state(scene);
    REQUIRE(state.ready);
    constexpr int32 Rows = 4;
    constexpr uint32 Inputs = 5;
    uint32 bits[Rows * Inputs];
    InRow(bits + 0 * Inputs, true, 0.5f, 0.0f, 1.0f, 0.4f);
    InRow(bits + 1 * Inputs, true, 0.1f, 0.6f, 0.3f, 0.9f);
    InRow(bits + 2 * Inputs, true, 2.0f, 2.0f, 3.0f, 3.0f);
    InRow(bits + 3 * Inputs, false, 0.5f, 0.0f, 1.0f, 0.4f);
    const Span<const uint32> inputs(bits);
    SceneVmResult none =
        RunSceneFunction(state, static_mesh_port::GetTriangleCoordInAabb, inputs, Rows);
    REQUIRE(none.ran);
    REQUIRE(none.outputs == LookupOutputs);
    for (int32 row = 0; row < Rows; ++row) {
        CHECK(Lookup(none, row, PlumeUvNoTriangle, Vec3(0.0f, 0.0f, 0.0f)));
    }

    state.state.uvMapping = uv.Mapping();
    REQUIRE(state.state.uvMapping);
    SceneVmResult found =
        RunSceneFunction(state, static_mesh_port::GetTriangleCoordInAabb, inputs, Rows);
    REQUIRE(found.ran);
    // 중심 (0.75, 0.2)은 삼각형 0, (0.2, 0.75)는 삼각형 1이다.
    CHECK(Lookup(found, 0, 0, Vec3(0.25f, 0.55f, 0.2f)));
    CHECK(Lookup(found, 1, 1, Vec3(0.25f, 0.2f, 0.55f)));
    CHECK(Lookup(found, 2, PlumeUvNoTriangle, Vec3(0.0f, 0.0f, 0.0f)));
    CHECK(Lookup(found, 3, PlumeUvNoTriangle, Vec3(0.0f, 0.0f, 0.0f)));
}

// BuildUvMapping: 첫 행 값이 UV 셋이고 행이 어긋나면 Warning 한 번(다음 호출도 더 없음), 빈 실행은
// 바꾸지 않는다.
TEST(EnginePlumeStaticMeshUv_BuildUvMapping) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    StaticMeshWorldRig rig;
    REQUIRE(rig.ready);
    PlumeSystemInstance* instance = rig.AddEffect(ObjectHandle{});
    REQUIRE(instance != nullptr);
    StaticMeshScene scene;
    REQUIRE(scene.ready);
    StaticMeshSceneState state(scene);
    REQUIRE(state.ready);
    state.state.instance = instance;
    CHECK(state.state.uvMappingSet == -1);

    const uint32 empty[1] = {};
    REQUIRE(
        RunSceneFunction(state, static_mesh_port::BuildUvMapping, Span<const uint32>(empty, 0), 0)
            .ran);
    CHECK(state.state.uvMappingSet == -1);

    const uint32 same[] = {1, 1};
    REQUIRE(
        RunSceneFunction(state, static_mesh_port::BuildUvMapping, Span<const uint32>(same), 2).ran);
    CHECK(state.state.uvMappingSet == 1);
    CHECK(logs.Count(LogLevel::Warning, RowsWarning) == 0);

    const uint32 mixed[] = {0, 1, 0};
    REQUIRE(RunSceneFunction(state, static_mesh_port::BuildUvMapping, Span<const uint32>(mixed), 3)
                .ran);
    CHECK(state.state.uvMappingSet == 0);
    CHECK(logs.Count(LogLevel::Warning, RowsWarning) == 1);
    const uint32 again[] = {1, 0};
    REQUIRE(RunSceneFunction(state, static_mesh_port::BuildUvMapping, Span<const uint32>(again), 2)
                .ran);
    CHECK(state.state.uvMappingSet == 1);
    CHECK(logs.Count(LogLevel::Warning, RowsWarning) == 1);
}

// tick: UV 찾기를 부르는 시스템의 인스턴스는 BuildUvMapping 뒤 첫 tick에 World 캐시의 매핑을 쥔다.
// 같은 (메시, LOD, UV 셋)의 인스턴스 둘은 한 매핑을 같이 쥐고, 찾기를 부르지 않는 시스템은 열지
// 않는다. 인스턴스가 모두 놓으면 다음 phase 0 정리에서 캐시 항목이 빠진다.
TEST(EnginePlumeStaticMeshUv_TickSharesMapping) {
    StaticMeshWorldRig rig;
    REQUIRE(rig.ready);
    PlumeSystemInstance* instance = rig.AddEffect(ObjectHandle{});
    REQUIRE(instance != nullptr);
    UvLookupCompiled lookup(rig.allocator);
    REQUIRE(lookup.ready);
    PlumeUvMappingCache* cache = rig.plume->UvMappings();
    REQUIRE(cache != nullptr);

    MeshPortInstance first(rig.allocator, MeshSettings(rig, Mode::Default, MeshOneQuad), instance,
                           &lookup.compiled);
    MeshPortInstance second(rig.allocator, MeshSettings(rig, Mode::Default, MeshOneQuad), instance,
                            &lookup.compiled);
    MeshPortInstance plain(rig.allocator, MeshSettings(rig, Mode::Default, MeshOneQuad), instance);
    UvLookupCompiled box(rig.allocator, static_mesh_port::GetTriangleCoordInAabb);
    REQUIRE(box.ready);
    MeshPortInstance boxed(rig.allocator, MeshSettings(rig, Mode::Default, MeshOneQuad), instance,
                           &box.compiled);
    REQUIRE(Load(rig, first));
    REQUIRE(Load(rig, second));
    REQUIRE(Load(rig, plain));
    REQUIRE(Load(rig, boxed));
    CHECK(first.State().uvMappingUsed);
    CHECK(!plain.State().uvMappingUsed);
    CHECK(boxed.State().uvMappingUsed);

    // BuildUvMapping 전에는 열지 않는다.
    CHECK(!first.Tick());
    CHECK(!first.State().uvMapping);
    CHECK(cache->Size() == 0);

    first.State().uvMappingSet = 0;
    second.State().uvMappingSet = 0;
    plain.State().uvMappingSet = 0;
    CHECK(!first.Tick());
    CHECK(!second.Tick());
    CHECK(!plain.Tick());
    REQUIRE(first.State().uvMapping);
    CHECK(first.State().uvMapping.Get() == second.State().uvMapping.Get());
    CHECK(first.State().uvMapping->UvSet() == 0);
    // OneQuad의 UV는 모두 0이라 삼각형이 모두 퇴화다(찾기 값은 UvQuad 시험이 본다).
    CHECK(first.State().uvMapping->Tree().ElementCount() == 0);
    CHECK(!plain.State().uvMapping);
    CHECK(cache->Size() == 1);
    CHECK(first.State().uvMapping.UseCount() == 3);

    // 쥔 인스턴스가 있으면 정리가 남긴다.
    REQUIRE(rig.Tick());
    CHECK(cache->Size() == 1);
    first.Destroy();
    REQUIRE(rig.Tick());
    CHECK(cache->Size() == 1);
    CHECK(second.State().uvMapping.UseCount() == 2);
    second.Destroy();
    REQUIRE(rig.Tick());
    CHECK(cache->Size() == 0);
}

// UV 셋이 메시의 UV 채널 수 이상이거나 −1이 아닌 음수면 인스턴스마다 Warning 한 번·매핑 없음이다
// (채널 수 이상은 UE도 경고 없이 매핑 없음, 음수는 UE가 범위 밖 채널을 읽음 — PUD350). −1은 요청
// 없음이라 경고가 없다.
TEST(EnginePlumeStaticMeshUv_UvSetOutOfRange) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    StaticMeshWorldRig rig;
    REQUIRE(rig.ready);
    PlumeSystemInstance* instance = rig.AddEffect(ObjectHandle{});
    REQUIRE(instance != nullptr);
    UvLookupCompiled lookup(rig.allocator);
    REQUIRE(lookup.ready);
    MeshPortInstance port(rig.allocator, MeshSettings(rig, Mode::Default, MeshOneQuad), instance,
                          &lookup.compiled);
    REQUIRE(Load(rig, port));
    REQUIRE(port.State().lod.HasValue());
    REQUIRE(port.State().lod->TexCoordChannels() == 1);
    port.State().uvMappingSet = 1;
    CHECK(!port.Tick());
    CHECK(!port.Tick());
    CHECK(!port.State().uvMapping);
    CHECK(logs.Count(LogLevel::Warning, UvSetWarning) == 1);
    CHECK(rig.plume->UvMappings()->Size() == 0);

    MeshPortInstance negative(rig.allocator, MeshSettings(rig, Mode::Default, MeshOneQuad),
                              instance, &lookup.compiled);
    REQUIRE(Load(rig, negative));
    negative.State().uvMappingSet = -5;
    CHECK(!negative.Tick());
    CHECK(!negative.Tick());
    CHECK(!negative.State().uvMapping);
    CHECK(logs.Count(LogLevel::Warning, UvSetWarning) == 2);

    MeshPortInstance none(rig.allocator, MeshSettings(rig, Mode::Default, MeshOneQuad), instance,
                          &lookup.compiled);
    REQUIRE(Load(rig, none));
    const uint32 noSet[] = {static_cast<uint32>(StaticMeshPortNoUvSet)};
    REQUIRE(RunPortFunction(none.runtime, none.State(), static_mesh_port::BuildUvMapping,
                            Span<const uint32>(noSet), 1)
                .ran);
    CHECK(none.State().uvMappingSet == StaticMeshPortNoUvSet);
    CHECK(!none.Tick());
    CHECK(!none.State().uvMapping);
    CHECK(logs.Count(LogLevel::Warning, UvSetWarning) == 2);
    CHECK(rig.plume->UvMappings()->Size() == 0);
}

// 끝에서 끝: VM BuildUvMapping → 다음 tick이 쿠킹 메시(UvQuad)의 매핑을 열고 → VM 찾기가 그
// 삼각형과 좌표를 낸다(Enabled는 0이 아니면 참 — 1도). 인스턴스가 쥔 매핑은 World가 끝난 뒤에도
// 읽히고, 놓으면 메시 lease도 놓인다(AssetManager는 아직 산다).
TEST(EnginePlumeStaticMeshUv_EndToEnd) {
    StaticMeshWorldRig rig;
    REQUIRE(rig.ready);
    PlumeSystemInstance* instance = rig.AddEffect(ObjectHandle{});
    REQUIRE(instance != nullptr);
    UvLookupCompiled lookup(rig.allocator);
    REQUIRE(lookup.ready);
    SharedPtr<const PlumeMeshUvMapping> kept;
    {
        MeshPortInstance port(rig.allocator, MeshSettings(rig, Mode::Default, MeshUvQuad), instance,
                              &lookup.compiled);
        REQUIRE(Load(rig, port));
        const uint32 set[] = {0, 0};
        REQUIRE(RunPortFunction(port.runtime, port.State(), static_mesh_port::BuildUvMapping,
                                Span<const uint32>(set), 2)
                    .ran);
        CHECK(port.State().uvMappingSet == 0);
        CHECK(!port.State().uvMapping);
        CHECK(!port.Tick());
        REQUIRE(port.State().uvMapping);
        CHECK(port.State().uvMapping->Tree().ElementCount() == UvMeshElements);

        constexpr int32 Rows = 3;
        constexpr uint32 Inputs = 4;
        uint32 bits[Rows * Inputs];
        AtRow(bits + 0 * Inputs, true, 0.75f, 0.25f, UvTolerance);
        AtRow(bits + 1 * Inputs, true, 0.25f, 0.75f, UvTolerance);
        AtRow(bits + 2 * Inputs, true, 0.75f, 0.25f, UvTolerance);
        bits[2 * Inputs] = 1;
        SceneVmResult found =
            RunPortFunction(port.runtime, port.State(), static_mesh_port::GetTriangleCoordAtUV,
                            Span<const uint32>(bits), Rows);
        REQUIRE(found.ran);
        // 삼각형 0은 꼭짓점 0·2·1(UV (0, 0)·(1, 1)·(1, 0)), 1은 0·3·2(UV (0, 0)·(0, 1)·(1, 1))다.
        CHECK(Lookup(found, 0, 0, Vec3(0.25f, 0.25f, 0.5f)));
        CHECK(Lookup(found, 1, 1, Vec3(0.25f, 0.5f, 0.25f)));
        CHECK(Lookup(found, 2, 0, Vec3(0.25f, 0.25f, 0.5f)));
        kept = port.State().uvMapping;
    }

    CHECK(kept.UseCount() == 2);
    REQUIRE(rig.world->Shutdown());
    rig.world.Reset();
    REQUIRE(kept);
    CHECK(kept.UseCount() == 1);
    CHECK(kept->Tree().ElementCount() == UvMeshElements);
    Vec3d bary(7.0, 7.0, 7.0);
    CHECK(kept->FindAt(Vec2d(0.75, 0.25), UvTolerance, bary) == 0);
    kept = SharedPtr<const PlumeMeshUvMapping>();
    CHECK(rig.Settle());
}

// 캐시: 같은 key는 할당 없이 같은 매핑이다. 할당 시도마다 하나를 실패시키면 OutOfMemory·캐시
// 그대로다(포트 tick은 이 오류에 Warning 한 번·매핑 없음 — 9.20.9절).
TEST(EnginePlumeStaticMeshUv_CacheAllocationFailure) {
    StaticMeshWorldRig rig;
    REQUIRE(rig.ready);
    PlumeSystemInstance* instance = rig.AddEffect(ObjectHandle{});
    REQUIRE(instance != nullptr);
    MeshPortInstance port(rig.allocator, MeshSettings(rig, Mode::Default, MeshOneQuad), instance);
    REQUIRE(Load(rig, port));
    UvMesh uv;
    REQUIRE(uv.lodVertices.HasValue());
    const AssetLease& lease = port.State().lease;
    test::NFailAllocator failing(rig.allocator);

    uint64 attempts = 0;
    {
        PlumeUvMappingCache cache(failing);
        failing.DisableFailure();
        auto made = cache.Acquire(*rig.manager, lease, ObjectHandle{}, 0, 0, *uv.lodVertices);
        REQUIRE(made);
        attempts = failing.Attempts();
        CHECK(attempts > 0);
        CHECK(made.Value()->Tree().ElementCount() == UvMeshElements);
        failing.DisableFailure();
        auto hit = cache.Acquire(*rig.manager, lease, ObjectHandle{}, 0, 0, *uv.lodVertices);
        REQUIRE(hit);
        CHECK(hit.Value().Get() == made.Value().Get());
        CHECK(failing.Attempts() == 0);
        auto other = cache.Acquire(*rig.manager, lease, ObjectHandle{}, 1, 0, *uv.lodVertices);
        REQUIRE(other);
        CHECK(other.Value().Get() != made.Value().Get());
        CHECK(cache.Size() == 2);
    }

    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        PlumeUvMappingCache cache(failing);
        failing.FailOnAttempt(attempt);
        auto made = cache.Acquire(*rig.manager, lease, ObjectHandle{}, 0, 0, *uv.lodVertices);
        CHECK(!made);
        CHECK((!made && made.Error() == ErrorCode::OutOfMemory));
        CHECK(cache.Size() == 0);
        failing.DisableFailure();
    }
}

} // namespace engine_plume_static_mesh_uv_tests_file
