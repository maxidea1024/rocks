#include "PlumeSpriteBatchSupport.h"

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/InitializerList.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumeSystem.generated.h>
#include <GraphicsTypes/TextureDimension.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <MaterialSchema/MaterialParameterType.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <MaterialSchema/MaterialTextureKind.h>
#include <MaterialSchema/MaterialTextureSlot.h>
#include <Plume/PlumeMaterialAttributeBinding.h>
#include <Plume/PlumeMaterialScalarParameter.h>
#include <Plume/PlumeMaterialStaticBoolParameter.h>
#include <Plume/PlumeMeshRenderInfo.h>
#include <Plume/PlumeMeshRenderInfoLookup.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeRender/PlumeRenderAssetLookup.h>
#include <RenderData/RenderMaterialDesc.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>
#include <WorldIntegration/Textures/TextureRenderInfo.h>
#include <TestSupport/Test.h>

#include "../Private/PlumeSpriteMaterials.h"

#include <string.h>

// PU6c4 Sprite 머티리얼 시험이다(Docs/Design/Plume/10-Renderers/10.18-Pu6cRenderData.ko.md 10.18.6·
// 10.18.9절): 머티리얼 칸이 준비될 때까지 묶음이 없고, 준비 실패는 엔진 기본 머티리얼로 그린다.
// User binding 머티리얼이 렌더러 머티리얼보다 먼저이고 바꾸면 행 자원을 바꾼다. 매개변수 덮어쓰기는
// UE 차례·값 규칙(vec2 빈 성분 1, 위치 w 1, 같은 매개변수는 나중 값)이고, 못 찾은 이름은 Warning 한
// 번, 머티리얼 판이 바뀌면 다시 찾는다. 텍스처는 Ready이고 종류가 맞을 때만 덮는다.
namespace plume_sprite_material_tests_file {

using namespace rocks;
using namespace rocks::plume_sprite_batch_test;

namespace {

constexpr int32 MaterialSpawnPerTick = 4;
constexpr uint64 MaterialFakeRegistry = 0x504c4d54ull;
constexpr ObjectHandle RendererMaterial{MaterialFakeRegistry, 1, 1};
constexpr ObjectHandle UserMaterial{MaterialFakeRegistry, 2, 1};
constexpr ObjectHandle MaskTexture{MaterialFakeRegistry, 3, 1};
// 시험 찾기가 모르는 객체다(머티리얼·텍스처 에셋이 아님).
constexpr ObjectHandle UnknownObject{MaterialFakeRegistry, 9, 1};
constexpr AssetId SpriteMaterialA{Guid{0x504c534d41540000ull, 1}};
constexpr AssetId SpriteMaterialB{Guid{0x504c534d41540000ull, 2}};
constexpr AssetId SpriteMask{Guid{0x504c535458000000ull, 3}};
constexpr uint32 MaskWidth = 64;
constexpr uint32 MaskHeight = 32;
// quiet NaN의 float bit다.
constexpr uint32 MaterialNaNBits = 0x7FC00000u;

// 시험 문구(PlumeRender·EnginePlume 경고 그대로)다.
constexpr const char* MissingParameterWarning = "Plume system {System} {RendererKind} renderer "
                                                "{Renderer} material has no {Kind} parameter named "
                                                "{Parameter}; the override is not applied";
constexpr const char* UserNotMaterialWarning =
    "Plume system {System} {RendererKind} renderer {Renderer} User material {Binding} is not a "
    "material "
    "asset; the renderer material is used";
constexpr const char* TextureKindWarning = "Plume system {System} {RendererKind} renderer "
                                           "{Renderer} material texture parameter {Parameter} gets "
                                           "a texture of another kind; the override is not applied";
constexpr const char* NonFiniteWarning = "Plume system {System} {RendererKind} renderer {Renderer} "
                                         "material parameter {Parameter} value is not "
                                         "finite; the override is not applied";
constexpr const char* IgnoredBindingWarning =
    "Plume {Kind} renderer {Renderer} material parameter {Parameter} binding {Variable} is "
    "ignored: {Reason}";
constexpr const char* StaticBoolWarning =
    "Plume {Kind} renderer {Renderer} has {Count} static bool material parameters; they need a "
    "cooked material instance and are not applied yet";

// 메시가 하나도 없는 메시 정보 찾기다(Sprite 시험).
struct NoMeshInfo final : PlumeMeshRenderInfoLookup {
    Result<PlumeMeshRenderInfoStatus> Find(ObjectHandle,
                                           PlumeMeshRenderInfo& out) const noexcept override {
        out.Clear();
        return Result<PlumeMeshRenderInfoStatus>::Success(PlumeMeshRenderInfoStatus::NotFound);
    }

