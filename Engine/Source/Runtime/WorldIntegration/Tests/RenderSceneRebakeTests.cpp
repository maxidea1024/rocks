#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <StaticLightingWorld/LightingValidityProvider.h>
#include <StaticLightingWorld/LightingValidityTable.h>
#include <World/Lights/SkyLightComponent.generated.h>
#include <World/Lights/SkyLightComponent.h>
#include "RenderSceneLitTestSupport.h"

// 다시 구운 조명 파일이 렌더 장면에 이르는 길의 시험이다(Docs/Design/Ignis 14.16.3절 "새 판으로
// 옮기기"): AssetManager가 새 판으로 바꾸면 장면을 짓는 프레임이 등록부에 새 자료를 요청시키고,
// 물체는 옛 라이트맵 → 굽지 않은 모습 → 새 라이트맵으로 바뀐다.
using namespace rocks;
namespace render_scene_rebake_tests {

using namespace rocks::render_scene_lit_test;

// 라이트맵을 쓰는 정적 메시 하나와 Static sky light를 가진 주 Level의 장면이다. 에셋을 다시 저장할
// 수 있다.
struct RebakeRig {
    explicit RebakeRig(AssetEnv& env) noexcept : lit(env) {
        lit.scene.isRefreshable = true;
    }

    // 첫 자료의 텍스처까지 준비해 시작하고, 물체가 라이트맵으로 그려질 때까지 돌린다.
    bool Begin() noexcept {
        if (!lit.Connect() || !lit.scene.MakeAuthor()) {
            return false;
        }

        const AuthoredLevel source = lit.scene.Author(true);
        const ObjectHandle authored = lit.AuthorStaticMesh(source);
        const ObjectHandle sky = lit.scene.AuthorLight<SkyLightComponent>(source);
        if (authored.IsNull() || sky.IsNull() || !lit.scene.MakeStatic(sky)) {
            return false;
        }

        spec = SpecOf(LitAId, 1);
        spec.instanceKey = lit.scene.AuthoredKey(authored);
        lit.resources.meshDesc.texCoordCount = 1;
        lit.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
        MakeTexturesReady(lit.resources);
        level = lit.Play(source, spec, [&](ObjectHandle) noexcept {
            const ObjectHandle mesh = lit.scene.FindComponent(spec.instanceKey);
            return SetTestMesh(*lit.scene.world, lit.allocator, mesh, MaterialAsset);
        });
        return !level.IsNull() && Advance() && Advance() && !atlas.IsNull();
    }

    // 다시 구운 판을 저장한다. 텍스처는 새 id다.
    bool Rebake() noexcept {
        LitSpec rebaked = spec;
        rebaked.round = 1;
        return next.Write(rebaked) && lit.scene.Save(next.scene, {LitAId});
    }

    void MakeNextTexturesReady() noexcept {
        for (const usize index : {usize{0}, usize{2}, usize{3}}) {
            SetTextureState(lit.resources, LitNextTextureIds[index], TextureRenderState::Ready);
        }
    }

    // 한 프레임을 돌리고, 화면에 있는 물체의 atlas와 하늘 확산을 packet대로 바꾼다.
    bool Advance() noexcept {
        if (!lit.Frame(frame) || frame.packets.Size() != 1u) {
            return false;
        }

        const render::SceneChangeList& changes = frame.packets[0].changes;
        // 물체는 늘 하나다. 화면에서 빠지는 프레임이 없다.
        const usize removed = instance.IsNull() ? 0u : 1u;
        if (!changes.adds.IsEmpty()) {
            CHECK((changes.adds.Size() == 1u && changes.removes.Size() == removed));
            instance = changes.adds[0].id;
            atlas = changes.adds[0].desc.staticLighting.atlas;
            ++replacements;
        } else {
            CHECK(changes.removes.IsEmpty());
        }

        if (changes.skyLightChanged) {
            diffuse = changes.skyLight.diffuse;
        }

        atlasRemoves += static_cast<uint32>(changes.lightmapAtlasRemoves.Size());
        pendingLoads = changes.pendingLoads;
        return true;
    }

    bool End() noexcept {
        return lit.subsystem->AttachConnection(nullptr).IsOk();
    }

