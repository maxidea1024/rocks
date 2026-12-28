#pragma once

// 편집 메시의 충돌 시험이 함께 쓰는 틀이다(Docs/Design/DynamicMesh 6.7절): 물리가 있는 World와
// 삼각형 넷인 판.
#include "../Private/DynamicMeshConfig.h"
#include "MeshConversionTestSupport.h"

#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <DynamicMeshFramework/DynamicMeshComponent.generated.h>
#include <DynamicMeshFramework/DynamicMeshComponent.h>
#include <DynamicMeshFramework/DynamicMeshFrameworkModule.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/WorldCollision.h>
#include <World/World.h>

namespace dynamic_mesh_collision_test {

using namespace rocks;
using namespace rocks::mesh_conversion_test;

inline constexpr double StepSeconds = 1.0 / 60.0;
inline constexpr double TraceReach = 1000.0;
inline constexpr double HeightTolerance = 0.05;
inline constexpr double SlabHeight = 10.0;
inline constexpr double SlabCell = 100.0;

// BuildSlab의 삼각형 i 안에 있는 점이다.
inline constexpr double SlabPoints[4][2] = {
    {20.0, 20.0}, {80.0, 80.0}, {120.0, 20.0}, {180.0, 80.0}};

// x 0–200, y 0–100, z = SlabHeight인 판이다. 정점은 여섯이고, x와 y가 커지는 차례다.
inline Result<void> BuildSlab(DynamicMesh& mesh) noexcept {
    BuildGrid(mesh, 2, 1);
    for (const uint32 vertex : mesh.Vertices()) {
        const Vec3d at = mesh.Position(vertex);
        CHECK(mesh.SetPosition(vertex, Vec3d(at.x * SlabCell, at.y * SlabCell, SlabHeight)) ==
              MeshEditStatus::Ok);
    }

    return Result<void>::Success();
}

inline Result<void> RaiseAll(DynamicMesh& mesh, double height) noexcept {
    for (const uint32 vertex : mesh.Vertices()) {
        const Vec3d at = mesh.Position(vertex);
        CHECK(mesh.SetPosition(vertex, Vec3d(at.x, at.y, height)) == MeshEditStatus::Ok);
    }

    return Result<void>::Success();
}

class LevelCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        warnings += event.level == LogLevel::Warning ? 1 : 0;
        errors += event.level == LogLevel::Error ? 1 : 0;
        return Result<void>::Success();
    }

    uint32 warnings = 0;
    uint32 errors = 0;
};

// Warning과 Error의 수를 센다.
class LogCounts {
public:
    LogCounts() noexcept : logs_(allocator_, Config()), installed_(logs_) {
        ready = logs_.Start().IsOk() && logs_.AddSink(counter_).IsOk();
    }

    uint32 Warnings() noexcept {
        (void)logs_.Pump();
        return counter_.warnings;
    }

    uint32 Errors() noexcept {
        (void)logs_.Pump();
        return counter_.errors;
    }

    bool ready = false;

private:
    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        return config;
    }

    LevelCounter counter_;
    SystemAllocator allocator_;
    LogSystem logs_;
    LogInstallScope installed_;
};

// 물리가 있는 게임 World와 원점의 편집 메시 하나다. 아무것도 켜지 않은 컴포넌트에서 시작한다.
//
// 사용 예:
//   CollisionBench bench;
//   REQUIRE(bench.ready && bench.UseTriangles() && bench.EditMesh(&BuildSlab));
//   CHECK(bench.HitsAt(20.0, 20.0, SlabHeight));
struct CollisionBench {
    explicit CollisionBench(Span<const WorldSubsystemType> extraSubsystems = {},
                            WorkerScheduler* scheduler = nullptr) noexcept
        : types(allocator), modules(types, allocator) {
        if (!RegisterDynamicMeshFrameworkTypes(modules) ||
            !detail::RegisterDynamicMeshConfig(settings.Context()) || !settings.Context().Sync()) {
            return;
        }

        Array<WorldSubsystemType> subsystems(allocator);
        if (!subsystems.TryPushBack(PhysicsWorldSubsystem::Type()) ||
            !subsystems.TryAppend(extraSubsystems)) {
            return;
        }

        WorldDesc desc;
        desc.name = "DynamicMeshCollisionTests";
        desc.context = {0x44594e43, 1};
        desc.timeStep = {StepSeconds, 0.25, 8};
        desc.kind = WorldKind::Game;
        desc.subsystems = subsystems.View();
        desc.settings = &settings.Context();
        desc.objects.names = &settings.names;
        desc.gcScheduler = scheduler;
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!made || !made.Value()->Initialize()) {
            return;
        }