    bool IsMaterial(ObjectHandle) const noexcept override {
        return false;
    }

    bool IsLiveMesh(ObjectHandle) const noexcept override {
        return false;
    }
};

// 시험 객체 handle을 에셋 id로 바꾼다.
struct SpriteMaterialLookup final : PlumeRenderAssetLookup {
    AssetId MaterialAsset(ObjectHandle object) const noexcept override {
        if (object == RendererMaterial) {
            return SpriteMaterialA;
        }

        return object == UserMaterial ? SpriteMaterialB : AssetId();
    }

    AssetId TextureAsset(ObjectHandle object) const noexcept override {
        return object == MaskTexture ? SpriteMask : AssetId();
    }

    // Sprite 시험은 메시를 쓰지 않는다.
    AssetId MeshAsset(ObjectHandle) const noexcept override {
        return AssetId();
    }

    Result<AssetLease> AcquireMeshLease(AssetId) const noexcept override {
        return Result<AssetLease>::Success(AssetLease());
    }

    const PlumeMeshRenderInfoLookup& MeshInfo() const noexcept override {
        return meshInfo;
    }

    NoMeshInfo meshInfo;
};

// 머티리얼 렌더 정보의 desc다(매개변수 표와 첫 artifact — blend·텍스처 slot).
struct SpriteMaterialDesc {
    SpriteMaterialDesc() noexcept : parameters(TestAllocator()), artifacts(TestAllocator()) {
    }

    bool Add(NamePool& names, StringView name, material::MaterialParameterType type) noexcept {
        auto interned = names.TryIntern(name);
        auto added = parameters.TryEmplaceBack(TestAllocator());
        if (!interned || !added) {
            return false;
        }

        added.Value()->name = interned.Value();
        added.Value()->type = type;
        return true;
    }

    // 첫 artifact를 blend와 텍스처 slot 하나(매개변수 textureParameter, 종류 kind)로 만든다.
    bool
    Finish(BlendMode blend, uint32 textureParameter = material::NoMaterialReference,
           material::MaterialTextureKind kind = material::MaterialTextureKind::Texture2D) noexcept {
        auto artifact = artifacts.TryEmplaceBack(TestAllocator());
        if (!artifact) {
            return false;
        }

        material::MaterialShaderTraits traits(TestAllocator());
        traits.blendMode = blend;
        if (!material::WriteMaterialShaderTraits(traits, artifact.Value()->traits)) {
            return false;
        }

        if (textureParameter != material::NoMaterialReference) {
            material::MaterialTextureSlot slot;
            slot.kind = kind;
            slot.parameter = textureParameter;
            if (!artifact.Value()->textures.TryPushBack(slot)) {
                return false;
            }
        }

        desc.parameters = parameters.View();
        desc.artifacts = artifacts.View();
        return true;
    }

    Array<material::MaterialParameterInfo> parameters;
    Array<material::MaterialArtifact> artifacts;
    render::RenderMaterialDesc desc;
};

// rig 시스템을 position·생성 정보 열, User 머티리얼·수 binding 선언과 Sprite 렌더러로 바꾼다
// (Begin 전).
void UseMaterialSystem(PlumeSceneRig& rig) noexcept {
    rig.source.options.positions = true;
    rig.source.options.spawnInfo = true;
    rig.source.AddUserInt("User.SpawnCount", MaterialSpawnPerTick);
    rig.source.AddUserInt("User.SpawnGroup", 0);
    const float strength = 3.0f;
    rig.source.AddUser(
        "User.Strength", PlumeTypeRegistry::Name(PlumeTypes::Float),
        Span<const uint8>(reinterpret_cast<const uint8*>(&strength), sizeof(strength)));
    const float tint[2] = {0.25f, 0.5f};
    rig.source.AddUser("User.Tint", PlumeTypeRegistry::Name(PlumeTypes::Vec2),
                       Span<const uint8>(reinterpret_cast<const uint8*>(tint), sizeof(tint)));
    // 위치 저장 값은 double 셋이다(PlumeParameterArchive).
    const double spot[3] = {};
    rig.source.AddUser("User.Spot", PlumeTypeRegistry::Name(PlumeTypes::Position),
                       Span<const uint8>(reinterpret_cast<const uint8*>(spot), sizeof(spot)));
    rig.source.AddUserInt("User.Count", 7);
}

// 객체 User 선언(User.Glow — Material)이 든 시스템을 에셋 Registry 안에 둔다. 저장 형식은 객체
// 선언마다 userParameterObjects 원소가 있어야 하는데 그 배열은 Registry로만 채운다
// (EnginePlumeObjectScene.h와 같은 길). rig의 손 조립 User 선언을 옮긴 뒤 Glow(기본 객체 없음)를
// 더하고 rig가 그것으로 실행 데이터를 만들게 한다. rig보다 먼저 선언한다(Begin 동안 살아 있어야
// 한다).
struct MaterialSystemHost {
    bool Attach(PlumeSceneRig& rig) noexcept {
        if (!env.Ready() || !RegisterPlumeTypes(env.modules).IsOk()) {
            return false;
        }

        ObjectRegistry& registry = *env.source;
        auto made = NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(PackageId),
                               PackageKind::Editor);
        if (!made) {
            return false;
        }

