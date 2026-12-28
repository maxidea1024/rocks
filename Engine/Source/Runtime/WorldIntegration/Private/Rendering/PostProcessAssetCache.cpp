#include <WorldIntegration/Rendering/PostProcessAssetCache.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <CurveAssets/CurveAsset.generated.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <World/Camera/CameraComponent.generated.h>
#include <World/Camera/CameraComponent.h>
#include <World/Component.generated.h>
#include <World/PostProcess/PostProcessAssets.generated.h>
#include <World/PostProcess/PostProcessComponent.generated.h>
#include <World/PostProcess/PostProcessComponent.h>
#include <World/PostProcess/PostProcessSettings.generated.h>
#include <World/PostProcess/WeightedBlendable.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>
#include <WorldIntegration/Textures/TextureRenderInfo.h>

// 후처리 에셋 읽기와 싣기다(Docs/Design/Renderer 51.9.3절 PP6a2 — UE FSceneView의
// FFinalPostProcessSettings 텍스처·커브 부분, SceneView.cpp OverridePostProcessSettings).
namespace rocks {

namespace {

inline constexpr LogCategory LogPostProcessAssets{"WorldIntegration.PostProcessAssets"};

// 텍스처 자리다. PostProcessTextureSlots의 순서와 같다.
enum class PostProcessTextureSlot : uint8 {
    ColorGradingLut,
    BloomConvolution,
    BloomDirtMask,
    AutoExposureMeterMask,
    LensFlareBokehShape,
    Vignette,
    FilmGrain,
    AmbientCubemap
};

struct PostProcessTextureSlotInfo {
    // 이 값이 켜졌을 때만 참조를 쓴다.
    bool PostProcessAssets::* enabled;
    SoftObjectRef<Object> PostProcessAssets::* reference;
    graphics::TextureDimension dimension;
    // 경고에 쓰는 이름이다.
    const char* label;
};

constexpr PostProcessTextureSlotInfo PostProcessTextureSlots[] = {
    {&PostProcessAssets::overrideColorGradingLut, &PostProcessAssets::colorGradingLut,
     graphics::TextureDimension::Texture2D, "color grading lookup texture"},
    {&PostProcessAssets::overrideBloomConvolutionTexture,
     &PostProcessAssets::bloomConvolutionTexture, graphics::TextureDimension::Texture2D,
     "bloom kernel"},
    {&PostProcessAssets::overrideBloomDirtMask, &PostProcessAssets::bloomDirtMask,
     graphics::TextureDimension::Texture2D, "bloom dirt mask"},
    {&PostProcessAssets::overrideAutoExposureMeterMask, &PostProcessAssets::autoExposureMeterMask,
     graphics::TextureDimension::Texture2D, "exposure metering mask"},
    {&PostProcessAssets::overrideLensFlareBokehShape, &PostProcessAssets::lensFlareBokehShape,
     graphics::TextureDimension::Texture2D, "lens flare bokeh shape"},
    {&PostProcessAssets::overrideVignetteTexture, &PostProcessAssets::vignetteTexture,
     graphics::TextureDimension::Texture2D, "vignette texture"},
    {&PostProcessAssets::overrideFilmGrainTexture, &PostProcessAssets::filmGrainTexture,
     graphics::TextureDimension::Texture2D, "film grain texture"},
    // UE AmbientCubemap에는 자기 표지가 없다 — 세기 표지가 켜져야 더한다.
    {&PostProcessAssets::overrideAmbientCubemapIntensity, &PostProcessAssets::ambientCubemap,
     graphics::TextureDimension::TextureCube, "ambient cubemap"}};

struct PostProcessCurveSlotInfo {
    bool PostProcessAssets::* enabled;
    SoftObjectRef<Object> PostProcessAssets::* reference;
    render::PostCurve render::PostSettings::* target;
    const char* label;
};

constexpr PostProcessCurveSlotInfo PostProcessCurveSlots[] = {
    {&PostProcessAssets::overrideAutoExposureBiasCurve, &PostProcessAssets::autoExposureBiasCurve,
     &render::PostSettings::autoExposureBiasCurve, "exposure compensation curve"},
    {&PostProcessAssets::overrideLocalExposureHighlightContrastCurve,
     &PostProcessAssets::localExposureHighlightContrastCurve,
     &render::PostSettings::localExposureHighlightContrastCurve,
     "local exposure highlight contrast curve"},
    {&PostProcessAssets::overrideLocalExposureShadowContrastCurve,
     &PostProcessAssets::localExposureShadowContrastCurve,
     &render::PostSettings::localExposureShadowContrastCurve,
     "local exposure shadow contrast curve"}};

// 원천의 에셋 값을 읽는다. 원천이 사라졌으면 거짓이다.
template <class Read>
bool WithPostProcessAssets(World& world, ObjectHandle source, Read&& read) noexcept {
    if (world
            .With<PostProcessComponent>(
                source, [&](PostProcessComponent& component) noexcept { read(component.Assets()); })
            .IsOk()) {
        return true;
    }

    return world
        .With<CameraComponent>(
            source,
            [&](CameraComponent& camera) noexcept { read(camera.PostProcessAssetValues()); })
        .IsOk();
}

void OnPostProcessCurveReady(const ComponentAssetReady& ready) noexcept {
    if (auto* scene = ready.world->GetSubsystem<RenderSceneSubsystem>()) {
        scene->PostProcessCurveReady(ready);
    }
}

void ReportCurve(usize slot, AssetId asset, ErrorCode error) noexcept {
    Log::Warning(LogPostProcessAssets,
                 "The {Label} {Asset} of a post process source cannot be used ({Error}, at most "
                 "{Limit} keys are supported); the setting is skipped",
                 PostProcessCurveSlots[slot].label, asset, ErrorCodeName(error),
                 render::PostCurveMaxKeys);
}

} // namespace

PostProcessAssetCache::PostProcessAssetCache(Allocator& allocator) noexcept
    : allocator_(allocator), records_(allocator), wantedMaterials_(allocator),
      blenders_(allocator) {
    static_assert(sizeof(PostProcessTextureSlots) / sizeof(PostProcessTextureSlots[0]) ==
                  TextureSlotCount);
    static_assert(sizeof(PostProcessCurveSlots) / sizeof(PostProcessCurveSlots[0]) ==
                  CurveSlotCount);
}

PostProcessAssetCache::~PostProcessAssetCache() noexcept = default;

PostProcessAssetCache::Wanted
PostProcessAssetCache::WantedOf(const PostProcessAssets& assets) noexcept {
    Wanted wanted;
    const auto take = [&](bool enabled, const SoftObjectRef<Object>& reference, AssetId& out) {
        if (!enabled || reference.IsNull()) {
            return;
        }

        // 패키지의 대표 에셋만 읽는다. 경로가 있으면 잡지 않고, Apply도 그 항목을 건너뛴다.
        if (reference.objectPath.ByteCount() != 0) {
            wanted.hasObjectPath = true;
        } else {
            out = reference.asset;
        }

        wanted.any = true;
    };

    for (usize slot = 0; slot < TextureSlotCount; ++slot) {
        const PostProcessTextureSlotInfo& info = PostProcessTextureSlots[slot];
        take(assets.*info.enabled, assets.*info.reference, wanted.textures[slot]);
    }

    for (usize slot = 0; slot < CurveSlotCount; ++slot) {
        const PostProcessCurveSlotInfo& info = PostProcessCurveSlots[slot];
        take(assets.*info.enabled, assets.*info.reference, wanted.curves[slot]);
    }

    return wanted;
}

void PostProcessAssetCache::CollectMaterials(const PostProcessAssets& assets,
                                             Wanted& wanted) noexcept {
    wantedMaterials_.Clear();
    // 가중치가 0이어도 잡는다 — 가중치를 올리는 순간 바로 나와야 한다.
    for (const WeightedBlendable& blendable : assets.weightedBlendables) {
        if (blendable.material.IsNull()) {
            continue;
        }

        wanted.any = true;
        if (blendable.material.objectPath.ByteCount() != 0) {
            wanted.hasObjectPath = true;
            continue;
        }

        bool known = false;
        for (const AssetId& earlier : wantedMaterials_) {
            known = known || earlier == blendable.material.asset;
        }

        if (known) {
            continue;
        }

        if (auto pushed = wantedMaterials_.TryPushBack(blendable.material.asset); !pushed) {
            ReportMaterialAllocation(pushed.Error());
            return;
        }
    }
}

void PostProcessAssetCache::UpdateMaterials(RenderSceneConnection& connection,
                                            Record& record) noexcept {
    for (MaterialUse& use : record.materials) {
        use.wanted = false;
    }

    for (const AssetId& asset : wantedMaterials_) {
        MaterialUse* use = nullptr;
        for (MaterialUse& earlier : record.materials) {
            use = earlier.asset == asset ? &earlier : use;
        }

        if (use != nullptr) {
            use->wanted = true;
            continue;
        }

        if (auto reserved = record.materials.TryReserve(record.materials.Size() + 1); !reserved) {
            ReportMaterialAllocation(reserved.Error());
            break;
        }

        MaterialUse created;
        created.asset = asset;
        created.wanted = true;
        if (auto used = connection.UseMaterial(asset); used) {
            created.id = used.Value();
            created.used = true;
        } else {
            created.reported = true;
            Log::Warning(LogPostProcessAssets,
                         "The post process material {Asset} could not be requested ({Error}); it "
                         "is skipped",
                         asset, ErrorCodeName(used.Error()));
        }

        (void)record.materials.TryPushBack(created);
    }

    for (usize index = record.materials.Size(); index > 0; --index) {
        const MaterialUse& use = record.materials[index - 1];
        if (use.wanted) {
            continue;
        }

        if (use.used) {
            connection.UnuseMaterial(use.asset);
        }

        (void)record.materials.TryRemoveAt(index - 1);
    }
}

Result<PostProcessMaterialBlender*> PostProcessAssetCache::NextBlender() noexcept {
    using BlenderResult = Result<PostProcessMaterialBlender*>;
    if (usedBlenders_ == blenders_.Size()) {
        auto made = UniquePtr<PostProcessMaterialBlender>::TryMake(allocator_, allocator_);
        if (!made) {
            return BlenderResult::Failure(made.Error());
        }

        if (auto pushed = blenders_.TryPushBack(Move(made.Value())); !pushed) {
            return BlenderResult::Failure(pushed.Error());
        }
    }

    PostProcessMaterialBlender* blender = blenders_[usedBlenders_].Get();
    ++usedBlenders_;
    blender->Reset();
    return BlenderResult::Success(blender);
}

void PostProcessAssetCache::ReportMaterialAllocation(ErrorCode error) noexcept {
    if (!materialAllocationReported_) {
        materialAllocationReported_ = true;
        Log::Warning(LogPostProcessAssets,
                     "Post process materials could not be collected ({Error}); some are skipped",
                     ErrorCodeName(error));
    }
}

PostProcessAssetCache::Record* PostProcessAssetCache::Find(ObjectHandle source) noexcept {
    for (Record& record : records_) {
        if (record.source == source) {
            return &record;
        }
    }

    return nullptr;
}

void PostProcessAssetCache::Prepare(World& world, RenderSceneConnection& connection) noexcept {
    usedBlenders_ = 0;
    for (Record& record : records_) {
        record.seen = false;
    }

    for (const ObjectHandle source : world.PostProcessSources()) {
        Wanted wanted;
        wantedMaterials_.Clear();
        (void)WithPostProcessAssets(world, source, [&](const PostProcessAssets& assets) noexcept {
            wanted = WantedOf(assets);
            CollectMaterials(assets, wanted);
        });
        if (!wanted.any) {
            continue;
        }

        Record* record = Find(source);
        if (record == nullptr) {
            Record created(allocator_);
            created.source = source;
            if (auto added = records_.TryPushBack(Move(created)); !added) {
                if (!allocationReported_) {
                    allocationReported_ = true;
                    Log::Warning(LogPostProcessAssets,
                                 "Post process assets could not be tracked ({Error}); they are "
                                 "skipped",
                                 ErrorCodeName(added.Error()));
                }

                continue;
            }

            record = &records_[records_.Size() - 1];
        }

        record->seen = true;
        Update(world, connection, *record, wanted);
    }

    // 사라졌거나 더 원하지 않는 원천을 놓는다.
    for (usize index = records_.Size(); index > 0; --index) {
        Record& record = records_[index - 1];
        if (!record.seen) {
            wantedMaterials_.Clear();
            Update(world, connection, record, Wanted{});
            const usize last = records_.Size() - 1;
            if (index - 1 != last) {
                records_[index - 1] = Move(records_[last]);
            }

            (void)records_.TryPopBack();
        }
    }
}

void PostProcessAssetCache::Clear(World& world, RenderSceneConnection& connection) noexcept {
    wantedMaterials_.Clear();
    for (Record& record : records_) {
        Update(world, connection, record, Wanted{});
    }

    records_.Clear();
}

void PostProcessAssetCache::Update(World& world, RenderSceneConnection& connection, Record& record,
                                   const Wanted& wanted) noexcept {
    if (wanted.hasObjectPath && !record.pathReported) {
        record.pathReported = true;
        Log::Warning(LogPostProcessAssets,
                     "A post process source refers to an object inside a package; only the main "
                     "asset of a package can be used, so the setting is skipped");
    }

    for (usize slot = 0; slot < TextureSlotCount; ++slot) {
        TextureUse& use = record.textures[slot];
        const AssetId next = wanted.textures[slot];
        if (use.asset == next) {
            continue;
        }

        if (use.used) {
            connection.UnuseTexture(use.asset);
        }

        use = TextureUse{};
        use.asset = next;
        if (next.IsNull()) {
            continue;
        }

        if (auto used = connection.UseTexture(next); !used) {
            use.reported = true;
            Log::Warning(LogPostProcessAssets,
                         "The {Label} {Asset} of a post process source could not be requested "
                         "({Error}); the setting is skipped",
                         PostProcessTextureSlots[slot].label, next, ErrorCodeName(used.Error()));
            continue;
        }

        use.used = true;
    }

    UpdateMaterials(connection, record);

    ComponentAssetLoader* loader = world.GetSubsystem<ComponentAssetLoader>();
    for (usize slot = 0; slot < CurveSlotCount; ++slot) {
        CurveUse& use = record.curves[slot];
        const AssetId next = wanted.curves[slot];
        if (use.asset == next) {
            continue;
        }

        if (loader != nullptr && !use.asset.IsNull()) {
            loader->Release(record.source, static_cast<uint32>(slot));
        }

        use = CurveUse{};
        use.asset = next;
        if (next.IsNull()) {
            continue;
        }

        const Result<void> requested =
            loader != nullptr
                ? loader->Request(record.source, static_cast<uint32>(slot), next,
                                  GeneratedType<FloatCurveAsset>::Id(), &OnPostProcessCurveReady)
                : Result<void>::Failure(ErrorCode::Unsupported);
        if (!requested) {
            ReportCurve(slot, next, requested.Error());
        }
    }
}

void PostProcessAssetCache::CurveReady(const ComponentAssetReady& ready) noexcept {
    Record* record = Find(ready.component);
    if (record == nullptr || ready.slot >= CurveSlotCount ||
        record->curves[ready.slot].asset != ready.asset) {
        return;
    }

    CurveUse& use = record->curves[ready.slot];
    ErrorCode error = ready.error;
    if (error == ErrorCode::None) {
        auto opened = ready.manager->With(*ready.lease, [&](ObjectHandle object) noexcept {
            ObjectRegistry& registry = ready.manager->Registry();
            auto resolved = registry.Resolve<FloatCurveAsset>(registry.OwnerAccess(), object);
            if (!resolved) {
                error = resolved.Error();
                return;
            }

            auto asset = resolved.Value().Get();
            if (!asset) {
                error = asset.Error();
                return;
            }

            auto curve = render::MakePostCurve(asset.Value()->curve);
            if (!curve) {
                error = curve.Error();
                return;
            }

            use.curve = curve.Value();
            use.ready = true;
        });
        if (!opened) {
            error = opened.Error();
        }
    }

    if (error != ErrorCode::None && ready.refreshed) {
        // 새 판을 읽지 못했다. 옛 값을 그대로 쓴다.
        ready.loader->KeepCurrentVersion(ready, error);
        return;
    }

    if (error != ErrorCode::None) {
        ReportCurve(ready.slot, ready.asset, error);
    }
}

void PostProcessAssetCache::Apply(World& world, const RenderSceneConnection& connection,
                                  Span<const PostProcessLayer> layers, render::PostSettings& post,
                                  Span<const render::ViewPostMaterial>* materials) noexcept {
    // 층에 머티리얼이 처음 나올 때 만든다(머티리얼이 없는 view는 목록을 그대로 둔다).
    PostProcessMaterialBlender* blender = nullptr;
    const auto openBlender = [&]() noexcept -> Result<void> {
        auto next = NextBlender();
        if (!next) {
            return Result<void>::Failure(next.Error());
        }

        for (const render::ViewPostMaterial& fixed : *materials) {
            if (auto added = next.Value()->AddFixed(fixed); !added) {
                return added;
            }
        }

        blender = next.Value();
        return Result<void>::Success();
    };
    for (const PostProcessLayer& layer : layers) {
        if (!(layer.weight > 0.0f)) {
            continue;
        }

        Record* record = Find(layer.source);
        (void)WithPostProcessAssets(
            world, layer.source, [&](const PostProcessAssets& assets) noexcept {
                const float weight = math::Min(layer.weight, 1.0f);
                ApplyLayer(connection, record, assets, weight, post);
                if (materials == nullptr || record == nullptr || record->materials.IsEmpty()) {
                    return;
                }

                if (blender == nullptr) {
                    if (auto opened = openBlender(); !opened) {
                        ReportMaterialAllocation(opened.Error());
                        return;
                    }
                }

                ApplyMaterials(connection, *record, assets, weight, *blender);
            });
    }

    if (blender != nullptr) {
        auto list = blender->Finish();
        if (list) {
            *materials = list.Value();
        } else {
            ReportMaterialAllocation(list.Error());
        }
    }
}

void PostProcessAssetCache::ApplyMaterials(const RenderSceneConnection& connection, Record& record,
                                           const PostProcessAssets& assets, float weight,
                                           PostProcessMaterialBlender& blender) noexcept {
    for (const WeightedBlendable& blendable : assets.weightedBlendables) {
        const float amount = math::Clamp(blendable.weight, 0.0f, 1.0f) * weight;
        if (!(amount > 0.0f) || blendable.material.IsNull() ||
            blendable.material.objectPath.ByteCount() != 0) {
            continue;
        }

        // Prepare가 아직 보지 못한 것(이번 프레임에 바뀐 값)은 없다.
        MaterialUse* use = nullptr;
        for (MaterialUse& earlier : record.materials) {
            use = earlier.asset == blendable.material.asset ? &earlier : use;
        }

        if (use == nullptr || !use->used) {
            continue;
        }

        MaterialRenderInfo info;
        if (!connection.FindMaterial(use->asset, info) ||
            info.state == MaterialRenderState::Loading ||
            info.state == MaterialRenderState::WaitingTextures) {
            continue;
        }

        if (info.desc == nullptr || info.desc->postProcess == nullptr) {
            if (!use->reported) {
                use->reported = true;
                Log::Warning(LogPostProcessAssets,
                             "The post process material {Asset} cannot be used (state {State}, "
                             "error {Error}); it must be a material of the Post Process domain",
                             use->asset, MaterialRenderStateName(info.state),
                             ErrorCodeName(info.error));
            }

            continue;
        }

        // 렌더러에 아직 보내지 않은 머티리얼은 다음 프레임부터 건다.
        if (!connection.IsMaterialSendable(use->asset)) {
            continue;
        }

        if (auto added = blender.Add(use->id, info, amount); !added) {
            ReportMaterialAllocation(added.Error());
        }
    }
}

bool PostProcessAssetCache::ResolveTexture(const RenderSceneConnection& connection, Record* record,
                                           usize slot, const PostProcessAssets& assets,
                                           render::RenderTextureRef& out) noexcept {
    out = render::RenderTextureRef{};
    const PostProcessTextureSlotInfo& info = PostProcessTextureSlots[slot];
    if (!(assets.*info.enabled)) {
        return false;
    }

    const SoftObjectRef<Object>& reference = assets.*info.reference;
    if (reference.IsNull()) {
        return true;
    }

    // Prepare가 아직 보지 못했거나(이번 프레임에 바뀐 값) 잡지 못한 에셋이다.
    if (record == nullptr || !record->textures[slot].used ||
        record->textures[slot].asset != reference.asset) {
        return false;
    }

    TextureUse& use = record->textures[slot];
    TextureRenderInfo texture;
    if (!connection.FindTexture(use.asset, texture) ||
        texture.state == TextureRenderState::Loading ||
        texture.state == TextureRenderState::Uploading) {
        return false;
    }

    if (texture.state != TextureRenderState::Ready || texture.dimension != info.dimension ||
        !ReadsAsFloat(texture)) {
        if (!use.reported) {
            use.reported = true;
            Log::Warning(LogPostProcessAssets,
                         "The {Label} {Asset} of a post process source cannot be used (state "
                         "{State}, error {Error}, texture dimension {Dimension}, required "
                         "{Required}, format {Format}); the setting is skipped",
                         info.label, use.asset, TextureRenderStateName(texture.state),
                         ErrorCodeName(texture.error), static_cast<uint32>(texture.dimension),
                         static_cast<uint32>(info.dimension),
                         graphics::PixelFormatName(texture.format));
        }

        return false;
    }

    out = render::RenderTextureRef{texture.handle.slot};
    return true;
}

void PostProcessAssetCache::ApplyLayer(const RenderSceneConnection& connection, Record* record,
                                       const PostProcessAssets& assets, float weight,
                                       render::PostSettings& post) noexcept {
    const auto resolve = [&](PostProcessTextureSlot slot, render::RenderTextureRef& out) noexcept {
        return ResolveTexture(connection, record, static_cast<usize>(slot), assets, out);
    };
    // 가중치가 있으면 그 층의 텍스처로 바꾼다(UE IF_PP — 섞지 않는다).
    const auto replace = [&](PostProcessTextureSlot slot,
                             render::RenderTextureRef& target) noexcept {
        render::RenderTextureRef texture;
        if (resolve(slot, texture)) {
            target = texture;
        }
    };

    render::RenderTextureRef texture;
    if (resolve(PostProcessTextureSlot::ColorGradingLut, texture)) {
        // UE는 세기의 표지를 보지 않고 값을 쓴다. Rocks는 표지가 꺼진 세기를 1로 본다.
        const float intensity = assets.overrideColorGradingIntensity
                                    ? math::Clamp(assets.colorGradingIntensity, 0.0f, 1.0f)
                                    : 1.0f;
        render::BlendColorGradingLut(post.color, texture, intensity * weight);
    }

    replace(PostProcessTextureSlot::BloomConvolution, post.convolutionBloom.kernel);
    replace(PostProcessTextureSlot::BloomDirtMask, post.lens.bloomDirtMask);
    replace(PostProcessTextureSlot::AutoExposureMeterMask, post.autoExposureMeterMask);
    replace(PostProcessTextureSlot::LensFlareBokehShape, post.lens.lensFlareBokehShape);
    replace(PostProcessTextureSlot::Vignette, post.lens.vignetteTexture);
    replace(PostProcessTextureSlot::FilmGrain, post.lens.filmGrainTexture);

    // cubemap은 층마다 더해진다. 빈 참조는 더할 것이 없다.
    if (resolve(PostProcessTextureSlot::AmbientCubemap, texture) && !texture.IsNull()) {
        const LinearColor tint =
            assets.overrideAmbientCubemapTint ? assets.ambientCubemapTint : LinearColor::White();
        const float scale = assets.ambientCubemapIntensity;
        const float color[3] = {tint.r * scale, tint.g * scale, tint.b * scale};
        if (!render::UpdatePostAmbientCubemap(post, texture, color, weight) &&
            !record->cubemapsFullReported) {
            record->cubemapsFullReported = true;
            Log::Warning(LogPostProcessAssets,
                         "More than {Limit} ambient cubemaps are blended at one view; the rest are "
                         "skipped",
                         render::PostSettings::MaxAmbientCubemaps);
        }
    }

    for (usize slot = 0; slot < CurveSlotCount; ++slot) {
        const PostProcessCurveSlotInfo& info = PostProcessCurveSlots[slot];
        if (!(assets.*info.enabled)) {
            continue;
        }

        const SoftObjectRef<Object>& reference = assets.*info.reference;
        if (reference.IsNull()) {
            post.*info.target = render::PostCurve{};
        } else if (record != nullptr && record->curves[slot].ready &&
                   record->curves[slot].asset == reference.asset) {
            post.*info.target = record->curves[slot].curve;
        }
    }
}

} // namespace rocks
