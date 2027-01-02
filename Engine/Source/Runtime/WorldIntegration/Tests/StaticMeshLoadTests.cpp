#include "NavigationNoticeRecorder.h"
#include "RenderSceneTestSupport.h"
#include <AssetRuntime/Tests/LoaderTestSupport.h>
#include <AssetRuntime/Tests/SavedEntriesPreparer.h>
#include <RenderBase/Tests/LogErrorCapture.h>

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <GraphicsTypes/IndexFormat.h>
#include <GraphicsTypes/VertexFormat.h>
#include <Material/Material.generated.h>
#include <Material/MaterialBase.generated.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMeshCollisionSource.h>
#include <Meta/GeneratedType.h>
#include <Object/EditObjects.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Physics/PhysicsShapeCook.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <PhysicsAssets/PhysicalMaterialMask.generated.h>
#include <PhysicsAssets/PhysicalMaterialMask.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/WorldCollision.h>
#include <World/Tests/ComponentEditTestSupport.h>
#include <World/World.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Physics/BodyMaterialResolverSubsystem.h>
#include <WorldIntegration/WorldIntegrationTypes.h>
#include <math.h>

// 컴포넌트 에셋 로드 시험이다(Docs/Design/EngineRuntime 33.7절 — PH6c1). 쿠킹 StaticMesh 패키지를
// 손으로 돌리는 로더 IO·worker 위의 AssetManager로 읽고, World의 ComponentAssetLoader가 메시
// 컴포넌트에 로드 사본을 넣는다. 순서는 모두 시험이 정한다(Settle·Tick — 시간에 기대지 않는다).
namespace static_mesh_load_tests_file {

using namespace rocks;
#if ROCKS_WITH_EDITOR_DATA
using namespace component_edit_test_support;
#endif
using namespace rocks::asset_test;

constexpr double FrameSeconds = 1.0 / 60.0;
// 시험 메시 id다(FixedId 하위 값 — 매니페스트는 id 오름차순).
constexpr uint64 MeshA = 21;
constexpr uint64 MeshB = 22;
constexpr uint64 MeshC = 23;
// convex 정육면체 하나와 옆의 테이퍼드 캡슐을 가진 메시다(PhysicsModule 7.1.27절 — 원소
// transform이 convex를 위로 올린다).
constexpr uint64 MeshD = 24;
// convex bulk 참조(점·index)를 바꿔 넣은 손상 메시다(로드 실패).
constexpr uint64 MeshE = 25;
// 메시 기본 충돌 값 메시다(7.1.28절 — 시험 World 표는 비어 있다): F는 "Custom"·QueryOnly·
// WorldDynamic, G는 표에 없는 이름, H는 "Custom"·Pawn. 모두 ±HalfF 상자 충돌이다.
constexpr uint64 MeshF = 26;
constexpr uint64 MeshG = 27;
constexpr uint64 MeshH = 28;
// 삼각형 메시 시험 메시다(PhysicsModule 7.1.29절 PH6d1b). Tri: Default — 상자 + 렌더 LOD(충돌
// 켠 섹션 x = TriangleX, 끈 섹션 x = HiddenX). TriWide: ComplexAsSimple — 상자 + LOD 둘(LOD 0은
// 16비트 x = CoarseX, LOD 1은 32비트 Tri와 같은 두 섹션을 바꾼 순서, lodForCollision은 끝 너머라
// LOD 1). TriSac: SimpleAsComplex — 상자 + 렌더 LOD(삼각형을 읽지 않는다). TriOnly: SimpleAsComplex
// — 단순 형상 없이 렌더 LOD(삼각형을 읽는다, lodForCollision이 음수라 LOD 0). TriCorrupt: 범위 밖
// index. TriServer: stream 없는 LOD. TriExplicit: Tri와 같고 SimpleAndComplex를 값으로 둔다.
// TriBare: ComplexAsSimple — 단순 형상 없이 Tri의 렌더 LOD. TriExplicit만 양면 충돌이다.
constexpr uint64 MeshTri = 29;
constexpr uint64 MeshTriWide = 30;
constexpr uint64 MeshTriSac = 31;
constexpr uint64 MeshTriOnly = 32;
constexpr uint64 MeshTriCorrupt = 33;
constexpr uint64 MeshTriServer = 34;
constexpr uint64 MeshTriExplicit = 35;
constexpr uint64 MeshTriBare = 36;
// 쿠킹 물리 형상 메시다(PhysicsModule 7.1.30절 PH6e3b). CookedHull: D의 convex(점·transform)와 그
// 쿠킹 hull(렌더 LOD 없음). CookedTri: stream 없는 LOD(TriServer와 같다)와 Tri 평면 삼각형의 쿠킹
// 메시(Default, 단순 형상 없음). CookedStale: CookedHull과 같고 쿠킹 형식 patch 판이 다르다.
// CookedCount: convex 하나에 쿠킹 convex ref 둘(로드 실패). CookedTriStale: Tri의 렌더 LOD(원천
// 있음, 단순 형상 없음)와 형식 patch 판이 다른 쿠킹 삼각형. CookedSac: SimpleAsComplex — 상자 +
// Tri의 렌더 LOD + 쿠킹 삼각형(complex 삼각형을 쓰지 않는다).
constexpr uint64 MeshCookedHull = 37;
constexpr uint64 MeshCookedTri = 38;
constexpr uint64 MeshCookedStale = 39;
constexpr uint64 MeshCookedCount = 40;
constexpr uint64 MeshCookedTriStale = 41;
constexpr uint64 MeshCookedSac = 42;
// 물리 재질 시험 패키지다(PhysicsModule 7.1.31절 PH7a2). MaterialIce: PhysicalMaterial(마찰
// 0.05·Min, 밀도 2, 거듭제곱 1). MaterialBad: 반발 2(범위 밖). MeshIce·MeshBadMaterial: ±HalfA 상자
// 메시이고 메시 물리 재질이 각각 MaterialIce·MaterialBad다(hard 참조 — 재질 패키지가 의존으로 함께
// 로드).
constexpr uint64 MaterialIce = 43;
constexpr uint64 MaterialBad = 44;
constexpr uint64 MeshIce = 45;
constexpr uint64 MeshBadMaterial = 46;
// 머티리얼 물리 재질 시험 패키지다(PhysicsModule 7.1.32절 PH7b1b). MaterialSurfaceIce:
// Material(물리 재질 MaterialIce — hard). MaterialSurfacePlain: 물리 재질 없는 Material(엔진 기본).
// MeshSlotIce: ±HalfA 상자 메시이고 슬롯 0 머티리얼이 MaterialSurfaceIce다(메시 물리 재질 없음).
constexpr uint64 MaterialSurfaceIce = 47;
constexpr uint64 MaterialSurfacePlain = 48;
constexpr uint64 MeshSlotIce = 49;
// 두 섹션 삼각형 메시다(PH7b2 — Tri의 렌더 LOD에서 두 섹션 모두 충돌 켬, 섹션 1(x = HiddenX)은
// 머티리얼 슬롯 1이고 그 메시 슬롯 머티리얼이 MaterialSurfaceIce다). 슬롯 2개다.
constexpr uint64 MeshTriSlots = 50;
constexpr usize SlotsTriSlots = 2;
// 마찰 1·Max PhysicalMaterial이다(override와 슬롯 교차 시험 — 얼음과 구별된다).
constexpr uint64 MaterialGrip = 51;
// 물리 재질 마스크를 쓰는 메시다(PhysicsModule 14.6절). 단순 형상이 없다. TriUv: Tri의 렌더 LOD에
// UV 채널 하나. CookedTriUv: CookedTri에 쿠킹한 UV 채널 둘. CookedTriUvShort: 그 UV의 길이가
// 짧다(로드 실패). CookedTriUvCount: 렌더 LOD와 쿠킹 삼각형은 하나인데 UV가 삼각형 둘이다.
// CookedTriUvLod: CookedTriUvCount와 같고 UV도 삼각형 하나다. CookedTriUvOther: CookedTriUvCount와
// 같고 쿠킹 삼각형을 다른 메시에서 만들었다는 표시가 있다.
constexpr uint64 MeshTriUv = 52;
constexpr uint64 MeshCookedTriUv = 53;
constexpr uint64 MeshCookedTriUvShort = 54;
constexpr uint64 MeshCookedTriUvCount = 55;
constexpr uint64 MeshCookedTriUvLod = 56;
constexpr uint64 MeshCookedTriUvOther = 57;
// 물리 재질 마스크 시험 패키지다(PhysicsModule 14.8절). MaskRed: 빨강 텍셀 하나(UV 채널 0).
// MaskFar: 같고 메시에 없는 UV 채널을 읽는다. MaterialMasked·MaterialMaskedFar: 그 마스크와 빨강
// 칸의 MaterialGrip을 가진 Material. MeshMasked: CookedTriUv에 삼각형 슬롯과 슬롯 0의
// MaterialMasked를 더한 메시. MeshMaskedNoUv: 같고 마스크를 켜지 않아 UV가 없다.
constexpr uint64 MaskRed = 58;
constexpr uint64 MaskFar = 59;
constexpr uint64 MaterialMasked = 60;
constexpr uint64 MaterialMaskedFar = 61;
constexpr uint64 MeshMasked = 62;
constexpr uint64 MeshMaskedNoUv = 63;
constexpr uint32 FarUvChannel = 5;
constexpr uint32 CookedUvChannels = 2;
constexpr float GripFriction = 1.0f;
constexpr float IceFriction = 0.05f;
constexpr float IceDensity = 2.0f;
constexpr float BadRestitution = 2.0f;
// 매니페스트에 없는 id다.
constexpr uint64 MissingMesh = 99;
// 메시마다 다른 슬롯 수·반 크기로 어느 사본인지 가린다.
constexpr usize SlotsA = 2;
constexpr usize SlotsB = 3;
constexpr usize SlotsC = 1;
constexpr double HalfA = 10.0;
constexpr double HalfB = 20.0;
constexpr double HalfC = 30.0;
constexpr usize SlotsD = 1;
constexpr double HalfD = 15.0;
// MeshD convex 원소 transform의 위 이동(cm)이다. 굽힌 점의 윗면은 HalfD + ConvexLiftD다.
constexpr double ConvexLiftD = 5.0;
// MeshD 테이퍼드 캡슐 중심 x(원점 trace에 닿지 않는 옆)와 크기다.
constexpr double TaperedSideX = 200.0;
constexpr float TaperedRadiusD = 5.0f;
constexpr float TaperedLengthD = 10.0f;
constexpr usize SlotsE = 1;
constexpr usize SlotsF = 1;
constexpr double HalfF = 10.0;
// MeshG 기본 충돌 profile 이름이다(시험 World 표에 없다).
constexpr const char* MeshGProfile = "MeshProfile";
// 충돌 시험의 line trace 끝점 높이(메시보다 높고 낮게)와 hit 위치 허용치(Jolt float)다.
constexpr double TraceHeight = 100.0;
// 삼각형 메시 시험 값(cm)이다: 상자 반폭, 삼각형 평면 x(PA06 — 렌더 순서 A·B·C의 앞면은 −X), 끈
// 섹션·LOD 0 삼각형 평면 x, 삼각형 변 길이, +X ray 시작 x(상자 밖)·y·z·길이, 끝 너머 LOD 번호, 범위
// 밖 index.
constexpr double HalfTri = 10.0;
constexpr double TriangleX = 100.0;
constexpr double HiddenX = 50.0;
constexpr double CoarseX = 80.0;
constexpr double TriangleEdge = 10.0;
constexpr double RayStartX = 20.0;
constexpr double RayInside = 2.0;
constexpr double RayLength = 200.0;
constexpr int32 LodBeyondLast = 7;
constexpr int32 LodBelowFirst = -3;
constexpr uint32 CorruptIndex = 9;
constexpr uint32 PlaneVertices = 3;
// 렌더 LOD가 없는 Default 메시(A–H)를 넣을 때 삼각형 미룸 Warning 수다(NoRenderLods — 7.1.29절
// PH6d1b). 단순 형상이 있는 SimpleAsComplex가 아니면 complex 충돌이 비어 알린다.
constexpr uint32 NoRenderLodWarnings = 1;
constexpr double HitTolerance = 1.0e-3;
// 원기둥 시험 값이다(CY2): 읽기 시험 원기둥의 옆 자리 y, 기본 CollisionCylinder(length 1)의 반높이.
constexpr double CylinderSideY = 20.0;
constexpr double DefaultCylinderHalf = 0.5;
// 변환 시험의 회전 반각(라디안 — yaw 45도, pitch 90도)과 쿼터니언 비교 허용치다.
constexpr double YawHalfRadians = math::DegreesToRadians(22.5);
constexpr double PitchHalfRadians = math::DegreesToRadians(45.0);
constexpr double QuatTolerance = 1.0e-12;

bool Near(const Quatd& value, const Quatd& expected) noexcept {
    return fabs(value.x - expected.x) <= QuatTolerance &&
           fabs(value.y - expected.y) <= QuatTolerance &&
           fabs(value.z - expected.z) <= QuatTolerance &&
           fabs(value.w - expected.w) <= QuatTolerance;
}
// 정육면체 꼭짓점 수다.
constexpr uint32 CubeCorners = 8;
// 재진입 시험이 통지 안에서 더 요청하는 slot 수다(표 rehash를 일으킬 만큼).
constexpr uint32 ReentrantSlots = 16;

class EmptyActor final : public Actor {
    ROCKS_NATIVE_TYPE(EmptyActor, Actor, 0x7a1c5e93d04b2f68ull, 0x91e2d4b7a36c5f08ull)

public:
    explicit EmptyActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// loader를 직접 쓰는 시험 컴포넌트다(재진입 시험 — 33.3절 2).
class SlotProbe final : public Component {
    ROCKS_NATIVE_TYPE(SlotProbe, Component, 0x3be8a1f2c7d94056ull, 0xa4f17c29e05b6d83ull)

public:
    explicit SlotProbe(Allocator& allocator) noexcept : Component(allocator) {
    }
};

// Render 상태를 원하는 메시 컴포넌트다(사본이 들어가고 빠질 때 Render 다시 만들기를 센다 —
// 33.4절).
class RenderProbeMesh final : public StaticMeshComponent {
    ROCKS_NATIVE_TYPE(RenderProbeMesh, StaticMeshComponent, 0x5d02e9b7f1a46c38ull,
                      0xc8b3a5e10f7d2946ull)

public:
    explicit RenderProbeMesh(Allocator& allocator) noexcept : StaticMeshComponent(allocator) {
    }

    uint32 renderCreates = 0;

    // 물리가 받을 형상 원소 수다(BuildBodyGeometry 그대로). 원소가 있으면 첫 원소를 first에 쓴다.
    usize GeometryElements(BodyShapeElement& first, BodyShapeElement* last) const noexcept {
        SystemAllocator allocator;
        BodyGeometry geometry(allocator);
        if (!BuildBodyGeometry(geometry)) {
            return 0;
        }

        if (!geometry.IsEmpty()) {
            first = geometry.View()[0];
            if (last != nullptr) {
                *last = geometry.View()[geometry.Size() - 1];
            }
        }

        return geometry.Size();
    }

protected:
    bool WantsSystemState(SystemStateKind kind) const noexcept override {
        return kind == SystemStateKind::Render || StaticMeshComponent::WantsSystemState(kind);
    }

    Result<void> CreateSystemState(SystemStateKind kind) noexcept override {
        if (kind == SystemStateKind::Render) {
            ++renderCreates;
            return Result<void>::Success();
        }

        return StaticMeshComponent::CreateSystemState(kind);
    }

    void DestroySystemState(SystemStateKind kind) noexcept override {
        if (kind != SystemStateKind::Render) {
            StaticMeshComponent::DestroySystemState(kind);
        }
    }
};

// 재진입 시험 통지 기록이다.
struct ProbeLog {
    uint32 notices = 0;
    uint32 leases = 0;
    // 참이면 slot 0 통지 안에서 slot 1..ReentrantSlots를 secondAsset으로 요청한다.
    bool requestMore = false;
    // 참이면 slot 0 통지 안에서 slot 0을 놓는다.
    bool releaseOwn = false;
    AssetId secondAsset;
    ErrorCode moreError = ErrorCode::None;
};

ProbeLog probeLog;

void OnProbeReady(const ComponentAssetReady& ready) noexcept {
    ++probeLog.notices;
    probeLog.leases += ready.lease != nullptr && ready.lease->IsValid() ? 1u : 0u;
    auto* loader = ready.world->GetSubsystem<ComponentAssetLoader>();
    if (loader == nullptr || ready.slot != 0) {
        return;
    }

    if (probeLog.requestMore) {
        for (uint32 slot = 1; slot <= ReentrantSlots; ++slot) {
            auto requested = loader->Request(ready.component, slot, probeLog.secondAsset, TypeId{},
                                             &OnProbeReady);
            if (!requested) {
                probeLog.moreError = requested.Error();
            }
        }
    }

    if (probeLog.releaseOwn) {
        loader->Release(ready.component, 0);
    }
}

// 메시 컴포넌트의 로드 상태다.
struct MeshView {
    bool loaded = false;
    bool pending = false;
    usize slots = 0;
    Vec3d extent;
    // 컴포넌트 월드 bounds의 extent다(사본이 bounds를 갱신하는지 — 33.4절).
    Vec3d boundsExtent;
};

// 메시 로드 로그 범주의 Warning 수를 센다(33.4절 — 실패가 조용하지 않은지).
class MeshLoadWarnings final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning &&
            event.category == "WorldIntegration.StaticMeshLoad") {
            ++count;
        }

        // override 재질 해석 Warning(PhysicsModule 7.1.31절 PH7a2)은 따로 센다.
        if (event.level == LogLevel::Warning &&
            (event.category == "WorldIntegration.BodyMaterialLoad" ||
             event.category == "WorldIntegration.MaterialLoad" ||
             StringView(event.message)
                 .Contains("physical material override", StringComparison::CaseSensitive))) {
            ++materials;
        }

        // 물리 장면 Warning(ComplexAsSimple 동적 body·메시 시뮬레이션 — 7.1.29절)은 따로 센다.
        if (event.level == LogLevel::Warning && event.category == "Physics") {
            ++physics;
        }

        return Result<void>::Success();
    }

    uint32 count = 0;
    uint32 materials = 0;
    uint32 physics = 0;
};