    LitRenderRig lit;
    LitVersion next;
    LitSpec spec;
    ObjectHandle level;
    RenderSceneFrame frame;
    // 화면에 있는 물체와 그 라이트맵이다(굽지 않은 것이면 null).
    render::RenderInstanceId instance;
    render::RenderLightmapAtlasId atlas;
    render::RenderSkyLightDiffuse diffuse = render::RenderSkyLightDiffuse::Dynamic;
    uint32 replacements = 0;
    uint32 atlasRemoves = 0;
    uint64 pendingLoads = 0;
};

// 옛 자료와 옛 atlas를 다른 곳(다른 World)이 쓰고 있어도 새 atlas로 바뀐다. 새 자료를 읽는 동안은
// 옛 라이트맵으로 그린다. 장면을 짓는 프레임이 새 판을 요청시키므로 따로 부를 것이 없다.
TEST(WorldIntegration_RebakedLightingReplacesAtlas) {
    AssetEnv env;
    REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
    RebakeRig rig(env);
    REQUIRE(rig.Begin());
    const render::RenderLightmapAtlasId oldAtlas = rig.atlas;
    CHECK(rig.diffuse == render::RenderSkyLightDiffuse::Baked);
    RenderLightmapAtlasKey oldKey;
    oldKey.coefficients = FixedId(LitTextureIds[0]);
    oldKey.skyOcclusion = FixedId(LitTextureIds[2]);
    oldKey.staticShadow = FixedId(LitTextureIds[3]);
    auto shared = rig.lit.connection->UseLightmapAtlas(oldKey);
    REQUIRE((shared && shared.Value() == oldAtlas));
    AssetLease held;
    REQUIRE(rig.lit.scene.MakeResident(LitAId, held));

    const uint32 before = rig.replacements;
    REQUIRE((rig.Rebake() && rig.Advance() && rig.Advance()));
    CHECK((rig.replacements == before && rig.atlas == oldAtlas));

    // 새 자료가 올랐지만 새 텍스처를 아직 그릴 수 없다.
    REQUIRE((rig.lit.scene.rig.Settle() && rig.Advance()));
    CHECK((rig.replacements == before + 1 && rig.atlas.IsNull()));
    CHECK(rig.diffuse == render::RenderSkyLightDiffuse::Dynamic);
    REQUIRE(rig.Advance());
    CHECK((rig.replacements == before + 1 && rig.pendingLoads != 0u));

    rig.MakeNextTexturesReady();
    REQUIRE((rig.Advance() && rig.Advance()));
    CHECK((rig.replacements == before + 2 && !rig.atlas.IsNull() && !(rig.atlas == oldAtlas)));
    CHECK(rig.diffuse == render::RenderSkyLightDiffuse::Baked);
    // 옛 atlas는 다른 곳이 놓아야 빠진다.
    CHECK(rig.atlasRemoves == 0u);
    rig.lit.connection->UnuseLightmapAtlas(oldKey);
    REQUIRE(rig.Advance());
    CHECK((rig.atlasRemoves == 1u && rig.replacements == before + 2));
    REQUIRE(rig.End());
}

// 텍스처만 다시 저장하면 물체를 다시 놓지 않고 빈 프레임도 없다.
TEST(WorldIntegration_SavedLightmapTextureKeepsLighting) {
    AssetEnv env;
    REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
    RebakeRig rig(env);
    REQUIRE(rig.Begin());
    const render::RenderLightmapAtlasId atlas = rig.atlas;
    const uint32 before = rig.replacements;
    REQUIRE(rig.lit.scene.Refresh({LitTextureIds[0]}));
    constexpr uint32 Frames = 4;
    for (uint32 frame = 0; frame < Frames; ++frame) {
        REQUIRE(rig.Advance());
        CHECK((rig.replacements == before && rig.atlas == atlas && rig.atlasRemoves == 0u));
        CHECK(rig.diffuse == render::RenderSkyLightDiffuse::Baked);
        REQUIRE(rig.lit.scene.rig.Settle());
    }

    REQUIRE(rig.End());
}

#if ROCKS_WITH_EDITOR_DATA

// 표 하나로 모두 유효하다고 답하는 유효성 hook이다. 표의 게시만 시험이 바꾼다.
class PublishedValidity final : public LightingValidityProvider {
public:
    explicit PublishedValidity(const LightingValidityTable& first) noexcept
        : table(&first), previous(SetLightingValidityProvider(this)) {
    }

    ~PublishedValidity() override {
        (void)SetLightingValidityProvider(previous);
    }

