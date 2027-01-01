#pragma once

#include "../../StaticLightingWorld/Tests/LightmapPreviewFixture.h"
#include "RenderSceneLitTestSupport.h"

#include <Base/Compiler.h>
#include <World/Lights/SkyLightComponent.generated.h>
#include <World/Lights/SkyLightComponent.h>

// 굽는 중의 미리보기를 보이는 렌더 장면의 시험 지원이다(Docs/Design/Ignis 14.20.6절, 공개 헤더가
// 아니다). 받아들인 packet을 렌더러처럼 쌓아 화면에 무엇이 있는지를 시험이 바로 묻는다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::render_scene_preview_test {

using namespace rocks::render_scene_lit_test;
using namespace rocks::lightmap_preview_test;

// 둘째 Level 자료의 인스턴스 키(장면에 없는 물체)와 그 Stationary 광원의 그림자 채널이다.
inline constexpr uint64 OtherInstanceKey = 0x200;
inline constexpr int32 OtherLightChannel = 2;

inline constexpr uint32 PreviewWidth = 128;
inline constexpr uint32 PreviewHeight = 96;

// 주 Level에는 라이트맵을 쓰는 정적 메시, Static 점광원, Static sky light가 있고, 둘째 Level에는
// Stationary 점광원이 있다.
struct PreviewRig {
    struct Light {
        render::RenderLightId id;
        render::RenderLightDesc desc;
    };

    struct Volume {
        render::RenderVolumeLightmapId id;
        render::RenderVolumeLightmapStatus* status = nullptr;
        bool isPreview = false;
        bool isUsed = false;
    };

    explicit PreviewRig(AssetEnv& env) noexcept
        : lit(env), lights(env.allocator), volumes(env.allocator), atlases(env.allocator) {
        lit.scene.isRefreshable = true;
    }

    // isBaked면 두 Level이 구운 결과로 그려질 때까지, 아니면 자료가 없는 채로 시작한다.
    bool Begin(bool isBaked, bool highQuality = true) noexcept {
        if (!lit.Connect(highQuality) || !lit.scene.MakeAuthor()) {
            return false;
        }

        const AuthoredLevel source = lit.scene.Author(true);
        const AuthoredLevel otherSource = lit.scene.Author(false);
        const ObjectHandle mesh = lit.AuthorStaticMesh(source);
        const ObjectHandle sky = lit.scene.AuthorLight<SkyLightComponent>(source);
        const ObjectHandle lamp = lit.scene.AuthorLight(source);
        const ObjectHandle otherLamp = lit.scene.AuthorLight(otherSource);
        if (mesh.IsNull() || sky.IsNull() || lamp.IsNull() || otherLamp.IsNull() ||
            !lit.scene.MakeMobility(sky, skyMobility) || !lit.scene.MakeStatic(lamp) ||
            !lit.scene.MakeMobility(otherLamp, ComponentMobility::Stationary)) {
            return false;
        }

        spec = SpecOf(LitAId, 1);
        spec.instanceKey = lit.scene.AuthoredKey(mesh);
        spec.lightKey = lit.scene.AuthoredKey(lamp);
        spec.hasVolumeBricks = hasPublishedVolume;
        spec.lowQualityOnly = isPublishedLowQuality;
        otherSpec = SpecOf(LitBId, OtherInstanceKey);
        otherSpec.lightKey = lit.scene.AuthoredKey(otherLamp);
        otherSpec.hasStaticLighting = false;
        otherSpec.shadowMapChannel = OtherLightChannel;
        otherSpec.ownVolume = false;
        lit.resources.meshDesc.texCoordCount = 1;
        lit.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
        if (isBaked) {
            MakeTexturesReady(lit.resources, highQuality);
            if (isPublishedLowQuality) {
                MakeTexturesReady(lit.resources, false);
            }
        }

        const LitSpec specs[] = {spec, otherSpec};
        if (!lit.scene.Cook(Span<const LitSpec>(specs)) ||
            !lit.scene.MakeWorld(true, false, &lit.render)) {
            return false;
        }

        World& world = *lit.scene.world;
        lit.subsystem = world.GetSubsystem<RenderSceneSubsystem>();
        if (lit.subsystem == nullptr || !Attach()) {
            return false;
        }

        level = lit.scene.Adopt(source, isBaked ? LitAId : 0, {}, true);
        otherLevel = lit.scene.Adopt(otherSource, isBaked ? LitBId : 0);
        if (level.IsNull() || otherLevel.IsNull()) {
            return false;
        }

        const ObjectHandle placed = lit.scene.FindComponent(spec.instanceKey);
        return SetTestMesh(world, lit.allocator, placed, MaterialAsset) &&
               world.BeginPlay().IsOk() && lit.scene.rig.Settle() &&
               world.Tick(1.0 / 60.0).IsOk() && Advance() && Advance() && Advance();
    }

