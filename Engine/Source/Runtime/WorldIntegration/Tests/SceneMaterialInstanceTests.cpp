#include "RenderSceneTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Material/MaterialBase.generated.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <MaterialSchema/MaterialPostProcessTraits.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/Tests/ComponentEditTestSupport.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Materials/SceneMaterialInstance.h>

// 장면 동적 머티리얼 시험이다(Docs/Design/UiToolkit 53.11.7절 UH6e1): 값 담기, 부모보다 먼저 넣은
// 값, 갱신 묶기, 거절된 packet, 빌려준 표, 텍스처 수명, 공유, 지우는 순서.
using namespace rocks;

namespace scene_material_instance_tests_file {

using namespace rocks::test::render_scene_test_support;
using material::MaterialParameterInfo;
using material::MaterialParameterType;

constexpr AssetId ParentAsset{Guid{0x5343454e454d4900ull, 1}};
constexpr AssetId FirstTexture{Guid{0x5343454e454d4900ull, 2}};
constexpr AssetId SecondTexture{Guid{0x5343454e454d4900ull, 3}};
constexpr AssetId ParentVolume{Guid{0x5343454e454d4900ull, 4}};

// 시험 부모의 파라미터 자리다.
constexpr uint32 GlowSlot = 0;
constexpr uint32 TintSlot = 1;
constexpr uint32 MaskSlot = 2;
constexpr uint32 DetailSlot = 3;
// 부모의 텍스처 칸은 하나(Mask의 기본 텍스처)이고, Texture 파라미터 둘의 런타임 칸이 뒤에 온다.
constexpr uint32 ParentTextures = 1;
constexpr uint32 MaskRuntime = 1;
constexpr uint32 DetailRuntime = 2;
constexpr uint32 InstanceTextures = 3;
constexpr render::RenderTextureRef ParentTexture{SlotHandle{90, 1}};
constexpr float ParentGlow = 0.25f;
// 다시 저장한 부모의 파라미터 자리다: Tint와 Detail을 지우고 Mask를 앞으로 옮겼다.
constexpr uint32 EditedMaskSlot = 0;
constexpr uint32 EditedGlowSlot = 1;
constexpr uint32 EditedParameters = 2;
constexpr uint32 EditedInstanceTextures = 2;

enum class ParentLayout : uint8 {
    Original,
    Edited
};

// 파라미터 표를 가진 부모 머티리얼이다.
struct ParentMaterial {
    explicit ParentMaterial(ParentLayout layout = ParentLayout::Original) noexcept
        : names(allocator), table(allocator) {
        const bool edited = layout == ParentLayout::Edited;
        ready = names.Initialize().IsOk() &&
                (edited ? Add(MaterialParameterType::Texture, "Mask") &&
                              Add(MaterialParameterType::Scalar, "Glow")
                        : Add(MaterialParameterType::Scalar, "Glow") &&
                              Add(MaterialParameterType::Vector, "Tint") &&
                              Add(MaterialParameterType::Texture, "Mask") &&
                              Add(MaterialParameterType::Texture, "Detail"));
        if (!ready) {
            return;
        }

        table[edited ? EditedGlowSlot : GlowSlot].defaults[0] = static_cast<double>(ParentGlow);
        for (MaterialParameterInfo& parameter : table) {
            if (parameter.type == MaterialParameterType::Texture) {
                parameter.texture = 0;
            }
        }

        desc.parameters = table.View();
        desc.referencedTextureCount = ParentTextures;
        desc.textures = Span<const render::RenderTextureRef>(&ParentTexture, ParentTextures);
        desc.textureExtents = Span<const render::RenderTextureExtent>(&extent, ParentTextures);
        info.state = MaterialRenderState::Ready;
        info.desc = &desc;
        info.names = &names;
    }

    bool Add(MaterialParameterType type, StringView name) noexcept {
        auto interned = names.TryIntern(name);
        if (!interned || !table.TryEmplaceBack(allocator)) {
            return false;
        }

        MaterialParameterInfo& parameter = table.Last();
        parameter.key.ownerAssetId = ParentAsset;
        parameter.key.parameterId = Guid{0x100 + table.Size(), 1};
        parameter.type = type;
        parameter.name = interned.Value();
        return true;
    }

    SystemAllocator allocator;
    NamePool names;
    Array<MaterialParameterInfo> table;
    render::RenderTextureExtent extent{8, 8, 1};
    render::RenderMaterialDesc desc;
    MaterialRenderInfo info;
    bool ready = false;
};

// 부모 머티리얼 하나와 메시 컴포넌트 하나인 장면이다.
struct InstanceScene {
    bool Begin(bool parentReady) noexcept {
        if (!parent.ready || !rig.Begin()) {
            return false;
        }

        rig.resources.Ensure(ParentAsset).materialInfo = &parent.info;
        SetParentReady(parentReady);
        component = rig.AddMesh(actor);
        auto made = SceneMaterialInstance::TryCreate(ParentAsset);
        if (component.IsNull() || !made || !Prime(rig)) {
            return false;
        }

        instance = Move(made.Value());
        return true;
    }

    void SetParentReady(bool ready) noexcept {
        rig.resources.Ensure(ParentAsset).state =
            ready ? MaterialRenderState::Ready : MaterialRenderState::Loading;
    }

    bool Assign(ObjectHandle target, SharedPtr<SceneMaterialInstance> value) noexcept {
        return IsTrue(rig.world->With<StaticMeshComponent>(
            target, [&value](StaticMeshComponent& mesh) noexcept {
                return mesh.SetMaterialInstance(0, Move(value)).IsOk();
            }));
    }

    // 부모의 새 판을 알린다.
    void RefreshParent(ParentMaterial& next) noexcept {
        rig.resources.Ensure(ParentAsset).materialInfo = &next.info;
        rig.resources.listedMaterials[0] = ParentAsset;
    }

