#include <AssetRuntime/AssetManager.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/PlumeSkeletalMeshSourceMode.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Mesh/Common/MeshRenderSection.h>
#include <Mesh/SkeletalMesh/SkeletalMeshRenderData.h>
#include <Mesh/SkeletalMesh/SkinnedMeshLodVertices.h>
#include <Mesh/StaticMesh/StaticMeshLodVertices.h>
#include <Mesh/StaticMesh/StaticMeshRenderData.h>
#include <Mesh/Tests/SkinnedLodTestSupport.h>
#include <Mesh/Tests/StaticMeshLodTestSupport.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <TestSupport/Test.h>

#include "../Private/PlumeMeshUvMapping.h"
#include "../Private/PlumeUvMappingCache.h"
#include "../Private/PlumeUvLookupRows.h"
#include "../Private/PlumeUvTriangleSearch.h"
#include "../Private/SkeletalMeshPortNames.h"
#include "EnginePlumeSkeletalMeshScene.h"
#include "EnginePlumeSkeletalMeshWorld.h"

// PU8g4d SkeletalMesh 포트 UV 찾기 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.21.8-Pu8g4UvMapping.ko.md "시험"). 함수 둘은 손으로 쓴 UV 사각형 스킨 LOD의 매핑을 장면
// 인스턴스 칸에 두고 VM 프로그램 하나로 부른다(StaticMesh 시험과 같은 UV·같은 결과 — 출력 칸만
// Coord 꼴). 초기화의 매핑 열기·캐시 공유·경고는 쿠킹 스킨 메시를 로드하는 World 틀에서 본다. 찾기
// 트리 자체는 StaticMesh UV 시험과 EnginePlumeUvLookupGoldenTests.cpp가 본다.
namespace engine_plume_skeletal_mesh_uv_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_skeletal_mesh_world_test;
namespace names = rocks::skeletal_mesh_port;
using Mode = PlumeSkeletalMeshSourceMode;
using plume_compiler_test::PlumeCompilerTestLogs;
using skinned_lod_test_support::SkinnedLodLayout;
using skinned_lod_test_support::SkinnedLodVertex;

constexpr StringView UvSetWarning =
    "Plume port SkeletalMeshPort of system {System} cannot build a UV mapping for UV set {UvSet} - "
    "mesh {Mesh} has {Count} UV channels";
constexpr uint32 UvMeshVertices = 4;
constexpr uint32 UvMeshTriangles = 3;
constexpr uint32 UvMeshElements = 2;
constexpr float UvTolerance = 1.0e-4f;
constexpr float BaryTolerance = 1.0e-6f;
// 출력: Coord(BaryCoord 0–2·Tri 3)·IsValid 4다.
constexpr uint32 LookupOutputs = 5;
constexpr uint32 BaryOutput = 0;
constexpr uint32 TriangleOutput = 3;
constexpr uint32 ValidOutput = 4;
constexpr float QuadUvs[UvMeshVertices][2] = {
    {0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}};
// 삼각형 0(0-1-2 — 대각선 아래)·1(0-2-3 — 위)과 꼭짓점이 한 정점인 퇴화 삼각형 2(트리에 들지
// 않음)다.
constexpr uint32 QuadIndices[UvMeshTriangles * 3] = {0, 1, 2, 0, 2, 3, 1, 1, 1};

// UV 사각형 스킨 LOD다(정점 넷 — 위치 = 10 × UV, 모두 뼈 0에 무게 255, UV 채널 하나).
struct UvSkinnedQuad {
    UvSkinnedQuad() noexcept : data(SceneAllocator()), bytes(SceneAllocator()) {
        SkinnedLodVertex vertices[UvMeshVertices];
        for (uint32 vertex = 0; vertex < UvMeshVertices; ++vertex) {
            const Vec2 uv(QuadUvs[vertex][0], QuadUvs[vertex][1]);
            vertices[vertex].base.position = Vec3(10.0f * uv.x, 10.0f * uv.y, 0.0f);
            vertices[vertex].base.uvs[0] = uv;
            vertices[vertex].bones[0] = 0;
            vertices[vertex].weights[0] = 255;
        }

        SkinnedLodLayout layout;
        layout.boneMapSize = 1;
        auto lod = data.lods.TryEmplaceBack(SceneAllocator());
        if (!lod || !skinned_lod_test_support::WriteSkinnedLod(
                        *lod.Value(), bytes, Span<const SkinnedLodVertex>(vertices),
                        Span<const uint32>(QuadIndices), layout)) {
            return;
        }

        auto opened = SkinnedMeshLodVertices::Open(data, 1, {}, 0, bytes.View());
        if (!opened) {
            return;
        }

        window.Emplace(opened.Value());
    }

