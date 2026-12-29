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
#include <Physics/PhysicsSettings.generated.h>
#include <Physics/PhysicsSettings.h>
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
inline constexpr float UvTolerance = 1.0e-3f;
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

// 판의 UV 층 둘을 정점마다 채운다: 층 0은 (x, y) / 200 × scale, 층 1은 (y, x) / 200이다.
inline Result<void> SetSlabUvs(DynamicMesh& mesh, float scale) noexcept {
    MeshAttributes& attributes = mesh.Attributes();
    if (auto resized = attributes.SetUvLayerCount(2); !resized) {
        return resized;
    }

    for (uint32 layer = 0; layer < 2; ++layer) {
        MeshUvOverlay& uvs = *attributes.UvLayer(layer);
        if (auto created = uvs.CreatePerVertex(); !created) {
            return created;
        }

        for (const uint32 element : uvs.Elements()) {
            const Vec3 at(mesh.Position(uvs.ElementVertex(element)) / (2.0 * SlabCell));
            const Vec2 uv = layer == 0 ? Vec2(at.x * scale, at.y * scale) : Vec2(at.y, at.x);
            CHECK(uvs.SetValue(element, uv) == MeshEditStatus::Ok);
        }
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
                            WorkerScheduler* scheduler = nullptr, bool hitUvs = false) noexcept
        : types(allocator), modules(types, allocator) {
        if (!RegisterDynamicMeshFrameworkTypes(modules) || (hitUvs && !SupportHitUvs()) ||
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

    // place는 SlabPoints의 자리다. 맞지 않았으면 InvalidArgument다.
    Result<Vec2> UvAt(uint32 place, uint32 channel) noexcept {
        HitResult hit;
        (void)Trace(SlabPoints[place][0], SlabPoints[place][1], hit, true);
        return FindCollisionUv(*world, hit, channel);
    }

    // 네 삼각형에서 두 층의 UV가 SetSlabUvs(scale)로 채운 것과 같은지다.
    bool HasSlabUvs(float scale) noexcept {
        for (uint32 place = 0; place < 4; ++place) {
            const auto x = static_cast<float>(SlabPoints[place][0] / (2.0 * SlabCell));
            const auto y = static_cast<float>(SlabPoints[place][1] / (2.0 * SlabCell));
            if (!IsNear(UvAt(place, 0), Vec2(x * scale, y * scale)) ||
                !IsNear(UvAt(place, 1), Vec2(y, x))) {
                return false;
            }
        }

        return true;
    }

    // UV가 없는 메시인지다.
    bool HasNoUvs() noexcept {
        return UvAt(0, 0).Error() == ErrorCode::NotFound;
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

    static bool IsNear(const Result<Vec2>& uv, const Vec2& expected) noexcept {
        return uv && math::Abs(uv.Value().x - expected.x) <= UvTolerance &&
               math::Abs(uv.Value().y - expected.y) <= UvTolerance;
    }

    // 물리 설정이 hit의 UV를 켠다.
    bool SupportHitUvs() noexcept {
        return RegisterPhysicsTypes(settings.registration).IsOk() &&
               settings.Context().RegisterSettings<PhysicsSettings>().IsOk() &&
               settings.Context()
                   .AddLayerText(config::ConfigLayer::Engine, "Engine.json5", "Engine", "<engine>",
                                 R"({ "Physics": { "supportUvFromHitResults": true } })")
                   .IsOk();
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