// Manual 모드 LogSystem에 MeshLoadWarnings를 붙인다(설치는 시험이 LogInstallScope로 한다). 앞
// 시험이 설치 밖에서 버린 기록의 알림은 버리는 설치 하나로 먼저 소비한다.
struct MeshLoadLogs {
    MeshLoadLogs() noexcept : logs(allocator, MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        if (!logs.Start() || !logs.AddSink(warnings)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    // 쌓인 기록을 sink로 보낸 뒤 Warning 수다.
    uint32 Warnings() noexcept {
        (void)logs.Pump();
        return warnings.count;
    }

    // 쌓인 기록을 sink로 보낸 뒤 override 재질 해석 Warning 수다.
    uint32 MaterialWarnings() noexcept {
        (void)logs.Pump();
        return warnings.materials;
    }

    // 쌓인 기록을 sink로 보낸 뒤 물리 장면 Warning 수다.
    uint32 PhysicsWarnings() noexcept {
        (void)logs.Pump();
        return warnings.physics;
    }

    SystemAllocator allocator;
    MeshLoadWarnings warnings;
    LogSystem logs;
};

// x 평면 위 삼각형 정점 셋이다(렌더 순서 A·B·C — 앞면 −X).
void PlaneTriangle(double x, Vec3d* out) noexcept {
    out[0] = Vec3d(x, 0.0, 0.0);
    out[1] = Vec3d(x, TriangleEdge, 0.0);
    out[2] = Vec3d(x, 0.0, TriangleEdge);
}

void PutU32(Array<uint8>& bytes, uint64 offset, uint32 value) noexcept {
    for (uint64 index = 0; index < sizeof(uint32); ++index) {
        bytes[offset + index] = static_cast<uint8>(value >> (index * 8));
    }
}

// 정점마다 다른 UV다.
Vec2 PlaneUv(uint32 vertex) noexcept {
    const auto step = static_cast<float>(vertex);
    return Vec2(0.25f * step, 1.0f - 0.125f * step);
}

// 쿠킹한 모서리 UV다. 채널과 모서리마다 다르다.
Vec2 CookedUv(uint32 channel, uint32 corner) noexcept {
    return Vec2(static_cast<float>(corner), static_cast<float>(channel) + 0.5f);
}

uint64 AlignStream(uint64 value) noexcept {
    return (value + MeshRenderStreamAlignment - 1) & ~(MeshRenderStreamAlignment - 1);
}

// 렌더 LOD 하나를 bulk에 쓰고 mesh에 더한다(위치 Float3, tangent Byte4Snorm 0, 색 없음, uvs면
// PlaneUv 채널 하나, wide면 32비트 index). 삼각형마다 섹션 하나이고 collision[t]가 그 섹션의 충돌
// 켬이다. 섹션 정점 범위는 LOD 전체다(index 값 검사는 bulk를 읽을 때).
bool AddRenderLod(Allocator& allocator, StaticMesh& mesh, MemoryBulkSource& bulk,
                  Span<const Vec3d> positions, Span<const uint32> indices,
                  Span<const bool> collision, bool wide, bool uvs = false) noexcept {
    auto added = mesh.renderData.lods.TryEmplaceBack(mesh.renderData.lods.GetAllocator());
    if (!added) {
        return false;
    }

    StaticMeshRenderLod& lod = *added.Value();
    const auto vertices = static_cast<uint32>(positions.Size());
    const graphics::IndexFormat format =
        wide ? graphics::IndexFormat::UInt32 : graphics::IndexFormat::UInt16;
    const uint64 width = graphics::IndexFormatSize(format);
    constexpr uint64 PositionComponents = 3;
    constexpr uint64 PositionBytes = PositionComponents * sizeof(float);
    constexpr uint64 TangentElements = 2;
    lod.vertexCount = vertices;
    lod.positions.vertexFormat = graphics::VertexFormatNumber(graphics::VertexFormat::Float3);
    lod.positions.offset = 0;
    lod.positions.byteSize = uint64{vertices} * PositionBytes;
    lod.tangentBasis.vertexFormat =
        graphics::VertexFormatNumber(graphics::VertexFormat::Byte4Snorm);
    lod.tangentBasis.offset = AlignStream(lod.positions.byteSize);
    lod.tangentBasis.byteSize = uint64{vertices} *
                                graphics::VertexFormatSize(graphics::VertexFormat::Byte4Snorm) *
                                TangentElements;
    lod.indexFormat = graphics::IndexFormatNumber(format);
    // 스트림은 위치, tangent, UV, index 차례다.
    uint64 streamsEnd = lod.tangentBasis.offset + lod.tangentBasis.byteSize;
    constexpr uint64 UvBytes = 2 * sizeof(float);
    if (uvs) {
        MeshRenderStream stream;
        stream.vertexFormat = graphics::VertexFormatNumber(graphics::VertexFormat::Float2);
        stream.offset = AlignStream(streamsEnd);
        stream.byteSize = uint64{vertices} * UvBytes;
        streamsEnd = stream.offset + stream.byteSize;
        if (!lod.texCoords.TryPushBack(stream)) {
            return false;
        }
    }

    lod.indices.offset = AlignStream(streamsEnd);
    lod.indices.byteSize = indices.Size() * width;
    const uint64 total = lod.indices.offset + lod.indices.byteSize;

    Array<uint8> bytes(allocator);
    if (!bytes.TryReserve(static_cast<usize>(total))) {
        return false;
    }

    for (uint64 index = 0; index < total; ++index) {
        (void)bytes.TryPushBack(uint8{0});
    }

    for (uint32 vertex = 0; vertex < vertices; ++vertex) {
        const Vec3d& point = positions[vertex];
        const float values[PositionComponents] = {
            static_cast<float>(point.x), static_cast<float>(point.y), static_cast<float>(point.z)};
        for (uint64 axis = 0; axis < PositionComponents; ++axis) {
            PutU32(bytes, vertex * PositionBytes + axis * sizeof(float),
                   platform::BitCast<uint32>(values[axis]));
        }
    }

    for (uint32 vertex = 0; uvs && vertex < vertices; ++vertex) {
        const uint64 at = lod.texCoords[0].offset + vertex * UvBytes;
        PutU32(bytes, at, platform::BitCast<uint32>(PlaneUv(vertex).x));
        PutU32(bytes, at + sizeof(float), platform::BitCast<uint32>(PlaneUv(vertex).y));
    }

    for (usize index = 0; index < indices.Size(); ++index) {
        const uint64 at = lod.indices.offset + index * width;
        if (wide) {
            PutU32(bytes, at, indices[index]);
        } else {
            bytes[at] = static_cast<uint8>(indices[index]);
            bytes[at + 1] = static_cast<uint8>(indices[index] >> 8);
        }
    }

    for (usize triangle = 0; triangle < collision.Size(); ++triangle) {
        MeshRenderSection section;
        section.firstIndex = static_cast<uint32>(triangle * PlaneVertices);
        section.triangleCount = 1;
        section.maxVertex = vertices - 1;
        section.enableCollision = collision[triangle];
        if (!lod.sections.TryPushBack(section)) {
            return false;
        }
    }

    auto ref = bulk.Add(Move(bytes));
    if (!ref) {
        return false;
    }

    lod.data = ref.Value();
    return true;
}

// 쿠킹 StaticMesh 장면·로더·AssetManager·World다. 파괴 순서: World(loader가 항목을 놓는다) →
// AssetManager Shutdown(늦은 callback은 닫힌 inbox에 온다) → AssetManager → source Registry.
struct LoadRig {
    LoadRig() noexcept
        : types(allocator), modules(types, allocator), names(allocator), manifest(allocator),
          files(allocator), paths(allocator), preparer(allocator), io(allocator),
          worker(allocator) {
        ready = RegisterWorldIntegrationTypes(modules).IsOk() && names.Initialize().IsOk();
        ready = ready && RegisterToken<EmptyActor>() && RegisterToken<SlotProbe>() &&
                RegisterToken<RenderProbeMesh>();
        RegistryOptions options;
        options.names = &names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        constexpr uint64 SourceContextHigh = 0x534d4c4f41445352ull;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{SourceContextHigh, 1}, options);
        if (made) {
            source = Move(made.Value());
        }

        ready = ready && source.Get() != nullptr;
        subsystemTypes[0] = ComponentAssetLoader::Type();
        subsystemTypes[1] = PhysicsWorldSubsystem::Type();
        subsystemTypes[2] = BodyMaterialResolverSubsystem::Type();
    }

    ~LoadRig() noexcept {
        Close();
        // 재질 패키지 root는 source Registry보다 먼저 놓는다.
        for (RootRef<Package>& package : maskedPackages) {
            package.Reset();
        }

        for (RootRef<Package>& package : maskPackages) {
            package.Reset();
        }

        for (RootRef<Package>& package : surfacePackages) {
            package.Reset();
        }

        for (RootRef<Package>& package : materialPackages) {
            package.Reset();
        }

        source.Reset();
        for (usize index = 0; index < tokenCount; ++index) {
            CHECK(types.Unregister(tokens[index]).IsOk());
        }

        CHECK(modules.Unregister());
    }

    template <class T>
    bool RegisterToken() noexcept {
        auto token = RegisterNativeClass<T>(types);
        if (!token) {
            return false;
        }

        tokens[tokenCount++] = token.Value();
        return true;
    }

    // 쿠킹 패키지 file을 매니페스트·IO 목록에 더한다.
    bool AddFile(uint64 id, Array<uint8> file) noexcept {
        if (file.IsEmpty()) {
            return false;
        }

        auto added = manifest.entries.TryEmplaceBack(allocator);
        if (!added || !FillLoaderEntry(allocator, *added.Value(), file, id)) {
            return false;
        }

        StringBuilder<128> path(allocator);
        String copy(allocator);
        return LoaderPackagePath(path, root, id, added.Value()->packageHash) &&
               copy.TryAssign(path.View()).IsOk() && paths.TryPushBack(Move(copy)).IsOk() &&
               files.TryPushBack(Move(file)).IsOk();
    }

    // 물리 재질 패키지를 쓴다(위 MaterialIce·MaterialBad 설명). 패키지는 메시가 참조하도록 쥔다.
    bool AddPhysicalMaterial(uint64 id) noexcept {
        ObjectRegistry& registry = *source;
        auto package =
            NewPackage(registry, registry.OwnerAccess(), FixedId(id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle material = Make<PhysicalMaterial>(
            registry, GeneratedType<PhysicalMaterial>::Id(), package.Value().Handle(), "");
        const bool filled =
            !material.IsNull() &&
            WithBorrow<PhysicalMaterial>(registry, material, [&](PhysicalMaterial& value) {
                if (id == MaterialBad) {
                    value.restitution = BadRestitution;
                    return true;
                }

                if (id == MaterialGrip) {
                    value.friction = GripFriction;
                    value.frictionCombineMode = CombineMode::Max;
                    return true;
                }

                value.friction = IceFriction;
                value.frictionCombineMode = CombineMode::Min;
                value.density = IceDensity;
                value.raiseMassToPower = 1.0f;
                return true;
            });
        if (!filled) {
            return false;
        }

        const usize slot = id == MaterialIce ? 0 : id == MaterialBad ? 1 : 2;
        (id == MaterialIce   ? iceMaterial
         : id == MaterialBad ? badMaterial
                             : gripMaterial) = material;
        materialPackages[slot] = Move(package.Value());
        return AddFile(
            id, Write(allocator, registry, materialPackages[slot].Handle(), CookedOptions()));
    }

    // 머티리얼 패키지를 쓴다(위 MaterialSurfaceIce·MaterialSurfacePlain 설명). 패키지는 메시가
    // 참조하도록 쥔다.
    bool AddSurfaceMaterial(uint64 id) noexcept {
        ObjectRegistry& registry = *source;
        auto package =
            NewPackage(registry, registry.OwnerAccess(), FixedId(id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle material = Make<rocks::Material>(
            registry, GeneratedType<rocks::Material>::Id(), package.Value().Handle(), "");
        const bool filled =
            !material.IsNull() &&
            (id != MaterialSurfaceIce ||
             WithBorrow<rocks::Material>(registry, material, [&](rocks::Material& value) {
                 return registry
                     .SetReference(registry.OwnerAccess(), material, value.physicalMaterial,
                                   iceMaterial)
                     .IsOk();
             }));
        if (!filled) {
            return false;
        }

        const usize slot = id == MaterialSurfaceIce ? 0 : 1;
        (id == MaterialSurfaceIce ? surfaceIce : surfacePlain) = material;
        surfacePackages[slot] = Move(package.Value());
        return AddFile(id,
                       Write(allocator, registry, surfacePackages[slot].Handle(), CookedOptions()));
    }

    // 마스크 패키지와 그것을 쓰는 머티리얼 패키지를 쓴다(위 MaskRed 설명). 머티리얼이 마스크를,
    // 메시가 머티리얼을 참조하도록 쥔다.
    bool AddMaterialMask(uint64 id) noexcept {
        ObjectRegistry& registry = *source;
        const usize slot = id == MaskRed ? 0 : 1;
        auto package =
            NewPackage(registry, registry.OwnerAccess(), FixedId(id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        // 폭이 홀수라 남는 4 bit는 모르는 색이다.
        MemoryBulkSource bulk(allocator);
        Array<uint8> cells(allocator);
        if (!cells.TryPushBack(static_cast<uint8>(MaterialMaskNoColor << 4))) {
            return false;
        }

        auto ref = bulk.Add(Move(cells));
        const ObjectHandle mask = Make<PhysicalMaterialMask>(
            registry, GeneratedType<PhysicalMaterialMask>::Id(), package.Value().Handle(), "");
        if (!ref || mask.IsNull() ||
            !WithBorrow<PhysicalMaterialMask>(registry, mask, [&](PhysicalMaterialMask& value) {
                value.uvChannel = id == MaskRed ? 0 : FarUvChannel;
                value.width = 1;
                value.height = 1;
                value.cells = ref.Value();
                return value.Validate().IsOk();
            })) {
            return false;
        }

        masks[slot] = mask;
        maskPackages[slot] = Move(package.Value());
        PackageWriteOptions options = CookedOptions();
        options.bulkSource = &bulk;
        return AddFile(id, Write(allocator, registry, maskPackages[slot].Handle(), options));
    }

    bool AddMaskedMaterial(uint64 id) noexcept {
        ObjectRegistry& registry = *source;
        const usize slot = id == MaterialMasked ? 0 : 1;
        auto package =
            NewPackage(registry, registry.OwnerAccess(), FixedId(id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle material = Make<rocks::Material>(
            registry, GeneratedType<rocks::Material>::Id(), package.Value().Handle(), "");
        if (material.IsNull() ||
            !WithBorrow<rocks::Material>(registry, material, [&](rocks::Material& value) {
                const auto access = registry.OwnerAccess();
                return registry
                           .SetReference(access, material, value.physicalMaterialMask, masks[slot])
                           .IsOk() &&
                       registry
                           .SetReference(access, material, value.physicalMaterialMap.red,
                                         gripMaterial)
                           .IsOk();
            })) {
            return false;
        }

        maskedMaterials[slot] = material;
        maskedPackages[slot] = Move(package.Value());
        return AddFile(id,
                       Write(allocator, registry, maskedPackages[slot].Handle(), CookedOptions()));
    }

    // 메시 패키지 하나를 쿠킹 byte로 쓰고 매니페스트·IO에 더한다(렌더 bounds 상자 ±half, 슬롯
    // slots개). id 오름차순으로 부른다.
    bool AddMesh(uint64 id, usize slots, double half) noexcept {
        ObjectRegistry& registry = *source;
        MemoryBulkSource bulk(allocator);
        auto package =
            NewPackage(registry, registry.OwnerAccess(), FixedId(id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle mesh = Make<StaticMesh>(registry, GeneratedType<StaticMesh>::Id(),
                                                   package.Value().Handle(), "");
        const bool filled =
            !mesh.IsNull() && WithBorrow<StaticMesh>(registry, mesh, [&](StaticMesh& value) {
                value.renderData.box.min = Vec3d(-half, -half, -half);
                value.renderData.box.max = Vec3d(half, half, half);
                value.renderData.sphereRadius = half;
                if (id == MeshF || id == MeshG || id == MeshH) {
                    BodyCollisionDefaults& defaults = value.defaultCollision;
                    const StringView name =
                        id == MeshG ? StringView(MeshGProfile) : CustomCollisionProfileName;
                    if (!defaults.profileName.TryAssign(name)) {
                        return false;
                    }

                    defaults.collisionEnabled = id == MeshF ? CollisionEnabled::QueryOnly
                                                            : CollisionEnabled::QueryAndPhysics;
                    defaults.objectType =
                        id == MeshH ? CollisionChannel::Pawn : CollisionChannel::WorldDynamic;
                }

                if (id == MeshA) {
                    MeshSocket socket(allocator);
                    auto name = names.TryIntern("Top");
                    if (!name) {
                        return false;
                    }

                    socket.name = name.Value();
                    socket.relativeLocation = Vec3d(0.0, 0.0, half);
                    if (!value.sockets.TryPushBack(Move(socket))) {
                        return false;
                    }
                }

                if (!AddCollision(id, half, value.simpleCollision, bulk) ||
                    !AddTriangles(id, value, bulk) || !AddCooked(id, half, value, bulk)) {
                    return false;
                }

                for (usize index = 0; index < slots; ++index) {
                    if (!registry.AddElement(registry.OwnerAccess(), mesh, value.materialSlots)) {
                        return false;
                    }
                }

                // 슬롯 1 머티리얼(두 섹션 삼각형 메시 — 7.1.32절 PH7b2)이다.
                if (id == MeshTriSlots &&
                    !registry
                         .SetElementReference(registry.OwnerAccess(), mesh, value.materialSlots, 1,
                                              value.materialSlots[1].material, surfaceIce)
                         .IsOk()) {
                    return false;
                }

                // 슬롯 0 머티리얼(다른 패키지의 hard 참조 — 7.1.32절 PH7b1b)이다.
                if (id == MeshSlotIce && slots != 0 &&
                    !registry
                         .SetElementReference(registry.OwnerAccess(), mesh, value.materialSlots, 0,
                                              value.materialSlots[0].material, surfaceIce)
                         .IsOk()) {
                    return false;
                }

                // 마스크가 있는 슬롯 0 머티리얼(14.8절)이다.
                if (HasMaskedSlot(id) &&
                    !registry
                         .SetElementReference(registry.OwnerAccess(), mesh, value.materialSlots, 0,
                                              value.materialSlots[0].material, maskedMaterials[0])
                         .IsOk()) {
                    return false;
                }

                // 메시 물리 재질(다른 패키지의 hard 참조 — 7.1.31절 PH7a2)이다.
                if (id == MeshIce || id == MeshBadMaterial) {
                    const ObjectHandle target = id == MeshIce ? iceMaterial : badMaterial;
                    return registry
                        .SetReference(registry.OwnerAccess(), mesh, value.physicalMaterial, target)
                        .IsOk();
                }

                return true;
            });
        if (!filled) {
            return false;
        }

        PackageWriteOptions options = CookedOptions();
        options.bulkSource = &bulk;
        return AddFile(id, Write(allocator, registry, package.Value().Handle(), options));
    }

    // 메시 단순 충돌이다(PhysicsModule 7.1.26·7.1.27절 시험): A는 ±half 상자, B는 반경 half 구, C는
    // 기본 실린더 하나(CY2 원기둥 원소 — 반경 1, 반높이 0.5), D는 ±half 정육면체 convex(bulk —
    // 원소 transform이 ConvexLiftD 올린다).
    bool AddCollision(uint64 id, double half, SimpleCollision& collision,
                      MemoryBulkSource& bulk) noexcept {
        const bool cookedHull =
            id == MeshCookedHull || id == MeshCookedStale || id == MeshCookedCount;
        if (id == MeshD || id == MeshE || cookedHull || corruptConvex) {
            ConvexGeometry cube(allocator);
            for (uint32 corner = 0; corner < CubeCorners; ++corner) {
                const Vec3d point((corner & 1) != 0 ? half : -half,
                                  (corner & 2) != 0 ? half : -half,
                                  (corner & 4) != 0 ? half : -half);
                if (!cube.vertices.TryPushBack(point)) {
                    return false;
                }
            }

            CollisionConvex convex;
            convex.transform =
                Transform(Quatd::Identity(), Vec3d(0.0, 0.0, ConvexLiftD), Vec3d(1.0, 1.0, 1.0));
            if (!StoreConvexGeometry(cube, bulk, convex)) {
                return false;
            }

            if (cookedHull) {
                return collision.convexes.TryPushBack(convex).IsOk();
            }

            if (id == MeshE || corruptConvex) {
                // 점 참조와 index 참조를 바꿔 bulk 배치·검증이 실패하게 한다.
                const BulkDataRef vertices = convex.vertices;
                convex.vertices = convex.indices;
                convex.indices = vertices;
                return collision.convexes.TryPushBack(convex).IsOk();
            }

            CollisionTaperedCapsule tapered;
            tapered.center = Vec3d(TaperedSideX, 0.0, 0.0);
            tapered.radius0 = TaperedRadiusD;
            tapered.radius1 = TaperedRadiusD;
            tapered.length = TaperedLengthD;
            return collision.convexes.TryPushBack(convex).IsOk() &&
                   collision.taperedCapsules.TryPushBack(tapered).IsOk();
        }

        if (id == MeshTriOnly || id == MeshTriBare || id == MeshCookedTri ||
            id == MeshCookedTriStale || IsMaskMesh(id) || HasMaskedSlot(id)) {
            return true;
        }

        if (id == MeshA || id == MeshF || id == MeshG || id == MeshH ||
            (id >= MeshTri && id <= MeshTriBare) || id == MeshCookedSac || id == MeshIce ||
            id == MeshBadMaterial || id == MeshSlotIce || id == MeshTriSlots) {
            CollisionBox box;
            box.size = Vec3d(half, half, half) * 2.0;
            return collision.boxes.TryPushBack(box).IsOk();
        }

        if (id == MeshB) {
            CollisionSphere sphere;
            sphere.radius = static_cast<float>(half);
            return collision.spheres.TryPushBack(sphere).IsOk();
        }

        return collision.cylinders.TryPushBack(CollisionCylinder{}).IsOk();
    }

    static bool IsMaskMesh(uint64 id) noexcept {
        return (id >= MeshTriUv && id <= MeshCookedTriUvOther) || id == MeshMasked;
    }

    static bool HasMaskedSlot(uint64 id) noexcept {
        return id == MeshMasked || id == MeshMaskedNoUv;
    }

    // 삼각형 메시 시험 메시의 complexity·렌더 LOD다(MeshTri 위 — 위 상수 설명).
    bool AddTriangles(uint64 id, StaticMesh& mesh, MemoryBulkSource& bulk) noexcept {
        const bool cookedTriangles = id == MeshCookedTri || id == MeshCookedTriStale ||
                                     id == MeshCookedSac || id == MeshMaskedNoUv;
        if (id != MeshTriSlots && !IsMaskMesh(id) &&
            (id < MeshTri || (id > MeshTriBare && !cookedTriangles))) {
            return true;
        }

        mesh.complexity = id == MeshTriWide || id == MeshTriBare
                              ? CollisionComplexity::ComplexAsSimple
                          : id == MeshTriSac || id == MeshTriOnly || id == MeshCookedSac
                              ? CollisionComplexity::SimpleAsComplex
                          : id == MeshTriExplicit ? CollisionComplexity::SimpleAndComplex
                                                  : CollisionComplexity::Default;
        if (id == MeshTriOnly) {
            mesh.lodForCollision = LodBelowFirst;
        }

        // 양면 충돌(UE bDoubleSidedGeometry)이 메시 원소로 옮겨지는지 본다(7.1.29절 PH6d2).
        mesh.doubleSidedGeometry = id == MeshTriExplicit;
        mesh.supportPhysicalMaterialMasks = IsMaskMesh(id);
        Vec3d positions[2 * PlaneVertices];
        const uint32 sequence[2 * PlaneVertices] = {0, 1, 2, 3, 4, 5};
        if (id == MeshTriServer || id == MeshCookedTri || id == MeshCookedTriUv ||
            id == MeshCookedTriUvShort || HasMaskedSlot(id)) {
            // 장치 없는 프로파일 쿠킹: stream·bulk 없이 섹션 삼각형 수만 남는다.
            auto added = mesh.renderData.lods.TryEmplaceBack(mesh.renderData.lods.GetAllocator());
            if (!added) {
                return false;
            }

            MeshRenderSection section;
            section.triangleCount = 1;
            section.maxVertex = PlaneVertices - 1;
            added.Value()->vertexCount = PlaneVertices;
            return added.Value()->sections.TryPushBack(section).IsOk();
        }

        if (id == MeshTriCorrupt) {
            PlaneTriangle(TriangleX, positions);
            const uint32 corrupt[PlaneVertices] = {0, 1, CorruptIndex};
            const bool on[1] = {true};
            return AddRenderLod(allocator, mesh, bulk, Span<const Vec3d>(positions, PlaneVertices),
                                corrupt, on, false);
        }

        if (id == MeshTriWide) {
            PlaneTriangle(CoarseX, positions);
            const bool coarse[1] = {true};
            if (!AddRenderLod(allocator, mesh, bulk, Span<const Vec3d>(positions, PlaneVertices),
                              Span<const uint32>(sequence, PlaneVertices), coarse, false)) {
                return false;
            }

            // LOD 1: 끈 섹션(HiddenX) 다음 켠 섹션(TriangleX), 32비트 index.
            PlaneTriangle(HiddenX, positions);
            PlaneTriangle(TriangleX, positions + PlaneVertices);
            const bool hiddenFirst[2] = {false, true};
            mesh.lodForCollision = LodBeyondLast;
            return AddRenderLod(allocator, mesh, bulk, positions, sequence, hiddenFirst, true);
        }

        PlaneTriangle(TriangleX, positions);
        PlaneTriangle(HiddenX, positions + PlaneVertices);
        if (id == MeshTriSlots) {
            const bool both[2] = {true, true};
            if (!AddRenderLod(allocator, mesh, bulk, positions, sequence, both, false)) {
                return false;
            }

            mesh.renderData.lods[0].sections[1].materialIndex = 1;
            return true;
        }

        const bool visibleFirst[2] = {true, false};
        const uint32 count = id == MeshTriOnly ? PlaneVertices : 2 * PlaneVertices;
        return AddRenderLod(allocator, mesh, bulk, Span<const Vec3d>(positions, count),
                            Span<const uint32>(sequence, count),
                            Span<const bool>(visibleFirst, count / PlaneVertices), false,
                            IsMaskMesh(id));
    }

    // 쿠킹한 모서리 UV를 더한다(위 MeshCookedTriUv들의 설명).
    bool AddCookedUvs(uint64 id, StaticMeshCookedCollision& cooked,
                      MemoryBulkSource& bulk) noexcept {
        const bool twoTriangles = id == MeshCookedTriUvCount || id == MeshCookedTriUvOther;
        const uint32 corners = (twoTriangles ? 2 : 1) * PlaneVertices;
        Array<Vec2> uvs(allocator);
        for (uint32 channel = 0; channel < CookedUvChannels; ++channel) {
            for (uint32 corner = 0; corner < corners; ++corner) {
                if (!uvs.TryPushBack(CookedUv(channel, corner))) {
                    return false;
                }
            }
        }

        Array<uint8> bytes(allocator);
        if (!EncodeTriangleUvs(uvs.View(), bytes) ||
            (id == MeshCookedTriUvShort && !bytes.TryPopBack())) {
            return false;
        }

        auto ref = bulk.Add(Move(bytes));
        if (!ref) {
            return false;
        }

        cooked.triangleUvs = ref.Value();
        cooked.triangleUvChannels = CookedUvChannels;
        cooked.trianglesFromOtherMesh = id == MeshCookedTriUvOther;
        return true;
    }

    // 쿠킹 물리 형상이다(위 CookedHull·CookedTri·CookedStale·CookedCount 설명 — Physics 쿠킹 API가
    // 실행 중 로드와 같은 원천으로 굽는다).
    bool AddCooked(uint64 id, double half, StaticMesh& mesh, MemoryBulkSource& bulk) noexcept {
        const bool cookedUvs = IsMaskMesh(id) && id != MeshTriUv;
        if (!cookedUvs && !HasMaskedSlot(id) && (id < MeshCookedHull || id > MeshCookedSac)) {
            return true;
        }

        const PhysicsSettings settings;
        CookedShape shape(allocator);
        StaticMeshCookedCollision& cooked = mesh.cookedCollision;
        if (id == MeshCookedTri || id == MeshCookedTriStale || id == MeshCookedSac || cookedUvs ||
            HasMaskedSlot(id)) {
            Vec3d positions[PlaneVertices];
            PlaneTriangle(TriangleX, positions);
            // 기하 앞면 순서(렌더 v0·v1 교환 — 7.1.29절).
            const uint32 geometric[PlaneVertices] = {1, 0, 2};
            const uint16 slot = 0;
            if (!CookTriangleMeshShape(
                    Span<const Vec3d>(positions, PlaneVertices),
                    Span<const uint32>(geometric, PlaneVertices), settings, shape,
                    HasMaskedSlot(id) ? Span<const uint16>(&slot, 1) : Span<const uint16>()) ||
                !cooked.triangleSlots.TryAppend(shape.materialSlots.View())) {
                return false;
            }

            auto ref = bulk.Add(Move(shape.bytes));
            if (!ref) {
                return false;
            }

            cooked.format = shape.format;
            if (id == MeshCookedTriStale) {
                ++cooked.format.libraryPatch;
            }

            cooked.triangles = ref.Value();
            return !cookedUvs || AddCookedUvs(id, cooked, bulk);
        }

        Vec3d points[CubeCorners];
        for (uint32 corner = 0; corner < CubeCorners; ++corner) {
            points[corner] =
                Vec3d((corner & 1) != 0 ? half : -half, (corner & 2) != 0 ? half : -half,
                      ((corner & 4) != 0 ? half : -half) + ConvexLiftD);
        }

        if (!CookConvexShape(Span<const Vec3d>(points, CubeCorners), settings, shape)) {
            return false;
        }

        auto ref = bulk.Add(Move(shape.bytes));
        if (!ref) {
            return false;
        }

        cooked.format = shape.format;
        if (id == MeshCookedStale) {
            ++cooked.format.libraryPatch;
        }

        const usize refs = id == MeshCookedCount ? 2 : 1;
        for (usize index = 0; index < refs; ++index) {
            if (!cooked.convexes.TryPushBack(ref.Value())) {
                return false;
            }
        }

        return true;
    }

    // from이 쿠킹한 파일을 IO에, 항목을 준비자에 더한다(from은 이 rig보다 오래 산다 — byte를
    // 빌린다).
    bool AddFiles(const LoadRig& from) noexcept {
        for (usize index = 0; index < from.files.Size(); ++index) {
            if (!io.Add(from.paths[index].View(), from.files[index].View()) ||
                !preparer.Save(from.manifest.entries[index])) {
                return false;
            }
        }

        return true;
    }

    // 디스크의 id들이 version(시작하지 않은 rig)의 내용이 되고 AssetManager가 새 판으로 바꾼다.
    bool Save(const LoadRig& version, std::initializer_list<uint64> ids) noexcept {
        if (!AddFiles(version)) {
            return false;
        }

        Array<AssetId> assets(allocator);
        for (const uint64 id : ids) {
            if (!assets.TryPushBack(FixedId(id))) {
                return false;
            }
        }

        return manager->RefreshAssets(assets.View()).IsOk() && manager->Pump().IsOk();
    }

    // 세 메시를 쓰고 AssetManager를 시작한다. refreshable이면 준비자가 있는 원천 모드다(Save).
    bool StartAssets(bool refreshable = false) noexcept {
        if (!ready || !AddMesh(MeshA, SlotsA, HalfA) || !AddMesh(MeshB, SlotsB, HalfB) ||
            !AddMesh(MeshC, SlotsC, HalfC) || !AddMesh(MeshD, SlotsD, HalfD) ||
            !AddMesh(MeshE, SlotsE, HalfD) || !AddMesh(MeshF, SlotsF, HalfF) ||
            !AddMesh(MeshG, SlotsF, HalfF) || !AddMesh(MeshH, SlotsF, HalfF)) {
            return false;
        }

        for (uint64 id = MeshTri; id <= MeshTriBare; ++id) {
            if (!AddMesh(id, SlotsF, HalfTri)) {
                return false;
            }
        }

        for (uint64 id = MeshCookedHull; id <= MeshCookedSac; ++id) {
            const bool triangles =
                id == MeshCookedTri || id == MeshCookedTriStale || id == MeshCookedSac;
            if (!AddMesh(id, SlotsD, triangles ? HalfTri : HalfD)) {
                return false;
            }
        }

        if (!AddPhysicalMaterial(MaterialIce) || !AddPhysicalMaterial(MaterialBad) ||
            !AddMesh(MeshIce, SlotsA, HalfA) || !AddMesh(MeshBadMaterial, SlotsA, HalfA) ||
            !AddSurfaceMaterial(MaterialSurfaceIce) || !AddSurfaceMaterial(MaterialSurfacePlain) ||
            !AddMesh(MeshSlotIce, SlotsA, HalfA) ||
            !AddMesh(MeshTriSlots, SlotsTriSlots, HalfTri) || !AddPhysicalMaterial(MaterialGrip)) {
            return false;
        }

        for (uint64 id = MeshTriUv; id <= MeshCookedTriUvOther; ++id) {
            if (!AddMesh(id, SlotsD, HalfTri)) {
                return false;
            }
        }

        if (!AddMaterialMask(MaskRed) || !AddMaterialMask(MaskFar) ||
            !AddMaskedMaterial(MaterialMasked) || !AddMaskedMaterial(MaterialMaskedFar) ||
            !AddMesh(MeshMasked, 1, HalfTri) || !AddMesh(MeshMaskedNoUv, 1, HalfTri)) {
            return false;
        }

        FillManifestHeader(manifest);
        if (!ValidateCookedManifest(manifest, allocator)) {
            return false;
        }

        if (!AddFiles(*this)) {
            return false;
        }

        constexpr uint64 ManagerContextHigh = 0x534d4c4d47520000ull;
        AssetManagerConfig config;
        config.loader.allocator = &allocator;
        config.loader.types = &types;
        config.loader.manifest = &manifest;
        config.loader.cookedRoot = root;
        config.loader.runtimeProfile = "Windows";
        config.loader.io = &io;
        config.loader.worker = &worker;
        config.registryContext = ContextId{ManagerContextHigh, 1};
        config.registryOptions.names = &names;
        config.preparer = refreshable ? &preparer : nullptr;
        managerConfig = config;
        auto made = UniquePtr<AssetManager>::TryMake(allocator, config);
        if (!made) {
            return false;
        }

        manager = Move(made.Value());
        return manager->Initialize().IsOk();
    }

    // Game World를 만들고 시작한다. withLoader면 ComponentAssetLoader를 넣고, bind면 manager에
    // 묶는다. withPhysics면 물리 장면(PhysicsWorldSubsystem)과 재질 해석 접점
    // (BodyMaterialResolverSubsystem)도 넣는다(loader와 함께만).
    // 편집 World는 시작하지 않는다.
    bool StartWorld(bool withLoader = true, bool bind = true, bool withPhysics = false,
                    WorldKind kind = WorldKind::Game) noexcept {
        WorldDesc desc;
        desc.name = "MeshLoads";
        desc.context = {0x4d4c4f4144ull, 1};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = kind;
        desc.outerSubsystems = outer;
        if (withLoader) {
            usize count = withPhysics ? 3 : 1;
            if (connection != nullptr) {
                subsystemTypes[count++] = RenderSceneSubsystem::Type();
            }

            desc.subsystems = Span<const WorldSubsystemType>(subsystemTypes, count);
        }

        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return false;
        }

        world = Move(created.Value());
        if (!world->Initialize()) {
            return false;
        }

        if (withLoader && bind && !Loader()->BindManager(*manager)) {
            return false;
        }

        if (connection != nullptr &&
            !world->GetSubsystem<RenderSceneSubsystem>()->AttachConnection(connection)) {
            return false;
        }

        // 플레이를 시작한 World에는 navigation을 걸 수 없다.
        if (navigation != nullptr && !world->SetNavigationSystem(navigation)) {
            return false;
        }

        return kind == WorldKind::Editor || world->BeginPlay().IsOk();
    }

    ComponentAssetLoader* Loader() const noexcept {
        return world->GetSubsystem<ComponentAssetLoader>();
    }

    // 로더 IO·worker를 내보내며 Pump를 로더 단위가 없어질 때까지 되풀이한다(횟수 상한).
    bool Settle() noexcept {
        constexpr uint32 SettleRounds = 1000;
        for (uint32 round = 0; round < SettleRounds; ++round) {
            io.Complete();
            worker.RunAll();
            if (!manager->Pump()) {
                return false;
            }

            AssetManagerSnapshot snapshot(allocator);
            if (!manager->Describe(snapshot)) {
                return false;
            }

            if (snapshot.loader.units.IsEmpty() && io.held.IsEmpty() && worker.pending.IsEmpty() &&
                io.active == 0) {
                return true;
            }
        }

        return false;
    }

    // 상주 단위 수다(lease를 놓고 Settle하면 0이 된다).
    usize ResidentUnits() noexcept {
        AssetManagerSnapshot snapshot(allocator);
        return manager->Describe(snapshot) ? snapshot.units.Size() : 0;
    }

    SoftObjectRef<StaticMesh> Soft(uint64 id) noexcept {
        SoftObjectRef<StaticMesh> value(allocator);
        if (id != 0) {
            CHECK(value.TryAssign(FixedId(id), {}));
        }

        return value;
    }

    // 지연 Spawn한 actor에 T를 붙여 메시(0이면 없음)와 물리 재질 override(0이면 없음)를 정하고
    // FinishSpawning한다(등록이 요청한다).
    template <class T = StaticMeshComponent>
    bool Spawn(uint64 mesh, ObjectHandle& actor, ObjectHandle& component,
               uint64 materialOverride = 0) noexcept {
        auto spawned = world->SpawnActorDeferred<EmptyActor>();
        if (!spawned) {
            return false;
        }

        actor = spawned.Value();
        auto added = world->AddComponent<T>(actor);
        if (!added) {
            return false;
        }

        component = added.Value();
        if (mesh != 0 && !SetMesh(component, mesh)) {
            return false;
        }

        if (materialOverride != 0 && !SetOverride(component, materialOverride)) {
            return false;
        }

        return world->FinishSpawning(actor).IsOk();
    }

    // 물리 재질 override를 바꾼다(0이면 없음).
    bool SetOverride(ObjectHandle component, uint64 material) noexcept {
        SoftObjectRef<Object> value(allocator);
        if (material != 0 && !value.TryAssign(FixedId(material), {})) {
            return false;
        }

        return world
            ->With<PrimitiveComponent>(component,
                                       [&](PrimitiveComponent& target) noexcept {
                                           return target.SetPhysMaterialOverride(value);
                                       })
            .IsOk();
    }

    // 컴포넌트 override 머티리얼 슬롯 index를 바꾼다(0이면 null).
    bool SetSurface(ObjectHandle component, int32 index, uint64 material) noexcept {
        SoftObjectRef<MaterialBase> value(allocator);
        if (material != 0 && !value.TryAssign(FixedId(material), {})) {
            return false;
        }

        return world
            ->With<MeshComponent>(
                component,
                [&](MeshComponent& target) noexcept { return target.SetMaterial(index, value); })
            .IsOk();
    }

    // 컴포넌트 body 질량(kg)이다(body가 없으면 음수).
    double BodyMass(ObjectHandle component) noexcept {
        auto body = world->With<StaticMeshComponent>(
            component, [](StaticMeshComponent& target) noexcept { return target.PhysicsBody(); });
        if (!body || body.Value().IsNull()) {
            return -1.0;
        }

        auto kinematics = world->GetPhysicsScene()->ReadKinematics(body.Value());
        return kinematics ? kinematics.Value().mass : -1.0;
    }

    // 컴포넌트의 실효 물리 재질 값과 override 상태다.
    struct MaterialView {
        BodyMaterial material;
        bool overridden = false;
        bool pending = false;
    };

    MaterialView Material(ObjectHandle component) noexcept {
        auto viewed =
            world->With<PrimitiveComponent>(component, [](PrimitiveComponent& target) noexcept {
                MaterialView view;
                view.material = target.GetBodyMaterial();
                view.overridden = target.HasOverrideBodyMaterial();
                view.pending = target.IsBodyMaterialPending();
                return view;
            });
        return viewed ? viewed.Value() : MaterialView{};
    }

    bool SetMesh(ObjectHandle component, uint64 mesh) noexcept {
        const SoftObjectRef<StaticMesh> value = Soft(mesh);
        return world
            ->With<StaticMeshComponent>(
                component,
                [&](StaticMeshComponent& target) noexcept { return target.SetStaticMesh(value); })
            .IsOk();
    }

    MeshView View(ObjectHandle component) noexcept {
        auto viewed =
            world->With<StaticMeshComponent>(component, [](StaticMeshComponent& target) noexcept {
                MeshView view;
                view.loaded = target.HasLoadedMeshInfo();
                view.pending = target.IsMeshLoadPending();
                view.slots = target.NumMaterials();
                view.extent = target.LoadedMeshInfo().bounds.boxExtent;
                view.boundsExtent = target.Bounds().boxExtent;
                return view;
            });
        return viewed ? viewed.Value() : MeshView{};
    }

    // 컴포넌트가 물리에 줄 형상 원소 수다(RenderProbeMesh만 — 첫 원소를 first에).
    usize Elements(ObjectHandle component, BodyShapeElement& first,
                   BodyShapeElement* last = nullptr) noexcept {
        auto counted =
            world->With<RenderProbeMesh>(component, [&](RenderProbeMesh& target) noexcept {
                return target.GeometryElements(first, last);
            });
        return counted ? counted.Value() : 0;
    }

    // 컴포넌트에 물리 body가 있는지다.
    bool HasBody(ObjectHandle component) noexcept {
        auto body =
            world->With<StaticMeshComponent>(component, [](StaticMeshComponent& target) noexcept {
                return !target.PhysicsBody().IsNull();
            });
        return body && body.Value();
    }

    // 원점 위에서 아래로 line trace해 가장 가까운 hit를 쓴다(정적·동적 object type, complex면
    // traceComplex).
    bool TraceDown(HitResult& hit, bool complex = false) noexcept {
        QueryParams params;
        params.traceComplex = complex;
        return LineTraceFirst(*world, Vec3d(0.0, 0.0, TraceHeight), Vec3d(0.0, 0.0, -TraceHeight),
                              StaticAndDynamic(), params, hit);
    }

    // 상자 밖 (RayStartX, 2, 2)에서 +X로 line trace한다(삼각형 메시 시험).
    bool TraceAlongX(HitResult& hit, bool complex) noexcept {
        QueryParams params;
        params.traceComplex = complex;
        const Vec3d start(RayStartX, RayInside, RayInside);
        return LineTraceFirst(*world, start, start + Vec3d(RayLength, 0.0, 0.0), StaticAndDynamic(),
                              params, hit);
    }

    // TraceAlongX의 complex trace로 맞은 표면의 물리 재질이다(hit가 없으면 거짓).
    bool TraceMaterialAlongX(AssetId& material) noexcept {
        QueryParams params;
        params.traceComplex = true;
        params.returnPhysicalMaterial = true;
        const Vec3d start(RayStartX, RayInside, RayInside);
        HitResult hit;
        if (!LineTraceFirst(*world, start, start + Vec3d(RayLength, 0.0, 0.0), StaticAndDynamic(),
                            params, hit)) {
            return false;
        }

        material = hit.physicalMaterial;
        return true;
    }

    static QueryFilter StaticAndDynamic() noexcept {
        return QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::WorldStatic) |
                                          CollisionObjectTypeBit(CollisionChannel::WorldDynamic));
    }

    // 로드 사본의 삼각형 index다(없으면 빈 배열 — 비교용 사본).
    Array<uint32> LoadedIndices(ObjectHandle component, usize& vertices) noexcept {
        Array<uint32> indices(allocator);
        vertices = 0;
        (void)world->With<StaticMeshComponent>(
            component, [&](StaticMeshComponent& target) noexcept {
                const SharedPtr<TriangleMeshData>& triangles = target.LoadedMeshInfo().triangles;
                if (triangles) {
                    vertices = triangles->vertices.Size();
                    (void)indices.TryAppend(triangles->indices.View());
                }
            });
        return indices;
    }

    bool Playing(ObjectHandle actor) noexcept {
        auto state = world->GetActorState(actor);
        return state && state.Value() == ActorState::Playing;
    }

    // World를 먼저 끝낸다(loader 항목 해제). 두 번째 호출은 World 부분 무동작이다.
    void CloseWorld() noexcept {
        if (world) {
            CHECK(world->Shutdown());
            world.Reset();
        }
    }

    void Close() noexcept {
        CloseWorld();
        if (manager) {
            CHECK(manager->Shutdown());
        }

        manager.Reset();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken tokens[3]{};
    usize tokenCount = 0;
    NamePool names;
    UniquePtr<ObjectRegistry> source;
    // 물리 재질 패키지(메시가 참조하는 동안 쥔다)와 그 대표 에셋이다.
    RootRef<Package> materialPackages[3];
    ObjectHandle iceMaterial;
    ObjectHandle badMaterial;
    ObjectHandle gripMaterial;
    // 머티리얼 패키지와 그 대표 에셋이다(PH7b1b).
    RootRef<Package> surfacePackages[2];
    // 마스크와 마스크를 쓰는 머티리얼이다(AddMaterialMask·AddMaskedMaterial).
    RootRef<Package> maskPackages[2];
    ObjectHandle masks[2];
    RootRef<Package> maskedPackages[2];
    ObjectHandle maskedMaterials[2];
    ObjectHandle surfaceIce;
    ObjectHandle surfacePlain;
    CookedManifest manifest;
    Array<Array<uint8>> files;
    Array<String> paths;
    StringView root = "cooked";
    SavedEntriesPreparer preparer;
    TestPackageIo io;
    TestLoaderWorker worker;
    AssetManagerConfig managerConfig;
    UniquePtr<AssetManager> manager;
    // [0] loader, [1] 물리 장면, [2] 재질 해석 접점(StartWorld의 withPhysics), 그 뒤 렌더 장면.
    WorldSubsystemType subsystemTypes[4];
    // StartWorld가 렌더 장면을 만들어 붙일 연결이다(null이면 렌더 장면 없음). World보다 오래 산다.
    RenderSceneConnection* connection = nullptr;
    // StartWorld가 World에 건다. 이 객체보다 오래 산다.
    NavigationSystem* navigation = nullptr;
    // StartWorld가 World 바깥 조회 창으로 넘긴다(빈 값이면 바깥 없음 — 37.13절 3 시험).
    OuterSubsystemLookup outer{};
    UniquePtr<World> world;
    bool ready = false;
    // MeshA 충돌을 읽을 수 없는 convex로 쓴다(AddMesh — 파일은 온전하고 사본 만들기만 실패한다).
    bool corruptConvex = false;
};

// 33.7절 1: 등록 요청 → 대기 동안 Actor 시작 안 함 → Pump 뒤 사본(슬롯 수·확장 bounds)·FindLease →
// 다음 프레임에 시작.
TEST(MeshLoad_RequestAppliesCopyAndDelaysStart) {
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshA, actor, mesh));
    CHECK(rig.View(mesh).pending && !rig.View(mesh).loaded);
    CHECK(rig.View(mesh).boundsExtent.x == 0.0);
    CHECK(rig.Loader()->IsPending(mesh, StaticMeshComponent::StaticMeshAssetSlot));
    CHECK(rig.Loader()->Stats().requests == 1 && rig.Loader()->Stats().pending == 1);
    REQUIRE(rig.world->Tick(FrameSeconds));
    REQUIRE(rig.world->Tick(FrameSeconds));
    CHECK(!rig.Playing(actor) && rig.world->Stats().waitingToStart == 1);

    REQUIRE(rig.Settle());
    const MeshView view = rig.View(mesh);
    CHECK(view.loaded && !view.pending && view.slots == SlotsA);
    CHECK(view.extent.x == HalfA && view.extent.y == HalfA && view.extent.z == HalfA);
    CHECK(view.boundsExtent.x == HalfA && view.boundsExtent.z == HalfA);
    const AssetLease* lease =
        rig.Loader()->FindLease(mesh, StaticMeshComponent::StaticMeshAssetSlot);
    REQUIRE(lease != nullptr);
    CHECK(lease->Asset() == FixedId(MeshA));
    CHECK(rig.Loader()->Stats().pending == 0 && rig.Loader()->Stats().held == 1);
    REQUIRE(rig.world->Tick(FrameSeconds));
    CHECK(rig.Playing(actor) && rig.world->Stats().waitingToStart == 0);
    CHECK(rig.ResidentUnits() > 0);
}

// 렌더 캐시가 다른 AssetManager를 쓰는 연결(에디터의 Tryout — 게임은 자기 manager로 로드하고 셸
// 캐시로 그린다)에서도 메시가 그려진다: 그때는 lease 없이 에셋 id로 잡는다. 같은 manager면
// 컴포넌트가 쥔 판을 잡는다.
TEST(MeshLoad_DrawsThroughCachesOfAnotherManager) {
    using namespace rocks::test::render_scene_test_support;
    for (const bool sameManager : {true, false}) {
        SystemAllocator allocator;
        rocks::render::testing::RecordingDevice device(allocator);
        rocks::render::RenderLane lane(allocator, device);
        rocks::render::RenderLaneConfig laneConfig;
        laneConfig.mode = rocks::render::RenderLaneMode::Inline;
        laneConfig.hangTimeoutMs = 0;
        REQUIRE(lane.Start(laneConfig));
        {
            FakeResources resources;
            RenderSceneConnection connection(allocator, resources, lane);
            REQUIRE(connection.Start());
            LoadRig editor;
            REQUIRE(editor.StartAssets());
            LoadRig game;
            REQUIRE(game.StartAssets());
            resources.assetManager = sameManager ? game.manager.Get() : editor.manager.Get();
            game.connection = &connection;
            REQUIRE(game.StartWorld());
            ObjectHandle actor;
            ObjectHandle mesh;
            REQUIRE(game.Spawn(MeshA, actor, mesh));
            REQUIRE(game.Settle());
            const AssetLease* lease =
                game.Loader()->FindLease(mesh, StaticMeshComponent::StaticMeshAssetSlot);
            REQUIRE(lease != nullptr);

            FrameArena arena(allocator);
            usize adds = 0;
            constexpr int32 FrameCount = 4;
            for (int32 round = 0; round < FrameCount; ++round) {
                (void)arena.Reset();
                REQUIRE(game.world->Tick(FrameSeconds));
                connection.Update();
                RenderSceneFrame frame;
                REQUIRE(connection.BuildFrame(arena, nullptr, nullptr, frame));
                for (const auto& packet : frame.packets) {
                    adds += packet.changes.adds.Size();
                }

                connection.Commit(true);
                // 메시 뒤에 요청한 머티리얼을 준비시킨다.
                for (usize entry = 0; entry < resources.count; ++entry) {
                    resources.entries[entry].state = MaterialRenderState::Ready;
                }
            }

            CHECK(adds == 1);
            CHECK(resources.lastMeshKey.asset == FixedId(MeshA));
            CHECK(resources.lastMeshKey.version ==
                  (sameManager ? lease->Object() : ObjectHandle{}));
            auto* scene = game.world->GetSubsystem<RenderSceneSubsystem>();
            CHECK(scene->PendingPrimitives() == 0 && scene->LivePrimitives() == 1);

            // 입자 메시 칸도 같은 규칙이다(Docs/Design/Plume/10-Renderers/
            // 10.21-Pu7eRenderConnection.ko.md 10.21.3절): 같은 manager면 lease 판으로 메시 행과
            // 같은 캐시 항목, 아니면 lease를 줘도 장면이 null 판으로 바꾼다. 두 경우 모두 키(판
            // 포함)가 메시 행과 같아 그 항목을 함께 쓰므로 캐시에 다시 묻지 않고 항목 수도 같다.
            auto box = game.world->AddComponent<BoxComponent>(actor);
            REQUIRE(box);
            render::RenderLocalBounds bounds;
            bounds.extent = Vec3d(1.0, 1.0, 1.0);
            bounds.sphereRadius = 2.0;
            auto particles = scene->AddParticlePrimitive(box.Value(), bounds);
            REQUIRE(particles);
            REQUIRE(!particles.Value().IsNull());
            resources.lastMeshKey = RenderMeshKey{};
            const uint32 meshesBefore = connection.LiveMeshes();
            const ParticleMeshKey meshes[] = {{FixedId(MeshA), 0, lease}};
            const ParticleResourceGroup groups[] = {{{}, {}, meshes}};
            REQUIRE(scene->SetParticleResources(particles.Value(), groups));
            CHECK(connection.LiveMeshes() == meshesBefore);
            CHECK(resources.lastMeshKey.IsNull());
            scene->RemovePrimitive(particles.Value());
            (void)arena.Reset();
            connection.Update();
            RenderSceneFrame frame;
            REQUIRE(connection.BuildFrame(arena, nullptr, nullptr, frame));
            connection.Commit(true);
            game.CloseWorld();
        }

        CHECK(lane.Shutdown());
    }
}

// 33.7절 2: A 대기 중 B로 바꾸면 A 통지를 버리고 B만, B 준비 뒤 C로 바꾸면 사본을 지우고 C 통지에서
// 다시, null이면 사본·대기·lease 없음.
TEST(MeshLoad_ReplaceDiscardsStaleNotice) {
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshA, actor, mesh));
    REQUIRE(rig.SetMesh(mesh, MeshB));
    CHECK(rig.View(mesh).pending && rig.Loader()->Stats().pending == 1);
    REQUIRE(rig.Settle());
    CHECK(rig.View(mesh).loaded && rig.View(mesh).slots == SlotsB);
    CHECK(rig.Loader()->Stats().staleNotices >= 1);

    REQUIRE(rig.SetMesh(mesh, MeshC));
    CHECK(!rig.View(mesh).loaded && rig.View(mesh).pending);
    CHECK(rig.Loader()->FindLease(mesh, StaticMeshComponent::StaticMeshAssetSlot) == nullptr);
    REQUIRE(rig.Settle());
    CHECK(rig.View(mesh).loaded && rig.View(mesh).slots == SlotsC);
    CHECK(rig.View(mesh).extent.x == HalfC);

    REQUIRE(rig.SetMesh(mesh, 0));
    CHECK(!rig.View(mesh).loaded && !rig.View(mesh).pending);
    CHECK(rig.Loader()->FindLease(mesh, StaticMeshComponent::StaticMeshAssetSlot) == nullptr);
    CHECK(rig.Loader()->Stats().held == 0 && rig.Loader()->Stats().pending == 0);
    REQUIRE(rig.Settle());
    CHECK(rig.ResidentUnits() == 0);
}

#if ROCKS_WITH_EDITOR_DATA
// Docs/Design/Navigation 15.4절: 읽는 중인 메시를 바꾸면 편집 World의 navigation에 앞 메시를
// 버린다고 먼저 알린다. 다 읽은 메시를 바꿀 때와 게임 World에서는 그 알림이 없다.
TEST(MeshLoad_ReplacingALoadTellsNavigation) {
    for (const WorldKind kind : {WorldKind::Editor, WorldKind::Game}) {
        rocks::test::navigation_notice::NavigationNoticeRecorder navigation;
        LoadRig rig;
        rig.navigation = &navigation;
        REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, false, kind));
        ObjectHandle actor;
        ObjectHandle mesh;
        REQUIRE(rig.Spawn(MeshA, actor, mesh));
        const auto waits = [&]() noexcept {
            auto pending = rig.world->With<PrimitiveComponent>(
                mesh, [](const PrimitiveComponent& primitive) noexcept {
                    return primitive.IsNavigationGeometryPending();
                });
            return pending && pending.Value();
        };
        CHECK(waits());
        navigation.Clear();
        REQUIRE(rig.SetMesh(mesh, MeshB));
        CHECK(navigation.pendingChanges == (kind == WorldKind::Editor ? 1u : 0u));

        navigation.Clear();
        REQUIRE(rig.Settle());
        CHECK(!waits());
        CHECK(navigation.dataChanges > 0u);
        CHECK(navigation.pendingChanges == 0u);

        navigation.Clear();
        REQUIRE(rig.SetMesh(mesh, MeshC));
        CHECK(waits());
        CHECK(navigation.pendingChanges == 0u);
    }
}

// 33.7절 10(ERD168): 리플렉션 편집(setter AssignStaticMesh)으로 staticMesh를 바꾸면 사본을 지우고
// 새 메시를 요청한다. 같은 값 편집은 요청하지 않고, undo로 돌아가면 옛 메시를 다시 요청한다.
TEST(MeshLoad_EditRequestsNewMesh) {
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshA, actor, mesh));
    REQUIRE(rig.Settle());
    REQUIRE(rig.View(mesh).loaded && rig.View(mesh).slots == SlotsA);

    World& world = *rig.world;
    auto type = rig.types.Acquire(ObjectTypeIdOf<StaticMeshComponent>());
    REQUIRE(type);
    PropertyPathBuffer meshPath;
    REQUIRE(ParsePropertyPath(type.Value(), StringView("staticMesh"), meshPath));
    const Guid meshField = meshPath.View().steps[0].fieldId;
    DetachedValue before(world.Objects().ObjectAllocator());
    REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), mesh, meshField, before));

    const ObjectHandle targets[] = {mesh};
    FieldValue meshB(rig.allocator);
    meshB.kind = ValueKind::SoftObjectReference;
    meshB.guid = FixedId(MeshB).value;
    auto edited = EditField(world.Objects(), world.Access(), targets, meshPath.View(), meshB,
                            EditChangeKind::Committed, EditOrigin::Tool);
    REQUIRE(edited);
    // ReadOnly지만 setter가 있어 쓰인다(CN-D14).
    CHECK(edited.Value().written == 1 && edited.Value().failed == 0);
    CHECK(!rig.View(mesh).loaded && rig.View(mesh).pending);
    REQUIRE(rig.Settle());
    CHECK(rig.View(mesh).loaded && rig.View(mesh).slots == SlotsB);
    const auto requests = rig.Loader()->Stats().requests;

    // 같은 값은 쓰지 않아 다시 요청하지 않는다(사본 그대로).
    auto same = EditField(world.Objects(), world.Access(), targets, meshPath.View(), meshB,
                          EditChangeKind::Committed, EditOrigin::Tool);
    REQUIRE(same);
    CHECK(same.Value().unchanged == 1 && same.Value().written == 0);
    CHECK(rig.View(mesh).loaded && !rig.View(mesh).pending);
    CHECK(rig.Loader()->Stats().requests == requests);

    // undo는 A를 되쓰고 다시 요청한다.
    const Guid fields[] = {meshField};
    DetachedValue* const boxes[] = {&before};
    const UndoTarget undo[] = {
        {mesh, Span<const Guid>(fields, 1), Span<DetachedValue* const>(boxes, 1)}};
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(undo, 1)));
    CHECK(!rig.View(mesh).loaded && rig.View(mesh).pending);
    REQUIRE(rig.Settle());
    CHECK(rig.View(mesh).loaded && rig.View(mesh).slots == SlotsA);
    CHECK(rig.View(mesh).extent.x == HalfA);
}
#endif