    // 한 프레임을 만들고 첫 packet의 변경을 준다(실패하면 null).
    const render::SceneChangeList* Build() noexcept {
        return rig.Frame(frame) && frame.packets.Size() == 1 ? &frame.packets[0].changes : nullptr;
    }

    ParentMaterial parent;
    SceneRig rig;
    ObjectHandle actor;
    ObjectHandle component;
    SharedPtr<SceneMaterialInstance> instance;
    RenderSceneFrame frame;
};

// id의 추가·교체를 찾는다(없으면 null).
const render::RenderMaterialDesc* FindMaterial(Span<const render::RenderMaterialAdd> materials,
                                               render::RenderMaterialId id) noexcept {
    for (const render::RenderMaterialAdd& entry : materials) {
        if (entry.id == id) {
            return &entry.desc;
        }
    }

    return nullptr;
}

const render::RenderMaterialDesc* FindAdd(const render::SceneChangeList& changes,
                                          render::RenderMaterialId id) noexcept {
    return FindMaterial(changes.materialAdds, id);
}

// 값 담기: 이름은 대소문자를 가리지 않고, 같은 값은 Revision을 올리지 않으며, 이름과 키로 번갈아
// 넣으면 같은 값이어도 새로 넣은 것이다. 이름이 비었거나 None이면 거부한다.
TEST(WorldIntegration_SceneMaterialInstanceStoresValues) {
    CHECK(SceneMaterialInstance::TryCreate(AssetId{}).Error() == ErrorCode::InvalidArgument);
    auto made = SceneMaterialInstance::TryCreate(ParentAsset);
    REQUIRE(made);
    SceneMaterialInstance& instance = *made.Value();
    CHECK(instance.Parent() == ParentAsset && instance.Revision() == 0);
    CHECK(instance.SetScalar("", 1.0f).Error() == ErrorCode::InvalidArgument);
    CHECK(instance.SetTexture("None", FirstTexture).Error() == ErrorCode::InvalidArgument);
    CHECK(instance.Parameters().IsEmpty());

    REQUIRE(instance.SetScalar("Glow", 0.0f));
    CHECK(instance.Revision() == 1);
    REQUIRE(instance.SetScalar("glow", 0.0f));
    CHECK(instance.Revision() == 1 && instance.Parameters().Size() == 1);
    REQUIRE(instance.SetScalar("GLOW", 2.0f));
    CHECK(instance.Revision() == 2 && instance.Parameters()[0].values[0] == 2.0);

    ParentMaterial parent;
    REQUIRE(parent.ready);
    REQUIRE(instance.SetScalar(parent.table[GlowSlot].key, 3.0f));
    CHECK(instance.Revision() == 3 && instance.Parameters().Size() == 2);
    REQUIRE(instance.SetScalar("Glow", 2.0f));
    CHECK(instance.Revision() == 4);

    REQUIRE(instance.SetTexture("Mask", FirstTexture));
    REQUIRE(instance.SetRenderTexture("Mask", ParentTexture, {4, 2, 1}));
    CHECK(instance.Revision() == 6 && instance.Parameters().Size() == 3);
    const SceneMaterialInstance::Parameter& mask = instance.Parameters()[2];
    CHECK(mask.usesRenderTexture && mask.texture.IsNull() && mask.renderTexture == ParentTexture);
}

// 부모보다 먼저 넣은 값이 첫 추가에 실린다. 한 프레임에 여러 번 바꾸면 갱신 하나이고, 거절된
// packet은 다시 실린다. 보낸 표는 고치지 않는다. 바뀐 것이 없으면 아무것도 싣지 않는다.
TEST(WorldIntegration_RenderSceneMaterialInstanceSendsValues) {
    InstanceScene scene;
    REQUIRE(scene.Begin(false));
    REQUIRE(scene.instance->SetScalar("Glow", 0.5f));
    REQUIRE(scene.instance->SetRenderTexture("Detail", {SlotHandle{91, 1}}, {64, 32, 1}));
    REQUIRE(scene.Assign(scene.component, scene.instance));

    const render::SceneChangeList* changes = scene.Build();
    REQUIRE(changes != nullptr);
    CHECK(changes->materialAdds.IsEmpty() && changes->adds.IsEmpty());
    scene.rig.connection->Commit(true);
    CHECK(scene.rig.connection->LiveMaterialInstances() == 1);

    scene.SetParentReady(true);
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    // 부모와 인스턴스가 함께 추가되고, 인스턴스 section은 동적 머티리얼을 쓴다.
    REQUIRE(changes->materialAdds.Size() == 2 && changes->adds.Size() == 1);
    const render::RenderMaterialId id = changes->adds[0].desc.sectionMaterials[0];
    const render::RenderMaterialDesc* added = FindAdd(*changes, id);
    REQUIRE(added != nullptr && added->parameters.Size() == scene.parent.table.Size());
    CHECK(added->parameters[GlowSlot].defaults[0] == 0.5);
    CHECK(added->parameters[MaskSlot].texture == 0);
    CHECK(added->parameters[DetailSlot].texture == DetailRuntime);
    REQUIRE(added->textures.Size() == InstanceTextures &&
            added->textureExtents.Size() == InstanceTextures &&
            added->referencedTextureCount == InstanceTextures);
    CHECK(added->textures[0] == ParentTexture && added->textures[MaskRuntime].IsNull());
    CHECK((added->textures[DetailRuntime] == render::RenderTextureRef{SlotHandle{91, 1}}));
    CHECK(added->textureExtents[DetailRuntime].x == 64);
    // 부모 자신의 표는 그대로다.
    CHECK(scene.parent.table[GlowSlot].defaults[0] == static_cast<double>(ParentGlow));
    const Span<const MaterialParameterInfo> sent = added->parameters;
    scene.rig.connection->Commit(true);

    changes = scene.Build();
    REQUIRE(changes != nullptr);
    CHECK(changes->materialUpdates.IsEmpty() && changes->materialAdds.IsEmpty());
    scene.rig.connection->Commit(true);

    REQUIRE(scene.instance->SetScalar("Glow", 0.75f));
    REQUIRE(scene.instance->SetScalar("Glow", 1.0f));
    REQUIRE(scene.instance->SetVector("Tint", LinearColor(1.0f, 0.5f, 0.25f, 1.0f)));
    for (const bool accepted : {false, true}) {
        changes = scene.Build();
        REQUIRE(changes != nullptr);
        REQUIRE(changes->materialUpdates.Size() == 1);
        const render::RenderMaterialUpdate& update = changes->materialUpdates[0];
        CHECK(update.id == id && update.textures.Size() == InstanceTextures);
        CHECK(update.parameters[GlowSlot].defaults[0] == 1.0);
        CHECK(update.parameters[TintSlot].defaults[1] == 0.5);
        CHECK(update.parameters.Data() != sent.Data() && sent[GlowSlot].defaults[0] == 0.5);
        CHECK(changes->adds.IsEmpty() && changes->removes.IsEmpty());
        scene.rig.connection->Commit(accepted);
    }

    // 앞 표는 바꾼 packet 뒤의 표지가 도달하면 다시 쓴다.
    REQUIRE(scene.rig.Settle());
    REQUIRE(scene.instance->SetScalar("Glow", 2.0f));
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->materialUpdates.Size() == 1);
    CHECK(changes->materialUpdates[0].parameters.Data() == sent.Data());
    CHECK(changes->materialUpdates[0].parameters[GlowSlot].defaults[0] == 2.0);
    // 다시 쓴 표에도 그 사이에 바뀐 다른 값이 들어 있다.
    CHECK(changes->materialUpdates[0].parameters[TintSlot].defaults[2] == 0.25);
    scene.rig.connection->Commit(true);
}

