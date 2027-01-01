#include "RenderSceneTestSupport.h"
#include "ShaderReadinessTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/FrameArena.h>
#include <Material/EngineMaterialIds.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialFormatArtifact.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderBase/ShaderSet.h>
#include <ShaderCore/ShaderLibrary.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Rendering/RenderSceneShaderReadiness.h>

// 장면 연결의 원천 모드 셰이더 묶음 판정 시험이다(Docs/Design/MaterialSystem 11.6절 MDS-3c).
namespace rocks::test {

namespace render_scene_shader_readiness_tests_file {

using namespace rocks::test::render_scene_test_support;
using namespace rocks::test::shader_readiness_test_support;

constexpr const char* OtherFormat = "VULKAN_SPIRV";

} // namespace render_scene_shader_readiness_tests_file

using namespace render_scene_shader_readiness_tests_file;

// 호스트가 없거나 쿠킹 게시면 원천 모드가 아니고, None은 공급자만 있을 때만 기다린다.
TEST(WorldIntegration_RenderSceneShaderReadinessSourceMode) {
    ReadinessRig rig;
    REQUIRE(rig.ok);
    CHECK(JudgeMaterialShaderReadiness(nullptr, &rig.desc) ==
          RenderSceneShaderReadiness::NotSource);
    // 공급자·쿠킹 원천 둘 다 없는 None은 지금 규칙이다.
    CHECK(rig.Judge() == RenderSceneShaderReadiness::NotSource);
    REQUIRE(rig.host.AttachProvider(rig.provider));
    CHECK(rig.Judge() == RenderSceneShaderReadiness::Waiting);
    CHECK(rig.Judge(false) == RenderSceneShaderReadiness::Waiting);
    REQUIRE(rig.host.AttachCookedLibraries(rig.cooked));
    CHECK(rig.Judge() == RenderSceneShaderReadiness::NotSource);
    // 쿠킹 게시는 묶음 목록과 상관없이 지금 규칙이다.
    REQUIRE(rig.Publish(render::ProjectBundleSource::Cooked, false));
    CHECK(rig.Judge() == RenderSceneShaderReadiness::NotSource);
    CHECK(rig.provider.queries == 0);
}

// 게시가 Provider면 기본 묶음이 목록에 들어올 때 Ready이고, 그 전에는 공급자 상태로 가른다.
TEST(WorldIntegration_RenderSceneShaderReadinessProvider) {
    ReadinessRig rig;
    REQUIRE(rig.ok);
    REQUIRE(rig.host.AttachProvider(rig.provider));
    REQUIRE(rig.Publish(render::ProjectBundleSource::Provider, false));
    // 기본 머티리얼 자원을 기다리는 동안은 공급자를 묻지 않는다.
    CHECK(rig.Judge(false) == RenderSceneShaderReadiness::Waiting);
    CHECK(rig.provider.queries == 0);
    rig.provider.provision = render::MaterialBundleProvision::Pending;
    CHECK(rig.Judge() == RenderSceneShaderReadiness::Waiting);
    CHECK(rig.provider.lastBundle == rig.bundle && rig.provider.lastFormatMatches);
    rig.provider.provision = render::MaterialBundleProvision::Ready;
    CHECK(rig.Judge() == RenderSceneShaderReadiness::Waiting);
    rig.provider.provision = render::MaterialBundleProvision::Failed;
    CHECK(rig.Judge() == RenderSceneShaderReadiness::ProviderFailed);
    rig.provider.provision = render::MaterialBundleProvision::Unknown;
    CHECK(rig.Judge() == RenderSceneShaderReadiness::ProviderUnknown);
    // 공급자가 떨어졌으면 Unknown과 같다.
    rig.host.DetachProvider(rig.provider);
    CHECK(rig.Judge() == RenderSceneShaderReadiness::ProviderUnknown);
    REQUIRE(rig.host.AttachProvider(rig.provider));
    const uint32 before = rig.provider.queries;
    REQUIRE(rig.Publish(render::ProjectBundleSource::Provider, true));
    CHECK(rig.Judge() == RenderSceneShaderReadiness::Ready);
    // 게시된 묶음은 공급자를 묻지 않는다.
    CHECK(rig.provider.queries == before);
    CHECK(IsRenderSceneShaderFatal(RenderSceneShaderReadiness::ProviderFailed));
    CHECK(!IsRenderSceneShaderFatal(RenderSceneShaderReadiness::Waiting));
    CHECK(StringView(RenderSceneShaderReadinessName(RenderSceneShaderReadiness::NoArtifact)) ==
          StringView("NoArtifact"));
}

// 게시 형식에 맞는 artifact가 없으면 NoArtifact다(품질 None 항목만 본다).
TEST(WorldIntegration_RenderSceneShaderReadinessNoArtifact) {
    ReadinessRig rig;
    REQUIRE(rig.ok);
    REQUIRE(rig.formatArtifact.formatId.TryAssign(StringView(OtherFormat)));
    REQUIRE(rig.host.AttachProvider(rig.provider));
    REQUIRE(rig.Publish(render::ProjectBundleSource::Provider, true));
    CHECK(rig.Judge() == RenderSceneShaderReadiness::NoArtifact);
    REQUIRE(rig.formatArtifact.formatId.TryAssign(StringView(ReadinessFormat)));
    rig.formatArtifact.quality = material::MaterialQualityLevel::High;
    CHECK(rig.Judge() == RenderSceneShaderReadiness::NoArtifact);
    rig.formatArtifact.quality = material::MaterialQualityLevel::None;
    rig.formatArtifact.artifact = 1;
    CHECK(rig.Judge() == RenderSceneShaderReadiness::NoArtifact);
    rig.formatArtifact.artifact = 0;
    CHECK(rig.Judge() == RenderSceneShaderReadiness::Ready);
}

// 연결은 원천 모드에서 기본 묶음이 게시될 때까지 packet을 만들지 않는다(호스트가 없으면 지금 규칙).
TEST(WorldIntegration_RenderSceneConnectionWaitsForDefaultBundle) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    ReadinessRig shaders;
    REQUIRE(shaders.ok);
    rig.resources.materialDesc.artifacts = shaders.desc.artifacts;
    rig.resources.materialDesc.formatArtifacts = shaders.desc.formatArtifacts;
    CHECK(rig.connection->IsReady());
    REQUIRE(shaders.host.AttachProvider(shaders.provider));
    rig.connection->AttachShaderHost(&shaders.host);
    CHECK(rig.connection->ShaderReadiness() == RenderSceneShaderReadiness::Waiting);
    CHECK(!rig.connection->IsReady());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets.IsEmpty());
    rig.connection->Commit(true);
    REQUIRE(shaders.Publish(render::ProjectBundleSource::Provider, false));
    rig.connection->Update();
    CHECK(!rig.connection->IsReady());
    REQUIRE(shaders.Publish(render::ProjectBundleSource::Provider, true));
    CHECK(rig.connection->ShaderReadiness() == RenderSceneShaderReadiness::Ready);
    CHECK(rig.connection->IsReady());
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets.Size() == 1);
    CHECK(!frame.packets[0].changes.engineDefaultMaterial.IsNull());
    rig.connection->Commit(true);
    // 호스트를 떼면 지금 규칙이다.
    rig.connection->AttachShaderHost(nullptr);
    CHECK(rig.connection->ShaderReadiness() == RenderSceneShaderReadiness::NotSource);
    CHECK(rig.connection->IsReady());
}

