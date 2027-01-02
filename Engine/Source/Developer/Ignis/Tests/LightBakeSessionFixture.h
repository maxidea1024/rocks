#pragma once

#include "AdoptLevelCopy.h"
#include "BakePublishFixture.h"

#include <Core/FileRead.h>
#include <Ignis/LightBakeSession.h>
#include <LevelAssetsEditor/SavedInstanceSourceRegistry.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Platform/Thread.h>

namespace rocks::light_bake_session_test {

using namespace rocks::bake_publish_test;
using namespace rocks::ignis_extract_test;

// 짧게 끝나도록 texel을 줄인다.
constexpr int32 SessionLightmapResolution = 8;
constexpr uint32 SessionThreads = 2;
constexpr int32 SessionMemoryMiB = 1024;
constexpr double SubLevelOffset = 5000.0;

// 저장한 Level 둘(Main·Sub — 각각 Cornell box)이 열린 편집 World와 그 프로젝트다. worker는 진짜
// IgnisWorker 프로세스다.
//
// 예:
//   SessionScene scene("LightBakeSession");
//   REQUIRE(scene.ready);
//   LightBakeSession session;
//   REQUIRE(session.Start(scene.GetWorld(), scene.Request()));
//   REQUIRE(scene.Finish(session));
struct SessionScene {
    // subsystems는 편집 World의 것이다. 이 객체보다 오래 산다.
    explicit SessionScene(const char* tag, Span<const WorldSubsystemType> subsystems = {}) noexcept
        : project(env, tag), registered(RegisterWorldIntegrationTypes(env.modules).IsOk() &&
                                        RegisterTerrainTypes(env.modules).IsOk() &&
                                        RegisterMaterialTypes(env.modules).IsOk()),
          service(env.allocator, project.layout, project.Config(env)), target(env, 1, subsystems),
          profile(env.allocator), savedInstances(env.allocator) {
        ready = project.ready && registered && service.Initialize().IsOk() && target.Ready() &&
                profile.id.TryAssign(HostProfileId).IsOk() &&
                BuildTestShaderProfile(env.allocator, profile, facts) &&
                MakeCornellMaterials(service.Packages()) && BuildLevels();
    }

    World& GetWorld() noexcept {
        return *target.world;
    }

    bool BuildLevels() noexcept {
        auto made = MakeCornellBoxMesh(service.Packages(), Seed);
        if (!made) {
            return false;
        }

        mesh = made.Value();
        CornellBoxOptions options;
        mainLevel = BuildLevel(2, options, FixedId(MainLevelId), true);
        options.guidSeed = OtherSeed;
        options.center = Vec3d(SubLevelOffset, 0.0, 0.0);
        subLevel = BuildLevel(3, options, FixedId(SubLevelId), false);
        return !mainLevel.IsNull() && !subLevel.IsNull() &&
               EditSettings([](WorldSettings& settings) noexcept {
                   settings.lightBakeSettings.giSamples = 1;
               });
    }

    ObjectHandle BuildLevel(uint64 context, const CornellBoxOptions& options, AssetId asset,
                            bool isMain) noexcept {
        TestWorld author(env, context);
        if (!author.Ready()) {
            return {};
        }

        auto box = BuildCornellBox(*author.world, author.level, mesh, Materials, options);
        if (!box) {
            return {};
        }

        for (usize part = 0; part < CornellInstances; ++part) {
            auto edited = author.world->With<StaticMeshComponent>(
                box.Value().meshes[part], [](StaticMeshComponent& component) noexcept {
                    return component.SetOverriddenLightMapRes(SessionLightmapResolution);
                });
            if (!edited) {
                return {};
            }
        }

        return AdoptCopy(env, author, GetWorld(), asset, Guid{}, isMain);
    }

    template <class Fn>
    bool EditSettings(Fn&& fn) noexcept {
        return static_cast<bool>(GetWorld().WithWorldSettings<WorldSettings>(fn));
    }

    // level의 메시 하나의 라이트맵 해상도를 바꾼다.
    bool EditFirstMesh(ObjectHandle level, int32 resolution) noexcept {
        return static_cast<bool>(GetWorld().With<StaticMeshComponent>(
            FindFirstMesh(level), [&](StaticMeshComponent& component) noexcept {
                return component.SetOverriddenLightMapRes(resolution);
            }));
    }