// 부모에 없는 파라미터와 종류가 다른 값은 그 값만 빼고 Warning을 한 번 남긴다. 이름과 키로 넣은
// 같은 파라미터는 나중 값이 이긴다.
TEST(WorldIntegration_RenderSceneMaterialInstanceSkipsUnknownParameters) {
    // sink는 LogSystem보다 먼저 선언한다(LogSystem이 먼저 소멸해야 한다).
    RenderSceneWarnings warnings;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(warnings));
    LogInstallScope installed(logs);
    InstanceScene scene;
    REQUIRE(scene.Begin(true));
    REQUIRE(scene.instance->SetScalar("Missing", 1.0f));
    REQUIRE(scene.instance->SetScalar("Tint", 1.0f));
    REQUIRE(scene.instance->SetScalar("Glow", 3.0f));
    REQUIRE(scene.instance->SetScalar(scene.parent.table[GlowSlot].key, 4.0f));
    REQUIRE(scene.Assign(scene.component, scene.instance));
    const render::SceneChangeList* changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->adds.Size() == 1);
    const render::RenderMaterialDesc* added =
        FindAdd(*changes, changes->adds[0].desc.sectionMaterials[0]);
    REQUIRE(added != nullptr);
    CHECK(added->parameters[GlowSlot].defaults[0] == 4.0);
    CHECK(added->parameters[TintSlot].defaults[0] == 0.0);
    scene.rig.connection->Commit(true);
    (void)logs.Pump();
    CHECK(warnings.count == 2);

    REQUIRE(scene.instance->SetScalar("Missing", 2.0f));
    REQUIRE(scene.instance->SetScalar("Glow", 3.0f));
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->materialUpdates.Size() == 1);
    CHECK(changes->materialUpdates[0].parameters[GlowSlot].defaults[0] == 3.0);
    scene.rig.connection->Commit(true);
    (void)logs.Pump();
    CHECK(warnings.count == 2);
}

// 텍스처 에셋은 준비될 때까지 앞 값을 그리고, 옛 텍스처는 바꾼 packet이 받아들여지고 lane 표지가
// 도달한 뒤에 놓는다. 보내기 전에 다시 바꾼 텍스처도 남지 않는다.
TEST(WorldIntegration_RenderSceneMaterialInstanceTextureLifetime) {
    InstanceScene scene;
    REQUIRE(scene.Begin(true));
    FakeResources& resources = scene.rig.resources;
    FakeResources::Entry& first = resources.Ensure(FirstTexture);
    first.dimension = graphics::TextureDimension::Texture2D;
    first.textureWidth = 16;
    first.textureHeight = 8;
    REQUIRE(scene.instance->SetTexture("Mask", FirstTexture));
    REQUIRE(scene.Assign(scene.component, scene.instance));
    const render::SceneChangeList* changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->adds.Size() == 1);
    // 아직 읽는 중이라 부모 텍스처로 그린다.
    const render::RenderMaterialDesc* added =
        FindAdd(*changes, changes->adds[0].desc.sectionMaterials[0]);
    REQUIRE(added != nullptr);
    CHECK(added->parameters[MaskSlot].texture == 0 && first.users == 1);
    scene.rig.connection->Commit(true);

    first.textureState = TextureRenderState::Ready;
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->materialUpdates.Size() == 1);
    CHECK(changes->materialUpdates[0].parameters[MaskSlot].texture == MaskRuntime);
    CHECK(changes->materialUpdates[0].textures[MaskRuntime].slot ==
          resources.TextureSlot(FirstTexture));
    CHECK(changes->materialUpdates[0].textureExtents[MaskRuntime].x == 16);
    scene.rig.connection->Commit(true);

    // 둘째 텍스처를 기다리는 동안은 갱신이 없고 첫 텍스처를 쥔다.
    FakeResources::Entry& second = resources.Ensure(SecondTexture);
    second.dimension = graphics::TextureDimension::Texture2D;
    REQUIRE(scene.instance->SetTexture("Mask", SecondTexture));
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    CHECK(changes->materialUpdates.IsEmpty() && first.users == 1 && second.users == 1);
    REQUIRE(Accept(scene.rig));

    second.textureState = TextureRenderState::Ready;
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->materialUpdates.Size() == 1);
    // 거절되면 첫 텍스처를 계속 쥔다.
    scene.rig.connection->Commit(false);
    CHECK(first.users == 1);
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->materialUpdates.Size() == 1);
    REQUIRE(Accept(scene.rig));
    CHECK(first.users == 0 && second.users == 1);

    // 첫 텍스처를 다시 넣었다가 보내기 전에 렌더 텍스처로 바꾼다 — 요청하지 않는다.
    REQUIRE(scene.instance->SetTexture("Mask", FirstTexture));
    REQUIRE(scene.instance->SetRenderTexture("Mask", {SlotHandle{92, 1}}, {4, 4, 1}));
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->materialUpdates.Size() == 1);
    CHECK((changes->materialUpdates[0].textures[MaskRuntime] ==
           render::RenderTextureRef{SlotHandle{92, 1}}));
    REQUIRE(Accept(scene.rig));
    CHECK(first.users == 0 && second.users == 0);
}

