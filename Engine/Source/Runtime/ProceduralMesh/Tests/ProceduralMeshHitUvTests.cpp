// 절차 메시 hit의 UV 시험이다(Docs/Design/PhysicsModule 14.11절).
#include "ProceduralMeshComponentTestSupport.h"

#include <Base/InitializerList.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Math/Vector2.h>
#include <Physics/PhysicsSettings.generated.h>
#include <Physics/PhysicsSettings.h>

namespace procedural_mesh_hit_uv_tests_file {

using namespace procedural_mesh_component_test_support;

constexpr float UvTolerance = 1.0e-3f;
constexpr Vec2 QuadUvs[] = {Vec2(0.0f, 0.0f), Vec2(1.0f, 0.0f), Vec2(1.0f, 1.0f), Vec2(0.0f, 1.0f)};
// 구간 0의 UV다. 구간을 잘못 고르면 드러난다.
constexpr Vec2 OtherUvs[] = {Vec2(9.0f, 9.0f), Vec2(9.0f, 9.0f), Vec2(9.0f, 9.0f),
                             Vec2(9.0f, 9.0f)};

// 물리 설정을 읽는 World의 설정 문맥이다.
struct UvSettings {
    explicit UvSettings(bool enabled) noexcept {
        ready =
            RegisterPhysicsTypes(config.registration).IsOk() &&
            config.Context().RegisterSettings<PhysicsSettings>().IsOk() &&
            config.Context()
                .AddLayerText(
                    config::ConfigLayer::Engine, "Engine.json5", "Engine", "<engine>",
                    enabled ? StringView(R"({ "Physics": { "supportUvFromHitResults": true } })")
                            : StringView(R"({ "Physics": {} })"))
                .IsOk() &&
            config.Context().Sync().IsOk();
    }

    test::config::ConfigFixture config;
    bool ready = false;
};

bool CreateUvQuad(MeshBench& bench, int32 index, const Quad& quad, Span<const Vec2> uvs,
                  bool collision) noexcept {
    return bench
        .Edit([&](ProceduralMeshComponent& mesh) noexcept {
            ProceduralMeshStreams streams = quad.Streams();
            streams.uvs[0] = uvs;
            return mesh.CreateMeshSection(index, streams, Span<const uint32>(QuadIndices),
                                          collision);
        })
        .IsOk();
}

TEST(ProceduralMeshHitUv_FollowsTheSetting) {
    for (const bool enabled : {false, true}) {
        UvSettings settings(enabled);
        REQUIRE(settings.ready);
        MeshBench bench(WorldKind::Game, {}, nullptr, &settings.config.Context());
        REQUIRE(bench.ready);
        REQUIRE(CreateUvQuad(bench, 0, Quad(0.0f, 10.0f), OtherUvs, false));
        REQUIRE(CreateUvQuad(bench, 1, Quad(200.0f, 20.0f), OtherUvs, true));
        REQUIRE(CreateUvQuad(bench, 2, Quad(400.0f, 30.0f), QuadUvs, true));
        const auto check = [&]() noexcept {
            // 두 삼각형의 점을 하나씩 본다.
            for (const Vec2 at : {Vec2(0.7f, 0.2f), Vec2(0.2f, 0.7f)}) {
                HitResult hit;
                REQUIRE(bench.Trace(400.0 + 100.0 * static_cast<double>(at.x),
                                    100.0 * static_cast<double>(at.y), hit, ComplexQuery()));
                auto uv = FindCollisionUv(*bench.world, hit, 0);
                if (!enabled) {
                    CHECK(!uv && uv.Error() == ErrorCode::NotFound);
                    continue;
                }

                REQUIRE(uv);
                CHECK(math::Abs(uv.Value().x - at.x) <= UvTolerance);
                CHECK(math::Abs(uv.Value().y - at.y) <= UvTolerance);
                // UE처럼 채널 0만 있다.
                CHECK(FindCollisionUv(*bench.world, hit, 1).Error() == ErrorCode::NotFound);
            }
        };
        check();
        // 정점만 옮겨도 UV는 남는다.
        REQUIRE(bench.MoveQuad(2, Quad(400.0f, 60.0f)));
        CHECK(bench.HitsAt(450.0, 40.0, 60.0, ComplexQuery()));
        check();
    }
}

// 등록하면서 만든 body에도 UV가 있다. 저장한 레벨과 프리팹은 구간을 가진 채 등록한다.
TEST(ProceduralMeshHitUv_SurvivesRegistration) {
    UvSettings settings(true);
    REQUIRE(settings.ready);
    MeshBench bench(WorldKind::Game, {}, nullptr, &settings.config.Context());
    REQUIRE(bench.ready);
    auto actor = bench.world->SpawnActorDeferred<Actor>();
    REQUIRE(actor);
    auto added = bench.world->AddComponent<ProceduralMeshComponent>(actor.Value());
    REQUIRE(added);
    bench.component = added.Value();
    CHECK(!bench.Of([](ProceduralMeshComponent& mesh) noexcept { return mesh.IsRegistered(); }));
    REQUIRE(CreateUvQuad(bench, 0, Quad(0.0f, 10.0f), QuadUvs, true));
    REQUIRE(bench.world->FinishSpawning(actor.Value()));
    HitResult hit;
    REQUIRE(bench.Trace(70.0, 20.0, hit, ComplexQuery()));
    auto uv = FindCollisionUv(*bench.world, hit, 0);
    REQUIRE(uv);
    CHECK(math::Abs(uv.Value().x - 0.7f) <= UvTolerance);
    CHECK(math::Abs(uv.Value().y - 0.2f) <= UvTolerance);
    // 스크립트를 지나 온 hit에는 body가 없다.
    hit.body = {};
    CHECK(FindCollisionUv(*bench.world, hit, 0).Error() == ErrorCode::InvalidArgument);
}

TEST(ProceduralMeshHitUv_NeedsAFace) {
    UvSettings settings(true);
    REQUIRE(settings.ready);
    MeshBench bench(WorldKind::Game, {}, nullptr, &settings.config.Context());
    REQUIRE(bench.ready);
    REQUIRE(CreateUvQuad(bench, 0, Quad(0.0f, 10.0f), QuadUvs, true));
    CHECK(FindCollisionUv(*bench.world, HitResult{}, 0).Error() == ErrorCode::InvalidArgument);
    QueryParams params = ComplexQuery();
    HitResult hit;
    REQUIRE(bench.Trace(50.0, 40.0, hit, params));
    CHECK(FindCollisionUv(*bench.world, hit, 0));
    REQUIRE(bench.Edit(
        [](ProceduralMeshComponent& mesh) noexcept { return mesh.ClearAllMeshSections(); }));
    CHECK(FindCollisionUv(*bench.world, hit, 0).Error() == ErrorCode::StaleHandle);
    params.returnFaceIndex = false;
    REQUIRE(CreateUvQuad(bench, 0, Quad(0.0f, 10.0f), QuadUvs, true));
    REQUIRE(bench.Trace(50.0, 40.0, hit, params));
    CHECK(FindCollisionUv(*bench.world, hit, 0).Error() == ErrorCode::InvalidArgument);
}

} // namespace procedural_mesh_hit_uv_tests_file