        package = made.Value().Handle();
        packageRoot = Move(made.Value());
        system = asset_test::Make<Asset>(registry, TypeIdOf<PlumeSystem>(), package, "");
        if (system.IsNull()) {
            return false;
        }

        auto glowName = rig.source.names.TryIntern("User.Glow");
        auto glowType = rig.source.names.TryIntern(PlumeTypeRegistry::Name(PlumeTypes::Material));
        if (!glowName || !glowType) {
            return false;
        }

        const bool filled =
            asset_test::WithBorrow<PlumeSystem>(registry, system, [&](PlumeSystem& value) noexcept {
                value.determinism = rig.source.system.determinism;
                value.randomSeed = rig.source.system.randomSeed;
                for (const PlumeStoredParameter& stored : rig.source.system.userParameters) {
                    auto added = value.userParameters.TryEmplaceBack(TestAllocator());
                    if (!added || !added.Value()->value.TryAppend(stored.value.View())) {
                        return false;
                    }

                    added.Value()->name = stored.name;
                    added.Value()->type = stored.type;
                }

                auto glow = value.userParameters.TryEmplaceBack(TestAllocator());
                if (!glow) {
                    return false;
                }

                glow.Value()->name = glowName.Value();
                glow.Value()->type = glowType.Value();
                return registry
                    .AddReference(registry.OwnerAccess(), system, value.userParameterObjects,
                                  ObjectHandle{})
                    .IsOk();
            });
        if (!filled) {
            return false;
        }

        rig.systemOverride = asset_test::Pointer<PlumeSystem>(registry, system);
        return rig.systemOverride != nullptr;
    }