// 새 텍스처를 기다리는 동안 render state를 다시 만들어도 인스턴스는 그대로이고 앞 텍스처를 그린다.
TEST(WorldIntegration_RenderSceneMaterialInstanceKeptAcrossRecreate) {
    InstanceScene scene;
    REQUIRE(scene.Begin(true));
    FakeResources& resources = scene.rig.resources;
    resources.Ensure(FirstTexture).textureState = TextureRenderState::Ready;
    REQUIRE(scene.instance->SetTexture("Mask", FirstTexture));
    REQUIRE(scene.Assign(scene.component, scene.instance));
    REQUIRE(scene.Build() != nullptr);
    REQUIRE(Accept(scene.rig));

    REQUIRE(scene.instance->SetTexture("Mask", SecondTexture));
    REQUIRE(scene.rig.world->With<StaticMeshComponent>(
        scene.component, [](StaticMeshComponent& mesh) noexcept {
            mesh.SetMobility(ComponentMobility::Stationary);
        }));
    const render::SceneChangeList* changes = scene.Build();
    REQUIRE(changes != nullptr);
    CHECK(changes->adds.Size() == 1 && changes->removes.Size() == 1);
    CHECK(changes->materialAdds.IsEmpty() && changes->materialRemoves.IsEmpty() &&
          changes->materialUpdates.IsEmpty());
    REQUIRE(Accept(scene.rig));
    CHECK(resources.Ensure(FirstTexture).users == 1 && resources.Ensure(SecondTexture).users == 1);
}

// 렌더 텍스처를 읽는 중인 에셋으로 바꾸면 기다리지 않고 바로 부모 텍스처로 돌아간다(주인이 그
// 프레임에 handle을 놓을 수 있다). 다시 쓰는 표에도 옛 칸 번호가 남지 않는다.
TEST(WorldIntegration_RenderSceneMaterialInstanceDropsRenderTexture) {
    InstanceScene scene;
    REQUIRE(scene.Begin(true));
    const render::RenderTextureRef target{SlotHandle{93, 1}};
    REQUIRE(scene.instance->SetRenderTexture("Mask", target, {4, 4, 1}));
    REQUIRE(scene.Assign(scene.component, scene.instance));
    REQUIRE(scene.Build() != nullptr);
    REQUIRE(Accept(scene.rig));

    // 표 둘이 모두 렌더 텍스처를 가리키게 한다.
    REQUIRE(scene.instance->SetScalar("Glow", 1.0f));
    REQUIRE(scene.Build() != nullptr);
    REQUIRE(Accept(scene.rig));

    // 키로 넣어도 같은 파라미터다.
    FakeResources::Entry& first = scene.rig.resources.Ensure(FirstTexture);
    first.dimension = graphics::TextureDimension::Texture2D;
    REQUIRE(scene.instance->SetTexture(scene.parent.table[MaskSlot].key, FirstTexture));
    const render::SceneChangeList* changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->materialUpdates.Size() == 1);
    CHECK(changes->materialUpdates[0].parameters[MaskSlot].texture == 0);
    CHECK(changes->materialUpdates[0].textures[MaskRuntime].IsNull());
    REQUIRE(Accept(scene.rig));

    // 업로드 중인 텍스처는 아직 묶지 않는다.
    first.textureState = TextureRenderState::Uploading;
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    CHECK(changes->materialUpdates.IsEmpty());
    REQUIRE(Accept(scene.rig));
    first.textureState = TextureRenderState::Ready;
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->materialUpdates.Size() == 1);
    CHECK(changes->materialUpdates[0].parameters[MaskSlot].texture == MaskRuntime);
    CHECK(changes->materialUpdates[0].textures[MaskRuntime].slot ==
          scene.rig.resources.TextureSlot(FirstTexture));
    scene.rig.connection->Commit(true);
}