// 쓰이는 머티리얼의 묶음을 기다리는 동안만 참이다(실패·모르는 묶음은 기다림이 아니다).
TEST(WorldIntegration_RenderSceneConnectionWaitingForMaterialShaders) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    ReadinessRig shaders;
    REQUIRE(shaders.ok);
    rig.resources.materialDesc.artifacts = shaders.desc.artifacts;
    rig.resources.materialDesc.formatArtifacts = shaders.desc.formatArtifacts;
    REQUIRE(shaders.host.AttachProvider(shaders.provider));
    REQUIRE(shaders.Publish(render::ProjectBundleSource::Provider, false));
    REQUIRE(rig.connection->UseMaterial(MaterialAsset));
    // 호스트가 없으면 기다리지 않는다.
    CHECK(!rig.connection->IsWaitingForMaterialShaders());
    rig.connection->AttachShaderHost(&shaders.host);
    CHECK(rig.connection->IsWaitingForMaterialShaders());
    shaders.provider.provision = render::MaterialBundleProvision::Failed;
    CHECK(!rig.connection->IsWaitingForMaterialShaders());
    shaders.provider.provision = render::MaterialBundleProvision::Unknown;
    CHECK(!rig.connection->IsWaitingForMaterialShaders());
    // 만들었어도 lane이 채택해 게시할 때까지는 기다린다.
    shaders.provider.provision = render::MaterialBundleProvision::Ready;
    CHECK(rig.connection->IsWaitingForMaterialShaders());
    REQUIRE(shaders.Publish(render::ProjectBundleSource::Provider, true));
    CHECK(!rig.connection->IsWaitingForMaterialShaders());
    REQUIRE(shaders.Publish(render::ProjectBundleSource::Provider, false));
    CHECK(rig.connection->IsWaitingForMaterialShaders());
    rig.connection->UnuseMaterial(MaterialAsset);
    rig.connection->AttachShaderHost(nullptr);
}