// 33.7절 3: 컴포넌트 파괴는 lease를 놓는다(Settle 뒤 상주 0). 대기 중 파괴는 늦은 통지가
// 무동작이다.
TEST(MeshLoad_ReleaseOnDestroy) {
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    ObjectHandle loadedActor;
    ObjectHandle loadedMesh;
    REQUIRE(rig.Spawn(MeshA, loadedActor, loadedMesh));
    REQUIRE(rig.Settle());
    REQUIRE(rig.View(loadedMesh).loaded);
    ObjectHandle pendingActor;
    ObjectHandle pendingMesh;
    REQUIRE(rig.Spawn(MeshB, pendingActor, pendingMesh));
    REQUIRE(rig.world->DestroyComponent(loadedMesh));
    REQUIRE(rig.world->DestroyActor(pendingActor));
    REQUIRE(rig.world->Tick(FrameSeconds));
    CHECK(rig.Loader()->Stats().held == 0 && rig.Loader()->Stats().pending == 0);
    const uint64 staleBefore = rig.Loader()->Stats().staleNotices;
    REQUIRE(rig.Settle());
    // 대기 중 놓은 B 티켓의 Cancelled가 늦은 통지로 버려진다.
    CHECK(rig.Loader()->Stats().staleNotices > staleBefore);
    CHECK(rig.ResidentUnits() == 0);
}

