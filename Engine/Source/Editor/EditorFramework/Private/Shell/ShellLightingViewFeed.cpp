#include "ShellLightingViewFeed.h"

#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <Ignis/IgnisValidityProvider.h>
#include <Ignis/UnbuiltLightmapResolution.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>
#include <World/Actor.generated.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightComponent.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

namespace rocks::editor {

namespace ShellLightingViewFeed_cpp {

namespace {

using render::RenderLightKind;
using render::RenderViewMode;

// 굽기의 광원 종류를 그대로 렌더러에 넘긴다.
static_assert(static_cast<uint8>(BakeLightType::Directional) ==
              static_cast<uint8>(RenderLightKind::Directional));
static_assert(static_cast<uint8>(BakeLightType::Point) ==
              static_cast<uint8>(RenderLightKind::Point));
static_assert(static_cast<uint8>(BakeLightType::Spot) == static_cast<uint8>(RenderLightKind::Spot));
static_assert(static_cast<uint8>(BakeLightType::Rect) == static_cast<uint8>(RenderLightKind::Rect));

render::RenderOverlapLight ToOverlapLight(const PreviewStationaryLight& light) noexcept {
    return {.kind = static_cast<RenderLightKind>(light.type),
            .position = light.position,
            .direction = light.direction,
            .attenuationRadius = light.attenuationRadius,
            .cosOuterConeAngle = light.cosOuterConeAngle,
            .shadowMapChannel = light.channel};
}

} // namespace

} // namespace ShellLightingViewFeed_cpp

ShellLightingViewFeed::ShellLightingViewFeed(Allocator& allocator, EditorLevelSession& levels,
                                             const EditorAssetSession& assets) noexcept
    : allocator_(allocator), levels_(levels), assets_(assets), viewports_(allocator),
      changed_(allocator), lightTable_(allocator), channels_(allocator) {
}

ShellLightingViewFeed::~ShellLightingViewFeed() {
    World* world = levels_.GetWorld();
    if (world == nullptr || generation_ != levels_.Generation()) {
        return;
    }

    for (const ObjectHandle light : lightTable_) {
        (void)world->With<LightComponent>(light, [](LightComponent& value) noexcept {
            value.SetEditorShadowChannelMissing(false);
        });
    }

    auto* scene = world->GetSubsystem<RenderSceneSubsystem>();
    if (scene == nullptr) {
        return;
    }

    if (hasQuery_) {
        scene->SetUnbuiltLightmapQuery({});
    }

    scene->ClearStationaryLightOverlap();
    scene->ClearLightmapTexelMarks();
}

Result<void> ShellLightingViewFeed::SetViewMode(const void* viewport,
                                                render::RenderViewMode mode) noexcept {
    // 다음 Update가 넘기거나 거둔다.
    isWaiting_ = true;
    for (Viewport& known : viewports_) {
        if (known.viewport == viewport) {
            known.mode = mode;
            return Result<void>::Success();
        }
    }

    return viewports_.TryPushBack({.viewport = viewport, .mode = mode});
}

void ShellLightingViewFeed::RemoveViewport(const void* viewport) noexcept {
    isWaiting_ = true;
    for (usize index = 0; index < viewports_.Size(); ++index) {
        if (viewports_[index].viewport == viewport) {
            (void)viewports_.TryRemoveAt(index, 1);
            return;
        }
    }
}

bool ShellLightingViewFeed::IsUsed(render::RenderViewMode mode) const noexcept {
    for (const Viewport& viewport : viewports_) {
        if (viewport.mode == mode) {
            return true;
        }
    }

    return false;
}

void ShellLightingViewFeed::Update(IgnisValidityProvider* provider) noexcept {
    isWaiting_ = false;
    provider_ = provider;
    if (generation_ != levels_.Generation()) {
        generation_ = levels_.Generation();
        Forget();
    }

    World* world = levels_.GetWorld();
    auto* scene = world != nullptr ? world->GetSubsystem<RenderSceneSubsystem>() : nullptr;
    if (scene == nullptr) {
        return;
    }

    const uint64 document = levels_.Document()->Revision();
    isSettled_ = document == document_;
    document_ = document;
    UpdateTexelMarks(*world, *scene);
    UpdateChannels(*world);
    UpdateOverlap(*scene);
    UpdateUnbuilt(*scene);
}

void ShellLightingViewFeed::Tick() noexcept {
    if (isMissingShown_ == texelMarks_.IsMissing()) {
        return;
    }

    isMissingShown_ = !isMissingShown_;
    changed_.Broadcast();
}

void ShellLightingViewFeed::Forget() noexcept {
    texelMarks_.Clear();
    sentTexelMarks_ = texelMarks_.Revision();
    hasTexelMarks_ = false;
    lightTable_.Clear();
    hasLightTable_ = false;
    hasChannelInput_ = false;
    channels_.Clear();
    channelRevision_ = 0;
    hasOverlap_ = false;
    hasQuery_ = false;
    // 새 문서의 판은 처음 값에서 다시 시작한다.
    document_ = 0;
}

void ShellLightingViewFeed::UpdateTexelMarks(World& world, RenderSceneSubsystem& scene) noexcept {
    if (!IsUsed(render::RenderViewMode::LightmapTexels)) {
        if (hasTexelMarks_) {
            scene.ClearLightmapTexelMarks();
            texelMarks_.Clear();
            sentTexelMarks_ = texelMarks_.Revision();
            hasTexelMarks_ = false;
        }

        return;
    }

    hasTexelMarks_ = true;
    texelMarks_.Update(world, assets_.Layout().IntermediateDirectory());
    if (texelMarks_.IsLoading()) {
        isWaiting_ = true;
        return;
    }

    if (sentTexelMarks_ == texelMarks_.Revision()) {
        return;
    }

    // 실패해도 같은 자료로 다시 하지 않는다. 앞의 화면이 남는다.
    sentTexelMarks_ = texelMarks_.Revision();
    if (auto sent = SendTexelMarks(scene); !sent) {
        Log::Warning(LogEditorFramework,
                     "The lightmap texel states could not be sent to the viewport ({Error})",
                     ErrorCodeName(sent.Error()));
    }
}

Result<void> ShellLightingViewFeed::SendTexelMarks(RenderSceneSubsystem& scene) const noexcept {
    Array<RenderLightmapTexelSource> sources(allocator_);
    Result<void> added = Result<void>::Success();
    texelMarks_.ForEachAtlas([&](const LightingAtlasTextures& textures,
                                 const ignis::LightmapTexelMarkAtlas& atlas) noexcept {
        if (added) {
            added = sources.TryPushBack({.hqCoefficients = textures.hqCoefficients,
                                         .lqCoefficients = textures.lqCoefficients,
                                         .width = atlas.width,
                                         .height = atlas.height,
                                         .marks = atlas.marks.View()});
        }
    });
    return added ? scene.SetLightmapTexelMarks(sources.View()) : Move(added);
}

void ShellLightingViewFeed::UpdateChannels(World& world) noexcept {
    usize levels = 0;
    world.ForEachLevel([&levels](ObjectHandle) noexcept { ++levels; });
    const ChannelInput input{
        .document = document_, .lights = world.LightRevision(), .levels = levels};
    if (hasChannelInput_ && channelInput_ == input) {
        return;
    }

    // 광원이 새로 들어왔으면 기다리지 않는다. 실행 취소로 되살아난 광원의 표시가 비지 않는다.
    if (!hasChannelInput_ || channelInput_.lights != input.lights ||
        channelInput_.levels != input.levels) {
        hasLightTable_ = false;
    } else if (!isSettled_) {
        isWaiting_ = true;
        return;
    }

    // 실패해도 같은 입력으로 다시 하지 않는다.
    hasChannelInput_ = true;
    channelInput_ = input;
    if (auto assigned = AssignChannels(world); !assigned) {
        Log::Warning(LogEditorFramework,
                     "The static shadow channels of the stationary lights could not be assigned "
                     "({Error})",
                     ErrorCodeName(assigned.Error()));
    }
}

Result<void> ShellLightingViewFeed::AssignChannels(World& world) noexcept {
    if (!hasLightTable_) {
        if (auto built = BuildLightTable(world); !built) {
            return built;
        }
    }

    Array<PreviewStationaryLight> lights(allocator_);
    if (HasStationaryLight(world)) {
        if (auto assigned = AssignPreviewShadowChannels(world, lightTable_.View(), lights);
            !assigned) {
            return assigned;
        }
    }

    if (auto marked = MarkLights(world, lights); !marked) {
        return marked;
    }

    channels_ = Move(lights);
    ++channelRevision_;
    return Result<void>::Success();
}

Result<void> ShellLightingViewFeed::BuildLightTable(World& world) noexcept {
    Array<ObjectHandle> actors(allocator_);
    Result<void> listed = Result<void>::Success();
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        if (listed) {
            listed = actors.TryPushBack(actor);
        }
    });
    if (!listed) {
        return listed;
    }

    Array<ObjectHandle> components(allocator_);
    Array<ObjectHandle> lights(allocator_);
    for (const ObjectHandle actor : actors) {
        components.Clear();
        auto copied = world.With<Actor>(actor, [&components](Actor& value) noexcept {
            return components.TryAppend(value.Components());
        });
        if (!copied && copied.Error() == ErrorCode::OutOfMemory) {
            return copied;
        }

        for (const ObjectHandle component : components) {
            if (!world.With<LightComponent>(component, [](LightComponent&) noexcept {})) {
                continue;
            }

            if (auto added = lights.TryPushBack(component); !added) {
                return added;
            }
        }
    }

    lightTable_ = Move(lights);
    hasLightTable_ = true;
    return Result<void>::Success();
}