    uint32 FingerprintVersion() const noexcept override {
        return table->FingerprintVersion();
    }

    uint64 Revision() const noexcept override {
        return revision;
    }

    const LightingValidityTable* FindTable(AssetId lightingData) noexcept override {
        return lightingData == FixedId(LitAId) ? table : nullptr;
    }

    bool IsInstanceValid(World&, ObjectHandle, const LightmapInstanceEntry&) noexcept override {
        return true;
    }

    bool AreInstancesValid(World&, const LightBakeInstanceQuery&,
                           const LightmapInstanceEntry&) noexcept override {
        return true;
    }

    bool IsLightValid(World&, ObjectHandle, const LightBakeLightEntry&) noexcept override {
        return true;
    }

    void Use(const LightingValidityTable& next) noexcept {
        table = &next;
        ++revision;
    }

    const LightingValidityTable* table;
    LightingValidityProvider* previous;
    uint64 revision = 1;
};

// round번 다시 구운 게시의 판정 테이블이다.
bool FillPublishedTable(AssetEnv& env, uint64 round, LightingValidityTable& table) noexcept {
    constexpr uint64 TablePackageId = 5801;
    ObjectRegistry& registry = *env.source;
    auto made = NewPackage(registry, registry.OwnerAccess(), FixedId(TablePackageId + round),
                           PackageKind::Cooked);
    if (!made) {
        return false;
    }

    const ObjectHandle handle = asset_test::Make<LevelLightingData>(
        registry, GeneratedType<LevelLightingData>::Id(), made.Value().Handle(), "");
    return !handle.IsNull() && asset_test::WithBorrow<LevelLightingData>(
                                   registry, handle, [&](LevelLightingData& value) noexcept {
                                       value.publishId = LitPublishId(LitAId, round);
                                       return table.Assign(value).IsOk();
                                   });
}

// 에디터: 게시한 다음 갱신부터 새 자료와 텍스처가 모두 준비될 때까지 물체는 굽지 않은 것이고, 옛
// 라이트맵이 새 판정으로 보이는 프레임이 없다. Static sky light는 그동안 동적으로 남는다.
TEST(WorldIntegration_OutdatedLightingIsUnbuilt) {
    AssetEnv env;
    REQUIRE((RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk()));
    LightingValidityTable current(env.allocator);
    LightingValidityTable rebaked(env.allocator);
    REQUIRE((FillPublishedTable(env, 0, current) && FillPublishedTable(env, 1, rebaked)));
    PublishedValidity validity(current);
    RebakeRig rig(env);
    REQUIRE(rig.Begin());
    LevelLightingRegistry& registry = *rig.lit.scene.registry;
    REQUIRE((registry.UpdateValidity() && rig.Advance()));
    const render::RenderLightmapAtlasId oldAtlas = rig.atlas;
    CHECK((!oldAtlas.IsNull() && rig.diffuse == render::RenderSkyLightDiffuse::Baked));
    CHECK(rig.pendingLoads == 0u);

    // 표가 먼저 새 게시의 것이 된다. AssetManager는 아직 모른다.
    validity.Use(rebaked);
    REQUIRE((registry.UpdateValidity() && rig.Advance()));
    CHECK((rig.atlas.IsNull() && rig.diffuse == render::RenderSkyLightDiffuse::Dynamic));
    CHECK(rig.pendingLoads != 0u);
    REQUIRE(rig.Rebake());
    constexpr uint32 Frames = 4;
    for (uint32 frame = 0; frame < Frames; ++frame) {
        REQUIRE((registry.UpdateValidity() && rig.Advance()));
        CHECK((rig.atlas.IsNull() && rig.pendingLoads != 0u));
        CHECK(rig.diffuse == render::RenderSkyLightDiffuse::Dynamic);
        REQUIRE(rig.lit.scene.rig.Settle());
    }

    CHECK(registry.Stats().outdated == 0u);
    rig.MakeNextTexturesReady();
    REQUIRE((registry.UpdateValidity() && rig.Advance() && rig.Advance()));
    CHECK((!rig.atlas.IsNull() && !(rig.atlas == oldAtlas) && rig.pendingLoads == 0u));
    CHECK((rig.diffuse == render::RenderSkyLightDiffuse::Baked && rig.atlasRemoves == 1u));
    REQUIRE(rig.End());
}

#endif

} // namespace render_scene_rebake_tests