// 33.7절 4: 매니페스트에 없는 id는 요청 오류(대기 없음, 바로 시작), IO 오류는 실패 통지(대기 해제,
// 사본 없음, 시작).
TEST(MeshLoad_FailuresDoNotBlockStart) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    ObjectHandle missingActor;
    ObjectHandle missingMesh;
    REQUIRE(rig.Spawn(MissingMesh, missingActor, missingMesh));
    CHECK(!rig.View(missingMesh).pending && !rig.View(missingMesh).loaded);
    CHECK(rig.Loader()->Stats().requests == 0);
    CHECK(logs.Warnings() == 1);

    TestPackageIo::File* file = rig.io.FindFile(rig.paths[1].View());
    REQUIRE(file != nullptr);
    file->completeError = ErrorCode::CorruptData;
    ObjectHandle brokenActor;
    ObjectHandle brokenMesh;
    REQUIRE(rig.Spawn(MeshB, brokenActor, brokenMesh));
    CHECK(rig.View(brokenMesh).pending);
    REQUIRE(rig.world->Tick(FrameSeconds));
    CHECK(rig.Playing(missingActor) && !rig.Playing(brokenActor));
    REQUIRE(rig.Settle());
    CHECK(!rig.View(brokenMesh).pending && !rig.View(brokenMesh).loaded);
    CHECK(rig.Loader()->Stats().failed == 1 && rig.Loader()->Stats().held == 0);
    CHECK(logs.Warnings() == 2);
    CHECK(rig.Loader()->FindLease(brokenMesh, StaticMeshComponent::StaticMeshAssetSlot) == nullptr);
    REQUIRE(rig.world->Tick(FrameSeconds));
    CHECK(rig.Playing(brokenActor));
}

// 33.7절 5: loader 없는 World·묶이지 않은 loader는 요청하지 않고 대기도 없다. 다른 manager 묶기는
// AlreadyExists, 같은 manager는 성공.
TEST(MeshLoad_NoLoaderOrUnboundLoader) {
    {
        LoadRig rig;
        REQUIRE(rig.StartAssets() && rig.StartWorld(false));
        ObjectHandle actor;
        ObjectHandle mesh;
        REQUIRE(rig.Spawn(MeshA, actor, mesh));
        CHECK(!rig.View(mesh).pending);
        REQUIRE(rig.world->Tick(FrameSeconds));
        CHECK(rig.Playing(actor));
    }

    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, false));
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshA, actor, mesh));
    CHECK(!rig.View(mesh).pending && rig.Loader()->Manager() == nullptr);
    CHECK(rig.Loader()->Stats().requests == 0);
    REQUIRE(rig.world->Tick(FrameSeconds));
    CHECK(rig.Playing(actor));

    REQUIRE(rig.Loader()->BindManager(*rig.manager));
    CHECK(rig.Loader()->BindManager(*rig.manager));
    AssetManager other(rig.managerConfig);
    auto rebound = rig.Loader()->BindManager(other);
    CHECK(!rebound && rebound.Error() == ErrorCode::AlreadyExists);
    // 묶은 뒤 바꾼 메시는 요청한다.
    REQUIRE(rig.SetMesh(mesh, MeshB));
    CHECK(rig.View(mesh).pending);
    REQUIRE(rig.Settle());
    CHECK(rig.View(mesh).loaded && rig.View(mesh).slots == SlotsB);
}

// 33.7절 5: EngineAssets 없는 World는 바깥 계약 키 AssetManager에 묶이고(RocksStrata 37.13절 3)
// 묶인 loader가 요청한다. 그 키에 값이 없는 창이면 묶이지 않는다.
TEST(MeshLoad_OuterManagerBinds) {
    LoadRig rig;
    REQUIRE(rig.StartAssets());
    rig.outer.context = rig.manager.Get();
    rig.outer.find = [](const void* context, SubsystemKey key) noexcept -> void* {
        if (key != SubsystemKeyOf<AssetManager>()) {
            return nullptr;
        }

        return const_cast<void*>(context);
    };
    REQUIRE(rig.StartWorld(true, false));
    CHECK(rig.Loader()->Manager() == rig.manager.Get());
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshA, actor, mesh));
    CHECK(rig.View(mesh).pending);
    REQUIRE(rig.Settle());
    CHECK(rig.View(mesh).loaded && rig.View(mesh).slots == SlotsA);

    // 창이 AssetManager 키를 묻고도 값을 주지 않으면 묶이지 않는다(다른 키 값은 그 형으로 읽히므로
    // 어느 키에도 값을 주지 않는다). 창 문맥은 World보다 오래 산다.
    struct OuterProbe {
        bool askedManager = false;
    };
    OuterProbe probe;
    LoadRig other;
    REQUIRE(other.StartAssets());
    other.outer.context = &probe;
    other.outer.find = [](const void* context, SubsystemKey key) noexcept -> void* {
        if (key == SubsystemKeyOf<AssetManager>()) {
            const_cast<OuterProbe*>(static_cast<const OuterProbe*>(context))->askedManager = true;
        }

        return nullptr;
    };
    REQUIRE(other.StartWorld(true, false));
    CHECK(probe.askedManager);
    CHECK(other.Loader()->Manager() == nullptr);
}

// 33.7절 9: 하위 객체 경로 참조는 요청하지 않는다(Warning, 대기 없음, Actor 바로 시작 — 33.6절).
TEST(MeshLoad_SubObjectPathIsNotRequested) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshA, actor, mesh));
    const uint32 before = logs.Warnings();
    REQUIRE(rig.world
                ->With<StaticMeshComponent>(
                    mesh,
                    [&](StaticMeshComponent& target) noexcept {
                        SoftObjectRef<StaticMesh> value(rig.allocator);
                        if (auto set = value.TryAssign(FixedId(MeshA), "Sub"); !set) {
                            return set;
                        }

                        return target.SetStaticMesh(value);
                    })
                .IsOk());
    CHECK(!rig.View(mesh).pending && !rig.View(mesh).loaded);
    CHECK(rig.Loader()->Stats().pending == 0 && rig.Loader()->Stats().held == 0);
    CHECK(logs.Warnings() == before + 1);
    REQUIRE(rig.world->Tick(FrameSeconds));
    CHECK(rig.Playing(actor));
    REQUIRE(rig.Settle());
    CHECK(!rig.View(mesh).loaded);
}

// 33.7절 6: 준비된 항목과 대기 항목이 있는 채 World를 끝내고 Pump하면 늦은 callback이 무동작이고
// 상주 단위 0이다.
TEST(MeshLoad_WorldEndWithPendingRequest) {
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshA, actor, mesh));
    ObjectHandle loadedActor;
    ObjectHandle loadedMesh;
    REQUIRE(rig.Spawn(MeshC, loadedActor, loadedMesh));
    REQUIRE(rig.Settle());
    REQUIRE(rig.View(loadedMesh).loaded);
    REQUIRE(rig.SetMesh(mesh, MeshB));
    REQUIRE(rig.View(mesh).pending && rig.Loader()->Stats().held >= 1);
    rig.CloseWorld();
    REQUIRE(rig.Settle());
    CHECK(rig.ResidentUnits() == 0);
}

// 33.7절 7: 통지 함수 안에서 다른 slot을 여럿 요청해도(표 rehash) lease가 항목으로 돌아가고, 통지
// 안에서 자기 slot을 놓으면 lease가 놓인다.
TEST(MeshLoad_ReentrantRequestsInsideNotice) {
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    probeLog = ProbeLog{};
    probeLog.requestMore = true;
    probeLog.secondAsset = FixedId(MeshB);
    ObjectHandle actor;
    ObjectHandle probe;
    REQUIRE(rig.Spawn<SlotProbe>(0, actor, probe));
    ComponentAssetLoader& loader = *rig.Loader();
    REQUIRE(
        loader.Request(probe, 0, FixedId(MeshA), GeneratedType<StaticMesh>::Id(), &OnProbeReady));
    REQUIRE(rig.Settle());
    CHECK(probeLog.moreError == ErrorCode::None);
    CHECK(probeLog.notices == 1 + ReentrantSlots && probeLog.leases == 1 + ReentrantSlots);
    const AssetLease* first = loader.FindLease(probe, 0);
    REQUIRE(first != nullptr);
    CHECK(first->Asset() == FixedId(MeshA));
    for (uint32 slot = 1; slot <= ReentrantSlots; ++slot) {
        const AssetLease* more = loader.FindLease(probe, slot);
        CHECK(more != nullptr && more->Asset() == FixedId(MeshB));
    }

    CHECK(loader.Stats().held == 1 + ReentrantSlots);
    loader.ReleaseAll(probe);
    CHECK(loader.Stats().held == 0);

    probeLog = ProbeLog{};
    probeLog.releaseOwn = true;
    REQUIRE(loader.Request(probe, 0, FixedId(MeshC), TypeId{}, &OnProbeReady));
    REQUIRE(rig.Settle());
    CHECK(probeLog.notices == 1 && probeLog.leases == 1);
    CHECK(loader.FindLease(probe, 0) == nullptr && loader.Stats().held == 0);
    REQUIRE(rig.Settle());
    CHECK(rig.ResidentUnits() == 0);
    // 기대 타입이 다르면 실패 통지다(메시를 Package 타입으로 요청 — TypeMismatch).
    probeLog = ProbeLog{};
    REQUIRE(loader.Request(probe, 0, FixedId(MeshA), GeneratedType<Package>::Id(), &OnProbeReady));
    REQUIRE(rig.Settle());
    CHECK(probeLog.notices == 1 && probeLog.leases == 0 && loader.Stats().failed == 1);
    auto invalid = loader.Request(probe, 0, AssetId{}, TypeId{}, &OnProbeReady);
    CHECK(!invalid && invalid.Error() == ErrorCode::InvalidArgument);
}

// 33.7절 8: 사본을 넣고 지울 때 Render 다시 만들기 표시가 선다(다음 Tick의 갱신 지점에 다시
// 만든다).
TEST(MeshLoad_CopyMarksRenderState) {
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshA, actor, mesh));
    auto creates = [&]() noexcept {
        auto counted = rig.world->With<RenderProbeMesh>(
            mesh, [](RenderProbeMesh& probe) noexcept { return probe.renderCreates; });
        return counted ? counted.Value() : 0u;
    };
    REQUIRE(rig.world->Tick(FrameSeconds));
    const uint32 registered = creates();
    CHECK(registered == 1);
    REQUIRE(rig.Settle());
    REQUIRE(rig.world->Tick(FrameSeconds));
    CHECK(creates() == registered + 1);
    REQUIRE(rig.SetMesh(mesh, 0));
    REQUIRE(rig.world->Tick(FrameSeconds));
    CHECK(creates() == registered + 2);
}

// Rocks Strata 37.14절 4b STD232: Tick하지 않는 편집 World에서도 메시 로드가 남긴 Render 다시
// 보내기를 UpdateEditorFrame이 한다(배치한 Cube가 장면에 들어가는 길).
TEST(MeshLoad_EditorFrameRecreatesRenderState) {
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshA, actor, mesh));
    auto creates = [&]() noexcept {
        auto counted = rig.world->With<RenderProbeMesh>(
            mesh, [](RenderProbeMesh& probe) noexcept { return probe.renderCreates; });
        return counted ? counted.Value() : 0u;
    };
    REQUIRE(rig.world->UpdateEditorFrame(0.0));
    const uint32 registered = creates();
    CHECK(registered >= 1);
    CHECK(!rig.world->HasPendingFrameUpdates());

    // 로드가 사본을 넣으면 다시 보내기만 남는다(Tick 없이는 다시 만들지 않는다).
    REQUIRE(rig.Settle());
    CHECK(rig.View(mesh).loaded);
    CHECK(creates() == registered);
    CHECK(rig.world->HasPendingFrameUpdates());
    REQUIRE(rig.world->UpdateEditorFrame(0.0));
    CHECK(creates() == registered + 1);
    CHECK(!rig.world->HasPendingFrameUpdates());
}

// PhysicsModule 7.1.26절: 메시 단순 충돌이 UE 생성 순서(구·상자·캡슐·테이퍼드 캡슐)와 값으로
// 원소가 된다. convex·실린더는 미룬 수로 센다. 다시 읽으면 앞 값을 비운다.
TEST(MeshCollision_ReadConvertsSimpleShapes) {
    SystemAllocator allocator;
    StaticMesh mesh(allocator);
    mesh.complexity = CollisionComplexity::SimpleAsComplex;
    // 넣는 순서를 원소 순서와 다르게 해 종류별 순서임을 본다.
    CollisionTaperedCapsule tapered;
    tapered.center = Vec3d(0.0, 0.0, 5.0);
    tapered.radius0 = 2.0f;
    tapered.radius1 = 3.0f;
    tapered.length = 10.0f;
    tapered.collisionEnabled = CollisionEnabled::QueryOnly;
    REQUIRE(mesh.simpleCollision.taperedCapsules.TryPushBack(tapered));
    CollisionCapsule capsule;
    capsule.radius = 4.0f;
    capsule.length = 6.0f;
    capsule.rotation = Rotator<double>(90.0, 0.0, 0.0);
    capsule.contributeToMass = false;
    REQUIRE(mesh.simpleCollision.capsules.TryPushBack(capsule));
    CollisionBox box;
    box.center = Vec3d(1.0, 2.0, 3.0);
    box.rotation = Rotator<double>(0.0, 45.0, 0.0);
    box.size = Vec3d(2.0, 4.0, 6.0);
    REQUIRE(mesh.simpleCollision.boxes.TryPushBack(box));
    CollisionSphere sphere;
    sphere.center = Vec3d(7.0, 0.0, 0.0);
    sphere.radius = 5.0f;
    REQUIRE(mesh.simpleCollision.spheres.TryPushBack(sphere));
    CollisionCylinder cylinder;
    cylinder.center = Vec3d(0.0, CylinderSideY, 0.0);
    cylinder.radius = 3.0f;
    cylinder.length = 8.0f;
    cylinder.contributeToMass = false;
    REQUIRE(mesh.simpleCollision.cylinders.TryPushBack(cylinder));

    StaticMeshLoadInfo info(allocator);
    REQUIRE(ReadStaticMeshLoadInfo(mesh, nullptr, info));
    REQUIRE(info.collisionElements.Size() == 5);
    const BodyShapeElement& first = info.collisionElements[0];
    CHECK(first.kind == BodyGeometryKind::Sphere && first.radius == 5.0 &&
          first.center == Vec3d(7.0, 0.0, 0.0));
    const BodyShapeElement& second = info.collisionElements[1];
    CHECK(second.kind == BodyGeometryKind::Box && second.halfExtent == Vec3d(1.0, 2.0, 3.0) &&
          second.center == Vec3d(1.0, 2.0, 3.0));
    // yaw 45도 = Z축 회전(UE FRotator::Quaternion — Z = sin(22.5도), W = cos(22.5도)).
    CHECK(Near(second.rotation, Quatd(0.0, 0.0, sin(YawHalfRadians), cos(YawHalfRadians))));
    // 캡슐 반높이는 반구 포함(6/2 + 4)이다.
    const BodyShapeElement& third = info.collisionElements[2];
    CHECK(third.kind == BodyGeometryKind::Capsule && third.radius == 4.0 &&
          third.halfHeight == 7.0 && !third.contributeToMass);
    // pitch 90도 = Y축 회전(UE FRotator::Quaternion — Y = −sin(45도), W = cos(45도)).
    CHECK(Near(third.rotation, Quatd(0.0, -sin(PitchHalfRadians), 0.0, cos(PitchHalfRadians))));
    // 테이퍼드 캡슐 반높이는 (10 + 2 + 3)/2다.
    const BodyShapeElement& fourth = info.collisionElements[3];
    CHECK(fourth.kind == BodyGeometryKind::TaperedCapsule && fourth.radius == 2.0 &&
          fourth.radius1 == 3.0 && fourth.halfHeight == 7.5 &&
          fourth.center == Vec3d(0.0, 0.0, 5.0));
    CHECK(fourth.collisionEnabled == CollisionEnabled::QueryOnly && fourth.contributeToMass);
    // 원기둥(CY2): 반높이는 length/2, 테이퍼드 캡슐 뒤다.
    const BodyShapeElement& fifth = info.collisionElements[4];
    CHECK(fifth.kind == BodyGeometryKind::Cylinder && fifth.radius == 3.0 &&
          fifth.halfHeight == 4.0 && fifth.center == Vec3d(0.0, CylinderSideY, 0.0) &&
          !fifth.contributeToMass);
    CHECK(info.deferredConvexes == 0);
    CHECK(info.complexity == CollisionComplexity::SimpleAsComplex);
    // 천 환경 몫(ClothSimulation 13.4.7절 CXD43): 단순 충돌 원소 값 사본, convex·삼각형 없음.
    REQUIRE(info.clothEnvironment);
    const SimpleCollision& clothGeometry = info.clothEnvironment->geometry;
    CHECK(clothGeometry.spheres.Size() == 1 && clothGeometry.boxes.Size() == 1 &&
          clothGeometry.capsules.Size() == 1 && clothGeometry.taperedCapsules.Size() == 1 &&
          clothGeometry.cylinders.Size() == 1 && clothGeometry.convexes.IsEmpty());
    CHECK(clothGeometry.boxes[0].size == Vec3d(2.0, 4.0, 6.0) &&
          clothGeometry.spheres[0].radius == 5.0f);
    CHECK(info.clothEnvironment->convexes.IsEmpty() &&
          info.clothEnvironment->triangleMeshCount == 0);

    // convex가 있는데 package가 없으면 거부한다(Release는 convex를 읽지 않아 미룬 형상이다).
    StaticMesh convexMesh(allocator);
    REQUIRE(convexMesh.simpleCollision.convexes.TryPushBack(CollisionConvex{}));
    auto withoutPackage = ReadStaticMeshLoadInfo(convexMesh, nullptr, info);
    if constexpr (ROCKS_BUILD_RELEASE != 0) {
        CHECK(withoutPackage && info.deferredConvexes == 1);
    } else {
        CHECK(!withoutPackage && withoutPackage.Error() == ErrorCode::InvalidArgument);
    }

    StaticMesh empty(allocator);
    REQUIRE(ReadStaticMeshLoadInfo(empty, nullptr, info));
    CHECK(info.renderLodCount == 0);
    CHECK(info.collisionElements.IsEmpty() && info.deferredConvexes == 0);
    CHECK(info.complexity == CollisionComplexity::Default);
    REQUIRE(info.clothEnvironment);
    CHECK(info.clothEnvironment->geometry.ElementCount() == 0);
}

// PhysicsModule 7.1.26절: 물리 장면 World에서 로드 대기 동안 형상 원소·body가 없고, 통지 뒤 사본
// 원소(BuildBodyGeometry)로 body가 생겨 line trace가 맞는다. 다른 메시로 바꾸면 통지 전 body가
// 없어지고 뒤에 새 형상이 된다. 지원 원소가 없는 메시는 body가 없고 미룬 형상 Warning이 하나다.
// 메시를 비우면 원소·body가 없다.
TEST(MeshCollision_LoadCreatesAndReplacesBody) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshA, actor, mesh));
    HitResult hit;
    BodyShapeElement first;
    CHECK(rig.Elements(mesh, first) == 0);
    CHECK(!rig.HasBody(mesh) && !rig.TraceDown(hit));

    REQUIRE(rig.Settle());
    REQUIRE(rig.Elements(mesh, first) == 1);
    CHECK(first.kind == BodyGeometryKind::Box && first.halfExtent == Vec3d(HalfA, HalfA, HalfA));
    CHECK(rig.HasBody(mesh));
    REQUIRE(rig.TraceDown(hit));
    CHECK(fabs(hit.location.z - HalfA) <= HitTolerance && hit.component == mesh);

    REQUIRE(rig.SetMesh(mesh, MeshB));
    CHECK(!rig.HasBody(mesh) && !rig.TraceDown(hit));
    REQUIRE(rig.Settle());
    REQUIRE(rig.TraceDown(hit));
    CHECK(fabs(hit.location.z - HalfB) <= HitTolerance);

    // 원기둥 메시(CY2 — 반경 1, length 1 → 윗면 0.5)는 원기둥 body다.
    const uint32 before = logs.Warnings();
    REQUIRE(rig.SetMesh(mesh, MeshC));
    REQUIRE(rig.Settle());
    CHECK(rig.View(mesh).loaded && rig.HasBody(mesh));
    REQUIRE(rig.Elements(mesh, first) == 1);
    CHECK(first.kind == BodyGeometryKind::Cylinder && first.halfHeight == DefaultCylinderHalf);
    REQUIRE(rig.TraceDown(hit));
    CHECK(fabs(hit.location.z - DefaultCylinderHalf) <= HitTolerance);
    CHECK(logs.Warnings() == before + NoRenderLodWarnings);

    REQUIRE(rig.SetMesh(mesh, MeshB));
    REQUIRE(rig.Settle());
    REQUIRE(rig.HasBody(mesh));
    REQUIRE(rig.SetMesh(mesh, 0));
    CHECK(rig.Elements(mesh, first) == 0 && !rig.HasBody(mesh) && !rig.TraceDown(hit));
}

// PhysicsModule 7.1.27절: convex 메시는 패키지 bulk에서 점을 읽어 원소 transform을 구운 hull
// body가 된다(윗면 = HalfD + ConvexLiftD). convex는 테이퍼드 캡슐 뒤 원소다(UE CreateGeometry
// 순서). Release 구성은 실행 중 hull을 만들지 않아 테이퍼드 캡슐만 남고 미룬 형상 Warning이다. 렌더
// LOD가 없어 삼각형 미룸 Warning도 하나다.
TEST(MeshCollision_ConvexFromPackageBulk) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshD, actor, mesh));
    const uint32 before = logs.Warnings();
    REQUIRE(rig.Settle());
    REQUIRE(rig.View(mesh).loaded);
    HitResult hit;
    BodyShapeElement first;
    BodyShapeElement last;
    if constexpr (ROCKS_BUILD_RELEASE != 0) {
        CHECK(rig.Elements(mesh, first) == 1 && first.kind == BodyGeometryKind::TaperedCapsule);
        CHECK(logs.Warnings() == before + 1 + NoRenderLodWarnings);
        return;
    }

    REQUIRE(rig.Elements(mesh, first, &last) == 2);
    CHECK(first.kind == BodyGeometryKind::TaperedCapsule);
    REQUIRE(last.kind == BodyGeometryKind::Convex && last.convex);
    CHECK(last.convex->points.Size() == CubeCorners);
    CHECK(last.convex->points[CubeCorners - 1] == Vec3d(HalfD, HalfD, HalfD + ConvexLiftD));
    CHECK(rig.HasBody(mesh) && logs.Warnings() == before + NoRenderLodWarnings);
    REQUIRE(rig.TraceDown(hit));
    CHECK(fabs(hit.location.z - (HalfD + ConvexLiftD)) <= HitTolerance);
    // 천 환경 몫(ClothSimulation 13.4.7절 CXD43): convex 캐시가 원소 차례로 있고(정육면체 면 6),
    // 복잡 충돌이 없어 삼각형 메시 수는 0이다.
    CHECK(rig.world->With<StaticMeshComponent>(mesh, [](StaticMeshComponent& target) noexcept {
        const SharedPtr<const ClothEnvironmentGeometry>& environment =
            target.LoadedMeshInfo().clothEnvironment;
        REQUIRE(environment);
        CHECK(environment->geometry.taperedCapsules.Size() == 1 &&
              environment->geometry.convexes.Size() == 1);
        REQUIRE(environment->convexes.Size() == 1);
        CHECK(environment->convexes[0].present && environment->convexes[0].faces.Size() == 6);
        CHECK(environment->triangleMeshCount == 0);
    }));
}