    // level의 메시 하나를 편집 경로(Inspector와 같다)로 옮긴다. 변환 전파는 World에 미뤄진다.
    bool MoveFirstMesh(ObjectHandle level, double x) noexcept {
        World& world = GetWorld();
        auto type = env.types.Acquire(ObjectTypeIdOf<SceneComponent>());
        PropertyPathBuffer path;
        if (!type ||
            !ParsePropertyPath(type.Value(), StringView("relativeTransform.translation.x"), path)) {
            return false;
        }

        FieldValue value(env.allocator);
        value.kind = ValueKind::Float64;
        value.float64 = x;
        const ObjectHandle targets[] = {FindFirstMesh(level)};
        auto edited = EditField(world.Objects(), world.Access(), targets, path.View(), value,
                                EditChangeKind::Committed, EditOrigin::User);
        return edited && edited.Value().written == 1;
    }

    // level에서 처음 찾은 정적 메시 컴포넌트다(없으면 null).
    ObjectHandle FindFirstMesh(ObjectHandle level) noexcept {
        World& world = GetWorld();
        ObjectHandle found{};
        world.ForEachActor([&](ObjectHandle actor) noexcept {
            auto owner = world.GetActorLevel(actor);
            if (!found.IsNull() || !owner || !(owner.Value() == level)) {
                return;
            }

            ObjectHandle root{};
            (void)world.With<Actor>(actor,
                                    [&](Actor& value) noexcept { root = value.RootComponent(); });
            if (world.With<StaticMeshComponent>(root, [](StaticMeshComponent&) noexcept {})) {
                found = root;
            }
        });
        return found;
    }

    // Main만 굽는 요청이다. 이 객체를 가리킨다.
    LightBakeRequest Request() noexcept {
        LightBakeRequest request;
        request.buildLevels = Span<const ObjectHandle>(&mainLevel, 1);
        request.assets = &service;
        request.lock = &project.lock;
        request.intermediateDirectory = project.layout.IntermediateDirectory();
        request.profile = &profile;
        request.formats = Span<const shader::ShaderFormatFacts>(&facts, 1);
        request.savedInstances = &savedInstances;
        request.overrides.disableDenoise = true;
        request.overrides.cpuMemoryBudgetMiB = SessionMemoryMiB;
        request.threads = SessionThreads;
        // CPU가 모자라 worker가 느린 것은 실패가 아니다.
        request.stallLimitMilliseconds = 0;
        return request;
    }

    // Main과 Sub를 굽는 요청이다.
    LightBakeRequest BothRequest() noexcept {
        both[0] = mainLevel;
        both[1] = subLevel;
        LightBakeRequest request = Request();
        request.buildLevels = Span<const ObjectHandle>(both);
        return request;
    }

    // state가 되거나 끝날 때까지 부른다. 그 상태가 되었으면 참이다.
    bool PumpUntil(LightBakeSession& session, LightBakeState state) noexcept {
        while (session.IsRunning() && session.State() != state) {
            if (!session.Update(&GetWorld())) {
                return false;
            }

            platform::SleepFor(1);
        }

        return session.State() == state;
    }

    // 끝까지 부르고 결과를 돌려준다.
    LightBakeResult Finish(LightBakeSession& session) noexcept {
        CHECK(PumpUntil(session, LightBakeState::Finished));
        PrintProblems(session.Outcome());
        return session.Outcome().result;
    }

    static void PrintProblems(const LightBakeOutcome& outcome) noexcept {
        for (const BakeDiagnostic& diagnostic : outcome.diagnostics) {
            if (diagnostic.severity == IgnisDiagnosticSeverity::Error) {
                printf("  error IGN%03u detail %llu\n", static_cast<uint32>(diagnostic.code),
                       static_cast<unsigned long long>(diagnostic.detail));
            }
        }
    }

    // 남아 있는 중간 결과의 수다.
    usize IntermediateCount() noexcept {
        Array<String> names(env.allocator);
        bool exists = false;
        auto path = TryFormat(env.allocator, "{}/Ignis/{}", project.layout.IntermediateDirectory(),
                              FixedId(MainLevelId).value);
        CHECK(path);
        CHECK(ListDirectoryFolders(platform::PhysicalFileSystem(), path.Value().View(), names,
                                   exists));
        return names.Size();
    }

    AssetId LightingOf(ObjectHandle level) noexcept {
        auto data = GetWorld().GetLevelLightingData(level);
        CHECK(data);
        return data ? data.Value() : AssetId{};
    }

    AssetEnv env;
    PublishScene project;
    bool registered = false;
    AssetService service;
    TestWorld target;
    TargetProfile profile;
    shader::ShaderFormatFacts facts;
    SavedInstanceSourceRegistry savedInstances;
    AssetId mesh;
    ObjectHandle mainLevel{};
    ObjectHandle subLevel{};
    ObjectHandle both[2] = {};
    bool ready = false;
};

} // namespace rocks::light_bake_session_test
