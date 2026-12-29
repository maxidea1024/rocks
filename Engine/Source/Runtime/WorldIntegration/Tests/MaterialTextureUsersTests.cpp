#include "../Private/Materials/FindMaterialTexture.h"
#include "../Private/Materials/MaterialTextureUsers.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 머티리얼이 텍스처를 어떤 사용자로 잡고 무엇을 그릴지 정하는 계산의 시험이다(Docs/Design/
// TextureStreaming 5.8.1절).
using namespace rocks;

namespace rocks::material_texture_users_tests_file {

constexpr uint32 UsedTextureCount = 3;

// 텍스처 셋을 쓰는 머티리얼 기술 하나다. artifact는 둘이다.
struct UserInput {
    UserInput() noexcept : artifacts(system), parameters(system) {
        for (uint32 index = 0; index < 2; ++index) {
            CHECK(artifacts.TryEmplaceBack(system));
        }
    }

    // parameter가 NoMaterialReference이면 texture를 바로 읽는 slot이다.
    void AddSlot(
        uint32 artifact, uint32 texture, uint32 parameter, bool wholeResident,
        material::MaterialTextureKind kind = material::MaterialTextureKind::Texture2D) noexcept {
        material::MaterialTextureSlot slot;
        slot.kind = kind;
        slot.texture = texture;
        slot.parameter = parameter;
        slot.wholeResident = wholeResident;
        CHECK(artifacts[artifact].textures.TryPushBack(slot));
    }

    void AddParameter(uint32 texture) noexcept {
        REQUIRE(parameters.TryEmplaceBack(system));
        parameters.Last().type = material::MaterialParameterType::Texture;
        parameters.Last().texture = texture;
    }

    // artifact owner가 런타임 가상 텍스처에 outputs(bit)를 그리는 머티리얼로 만든다.
    void SetVirtualTextureOutputs(uint32 owner, uint8 outputs) noexcept {
        for (material::MaterialArtifact& artifact : artifacts) {
            material::MaterialShaderTraits traits(system);
            traits.virtualTextureOutputs = &artifact == &artifacts[owner] ? outputs : uint8{0};
            artifact.traits.Clear();
            REQUIRE(material::WriteMaterialShaderTraits(traits, artifact.traits));
        }
    }

    render::RenderMaterialDesc Desc() const noexcept {
        render::RenderMaterialDesc desc;
        desc.artifacts = artifacts.View();
        desc.parameters = parameters.View();
        desc.referencedTextureCount = UsedTextureCount;
        return desc;
    }

    SystemAllocator system;
    Array<material::MaterialArtifact> artifacts;
    Array<material::MaterialParameterInfo> parameters;
};

} // namespace rocks::material_texture_users_tests_file

using namespace rocks::material_texture_users_tests_file;

// 셰이더 하나라도 모든 mip이 필요하면 그 칸은 Full이다. 다른 셰이더가 뒤에서 달리 읽어도 그렇다.
TEST(WorldIntegration_MaterialTextureUsersOfAnyShader) {
    for (const uint32 wholeArtifact : {0u, 1u}) {
        UserInput input;
        input.AddParameter(2);
        for (uint32 artifact = 0; artifact < 2; ++artifact) {
            const bool whole = artifact == wholeArtifact;
            input.AddSlot(artifact, 0, 0, whole);
            input.AddSlot(artifact, 1, material::NoMaterialReference, whole);
        }

        const render::RenderMaterialDesc desc = input.Desc();
        Array<TextureUserKind> users(input.system);
        REQUIRE(BuildMaterialTextureUsers(desc, users));
        REQUIRE(users.Size() == UsedTextureCount);
        CHECK(users[0] == TextureUserKind::Streamed);
        CHECK(users[1] == TextureUserKind::Full && users[2] == TextureUserKind::Full);
        CHECK(MaterialTextureParameterUser(desc, 0) == TextureUserKind::Full);
        CHECK(MaterialTextureParameterUser(desc, 1) == TextureUserKind::Streamed);
    }
}