// PhysicsModule 7.1.27절: convex bulk가 손상된 메시는 로드 실패다(원소·body 없음). 손상 원인
// Warning과 로드 실패 Warning이 하나씩이다. Release 구성은 convex를 읽지 않아 미룬 형상 Warning
// 하나와 렌더 LOD가 없어 삼각형 미룸 Warning(7.1.29절 PH6d1b)이다.
TEST(MeshCollision_ConvexCorruptBulkFails) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshE, actor, mesh));
    const uint32 before = logs.Warnings();
    REQUIRE(rig.Settle());
    BodyShapeElement first;
    CHECK(rig.Elements(mesh, first) == 0 && !rig.HasBody(mesh));
    constexpr uint32 ExpectedWarnings = ROCKS_BUILD_RELEASE != 0 ? 1 + NoRenderLodWarnings : 2;
    CHECK(logs.Warnings() == before + ExpectedWarnings);
}

// PhysicsModule 7.1.28절(UE UpdateCollisionFromStaticMesh): useDefaultCollision 컴포넌트는 사본이
// 들어오면 메시 기본 충돌 값을 자기 값으로 들인다(body object type이 바뀌어 질의 필터가 가른다).
// 끈 컴포넌트는 자기 값이다. 들인 값은 자기 값이라 사용자 지정 setter가 그 값에서 출발한다(표지는
// 그대로). 표에 없는 메시 이름은 그 이름과 자기 값이다. 로드 뒤 켠 표지는 다음 사본
// 때 적용한다. profile 이름 setter는 표지를 끈다.
TEST(MeshCollision_UseDefaultCollisionCopiesMeshValues) {
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actors[3];
    ObjectHandle meshes[3];
    for (uint32 index = 0; index < 3; ++index) {
        REQUIRE(rig.Spawn<RenderProbeMesh>(MeshF, actors[index], meshes[index]));
        const bool use = index != 1;
        REQUIRE(rig.world->With<StaticMeshComponent>(
            meshes[index],
            [&](StaticMeshComponent& target) noexcept { target.SetUseDefaultCollision(use); }));
    }

    REQUIRE(rig.Settle());
    const auto resolve = [&](ObjectHandle component, ResolvedCollision& out,
                             String& name) noexcept {
        auto done = rig.world->With<StaticMeshComponent>(
            component, [&](StaticMeshComponent& target) noexcept {
                auto resolved = target.TryResolveCollision();
                if (!resolved || !name.TryAssign(target.CollisionProfileName())) {
                    return false;
                }

                out = resolved.Value();
                return true;
            });
        return done && done.Value();
    };
    const auto traceOnly = [&](CollisionChannel channel, HitResult& hit) noexcept {
        return LineTraceFirst(*rig.world, Vec3d(0.0, 0.0, TraceHeight),
                              Vec3d(0.0, 0.0, -TraceHeight),
                              QueryFilter::ByObjectTypes(CollisionObjectTypeBit(channel)), {}, hit);
    };

    ResolvedCollision resolved;
    String name(rig.allocator);
    REQUIRE(resolve(meshes[0], resolved, name));
    CHECK(name.View() == StringView(CustomCollisionProfileName));
    CHECK(resolved.objectType == CollisionChannel::WorldDynamic);
    CHECK(resolved.collisionEnabled == CollisionEnabled::QueryOnly);
    REQUIRE(resolve(meshes[1], resolved, name));
    CHECK(resolved.objectType == CollisionChannel::WorldStatic);
    CHECK(resolved.collisionEnabled == CollisionEnabled::QueryAndPhysics);
    HitResult hit;
    REQUIRE(traceOnly(CollisionChannel::WorldDynamic, hit));
    CHECK(hit.component == meshes[0] || hit.component == meshes[2]);
    REQUIRE(traceOnly(CollisionChannel::WorldStatic, hit));
    CHECK(hit.component == meshes[1]);

    // 들인 값에서 출발하는 사용자 지정 setter(UE: 인스턴스 값을 바꾼다).
    REQUIRE(
        rig.world->With<StaticMeshComponent>(meshes[0], [](StaticMeshComponent& target) noexcept {
            return target.SetCollisionObjectType(CollisionChannel::PhysicsBody).IsOk() &&
                   target.UsesDefaultCollision();
        }));
    REQUIRE(resolve(meshes[0], resolved, name));
    CHECK(resolved.objectType == CollisionChannel::PhysicsBody);
    CHECK(resolved.collisionEnabled == CollisionEnabled::QueryOnly);

    // 표에 없는 메시 이름: 그 이름, 자기 값(PhysicsBody·QueryOnly) 그대로.
    REQUIRE(rig.SetMesh(meshes[0], MeshG) && rig.Settle());
    REQUIRE(resolve(meshes[0], resolved, name));
    CHECK(name.View() == StringView(MeshGProfile));
    CHECK(resolved.objectType == CollisionChannel::PhysicsBody);
    CHECK(resolved.collisionEnabled == CollisionEnabled::QueryOnly);

    // 로드 뒤 켠 표지는 다음 사본 때 적용한다.
    REQUIRE(
        rig.world->With<StaticMeshComponent>(meshes[1], [](StaticMeshComponent& target) noexcept {
            target.SetUseDefaultCollision(true);
        }));
    REQUIRE(resolve(meshes[1], resolved, name));
    CHECK(resolved.objectType == CollisionChannel::WorldStatic);
    REQUIRE(rig.SetMesh(meshes[1], MeshH) && rig.Settle());
    REQUIRE(resolve(meshes[1], resolved, name));
    CHECK(resolved.objectType == CollisionChannel::Pawn);

    REQUIRE(
        rig.world->With<StaticMeshComponent>(meshes[2], [](StaticMeshComponent& target) noexcept {
            return target.SetCollisionProfileName("Pawn").IsOk() && !target.UsesDefaultCollision();
        }));
    REQUIRE(resolve(meshes[2], resolved, name));
    CHECK(name.View() == StringView("Pawn"));
}

// PhysicsModule 7.1.29절 PH6d1b: Default·SimpleAndComplex 메시는 충돌 LOD의 충돌 켠 섹션
// 삼각형만 v0·v1을 바꿔 읽는다(index 1, 0, 2 — 끈 섹션 HiddenX 없음). 상자는 단순 전용, 메시는
// complex 전용이다: 단순 trace는 상자에, complex trace는 렌더 앞면(−X)의 메시에 맞는다(질의는
// 뒷면을 무시하므로 교환이 틀리면 맞지 않는다). Release 구성은 삼각형을 미루고 Warning이다.
TEST(MeshTriangles_ReadCollisionSectionsFlipped) {
    for (const uint64 id : {MeshTri, MeshTriExplicit}) {
        MeshLoadLogs logs;
        LogInstallScope installed(logs.logs);
        LoadRig rig;
        REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
        ObjectHandle actor;
        ObjectHandle mesh;
        REQUIRE(rig.Spawn<RenderProbeMesh>(id, actor, mesh));
        const uint32 before = logs.Warnings();
        REQUIRE(rig.Settle());
        REQUIRE(rig.View(mesh).loaded);
        usize vertices = 0;
        const Array<uint32> indices = rig.LoadedIndices(mesh, vertices);
        HitResult hit;
        if constexpr (ROCKS_BUILD_RELEASE != 0) {
            CHECK(indices.IsEmpty() && logs.Warnings() == before + 1);
            continue;
        }

        CHECK(logs.Warnings() == before);
        CHECK(vertices == 2 * PlaneVertices);
        REQUIRE(indices.Size() == PlaneVertices);
        CHECK(indices[0] == 1 && indices[1] == 0 && indices[2] == 2);
        BodyShapeElement first;
        BodyShapeElement last;
        REQUIRE(rig.Elements(mesh, first, &last) == 2);
        CHECK(first.kind == BodyGeometryKind::Box && first.simpleQuery && !first.complexQuery);
        CHECK(first.motionRule == BodyElementMotionRule::None);
        CHECK(last.kind == BodyGeometryKind::TriangleMesh && !last.simpleQuery &&
              last.complexQuery && last.motionRule == BodyElementMotionRule::None);
        CHECK(last.doubleSided == (id == MeshTriExplicit));
        REQUIRE(rig.TraceDown(hit));
        CHECK(fabs(hit.location.z - HalfTri) <= HitTolerance);
        CHECK(!rig.TraceDown(hit, true));
        CHECK(!rig.TraceAlongX(hit, false));
        REQUIRE(rig.TraceAlongX(hit, true));
        CHECK(hit.component == mesh);
        CHECK(fabs(hit.location.x - TriangleX) <= HitTolerance);
        CHECK(hit.impactNormal.x < 0.0);
    }
}

// PhysicsModule 7.1.29절 PH6d1b: ComplexAsSimple 메시는 끝 너머 lodForCollision을 마지막 LOD(32비트
// index)로 자른다. 상자는 Dynamic에서만 쓰는 원소, 메시는 두 역할(Dynamic이면 단순 역할 없음)이다.
// Kinematic이면 메시가 두 역할을 맡고 상자에는 맞지 않는다. 시뮬레이션을 켜면 물리 Warning 하나와
// 함께 상자가 단순 형상이 되고 메시는 complex 전용이다. 끄면 되돌린다(Warning 없음).
TEST(MeshTriangles_ComplexAsSimpleRolesFollowSimulation) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshTriWide, actor, mesh));
    REQUIRE(rig.world->With<StaticMeshComponent>(mesh, [](StaticMeshComponent& target) noexcept {
        target.SetMobility(ComponentMobility::Movable);
        target.SetEnableGravity(false);
    }));
    const uint32 before = logs.Warnings();
    REQUIRE(rig.Settle());
    usize vertices = 0;
    const Array<uint32> indices = rig.LoadedIndices(mesh, vertices);
    HitResult hit;
    if constexpr (ROCKS_BUILD_RELEASE != 0) {
        CHECK(indices.IsEmpty() && logs.Warnings() == before + 1);
        return;
    }

    CHECK(vertices == 2 * PlaneVertices);
    REQUIRE(indices.Size() == PlaneVertices);
    CHECK(indices[0] == 4 && indices[1] == 3 && indices[2] == 5);
    BodyShapeElement first;
    BodyShapeElement last;
    REQUIRE(rig.Elements(mesh, first, &last) == 2);
    CHECK(first.kind == BodyGeometryKind::Box &&
          first.motionRule == BodyElementMotionRule::DynamicOnly);
    CHECK(last.kind == BodyGeometryKind::TriangleMesh && last.simpleQuery && last.complexQuery &&
          last.motionRule == BodyElementMotionRule::NoSimpleWhenDynamic);
    CHECK(!rig.TraceDown(hit));
    CHECK(!rig.TraceDown(hit, true));
    REQUIRE(rig.TraceAlongX(hit, false));
    CHECK(fabs(hit.location.x - TriangleX) <= HitTolerance);
    REQUIRE(rig.TraceAlongX(hit, true));
    CHECK(fabs(hit.location.x - TriangleX) <= HitTolerance);
    CHECK(logs.Warnings() == before && logs.PhysicsWarnings() == 0);

    const auto simulate = [&](bool on) noexcept {
        return rig.world
            ->With<StaticMeshComponent>(
                mesh, [on](StaticMeshComponent& target) noexcept { target.SetSimulatePhysics(on); })
            .IsOk();
    };
    REQUIRE(simulate(true));
    CHECK(logs.PhysicsWarnings() == 1);
    REQUIRE(rig.TraceDown(hit));
    CHECK(fabs(hit.location.z - HalfTri) <= HitTolerance);
    CHECK(!rig.TraceDown(hit, true));
    CHECK(!rig.TraceAlongX(hit, false));
    REQUIRE(rig.TraceAlongX(hit, true));
    CHECK(fabs(hit.location.x - TriangleX) <= HitTolerance);

    REQUIRE(simulate(false));
    CHECK(!rig.TraceDown(hit));
    REQUIRE(rig.TraceAlongX(hit, false));
    CHECK(logs.Warnings() == before && logs.PhysicsWarnings() == 1);
}

// PhysicsModule 7.1.29절 PH6d1b: 처음부터 시뮬레이션하는 ComplexAsSimple body는 만들 때 물리
// Warning 하나와 함께 상자가 단순 형상이다. 단순 형상이 없는 ComplexAsSimple 메시는 시뮬레이션
// 충돌이 없다는 Warning이고 메시는 complex 전용이다.
TEST(MeshTriangles_ComplexAsSimpleCreatedSimulating) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actors[2];
    ObjectHandle withBox;
    ObjectHandle bare;
    const auto simulate = [&](ObjectHandle component) noexcept {
        return rig.world
            ->With<StaticMeshComponent>(component,
                                        [](StaticMeshComponent& target) noexcept {
                                            target.SetMobility(ComponentMobility::Movable);
                                            target.SetEnableGravity(false);
                                            target.SetSimulatePhysics(true);
                                        })
            .IsOk();
    };
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshTriWide, actors[0], withBox));
    REQUIRE(simulate(withBox));
    REQUIRE(rig.Settle());
    HitResult hit;
    if constexpr (ROCKS_BUILD_RELEASE != 0) {
        CHECK(logs.PhysicsWarnings() == 0);
        return;
    }

    CHECK(logs.PhysicsWarnings() == 1);
    REQUIRE(rig.TraceDown(hit));
    CHECK(hit.component == withBox && fabs(hit.location.z - HalfTri) <= HitTolerance);
    CHECK(!rig.TraceAlongX(hit, false));

    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshTriBare, actors[1], bare));
    REQUIRE(simulate(bare));
    REQUIRE(rig.Settle());
    CHECK(logs.PhysicsWarnings() == 2);
    REQUIRE(rig.HasBody(bare));
    CHECK(!rig.TraceAlongX(hit, false));
    REQUIRE(rig.TraceAlongX(hit, true));
    CHECK(fabs(hit.location.x - TriangleX) <= HitTolerance);
}

// PhysicsModule 7.1.29절 PH6d1b(UE bMakeComplexGeometry): SimpleAsComplex 메시는 단순 형상이 있으면
// 삼각형을 읽지 않고 상자가 두 역할을 맡는다(complex trace도 상자). 단순 형상이 없으면 삼각형을
// 읽고(음수 lodForCollision은 LOD 0) 메시는 complex 전용이다.
TEST(MeshTriangles_SimpleAsComplexReadsOnlyWithoutSimpleShapes) {
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actors[2];
    ObjectHandle withBox;
    ObjectHandle onlyMesh;
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshTriSac, actors[0], withBox));
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshTriOnly, actors[1], onlyMesh));
    REQUIRE(rig.Settle());
    usize vertices = 0;
    CHECK(rig.LoadedIndices(withBox, vertices).IsEmpty());
    BodyShapeElement first;
    REQUIRE(rig.Elements(withBox, first) == 1);
    CHECK(first.kind == BodyGeometryKind::Box && first.simpleQuery && first.complexQuery);
    HitResult hit;
    REQUIRE(rig.TraceDown(hit, true));
    CHECK(hit.component == withBox && fabs(hit.location.z - HalfTri) <= HitTolerance);
    CHECK(!rig.TraceAlongX(hit, false));
    if constexpr (ROCKS_BUILD_RELEASE != 0) {
        CHECK(rig.Elements(onlyMesh, first) == 0);
        return;
    }

    CHECK(rig.LoadedIndices(onlyMesh, vertices).Size() == PlaneVertices);
    REQUIRE(rig.Elements(onlyMesh, first) == 1);
    CHECK(first.kind == BodyGeometryKind::TriangleMesh && !first.simpleQuery && first.complexQuery);
    REQUIRE(rig.TraceAlongX(hit, true));
    CHECK(hit.component == onlyMesh && fabs(hit.location.x - TriangleX) <= HitTolerance);
}

// PhysicsModule 7.1.29절 PH6d1b: 범위 밖 index는 로드 실패다(원소·body 없음 — 손상 Warning과 로드
// 실패 Warning). stream 없는 충돌 LOD는 삼각형을 미루고 Warning 하나, 상자는 그대로다. Release
// 구성은 손상 메시도 bulk를 읽지 않아 미룸 Warning 하나에 상자가 남는다.
TEST(MeshTriangles_CorruptAndStreamlessLods) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actors[2];
    ObjectHandle corrupt;
    ObjectHandle server;
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshTriCorrupt, actors[0], corrupt));
    uint32 before = logs.Warnings();
    REQUIRE(rig.Settle());
    BodyShapeElement first;
    if constexpr (ROCKS_BUILD_RELEASE != 0) {
        CHECK(rig.Elements(corrupt, first) == 1 && logs.Warnings() == before + 1);
    } else {
        CHECK(rig.Elements(corrupt, first) == 0 && !rig.HasBody(corrupt));
        CHECK(logs.Warnings() == before + 2);
    }

    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshTriServer, actors[1], server));
    before = logs.Warnings();
    REQUIRE(rig.Settle());
    usize vertices = 0;
    CHECK(rig.LoadedIndices(server, vertices).IsEmpty());
    CHECK(rig.Elements(server, first) == 1 && first.kind == BodyGeometryKind::Box);
    CHECK(logs.Warnings() == before + 1);
}

// 공유 값 시험 값이다(33.5절).
struct ShareProbeValue final : ComponentAssetShared {
    explicit ShareProbeValue(uint32 slot) noexcept : slot(slot) {
    }

    uint32 slot = 0;
};

struct OtherShareValue final : ComponentAssetShared {};

// 공유 값을 찾지 못한 통지의 slot 표지다.
constexpr uint32 ShareNoSlot = 0xffffffffu;
// 물리 장면이 없을 때의 공유 형상 수 표지다.
constexpr uint32 NoPhysicsScene = 0xffffffffu;

// 공유 값 시험 통지 기록이다.
struct ShareLog {
    uint32 notices = 0;
    // 찾은 값을 넣은 slot이다(없으면 ShareNoSlot).
    uint32 foundSlot = ShareNoSlot;
    uint32 added = 0;
    bool otherFound = false;
    // 참이면 통지 안에서 자기 slot을 놓은 뒤 넣는다.
    bool releaseOwn = false;
    ErrorCode duplicate = ErrorCode::None;
    ErrorCode failedAdd = ErrorCode::None;
    ErrorCode releasedAdd = ErrorCode::None;
};

ShareLog shareLog;

ErrorCode AddShareProbe(const ComponentAssetReady& ready) noexcept {
    auto value = SharedPtr<ShareProbeValue>::TryMake(*ready.allocator, ready.slot);
    if (!value) {
        return value.Error();
    }

    auto added = ready.loader->AddShared(ready, Move(value.Value()));
    return added ? ErrorCode::None : added.Error();
}

void OnShareReady(const ComponentAssetReady& ready) noexcept {
    ++shareLog.notices;
    if (ready.error != ErrorCode::None) {
        shareLog.failedAdd = AddShareProbe(ready);
        return;
    }

    if (shareLog.releaseOwn) {
        ready.loader->Release(ready.component, ready.slot);
        shareLog.releasedAdd = AddShareProbe(ready);
        return;
    }

    if (ready.loader->FindShared<OtherShareValue>(ready)) {
        shareLog.otherFound = true;
    }

    if (auto found = ready.loader->FindShared<ShareProbeValue>(ready)) {
        shareLog.foundSlot = found->slot;
        return;
    }

    if (AddShareProbe(ready) == ErrorCode::None) {
        ++shareLog.added;
        shareLog.duplicate = AddShareProbe(ready);
    }
}

// 33.5절 공유 값(ERD81): 같은 에셋 두 slot은 값 하나(뒤 통지가 앞 통지의 값을 찾음), 다른 타입은
// 못 찾음, 같은 키 다시 넣기 AlreadyExists. 한 slot을 놓아도 남고 모두 놓으면 0이다. 교체(같은
// slot에 다른 에셋 요청)는 옛 객체 holder를 놓는다(마지막이면 값도). 실패 통지의
// 넣기는 InvalidArgument, 자기 slot을 놓은 통지 안의 넣기는 NotFound다. ReleaseAll도 값을 놓는다.
TEST(MeshShare_LoaderSharedValueRules) {
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    shareLog = ShareLog{};
    ObjectHandle actor;
    ObjectHandle probe;
    REQUIRE(rig.Spawn<SlotProbe>(0, actor, probe));
    ComponentAssetLoader& loader = *rig.Loader();
    REQUIRE(loader.Request(probe, 0, FixedId(MeshA), TypeId{}, &OnShareReady));
    REQUIRE(rig.Settle());
    REQUIRE(loader.Request(probe, 1, FixedId(MeshA), TypeId{}, &OnShareReady));
    REQUIRE(rig.Settle());
    CHECK(shareLog.notices == 2 && shareLog.added == 1 && shareLog.foundSlot == 0);
    CHECK(!shareLog.otherFound && shareLog.duplicate == ErrorCode::AlreadyExists);
    CHECK(loader.Stats().sharedValues == 1);
    loader.Release(probe, 0);
    CHECK(loader.Stats().sharedValues == 1);
    loader.Release(probe, 1);
    CHECK(loader.Stats().sharedValues == 0);

    // 교체: slot 0·1이 A를 쥔 채 slot 1을 B로 바꾸면 A 값은 남고 B 값이 생긴다. slot 0도 B로
    // 바꾸면 A의 마지막 holder가 놓여 A 값이 사라진다.
    shareLog = ShareLog{};
    REQUIRE(loader.Request(probe, 0, FixedId(MeshA), TypeId{}, &OnShareReady));
    REQUIRE(loader.Request(probe, 1, FixedId(MeshA), TypeId{}, &OnShareReady));
    REQUIRE(rig.Settle());
    CHECK(shareLog.added == 1 && loader.Stats().sharedValues == 1);
    REQUIRE(loader.Request(probe, 1, FixedId(MeshB), TypeId{}, &OnShareReady));
    CHECK(loader.Stats().sharedValues == 1);
    REQUIRE(rig.Settle());
    CHECK(shareLog.added == 2 && loader.Stats().sharedValues == 2);
    REQUIRE(loader.Request(probe, 0, FixedId(MeshB), TypeId{}, &OnShareReady));
    CHECK(loader.Stats().sharedValues == 1);
    REQUIRE(rig.Settle());
    CHECK(shareLog.added == 2 && shareLog.foundSlot == 1 && loader.Stats().sharedValues == 1);
    loader.ReleaseAll(probe);
    CHECK(loader.Stats().sharedValues == 0);

    // 기대 타입이 다르면 실패 통지다(객체 없음 — 넣기 InvalidArgument).
    shareLog = ShareLog{};
    REQUIRE(loader.Request(probe, 0, FixedId(MeshA), GeneratedType<Package>::Id(), &OnShareReady));
    REQUIRE(rig.Settle());
    CHECK(shareLog.notices == 1 && shareLog.failedAdd == ErrorCode::InvalidArgument);

    shareLog = ShareLog{};
    shareLog.releaseOwn = true;
    REQUIRE(loader.Request(probe, 0, FixedId(MeshA), TypeId{}, &OnShareReady));
    REQUIRE(rig.Settle());
    CHECK(shareLog.notices == 1 && shareLog.releasedAdd == ErrorCode::NotFound);
    CHECK(loader.Stats().sharedValues == 0 && loader.Stats().held == 0);

    shareLog = ShareLog{};
    REQUIRE(loader.Request(probe, 0, FixedId(MeshB), TypeId{}, &OnShareReady));
    REQUIRE(rig.Settle());
    CHECK(shareLog.added == 1 && loader.Stats().sharedValues == 1);
    loader.ReleaseAll(probe);
    CHECK(loader.Stats().sharedValues == 0 && loader.Stats().held == 0);
}

// MeshA를 slots·half로 다시 저장한 판이다.
bool CookMeshA(LoadRig& version, usize slots, double half) noexcept {
    return version.ready && version.AddMesh(MeshA, slots, half);
}

// 쿠킹한 메시의 소켓이 로더를 지나 들어오고, 소켓이 없는 메시로 바꾸면 없어진다.
TEST(MeshLoad_SocketsArriveWithMesh) {
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshA, actor, mesh));
    REQUIRE(rig.world->With<StaticMeshComponent>(
        mesh, [](StaticMeshComponent& component) noexcept { CHECK(!component.HasAnySockets()); }));
    REQUIRE(rig.Settle());
    REQUIRE(rig.world->With<StaticMeshComponent>(mesh, [&](StaticMeshComponent& component) {
        CHECK(component.HasSocket("top"));
        auto place = component.GetSocketTransform("Top", TransformSpace::Component);
        REQUIRE(place);
        CHECK(place.Value().translation == Vec3d(0.0, 0.0, HalfA));
    }));

    ObjectHandle bareActor;
    ObjectHandle bare;
    REQUIRE(rig.Spawn(MeshB, bareActor, bare) && rig.Settle());
    REQUIRE(rig.world->With<StaticMeshComponent>(bare, [](StaticMeshComponent& component) noexcept {
        CHECK(component.HasLoadedMeshInfo() && !component.HasAnySockets());
    }));
}