    // UV 셋 0의 매핑이다(lease 없음 — 이 값이 byte를 쥔다). 실패하면 빈 포인터다.
    SharedPtr<const PlumeMeshUvMapping> Mapping() const noexcept {
        if (!window.HasValue()) {
            return {};
        }

        auto made = SharedPtr<PlumeMeshUvMapping>::TryMake(SceneAllocator(), SceneAllocator(),
                                                           AssetLease(), *window, 0);
        if (!made || !made.Value()->Build()) {
            return {};
        }

        return SharedPtr<const PlumeMeshUvMapping>(Move(made.Value()));
    }

    SkeletalMeshRenderData data;
    Array<uint8> bytes;
    Optional<SkinnedMeshLodVertices> window;
};

// 같은 UV의 정적 메시 LOD 창이다(한 캐시에 두 창 타입이 같이 있음을 보는 데만 쓴다).
struct UvStaticQuad {
    UvStaticQuad() noexcept : data(SceneAllocator()), bytes(SceneAllocator()) {
        using static_mesh_lod_test_support::LodLayout;
        using static_mesh_lod_test_support::LodVertex;
        LodVertex vertices[UvMeshVertices];
        for (uint32 vertex = 0; vertex < UvMeshVertices; ++vertex) {
            const Vec2 uv(QuadUvs[vertex][0], QuadUvs[vertex][1]);
            vertices[vertex].position = Vec3(10.0f * uv.x, 10.0f * uv.y, 0.0f);
            vertices[vertex].uvs[0] = uv;
        }

        auto lod = data.lods.TryEmplaceBack(data.lods.GetAllocator());
        if (!lod || !static_mesh_lod_test_support::WriteLod(
                        *lod.Value(), bytes, Span<const LodVertex>(vertices),
                        Span<const uint32>(QuadIndices), LodLayout{})) {
            return;
        }

        MeshRenderSection section;
        section.triangleCount = UvMeshTriangles;
        section.maxVertex = UvMeshVertices - 1;
        if (!lod.Value()->sections.TryPushBack(section)) {
            return;
        }

        auto opened = StaticMeshLodVertices::Open(data, 0, bytes.View());
        if (opened) {
            window.Emplace(opened.Value());
        }
    }

    StaticMeshRenderData data;
    Array<uint8> bytes;
    Optional<StaticMeshLodVertices> window;
};

uint32 BoolBits(bool value) noexcept {
    return value ? static_cast<uint32>(PortVmTrue) : 0u;
}