// 이름과 키로 번갈아 넣은 텍스처를 기다리는 동안에는 마지막에 그리던 값을 그린다. 실패한 텍스처는
// 텍스처 없음이다.
TEST(WorldIntegration_RenderSceneMaterialInstanceKeepsLatestDrawnTexture) {
    constexpr AssetId ThirdTexture{Guid{0x5343454e454d4900ull, 4}};
    InstanceScene scene;
    REQUIRE(scene.Begin(true));
    FakeResources& resources = scene.rig.resources;
    resources.Ensure(FirstTexture).textureState = TextureRenderState::Ready;
    resources.Ensure(SecondTexture).textureState = TextureRenderState::Ready;
    REQUIRE(scene.instance->SetTexture("Mask", FirstTexture));
    REQUIRE(scene.instance->SetTexture(scene.parent.table[MaskSlot].key, SecondTexture));
    REQUIRE(scene.Assign(scene.component, scene.instance));
    REQUIRE(scene.Build() != nullptr);
    REQUIRE(Accept(scene.rig));

    REQUIRE(scene.instance->SetTexture("Mask", ThirdTexture));
    REQUIRE(scene.instance->SetScalar("Glow", 1.0f));
    const render::SceneChangeList* changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->materialUpdates.Size() == 1);
    CHECK(changes->materialUpdates[0].textures[MaskRuntime].slot ==
          resources.TextureSlot(SecondTexture));
    REQUIRE(Accept(scene.rig));

    resources.Ensure(ThirdTexture).textureState = TextureRenderState::Failed;
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->materialUpdates.Size() == 1);
    CHECK(changes->materialUpdates[0].parameters[MaskSlot].texture == MaskRuntime);
    CHECK(changes->materialUpdates[0].textures[MaskRuntime].IsNull());
    scene.rig.connection->Commit(true);
}

// 텍스처를 요청하지 못하면 Warning을 한 번 남기고 다음 프레임에 다시 한다.
TEST(WorldIntegration_RenderSceneMaterialInstanceRetriesTextureRequest) {
    RenderSceneWarnings warnings;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(warnings));
    LogInstallScope installed(logs);
    InstanceScene scene;
    REQUIRE(scene.Begin(true));
    FakeResources& resources = scene.rig.resources;
    resources.Ensure(FirstTexture).textureState = TextureRenderState::Ready;
    resources.refusedTexture = FirstTexture;
    REQUIRE(scene.instance->SetTexture("Mask", FirstTexture));
    REQUIRE(scene.Assign(scene.component, scene.instance));
    for (int32 frame = 0; frame < 2; ++frame) {
        const render::SceneChangeList* changes = scene.Build();
        REQUIRE(changes != nullptr);
        CHECK(changes->materialUpdates.IsEmpty());
        REQUIRE(Accept(scene.rig));
    }

    (void)logs.Pump();
    CHECK(warnings.count == 1 && resources.Ensure(FirstTexture).users == 0);
    resources.refusedTexture = AssetId{};
    const render::SceneChangeList* changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->materialUpdates.Size() == 1);
    CHECK(changes->materialUpdates[0].textures[MaskRuntime].slot ==
          resources.TextureSlot(FirstTexture));
    scene.rig.connection->Commit(true);
}

// 두 컴포넌트가 한 인스턴스를 나누면 렌더 머티리얼은 하나다. 마지막 사용자가 놓으면 인스턴스를
// 부모보다 먼저 지우고, 부모 자원은 lane 표지 뒤에 놓는다. SetMaterial은 인스턴스를 뺀다.
TEST(WorldIntegration_RenderSceneMaterialInstanceSharedAndRemoved) {
    InstanceScene scene;
    REQUIRE(scene.Begin(true));
    ObjectHandle otherActor;
    const ObjectHandle other = scene.rig.AddMesh(otherActor);
    REQUIRE(!other.IsNull());
    REQUIRE(scene.Assign(scene.component, scene.instance));
    REQUIRE(scene.Assign(other, scene.instance));
    const render::SceneChangeList* changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->adds.Size() == 2 && changes->materialAdds.Size() == 2);
    const render::RenderMaterialId id = changes->adds[0].desc.sectionMaterials[0];
    CHECK(changes->adds[1].desc.sectionMaterials[0] == id);
    const render::RenderMaterialId parentId = changes->materialAdds[0].id == id
                                                  ? changes->materialAdds[1].id
                                                  : changes->materialAdds[0].id;
    REQUIRE(Accept(scene.rig));

    // 한 컴포넌트를 부모 머티리얼로 되돌린다. 다른 하나가 아직 쓴다.
    const auto setParent = [&scene](ObjectHandle target) noexcept {
        return IsTrue(scene.rig.world->With<StaticMeshComponent>(
            target, [&scene](StaticMeshComponent& mesh) noexcept {
                SoftObjectRef<MaterialBase> plain(scene.rig.allocator);
                plain.asset = ParentAsset;
                return mesh.SetMaterial(0, plain).IsOk() && !mesh.MaterialInstance(0) &&
                       mesh.RenderMaterialAsset(0) == ParentAsset;
            }));
    };
    REQUIRE(setParent(scene.component));
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->adds.Size() == 1 && changes->removes.Size() == 1);
    CHECK(changes->adds[0].desc.sectionMaterials[0] == parentId);
    CHECK(changes->materialRemoves.IsEmpty());
    REQUIRE(Accept(scene.rig));

    // 남은 둘을 없앤다. 제거는 인스턴스, 부모 순이다.
    // 부모를 직접 쓰는 쪽을 먼저 없애, 부모의 마지막 사용자가 인스턴스가 되게 한다.
    REQUIRE(scene.rig.world->DestroyActor(scene.actor));
    REQUIRE(scene.rig.world->DestroyActor(otherActor));
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    usize instanceAt = changes->materialRemoves.Size();
    usize parentAt = changes->materialRemoves.Size();
    for (usize index = 0; index < changes->materialRemoves.Size(); ++index) {
        instanceAt = changes->materialRemoves[index] == id ? index : instanceAt;
        parentAt = changes->materialRemoves[index] == parentId ? index : parentAt;
    }

    REQUIRE(parentAt < changes->materialRemoves.Size());
    CHECK(instanceAt < parentAt);
    CHECK(scene.rig.resources.Ensure(ParentAsset).users == 1);
    REQUIRE(Accept(scene.rig));
    CHECK(scene.rig.resources.Ensure(ParentAsset).users == 0);
    CHECK(scene.rig.connection->LiveMaterialInstances() == 0 &&
          scene.rig.connection->PendingReleases() == 0);
}