#if !ROCKS_BUILD_RELEASE
// 새 판의 파일은 읽었지만 사본을 만들지 못하면(convex 손상 — Release는 convex를 읽지 않는다) 옛
// 사본과 옛 판의 lease를 함께 둔다. 고쳐 저장하면 새 사본이 된다.
TEST(MeshRefresh_UnreadableVersionKeepsCopy) {
    LoadRig broken;
    broken.corruptConvex = true;
    REQUIRE(CookMeshA(broken, SlotsB, HalfB));
    LoadRig repaired;
    REQUIRE(CookMeshA(repaired, SlotsC, HalfC));
    LoadRig rig;
    REQUIRE(rig.StartAssets(true) && rig.StartWorld());
    ObjectHandle actors[2];
    ObjectHandle meshes[2];
    REQUIRE(rig.Spawn(MeshA, actors[0], meshes[0]) && rig.Spawn(MeshA, actors[1], meshes[1]));
    REQUIRE(rig.Settle());
    ComponentAssetLoader& loader = *rig.Loader();
    const uint32 slot = StaticMeshComponent::StaticMeshAssetSlot;
    REQUIRE(loader.FindLease(meshes[0], slot) != nullptr);
    const ObjectHandle object = loader.FindLease(meshes[0], slot)->Object();
    const ComponentAssetLoaderStats before = loader.Stats();

    REQUIRE(rig.Save(broken, {MeshA}));
    loader.RequestChangedAssets();
    CHECK(loader.Stats().refreshing == 2);
    REQUIRE(rig.Settle());
    for (const ObjectHandle mesh : meshes) {
        CHECK(rig.View(mesh).loaded && rig.View(mesh).slots == SlotsA);
        REQUIRE(loader.FindLease(mesh, slot) != nullptr);
        CHECK(loader.FindLease(mesh, slot)->Object() == object);
    }

    const ComponentAssetLoaderStats after = loader.Stats();
    CHECK(after.refreshing == 0 && after.held == before.held && after.pending == 0);
    CHECK(after.sharedValues == before.sharedValues && after.failed == before.failed);
    // 다시 저장하기 전에는 다시 시도하지 않는다.
    loader.RequestChangedAssets();
    CHECK(loader.Stats().refreshing == 0);

    REQUIRE(rig.Save(repaired, {MeshA}));
    loader.RequestChangedAssets();
    CHECK(loader.Stats().refreshing == 2);
    REQUIRE(rig.Settle());
    for (const ObjectHandle mesh : meshes) {
        CHECK(rig.View(mesh).slots == SlotsC && rig.View(mesh).extent.x == HalfC);
    }

    CHECK(loader.Stats().held == before.held);
    CHECK(loader.Stats().sharedValues == before.sharedValues);
}
#endif

// 새 판의 로드 파일을 실패로 만든다(cooked = 그 판을 쿠킹한 rig).
bool FailFile(LoadRig& rig, const LoadRig& cooked) noexcept {
    TestPackageIo::File* file = rig.io.FindFile(cooked.paths[0].View());
    if (file == nullptr) {
        return false;
    }

    file->completeError = ErrorCode::IoError;
    return true;
}

// Docs/Design/RocksStrata 49.5절: 저장하면 옛 사본을 둔 채 새 판을 기다리고(IsPending 아님 — 시작을
// 막지 않는다), 준비되면 같은 통지 함수가 새 사본을 넣는다. 공유 값은 새 객체로 옮기고 옛 패키지는
// 내려간다. 다른 메시를 쓰는 컴포넌트는 그대로다.
TEST(MeshRefresh_AppliesNewCopy) {
    LoadRig version;
    REQUIRE(CookMeshA(version, SlotsB, HalfB));
    LoadRig rig;
    REQUIRE(rig.StartAssets(true) && rig.StartWorld());
    ObjectHandle actors[3];
    ObjectHandle meshes[3];
    REQUIRE(rig.Spawn(MeshA, actors[0], meshes[0]) && rig.Spawn(MeshA, actors[1], meshes[1]) &&
            rig.Spawn(MeshC, actors[2], meshes[2]));
    REQUIRE(rig.Settle());
    ComponentAssetLoader& loader = *rig.Loader();
    const usize units = rig.ResidentUnits();
    const uint32 sharedValues = loader.Stats().sharedValues;
    CHECK(rig.View(meshes[0]).slots == SlotsA && loader.Stats().held == 3);
    // 바뀐 것이 없으면 아무것도 요청하지 않는다.
    loader.RequestChangedAssets();
    CHECK(loader.Stats().refreshing == 0);

    REQUIRE(rig.Save(version, {MeshA}));
    CHECK(loader.Stats().refreshing == 0);
    loader.RequestChangedAssets();
    CHECK(loader.Stats().refreshing == 2 && loader.Stats().pending == 0);
    CHECK(loader.Stats().held == 3);
    CHECK(!rig.View(meshes[0]).pending && rig.View(meshes[0]).slots == SlotsA);
    CHECK(loader.FindLease(meshes[0], StaticMeshComponent::StaticMeshAssetSlot) != nullptr);
    loader.RequestChangedAssets();
    CHECK(loader.Stats().refreshing == 2);

    REQUIRE(rig.Settle());
    for (usize index = 0; index < 2; ++index) {
        const MeshView view = rig.View(meshes[index]);
        CHECK(view.loaded && view.slots == SlotsB);
        CHECK(view.extent.x == HalfB && view.boundsExtent.z == HalfB);
    }

    CHECK(rig.View(meshes[2]).slots == SlotsC && rig.View(meshes[2]).extent.x == HalfC);
    CHECK(loader.Stats().refreshing == 0 && loader.Stats().held == 3);
    CHECK(loader.Stats().sharedValues == sharedValues && loader.Stats().failed == 0);
    CHECK(loader.FindLease(meshes[1], StaticMeshComponent::StaticMeshAssetSlot) != nullptr);
    REQUIRE(rig.Settle());
    CHECK(rig.ResidentUnits() == units);
    loader.RequestChangedAssets();
    CHECK(loader.Stats().refreshing == 0);
}

// 새 판의 충돌로 body를 다시 만든다.
TEST(MeshRefresh_ReplacesBody) {
    LoadRig version;
    REQUIRE(CookMeshA(version, SlotsA, HalfB));
    LoadRig rig;
    REQUIRE(rig.StartAssets(true) && rig.StartWorld(true, true, true));
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshA, actor, mesh));
    REQUIRE(rig.Settle());
    HitResult hit;
    REQUIRE(rig.TraceDown(hit));
    CHECK(fabs(hit.location.z - HalfA) <= HitTolerance);
    REQUIRE(rig.Save(version, {MeshA}));
    rig.Loader()->RequestChangedAssets();
    REQUIRE(rig.TraceDown(hit));
    CHECK(fabs(hit.location.z - HalfA) <= HitTolerance);
    REQUIRE(rig.Settle());
    REQUIRE(rig.TraceDown(hit));
    CHECK(fabs(hit.location.z - HalfB) <= HitTolerance);
}

// 새 판의 로드가 실패하면 옛 사본과 lease를 두고, 고쳐 저장하면 새 사본이 된다. 첫 로드가 실패한
// 컴포넌트도 고쳐 저장하면 사본을 받는다.
TEST(MeshRefresh_FailureKeepsCopyAndRetries) {
    LoadRig broken;
    REQUIRE(CookMeshA(broken, SlotsB, HalfB));
    LoadRig repaired;
    REQUIRE(CookMeshA(repaired, SlotsC, HalfC));
    LoadRig rig;
    REQUIRE(rig.StartAssets(true) && rig.StartWorld());
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshA, actor, mesh));
    REQUIRE(rig.Settle());
    ComponentAssetLoader& loader = *rig.Loader();
    REQUIRE(rig.Save(broken, {MeshA}));
    REQUIRE(FailFile(rig, broken));
    loader.RequestChangedAssets();
    REQUIRE(rig.Settle());
    CHECK(loader.Stats().refreshing == 0 && loader.Stats().failed == 0);
    CHECK(loader.Stats().held == 1);
    CHECK(rig.View(mesh).loaded && rig.View(mesh).slots == SlotsA);
    CHECK(loader.FindLease(mesh, StaticMeshComponent::StaticMeshAssetSlot) != nullptr);
    loader.RequestChangedAssets();
    CHECK(loader.Stats().refreshing == 0);
    REQUIRE(rig.Save(repaired, {MeshA}));
    loader.RequestChangedAssets();
    CHECK(loader.Stats().refreshing == 1);
    REQUIRE(rig.Settle());
    CHECK(rig.View(mesh).slots == SlotsC && rig.View(mesh).extent.x == HalfC);

    LoadRig fresh;
    REQUIRE(fresh.StartAssets(true) && fresh.StartWorld());
    TestPackageIo::File* file = fresh.io.FindFile(fresh.paths[0].View());
    REQUIRE(file != nullptr);
    file->completeError = ErrorCode::IoError;
    REQUIRE(fresh.Spawn(MeshA, actor, mesh));
    REQUIRE(fresh.Settle());
    CHECK(!fresh.View(mesh).loaded && fresh.Loader()->Stats().failed == 1);
    REQUIRE(fresh.Save(repaired, {MeshA}));
    fresh.Loader()->RequestChangedAssets();
    CHECK(fresh.Loader()->Stats().refreshing == 1);
    REQUIRE(fresh.Settle());
    CHECK(fresh.View(mesh).loaded && fresh.View(mesh).slots == SlotsC);
    CHECK(fresh.Loader()->Stats().held == 1);
}

// 새 판의 준비가 실패하면 원인은 이미 남아 있으므로 로더는 Error를 되풀이하지 않는다. 읽기가
// 실패하면 로더가 알린다. 옛 사본은 둘 다 남는다(AssetSystem 22.11절).
TEST(MeshRefresh_DoesNotRepeatReportedFailures) {
    for (const bool isPrepareFailure : {false, true}) {
        texture_cache_test::LogErrorCapture logs("EngineAssets.ComponentAssetLoader");
        REQUIRE(logs.started);
        LoadRig version;
        REQUIRE(CookMeshA(version, SlotsB, HalfB));
        LoadRig rig;
        REQUIRE(rig.StartAssets(true) && rig.StartWorld());
        ObjectHandle actor;
        ObjectHandle mesh;
        REQUIRE(rig.Spawn(MeshA, actor, mesh));
        REQUIRE(rig.Settle());
        REQUIRE(rig.Save(version, {MeshA}));
        if (isPrepareFailure) {
            rig.preparer.broken = FixedId(MeshA);
        } else {
            REQUIRE(FailFile(rig, version));
        }

        rig.Loader()->RequestChangedAssets();
        REQUIRE(rig.Settle());
        CHECK(rig.Loader()->Stats().refreshing == 0 && rig.Loader()->Stats().held == 1);
        CHECK(rig.View(mesh).loaded && rig.View(mesh).slots == SlotsA);
        CHECK(logs.Errors() == (isPrepareFailure ? 0u : 1u) && logs.Warnings() == 0);
    }
}

// 기다리는 동안의 경계: 또 저장하면 마지막 판만 통지하고, 첫 통지 전에 저장해도 끝에는 새 사본이며,
// 놓기·메시 바꾸기·World 종료는 늦은 새 판을 버린다.
TEST(MeshRefresh_WhileWaiting) {
    LoadRig second;
    REQUIRE(CookMeshA(second, SlotsB, HalfB));
    LoadRig third;
    REQUIRE(CookMeshA(third, SlotsC, HalfC));
    LoadRig rig;
    REQUIRE(rig.StartAssets(true) && rig.StartWorld());
    ComponentAssetLoader& loader = *rig.Loader();
    ObjectHandle actor;
    ObjectHandle mesh;
    // 첫 통지 전에 저장한다.
    REQUIRE(rig.Spawn(MeshA, actor, mesh));
    REQUIRE(rig.Save(second, {MeshA}));
    loader.RequestChangedAssets();
    CHECK(loader.Stats().pending == 1 && loader.Stats().refreshing == 0);
    for (uint32 frame = 0; frame < 3; ++frame) {
        REQUIRE(rig.Settle());
        loader.RequestChangedAssets();
    }

    REQUIRE(rig.Settle());
    CHECK(rig.View(mesh).slots == SlotsB && loader.Stats().refreshing == 0);

    // 새 판을 기다리는 동안 또 저장한다.
    REQUIRE(rig.Save(third, {MeshA}));
    loader.RequestChangedAssets();
    REQUIRE(rig.Save(second, {MeshA}));
    loader.RequestChangedAssets();
    for (uint32 frame = 0; frame < 3; ++frame) {
        REQUIRE(rig.Settle());
        loader.RequestChangedAssets();
    }

    REQUIRE(rig.Settle());
    CHECK(rig.View(mesh).slots == SlotsB && loader.Stats().refreshing == 0);
    CHECK(loader.Stats().held == 1);

    // 기다리는 동안 다른 메시로 바꾼다.
    REQUIRE(rig.Save(third, {MeshA}));
    loader.RequestChangedAssets();
    CHECK(loader.Stats().refreshing == 1);
    REQUIRE(rig.SetMesh(mesh, MeshB));
    CHECK(loader.Stats().refreshing == 0 && loader.Stats().pending == 1);
    REQUIRE(rig.Settle());
    CHECK(rig.View(mesh).extent.x == HalfB && loader.Stats().held == 1);

    // 기다리는 동안 World가 끝난다.
    REQUIRE(rig.SetMesh(mesh, MeshA));
    REQUIRE(rig.Settle());
    REQUIRE(rig.Save(second, {MeshA}));
    loader.RequestChangedAssets();
    CHECK(loader.Stats().refreshing == 1);
    rig.CloseWorld();
    for (uint32 round = 0; round < 3; ++round) {
        REQUIRE(rig.Settle());
    }

    CHECK(rig.ResidentUnits() == 0);
}

// EngineRuntime 33.3절 7: 상주한 에셋은 기다리지 않고 얻는다. 통지 함수를 부르지 않고, 상주하지
// 않았으면 항목을 만들지 않는다.
TEST(MeshShare_AcquireResident) {
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    shareLog = ShareLog{};
    ObjectHandle actor;
    ObjectHandle probe;
    REQUIRE(rig.Spawn<SlotProbe>(0, actor, probe));
    ComponentAssetLoader& loader = *rig.Loader();
    ComponentAssetReady ready;
    auto missing = loader.AcquireResident(probe, 0, FixedId(MeshA), &OnShareReady, ready);
    REQUIRE(missing);
    CHECK(!missing.Value() && loader.Stats().held == 0 && loader.Stats().pending == 0);

    REQUIRE(loader.Request(probe, 0, FixedId(MeshA), TypeId{}, &OnShareReady));
    REQUIRE(rig.Settle());
    REQUIRE(shareLog.notices == 1 && shareLog.added == 1);
    auto resident = loader.AcquireResident(probe, 1, FixedId(MeshA), &OnShareReady, ready);
    REQUIRE(resident);
    REQUIRE(resident.Value());
    CHECK(shareLog.notices == 1 && loader.Stats().held == 2);
    CHECK(ready.component == probe && ready.slot == 1 && ready.asset == FixedId(MeshA));
    CHECK(ready.error == ErrorCode::None && ready.loader == &loader && ready.allocator != nullptr);
    CHECK(ready.lease != nullptr && ready.lease == loader.FindLease(probe, 1));
    CHECK(ready.lease->IsValid() && ready.object == ready.lease->Object());

    // 앞 항목을 놓아도 이 항목이 공유 값을 붙잡는다.
    loader.Release(probe, 0);
    CHECK(loader.Stats().sharedValues == 1);

    // 같은 slot에 다시 얻으면 옛 항목을 놓는다. 그 항목이 마지막이었어도 상주는 다음 Pump까지
    // 남으므로 바로 다시 얻는다.
    auto again = loader.AcquireResident(probe, 1, FixedId(MeshA), &OnShareReady, ready);
    REQUIRE(again);
    CHECK(again.Value() && loader.Stats().held == 1);

    CHECK(loader.AcquireResident(probe, 1, AssetId{}, &OnShareReady, ready).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(loader.AcquireResident(probe, 1, FixedId(MeshA), nullptr, ready).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(loader.Stats().held == 1);
    loader.ReleaseAll(probe);
    CHECK(loader.Stats().held == 0 && loader.Stats().sharedValues == 0);
    REQUIRE(rig.Settle());
    CHECK(shareLog.notices == 1);
}

// EngineRuntime 33.3절 7: 편집기에서 처음 쓰는 에셋은 로더 테이블에 없다. 오류가 아니라 거짓이라
// 이어서 요청하면 로드된다. 어디에도 없는 에셋은 요청이 NotFound로 알린다.
TEST(MeshShare_AcquireResidentOfNewAsset) {
    constexpr uint64 MeshNew = 64;
    constexpr uint64 MeshNowhere = 65;
    LoadRig added;
    REQUIRE((added.ready && added.AddMesh(MeshNew, SlotsB, HalfB)));
    LoadRig rig;
    REQUIRE(rig.StartAssets(true) && rig.StartWorld());
    shareLog = ShareLog{};
    ObjectHandle actor;
    ObjectHandle probe;
    REQUIRE(rig.Spawn<SlotProbe>(0, actor, probe));
    REQUIRE(rig.AddFiles(added));
    CHECK(rig.manager->AcquireResidentLease(FixedId(MeshNew)).Error() == ErrorCode::NotFound);

    ComponentAssetLoader& loader = *rig.Loader();
    ComponentAssetReady ready;
    const auto first = loader.AcquireResident(probe, 0, FixedId(MeshNew), &OnShareReady, ready);
    REQUIRE(first);
    CHECK(!first.Value() && loader.Stats().held == 0 && loader.Stats().pending == 0);
    REQUIRE(loader.Request(probe, 0, FixedId(MeshNew), TypeId{}, &OnShareReady));
    REQUIRE(rig.Settle());
    REQUIRE(shareLog.notices == 1);
    const auto resident = loader.AcquireResident(probe, 1, FixedId(MeshNew), &OnShareReady, ready);
    REQUIRE(resident);
    CHECK(resident.Value() && loader.Stats().held == 2);

    const auto nowhere =
        loader.AcquireResident(probe, 2, FixedId(MeshNowhere), &OnShareReady, ready);
    REQUIRE(nowhere);
    CHECK(!nowhere.Value());
    CHECK(loader.Request(probe, 2, FixedId(MeshNowhere), TypeId{}, &OnShareReady).Error() ==
          ErrorCode::NotFound);
    loader.ReleaseAll(probe);
    CHECK(loader.Stats().held == 0 && loader.Stats().pending == 0);
    REQUIRE(rig.Settle());
}

// 컴포넌트가 쥔 원천이다(convex 점 — 첫 convex 원소, 삼각형).
struct MeshSources {
    const void* convex = nullptr;
    const void* triangles = nullptr;
};

MeshSources SourcesOf(LoadRig& rig, ObjectHandle component) noexcept {
    MeshSources sources;
    (void)rig.world->With<StaticMeshComponent>(
        component, [&](const StaticMeshComponent& target) noexcept {
            const StaticMeshLoadInfo& info = target.LoadedMeshInfo();
            for (const BodyShapeElement& element : info.collisionElements) {
                if (element.convex && sources.convex == nullptr) {
                    sources.convex = element.convex.Get();
                }
            }

            sources.triangles = info.triangles.Get();
        });
    return sources;
}

// 물리 장면 공유 형상 수다(장면이 없으면 NoPhysicsScene).
uint32 SceneSharedShapes(LoadRig& rig) noexcept {
    auto* physics = rig.world->GetSubsystem<PhysicsWorldSubsystem>();
    if (physics == nullptr || physics->Scene() == nullptr) {
        return NoPhysicsScene;
    }

    return physics->Scene()->Stats().sharedShapes;
}

// PhysicsModule 7.1.30절 PH6e2: 같은 메시 컴포넌트들(convex 메시 둘·삼각형 메시 둘)은 공유 사본
// 하나를 나눠 원천 포인터가 같고, 물리 장면 공유 형상이 메시마다 하나다. Warning은 컴포넌트별 미룸
// Warning뿐이다(공유 실패 Warning 없음 — Release 구성의 공유 증거). 하나씩 파괴해도 남고 모두
// 파괴하면 공유 값·공유 형상 0이며, 그 뒤 같은 메시를 다시 넣으면 새로 읽는다. Release 구성은
// convex·삼각형을 읽지 않아 공유 형상이 없다.
TEST(MeshShare_SameMeshSharesSources) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    constexpr usize Count = 4;
    const uint64 ids[Count] = {MeshD, MeshD, MeshTri, MeshTri};
    ObjectHandle actors[Count];
    ObjectHandle meshes[Count];
    for (usize index = 0; index < Count; ++index) {
        REQUIRE(rig.Spawn<RenderProbeMesh>(ids[index], actors[index], meshes[index]));
    }

    const uint32 before = logs.Warnings();
    REQUIRE(rig.Settle());
    // 컴포넌트별 미룸 Warning이다: convex 메시는 렌더 LOD 없음(Release는 convex 미룸도), 삼각형
    // 메시는 Release에서 삼각형 미룸 하나(7.1.29절).
    constexpr uint32 HullWarnings = NoRenderLodWarnings + (ROCKS_BUILD_RELEASE != 0 ? 1 : 0);
    constexpr uint32 TriangleWarnings = ROCKS_BUILD_RELEASE != 0 ? 1 : 0;
    CHECK(logs.Warnings() == before + 2 * (HullWarnings + TriangleWarnings));
    for (const ObjectHandle mesh : meshes) {
        CHECK(rig.View(mesh).loaded && rig.HasBody(mesh));
    }

    ComponentAssetLoader& loader = *rig.Loader();
    CHECK(loader.Stats().sharedValues == 2);
    const MeshSources hull0 = SourcesOf(rig, meshes[0]);
    const MeshSources hull1 = SourcesOf(rig, meshes[1]);
    const MeshSources tri0 = SourcesOf(rig, meshes[2]);
    const MeshSources tri1 = SourcesOf(rig, meshes[3]);
    constexpr uint32 ExpectedShapes = ROCKS_BUILD_RELEASE != 0 ? 0 : 2;
    if constexpr (ROCKS_BUILD_RELEASE != 0) {
        CHECK(hull0.convex == nullptr && tri0.triangles == nullptr);
    } else {
        CHECK(hull0.convex != nullptr && hull0.convex == hull1.convex);
        CHECK(tri0.triangles != nullptr && tri0.triangles == tri1.triangles);
    }

    CHECK(SceneSharedShapes(rig) == ExpectedShapes);
    REQUIRE(rig.world->DestroyActor(actors[0]));
    REQUIRE(rig.world->DestroyActor(actors[2]));
    REQUIRE(rig.world->Tick(FrameSeconds));
    CHECK(loader.Stats().sharedValues == 2 && SceneSharedShapes(rig) == ExpectedShapes);
    CHECK(SourcesOf(rig, meshes[1]).convex == hull1.convex);
    REQUIRE(rig.world->DestroyActor(actors[1]));
    REQUIRE(rig.world->DestroyActor(actors[3]));
    REQUIRE(rig.world->Tick(FrameSeconds));
    CHECK(loader.Stats().sharedValues == 0 && SceneSharedShapes(rig) == 0);

    ObjectHandle again;
    ObjectHandle againMesh;
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshTri, again, againMesh));
    REQUIRE(rig.Settle());
    CHECK(rig.View(againMesh).loaded && rig.HasBody(againMesh));
    CHECK(loader.Stats().sharedValues == 1 && SceneSharedShapes(rig) == ExpectedShapes / 2);
}

// PhysicsModule 7.1.30절 PH6e2: 읽기 실패(convex bulk 손상)는 공유하지 않는다 — 컴포넌트마다 다시
// 읽어 손상 Warning과 로드 실패 Warning이 둘씩이다. Release 구성은 convex를 읽지 않아 사본 하나를
// 나누고 미룬 형상 Warning과 삼각형 미룸 Warning(렌더 LOD 없음 — 7.1.29절 PH6d1b)이 컴포넌트마다
// 하나씩이다.
TEST(MeshShare_FailedReadIsNotShared) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actors[2];
    ObjectHandle meshes[2];
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshE, actors[0], meshes[0]));
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshE, actors[1], meshes[1]));
    const uint32 before = logs.Warnings();
    REQUIRE(rig.Settle());
    constexpr uint32 PerComponent = ROCKS_BUILD_RELEASE != 0 ? 1 + NoRenderLodWarnings : 2;
    constexpr uint32 ExpectedShared = ROCKS_BUILD_RELEASE != 0 ? 1 : 0;
    CHECK(logs.Warnings() == before + 2 * PerComponent);
    CHECK(rig.Loader()->Stats().sharedValues == ExpectedShared);
    CHECK(!rig.HasBody(meshes[0]) && !rig.HasBody(meshes[1]));
}

// PhysicsModule 7.1.30절 PH6e3b: 쿠킹 hull이 있는 convex 메시와 쿠킹 삼각형이 있는 stream 없는 LOD
// 메시는 모든 구성에서 body가 생기고 hit가 원천 형상 자리다. convex 원소는 쿠킹 형상을 갖고(개발
// 구성은 원천 점도), Release는 미룬 형상 Warning이 없다. 쿠킹 삼각형은 원천이 없어도 미룸이 없다.
TEST(MeshCooked_HullAndTrianglesInEveryBuild) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    {
        LoadRig rig;
        REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
        ObjectHandle actor;
        ObjectHandle mesh;
        REQUIRE(rig.Spawn<RenderProbeMesh>(MeshCookedHull, actor, mesh));
        const uint32 before = logs.Warnings();
        REQUIRE(rig.Settle());
        REQUIRE(rig.View(mesh).loaded && rig.HasBody(mesh));
        // 쿠킹됐고 렌더 LOD가 없는 빈 메시다. 삼각형이 원래 없으니 미룸 Warning도 없다
        // (MeshAnimationAssets 5.5.2절 5).
        CHECK(logs.Warnings() == before);
        BodyShapeElement first;
        REQUIRE(rig.Elements(mesh, first) == 1);
        CHECK(first.kind == BodyGeometryKind::Convex && first.cooked);
        CHECK(static_cast<bool>(first.convex) == (ROCKS_BUILD_RELEASE == 0));
        HitResult hit;
        REQUIRE(rig.TraceDown(hit));
        CHECK(fabs(hit.location.z - (HalfD + ConvexLiftD)) <= HitTolerance);
    }

    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshCookedTri, actor, mesh));
    const uint32 before = logs.Warnings();
    REQUIRE(rig.Settle());
    REQUIRE(rig.View(mesh).loaded && rig.HasBody(mesh));
    CHECK(logs.Warnings() == before);
    BodyShapeElement first;
    REQUIRE(rig.Elements(mesh, first) == 1);
    CHECK(first.kind == BodyGeometryKind::TriangleMesh && first.cooked && !first.triangles);
    HitResult hit;
    REQUIRE(rig.TraceAlongX(hit, true));
    CHECK(fabs(hit.location.x - TriangleX) <= HitTolerance);
    CHECK(hit.impactNormal.x < 0.0);
}