// 가상 텍스처에 그리는 머티리얼은 셰이더가 읽는 칸이 모두 Full이다. 페이지는 mip이 더 올라와도
// 다시 그리지 않는다. 읽지 않는 칸과 sparse volume texture의 번호는 그대로다.
TEST(WorldIntegration_MaterialTextureUsersOfVirtualTextureOutput) {
    using material::MaterialTextureKind;
    for (const uint8 outputs : {uint8{0}, uint8{1}, uint8{0x80}}) {
        for (const uint32 owner : {0u, 1u}) {
            const MaterialTextureKind other = owner == 0
                                                  ? MaterialTextureKind::SparseVolumeTexture
                                                  : MaterialTextureKind::RuntimeVirtualTexture;
            UserInput input;
            input.SetVirtualTextureOutputs(owner, outputs);
            input.AddParameter(1);
            input.AddSlot(1, 0, 0, false);
            input.AddSlot(0, 0, material::NoMaterialReference, false);
            input.AddSlot(0, 2, material::NoMaterialReference, false, other);
            const TextureUserKind expected =
                outputs != 0 ? TextureUserKind::Full : TextureUserKind::Streamed;
            const render::RenderMaterialDesc desc = input.Desc();
            Array<TextureUserKind> users(input.system);
            REQUIRE(BuildMaterialTextureUsers(desc, users));
            REQUIRE(users.Size() == UsedTextureCount);
            CHECK(users[0] == expected && users[1] == expected);
            CHECK(users[2] == TextureUserKind::Streamed);
            CHECK(MaterialTextureParameterUser(desc, 0) == expected);
            CHECK(MaterialTextureParameterUser(desc, 1) == TextureUserKind::Streamed);
        }
    }
}

// sparse volume texture와 런타임 가상 텍스처의 번호는 다른 표의 것이다. 표 밖의 번호도 아무것도
// 바꾸지 않는다.
TEST(WorldIntegration_MaterialTextureUsersSkipOtherTables) {
    UserInput input;
    input.AddParameter(UsedTextureCount);
    input.AddParameter(0);
    for (const material::MaterialTextureKind kind :
         {material::MaterialTextureKind::SparseVolumeTexture,
          material::MaterialTextureKind::RuntimeVirtualTexture}) {
        input.AddSlot(0, 1, material::NoMaterialReference, true, kind);
        input.AddSlot(0, 1, 1, true, kind);
    }

    input.AddSlot(0, UsedTextureCount, material::NoMaterialReference, true);
    input.AddSlot(0, 0, 0, true);
    input.AddSlot(0, 0, 7, true);
    const render::RenderMaterialDesc desc = input.Desc();
    Array<TextureUserKind> users(input.system);
    REQUIRE(BuildMaterialTextureUsers(desc, users));
    REQUIRE(users.Size() == UsedTextureCount);
    for (const TextureUserKind user : users) {
        CHECK(user == TextureUserKind::Streamed);
    }

    CHECK(MaterialTextureParameterUser(desc, 1) == TextureUserKind::Streamed);

    test::NFailAllocator failing(input.system);
    Array<TextureUserKind> none(failing);
    failing.FailOnAttempt(1);
    CHECK(BuildMaterialTextureUsers(desc, none).Error() == ErrorCode::OutOfMemory);
    CHECK(none.IsEmpty());
}

// 큰 mip을 읽지 못한 Full 사용자는 지금 있는 mip으로 그린다. 텍스처 자체가 실패했으면 실패다.
TEST(WorldIntegration_FindMaterialTextureDrawsWhatItHas) {
    using State = TextureRenderState;
    struct Case {
        TextureUserKind user;
        State full;
        State streamed;
        State expected;
    };
    const Case cases[] = {{TextureUserKind::Full, State::Ready, State::Ready, State::Ready},
                          {TextureUserKind::Full, State::Uploading, State::Ready, State::Uploading},
                          {TextureUserKind::Full, State::Failed, State::Ready, State::Ready},
                          {TextureUserKind::Full, State::Failed, State::Failed, State::Failed},
                          {TextureUserKind::Streamed, State::Ready, State::Failed, State::Failed}};
    for (const Case& item : cases) {
        TextureRenderInfo info;
        const auto find = [&item](TextureUserKind kind, TextureRenderInfo& out) noexcept {
            out.state = kind == TextureUserKind::Full ? item.full : item.streamed;
            return true;
        };
        CHECK(FindMaterialTexture(item.user, info, find));
        CHECK(info.state == item.expected);
    }

    TextureRenderInfo info;
    const auto missing = [](TextureUserKind, TextureRenderInfo&) noexcept { return false; };
    CHECK(!FindMaterialTexture(TextureUserKind::Full, info, missing));
}