// 부모가 실패하면 그 section은 엔진 기본 머티리얼로 그린다(Warning 한 번). 부모를 고쳐 저장하면
// 인스턴스의 값으로 다시 그린다.
TEST(WorldIntegration_RenderSceneMaterialInstanceParentFailed) {
    RenderSceneWarnings warnings;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(warnings));
    LogInstallScope installed(logs);
    InstanceScene scene;
    REQUIRE(scene.Begin(false));
    scene.rig.resources.Ensure(ParentAsset).state = MaterialRenderState::Failed;
    REQUIRE(scene.instance->SetScalar("Glow", 0.5f));
    REQUIRE(scene.Assign(scene.component, scene.instance));
    const render::SceneChangeList* changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->adds.Size() == 1);
    CHECK(changes->adds[0].desc.sectionMaterials[0].IsNull());
    CHECK(changes->materialAdds.IsEmpty());
    const render::RenderInstanceId failed = changes->adds[0].id;
    scene.rig.connection->Commit(true);
    (void)logs.Pump();
    CHECK(warnings.count == 1 && scene.rig.connection->LiveMaterialInstances() == 1);

    scene.SetParentReady(true);
    scene.RefreshParent(scene.parent);
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->adds.Size() == 1 && changes->removes.Size() == 1);
    CHECK(changes->removes[0] == failed);
    const render::RenderMaterialDesc* added =
        FindAdd(*changes, changes->adds[0].desc.sectionMaterials[0]);
    REQUIRE(added != nullptr);
    CHECK(added->parameters[GlowSlot].defaults[0] == 0.5);
    REQUIRE(Accept(scene.rig));
    (void)logs.Pump();
    CHECK(warnings.count == 1);
}

// 부모를 고쳐 저장하면 인스턴스도 같은 packet에서 교체된다: 새 표에서 이름으로 자리를 다시 찾고,
// 없어진 파라미터의 값은 다시 생길 때까지 쉰다. 부모의 옛 판은 교체가 받아들여지고 lane 표지가
// 도달한 뒤에 놓는다.
TEST(WorldIntegration_RenderSceneMaterialInstanceFollowsParentRefresh) {
    InstanceScene scene;
    ParentMaterial edited(ParentLayout::Edited);
    const render::RenderTextureRef target{SlotHandle{94, 1}};
    REQUIRE(edited.ready && scene.Begin(true));
    REQUIRE(scene.instance->SetScalar("Glow", 0.5f));
    REQUIRE(scene.instance->SetVector("Tint", LinearColor(1.0f, 0.5f, 0.25f, 1.0f)));
    REQUIRE(scene.instance->SetRenderTexture("Mask", target, {4, 2, 1}));
    REQUIRE(scene.Assign(scene.component, scene.instance));
    const render::SceneChangeList* changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->adds.Size() == 1);
    const render::RenderMaterialId id = changes->adds[0].desc.sectionMaterials[0];
    REQUIRE(Accept(scene.rig));

    scene.RefreshParent(edited);
    for (const bool accepted : {false, true}) {
        changes = scene.Build();
        REQUIRE(changes != nullptr);
        REQUIRE(changes->materialReplaces.Size() == 2);
        CHECK(changes->materialAdds.IsEmpty() && changes->materialUpdates.IsEmpty());
        CHECK(changes->adds.IsEmpty() && changes->removes.IsEmpty());
        const render::RenderMaterialDesc* replaced = FindMaterial(changes->materialReplaces, id);
        REQUIRE(replaced != nullptr && replaced->parameters.Size() == EditedParameters);
        CHECK(replaced->parameters[EditedGlowSlot].defaults[0] == 0.5);
        CHECK(replaced->parameters[EditedMaskSlot].texture == MaskRuntime);
        REQUIRE(replaced->textures.Size() == EditedInstanceTextures &&
                replaced->referencedTextureCount == EditedInstanceTextures);
        CHECK(replaced->textures[MaskRuntime] == target);
        scene.rig.connection->Commit(accepted);
        REQUIRE(scene.rig.Settle());
        CHECK(scene.rig.resources.released.materials == 0);
    }

    scene.rig.connection->Update();
    CHECK(scene.rig.resources.released.materials == 1);

    // 그 뒤의 값은 새 표에 갱신으로 간다.
    REQUIRE(scene.instance->SetScalar("Glow", 2.0f));
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    CHECK(changes->materialReplaces.IsEmpty());
    REQUIRE(changes->materialUpdates.Size() == 1);
    REQUIRE(changes->materialUpdates[0].parameters.Size() == EditedParameters);
    CHECK(changes->materialUpdates[0].parameters[EditedGlowSlot].defaults[0] == 2.0);
    REQUIRE(Accept(scene.rig));

    // 파라미터가 다시 생기면 넣어 둔 값이 돌아온다.
    scene.RefreshParent(scene.parent);
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    const render::RenderMaterialDesc* restored = FindMaterial(changes->materialReplaces, id);
    REQUIRE(restored != nullptr && restored->parameters.Size() == scene.parent.table.Size());
    CHECK(restored->parameters[GlowSlot].defaults[0] == 2.0);
    CHECK(restored->parameters[TintSlot].defaults[1] == 0.5);
    CHECK(restored->textures[MaskRuntime] == target);
    REQUIRE(Accept(scene.rig));
    CHECK(scene.rig.resources.released.materials == 2);
}

