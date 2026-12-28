#pragma once

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Physics/TriangleMeshData.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldTypes.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/WorldIntegrationTypes.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

// 휘는 메시 컴포넌트 시험이 나누는 World, 로그, 메시 사본이다(Docs/Design/EngineRuntime 46.10절).
namespace rocks::test::spline_mesh_test_support {

inline constexpr AssetId SlabAsset{Guid{0x53504c4d45534800ull, 1}};
inline constexpr AssetId OtherAsset{Guid{0x53504c4d45534800ull, 2}};
// 판 메시다: x 0–100, 반폭 20, 반높이 5(cm). 윗면 삼각형은 x로 나눈 칸마다 둘이다.
inline constexpr double SlabLength = 100.0;
inline constexpr double SlabHalfWidth = 20.0;
inline constexpr double SlabHalfHeight = 5.0;
inline constexpr uint32 SlabSegments = 10;

inline bool NearVector(const Vec3d& value, const Vec3d& expected,
                       double tolerance = 1.0e-6) noexcept {
    const bool same = (value - expected).MaxAbsComponent() <= tolerance;
    if (!same) {
        printf("  (%.6f, %.6f, %.6f), expected (%.6f, %.6f, %.6f)\n", value.x, value.y, value.z,
               expected.x, expected.y, expected.z);
    }

    return same;
}

// 진단 이름이 든 Warning 수를 센다(Manual 모드 LogSystem에 붙여 Pump로 받는다).
class SplineWarningCounter final : public RuntimeLogSink {
public:
    explicit SplineWarningCounter(const char* needle) noexcept : needle_(needle) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        const usize needleBytes = strlen(needle_);
        const StringView text = event.message;
        for (usize start = 0;
             event.level == LogLevel::Warning && start + needleBytes <= text.ByteCount(); ++start) {
            if (memcmp(text.Data() + start, needle_, needleBytes) == 0) {
                ++warnings;
                break;
            }
        }

        return Result<void>::Success();
    }

    uint32 warnings = 0;

private:
    const char* needle_;
};

// 물리 장면이 있는 World다. 게임이면 play를 시작한다. 레벨을 저장하는 시험은 편집 World를 쓴다(게임
// 중에 만든 Actor는 레벨과 함께 저장되지 않는다).
struct SplineMeshWorld {
    explicit SplineMeshWorld(WorldKind kind = WorldKind::Game) noexcept
        : types(allocator), modules(types, allocator) {
        const bool registered = RegisterWorldIntegrationTypes(modules).IsOk();
        subsystemTypes[0] = PhysicsWorldSubsystem::Type();
        WorldDesc desc;
        desc.name = "SplineMeshes";
        desc.context = {0x53504c4dull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = kind;
        desc.subsystems = Span<const WorldSubsystemType>(subsystemTypes, 1);
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }

        started = registered && world.Get() != nullptr && world->Initialize().IsOk() &&
                  (kind != WorldKind::Game || world->BeginPlay().IsOk());
    }

