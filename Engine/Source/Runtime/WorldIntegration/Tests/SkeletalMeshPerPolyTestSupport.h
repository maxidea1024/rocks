// SkeletalMeshComponent per-poly 충돌 시험 공용 도우미다(Docs/Design/PhysicsModule 9.9.1절
// PH9e2b2·PH9e2c): 사각형 원천(메시 공간 x = 30 평면, 삼각형 둘, 슬롯 0·1), 메시 사본에 원천·
// inverse bind 붙이기, per-poly 컴포넌트 만들기, trace·Warning 세기.
// SkeletalMeshPerPolyPhysicsTests·SkeletalMeshPerPolySkinningTests가 쓴다.
#pragma once

#include "RagdollTestSupport.h"

#include <string.h>

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Mesh/SkeletalMesh/SkeletalMeshPerPolySource.h>
#include <Mesh/SkeletalMesh/SkeletalMeshRenderData.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/WorldCollision.h>
#include <World/Primitives/BoxComponent.h>

namespace rocks::test::skeletal_mesh_per_poly_test_support {

using ragdoll_test_support::Ragdoll;
using skinned_mesh_component_tests_file::EmptyActor;
using skinned_mesh_component_tests_file::HeroAsset;

// 원천 사각형: 메시 공간 x = PerPolyX 평면, y·z ∈ [−PerPolyHalf, PerPolyHalf], 앞면 −X(삼각형 둘
// — index는 이미 기하 앞면 순서다).
inline constexpr double PerPolyX = 30.0;
inline constexpr double PerPolyHalf = 20.0;
inline constexpr usize PerPolyVertices = 4;
inline constexpr uint32 PerPolyIndices[] = {1u, 0u, 2u, 2u, 0u, 3u};
inline constexpr uint32 PerPolyInfluences = 4;
// 삼각형 수다(삼각형 t의 머티리얼 슬롯은 t — 삼각형 0은 y > z 쪽, 1은 z > y 쪽).
inline constexpr usize PerPolyTriangles = 2;
// 삼각형마다 맞힐 자리(y, z — 대각선에서 비킨다)다.
inline constexpr double PerPolyOffDiagonal = 10.0;
// 슬롯 물리 재질 에셋 id다.
inline constexpr AssetId PerPolySlotAsset0{Guid{0x5050534c00000000ull, 1}};
inline constexpr AssetId PerPolySlotAsset1{Guid{0x5050534c00000000ull, 2}};
// 사각형 안의 trace 자리와 trace 끝 x다.
inline constexpr double PerPolyProbe = 5.0;
inline constexpr double PerPolyRayEnd = 100.0;
// 옮긴 컴포넌트 자리(z)와 겹침 구 반경이다.
inline constexpr double PerPolyMoveZ = 300.0;
inline constexpr double PerPolySphere = 5.0;
inline constexpr int PerPolyFrames = 10;
// Dynamic per-poly가 pose Tick마다 되돌아올 때 한 step에 내려갈 수 있는 거리 상한과, PerPolyFrames
// 동안 쌓인 낙하 속도의 하한(cm, cm/s — 중력 980 cm/s²이면 약 163 cm/s)이다.
inline constexpr double PerPolySingleStepFallBound = 5.0;
inline constexpr double PerPolyAccumulatedFallSpeed = 100.0;
inline constexpr double PerPolyImpulse = 1000.0;
// weld 시험 상자 반폭이다.
inline constexpr double PerPolyBoxHalf = 5.0;

// 메시지에 code가 든 Warning 수다.
class CodeWarnings final : public RuntimeLogSink {
public:
    explicit CodeWarnings(StringView code) noexcept : code_(code) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning &&
            StringView(event.message).Contains(code_, StringComparison::CaseSensitive)) {
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 count = 0;

private:
    StringView code_;
};

struct PerPolyLogs {
    explicit PerPolyLogs(StringView code) noexcept : warnings(code), logs(allocator, Config()) {
        started = logs.Start().IsOk() && logs.AddSink(warnings).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count() noexcept {
        (void)logs.Pump();
        return warnings.count;
    }

    CodeWarnings warnings;
    SystemAllocator allocator;
    LogSystem logs;
    bool started = false;
};

// 원천 정점의 뼈 묶기와 사본 렌더 몫 선택이다. 정점마다 칸 0은 bone에 weight, 칸 1은 뼈 0에
// 1 − weight다. inverseBinds가 거짓이면 사본에 inverse bind가 없다(skinning NotReady).
struct PerPolyBinding {
    uint16 bone = 0;
    float weight = 1.0f;
    bool inverseBinds = true;
};

// 사각형 원천이다(정점 묶기는 binding).
inline SharedPtr<const SkeletalMeshPerPolySource>
MakeQuadSource(Allocator& allocator, const PerPolyBinding& binding = {}) noexcept {
    auto made = SharedPtr<SkeletalMeshPerPolySource>::TryMake(allocator, allocator);
    if (!made) {
        return {};
    }

    SkeletalMeshPerPolySource& source = *made.Value();
    source.influencesPerVertex = PerPolyInfluences;
    bool filled = true;
    for (usize corner = 0; corner < PerPolyVertices; ++corner) {
        const double y = corner == 1 || corner == 2 ? PerPolyHalf : -PerPolyHalf;
        const double z = corner >= 2 ? PerPolyHalf : -PerPolyHalf;
        filled = filled && source.vertices.TryPushBack(Vec3d(PerPolyX, y, z)).IsOk();
        for (uint32 slot = 0; slot < PerPolyInfluences; ++slot) {
            const uint16 bone = slot == 0 ? binding.bone : uint16{0};
            const float weight = slot == 0   ? binding.weight
                                 : slot == 1 ? 1.0f - binding.weight
                                             : 0.0f;
            filled = filled && source.influenceBones.TryPushBack(bone).IsOk() &&
                     source.influenceWeights.TryPushBack(weight).IsOk();
        }
    }

    for (const uint32 index : PerPolyIndices) {
        filled = filled && source.indices.TryPushBack(index).IsOk();
    }

    for (usize triangle = 0; triangle < PerPolyTriangles; ++triangle) {
        filled = filled && source.materialSlots.TryPushBack(static_cast<uint16>(triangle)).IsOk();
    }

    return filled ? SharedPtr<const SkeletalMeshPerPolySource>(Move(made.Value()))
                  : SharedPtr<const SkeletalMeshPerPolySource>{};
}

// 메시 본마다 참조 component pose의 역(시험 메시 본은 회전·scale이 없어 이동만 뒤집는다 — 행
// 우선 float 16개, 행 벡터)을 inverse bind 렌더 몫으로 둔다(per-poly skinning 입력 — PH9e2c).
inline bool FillPerPolyInverseBinds(SkinnedMeshShared& shared) noexcept {
    const uint32 bones = shared.bones.RawBoneCount();
    const Span<const Transform3f> reference = shared.bones.ReferenceComponent();
    if (reference.Size() < bones ||
        !shared.inverseBindMatrices.TryResize(bones * SkinnedInverseBindMatrixBytes).IsOk()) {
        return false;
    }

    for (uint32 bone = 0; bone < bones; ++bone) {
        const Vec3 at = reference[bone].translation;
        const float inverse[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -at.x, -at.y, -at.z, 1};
        memcpy(shared.inverseBindMatrices.Data() + bone * SkinnedInverseBindMatrixBytes, inverse,
               sizeof(inverse));
    }

    return true;
}

// 메시 사본에 per-poly 원천(withSource면 사각형, 아니면 메시 칸 끔)과 physics asset을 붙여 넣는다.
// slotMaterials가 있으면 슬롯 수와 슬롯 물리 재질 값으로 쓴다. 원천 정점 묶기는 binding이고,
// 사본은 스켈레톤 id(단일 클립 대조)와 (binding이 원하면) inverse bind를 가진다.
inline bool ApplyPerPolyMesh(Ragdoll& rig, ObjectHandle mesh, bool withSource,
                             SharedPtr<const PhysicsAssetShared> physics,
                             Span<const BodyMaterial> slotMaterials = {},
                             const PerPolyBinding& binding = {}) noexcept {
    Allocator& allocator = rig.fixture.allocator;
    auto made = SharedPtr<SkinnedMeshShared>::TryMake(allocator, allocator);
    auto borrowed = rig.assets.Write();
    SkeletalMesh* skeletal =
        borrowed ? skinned_mesh_component_tests_file::Get(borrowed.Value()) : nullptr;
    if (!made || skeletal == nullptr ||
        !ReadSkinnedMeshShared(*skeletal, rig.assets.skeleton, nullptr, &rig.assets.registry,
                               *made.Value())) {
        return false;
    }

    SkinnedMeshShared& shared = *made.Value();
    shared.physicsAsset = Move(physics);
    shared.skeleton = skinned_mesh_component_tests_file::SkeletonAsset;
    if (binding.inverseBinds && !FillPerPolyInverseBinds(shared)) {
        return false;
    }

    if (withSource) {
        shared.perPolyCollisionEnabled = true;
        shared.perPolyCollision = MakeQuadSource(allocator, binding);
        if (!shared.perPolyCollision) {
            return false;
        }
    }

    if (!slotMaterials.IsEmpty()) {
        // 메시에서 읽은 슬롯 값(시험 메시 슬롯은 머티리얼이 없다)을 바꾼다.
        shared.materialSlotCount = slotMaterials.Size();
        shared.slotBodyMaterials.Clear();
        if (!shared.slotBodyMaterials.TryAppend(slotMaterials).IsOk()) {
            return false;
        }
    }

    SharedPtr<const SkinnedMeshShared> loaded(Move(made.Value()));
    return rig.With(mesh, [&](SkeletalMeshComponent& component) noexcept {
        return component.SetSkinnedAsset(rig.hero).IsOk() &&
               component.ApplyLoadedSkinnedMesh(HeroAsset, loaded).IsOk();
    });
}

// 새 Actor에 per-poly 컴포넌트를 더한다(perPoly면 모드를 켜고, setup은 메시를 넣기 전에 부른다).
template <class Setup>
ObjectHandle SpawnPerPoly(Ragdoll& rig, bool perPoly, bool withSource,
                          SharedPtr<const PhysicsAssetShared> physics, Setup&& setup,
                          Span<const BodyMaterial> slotMaterials = {},
                          const PerPolyBinding& binding = {}) noexcept {
    auto spawned = rig.fixture.world->SpawnActor<EmptyActor>(SpawnParams{});
    if (!spawned) {
        return {};
    }

    auto added = rig.fixture.world->AddComponent<SkeletalMeshComponent>(spawned.Value());
    if (!added) {
        return {};
    }

    const ObjectHandle mesh = added.Value();
    const bool configured = rig.With(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetEnablePerPolyCollision(perPoly);
        setup(component);
        return true;
    });
    return configured &&
                   ApplyPerPolyMesh(rig, mesh, withSource, Move(physics), slotMaterials, binding)
               ? mesh
               : ObjectHandle{};
}

inline ObjectHandle SpawnPerPoly(Ragdoll& rig, bool withSource = true,
                                 SharedPtr<const PhysicsAssetShared> physics = {}) noexcept {
    return SpawnPerPoly(rig, true, withSource, Move(physics),
                        [](SkeletalMeshComponent&) noexcept {});
}

// (0, probe, probe)에서 +X로 쏜 Visibility trace다.
inline bool TracePerPoly(Ragdoll& rig, const QueryFilter& filter, HitResult& hit,
                         double z = 0.0) noexcept {
    return LineTraceFirst(*rig.fixture.world, Vec3d(0.0, PerPolyProbe, z + PerPolyProbe),
                          Vec3d(PerPolyRayEnd, PerPolyProbe, z + PerPolyProbe), filter, {}, hit);
}

inline PhysicsBodyHandle OwnBody(Ragdoll& rig, ObjectHandle mesh) noexcept {
    PhysicsBodyHandle body;
    rig.Inspect(mesh,
                [&](SkeletalMeshComponent& component) noexcept { body = component.BodyHandle(); });
    return body;
}

// (0, y, z)에서 +X로 쏜 trace가 맞힌 물리 재질이다(못 맞히면 null).
inline AssetId TraceMaterialAt(Ragdoll& rig, double y, double z) noexcept {
    QueryParams params;
    params.returnPhysicalMaterial = true;
    HitResult hit;
    const bool found =
        LineTraceFirst(*rig.fixture.world, Vec3d(0.0, y, z), Vec3d(PerPolyRayEnd, y, z),
                       QueryFilter::ByChannel(CollisionChannel::Visibility), params, hit);
    return found ? hit.physicalMaterial : AssetId{};
}

inline bool ConfigurePerPolyBox(BoxComponent& box) noexcept {
    return box.SetBoxExtent(Vec3d(PerPolyBoxHalf, PerPolyBoxHalf, PerPolyBoxHalf)).IsOk() &&
           box.SetCollisionEnabled(CollisionEnabled::QueryAndPhysics).IsOk() &&
           box.SetCollisionObjectType(CollisionChannel::PhysicsBody).IsOk() &&
           box.SetCollisionResponseToAllChannels(CollisionResponse::Block).IsOk();
}

} // namespace rocks::test::skeletal_mesh_per_poly_test_support