    static constexpr uint64 PackageId = 0x9172;
    asset_test::AssetEnv env;
    RootRef<Package> packageRoot;
    ObjectHandle package{};
    ObjectHandle system{};
};

Name Intern(PlumeSceneRig& rig, StringView text) noexcept {
    auto interned = rig.source.names.TryIntern(text);
    return interned ? interned.Value() : Name();
}

// attributeBindings에 binding 하나를 더한다.
bool AddBinding(PlumeSceneRig& rig, PlumeSpriteRendererProperties& sprite, StringView parameter,
                StringView variable, PlumeTypeId type, StringView child = StringView()) noexcept {
    auto added = sprite.materialParameters.attributeBindings.TryEmplaceBack(TestAllocator());
    if (!added) {
        return false;
    }

    added.Value()->materialParameterName = Intern(rig, parameter);
    return added.Value()->variableName.TryAssign(variable).IsOk() &&
           added.Value()->variableType.TryAssign(PlumeTypeRegistry::Name(type)).IsOk() &&
           added.Value()->childVariableName.TryAssign(child).IsOk();
}

bool AddScalar(PlumeSceneRig& rig, PlumeSpriteRendererProperties& sprite, StringView parameter,
               float value) noexcept {
    PlumeMaterialScalarParameter scalar;
    scalar.materialParameterName = Intern(rig, parameter);
    scalar.value = value;
    return sprite.materialParameters.scalarParameters.TryPushBack(scalar).IsOk();
}

// Begin 뒤 rig.data를 Sprite 렌더러 하나(edit가 속성을 고침)로 만들고 실행 설정 머티리얼 사본을
// patch로 고친다(렌더러 material handle·상수 텍스처는 시험이 사본에 직접 둔다 — 객체 참조 필드는
// Registry만 쓴다).
template <class Edit, class Patch>
bool MakeMaterialData(PlumeSceneRig& rig, Edit&& edit, Patch&& patch) noexcept {
    PlumeSpriteRendererProperties sprite(TestAllocator());
    if (!edit(sprite)) {
        return false;
    }

    const PlumeRendererProperties* list[] = {&sprite};
    PlumeSlotRenderers slots[1];
    slots[0].renderers = list;
    PlumeSystemRuntimeInput input = rig.source.Input();
    if (rig.systemOverride != nullptr) {
        input.system = rig.systemOverride;
    }

    input.emitterRenderers = Span<const PlumeSlotRenderers>(slots, 1);
    input.renderDefaults.preciseMotionVectors = false;
    auto made = MakePlumeSystemRuntimeData(rig.source.Compiled(), input, TestAllocator());
    if (!made || made.Value()->spriteRenderers.Size() != 1 ||
        !patch(made.Value()->spriteRenderers[0].material)) {
        return false;
    }

    rig.data = SharedPtr<const PlumeSystemRuntimeData>(Move(made.Value()));
    return true;
}

// 렌더러 material만 둔다.
bool UseRendererMaterial(PlumeRendererMaterialSettings& material) noexcept {
    material.material = RendererMaterial;
    return true;
}

bool KeepProperties(PlumeSpriteRendererProperties&) noexcept {
    return true;
}

const render::RenderParticleFrame& ParticlesOf(const RenderSceneFrame& frame) noexcept {
    return frame.packets[0].particles;
}

// 효과를 띄우고 첫 프레임을 받아들인다(행이 실리고 행 자원을 보냈다).
ObjectHandle StartEffect(PlumeSceneRig& rig) noexcept {
    const ObjectHandle component = rig.Spawn();
    if (component.IsNull() || !rig.Load(component)) {
        return {};
    }

    RenderSceneFrame frame;
    return rig.Frame(frame) && rig.Accept() ? component : ObjectHandle{};
}

// 효과 표현의 첫 렌더러 상태다.
const PlumeRendererState* FirstState(PlumeSceneRig& rig, ObjectHandle component) noexcept {
    const EffectSceneProxy* proxy = rig.plumeScene->FindEffect(component);
    return proxy != nullptr && proxy->renderers.Size() == 1 ? &proxy->renderers[0] : nullptr;
}

// 효과 표현이 마지막으로 보낸 머티리얼이 asset 하나인가.
bool SentMaterial(PlumeSceneRig& rig, ObjectHandle component, AssetId asset) noexcept {
    const EffectSceneProxy* proxy = rig.plumeScene->FindEffect(component);
    return proxy != nullptr && proxy->sentMaterials.Size() == 1 &&
           proxy->sentMaterials[0] == SceneMaterialRef(asset);
}

} // namespace

// 머티리얼 칸이 준비 중이면 묶음이 없고, 준비되면 그 렌더 id로 그린다. 준비 실패는 엔진 기본
// 머티리얼(null id)로 그린다.
TEST(PlumeRender_SpriteMaterialReady) {
    SpriteMaterialLookup lookup;
    MaterialSystemHost host;
    PlumeSceneRig rig;
    UseMaterialSystem(rig);
    REQUIRE(host.Attach(rig));
    REQUIRE((rig.Begin() && rig.Prime()));
    rig.plumeScene->SetRenderAssetLookup(&lookup);
    REQUIRE(MakeMaterialData(rig, KeepProperties, UseRendererMaterial));
    const ObjectHandle component = StartEffect(rig);
    REQUIRE(!component.IsNull());
    CHECK(SentMaterial(rig, component, SpriteMaterialA));

    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(ParticlesOf(frame).batches.IsEmpty());
    REQUIRE(rig.Accept());

    rig.resources.Ensure(SpriteMaterialA).state = MaterialRenderState::Ready;
    REQUIRE(rig.Frame(frame));
    REQUIRE(ParticlesOf(frame).batches.Size() == 1);
    const render::RenderParticleBatch& batch = ParticlesOf(frame).batches[0];
    CHECK(!batch.material.IsNull());
    CHECK(batch.material == rig.connection->MaterialIdOf(SpriteMaterialA));
    CHECK(batch.overrideCount == 0);
    CHECK(ParticlesOf(frame).materialOverrides.IsEmpty());
    // 공용 기술(시험 기본 desc)은 반투명 blend가 아니라 Automatic pixel coverage가 꺼진다.
    CHECK(!batch.sprite.pixelCoverage);
    REQUIRE(rig.Accept());

    rig.resources.Ensure(SpriteMaterialA).state = MaterialRenderState::Failed;
    REQUIRE(rig.Frame(frame));
    REQUIRE(ParticlesOf(frame).batches.Size() == 1);
    CHECK(ParticlesOf(frame).batches[0].material.IsNull());
    REQUIRE(rig.Accept());
}

