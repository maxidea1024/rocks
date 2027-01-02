#include "ShaderReadinessTestSupport.h"
#include "TextureUseTestSupport.h"

#include <Base/InitializerList.h>
#include <RenderData/RenderTerrainDesc.h>
#include <TestSupport/Test.h>
#include <World/Terrain/RenderTerrainScene.h>
#include <WorldIntegration/Rendering/RenderComponentReadiness.h>

// 장면에 있지만 그리지 않는 렌더 대기와, 컴포넌트를 그릴 수 있는지의
// 답이다(Docs/Design/Hlod 6.3절).
namespace rocks::test {

namespace render_scene_standby_tests_file {

using namespace rocks::test::shader_readiness_test_support;
using namespace rocks::test::texture_use_test_support;

using State = RenderComponentReadinessState;

constexpr AssetId StandbyTexture{Guid{0x5253534200000000ull, 1}};
constexpr uint32 DrawingFlags = render::RenderInstanceVisible | render::RenderInstanceCastShadow |
                                render::RenderInstanceCastVolumetricTranslucentShadow |
                                render::RenderInstanceIndirectWhileHidden;

// 숨긴 메시 하나가 있는 장면이다. 그림자와 간접 조명을 숨어도 쓰게 켰다.
struct StandbyRig : TextureUseRig {
    bool Open() noexcept {
        FakeResources::Entry& material = resources.Ensure(MaterialAsset);
        material.state = MaterialRenderState::Ready;
        material.textures = textures;
        ObjectHandle actor;
        component = Begin() ? AddMesh(actor) : ObjectHandle{};
        return !component.IsNull() && Edit([](StaticMeshComponent& mesh) noexcept {
            mesh.SetVisibility(false);
            return true;
        });
    }

    template <class Function>
    bool Edit(Function&& function) noexcept {
        return IsTrue(world->With<StaticMeshComponent>(component, function));
    }

    bool Show(bool visible, bool standby) noexcept {
        return Edit([&](StaticMeshComponent& mesh) noexcept {
            mesh.SetRenderStandby(standby);
            mesh.SetVisibility(visible);
            return mesh.IsRenderStandby() == standby;
        });
    }

    RenderComponentReadiness Ask() noexcept {
        RenderComponentReadiness ready;
        CHECK(world->With<StaticMeshComponent>(component, [&](StaticMeshComponent& mesh) noexcept {
            ready = scene->ComponentReadiness(mesh);
        }));
        return ready;
    }