        world = Move(made.Value());
        if (!world->BeginPlay()) {
            return;
        }

        auto actor = world->SpawnActor<Actor>();
        auto added = actor ? world->AddComponent<DynamicMeshComponent>(actor.Value())
                           : Result<ObjectHandle>::Failure(actor.Error());
        if (added) {
            component = added.Value();
            ready = true;
        }
    }

    ~CollisionBench() noexcept {
        if (world) {
            CHECK(world->Shutdown());
        }
    }

    template <class Change>
    Result<void> Edit(Change&& change) noexcept {
        return world->With<DynamicMeshComponent>(component, change);
    }

    // 실패하지 않는 setter를 부른다.
    template <class Change>
    void Set(Change&& change) noexcept {
        CHECK(world->With<DynamicMeshComponent>(
            component, [&](DynamicMeshComponent& mesh) noexcept { change(mesh); }));
    }

    template <class Change>
    Result<void> EditMesh(Change&& change) noexcept {
        return Edit([&](DynamicMeshComponent& mesh) noexcept { return mesh.EditMesh(change); });
    }

    bool Block() noexcept {
        return Edit([](DynamicMeshComponent& mesh) noexcept {
                   return mesh.SetCollisionProfileName("BlockAll");
               })
            .IsOk();
    }

    // 모든 질의가 메시의 삼각형을 본다.
    bool UseTriangles() noexcept {
        Set([](DynamicMeshComponent& mesh) noexcept { mesh.SetComplexAsSimpleCollision(true); });
        return Block();
    }

    bool Trace(double x, double y, HitResult& hit, bool complex = false,
               bool fromBelow = false) noexcept {
        QueryParams params;
        params.traceComplex = complex;
        params.returnFaceIndex = true;
        const double top = fromBelow ? -TraceReach : TraceReach;
        return LineTraceFirst(*world, Vec3d(x, y, top), Vec3d(x, y, -top),
                              QueryFilter::ByChannel(CollisionChannel::Visibility), params, hit) &&
               hit.component == component;
    }

    bool HitsAt(double x, double y, double z, bool complex = false) noexcept {
        HitResult hit;
        return Trace(x, y, hit, complex) && math::Abs(hit.impactPoint.z - z) <= HeightTolerance;
    }

    bool Misses(double x, double y, bool complex = false) noexcept {
        HitResult hit;
        return !Trace(x, y, hit, complex);
    }

    // SlabPoints[place]에서 맞은 면의 삼각형 번호다. 맞지 않았으면 -2다.
    int32 TriangleAt(uint32 place) noexcept {
        HitResult hit;
        if (!Trace(SlabPoints[place][0], SlabPoints[place][1], hit, true)) {
            return -2;
        }

        int32 triangle = -2;
        Set([&](DynamicMeshComponent& mesh) noexcept {
            triangle = mesh.TriangleFromCollisionFace(hit.faceIndex);
        });
        return triangle;
    }

    bool Command(StringView line) noexcept {
        // 모르는 이름과 거부한 값도 성공으로 돌아온다.
        const auto executed = settings.Context().ExecuteConsoleLine(line, nullptr);
        return executed &&
               (executed.Value() == config::ConsoleLineResult::Queued ||
                executed.Value() == config::ConsoleLineResult::CommandQueued) &&
               settings.Context().Sync().IsOk();
    }

    bool Step(int count) noexcept {
        for (int index = 0; index < count; ++index) {
            if (!world->Tick(StepSeconds)) {
                return false;
            }
        }

        return true;
    }

    SystemAllocator allocator;
    rocks::test::config::ConfigFixture settings;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
    ObjectHandle component;
    bool ready = false;
};

} // namespace dynamic_mesh_collision_test