// User binding 값이 머티리얼이면 렌더러 material보다 먼저다. 바꾸면 행 자원을 새 머티리얼로 바꾸고
// 옛 머티리얼은 받아들여진 뒤 놓는다. 값을 비우면 렌더러 material로 돌아가고, 머티리얼이 아닌 값은
// Warning 한 번 뒤 렌더러 material이다.
TEST(PlumeRender_SpriteMaterialUserBinding) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    SpriteMaterialLookup lookup;
    MaterialSystemHost host;
    PlumeSceneRig rig;
    UseMaterialSystem(rig);
    REQUIRE(host.Attach(rig));
    REQUIRE((rig.Begin() && rig.Prime()));
    rig.plumeScene->SetRenderAssetLookup(&lookup);
    rig.resources.Ensure(SpriteMaterialA).state = MaterialRenderState::Ready;
    rig.resources.Ensure(SpriteMaterialB).state = MaterialRenderState::Ready;
    const auto edit = [&rig](PlumeSpriteRendererProperties& sprite) noexcept {
        sprite.materialUserParamBinding.name = Intern(rig, "User.Glow");
        return true;
    };
    REQUIRE(MakeMaterialData(rig, edit, UseRendererMaterial));
    const ObjectHandle component = StartEffect(rig);
    REQUIRE(!component.IsNull());
    CHECK(SentMaterial(rig, component, SpriteMaterialA));

    PlumeSystemInstance* instance = rig.InstanceOf(component);
    REQUIRE(instance != nullptr);
    REQUIRE(instance->Users().SetObject("User.Glow", UserMaterial));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(SentMaterial(rig, component, SpriteMaterialB));
    REQUIRE(rig.Accept());
    REQUIRE(rig.Frame(frame));
    REQUIRE(ParticlesOf(frame).batches.Size() == 1);
    CHECK(ParticlesOf(frame).batches[0].material == rig.connection->MaterialIdOf(SpriteMaterialB));
    REQUIRE(rig.Accept());
    // 옛 머티리얼은 새 목록 뒤의 packet이 받아들여진 다음 놓인다.
    REQUIRE((rig.Frame(frame) && rig.Accept()));
    CHECK(rig.connection->MaterialIdOf(SpriteMaterialA).IsNull());

    REQUIRE(instance->Users().SetObject("User.Glow", ObjectHandle{}));
    REQUIRE((rig.Frame(frame) && rig.Accept()));
    CHECK(SentMaterial(rig, component, SpriteMaterialA));

    REQUIRE(instance->Users().SetObject("User.Glow", UnknownObject));
    REQUIRE((rig.Frame(frame) && rig.Accept()));
    REQUIRE((rig.Frame(frame) && rig.Accept()));
    CHECK(SentMaterial(rig, component, SpriteMaterialA));
    CHECK(logs.Count(UserNotMaterialWarning) == 1);
}