// 찾은 결과 한 행이 (triangle, bary)인가다(못 찾으면 triangle −1·좌표 0·IsValid 거짓).
bool Lookup(const PortVmResult& result, int32 row, int32 triangle, const Vec3& bary) noexcept {
    const Vec3 got = result.Vec(row, BaryOutput);
    return result.Int(row, TriangleOutput) == triangle &&
           math::Abs(got.x - bary.x) <= BaryTolerance &&
           math::Abs(got.y - bary.y) <= BaryTolerance &&
           math::Abs(got.z - bary.z) <= BaryTolerance &&
           result.Int(row, ValidOutput) == (triangle == PlumeUvNoTriangle ? 0 : PortVmTrue);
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
    explicit UvLookupCompiled(Allocator& allocator,
                              StringView function = names::GetTriangleCoordAtUV) noexcept {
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

// 기본 메시 mesh를 쓰는 인스턴스를 로드 뒤 다시 만든다(메시 준비 뒤 초기화).
bool Load(SkeletalMeshWorldRig& rig, SkinnedPortInstance& port) noexcept {
    if (!rig.Settle()) {
        return false;
    }

    if (port.Tick()) {
        port.Rebuild();
    }

    return port.MeshValid();
}

// GetTriangleCoordAtUV: 삼각형 둘·못 찾음·Enabled 거짓·대각선 위 점(허용치 0이면 못 찾음, 1e-4면 첫
// 삼각형). 매핑이 없으면 모든 행이 (−1, 0)·거짓이다. 값은 StaticMesh 포트와 같다.
TEST(EnginePlumeSkeletalMeshUv_AtUv) {
    UvSkinnedQuad uv;
    REQUIRE(uv.window.HasValue());
    SkeletalMeshScene skeleton;
    SkeletalMeshSceneState scene(skeleton);
    REQUIRE((skeleton.ready && scene.ready));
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

    const PortVmResult none = scene.Run(names::GetTriangleCoordAtUV, inputs, Rows);
    REQUIRE(none.ran);
    REQUIRE(none.outputs == LookupOutputs);
    for (int32 row = 0; row < Rows; ++row) {
        CHECK(Lookup(none, row, PlumeUvNoTriangle, Vec3(0.0f, 0.0f, 0.0f)));
    }

    scene.state.uvMapping = uv.Mapping();
    REQUIRE(scene.state.uvMapping);
    CHECK(scene.state.uvMapping->Tree().ElementCount() == UvMeshElements);
    const PortVmResult found = scene.Run(names::GetTriangleCoordAtUV, inputs, Rows);
    REQUIRE(found.ran);
    CHECK(Lookup(found, 0, 0, Vec3(0.25f, 0.5f, 0.25f)));
    CHECK(Lookup(found, 1, 1, Vec3(0.25f, 0.25f, 0.5f)));
    CHECK(Lookup(found, 2, PlumeUvNoTriangle, Vec3(0.0f, 0.0f, 0.0f)));
    CHECK(Lookup(found, 3, PlumeUvNoTriangle, Vec3(0.0f, 0.0f, 0.0f)));
    CHECK(Lookup(found, 4, PlumeUvNoTriangle, Vec3(0.0f, 0.0f, 0.0f)));
    CHECK(Lookup(found, 5, 0, Vec3(0.5f, 0.0f, 0.5f)));
}

// GetTriangleCoordInAabb: box마다 겹치는 첫 삼각형과 box 중심 좌표, 겹침 없음·Enabled 거짓은
// −1이다. 매핑이 없으면 모든 행이 (−1, 0)·거짓이다.
TEST(EnginePlumeSkeletalMeshUv_InAabb) {
    UvSkinnedQuad uv;
    REQUIRE(uv.window.HasValue());
    SkeletalMeshScene skeleton;
    SkeletalMeshSceneState scene(skeleton);
    REQUIRE((skeleton.ready && scene.ready));
    constexpr int32 Rows = 4;
    constexpr uint32 Inputs = 5;
    uint32 bits[Rows * Inputs];
    InRow(bits + 0 * Inputs, true, 0.5f, 0.0f, 1.0f, 0.4f);
    InRow(bits + 1 * Inputs, true, 0.1f, 0.6f, 0.3f, 0.9f);
    InRow(bits + 2 * Inputs, true, 2.0f, 2.0f, 3.0f, 3.0f);
    InRow(bits + 3 * Inputs, false, 0.5f, 0.0f, 1.0f, 0.4f);
    const Span<const uint32> inputs(bits);
    const PortVmResult none = scene.Run(names::GetTriangleCoordInAabb, inputs, Rows);
    REQUIRE(none.ran);
    REQUIRE(none.outputs == LookupOutputs);
    for (int32 row = 0; row < Rows; ++row) {
        CHECK(Lookup(none, row, PlumeUvNoTriangle, Vec3(0.0f, 0.0f, 0.0f)));
    }

    scene.state.uvMapping = uv.Mapping();
    REQUIRE(scene.state.uvMapping);
    const PortVmResult found = scene.Run(names::GetTriangleCoordInAabb, inputs, Rows);
    REQUIRE(found.ran);
    // 중심 (0.75, 0.2)은 삼각형 0, (0.2, 0.75)는 삼각형 1이다.
    CHECK(Lookup(found, 0, 0, Vec3(0.25f, 0.55f, 0.2f)));
    CHECK(Lookup(found, 1, 1, Vec3(0.25f, 0.2f, 0.55f)));
    CHECK(Lookup(found, 2, PlumeUvNoTriangle, Vec3(0.0f, 0.0f, 0.0f)));
    CHECK(Lookup(found, 3, PlumeUvNoTriangle, Vec3(0.0f, 0.0f, 0.0f)));
}

// 초기화: UV 찾기를 결합한 시스템의 인스턴스는 World 캐시의 매핑을 쥔다(GetTriangleCoordInAabb만
// 결합해도). 같은 (메시, LOD, UV 셋)의 인스턴스 둘은 한 매핑을 같이 쥐고, 찾기를 결합하지 않은
// 시스템은 열지 않는다. 정적 메시 매핑도 한 캐시에 같이 있다. 모두 놓으면 다음 phase 0 정리에서
// 캐시 항목이 빠진다.
TEST(EnginePlumeSkeletalMeshUv_InitSharesMapping) {
    SkeletalMeshWorldRig rig;
    REQUIRE(rig.ready);
    PlumeSystemInstance* instance = rig.AddEffect(ObjectHandle{});
    REQUIRE(instance != nullptr);
    UvLookupCompiled lookup(rig.allocator);
    UvLookupCompiled box(rig.allocator, names::GetTriangleCoordInAabb);
    REQUIRE((lookup.ready && box.ready));
    PlumeUvMappingCache* cache = rig.plume->UvMappings();
    REQUIRE(cache != nullptr);

    SkinnedPortInstance first(rig.allocator, SkinnedSettings(rig, Mode::Default, MeshUvQuad),
                              instance, &lookup.compiled);
    SkinnedPortInstance second(rig.allocator, SkinnedSettings(rig, Mode::Default, MeshUvQuad),
                               instance, &lookup.compiled);
    SkinnedPortInstance plain(rig.allocator, SkinnedSettings(rig, Mode::Default, MeshUvQuad),
                              instance);
    SkinnedPortInstance boxed(rig.allocator, SkinnedSettings(rig, Mode::Default, MeshUvQuad),
                              instance, &box.compiled);
    REQUIRE(Load(rig, first));
    REQUIRE(Load(rig, second));
    REQUIRE(Load(rig, plain));
    REQUIRE(Load(rig, boxed));
    CHECK(first.State().uvMappingUsed);
    CHECK(boxed.State().uvMappingUsed);
    CHECK(!plain.State().uvMappingUsed);
    REQUIRE(first.State().uvMapping);
    CHECK(first.State().uvMapping.Get() == second.State().uvMapping.Get());
    CHECK(first.State().uvMapping.Get() == boxed.State().uvMapping.Get());
    CHECK(first.State().uvMapping->UvSet() == 0);
    CHECK(first.State().uvMapping->Tree().ElementCount() == UvMeshElements);
    CHECK(!plain.State().uvMapping);
    CHECK(cache->Size() == 1);

    // 정적 메시 창의 매핑도 같은 캐시에 따로 든다(key의 메시 handle이 다르다).
    UvStaticQuad staticQuad;
    REQUIRE(staticQuad.window.HasValue());
    {
        auto staticMapping = cache->Acquire(*rig.manager, first.State().lease, ObjectHandle{}, 0, 0,
                                            *staticQuad.window);
        REQUIRE(staticMapping);
        CHECK(staticMapping.Value().Get() != first.State().uvMapping.Get());
        CHECK(cache->Size() == 2);
    }

    // 쥔 인스턴스가 있으면 정리가 남긴다(정적 매핑은 캐시만 쥐어 빠진다).
    REQUIRE(rig.Tick());
    CHECK(cache->Size() == 1);
    first.Destroy();
    second.Destroy();
    REQUIRE(rig.Tick());
    CHECK(cache->Size() == 1);
    boxed.Destroy();
    REQUIRE(rig.Tick());
    CHECK(cache->Size() == 0);
}

// 쿠킹 메시(MeshUvQuad)의 매핑으로 VM 찾기가 그 삼각형과 좌표를 낸다. 애니메이션한 컴포넌트에서
// 읽어도 매핑은 bind UV 기준이라 같은 매핑(같은 캐시 항목)·같은 결과다.
TEST(EnginePlumeSkeletalMeshUv_EndToEndAnimated) {
    SkeletalMeshWorldRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle posed = rig.AddPoseable(rig.SpawnActor(), MeshUvQuad);
    REQUIRE(!posed.IsNull());
    REQUIRE(rig.SettleAndTick());
    REQUIRE(rig.Loaded(posed));
    PlumeSystemInstance* instance = rig.AddEffect(ObjectHandle{});
    REQUIRE(instance != nullptr);
    UvLookupCompiled lookup(rig.allocator);
    REQUIRE(lookup.ready);
    SkinnedPortInstance bind(rig.allocator, SkinnedSettings(rig, Mode::Default, MeshUvQuad),
                             instance, &lookup.compiled);
    REQUIRE(Load(rig, bind));
    SkeletalMeshPortSettings settings = SkinnedSettings(rig, Mode::Source);
    settings.sourceComponent = posed;
    SkinnedPortInstance animated(rig.allocator, Move(settings), instance, &lookup.compiled);
    REQUIRE(animated.MeshValid());
    REQUIRE(rig.PoseBone(posed, "leg", Vec3d(30.0, -20.0, 5.0)));
    REQUIRE(rig.Tick());
    REQUIRE((bind.State().uvMapping && animated.State().uvMapping));
    CHECK(bind.State().uvMapping.Get() == animated.State().uvMapping.Get());

    constexpr int32 Rows = 3;
    constexpr uint32 Inputs = 4;
    uint32 bits[Rows * Inputs];
    AtRow(bits + 0 * Inputs, true, 0.75f, 0.25f, UvTolerance);
    AtRow(bits + 1 * Inputs, true, 0.25f, 0.75f, UvTolerance);
    AtRow(bits + 2 * Inputs, true, 0.75f, 0.25f, UvTolerance);
    // Enabled는 0이 아니면 참이다(1도).
    bits[2 * Inputs] = 1;
    for (SkinnedPortInstance* port : {&bind, &animated}) {
        const PortVmResult found =
            RunPortVm(names::Type, names::FunctionVersion, port->runtime, port->storage,
                      names::GetTriangleCoordAtUV, Span<const uint32>(bits), Rows);
        REQUIRE(found.ran);
        // 삼각형 0은 꼭짓점 0·2·1(UV (0, 0)·(1, 1)·(1, 0)), 1은 0·3·2(UV (0, 0)·(0, 1)·(1, 1))다
        // (AppendSkinnedQuad 차례).
        CHECK(Lookup(found, 0, 0, Vec3(0.25f, 0.25f, 0.5f)));
        CHECK(Lookup(found, 1, 1, Vec3(0.25f, 0.5f, 0.25f)));
        CHECK(Lookup(found, 2, 0, Vec3(0.25f, 0.25f, 0.5f)));
    }
}

// 찾기 결과 무게중심을 float로 줄일 때(PUD385): float 범위 밖 유한 값은 ±최대 float, 범위 안 값은
// 그대로 줄인 값과 bit가 같고, ±inf와 NaN은 그대로다(UE와 같은 정의된 변환).
TEST(EnginePlumeSkeletalMeshUv_BaryToFloat) {
    const double finiteMax = NumericLimits<double>::Max();
    const double infinity = finiteMax * 2.0;
    const float floatMax = NumericLimits<float>::Max();
    CHECK(PlumeUvBaryToFloat(1e300) == floatMax);
    CHECK(PlumeUvBaryToFloat(-1e300) == -floatMax);
    CHECK(PlumeUvBaryToFloat(finiteMax) == floatMax);
    CHECK(PlumeUvBaryToFloat(static_cast<double>(floatMax)) == floatMax);
    CHECK(PlumeUvBaryToFloat(0.25) == 0.25f);
    CHECK(PlumeUvBaryToFloat(-3.5e38) == -floatMax);
    CHECK(PlumeUvBaryToFloat(1.0 / 3.0) == static_cast<float>(1.0 / 3.0));
    CHECK(PlumeUvBaryToFloat(infinity) > floatMax);
    CHECK(PlumeUvBaryToFloat(-infinity) < -floatMax);
    CHECK(math::IsNaN(PlumeUvBaryToFloat(infinity - infinity)));
}

// uvSetIndex가 LOD UV 채널 수 이상이거나 음수면 인스턴스마다 Warning 한 번·매핑 없음이다(UE는
// 채널 수 이상을 경고 없이 매핑 없음으로, 음수는 범위 밖 채널을 읽음 — PUD350). 정점 창이 없는
// 서버 쿠킹 메시는 이 경고가 없다(메시 검사가 이미 알림).
TEST(EnginePlumeSkeletalMeshUv_UvSetOutOfRange) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    SkeletalMeshWorldRig rig;
    REQUIRE(rig.ready);
    PlumeSystemInstance* instance = rig.AddEffect(ObjectHandle{});
    REQUIRE(instance != nullptr);
    UvLookupCompiled lookup(rig.allocator);
    REQUIRE(lookup.ready);
    usize warnings = 0;
    for (const int32 uvSet : {1, -5}) {
        SkeletalMeshPortSettings settings = SkinnedSettings(rig, Mode::Default, MeshUvQuad);
        settings.uvSetIndex = uvSet;
        SkinnedPortInstance port(rig.allocator, Move(settings), instance, &lookup.compiled);
        REQUIRE(Load(rig, port));
        REQUIRE(port.State().lod.HasValue());
        REQUIRE(port.State().lod->TexCoordChannels() == 1);
        CHECK(port.State().uvMappingUsed);
        CHECK(!port.State().uvMapping);
        CHECK(!port.Tick());
        CHECK(!port.State().uvMapping);
        ++warnings;
        CHECK(logs.Count(LogLevel::Warning, UvSetWarning) == warnings);
    }

    CHECK(rig.plume->UvMappings()->Size() == 0);
    SkinnedPortInstance server(rig.allocator, SkinnedSettings(rig, Mode::Default, MeshServer),
                               instance, &lookup.compiled);
    REQUIRE(Load(rig, server));
    CHECK(!server.State().lod.HasValue());
    CHECK(!server.State().uvMapping);
    CHECK(logs.Count(LogLevel::Warning, UvSetWarning) == warnings);
}

} // namespace engine_plume_skeletal_mesh_uv_tests_file