    bool Attach() noexcept {
        return lit.subsystem->AttachConnection(lit.connection.Get()).IsOk();
    }

    // 연결을 떼고, 그 자원이 모두 돌아왔는지 본다.
    bool Detach() noexcept {
        instance = {};
        atlas = {};
        diffuse = render::RenderSkyLightDiffuse::Dynamic;
        lights.Clear();
        volumes.Clear();
        atlases.Clear();
        return lit.subsystem->AttachConnection(nullptr).IsOk() && lit.Frame(frame) &&
               lit.SettleLane() && lit.connection->PendingReleases() == 0u &&
               lit.connection->LiveLaneLightmapAtlases() == 0u &&
               lit.connection->LiveVolumeLightmaps() == 0u;
    }

    // 한 프레임을 돌리고 packet을 화면에 쌓는다. isRejectedFirst면 같은 프레임을 먼저 거부한다.
    bool Advance(bool isRejectedFirst = false) noexcept {
        if (!lit.scene.registry->UpdateValidity() ||
            (isRejectedFirst && !lit.Frame(frame, false)) || !lit.Frame(frame) ||
            frame.packets.Size() != 1u) {
            return false;
        }

        return Apply(frame.packets[0].changes);
    }

    // 미리보기가 켜질 때까지 돌린다. 켜지지 않으면 거짓이다.
    bool AdvanceUntilShown(bool isRejectedFirst = false) noexcept {
        constexpr uint32 MaximumFrames = 16;
        for (uint32 count = 0; count < MaximumFrames; ++count) {
            if (!Advance(isRejectedFirst)) {
                return false;
            }

            if (IsShown()) {
                return true;
            }
        }

        return false;
    }

    // 정적 메시의 항목 하나를 가진 미리보기를 시작한다. blocker가 있으면 그 항목에 그 광원도
    // 닿는다. 굽는 Level은 주 Level 하나다.
    bool BeginPreview(LightBakeKey blocker = {}, uint32 width = PreviewWidth,
                      uint32 height = PreviewHeight) noexcept {
        auto created = MakePreview(true, blocker, width, height);
        lit.scene.registry->EndPreview();
        return created && lit.scene.registry->BeginNextPreview(Move(created.Value())).IsOk();
    }

    // 화면의 미리보기를 이을 것을 시작한다(LevelLightingRegistry::BeginNextPreview). hasLamp가
    // 거짓이면 굽는 장면에서 Static 광원이 빠졌다. 시작하지 못하면 null이다.
    LightmapPreview* BeginNext(bool hasLamp = true, uint64 maximumBytes = 0,
                               uint32 width = PreviewWidth,
                               uint32 height = PreviewHeight) noexcept {
        auto created = MakePreview(hasLamp, {}, width, height, maximumBytes);
        auto begun = created ? lit.scene.registry->BeginNextPreview(Move(created.Value()))
                             : Result<LightmapPreview*>::Failure(created.Error());
        return begun ? begun.Value() : nullptr;
    }

    Result<UniquePtr<LightmapPreview>> MakePreview(bool hasLamp, LightBakeKey blocker, uint32 width,
                                                   uint32 height,
                                                   uint64 maximumBytes = 0) noexcept {
        LightmapPreviewDesc desc(lit.allocator);
        LightmapPreviewEntry entry(lit.allocator);
        entry.key = spec.instanceKey;
        entry.mesh = MeshAsset;
        entry.coordinateScaleBias = Vec4(0.25f, 0.5f, 0.0f, 0.5f);
        desc.hasSkyOcclusion = true;
        desc.maximumBytes = maximumBytes;
        desc.cancel = cancel;
        const bool isFilled =
            (!hasLamp || (entry.staticLights.TryPushBack(spec.lightKey).IsOk() &&
                          desc.staticLights.TryPushBack(spec.lightKey).IsOk())) &&
            (blocker.IsNull() || entry.staticLights.TryPushBack(blocker).IsOk()) &&
            desc.entries.TryPushBack(Move(entry)).IsOk() &&
            desc.atlases.TryPushBack(LightmapPreviewDesc::AtlasSize{width, height}).IsOk();
        auto created = isFilled
                           ? LightmapPreview::Create(lit.allocator, Move(desc))
                           : Result<UniquePtr<LightmapPreview>>::Failure(ErrorCode::OutOfMemory);
        if (created) {
            if (auto listed = created.Value()->SetLevels(Span<const ObjectHandle>(&level, 1));
                !listed) {
                return Result<UniquePtr<LightmapPreview>>::Failure(listed.Error());
            }
        }

        return created;
    }

    LightmapPreview* Preview() noexcept {
        return lit.scene.registry->Preview();
    }