bool ShellLightingViewFeed::HasStationaryLight(World& world) const noexcept {
    for (const ObjectHandle light : lightTable_) {
        auto isStationary = world.With<LightComponent>(light, [](LightComponent& value) noexcept {
            return value.Mobility() == ComponentMobility::Stationary;
        });
        if (isStationary && isStationary.Value()) {
            return true;
        }
    }

    return false;
}

Result<void>
ShellLightingViewFeed::MarkLights(World& world,
                                  const Array<PreviewStationaryLight>& lights) noexcept {
    HashSet<ObjectHandle> missing(allocator_);
    for (const PreviewStationaryLight& light : lights) {
        if (light.channel != NoShadowMapChannel) {
            continue;
        }

        if (auto added = missing.Add(light.component); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    // 없어진 광원은 건너뛴다. 그림자를 끄고 광원 함수만 있는 광원은 잃을 그림자가 없다.
    for (const ObjectHandle light : lightTable_) {
        (void)world.With<LightComponent>(light, [&missing, light](LightComponent& value) noexcept {
            value.SetEditorShadowChannelMissing(missing.Contains(light) && value.CastsShadows());
        });
    }

    return Result<void>::Success();
}

void ShellLightingViewFeed::UpdateOverlap(RenderSceneSubsystem& scene) noexcept {
    if (!IsUsed(render::RenderViewMode::StationaryLightOverlap)) {
        if (hasOverlap_) {
            scene.ClearStationaryLightOverlap();
            hasOverlap_ = false;
        }

        return;
    }

    if (channelRevision_ == 0 || (hasOverlap_ && sentOverlap_ == channelRevision_)) {
        return;
    }

    hasOverlap_ = true;
    sentOverlap_ = channelRevision_;
    if (auto sent = SendOverlap(scene); !sent) {
        Log::Warning(LogEditorFramework,
                     "The stationary light overlap could not be sent to the viewport ({Error})",
                     ErrorCodeName(sent.Error()));
    }
}

Result<void> ShellLightingViewFeed::SendOverlap(RenderSceneSubsystem& scene) const noexcept {
    Array<render::RenderOverlapLight> counted(allocator_);
    for (const PreviewStationaryLight& light : channels_) {
        if (!light.isCounted) {
            continue;
        }

        if (auto added = counted.TryPushBack(ShellLightingViewFeed_cpp::ToOverlapLight(light));
            !added) {
            return added;
        }
    }

    return scene.SetStationaryLightOverlap(counted.View());
}

void ShellLightingViewFeed::UpdateUnbuilt(RenderSceneSubsystem& scene) noexcept {
    const bool isUsed = IsUsed(render::RenderViewMode::LightmapDensity) ||
                        IsUsed(render::RenderViewMode::LightmapTexels);
    if (!isUsed || provider_ == nullptr) {
        return;
    }

    const uint64 assets = provider_->Revision();
    const bool isDocumentNew = askedDocument_ != document_;
    const bool isAnswerNew = askedAssets_ != assets || askedTexelMarks_ != sentTexelMarks_;
    if (hasQuery_ && !isDocumentNew && !isAnswerNew) {
        return;
    }

    if (hasQuery_ && !isAnswerNew && !isSettled_) {
        isWaiting_ = true;
        return;
    }

    askedDocument_ = document_;
    askedAssets_ = assets;
    askedTexelMarks_ = sentTexelMarks_;
    if (hasQuery_) {
        scene.InvalidateUnbuiltLightmaps();
        return;
    }

    // 질의를 걸면 모든 정적 메시를 묻는다.
    hasQuery_ = true;
    scene.SetUnbuiltLightmapQuery({.find = &ShellLightingViewFeed::FindUnbuilt, .context = this});
}

RenderUnbuiltLightmap ShellLightingViewFeed::FindUnbuilt(void* context, World& world,
                                                         ObjectHandle component) noexcept {
    const auto& feed = *static_cast<const ShellLightingViewFeed*>(context);
    if (feed.provider_ == nullptr) {
        return {};
    }

    return {.innerResolution = FindUnbuiltLightmapResolution(world, *feed.provider_, component),
            .mark = static_cast<render::RenderLightmapTexelMark>(
                feed.texelMarks_.FindObjectMark(world, component))};
}

} // namespace rocks::editor