// PhysicsModule 14.6절: 물리 재질 마스크를 쓰는 메시의 삼각형 원소는 모서리 UV를 가진다. 쿠킹한
// 값이 있으면 그것이고 없으면 렌더 LOD에서 읽는다(차례는 v0·v1을 바꾼 삼각형과 같다). 쓰지 않는
// 메시에는 없다. 두 컴포넌트가 하나를 나눈다.
TEST(MeshMaskUv_LoadsCornerUvs) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actors[4];
    ObjectHandle meshes[4];
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshTriUv, actors[0], meshes[0]));
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshCookedTriUv, actors[1], meshes[1]));
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshCookedTriUv, actors[2], meshes[2]));
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshCookedTri, actors[3], meshes[3]));
    REQUIRE(rig.Settle());
    if constexpr (ROCKS_BUILD_RELEASE == 0) {
        BodyShapeElement source;
        REQUIRE(rig.Elements(meshes[0], source) == 1);
        REQUIRE(source.triangles && source.triangleUvs);
        const TriangleUvData& uvs = *source.triangleUvs;
        REQUIRE(uvs.triangleCount == 1 && uvs.channelCount == 1 && uvs.uvs.Size() == PlaneVertices);
        for (uint32 corner = 0; corner < PlaneVertices; ++corner) {
            CHECK(uvs.At(0, 0, corner) == PlaneUv(source.triangles->indices[corner]));
        }

        CHECK(uvs.At(0, 0, 0) == PlaneUv(1) && uvs.At(0, 0, 1) == PlaneUv(0));
    }

    BodyShapeElement cooked;
    BodyShapeElement shared;
    REQUIRE(rig.Elements(meshes[1], cooked) == 1 && rig.Elements(meshes[2], shared) == 1);
    REQUIRE(cooked.cooked && cooked.triangleUvs);
    CHECK(cooked.triangleUvs.Get() == shared.triangleUvs.Get());
    const TriangleUvData& uvs = *cooked.triangleUvs;
    REQUIRE(uvs.triangleCount == 1 && uvs.channelCount == CookedUvChannels);
    REQUIRE(uvs.uvs.Size() == CookedUvChannels * PlaneVertices);
    for (uint32 channel = 0; channel < CookedUvChannels; ++channel) {
        for (uint32 corner = 0; corner < PlaneVertices; ++corner) {
            CHECK(uvs.At(channel, 0, corner) == CookedUv(channel, corner));
        }
    }

    BodyShapeElement plain;
    REQUIRE(rig.Elements(meshes[3], plain) == 1);
    CHECK(plain.cooked && !plain.triangleUvs);
}

// PhysicsModule 14.6절: 길이가 틀린 UV와 삼각형 수가 다른 UV는 손상이라 메시를 쓰지 않고 Warning을
// 남긴다. 삼각형 수는 소스 삼각형이 있는 개발 구성만 견준다.
TEST(MeshMaskUv_RejectsCorruptUvs) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actors[2];
    ObjectHandle meshes[2];
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshCookedTriUvShort, actors[0], meshes[0]));
    const uint32 before = logs.Warnings();
    REQUIRE(rig.Settle());
    CHECK(!rig.View(meshes[0]).loaded && !rig.HasBody(meshes[0]));
    const uint32 afterShort = logs.Warnings();
    CHECK(afterShort > before);
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshCookedTriUvCount, actors[1], meshes[1]));
    REQUIRE(rig.Settle());
    CHECK(rig.View(meshes[1]).loaded == (ROCKS_BUILD_RELEASE != 0));
    CHECK((logs.Warnings() > afterShort) == (ROCKS_BUILD_RELEASE == 0));
}

// 쿠킹 삼각형을 다른 메시에서 만들었으면 렌더 LOD의 삼각형을 읽지 않고 수도 견주지 않는다. 이
// 메시에서 만든 것은 읽는다.
TEST(MeshMaskUv_OtherMeshTrianglesHaveNoSource) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actors[2];
    ObjectHandle meshes[2];
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshCookedTriUvLod, actors[0], meshes[0]));
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshCookedTriUvOther, actors[1], meshes[1]));
    const uint32 before = logs.Warnings();
    REQUIRE(rig.Settle());
    CHECK(logs.Warnings() == before);
    REQUIRE(rig.HasBody(meshes[0]) && rig.HasBody(meshes[1]));
    BodyShapeElement own;
    REQUIRE(rig.Elements(meshes[0], own) == 1);
    CHECK(own.cooked && static_cast<bool>(own.triangles) == (ROCKS_BUILD_RELEASE == 0));
    REQUIRE(own.triangleUvs);
    CHECK(own.triangleUvs->triangleCount == 1);
    BodyShapeElement other;
    REQUIRE(rig.Elements(meshes[1], other) == 1);
    CHECK(other.cooked && !other.triangles);
    REQUIRE(other.triangleUvs);
    CHECK(other.triangleUvs->triangleCount == 2);
}

// PhysicsModule 7.1.30절 PH6e3b: 형식이 다른 쿠킹 hull은 개발 구성에서 원천 점으로 대체되고(불일치
// Warning) Release에서 거부된다(body 없음). 쿠킹 convex 수가 convex 원소 수와 다르면 로드 실패다.
TEST(MeshCooked_StaleFormatAndCountMismatch) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actors[2];
    ObjectHandle meshes[2];
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshCookedStale, actors[0], meshes[0]));
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshCookedCount, actors[1], meshes[1]));
    const uint32 physicsBefore = logs.PhysicsWarnings();
    REQUIRE(rig.Settle());
    CHECK(rig.View(meshes[0]).loaded);
    CHECK(rig.HasBody(meshes[0]) == (ROCKS_BUILD_RELEASE == 0));
    // 불일치 Warning 하나(개발 구성은 대체), Release는 거부 Warning도 하나.
    CHECK(logs.PhysicsWarnings() == physicsBefore + (ROCKS_BUILD_RELEASE == 0 ? 1u : 2u));
    CHECK(!rig.View(meshes[1]).loaded && !rig.HasBody(meshes[1]));
}

// PhysicsModule 7.1.30절 PH6e3b: 형식이 다른 쿠킹 삼각형은 개발 구성에서 원천 삼각형(렌더 LOD)으로
// 대체되고 Release에서 거부된다. SimpleAsComplex에 단순 형상이 있으면 쿠킹 삼각형이 있어도 메시
// 원소가 없다(상자 하나 — UE GetCookInfo·bMakeComplexGeometry).
TEST(MeshCooked_StaleTrianglesAndSimpleAsComplex) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actors[2];
    ObjectHandle meshes[2];
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshCookedTriStale, actors[0], meshes[0]));
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshCookedSac, actors[1], meshes[1]));
    const uint32 physicsBefore = logs.PhysicsWarnings();
    REQUIRE(rig.Settle());
    CHECK(rig.View(meshes[0]).loaded);
    CHECK(rig.HasBody(meshes[0]) == (ROCKS_BUILD_RELEASE == 0));
    CHECK(logs.PhysicsWarnings() == physicsBefore + (ROCKS_BUILD_RELEASE == 0 ? 1u : 2u));
    BodyShapeElement first;
    REQUIRE(rig.Elements(meshes[0], first) == 1);
    CHECK(first.kind == BodyGeometryKind::TriangleMesh && first.cooked);
    CHECK(static_cast<bool>(first.triangles) == (ROCKS_BUILD_RELEASE == 0));
    REQUIRE(rig.Elements(meshes[1], first) == 1);
    CHECK(first.kind == BodyGeometryKind::Box && rig.HasBody(meshes[1]));
}

// PhysicsModule 7.1.30절 PH6e3b: 같은 쿠킹 hull 메시 컴포넌트 둘은 쿠킹 형상 하나를 나눠 물리 장면
// 공유 항목이 하나다(쿠킹 형상 주소 키).
TEST(MeshCooked_SharedAcrossComponents) {
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actors[2];
    ObjectHandle meshes[2];
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshCookedHull, actors[0], meshes[0]));
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshCookedHull, actors[1], meshes[1]));
    REQUIRE(rig.Settle());
    CHECK(rig.HasBody(meshes[0]) && rig.HasBody(meshes[1]));
    BodyShapeElement first;
    BodyShapeElement second;
    REQUIRE(rig.Elements(meshes[0], first) == 1 && rig.Elements(meshes[1], second) == 1);
    CHECK(first.cooked && first.cooked.Get() == second.cooked.Get());
    CHECK(SceneSharedShapes(rig) == 1);
    // 쿠킹 삼각형도 같다(공유 항목 하나 더).
    ObjectHandle triActors[2];
    ObjectHandle triMeshes[2];
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshCookedTri, triActors[0], triMeshes[0]));
    REQUIRE(rig.Spawn<RenderProbeMesh>(MeshCookedTri, triActors[1], triMeshes[1]));
    REQUIRE(rig.Settle());
    REQUIRE(rig.Elements(triMeshes[0], first) == 1 && rig.Elements(triMeshes[1], second) == 1);
    CHECK(first.cooked && first.cooked.Get() == second.cooked.Get());
    CHECK(SceneSharedShapes(rig) == 2);
}

// 얼음 재질 값(MaterialIce — 원천은 그 패키지)이다.
bool IsIce(const BodyMaterial& material) noexcept {
    return material.friction == static_cast<double>(IceFriction) &&
           material.frictionCombineMode == CombineMode::Min &&
           material.density == static_cast<double>(IceDensity) &&
           material.raiseMassToPower == 1.0 && material.source == FixedId(MaterialIce);
}

// PhysicsModule 7.1.31절 PH7a2 에셋: 기본값은 UE UPhysicalMaterial 생성자 값이다. 범위 밖 값(음수
// 마찰·반발 1 초과·거듭제곱 0.1 미만·비유한 밀도·음수 잠듦 문턱·표면 62 초과)은 Validate가
// InvalidArgument다. 원천 id가 없는 객체(로드하지 않은 source Registry — assetId는 로드가 넣는다)는
// 값이 맞아도 body 재질로 바꾸지 않고 out을 바꾸지 않는다(원천 id가 붙은 변환은 loader 시험이
// 본다).
TEST(MeshMaterial_PhysicalMaterialDefaultsAndValidation) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.StartAssets());
    ObjectRegistry& registry = *rig.source;
    BodyMaterial untouched;
    CHECK(ReadPhysicalBodyMaterial(registry, registry.OwnerAccess(), rig.iceMaterial, untouched)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(ReadPhysicalBodyMaterial(registry, registry.OwnerAccess(), rig.badMaterial, untouched)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(untouched == BodyMaterial{});

    REQUIRE(WithBorrow<PhysicalMaterial>(registry, rig.badMaterial, [&](PhysicalMaterial& value) {
        value.restitution = static_cast<float>(DefaultPhysicalMaterialRestitution);
        // UE 기본값(PhysicalMaterial.cpp:42–60)이다.
        CHECK(value.friction == 0.7f && value.staticFriction == 0.0f && value.restitution == 0.3f &&
              value.density == 1.0f && value.raiseMassToPower == 0.75f);
        CHECK(value.frictionCombineMode == CombineMode::Average &&
              value.restitutionCombineMode == CombineMode::Average);
        CHECK(value.sleepLinearVelocityThreshold == 1.0f &&
              value.sleepAngularVelocityThreshold == 0.05f && value.sleepCounterThreshold == 4);
        CHECK(value.surfaceType == DefaultPhysicalSurface);
        CHECK(value.Validate());
        BodyMaterial made;
        CHECK(value.MakeBodyMaterial(made).Error() == ErrorCode::InvalidArgument);
        CHECK(made == BodyMaterial{});

        const auto rejects = [&](auto&& edit) noexcept {
            edit(value);
            const bool rejected = value.Validate().Error() == ErrorCode::InvalidArgument;
            value.friction = static_cast<float>(DefaultPhysicalMaterialFriction);
            value.restitution = static_cast<float>(DefaultPhysicalMaterialRestitution);
            value.raiseMassToPower = static_cast<float>(DefaultPhysicalMaterialRaiseMassToPower);
            value.density = static_cast<float>(DefaultPhysicalMaterialDensity);
            value.sleepCounterThreshold = DefaultSleepCounterThreshold;
            value.surfaceType = DefaultPhysicalSurface;
            return rejected;
        };
        CHECK(rejects([](PhysicalMaterial& edited) noexcept { edited.friction = -0.1f; }));
        CHECK(rejects([](PhysicalMaterial& edited) noexcept { edited.restitution = 1.5f; }));
        CHECK(rejects([](PhysicalMaterial& edited) noexcept { edited.raiseMassToPower = 0.05f; }));
        CHECK(rejects([](PhysicalMaterial& edited) noexcept {
            edited.density = platform::PlatformMath::Infinity<float>();
        }));
        CHECK(
            rejects([](PhysicalMaterial& edited) noexcept { edited.sleepCounterThreshold = -1; }));
        CHECK(rejects([](PhysicalMaterial& edited) noexcept {
            edited.surfaceType = MaxPhysicalSurface + 1;
        }));
        value.restitution = BadRestitution;
        return true;
    }));
}

// PhysicsModule 7.1.31절 PH7a2 메시 물리 재질: 메시가 hard 참조한 재질이 메시와 함께 로드되어 로드
// 사본과 실효 재질이 된다(원천은 재질 패키지 id). 쓸 수 없는 재질(범위 밖 값)은 메시 로드를
// 막지 않고 기본 재질로 두며 Warning이다. 메시를 바꾸면 실효 재질도 바뀐다.
TEST(MeshMaterial_MeshPhysicalMaterialLoadsWithMesh) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshIce, actor, mesh));
    CHECK(rig.Material(mesh).material == BodyMaterial{});
    REQUIRE(rig.Settle());
    CHECK(rig.View(mesh).loaded && rig.HasBody(mesh));
    CHECK(IsIce(rig.Material(mesh).material) && !rig.Material(mesh).overridden);

    const uint32 before = logs.Warnings();
    REQUIRE(rig.SetMesh(mesh, MeshBadMaterial));
    CHECK(rig.Material(mesh).material == BodyMaterial{});
    REQUIRE(rig.Settle());
    CHECK(rig.View(mesh).loaded && rig.HasBody(mesh));
    CHECK(rig.Material(mesh).material == BodyMaterial{});
    CHECK(logs.Warnings() == before + 1 + NoRenderLodWarnings);

    REQUIRE(rig.SetMesh(mesh, MeshIce));
    REQUIRE(rig.Settle());
    CHECK(IsIce(rig.Material(mesh).material));
    REQUIRE(rig.SetMesh(mesh, 0));
    CHECK(rig.Material(mesh).material == BodyMaterial{});
}

// PhysicsModule 7.1.31절 PH7a2 override 해석: 등록이 해석 접점(loader slot
// BodyMaterialAssetSlot)으로 재질을 요청하고 대기 동안 Actor 시작을 미룬다. 로드되면 override 값이
// 메시 재질보다 앞선다. 범위 밖 재질·다른 클래스(메시 에셋)는 Warning 뒤 다음 우선순위(메시
// 재질 → 기본 재질)다. override를 지우면 메시 재질로 돌아간다.
TEST(MeshMaterial_OverrideResolvesThroughLoader) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actor;
    ObjectHandle box;
    REQUIRE(rig.Spawn(MeshA, actor, box, MaterialIce));
    CHECK(rig.world->GetBodyMaterialResolver() ==
          rig.world->GetSubsystem<BodyMaterialResolverSubsystem>());
    CHECK(rig.Material(box).pending && !rig.Playing(actor));
    REQUIRE(rig.Settle());
    REQUIRE(rig.world->Tick(FrameSeconds));
    const LoadRig::MaterialView loaded = rig.Material(box);
    CHECK(!loaded.pending && loaded.overridden && IsIce(loaded.material));
    CHECK(rig.Playing(actor));
    CHECK(rig.Loader()->FindLease(box, BodyMaterialResolverSubsystem::BodyMaterialAssetSlot) !=
          nullptr);

    // 범위 밖 재질: 메시 A는 재질이 없어 기본 재질이다.
    uint32 before = logs.MaterialWarnings();
    REQUIRE(rig.SetOverride(box, MaterialBad));
    REQUIRE(rig.Settle());
    CHECK(!rig.Material(box).overridden && rig.Material(box).material == BodyMaterial{});
    CHECK(logs.MaterialWarnings() == before + 1);

    // override 실패면 메시 재질이다(우선순위 override → 메시 → 기본).
    REQUIRE(rig.SetMesh(box, MeshIce));
    REQUIRE(rig.Settle());
    CHECK(!rig.Material(box).overridden && IsIce(rig.Material(box).material));

    // 다른 클래스(메시 에셋)는 TypeMismatch 실패 통지다.
    before = logs.MaterialWarnings();
    REQUIRE(rig.SetOverride(box, MeshA));
    REQUIRE(rig.Settle());
    CHECK(!rig.Material(box).overridden && IsIce(rig.Material(box).material));
    CHECK(logs.MaterialWarnings() == before + 1);

    // 매니페스트에 없는 재질은 요청이 실패해 기다리지 않는다(Warning — 실효 재질은 메시 재질).
    before = logs.MaterialWarnings();
    REQUIRE(rig.SetOverride(box, MissingMesh));
    CHECK(!rig.Material(box).pending && IsIce(rig.Material(box).material));
    CHECK(logs.MaterialWarnings() == before + 1);

    // override가 메시 재질보다 앞서고, 지우면 메시 재질로 돌아간다.
    REQUIRE(rig.SetOverride(box, MaterialIce));
    REQUIRE(rig.SetMesh(box, MeshBadMaterial));
    REQUIRE(rig.Settle());
    CHECK(rig.Material(box).overridden && IsIce(rig.Material(box).material));
    REQUIRE(rig.SetOverride(box, 0));
    CHECK(!rig.Material(box).overridden && rig.Material(box).material == BodyMaterial{});
    CHECK(rig.Loader()->FindLease(box, BodyMaterialResolverSubsystem::BodyMaterialAssetSlot) ==
          nullptr);
}

// PhysicsModule 7.1.32절 PH7b1b 머티리얼 슬롯 0: 메시 물리 재질이 없으면 메시 슬롯 0 머티리얼의
// 물리 재질이 단순 형상 재질이다(사본 slotMaterials). 메시 물리 재질이 있으면 그것이 앞선다.
TEST(MeshMaterial_SlotZeroMaterialPhysicalMaterial) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshSlotIce, actor, mesh));
    REQUIRE(rig.Settle());
    CHECK(rig.View(mesh).loaded && rig.HasBody(mesh));
    CHECK(IsIce(rig.Material(mesh).material));
    REQUIRE(rig.world->With<StaticMeshComponent>(mesh, [](StaticMeshComponent& target) noexcept {
        const Array<BodyMaterial>& slots = target.LoadedMeshInfo().slotMaterials;
        CHECK(slots.Size() == SlotsA && IsIce(slots[0]) && slots[1] == BodyMaterial{});
        return Result<void>::Success();
    }));

    // MeshA는 메시 물리 재질도 슬롯 머티리얼도 없어 기본이다.
    REQUIRE(rig.SetMesh(mesh, MeshA));
    REQUIRE(rig.Settle());
    CHECK(rig.Material(mesh).material == BodyMaterial{});
}

// PhysicsModule 14.8절: 슬롯 머티리얼의 마스크가 trace의 물리 재질을 고른다. override 머티리얼이
// 있으면 그 마스크이고, 그 머티리얼에 마스크가 없으면 쓰지 않는다. body override가 있으면 마스크를
// 쓰지 않는다. 마스크 에셋의 텍셀은 한 벌이다.
TEST(MeshMask_SlotAndOverrideMaterial) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshMasked, actor, mesh));
    const uint32 warnings = logs.Warnings();
    REQUIRE(rig.Settle());
    REQUIRE(rig.HasBody(mesh));
    CHECK(logs.Warnings() == warnings);
    const auto traced = [&]() noexcept {
        AssetId material;
        CHECK(rig.TraceMaterialAlongX(material));
        return material;
    };
    CHECK(traced() == FixedId(MaterialGrip));
    // 단순 형상의 재질은 그대로다.
    CHECK(rig.Material(mesh).material == BodyMaterial{});
    CHECK(rig.Loader()->Stats().objectSharedValues == 1);

    REQUIRE(rig.SetSurface(mesh, 0, MaterialSurfacePlain) && rig.Settle());
    CHECK(traced().IsNull());
    REQUIRE(rig.SetSurface(mesh, 0, MaterialSurfaceIce) && rig.Settle());
    CHECK(traced() == FixedId(MaterialIce));
    REQUIRE(rig.SetSurface(mesh, 0, MaterialMasked) && rig.Settle());
    CHECK(traced() == FixedId(MaterialGrip));
    CHECK(rig.Loader()->Stats().objectSharedValues == 1);
    REQUIRE(rig.SetSurface(mesh, 0, 0));
    CHECK(traced() == FixedId(MaterialGrip));

    REQUIRE(rig.SetOverride(mesh, MaterialIce) && rig.Settle());
    CHECK(traced() == FixedId(MaterialIce));
    REQUIRE(rig.SetOverride(mesh, 0));
    CHECK(traced() == FixedId(MaterialGrip));
    CHECK(logs.Warnings() == warnings);

    REQUIRE(rig.world->DestroyActor(actor));
    REQUIRE(rig.world->Tick(FrameSeconds) && rig.Settle());
    CHECK(rig.Loader()->Stats().objectSharedValues == 0);
}

// 인스턴스 메시의 body도 슬롯과 override 머티리얼의 마스크를 쓴다.
TEST(MeshMask_InstancedBodies) {
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn<InstancedStaticMeshComponent>(MeshMasked, actor, mesh));
    auto added = rig.world->With<InstancedStaticMeshComponent>(
        mesh, [](InstancedStaticMeshComponent& target) noexcept {
            return target.AddInstance(Transform()).IsOk();
        });
    REQUIRE(added && added.Value());
    REQUIRE(rig.Settle());
    AssetId material;
    REQUIRE(rig.TraceMaterialAlongX(material));
    CHECK(material == FixedId(MaterialGrip));
    REQUIRE(rig.SetSurface(mesh, 0, MaterialSurfacePlain) && rig.Settle());
    REQUIRE(rig.TraceMaterialAlongX(material));
    CHECK(material.IsNull());
    REQUIRE(rig.SetSurface(mesh, 0, 0));
    REQUIRE(rig.TraceMaterialAlongX(material));
    CHECK(material == FixedId(MaterialGrip));
}

// 메시에 마스크의 UV가 없으면 삼각형의 재질이고 Warning을 남긴다. 메시 슬롯은 메시를 로드할 때 한
// 번, override 머티리얼은 메시와 마스크의 짝이 바뀔 때마다 한 번이다.
TEST(MeshMask_WarnsWithoutUvs) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    {
        LoadRig rig;
        REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
        ObjectHandle actors[2];
        ObjectHandle meshes[2];
        REQUIRE(rig.Spawn(MeshMaskedNoUv, actors[0], meshes[0]));
        REQUIRE(rig.Spawn(MeshMaskedNoUv, actors[1], meshes[1]));
        const uint32 warnings = logs.Warnings();
        REQUIRE(rig.Settle());
        REQUIRE(rig.HasBody(meshes[0]) && rig.HasBody(meshes[1]));
        CHECK(logs.Warnings() == warnings + 1);
        AssetId material;
        REQUIRE(rig.TraceMaterialAlongX(material));
        CHECK(material.IsNull());
    }

    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshMasked, actor, mesh) && rig.Settle());
    const uint32 warnings = logs.Warnings();
    REQUIRE(rig.SetSurface(mesh, 0, MaterialMaskedFar) && rig.Settle());
    CHECK(logs.Warnings() == warnings + 1);
    AssetId material;
    REQUIRE(rig.TraceMaterialAlongX(material));
    CHECK(material.IsNull());
    REQUIRE(rig.SetSurface(mesh, 0, 0) && rig.SetSurface(mesh, 0, MaterialMaskedFar));
    REQUIRE(rig.Settle());
    CHECK(logs.Warnings() == warnings + 1);
    // 다른 메시에서는 다시 알린다. 이 메시는 로드할 때 자기 슬롯의 마스크도 한 번 알린다.
    REQUIRE(rig.SetMesh(mesh, MeshMaskedNoUv) && rig.Settle());
    CHECK(logs.Warnings() == warnings + 3);
}

