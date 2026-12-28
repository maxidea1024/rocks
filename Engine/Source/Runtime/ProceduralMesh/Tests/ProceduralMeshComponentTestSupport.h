#pragma once

// 절차 메시 컴포넌트 시험의 공용 틀이다(Docs/Design/DynamicMesh 4.8절): 물리가 있는 World와
// 컴포넌트 하나, 수평 사각형 구간.
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <ProceduralMesh/ProceduralMeshComponent.generated.h>
#include <ProceduralMesh/ProceduralMeshComponent.h>
#include <ProceduralMesh/ProceduralMeshModule.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/WorldCollision.h>
#include <World/World.h>

namespace procedural_mesh_component_test_support {

using namespace rocks;

inline constexpr double StepSeconds = 1.0 / 60.0;
inline constexpr double TraceReach = 1000.0;
inline constexpr double HeightTolerance = 0.05;

// z 높이의 수평 사각형이다: x ∈ [left, left + size], y ∈ [0, size].
struct Quad {
    Quad(float left, float z, float size = 100.0f) noexcept
        : positions{Vec3(left, 0.0f, z), Vec3(left + size, 0.0f, z), Vec3(left + size, size, z),
                    Vec3(left, size, z)} {
    }

    ProceduralMeshStreams Streams() const noexcept {
        ProceduralMeshStreams streams;
        streams.positions = Span<const Vec3>(positions);
        return streams;
    }

    Vec3 positions[4];
};

inline constexpr uint32 QuadIndices[] = {0, 2, 1, 0, 3, 2};

// 반 크기 half인 상자의 꼭짓점 여덟이다.
struct BoxPoints {
    explicit BoxPoints(float half) noexcept {
        for (uint32 corner = 0; corner < 8; ++corner) {
            points[corner] =
                Vec3((corner & 1u) != 0 ? half : -half, (corner & 2u) != 0 ? half : -half,
                     (corner & 4u) != 0 ? half : -half);
        }
    }

    Span<const Vec3> View() const noexcept {
        return Span<const Vec3>(points);
    }

    Vec3 points[8];
};

inline bool AppendConvex(Array<ProceduralCollisionConvex>& convexes,
                         Span<const Vec3> points) noexcept {
    ProceduralCollisionConvex convex(convexes.GetAllocator());
    return convex.points.TryAppend(points) && convexes.TryPushBack(Move(convex));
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
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    LevelCounter counter_;
    SystemAllocator allocator_;
    LogSystem logs_;
    LogInstallScope installed_;
};

// 물리가 있는 World와 원점의 절차 메시 컴포넌트 하나다.
//
// 사용 예:
//   MeshBench bench;
//   REQUIRE(bench.ready);
//   REQUIRE(bench.CreateQuad(0, Quad(0.0f, 10.0f)));
//   CHECK(bench.HitsAt(50.0, 40.0, 10.0));
struct MeshBench {
    explicit MeshBench(WorldKind kind = WorldKind::Game,
                       Span<const WorldSubsystemType> extraSubsystems = {},
                       WorkerScheduler* scheduler = nullptr,
                       config::ConfigContext* settings = nullptr) noexcept
        : types(allocator), modules(types, allocator) {
        if (!RegisterProceduralMeshTypes(modules)) {
            return;
        }

        Array<WorldSubsystemType> subsystems(allocator);
        if (!subsystems.TryPushBack(PhysicsWorldSubsystem::Type()) ||
            !subsystems.TryAppend(extraSubsystems)) {
            return;
        }

        WorldDesc desc;
        desc.name = "ProceduralMeshComponentTests";
        desc.context = {0x50524f43, 1};
        desc.timeStep = {StepSeconds, 0.25, 8};
        desc.kind = kind;
        desc.subsystems = subsystems.View();
        desc.gcScheduler = scheduler;
        desc.settings = settings;
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!made || !made.Value()->Initialize()) {
            return;
        }

        world = Move(made.Value());
        if (kind == WorldKind::Game && !world->BeginPlay()) {
            return;
        }

        component = Add();
        ready = !component.IsNull();
    }

    ~MeshBench() noexcept {
        if (world) {
            CHECK(world->Shutdown());
        }
    }

    // 새 Actor에 컴포넌트를 더한다. 실패하면 빈 handle이다.
    ObjectHandle Add() noexcept {
        auto made = world->SpawnActor<Actor>();
        if (!made) {
            return {};
        }

        actor = made.Value();
        auto added = world->AddComponent<ProceduralMeshComponent>(actor);
        return added ? added.Value() : ObjectHandle{};
    }

    // change(mesh)를 부르고 그 결과를 준다.
    template <class Change>
    Result<void> Edit(Change&& change) noexcept {
        return world->With<ProceduralMeshComponent>(component, change);
    }

    // read(mesh)의 값이다.
    template <class Read>
    auto Of(Read&& read) noexcept {
        using Value = decltype(read(*static_cast<ProceduralMeshComponent*>(nullptr)));
        Value value{};
        CHECK(world->With<ProceduralMeshComponent>(
            component, [&](ProceduralMeshComponent& mesh) noexcept { value = read(mesh); }));
        return value;
    }

    Result<void> CreateQuad(int32 index, const Quad& quad, bool collision = true) noexcept {
        return Edit([&](ProceduralMeshComponent& mesh) noexcept {
            return mesh.CreateMeshSection(index, quad.Streams(), Span<const uint32>(QuadIndices),
                                          collision);
        });
    }

    Result<void> MoveQuad(int32 index, const Quad& quad) noexcept {
        return Edit([&](ProceduralMeshComponent& mesh) noexcept {
            return mesh.UpdateMeshSection(index, quad.Streams());
        });
    }

    // (x, y)에서 아래로 쏜 광선이 이 컴포넌트를 맞혔는지다.
    bool Trace(double x, double y, HitResult& hit, const QueryParams& params = {},
               bool fromBelow = false) noexcept {
        const double top = fromBelow ? -TraceReach : TraceReach;
        return LineTraceFirst(*world, Vec3d(x, y, top), Vec3d(x, y, -top),
                              QueryFilter::ByChannel(CollisionChannel::Visibility), params, hit) &&
               hit.component == component;
    }

    bool HitsAt(double x, double y, double z, const QueryParams& params = {}) noexcept {
        HitResult hit;
        return Trace(x, y, hit, params) && math::Abs(hit.impactPoint.z - z) <= HeightTolerance;
    }

    bool Misses(double x, double y, const QueryParams& params = {}) noexcept {
        HitResult hit;
        return !Trace(x, y, hit, params);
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
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
    ObjectHandle actor;
    ObjectHandle component;
    bool ready = false;
};

inline Result<void> AddBoxConvex(MeshBench& bench, float half) noexcept {
    const BoxPoints box(half);
    return bench.Edit([&](ProceduralMeshComponent& mesh) noexcept {
        return mesh.AddCollisionConvexMesh(box.View());
    });
}

inline bool HasBody(MeshBench& bench) noexcept {
    return bench.Of(
        [](ProceduralMeshComponent& mesh) noexcept { return !mesh.BodyHandle().IsNull(); });
}

inline QueryParams ComplexQuery() noexcept {
    QueryParams params;
    params.traceComplex = true;
    params.returnFaceIndex = true;
    return params;
}

} // namespace procedural_mesh_component_test_support