    bool IsShown() noexcept {
        return Preview() != nullptr && Preview()->Display().isShown;
    }

    // 모든 texel을 쓰고 초벌이 끝났다고 알린다.
    bool CompleteInitial(SharedPtr<const LightmapPreviewVolume> volume = {}) noexcept {
        return Complete(*Preview(), Move(volume));
    }

    static bool Complete(LightmapPreview& preview,
                         SharedPtr<const LightmapPreviewVolume> volume = {}) noexcept {
        const bool isWritten = WriteWholePreview(preview);
        preview.CompleteInitial(Move(volume));
        return isWritten;
    }

    // 미리보기를 시작해 켜질 때까지 돌린다. 켜진 뒤의 atlas는 previewAtlas다.
    bool Show() noexcept {
        if (!BeginPreview() || !CompleteInitial() || !AdvanceUntilShown()) {
            return false;
        }

        previewAtlas = atlas;
        return !previewAtlas.IsNull();
    }

    // 벽돌 하나짜리 볼륨이다. 렌더러가 없어 층은 비어 있다.
    SharedPtr<const LightmapPreviewVolume> MakeVolume() noexcept {
        auto made = SharedPtr<LightmapPreviewVolume>::TryMake(lit.allocator, lit.allocator);
        if (!made || !made.Value()->bytes.TryResize(LitVolumeIndirectionBytes)) {
            return {};
        }

        VolumeLightmapView& view = made.Value()->view;
        view.indirectionDimensions = LitVolumeCells;
        view.brickSize = LitVolumeBrickSize;
        view.brickDataDimensions = LitVolumeBricks;
        view.indirection = made.Value()->bytes.View();
        return Move(made.Value());
    }

    // 가짜 렌더러가 마지막으로 받은 미리보기 볼륨이다(없으면 null).
    Volume* LastPreviewVolume() noexcept {
        for (usize index = volumes.Size(); index-- > 0;) {
            if (volumes[index].isPreview) {
                return &volumes[index];
            }
        }

        return nullptr;
    }

    uint32 UsedVolumes(bool isPreview) const noexcept {
        uint32 count = 0;
        for (const Volume& volume : volumes) {
            count += volume.isUsed && volume.isPreview == isPreview ? 1u : 0u;
        }

        return count;
    }

    // Static Level 하나에 Static 점광원 하나를 넣어 편입한다. 자료가 없으므로 동적으로 그려진다.
    ObjectHandle AdoptLamp(LightBakeKey& key) noexcept {
        lampSource = lit.scene.Author(false);
        const ObjectHandle lamp = lit.scene.AuthorLight(lampSource);
        if (lamp.IsNull() || !lit.scene.MakeStatic(lamp)) {
            return {};
        }

        key = lit.scene.AuthoredKey(lamp);
        return AdoptLampAgain();
    }

    // 마지막 AdoptLamp의 Level을 같은 키로 다시 편입한다.
    ObjectHandle AdoptLampAgain() noexcept {
        return lit.scene.Adopt(lampSource, 0);
    }

    // 화면에 있는 Static 점광원 수다.
    uint32 StaticLamps() const noexcept {
        uint32 count = 0;
        for (const Light& light : lights) {
            count += light.desc.mobility == render::RenderLightMobility::Static ? 1u : 0u;
        }

        return count;
    }

    // 둘째 Level의 Stationary 광원이 구운 그림자를 쓰는가다.
    bool UsesBakedShadow() const noexcept {
        for (const Light& light : lights) {
            if (light.desc.mobility == render::RenderLightMobility::Stationary) {
                return light.desc.precomputedValid &&
                       light.desc.shadowMapChannel == OtherLightChannel;
            }
        }

        return false;
    }

    // 게시된 결과(isBaked)나 굽지 않은 모습으로 그려지고 있는가다.
    bool LooksPublished(bool isBaked) const noexcept {
        return atlas.IsNull() == !isBaked && !(atlas == previewAtlas && isBaked) &&
               StaticLamps() == (isBaked ? 0u : 1u) && UsesBakedShadow() == isBaked &&
               (diffuse == render::RenderSkyLightDiffuse::Baked) == isBaked;
    }

    // 미리보기로 그려지고 있는가다.
    bool LooksPreviewed() const noexcept {
        return !atlas.IsNull() && shadowChannelMask == 0u && StaticLamps() == 0u &&
               !UsesBakedShadow() && diffuse == render::RenderSkyLightDiffuse::Baked;
    }