// 부모의 새 판이 읽는 중인 SVT를 기다리면 인스턴스도 옛 판에 남는다. 그동안 옛 판을 놓지 않고,
// 바꾼 값은 옛 판 배치의 갱신으로 바로 간다(렌더 텍스처의 주인은 옛 handle을 놓을 수 있다).
TEST(WorldIntegration_RenderSceneMaterialInstanceWaitsWithParentRefresh) {
    InstanceScene scene;
    ParentMaterial edited(ParentLayout::Edited);
    REQUIRE(edited.ready && scene.Begin(true));
    edited.info.sparseVolumeTextureAssets = Span<const AssetId>(&ParentVolume, 1);
    edited.desc.maxWorldPositionOffset = 5.0f;
    scene.parent.desc.maxWorldPositionOffset = 3.0f;
    material::MaterialPostProcessTraits traits;
    traits.priority = 7;
    scene.parent.desc.postProcess = &traits;
    const render::RenderTextureRef target{SlotHandle{94, 1}};
    const render::RenderTextureRef resized{SlotHandle{95, 1}};
    REQUIRE(scene.instance->SetScalar("Glow", 0.5f));
    REQUIRE(scene.instance->SetRenderTexture("Mask", target, {4, 2, 1}));
    REQUIRE(scene.Assign(scene.component, scene.instance));
    const render::SceneChangeList* changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->adds.Size() == 1);
    const render::RenderMaterialId id = changes->adds[0].desc.sectionMaterials[0];
    REQUIRE(Accept(scene.rig));

    scene.RefreshParent(edited);
    // 부모가 준 옛 후처리 속성은 새 판이 보인 뒤에 읽지 않는다.
    traits.priority = 0;
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    CHECK(changes->materialReplaces.IsEmpty() && changes->materialUpdates.IsEmpty());
    REQUIRE(Accept(scene.rig));

    REQUIRE(scene.instance->SetScalar("Glow", 1.0f));
    REQUIRE(scene.instance->SetRenderTexture("Mask", resized, {8, 4, 1}));
    for (const bool accepted : {false, true}) {
        changes = scene.Build();
        REQUIRE(changes != nullptr);
        CHECK(changes->materialReplaces.IsEmpty());
        REQUIRE(changes->materialUpdates.Size() == 1);
        const render::RenderMaterialUpdate& update = changes->materialUpdates[0];
        REQUIRE(update.id == id && update.parameters.Size() == scene.parent.table.Size());
        CHECK(update.parameters[GlowSlot].defaults[0] == 1.0);
        CHECK(update.parameters[MaskSlot].texture == MaskRuntime);
        REQUIRE(update.textures.Size() == InstanceTextures);
        CHECK(update.textures[MaskRuntime] == resized && update.textureExtents[MaskRuntime].x == 8);
        CHECK(update.sparseVolumeTextures.IsEmpty() && update.maxWorldPositionOffset == 3.0f);
        REQUIRE(update.postProcess != nullptr);
        CHECK(update.postProcess->priority == 7);
        scene.rig.connection->Commit(accepted);
        REQUIRE(scene.rig.Settle());
        CHECK(scene.rig.resources.released.materials == 0);
    }

    changes = scene.Build();
    REQUIRE(changes != nullptr);
    CHECK(changes->materialReplaces.IsEmpty() && changes->materialUpdates.IsEmpty());
    REQUIRE(Accept(scene.rig));

    scene.rig.resources.Ensure(ParentVolume).svtState = SparseVolumeTextureRenderState::Ready;
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->materialReplaces.Size() == 2 && changes->sparseVolumeTextureAdds.Size() == 1);
    const render::RenderMaterialDesc* replaced = FindMaterial(changes->materialReplaces, id);
    REQUIRE(replaced != nullptr && replaced->sparseVolumeTextures.Size() == 1);
    CHECK(replaced->sparseVolumeTextures[0] == changes->sparseVolumeTextureAdds[0].id);
    CHECK(replaced->parameters[EditedGlowSlot].defaults[0] == 1.0);
    REQUIRE(replaced->textures.Size() == EditedInstanceTextures);
    CHECK(replaced->textures[MaskRuntime] == resized && replaced->maxWorldPositionOffset == 5.0f);
    REQUIRE(Accept(scene.rig));
    CHECK(scene.rig.resources.released.materials == 1);
}

// 새 판을 실은 packet이 거절된 뒤 부모가 또 새 판을 기다리면, 렌더러가 모르는 배치의 갱신을 보내지
// 않는다. 바꾼 값은 다음 판과 함께 간다.
TEST(WorldIntegration_RenderSceneMaterialInstanceWaitsAfterRejectedRefresh) {
    InstanceScene scene;
    ParentMaterial edited(ParentLayout::Edited);
    REQUIRE(edited.ready && scene.Begin(true));
    REQUIRE(scene.instance->SetScalar("Glow", 0.5f));
    REQUIRE(scene.Assign(scene.component, scene.instance));
    REQUIRE(scene.Build() != nullptr);
    REQUIRE(Accept(scene.rig));

    scene.RefreshParent(edited);
    const render::SceneChangeList* changes = scene.Build();
    REQUIRE(changes != nullptr);
    CHECK(changes->materialReplaces.Size() == 2);
    scene.rig.connection->Commit(false);
    REQUIRE(scene.rig.Settle());

    scene.parent.info.sparseVolumeTextureAssets = Span<const AssetId>(&ParentVolume, 1);
    scene.RefreshParent(scene.parent);
    REQUIRE(scene.instance->SetScalar("Glow", 2.0f));
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    CHECK(changes->materialReplaces.IsEmpty() && changes->materialUpdates.IsEmpty());
    REQUIRE(Accept(scene.rig));

    scene.rig.resources.Ensure(ParentVolume).svtState = SparseVolumeTextureRenderState::Ready;
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->materialReplaces.Size() == 2);
    for (const render::RenderMaterialAdd& replaced : changes->materialReplaces) {
        REQUIRE(replaced.desc.parameters.Size() == scene.parent.table.Size());
        const double glow = replaced.desc.parameters[GlowSlot].defaults[0];
        CHECK(glow == 2.0 || glow == static_cast<double>(ParentGlow));
    }

    REQUIRE(Accept(scene.rig));
}