// 메시의 머티리얼이 다른 것으로 바뀌면 새 머티리얼의 셰이더가 올 때까지 옛 인스턴스를 그린다.
// 만들지 못한 셰이더는 기다리지 않는다(렌더러가 기본 머티리얼로 그린다). 런타임 머티리얼로 바꿔도
// 부모의 셰이더를 똑같이 기다린다.
TEST(WorldIntegration_RenderSceneReplaceWaitsForMaterialShaders) {
    enum class ReplaceCase : uint8 {
        Provided,
        Failed,
        RuntimeMaterial
    };

    for (const ReplaceCase replaced :
         {ReplaceCase::Provided, ReplaceCase::Failed, ReplaceCase::RuntimeMaterial}) {
        const bool fails = replaced == ReplaceCase::Failed;
        const bool runtime = replaced == ReplaceCase::RuntimeMaterial;
        SceneRig rig;
        REQUIRE(rig.Begin());
        ReadinessRig shaders;
        REQUIRE(shaders.ok);
        rig.resources.materialDesc.artifacts = shaders.desc.artifacts;
        rig.resources.materialDesc.formatArtifacts = shaders.desc.formatArtifacts;
        REQUIRE(shaders.host.AttachProvider(shaders.provider));
        REQUIRE(shaders.Publish(render::ProjectBundleSource::Provider, true));
        rig.connection->AttachShaderHost(&shaders.host);
        rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
        ObjectHandle actor;
        const ObjectHandle component = rig.AddMesh(actor);
        REQUIRE(!component.IsNull());
        RenderSceneFrame frame;
        REQUIRE(rig.Frame(frame));
        REQUIRE(frame.packets.Size() == 1 && frame.packets[0].changes.adds.Size() == 1);
        const render::RenderInstanceId shown = frame.packets[0].changes.adds[0].id;
        rig.connection->Commit(true);

        // 셰이더 묶음이 다른 머티리얼로 바꾼다. 자원은 준비됐고 묶음만 없다.
        material::MaterialArtifact artifact(rig.allocator);
        for (uint8& value : artifact.shaderSetId.bytes) {
            value = ShaderWaitSetByte;
        }

        render::RenderMaterialDesc desc = rig.resources.materialDesc;
        desc.artifacts = Span<const material::MaterialArtifact>(&artifact, 1);
        rig.resources.Ensure(ShaderWaitMaterial).state = MaterialRenderState::Ready;
        rig.resources.Ensure(ShaderWaitMaterial).desc = &desc;
        REQUIRE(IsTrue(rig.world->With<StaticMeshComponent>(
            component, [&rig, runtime](StaticMeshComponent& mesh) noexcept {
                if (runtime) {
                    return mesh.CreateRuntimeMaterial(0, ShaderWaitMaterial).IsOk();
                }

                StaticMeshLoadInfo info(rig.allocator);
                info.materialSlotCount = 1;
                info.renderLodCount = MeshLodCount;
                return info.renderSlotMaterials.TryPushBack(ShaderWaitMaterial).IsOk() &&
                       mesh.ApplyLoadedMeshInfo(MeshAsset, info).IsOk();
            })));
        REQUIRE(rig.Frame(frame));
        REQUIRE(frame.packets.Size() == 1);
        CHECK(frame.packets[0].changes.adds.IsEmpty() &&
              frame.packets[0].changes.removes.IsEmpty());
        CHECK(rig.scene->PendingPrimitives() == 1);
        CHECK(rig.connection->IsWaitingForMaterialShaders());
        rig.connection->Commit(true);

        if (fails) {
            shaders.provider.provision = render::MaterialBundleProvision::Failed;
        } else {
            const uint64 ids[] = {shaders.bundle,
                                  shader::MaterialShaderBundleId(artifact.shaderSetId)};
            REQUIRE(shaders.host.ProjectBundles().Publish(render::ProjectBundleSource::Provider,
                                                          StringView(ReadinessFormat),
                                                          Span<const uint64>(ids)));
        }

        REQUIRE(rig.Frame(frame));
        REQUIRE(frame.packets.Size() == 1);
        REQUIRE(frame.packets[0].changes.removes.Size() == 1 &&
                frame.packets[0].changes.adds.Size() == 1);
        CHECK(frame.packets[0].changes.removes[0] == shown);
        rig.connection->Commit(true);
        CHECK(rig.scene->PendingPrimitives() == 0);
        // 시험의 desc가 사라지기 전에 월드와 연결을 놓는다.
        rig.world.Reset();
        rig.connection->AttachShaderHost(nullptr);
        rig.connection.Reset();
    }
}

} // namespace rocks::test