// 덮어쓰기: binding → scalar 차례, 같은 매개변수는 나중 값, vec2 빈 성분 1, 위치 w 1. 모르는 이름과
// 종류가 맞지 않는 이름(static)은 Warning 한 번이고 빠진다. 지원하지 않는 binding 타입·하위 값·
// static bool은 실행 설정을 만들 때 Warning이다. 머티리얼 판이 바뀌면 번호를 다시 찾는다.
// Automatic pixel coverage는 blend로 푼다(Additive RGBA, TranslucentColoredTransmittance alpha).
TEST(PlumeRender_SpriteMaterialOverrides) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    SpriteMaterialLookup lookup;
    // 렌더 자원 항목이 desc를 가리키므로 rig보다 먼저 선언한다(rig가 먼저 사라진다).
    SpriteMaterialDesc first;
    SpriteMaterialDesc second;
    MaterialSystemHost host;
    PlumeSceneRig rig;
    UseMaterialSystem(rig);
    REQUIRE(host.Attach(rig));
    REQUIRE((rig.Begin() && rig.Prime()));
    rig.plumeScene->SetRenderAssetLookup(&lookup);
    REQUIRE(first.Add(rig.source.names, "Glow", material::MaterialParameterType::Scalar));
    REQUIRE(first.Add(rig.source.names, "Tint", material::MaterialParameterType::Vector));
    REQUIRE(first.Add(rig.source.names, "Spot", material::MaterialParameterType::DoubleVector));
    REQUIRE(first.Add(rig.source.names, "Mode", material::MaterialParameterType::StaticSwitch));
    REQUIRE(first.Add(rig.source.names, "Flicker", material::MaterialParameterType::DynamicBool));
    REQUIRE(first.Finish(BlendMode::Additive));
    FakeResources::Entry& entry = rig.resources.Ensure(SpriteMaterialA);
    entry.state = MaterialRenderState::Ready;
    entry.desc = &first.desc;
    const auto edit = [&rig](PlumeSpriteRendererProperties& sprite) noexcept {
        sprite.pixelCoverageMode = PlumePixelCoverageMode::Automatic;
        sprite.pixelCoverageBlend = 0.5f;
        PlumeMaterialStaticBoolParameter flag;
        return AddBinding(rig, sprite, "Glow", "User.Strength", PlumeTypes::Float) &&
               AddBinding(rig, sprite, "Tint", "User.Tint", PlumeTypes::Vec2) &&
               AddBinding(rig, sprite, "Spot", "User.Spot", PlumeTypes::Position) &&
               AddBinding(rig, sprite, "Count", "User.Count", PlumeTypes::Int) &&
               AddBinding(rig, sprite, "Port", "User.Strength", PlumeTypes::Float, "Output") &&
               AddScalar(rig, sprite, "Glow", 2.0f) && AddScalar(rig, sprite, "Flicker", 1.0f) &&
               AddScalar(rig, sprite, "Missing", 5.0f) && AddScalar(rig, sprite, "Mode", 1.0f) &&
               sprite.materialParameters.staticBoolParameters.TryPushBack(flag).IsOk();
    };
    REQUIRE(MakeMaterialData(rig, edit, UseRendererMaterial));
    CHECK(logs.Count(IgnoredBindingWarning) == 2);
    CHECK(logs.Count(StaticBoolWarning) == 1);
    const PlumeRendererMaterialSettings& settings = rig.data->spriteRenderers[0].material;
    // binding 셋 + scalar 넷(빠진 binding 둘은 항목이 없다).
    REQUIRE(settings.entries.Size() == 7);
    REQUIRE(settings.entryNames.Size() == 7);
    CHECK(settings.entryNames[0].View() == "Glow");
    CHECK(settings.entries[2].kind == PlumeSpriteMaterialValueKind::Position);
    CHECK(settings.entries[2].bound);
    CHECK(!settings.entries[3].bound);
    CHECK(settings.valueBindings.Size() == 3);

    const ObjectHandle component = StartEffect(rig);
    REQUIRE(!component.IsNull());
    PlumeSystemInstance* instance = rig.InstanceOf(component);
    REQUIRE(instance != nullptr);
    REQUIRE(instance->Users().SetPosition("User.Spot", Vec3d(10.0, 20.0, 30.0)));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(rig.Accept());
    REQUIRE(rig.Frame(frame));
    const render::RenderParticleFrame& particles = ParticlesOf(frame);
    REQUIRE(particles.batches.Size() == 1);
    const render::RenderParticleBatch& batch = particles.batches[0];
    REQUIRE(batch.overrideCount == 4);
    REQUIRE(particles.materialOverrides.Size() == 4);
    const Span<const render::RenderParticleMaterialOverride> overrides =
        particles.materialOverrides.Slice(batch.firstOverride, batch.overrideCount);
    CHECK(overrides[0].parameter == 0);
    CHECK(overrides[0].value == Vec4(2.0f, 0.0f, 0.0f, 0.0f));
    CHECK(overrides[1].parameter == 1);
    CHECK(overrides[1].value == Vec4(0.25f, 0.5f, 1.0f, 1.0f));
    CHECK(overrides[2].parameter == 2);
    CHECK(overrides[2].value == Vec4(10.0f, 20.0f, 30.0f, 1.0f));
    CHECK(overrides[3].parameter == 4);
    CHECK(overrides[3].value == Vec4(1.0f, 0.0f, 0.0f, 0.0f));
    CHECK(batch.sprite.pixelCoverage);
    CHECK(batch.sprite.pixelCoverageColorBlend == Vec4(0.5f, 0.5f, 0.5f, 0.5f));
    CHECK(logs.Count(MissingParameterWarning) == 2);
    REQUIRE(rig.Accept());

    // 새 판: 매개변수 차례가 바뀌고 blend가 반투명 전용이다. 경고는 되풀이하지 않는다.
    REQUIRE(second.Add(rig.source.names, "Tint", material::MaterialParameterType::Vector));
    REQUIRE(second.Add(rig.source.names, "Glow", material::MaterialParameterType::Scalar));
    REQUIRE(second.Add(rig.source.names, "Spot", material::MaterialParameterType::Vector));
    REQUIRE(second.Add(rig.source.names, "Flicker", material::MaterialParameterType::Scalar));
    REQUIRE(second.Finish(BlendMode::TranslucentColoredTransmittance));
    entry.desc = &second.desc;
    entry.revision = 2;
    REQUIRE(rig.Frame(frame));
    REQUIRE(ParticlesOf(frame).batches.Size() == 1);
    const render::RenderParticleBatch& next = ParticlesOf(frame).batches[0];
    REQUIRE(next.overrideCount == 4);
    const Span<const render::RenderParticleMaterialOverride> renumbered =
        ParticlesOf(frame).materialOverrides.Slice(next.firstOverride, next.overrideCount);
    CHECK(renumbered[0].parameter == 1);
    CHECK(renumbered[1].parameter == 0);
    CHECK(renumbered[2].parameter == 2);
    CHECK(renumbered[3].parameter == 3);
    CHECK(next.sprite.pixelCoverageColorBlend == Vec4(0.0f, 0.0f, 0.0f, 0.5f));
    CHECK(logs.Count(MissingParameterWarning) == 2);
    const PlumeRendererState* state = FirstState(rig, component);
    REQUIRE(state != nullptr);
    CHECK(state->material.revision == 2);
    REQUIRE(rig.Accept());
}