// PhysicsModule 7.1.32절 PH7b1b override 머티리얼: 등록 때 요청이 대기면 시작을 미루고 body를
// 만들지 않는다. 오면 그 머티리얼의 물리 재질로 body를 만든다(슬롯 0 — 메시 슬롯 머티리얼보다
// 앞선다). 게임 중 SetMaterial은 새 값이 올 때까지 지금 값을 두고, 오면 접촉 값만 바꾼다(질량 유지
// — UE SetMaterial). 물리 재질 없는 머티리얼은 엔진 기본, override를 지우면 메시 슬롯 재질이다.
TEST(MeshMaterial_OverrideMaterialSlotZero) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    auto spawned = rig.world->SpawnActorDeferred<EmptyActor>();
    REQUIRE(spawned);
    const ObjectHandle actor = spawned.Value();
    auto added = rig.world->AddComponent<StaticMeshComponent>(actor);
    REQUIRE(added);
    const ObjectHandle mesh = added.Value();
    REQUIRE(rig.SetMesh(mesh, MeshA));
    REQUIRE(rig.SetSurface(mesh, 0, MaterialSurfaceIce));
    REQUIRE(rig.world->With<StaticMeshComponent>(mesh, [](StaticMeshComponent& target) noexcept {
        target.SetMobility(ComponentMobility::Movable);
        target.SetSimulatePhysics(true);
        return Result<void>::Success();
    }));
    REQUIRE(rig.world->FinishSpawning(actor));
    CHECK(rig.Loader()->IsPending(mesh, ComponentMaterialSlotFirst) && !rig.Playing(actor));
    REQUIRE(rig.Settle());
    REQUIRE(rig.world->Tick(FrameSeconds));
    CHECK(rig.HasBody(mesh) && rig.Playing(actor));
    CHECK(IsIce(rig.Material(mesh).material));
    const double iceMass = rig.BodyMass(mesh);
    CHECK(iceMass > 0.0);

    // 게임 중 바꿈: 새 값까지 얼음을 두고, 오면 기본 마찰이지만 질량은 그대로다.
    REQUIRE(rig.SetSurface(mesh, 0, MaterialSurfacePlain));
    CHECK(IsIce(rig.Material(mesh).material));
    REQUIRE(rig.Settle());
    CHECK(rig.Material(mesh).material == BodyMaterial{});
    CHECK(rig.BodyMass(mesh) == iceMass);

    // override를 지우면 메시 슬롯 머티리얼(MeshSlotIce 슬롯 0 = 얼음)이다.
    REQUIRE(rig.SetMesh(mesh, MeshSlotIce));
    REQUIRE(rig.Settle());
    CHECK(rig.Material(mesh).material == BodyMaterial{});
    REQUIRE(rig.SetSurface(mesh, 0, 0));
    CHECK(IsIce(rig.Material(mesh).material));
}

#if ROCKS_WITH_EDITOR_DATA
// 24.3.10절: override 머티리얼 편집은 바뀐 슬롯만 다시 요청하고 물리 재질을 바꾼다. 메시 슬롯보다
// 많은 override는 지운다. undo는 옛 머티리얼을 다시 요청한다.
TEST(MeshMaterial_EditedOverrideIsRequestedAgain) {
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshA, actor, mesh));
    REQUIRE(rig.SetSurface(mesh, 0, MaterialSurfaceIce) && rig.Settle());
    REQUIRE(IsIce(rig.Material(mesh).material));
    REQUIRE(rig.SetSurface(mesh, static_cast<int32>(SlotsA), 0));
    const auto overrides = [&]() noexcept {
        auto count = rig.world->With<MeshComponent>(
            mesh, [](MeshComponent& target) noexcept { return target.NumOverrideMaterials(); });
        return count ? count.Value() : usize{0};
    };
    REQUIRE(overrides() == SlotsA + 1);

    ComponentEditTarget target{rig.world.Get(), &rig.types, &rig.allocator, mesh,
                               ObjectTypeIdOf<StaticMeshComponent>()};
    EditRecorder recorder(target);
    REQUIRE(target.EditAsset("overrideMaterials[0]", FixedId(MaterialSurfacePlain)));
    CHECK(overrides() == SlotsA);
    rig.world->FlushDeferredEditEffects();
    REQUIRE(rig.Settle());
    CHECK(rig.HasBody(mesh) && rig.Material(mesh).material == BodyMaterial{});

    // 다른 필드의 편집은 머티리얼을 다시 요청하지 않는다.
    const auto requests = rig.Loader()->Stats().requests;
    REQUIRE(recorder.ready && recorder.Undo());
    rig.world->FlushDeferredEditEffects();
    REQUIRE(rig.Settle());
    CHECK(IsIce(rig.Material(mesh).material));
    CHECK(rig.Loader()->Stats().requests == requests + 1);
    REQUIRE(target.Edit("multiBodyOverlap", true));
    rig.world->FlushDeferredEditEffects();
    CHECK(rig.Loader()->Stats().requests == requests + 1);
}

// 24.3.10절: 편집하고 효과를 내기 전에 옛 요청이 끝나도 그 결과를 받는다. 참조를 되돌리면 다시
// 요청하지 않고 준비를 마친다.
TEST(MeshMaterial_EditDuringLoadStillSettles) {
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshA, actor, mesh) && rig.Settle());
    REQUIRE(rig.SetSurface(mesh, 0, MaterialSurfaceIce));
    ComponentEditTarget target{rig.world.Get(), &rig.types, &rig.allocator, mesh,
                               ObjectTypeIdOf<StaticMeshComponent>()};
    const auto pending = [](const MeshComponent& value) noexcept {
        return value.IsMaterialLoadPending();
    };
    REQUIRE(target.Of<MeshComponent>(pending));
    REQUIRE(target.EditAsset("overrideMaterials[0]", FixedId(MaterialSurfacePlain)));
    REQUIRE(rig.Settle());
    REQUIRE(target.EditAsset("overrideMaterials[0]", FixedId(MaterialSurfaceIce)));
    rig.world->FlushDeferredEditEffects();
    REQUIRE(rig.Settle());
    CHECK(!target.Of<MeshComponent>(pending));
    CHECK(rig.HasBody(mesh) && IsIce(rig.Material(mesh).material));
}

// 24.3.10절: 편집한 override의 재질이 오면 body를 다시 만들어 밀도도 바뀐다(실행 중 SetMaterial은
// 질량을 둔다 — MeshMaterial_OverrideMaterialSlotZero).
TEST(MeshMaterial_EditedOverrideUpdatesTheMass) {
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    auto spawned = rig.world->SpawnActorDeferred<EmptyActor>();
    REQUIRE(spawned);
    auto added = rig.world->AddComponent<StaticMeshComponent>(spawned.Value());
    REQUIRE(added);
    const ObjectHandle mesh = added.Value();
    REQUIRE(rig.SetMesh(mesh, MeshA) && rig.SetSurface(mesh, 0, MaterialSurfaceIce));
    REQUIRE(rig.world->With<StaticMeshComponent>(mesh, [](StaticMeshComponent& target) noexcept {
        target.SetMobility(ComponentMobility::Movable);
        target.SetSimulatePhysics(true);
        return Result<void>::Success();
    }));
    REQUIRE(rig.world->FinishSpawning(spawned.Value()) && rig.Settle());
    const double iceMass = rig.BodyMass(mesh);
    REQUIRE(iceMass > 0.0);

    ComponentEditTarget target{rig.world.Get(), &rig.types, &rig.allocator, mesh,
                               ObjectTypeIdOf<StaticMeshComponent>()};
    REQUIRE(target.EditAsset("overrideMaterials[0]", FixedId(MaterialSurfacePlain)));
    rig.world->FlushDeferredEditEffects();
    CHECK(rig.BodyMass(mesh) == iceMass);
    REQUIRE(rig.Settle());
    CHECK(rig.Material(mesh).material == BodyMaterial{});
    CHECK(rig.BodyMass(mesh) > 0.0 && rig.BodyMass(mesh) < iceMass);
}

// 24.3.10절: 메시의 bounds 배율 편집·undo는 bounds를 바꾼다.
TEST(StaticMeshEdit_BoundsScaleMovesTheBounds) {
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshA, actor, mesh) && rig.Settle());
    ComponentEditTarget target{rig.world.Get(), &rig.types, &rig.allocator, mesh,
                               ObjectTypeIdOf<StaticMeshComponent>()};
    const auto radius = [](StaticMeshComponent& value) noexcept {
        return value.Bounds().sphereRadius;
    };
    const double initial = target.Of<StaticMeshComponent>(radius);
    REQUIRE(initial > 0.0);
    EditRecorder recorder(target);
    REQUIRE(target.Edit("boundsScale", 2.0f));
    CHECK(target.Of<StaticMeshComponent>(radius) == initial * 2.0);
    REQUIRE(recorder.ready && recorder.Undo());
    CHECK(target.Of<StaticMeshComponent>(radius) == initial);
}

// 24.3.10절: 메시 기본 충돌을 켜는 편집은 메시 값을 바로 들이고, undo는 이름과 값을 같이 되돌린다.
// 켜져 있는 동안 채널은 편집할 수 없고, profile을 고르면 꺼진다.
TEST(MeshCollision_EditedUseDefaultCollision) {
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshF, actor, mesh) && rig.Settle());
    ComponentEditTarget target{rig.world.Get(), &rig.types, &rig.allocator, mesh,
                               ObjectTypeIdOf<StaticMeshComponent>()};
    const auto enabled = [](const StaticMeshComponent& value) noexcept {
        return value.GetBodySettings().collisionEnabled;
    };
    const auto usesDefault = [](const StaticMeshComponent& value) noexcept {
        return value.UsesDefaultCollision();
    };
    const CollisionEnabled initial = target.Of<StaticMeshComponent>(enabled);
    REQUIRE(initial != CollisionEnabled::QueryOnly);
    EditRecorder recorder(target);
    REQUIRE(target.Edit("useDefaultCollision", true));
    CHECK(recorder.ready && recorder.count == 3);
    CHECK(target.Of<StaticMeshComponent>(enabled) == CollisionEnabled::QueryOnly);
    CHECK(!target.CanEdit("bodySettings.objectType"));
    rig.world->FlushDeferredEditEffects();
    CHECK(rig.HasBody(mesh));
    REQUIRE(recorder.Undo());
    CHECK(target.Of<StaticMeshComponent>(enabled) == initial);
    CHECK(!target.Of<StaticMeshComponent>(usesDefault));

    REQUIRE(target.Edit("useDefaultCollision", true));
    REQUIRE(target.EditText("collisionProfileName", "Pawn"));
    CHECK(recorder.ready && recorder.count == 3);
    CHECK(!target.Of<StaticMeshComponent>(usesDefault));
    REQUIRE(recorder.Undo());
    CHECK(target.Of<StaticMeshComponent>(usesDefault));
    CHECK(target.Of<StaticMeshComponent>(enabled) == CollisionEnabled::QueryOnly);
}
#endif

// PhysicsModule 7.1.32절 PH7b1b override 수 상한: override가 ComponentMaterialSlotCount를 넘으면
// 등록을 거부한다(오류 로그 — 조용히 자르지 않는다). 등록된 동안 상한 밖 슬롯을 정하면
// CapacityExceeded다. 로드에 실패한 머티리얼은 메시 슬롯 재질을 쓴다(Warning).
TEST(MeshMaterial_OverrideSlotLimitAndFailure) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    auto spawned = rig.world->SpawnActorDeferred<EmptyActor>();
    REQUIRE(spawned);
    auto added = rig.world->AddComponent<StaticMeshComponent>(spawned.Value());
    REQUIRE(added);
    REQUIRE(rig.SetSurface(added.Value(), static_cast<int32>(ComponentMaterialSlotCount),
                           MaterialSurfacePlain));
    (void)rig.world->FinishSpawning(spawned.Value());
    auto registered = rig.world->With<StaticMeshComponent>(
        added.Value(), [](StaticMeshComponent& target) noexcept { return target.IsRegistered(); });
    CHECK(!registered || !registered.Value());

    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshSlotIce, actor, mesh));
    REQUIRE(rig.Settle());
    SoftObjectRef<MaterialBase> plain(rig.allocator);
    REQUIRE(plain.TryAssign(FixedId(MaterialSurfacePlain), {}));
    auto beyond = rig.world->With<MeshComponent>(mesh, [&](MeshComponent& target) noexcept {
        return target.SetMaterial(static_cast<int32>(ComponentMaterialSlotCount), plain);
    });
    CHECK(!beyond && beyond.Error() == ErrorCode::CapacityExceeded);

    // 매니페스트에 없는 머티리얼: 요청 실패 Warning, 메시 슬롯 재질(얼음)을 쓴다.
    const uint32 before = logs.MaterialWarnings();
    REQUIRE(rig.SetSurface(mesh, 0, MissingMesh));
    CHECK(IsIce(rig.Material(mesh).material));
    CHECK(!rig.Loader()->IsPending(mesh, ComponentMaterialSlotFirst));
    CHECK(logs.MaterialWarnings() == before + 1);
}

// PhysicsModule 7.1.32절 PH7b1b 기다림 풀기: 등록 때 요청이 대기 중에 null로 지우거나(마지막 대기
// 슬롯) 비동기로 실패해도(메시 에셋 — 다른 클래스) body를 만든다. 받은 값이 있던 슬롯이 곧바로
// 실패하면 메시 슬롯 재질로 돌아간다. 슬롯 1 override는 단순 형상 재질을 바꾸지 않는다. 뒤쪽 null은
// 상한에 세지 않는다.
TEST(MeshMaterial_OverrideSettlingAndFailures) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    const auto spawnWith = [&](uint64 mesh, uint64 surface, ObjectHandle& actor,
                               ObjectHandle& component) noexcept {
        auto spawned = rig.world->SpawnActorDeferred<EmptyActor>();
        if (!spawned) {
            return false;
        }

        actor = spawned.Value();
        auto added = rig.world->AddComponent<StaticMeshComponent>(actor);
        if (!added) {
            return false;
        }

        component = added.Value();
        return rig.SetMesh(component, mesh) && rig.SetSurface(component, 0, surface) &&
               rig.world->FinishSpawning(actor).IsOk();
    };

    // 대기 중 null로 지움: 기다림이 풀려 메시가 오면 body를 만든다(메시 슬롯 얼음).
    ObjectHandle clearedActor;
    ObjectHandle cleared;
    REQUIRE(spawnWith(MeshSlotIce, MaterialSurfacePlain, clearedActor, cleared));
    REQUIRE(rig.SetSurface(cleared, 0, 0));
    REQUIRE(rig.Settle());
    CHECK(rig.HasBody(cleared) && IsIce(rig.Material(cleared).material));

    // 비동기 실패(메시 에셋은 머티리얼이 아니다 — TypeMismatch): body를 만들고 메시 슬롯 재질이다.
    ObjectHandle wrongActor;
    ObjectHandle wrong;
    uint32 before = logs.MaterialWarnings();
    REQUIRE(spawnWith(MeshSlotIce, MeshA, wrongActor, wrong));
    REQUIRE(rig.Settle());
    CHECK(rig.HasBody(wrong) && IsIce(rig.Material(wrong).material));
    CHECK(logs.MaterialWarnings() == before + 1);

    // 받은 값(엔진 기본)이 있던 슬롯이 곧바로 실패하면 메시 슬롯 재질(얼음)이다.
    REQUIRE(rig.SetSurface(wrong, 0, MaterialSurfacePlain));
    REQUIRE(rig.Settle());
    CHECK(rig.Material(wrong).material == BodyMaterial{});
    REQUIRE(rig.SetSurface(wrong, 0, MissingMesh));
    CHECK(IsIce(rig.Material(wrong).material));

    // 슬롯 1 override는 단순 형상 재질(슬롯 0)을 바꾸지 않는다.
    REQUIRE(rig.SetSurface(wrong, 0, 0));
    REQUIRE(rig.SetSurface(wrong, 1, MaterialSurfacePlain));
    REQUIRE(rig.Settle());
    CHECK(IsIce(rig.Material(wrong).material));

    // 뒤쪽 null은 상한에 세지 않는다: 상한 밖 null 슬롯을 둔 컴포넌트도 등록된다.
    auto spawned = rig.world->SpawnActorDeferred<EmptyActor>();
    REQUIRE(spawned);
    auto added = rig.world->AddComponent<StaticMeshComponent>(spawned.Value());
    REQUIRE(added);
    REQUIRE(rig.SetSurface(added.Value(), static_cast<int32>(ComponentMaterialSlotCount), 0));
    REQUIRE(rig.world->FinishSpawning(spawned.Value()));
    auto registered = rig.world->With<StaticMeshComponent>(
        added.Value(), [](StaticMeshComponent& target) noexcept { return target.IsRegistered(); });
    CHECK(registered && registered.Value());
}

// PhysicsModule 7.1.32절 PH7b2 삼각형 슬롯: 렌더 LOD에서 읽은 삼각형마다 섹션 머티리얼 슬롯 번호가
// 실린다(UE FTriMeshCollisionData::MaterialIndices — 시험 섹션은 슬롯 0). Release 구성은 원천
// 삼각형을 읽지 않는다(쿠킹 삼각형의 슬롯은 MeshTools·Physics 쿠킹 시험이 본다).
TEST(MeshMaterial_TriangleSlotsFromSections) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshTri, actor, mesh));
    REQUIRE(rig.Settle());
    REQUIRE(rig.world->With<StaticMeshComponent>(mesh, [](StaticMeshComponent& target) noexcept {
        const SharedPtr<TriangleMeshData>& triangles = target.LoadedMeshInfo().triangles;
        CHECK(static_cast<bool>(triangles) == (ROCKS_BUILD_RELEASE == 0));
        if (!triangles) {
            return Result<void>::Success();
        }

        CHECK(triangles->materialSlots.Size() ==
              triangles->indices.Size() / TriangleMeshIndicesPerTriangle);
        for (const uint16 slot : triangles->materialSlots) {
            CHECK(slot == 0);
        }

        return Result<void>::Success();
    }));
}

// PhysicsModule 7.1.32절 PH7b2 컴포넌트 슬롯 1: 섹션 1 삼각형(complex trace가 먼저 맞는 x =
// HiddenX)은 메시 슬롯 1 머티리얼(얼음)의 물리 재질이고, 게임 중 SetMaterial(1, 기본)이 오면 장면
// 삼각형 표가 바뀌어 hit 재질이 기본(null)이 된다(슬롯 0이 아닌 슬롯만 바뀌어도 — 질량은 그대로).
// Release 구성은 원천 삼각형을 읽지 않는다(쿠킹 슬롯은 Physics·MeshTools 쿠킹 시험이 본다).
TEST(MeshMaterial_OverrideSlotOneReachesTriangles) {
    if constexpr (ROCKS_BUILD_RELEASE == 0) {
        MeshLoadLogs logs;
        LogInstallScope installed(logs.logs);
        LoadRig rig;
        REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
        ObjectHandle actor;
        ObjectHandle mesh;
        REQUIRE(rig.Spawn(MeshTriSlots, actor, mesh));
        REQUIRE(rig.Settle());
        REQUIRE(rig.HasBody(mesh));
        AssetId material{};
        REQUIRE(rig.TraceMaterialAlongX(material));
        CHECK(material == FixedId(MaterialIce));

        REQUIRE(rig.SetSurface(mesh, 1, MaterialSurfacePlain));
        REQUIRE(rig.Settle());
        REQUIRE(rig.TraceMaterialAlongX(material));
        CHECK(material.IsNull());

        // 지우면 메시 슬롯 1(얼음)로 돌아간다.
        REQUIRE(rig.SetSurface(mesh, 1, 0));
        REQUIRE(rig.TraceMaterialAlongX(material));
        CHECK(material == FixedId(MaterialIce));
    }
}

// PhysicsModule 7.1.32절 PH7b1b weld 자식 SetMaterial: 루트 body에 합친 자식의 머티리얼 슬롯 0이
// 바뀌면 자식 부분의 실효 재질이 바뀌고(접촉 값) 루트 body 질량은 그대로다(UE SetMaterial →
// UpdatePhysicalMaterials — 질량은 다시 계산하지 않는다).
TEST(MeshMaterial_WeldedChildSetMaterialKeepsMass) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    auto spawned = rig.world->SpawnActorDeferred<EmptyActor>();
    REQUIRE(spawned);
    const ObjectHandle actor = spawned.Value();
    auto rootAdded = rig.world->AddComponent<StaticMeshComponent>(actor);
    auto childAdded = rig.world->AddComponent<StaticMeshComponent>(actor);
    REQUIRE(rootAdded && childAdded);
    const ObjectHandle root = rootAdded.Value();
    const ObjectHandle child = childAdded.Value();
    REQUIRE(rig.SetMesh(root, MeshA) && rig.SetMesh(child, MeshSlotIce));
    for (const ObjectHandle component : {root, child}) {
        REQUIRE(rig.world->With<StaticMeshComponent>(
            component, [&](StaticMeshComponent& target) noexcept {
                target.SetMobility(ComponentMobility::Movable);
                target.SetSimulatePhysics(component == root);
                return Result<void>::Success();
            }));
    }

    REQUIRE(rig.world->FinishSpawning(actor));
    REQUIRE(rig.Settle());
    REQUIRE(rig.world->With<PrimitiveComponent>(child, [&](PrimitiveComponent& target) noexcept {
        target.WeldTo(root);
        CHECK(target.IsWelded());
        return Result<void>::Success();
    }));
    CHECK(IsIce(rig.Material(child).material));
    const double weldedMass = rig.BodyMass(root);
    CHECK(weldedMass > 0.0);

    REQUIRE(rig.SetSurface(child, 0, MaterialSurfacePlain));
    REQUIRE(rig.Settle());
    CHECK(rig.Material(child).material == BodyMaterial{});
    CHECK(rig.BodyMass(root) == weldedMass);
}

// PhysicsModule 7.1.32절 PH7b override 물리 재질과 머티리얼 슬롯 교차(UE GetSimplePhysicalMaterial·
// GetComplexPhysicalMaterials): body override(마찰 1 재질)가 있으면 단순 형상도 모든 삼각형도 그
// 재질이다(슬롯 1 얼음을 덮는다). override를 지우면 단순 형상은 슬롯 0(재질 없음 — 기본), 삼각형은
// 슬롯 재질(섹션 1 — 얼음)이다. Release 구성은 원천 삼각형을 읽지 않아 단순 형상만 본다.
TEST(MeshMaterial_OverrideCoversMaterialSlots) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshTriSlots, actor, mesh, MaterialGrip));
    REQUIRE(rig.Settle());
    const LoadRig::MaterialView overridden = rig.Material(mesh);
    CHECK(overridden.overridden && overridden.material.source == FixedId(MaterialGrip) &&
          overridden.material.friction == static_cast<double>(GripFriction));
    AssetId material{};
    if constexpr (ROCKS_BUILD_RELEASE == 0) {
        REQUIRE(rig.TraceMaterialAlongX(material));
        CHECK(material == FixedId(MaterialGrip));
    }

    REQUIRE(rig.SetOverride(mesh, 0));
    CHECK(!rig.Material(mesh).overridden && rig.Material(mesh).material == BodyMaterial{});
    if constexpr (ROCKS_BUILD_RELEASE == 0) {
        REQUIRE(rig.TraceMaterialAlongX(material));
        CHECK(material == FixedId(MaterialIce));
    }
}

// MoveComponent complex sweep(UE bTraceComplexOnMove — PrimitiveComponent.cpp:3206): 쿠킹 삼각형만
// 있는 메시(MeshCookedTri — 단순 형상 없음, x = TriangleX 평면)를 향해 상자를 sweep으로 밀면,
// 표지가 꺼져 있으면 단순 충돌만 봐 그대로 지나가고, 켜면 삼각형에 막혀 평면 앞 pullback 자리에
// 선다(UE PullBackHit — 1 cm + 이동 거리의 0.001). 쿠킹 형상이라 Release에서도 돈다.
TEST(MeshCollision_TraceComplexOnMove) {
    MeshLoadLogs logs;
    LogInstallScope installed(logs.logs);
    LoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld(true, true, true));
    ObjectHandle meshActor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshCookedTri, meshActor, mesh));
    REQUIRE(rig.Settle());
    REQUIRE(rig.HasBody(mesh));
    constexpr double MoverHalf = 1.0;
    // UE PullBackHit(PrimitiveComponent.cpp:3095–3099): D > 10 cm면 time에서 1/D + 0.001을 뺀다 —
    // 거리로 1 cm + 0.001·D다.
    constexpr double PullbackBase = 1.0;
    constexpr double PullbackSlack = 0.001;
    constexpr double MoverStartX = TriangleX - HiddenX;
    const Vec3d start(MoverStartX, RayInside, RayInside);
    const auto sweepFromStart = [&](bool complex, double& endX) noexcept {
        ObjectHandle actor;
        ObjectHandle box;
        if (!rig.Spawn<BoxComponent>(0, actor, box)) {
            return false;
        }

        return rig.world
            ->With<BoxComponent>(
                box,
                [&](BoxComponent& mover) noexcept {
                    mover.SetMobility(ComponentMobility::Movable);
                    mover.SetTraceComplexOnMove(complex);
                    if (!mover.SetBoxExtent(Vec3d(MoverHalf, MoverHalf, MoverHalf)) ||
                        !mover.SetRelativeLocation(start)) {
                        return Result<void>::Failure(ErrorCode::InvalidArgument);
                    }

                    HitResult hit;
                    auto moved = mover.MoveComponent(Vec3d(RayLength, 0.0, 0.0),
                                                     mover.WorldQuaternion(), true, &hit, {});
                    endX = mover.WorldLocation().x;
                    return moved ? Result<void>::Success() : Result<void>::Failure(moved.Error());
                })
            .IsOk();
    };
    double simpleEnd = 0.0;
    double complexEnd = 0.0;
    REQUIRE(sweepFromStart(false, simpleEnd));
    REQUIRE(sweepFromStart(true, complexEnd));
    CHECK(fabs(simpleEnd - (MoverStartX + RayLength)) <= HitTolerance);
    const double pullback = PullbackBase + PullbackSlack * RayLength;
    CHECK(fabs(complexEnd - (TriangleX - MoverHalf - pullback)) <= HitTolerance);
}

} // namespace static_mesh_load_tests_file