    ~SplineMeshWorld() {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    // 새 Actor에 휘는 메시를 붙인다. 충돌은 모두 막고, 게임 중에 메시를 정할 수 있게 Movable이다.
    ObjectHandle Add() noexcept {
        auto spawned = world->SpawnActor<StaticMeshActor>();
        if (!spawned) {
            return {};
        }

        auto added = world->AddComponent<SplineMeshComponent>(spawned.Value());
        if (!added) {
            return {};
        }

        auto blocking =
            world->With<SplineMeshComponent>(added.Value(), [](SplineMeshComponent& mesh) noexcept {
                mesh.SetMobility(ComponentMobility::Movable);
                return mesh.SetCollisionProfileName(StringView("BlockAll"));
            });
        return blocking ? added.Value() : ObjectHandle{};
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    WorldSubsystemType subsystemTypes[1];
    bool started = false;
    UniquePtr<World> world;
};

// 판 메시의 로드 사본이다: 상자 하나와(box) 윗면 삼각형(triangles).
inline bool MakeSlabInfo(Allocator& allocator, bool box, bool triangles,
                         StaticMeshLoadInfo& info) noexcept {
    info.bounds.origin = Vec3d(SlabLength * 0.5, 0.0, 0.0);
    info.bounds.boxExtent = Vec3d(SlabLength * 0.5, SlabHalfWidth, SlabHalfHeight);
    info.bounds.sphereRadius = info.bounds.boxExtent.Length();
    info.sourceBounds = info.bounds;
    if (box) {
        BodyShapeElement element = BodyShapeElement::Box(info.bounds.boxExtent);
        element.center = info.bounds.origin;
        if (!info.collisionElements.TryPushBack(element)) {
            return false;
        }
    }

    if (!triangles) {
        return true;
    }

    auto made = SharedPtr<TriangleMeshData>::TryMake(allocator, allocator);
    if (!made) {
        return false;
    }

    TriangleMeshData& mesh = *made.Value();
    bool filled = true;
    for (uint32 column = 0; column <= SlabSegments; ++column) {
        const double x = SlabLength * column / SlabSegments;
        filled = filled && mesh.vertices.TryPushBack(Vec3d(x, -SlabHalfWidth, SlabHalfHeight)) &&
                 mesh.vertices.TryPushBack(Vec3d(x, SlabHalfWidth, SlabHalfHeight));
    }

    for (uint32 column = 0; column < SlabSegments; ++column) {
        // 위를 보는 순서다(Cross(b − a, c − a)가 +Z).
        const uint32 first = column * 2;
        const uint32 corners[] = {first, first + 2, first + 3, first, first + 3, first + 1};
        filled = filled && mesh.indices.TryAppend(Span<const uint32>(corners, 6));
    }

    info.triangles = Move(made.Value());
    return filled;
}

// 삼각형 count개의 모서리 UV다. 채널 둘이고 모서리마다 값이 다르다. 실패하면 비어 있다.
inline SharedPtr<const TriangleUvData> MakeCornerUvs(Allocator& allocator, uint32 count) noexcept {
    constexpr uint32 Channels = 2;
    auto made = SharedPtr<TriangleUvData>::TryMake(allocator, allocator);
    if (!made) {
        return {};
    }

    made.Value()->triangleCount = count;
    made.Value()->channelCount = Channels;
    for (uint32 index = 0; index < Channels * count * 3; ++index) {
        if (!made.Value()->uvs.TryPushBack(Vec2(static_cast<float>(index), 0.5f))) {
            return {};
        }
    }

    return SharedPtr<const TriangleUvData>(Move(made.Value()));
}

// 메시를 정하고 사본을 넣는다(로드 통지가 하는 일).
inline Result<void> ApplySlab(SplineMeshComponent& component, Allocator& allocator, bool box,
                              bool triangles, AssetId asset = SlabAsset) noexcept {
    SoftObjectRef<StaticMesh> reference(allocator);
    if (auto assigned = reference.TryAssign(asset, {}); !assigned) {
        return assigned;
    }

    if (auto set = component.SetStaticMesh(reference); !set) {
        return set;
    }

    StaticMeshLoadInfo info(allocator);
    if (!MakeSlabInfo(allocator, box, triangles, info)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return component.ApplyLoadedMeshInfo(asset, info);
}

// 100 cm 메시를 길이 1000 cm의 활로 늘이는 값이다. z(x) = 2000(A − A²)라 가운데(x = 500)가 500
// 높이다.
inline SplineMeshParams ArchParams() noexcept {
    SplineMeshParams params;
    params.endPos = Vec3d(1000.0, 0.0, 0.0);
    params.startTangent = Vec3d(1000.0, 0.0, 2000.0);
    params.endTangent = Vec3d(1000.0, 0.0, -2000.0);
    return params;
}

} // namespace rocks::test::spline_mesh_test_support