// 상수 텍스처는 행 텍스처 칸으로 잡고, Ready이고 매개변수 slot 종류와 같은 텍스처일 때만 덮는다.
// 종류가 다르면 Warning 한 번 뒤 덮지 않는다.
TEST(PlumeRender_SpriteMaterialTextures) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    SpriteMaterialLookup lookup;
    SpriteMaterialDesc desc;
    MaterialSystemHost host;
    PlumeSceneRig rig;
    UseMaterialSystem(rig);
    REQUIRE(host.Attach(rig));
    REQUIRE((rig.Begin() && rig.Prime()));
    rig.plumeScene->SetRenderAssetLookup(&lookup);
    REQUIRE(desc.Add(rig.source.names, "Mask", material::MaterialParameterType::Texture));
    REQUIRE(desc.Finish(BlendMode::Translucent, 0, material::MaterialTextureKind::Texture2D));
    FakeResources::Entry& entry = rig.resources.Ensure(SpriteMaterialA);
    entry.state = MaterialRenderState::Ready;
    entry.desc = &desc.desc;
    const Name mask = Intern(rig, "Mask");
    const auto patch = [mask](PlumeRendererMaterialSettings& material) noexcept {
        material.material = RendererMaterial;
        PlumeSpriteMaterialEntry texture;
        texture.parameter = mask;
        texture.kind = PlumeSpriteMaterialValueKind::Texture;
        texture.texture = MaskTexture;
        String name(TestAllocator());
        return name.TryAssign("Mask").IsOk() && material.entries.TryPushBack(texture).IsOk() &&
               material.entryNames.TryPushBack(Move(name)).IsOk();
    };
    REQUIRE(MakeMaterialData(rig, KeepProperties, patch));
    const ObjectHandle component = StartEffect(rig);
    REQUIRE(!component.IsNull());
    const EffectSceneProxy* proxy = rig.plumeScene->FindEffect(component);
    REQUIRE(proxy != nullptr);
    REQUIRE(proxy->sentTextures.Size() == 1);
    CHECK(proxy->sentTextures[0] == SpriteMask);
    const PlumeRendererState* state = FirstState(rig, component);
    REQUIRE(state != nullptr);
    CHECK(state->material.textureAssets[0] == SpriteMask);

    // 텍스처가 아직 Ready가 아니면 덮지 않는다(묶음은 낸다).
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(ParticlesOf(frame).batches.Size() == 1);
    CHECK(ParticlesOf(frame).batches[0].overrideCount == 0);
    REQUIRE(rig.Accept());

    FakeResources::Entry& texture = rig.resources.Ensure(SpriteMask);
    texture.textureState = TextureRenderState::Ready;
    texture.dimension = graphics::TextureDimension::Texture2D;
    texture.textureWidth = MaskWidth;
    texture.textureHeight = MaskHeight;
    REQUIRE(rig.Frame(frame));
    REQUIRE(ParticlesOf(frame).batches.Size() == 1);
    const render::RenderParticleBatch& batch = ParticlesOf(frame).batches[0];
    REQUIRE(batch.overrideCount == 1);
    const render::RenderParticleMaterialOverride& value =
        ParticlesOf(frame).materialOverrides[batch.firstOverride];
    CHECK(value.parameter == 0);
    CHECK(!value.texture.IsNull());
    const render::RenderTextureExtent extent{MaskWidth, MaskHeight, 1};
    CHECK(value.textureExtent == extent);
    // Translucent는 alpha만이다(Automatic 기본, pixelCoverageBlend 1).
    CHECK(batch.sprite.pixelCoverageColorBlend == Vec4(0.0f, 0.0f, 0.0f, 1.0f));
    REQUIRE(rig.Accept());

    texture.dimension = graphics::TextureDimension::TextureCube;
    REQUIRE((rig.Frame(frame) && rig.Accept()));
    REQUIRE(rig.Frame(frame));
    REQUIRE(ParticlesOf(frame).batches.Size() == 1);
    CHECK(ParticlesOf(frame).batches[0].overrideCount == 0);
    CHECK(logs.Count(TextureKindWarning) == 1);
    REQUIRE(rig.Accept());
}