// 인스턴스가 그리는 텍스처의 새 판은 인스턴스만 교체하고, 부모가 쓰는 텍스처의 새 판은 부모와
// 인스턴스를 모두 교체한다. 옛 텍스처는 그 뒤에 놓는다.
TEST(WorldIntegration_RenderSceneMaterialInstanceFollowsTextureRefresh) {
    InstanceScene scene;
    REQUIRE(scene.Begin(true));
    FakeResources& resources = scene.rig.resources;
    FakeResources::Entry& first = resources.Ensure(FirstTexture);
    first.dimension = graphics::TextureDimension::Texture2D;
    first.textureState = TextureRenderState::Ready;
    first.textureWidth = 16;
    first.textureHeight = 8;
    REQUIRE(scene.instance->SetTexture("Mask", FirstTexture));
    REQUIRE(scene.Assign(scene.component, scene.instance));
    const render::SceneChangeList* changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->adds.Size() == 1);
    const render::RenderMaterialId id = changes->adds[0].desc.sectionMaterials[0];
    REQUIRE(Accept(scene.rig));

    // 다음 텍스처를 기다리는 중이어도 그리고 있는 텍스처의 새 판이 온다.
    REQUIRE(scene.instance->SetTexture("Mask", SecondTexture));
    first.textureWidth = 64;
    resources.listedTextures[0] = FirstTexture;
    for (const bool accepted : {false, true}) {
        changes = scene.Build();
        REQUIRE(changes != nullptr);
        REQUIRE(changes->materialReplaces.Size() == 1);
        CHECK(changes->materialUpdates.IsEmpty() && changes->materialReplaces[0].id == id);
        CHECK(changes->materialReplaces[0].desc.textureExtents[MaskRuntime].x == 64);
        scene.rig.connection->Commit(accepted);
        REQUIRE(scene.rig.Settle());
        CHECK(resources.released.textures == 0);
    }

    scene.rig.connection->Update();
    CHECK(resources.released.textures == 1);

    const render::RenderTextureRef moved{SlotHandle{95, 1}};
    scene.parent.desc.textures = Span<const render::RenderTextureRef>(&moved, ParentTextures);
    resources.listedTextures[0] = FlatAsset;
    resources.refilledMaterials[0] = ParentAsset;
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->materialReplaces.Size() == 2);
    const render::RenderMaterialDesc* replaced = FindMaterial(changes->materialReplaces, id);
    REQUIRE(replaced != nullptr);
    CHECK(replaced->textures[0] == moved);
    CHECK(replaced->textureExtents[MaskRuntime].x == 64);
    REQUIRE(Accept(scene.rig));
    CHECK(resources.released.textures == 2);
}

// CreateMaterialInstance는 지금 그리는 머티리얼을 부모로 만들고, 이미 걸려 있으면 그것을 준다.
// 메시를 읽기 전이면 NotReady, 머티리얼이 없는 슬롯이면 NotFound다. null을 걸면 인스턴스만 빠진다.
TEST(WorldIntegration_MeshComponentCreateMaterialInstance) {
    InstanceScene scene;
    REQUIRE(scene.Begin(true));
    auto bare = scene.rig.world->AddComponent<StaticMeshComponent>(scene.actor);
    REQUIRE(bare);
    REQUIRE(scene.rig.world->With<StaticMeshComponent>(
        bare.Value(), [](StaticMeshComponent& mesh) noexcept {
            CHECK(mesh.CreateMaterialInstance(-1).Error() == ErrorCode::InvalidArgument);
            CHECK(mesh.CreateMaterialInstance(0).Error() == ErrorCode::NotReady);
        }));
    REQUIRE(scene.rig.world->With<StaticMeshComponent>(
        scene.component, [&scene](StaticMeshComponent& mesh) noexcept {
            CHECK(mesh.CreateMaterialInstance(5).Error() == ErrorCode::NotFound);
            auto made = mesh.CreateMaterialInstance(0);
            REQUIRE(made);
            CHECK(made.Value()->Parent() == MaterialAsset);
            CHECK(mesh.MaterialInstance(0) == made.Value());
            auto again = mesh.CreateMaterialInstance(0);
            CHECK(again && again.Value() == made.Value());
            CHECK(mesh.SetMaterialInstance(-1, scene.instance).Error() ==
                  ErrorCode::InvalidArgument);
            CHECK(mesh.MaterialInstance(0) == made.Value());
            CHECK(mesh.SetMaterialInstance(0, nullptr));
            CHECK(!mesh.MaterialInstance(0) && mesh.RenderMaterialAsset(0) == MaterialAsset);
        }));
}

#if ROCKS_WITH_EDITOR_DATA
// 상세 패널에서 슬롯의 머티리얼을 바꾸면 그 슬롯의 동적 머티리얼은 빠진다(SetMaterial과 같다). 다른
// 필드의 편집은 그대로 둔다.
TEST(WorldIntegration_MeshComponentEditDropsMaterialInstance) {
    using component_edit_test_support::ComponentEditTarget;
    InstanceScene scene;
    REQUIRE(scene.Begin(true));
    REQUIRE(scene.Assign(scene.component, scene.instance));
    World& world = *scene.rig.world;
    ComponentEditTarget target{&world, &scene.rig.types, &scene.rig.allocator, scene.component,
                               GeneratedType<StaticMeshComponent>::Id()};
    const auto holds = [&]() noexcept {
        return target.Of<StaticMeshComponent>([&scene](StaticMeshComponent& mesh) noexcept {
            return mesh.MaterialInstance(0) == scene.instance;
        });
    };
    REQUIRE(target.Edit("multiBodyOverlap", true));
    world.FlushDeferredEditEffects();
    CHECK(holds());

    REQUIRE(target.EditAsset("overrideMaterials[0]", MaterialAsset));
    world.FlushDeferredEditEffects();
    CHECK(target.Of<StaticMeshComponent>([](StaticMeshComponent& mesh) noexcept {
        return !mesh.MaterialInstance(0) && mesh.RenderMaterialAsset(0) == MaterialAsset;
    }));
}
#endif

} // namespace scene_material_instance_tests_file