    AssetId textures[1] = {StandbyTexture};
    ObjectHandle component{};
};

} // namespace render_scene_standby_tests_file

using namespace render_scene_standby_tests_file;

// 대기를 켜고 숨김을 풀면 장면에 들지만 어느 pass도 그리지 않는다. 숨김을 푼 순간부터 기다리고,
// 필요한 텍스처까지 와야 끝난다. 대기를 끄면 텍스처를 더 기다리지 않고 다음 packet에 그린다.
TEST(WorldIntegration_RenderStandbyPreparesWithoutDrawing) {
    StandbyRig rig;
    REQUIRE((rig.Open() && rig.Step()));
    CHECK((rig.Ask().state == State::Excluded && rig.Ask().IsSettled()));

    rig.recorded.settled = false;
    REQUIRE(rig.Show(true, true));
    CHECK((rig.Ask().state == State::Waiting && !rig.Ask().IsSettled()));
    RenderSceneFrame frame;
    REQUIRE((rig.Frame(frame) && Changes(frame).adds.Size() == 1));
    CHECK((Changes(frame).adds[0].desc.flags & DrawingFlags) == 0);
    REQUIRE(Accept(rig));
    REQUIRE((rig.Step() && rig.Step() && rig.recorded.LiveCount() == 1));
    RenderComponentReadiness ready = rig.Ask();
    CHECK((ready.state == State::Drawn && ready.texturesPending && !ready.IsSettled()));
    rig.recorded.settled = true;
    CHECK(rig.Ask().IsSettled());

    rig.recorded.settled = false;
    REQUIRE((rig.Show(true, false) && rig.Frame(frame)));
    REQUIRE((Changes(frame).adds.Size() == 1 && Changes(frame).removes.Size() == 1));
    CHECK((Changes(frame).adds[0].desc.flags & render::RenderInstanceVisible) != 0);
    REQUIRE(Accept(rig));
    ready = rig.Ask();
    CHECK((ready.state == State::Drawn && !ready.texturesPending && ready.IsSettled()));
}

// 대기 중에 머티리얼이 바뀐 채 대기를 끄면, 화면에 없던 앞 모습으로 그릴 수 있다고 답하지 않는다.
// 새 머티리얼이 오면 텍스처를 기다리지 않고 바로 그린다.
TEST(WorldIntegration_RenderStandbyIsNotAnEarlierLook) {
    constexpr AssetId LateMaterial{Guid{0x5253534200000000ull, 2}};
    StandbyRig rig;
    REQUIRE((rig.Open() && rig.Show(true, true) && rig.Step() && rig.Step()));
    REQUIRE(rig.Ask().state == State::Drawn);

    rig.resources.Ensure(LateMaterial).state = MaterialRenderState::Loading;
    rig.recorded.settled = false;
    REQUIRE(rig.Edit([&](StaticMeshComponent& mesh) noexcept {
        SoftObjectRef<MaterialBase> material(rig.allocator);
        return material.TryAssign(LateMaterial, {}).IsOk() && mesh.SetMaterial(0, material).IsOk();
    }));
    REQUIRE((rig.Show(true, false) && rig.Step()));
    CHECK(rig.Ask().state == State::Waiting);
    // 이동은 플래그를 싣지 않는다. 렌더러의 행은 여전히 대기 중이다.
    REQUIRE(rig.Edit([](StaticMeshComponent& mesh) noexcept {
        return mesh.SetRelativeLocation(Vec3d(100.0, 0.0, 0.0)).IsOk();
    }));
    REQUIRE((rig.Step() && rig.Step()));
    CHECK(rig.Ask().state == State::Waiting);

    rig.resources.Ensure(LateMaterial).state = MaterialRenderState::Ready;
    rig.resources.Ensure(LateMaterial).textures = rig.textures;
    RenderSceneFrame frame;
    REQUIRE((rig.Frame(frame) && Changes(frame).adds.Size() == 1));
    CHECK((Changes(frame).adds[0].desc.flags & render::RenderInstanceVisible) != 0);
    REQUIRE(Accept(rig));
    CHECK(rig.Ask().state == State::Drawn);
}

// 셰이더를 기다리는 머티리얼로 바꿀 때 화면에 있던 물체는 앞 모습을 두고 기다린다. 대기하던 물체는
// 화면에 없었으므로 기본 머티리얼로라도 바로 나온다. 대기를 켠 물체의 앞 모습은 바로 사라진다.
TEST(WorldIntegration_RenderStandbyDoesNotHoldForShaders) {
    for (const bool before : {false, true}) {
        for (const bool after : {false, true}) {
            StandbyRig rig;
            ReadinessRig shaders;
            REQUIRE(shaders.ok);
            rig.resources.materialDesc.artifacts = shaders.desc.artifacts;
            rig.resources.materialDesc.formatArtifacts = shaders.desc.formatArtifacts;
            REQUIRE(shaders.host.AttachProvider(shaders.provider));
            REQUIRE(shaders.Publish(render::ProjectBundleSource::Provider, true));
            material::MaterialArtifact artifact(rig.allocator);
            for (uint8& value : artifact.shaderSetId.bytes) {
                value = ShaderWaitSetByte;
            }

            render::RenderMaterialDesc desc = rig.resources.materialDesc;
            desc.artifacts = Span<const material::MaterialArtifact>(&artifact, 1);
            rig.resources.Ensure(ShaderWaitMaterial).state = MaterialRenderState::Ready;
            rig.resources.Ensure(ShaderWaitMaterial).desc = &desc;
            REQUIRE(rig.Open());
            rig.connection->AttachShaderHost(&shaders.host);
            REQUIRE((rig.Show(true, before) && rig.Step() && rig.Step()));
            REQUIRE(rig.Ask().state == State::Drawn);

            REQUIRE(rig.Edit([&](StaticMeshComponent& mesh) noexcept {
                SoftObjectRef<MaterialBase> material(rig.allocator);
                return material.TryAssign(ShaderWaitMaterial, {}).IsOk() &&
                       mesh.SetMaterial(0, material).IsOk();
            }));
            REQUIRE(rig.Show(true, after));
            RenderSceneFrame frame;
            REQUIRE(rig.Frame(frame));
            const bool holds = !before && !after;
            CHECK(Changes(frame).adds.Size() == (holds ? 0u : 1u));
            CHECK(Changes(frame).removes.Size() == (holds ? 0u : 1u));
            REQUIRE(Accept(rig));
            CHECK(rig.Ask().state == (holds ? State::Drawn : State::Waiting));
            // 시험의 desc가 사라지기 전에 월드와 연결을 놓는다.
            rig.world.Reset();
            rig.connection->AttachShaderHost(nullptr);
            rig.connection.Reset();
        }
    }
}

// 숨김이 대기보다 앞선다. 숨은 그림자를 드리우는 것도 대기 중이면 장면에서 빠진다. 메시가 없거나
// 읽지 못한 것은 기다리지 않는다.
TEST(WorldIntegration_RenderStandbyYieldsToHidden) {
    StandbyRig rig;
    REQUIRE((rig.Open() && rig.Edit([](StaticMeshComponent& mesh) noexcept {
        mesh.SetCastShadow(true);
        mesh.SetCastHiddenShadow(true);
        return true;
    })));
    RenderSceneFrame frame;
    REQUIRE((rig.Frame(frame) && Changes(frame).adds.Size() == 1));
    CHECK((Changes(frame).adds[0].desc.flags & DrawingFlags) != 0);
    CHECK(rig.Ask().state == State::Excluded);
    REQUIRE((Accept(rig) && rig.Show(false, true) && rig.Frame(frame)));
    CHECK((Changes(frame).adds.IsEmpty() && Changes(frame).removes.Size() == 1));
    CHECK(rig.Ask().state == State::Excluded);
    REQUIRE(Accept(rig));

    rig.resources.meshFailed = true;
    REQUIRE((rig.Show(true, true) && rig.Step() && rig.Step()));
    CHECK((rig.Ask().state == State::Unavailable && rig.Ask().error != ErrorCode::None));
    REQUIRE((rig.Edit([&](StaticMeshComponent& mesh) noexcept {
        return mesh.SetStaticMesh(SoftObjectRef<StaticMesh>(rig.allocator)).IsOk();
    }) && rig.Step()));
    CHECK(rig.Ask().state == State::Excluded);
}

// 지형은 렌더러가 추가를 받아들여야 그릴 수 있다. 머티리얼을 바꾸는 동안에는 앞 값으로 그린다.
TEST(WorldIntegration_TerrainReadinessFollowsTheRenderer) {
    constexpr AssetId NextGround{Guid{0x5253534200000000ull, 3}};
    SceneRig rig;
    REQUIRE(rig.Begin());
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Loading;
    RenderTerrainScene* const terrain = rig.world->GetRenderTerrainScene();
    const uint8 pixels[4 * 4 * 4] = {};
    auto heightmap = terrain->AddTexture(render::TerrainTextureDesc{4, 4, 1}, pixels);
    REQUIRE(heightmap);
    const uint8 lods[1] = {0};
    render::TerrainRenderDesc desc;
    desc.componentSizeQuads = 3;
    desc.subsectionSizeQuads = 3;
    desc.bounds.boxExtent = Vec3d(150.0, 150.0, 10.0);
    desc.bounds.sphereRadius = 220.0;
    desc.heightmap = render::RenderTextureRef{heightmap.Value()};
    desc.lodToMaterial = lods;
    desc.lastLodIndex = 0;
    const SceneMaterialRef first[1] = {SceneMaterialRef(MaterialAsset)};
    auto added = terrain->AddComponent(ObjectHandle{}, desc, first);
    REQUIRE(added);
    const auto step = [&](bool accepted) noexcept {
        RenderSceneFrame frame;
        const bool built = rig.Frame(frame);
        rig.connection->Commit(accepted);
        return built && rig.Settle();
    };
    const auto state = [&]() noexcept { return rig.scene->TerrainReadiness(added.Value()).state; };
    REQUIRE(step(true));
    CHECK(state() == State::Waiting);
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    REQUIRE(step(false));
    CHECK(state() == State::Waiting);
    REQUIRE(step(true));
    CHECK(state() == State::Drawn);

    rig.resources.Ensure(NextGround).state = MaterialRenderState::Loading;
    const SceneMaterialRef next[1] = {SceneMaterialRef(NextGround)};
    REQUIRE((terrain->UpdateComponent(added.Value(), desc, next) && step(true)));
    CHECK(state() == State::Drawn);
    terrain->RemoveComponent(added.Value());
    CHECK(state() == State::Waiting);
}

} // namespace rocks::test