// 유한하지 않은 값은 그 항목만 빼고 Warning 한 번이다(PUD439). 다른 항목은 그대로 싣는다.
TEST(PlumeRender_SpriteMaterialNonFinite) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    SpriteMaterialLookup lookup;
    SpriteMaterialDesc desc;
    MaterialSystemHost host;
    PlumeSceneRig rig;
    UseMaterialSystem(rig);
    REQUIRE(host.Attach(rig));
    REQUIRE((rig.Begin() && rig.Prime()));
    rig.plumeScene->SetRenderAssetLookup(&lookup);
    REQUIRE(desc.Add(rig.source.names, "Glow", material::MaterialParameterType::Scalar));
    REQUIRE(desc.Add(rig.source.names, "Tint", material::MaterialParameterType::Vector));
    REQUIRE(desc.Finish(BlendMode::Translucent));
    FakeResources::Entry& entry = rig.resources.Ensure(SpriteMaterialA);
    entry.state = MaterialRenderState::Ready;
    entry.desc = &desc.desc;
    float nan = 0.0f;
    memcpy(&nan, &MaterialNaNBits, sizeof(nan));
    const auto edit = [&rig, nan](PlumeSpriteRendererProperties& sprite) noexcept {
        return AddBinding(rig, sprite, "Tint", "User.Tint", PlumeTypes::Vec2) &&
               AddScalar(rig, sprite, "Glow", nan);
    };
    REQUIRE(MakeMaterialData(rig, edit, UseRendererMaterial));
    const ObjectHandle component = StartEffect(rig);
    REQUIRE(!component.IsNull());
    for (uint32 frameIndex = 0; frameIndex < 2; ++frameIndex) {
        RenderSceneFrame frame;
        REQUIRE(rig.Frame(frame));
        const render::RenderParticleFrame& particles = ParticlesOf(frame);
        REQUIRE(particles.batches.Size() == 1);
        const render::RenderParticleBatch& batch = particles.batches[0];
        REQUIRE(batch.overrideCount == 1);
        const render::RenderParticleMaterialOverride& tint =
            particles.materialOverrides[batch.firstOverride];
        CHECK(tint.parameter == 1);
        CHECK(tint.value == Vec4(0.25f, 0.5f, 1.0f, 1.0f));
        REQUIRE(rig.Accept());
    }

    CHECK(logs.Count(NonFiniteWarning) == 1);
}

} // namespace plume_sprite_material_tests_file