    LitRenderRig lit;
    LitSpec spec;
    LitSpec otherSpec;
    ObjectHandle level;
    ObjectHandle otherLevel;
    AuthoredLevel lampSource;
    // Begin 앞에 정한다. 주 Level의 자료에 벽돌이 있는 볼륨을 둔다.
    bool hasPublishedVolume = false;
    // Begin 앞에 정한다. 주 Level의 자료에 저품질 계수만 둔다.
    bool isPublishedLowQuality = false;
    // Begin 앞에 정한다.
    ComponentMobility skyMobility = ComponentMobility::Static;
    // 앞으로 만드는 미리보기의 취소다.
    CancelToken cancel;
    // 받은 볼륨을 바로 준비된 것으로 답한다.
    bool answersVolumes = true;
    RenderSceneFrame frame;

    // 화면에 있는 것이다.
    render::RenderInstanceId instance;
    render::RenderLightmapAtlasId atlas;
    render::RenderLightmapAtlasId previewAtlas;
    uint32 shadowChannelMask = 0;
    render::RenderSkyLightDiffuse diffuse = render::RenderSkyLightDiffuse::Dynamic;
    Array<Light> lights;
    Array<Volume> volumes;
    Array<render::RenderLightmapAtlasId> atlases;
    uint32 replacements = 0;
    uint64 pendingLoads = 0;

private:
    bool Apply(const render::SceneChangeList& changes) noexcept {
        bool isKept = true;
        for (const render::RenderLightmapAtlasAdd& add : changes.lightmapAtlasAdds) {
            isKept = isKept && atlases.TryPushBack(add.id).IsOk();
        }

        ApplyVolumes(changes, isKept);
        for (const render::RenderInstanceId removed : changes.removes) {
            CHECK(removed == instance);
            instance = {};
            atlas = {};
        }

        for (const render::RenderInstanceAdd& add : changes.adds) {
            // 물체는 하나다.
            CHECK(instance.IsNull());
            instance = add.id;
            atlas = add.desc.staticLighting.atlas;
            shadowChannelMask = add.desc.staticLighting.shadowChannelMask;
            ++replacements;
        }

        for (const render::RenderLightmapAtlasId removed : changes.lightmapAtlasRemoves) {
            const usize at = IndexOf(atlases, [&](const auto& kept) { return kept == removed; });
            CHECK((at < atlases.Size() && atlases.TryRemoveAt(at)));
        }

        // 그려지는 물체의 atlas는 늘 화면에 있다.
        CHECK((atlas.IsNull() || atlases.Contains(atlas)));
        ApplyLights(changes, isKept);
        if (changes.skyLightChanged) {
            diffuse = changes.skyLight.diffuse;
        }

        pendingLoads = changes.pendingLoads;
        return isKept;
    }

    void ApplyVolumes(const render::SceneChangeList& changes, bool& isKept) noexcept {
        for (const render::RenderVolumeLightmapId removed : changes.volumeLightmapRemoves) {
            const usize at =
                IndexOf(volumes, [&](const Volume& kept) { return kept.id == removed; });
            CHECK((at < volumes.Size() && volumes.TryRemoveAt(at)));
        }

        for (const render::RenderVolumeLightmapAdd& add : changes.volumeLightmapAdds) {
            isKept = isKept &&
                     volumes.TryPushBack(Volume{add.id, add.desc.status, add.desc.isPreview, false})
                         .IsOk();
            if (answersVolumes) {
                add.desc.status->PublishReady();
            }
        }

        for (const render::RenderVolumeLightmapUse& use : changes.volumeLightmapUses) {
            const usize at =
                IndexOf(volumes, [&](const Volume& kept) { return kept.id == use.id; });
            CHECK(at < volumes.Size());
            if (at < volumes.Size()) {
                volumes[at].isUsed = use.used;
            }
        }

        CHECK(UsedVolumes(true) <= 1u);
    }

    void ApplyLights(const render::SceneChangeList& changes, bool& isKept) noexcept {
        for (const render::RenderLightId removed : changes.lightRemoves) {
            const usize at = IndexOf(lights, [&](const Light& kept) { return kept.id == removed; });
            CHECK((at < lights.Size() && lights.TryRemoveAt(at)));
        }

        for (const render::RenderLightAdd& add : changes.lightAdds) {
            isKept = isKept && lights.TryPushBack(Light{add.id, add.desc}).IsOk();
        }

        for (const render::RenderLightUpdate& update : changes.lightUpdates) {
            const usize at =
                IndexOf(lights, [&](const Light& kept) { return kept.id == update.id; });
            CHECK(at < lights.Size());
            if (at < lights.Size()) {
                lights[at].desc = update.desc;
            }
        }
    }

    template <class T, class Fn>
    static usize IndexOf(const Array<T>& values, Fn&& matches) noexcept {
        usize index = 0;
        while (index < values.Size() && !matches(values[index])) {
            ++index;
        }

        return index;
    }
};

inline bool RegisterPreviewTypes(AssetEnv& env) noexcept {
    return RegisterRegistryTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk();
}

} // namespace rocks::render_scene_preview_test

#endif
