#include <WorldIntegration/Rendering/RenderSceneStaticLighting.h>

#include <Base/Compiler.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <StaticLightingWorld/ComponentLightBakeKey.h>
#include <StaticLightingWorld/LevelLightingRegistry.h>
#include <StaticLightingWorld/LightBakeInstanceQuery.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>

#include "LightmapPreviewSettings.h"

namespace rocks {

namespace render_scene_static_lighting_cpp {

inline constexpr LogCategory LogRenderStaticLighting{"WorldIntegration.RenderScene"};

// 품질마다 계수 쌍의 첫 칸이다(LightmapInstanceEntry::scaleVectors — HQ 0·1, LQ 2·3).
inline constexpr uint32 HighQualityFirstCoefficient = 0;
inline constexpr uint32 LowQualityFirstCoefficient = 2;

#if ROCKS_WITH_EDITOR_DATA

// 굽는 중에 바꾼 Mobility까지 본다.
bool IsStaticComponent(World& world, ObjectHandle component) noexcept {
    ComponentMobility mobility = ComponentMobility::Movable;
    (void)world.With<SceneComponent>(
        component, [&mobility](SceneComponent& value) noexcept { mobility = value.Mobility(); });
    return mobility == ComponentMobility::Static;
}

#endif

RenderLightmapAtlasKey MakeAtlasKey(const LightingAtlasTextures& textures,
                                    bool highQuality) noexcept {
    RenderLightmapAtlasKey key;
    key.coefficients = highQuality ? textures.hqCoefficients : textures.lqCoefficients;
    // 하늘 가림은 고품질 형식만 읽는다(30.6.9절).
    key.skyOcclusion = highQuality ? textures.skyOcclusion : AssetId{};
    key.staticShadow = textures.staticShadow;
    key.highQuality = highQuality;
    return key;
}

// 자료의 모든 atlas에 고품질 계수가 있는가다. 한 자료는 한 품질로 읽는다. 품질이 섞이면 Stationary
// sky light가 어떤 표면에는 두 번 더해지기 때문이다.
bool HasHighQualityCoefficients(Span<const LightingAtlasTextures> atlases) noexcept {
    for (const LightingAtlasTextures& textures : atlases) {
        if (textures.hqCoefficients.IsNull()) {
            return false;
        }
    }

    return true;
}

} // namespace render_scene_static_lighting_cpp

RenderSceneStaticLighting::RenderSceneStaticLighting(Allocator& allocator) noexcept
    : allocator_(allocator), data_(allocator), dataNumbers_(allocator), volumes_(allocator),
#if ROCKS_WITH_EDITOR_DATA
      previews_{RenderSceneLightmapPreview(allocator), RenderSceneLightmapPreview(allocator)},
#endif
      readyCells_(allocator) {
}

RenderSceneLightingChange
RenderSceneStaticLighting::Prepare(World& world, RenderSceneConnection& connection) noexcept {
    RenderSceneLightingChange change;
    const bool hadUsedLevels = HasUsedLevels();
    const bool usedLowQuality = UsesLowQualityLightmaps();
    auto* registry =
        connection.UsesStaticLighting() ? world.GetSubsystem<LevelLightingRegistry>() : nullptr;
    const uint64 revision = registry != nullptr ? registry->ChangeRevision() : 0;
    const LevelLightingRegistryStats stats =
        registry != nullptr ? registry->Stats() : LevelLightingRegistryStats{};
    pendingData_ = stats.pending + stats.outdated;
    const uint64 cellRevision = registry != nullptr ? registry->CellRevision() : 0;
    readyCells_.Clear();
    if (revision != revision_ || cellRevision != cellRevision_ || hasLeaving_) {
        change.answers = revision != revision_;
        revision_ = revision;
        cellRevision_ = cellRevision;
        change.usedLevels = Synchronize(world, registry, connection);
    }

    volumes_.Prepare(world, registry, connection);
    Poll(connection, change);
    isMainUnready_ = false;
    for (const Data& data : data_) {
        isMainUnready_ = isMainUnready_ || (!data.isCell && data.level == world.MainLevel() &&
                                            data.state != DataState::Ready);
    }

#if ROCKS_WITH_EDITOR_DATA
    const bool isPreviewSwitched = PreparePreview(world, registry, connection, change);
#endif
    // 볼륨은 그 자료를 쓰는 동안만 켠다. atlas가 실패해 굽지 않은 것으로 그리는 장면에서 켜면
    // Static 광원의 간접광이 겹친다.
    const bool isVolumeChanged =
        volumes_.UpdateUsed([this](uint64 serial) noexcept { return FindUsed(serial) != nullptr; });
    change.usedLevels = change.usedLevels || isVolumeChanged;
    change.sky = hadUsedLevels != HasUsedLevels() || usedLowQuality != UsesLowQualityLightmaps();
#if ROCKS_WITH_EDITOR_DATA
    // 미리보기를 켠 채로도 굽지 않는 Level의 게시 자료는 화면에 있다. 그 변화는 그대로 알린다.
    change.usedLevels = change.usedLevels || isPreviewSwitched;
    change.sky = change.sky || isPreviewSwitched;
#endif
    return change;
}

void RenderSceneStaticLighting::Clear([[maybe_unused]] World* world,
                                      RenderSceneConnection& connection) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    auto* registry = world != nullptr ? world->GetSubsystem<LevelLightingRegistry>() : nullptr;
    ShownPreview().Clear(registry != nullptr ? registry->Preview() : nullptr, connection);
    NextPreview().Clear(registry != nullptr ? registry->NextPreview() : nullptr, connection);
    if (registry != nullptr && registry->IsPreviewFinishing()) {
        registry->EndPreview();
    }
#endif
    for (Data& data : data_) {
        Release(data, connection);
    }

    data_.Clear();
    dataNumbers_.Clear();
    volumes_.Clear(connection);
    // 다음 연결에서 처음부터 다시 잡는다.
    readyCells_.Clear();
    hasLeaving_ = false;
    isMainUnready_ = false;
    revision_ = 0;
    cellRevision_ = 0;
    pendingData_ = 0;
}

bool RenderSceneStaticLighting::Synchronize(const World& world,
                                            const LevelLightingRegistry* registry,
                                            RenderSceneConnection& connection) noexcept {
    for (Data& data : data_) {
        data.isSeen = false;
    }

    // 지난 자료가 되거나 벗어나면 그 자료를 쓰는 범위가 바뀐다.
    bool changed = false;
    if (registry != nullptr) {
        registry->ForEachRegistered([this, registry, &changed](ObjectHandle, uint64 serial,
                                                               Span<const LightingAtlasTextures>,
                                                               bool) noexcept {
            const uint32* number = dataNumbers_.Find(serial);
            if (number == nullptr) {
                return;
            }

            Data& data = data_[*number];
            const bool isOutdated = registry->IsOutdated(serial);
            changed = changed || (isOutdated != data.isOutdated && !data.isCell &&
                                  data.state == DataState::Ready);
            data.isOutdated = isOutdated;
            data.isSeen = true;
        });
    }

    hasLeaving_ = false;
    for (Data& data : data_) {
        const auto leaving = world.IsLevelPendingDestroy(data.level);
        if (!data.isSeen && leaving && leaving.Value()) {
            data.isSeen = true;
            hasLeaving_ = true;
        }
    }

    // 사라진 것을 먼저 놓는다.
    usize kept = 0;
    for (usize index = 0; index < data_.Size(); ++index) {
        if (!data_[index].isSeen) {
            // 지난 자료는 이미 쓰지 않았다.
            changed = changed || (data_[index].state == DataState::Ready && !data_[index].isCell &&
                                  !data_[index].isOutdated);
            Release(data_[index], connection);
            continue;
        }

        if (kept != index) {
            data_[kept] = Move(data_[index]);
        }

        ++kept;
    }

    while (data_.Size() > kept) {
        (void)data_.TryPopBack();
    }

    IndexData();
    if (registry != nullptr) {
        registry->ForEachRegistered([this, registry,
                                     &connection](ObjectHandle level, uint64 serial,
                                                  Span<const LightingAtlasTextures> atlases,
                                                  bool isCell) noexcept {
            if (!dataNumbers_.Contains(serial)) {
                Acquire(level, serial, atlases, isCell, registry->IsOutdated(serial), connection);
            }
        });
    }

    return changed;
}

void RenderSceneStaticLighting::IndexData() noexcept {
    dataNumbers_.Clear();
    for (usize index = 0; index < data_.Size(); ++index) {
        const bool added =
            dataNumbers_.Insert(data_[index].serial, static_cast<uint32>(index)).IsOk();
        ROCKS_ASSERT(added);
        (void)added;
    }
}

void RenderSceneStaticLighting::Acquire(ObjectHandle level, uint64 serial,
                                        Span<const LightingAtlasTextures> atlases, bool isCell,
                                        bool isOutdated,
                                        RenderSceneConnection& connection) noexcept {
    using namespace render_scene_static_lighting_cpp;
    const auto number = static_cast<uint32>(data_.Size());
    const auto indexed = dataNumbers_.Insert(serial, number);
    auto slot =
        indexed ? data_.TryEmplaceBack(allocator_) : Result<Data*>::Failure(indexed.Error());
    if (!slot) {
        (void)dataNumbers_.Erase(serial);
        Log::Warning(LogRenderStaticLighting,
                     "Baked lighting could not be recorded ({Error}); its level is drawn unbuilt",
                     ErrorCodeName(slot.Error()));
        return;
    }

    Data& data = *slot.Value();
    data.level = level;
    data.serial = serial;
    data.isCell = isCell;
    data.isOutdated = isOutdated;
    const bool highQuality =
        connection.UsesHighQualityLightmaps() && HasHighQualityCoefficients(atlases);
    data.highQuality = highQuality;
    for (const LightingAtlasTextures& textures : atlases) {
        const RenderLightmapAtlasKey key = MakeAtlasKey(textures, highQuality);
        ErrorCode error = ErrorCode::None;
        if (key.IsNull()) {
            error = ErrorCode::NotFound;
        } else if (auto reserved = data.atlases.TryReserve(atlases.Size()); !reserved) {
            error = reserved.Error();
        } else if (auto used = connection.UseLightmapAtlas(key); !used) {
            error = used.Error();
        } else {
            // 자리를 미리 잡아 실패하지 않는다.
            (void)data.atlases.TryPushBack(Atlas{key, used.Value()});
        }

        if (error != ErrorCode::None) {
            Log::Warning(LogRenderStaticLighting,
                         "Lightmap atlas {Asset} (high quality {HighQuality}) could not be used "
                         "({Error}); its level is drawn unbuilt",
                         key.coefficients, highQuality, ErrorCodeName(error));
            Release(data, connection);
            data.state = DataState::Failed;
            return;
        }
    }
}

void RenderSceneStaticLighting::Poll(const RenderSceneConnection& connection,
                                     RenderSceneLightingChange& change) noexcept {
    using namespace render_scene_static_lighting_cpp;
    for (Data& data : data_) {
        const bool isRecoverable = data.state == DataState::Failed && !data.atlases.IsEmpty();
        if (data.state != DataState::Waiting && !isRecoverable) {
            continue;
        }

        // 바탕 볼륨이 정해지기 전에 광원을 빼면 이동 물체의 간접광이 빈다. 셀은 자기 볼륨을
        // 기다리지 않는다. 그동안은 바탕의 거친 벽돌이 보인다.
        bool ready = data.isCell || volumes_.IsBaseSettled(data.serial);
        for (const Atlas& atlas : data.atlases) {
            const RenderLightmapAtlasState state = connection.LightmapAtlasState(atlas.key);
            ready = ready && state == RenderLightmapAtlasState::Ready;
            if (state == RenderLightmapAtlasState::Failed) {
                if (data.state == DataState::Waiting) {
                    Log::Warning(LogRenderStaticLighting,
                                 "A texture of lightmap atlas {Asset} could not be prepared; its "
                                 "level is drawn unbuilt until the texture is ready",
                                 atlas.key.coefficients);
                }

                // atlas는 자료가 내려갈 때까지 쥔다. 텍스처는 다시 저장하거나 스트리밍을 껐다 켜면
                // 회복하는데, 놓으면 그것을 알 수 없다.
                data.state = DataState::Failed;
                break;
            }
        }

        if (ready) {
            data.state = DataState::Ready;
            // 셀을 적지 못하면 모두 다시 묻게 한다.
            const bool isNoted = data.isCell && readyCells_.TryPushBack(data.level).IsOk();
            change.cells = change.cells || isNoted;
            change.answers = change.answers || !isNoted;
            change.usedLevels = change.usedLevels || !data.isCell;
        }
    }
}

#if ROCKS_WITH_EDITOR_DATA

bool RenderSceneStaticLighting::PreparePreview(World& world, LevelLightingRegistry* registry,
                                               RenderSceneConnection& connection,
                                               RenderSceneLightingChange& change) noexcept {
    const bool canShow = registry != nullptr && connection.UsesHighQualityLightmaps();
    LightmapPreview* source = canShow ? registry->Preview() : nullptr;
    const bool isEnded =
        source != nullptr && registry->IsPreviewFinishing() &&
        (source->IsHidden() || !ShownPreview().IsShowing(source) || IsPublishSettled(*registry));
    if (isEnded) {
        registry->EndPreview();
        source = nullptr;
    }

    const bool wasShown = ShownPreview().IsShown();
    const uint64 lastSerial = ShownPreview().Serial();
    LightmapPreview* next = source != nullptr ? registry->NextPreview() : nullptr;
    if (NextPreview().Holds(source)) {
        // 앞의 굽기만 취소되어 등록부가 다음 것을 앞에 두었다.
        shownPreview_ = 1 - shownPreview_;
    }

    volumes_.PollPreviews(connection);
    ShownPreview().Follow(source, connection, volumes_);
    NextPreview().Follow(next, connection, volumes_);
    // 놓은 텍스처가 회수된 뒤에 새로 만든다. 상한을 잠깐이라도 넘기지 않는다.
    const bool isLeaving = ShownPreview().HasLeavingTextures(connection);
    const bool canCreate = !NextPreview().HasLeavingTextures(connection) && !isLeaving;
    // 화면의 것이 먼저 올리고, 준비 중인 것은 남은 만큼 올린다.
    uint64 uploadBytes = lightmap_preview_settings::UploadBytes();
    ShownPreview().Prepare(source, connection, volumes_, uploadBytes, canCreate);
    NextPreview().Prepare(next, connection, volumes_, uploadBytes, canCreate);
    if (next != nullptr && SwitchPreview(*registry, connection)) {
        source = next;
    }

    ShownPreview().Show(source, volumes_);
    ShownPreview().RetryVolume(connection, volumes_);
    const bool isShown = ShownPreview().IsShown();
    const bool isSwitched =
        wasShown != isShown || (wasShown && lastSerial != ShownPreview().Serial());
    const bool hasChangedMeshes = ShownPreview().TakeChangedMeshes(source) && isShown;
    const auto isLightBaked = [&](const LightBakeKey& light) noexcept {
        return IsLightBaked(world, *registry, *source, light);
    };
    change.answers = change.answers || isSwitched || hasChangedMeshes ||
                     ShownPreview().HasChangedLight(isLightBaked);
    if (change.answers) {
        ShownPreview().UpdateBlocked(source, isLightBaked);
    }

    return isSwitched;
}

bool RenderSceneStaticLighting::SwitchPreview(LevelLightingRegistry& registry,
                                              RenderSceneConnection& connection) noexcept {
    const bool hasFailed = NextPreview().HasFailed();
    if (!hasFailed && !NextPreview().IsReady(volumes_)) {
        return false;
    }

    registry.SwitchPreview();
    shownPreview_ = 1 - shownPreview_;
    NextPreview().Follow(nullptr, connection, volumes_);
    if (hasFailed) {
        // 앞의 것이 비운 메모리로 한 번 더 해 본다.
        ShownPreview().Restart(connection, volumes_);
    }

    return true;
}

bool RenderSceneStaticLighting::IsPublishSettled(
    const LevelLightingRegistry& registry) const noexcept {
    bool isSettled = true;
    registry.ForEachPreviewPublish(
        [this, &isSettled](PublishedLightingState state, uint64 serial) noexcept {
            if (state != PublishedLightingState::Registered) {
                isSettled = isSettled && state == PublishedLightingState::Missing;
                return;
            }

            // 적지 못한 자료는 굽지 않은 것으로 남는다.
            const uint32* number = dataNumbers_.Find(serial);
            const bool isWaiting = number != nullptr && data_[*number].state == DataState::Waiting;
            isSettled = isSettled && !isWaiting && volumes_.AreVolumesSettled(serial);
        });
    return isSettled;
}

bool RenderSceneStaticLighting::IsLightBaked(World& world, LevelLightingRegistry& registry,
                                             const LightmapPreview& source,
                                             const LightBakeKey& light) const noexcept {
    using namespace render_scene_static_lighting_cpp;
    const Result<ObjectHandle> component = registry.FindLightComponent(light);
    if (!component) {
        return false;
    }

    // 구운 뒤 사라진 광원이다.
    if (component.Value().IsNull()) {
        return true;
    }

    // 굽는 중에 Mobility를 바꾼 광원은 동적으로 그린다(FindLight와 같은 규칙).
    if (source.HasStaticLight(light)) {
        return IsStaticComponent(world, component.Value());
    }

    const LightBakeLightFound found = registry.FindValidLight(component.Value());
    return found.IsFound() && found.entry->hasStaticLighting && FindUsed(found.serial) != nullptr;
}

#endif

bool RenderSceneStaticLighting::IsPreviewed(
    [[maybe_unused]] const RenderSceneInstanceLighting& lighting) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    return (lighting.serial & RenderSceneLightmapPreview::InstanceSerialBit) != 0;
#else
    return false;
#endif
}

bool RenderSceneStaticLighting::IsReadyCell(ObjectHandle level) const noexcept {
    return readyCells_.Contains(level);
}

void RenderSceneStaticLighting::Release(Data& data, RenderSceneConnection& connection) noexcept {
    for (const Atlas& atlas : data.atlases) {
        connection.UnuseLightmapAtlas(atlas.key);
    }

    data.atlases.Clear();
}

bool RenderSceneStaticLighting::IsHiddenByPreview(
    [[maybe_unused]] const Data& data) const noexcept {
#if ROCKS_WITH_EDITOR_DATA
    return ShownPreview().HidesLevel(data.level);
#else
    return false;
#endif
}

bool RenderSceneStaticLighting::IsUsed(const Data& data) const noexcept {
    return data.state == DataState::Ready && !data.isOutdated && !(data.isCell && isMainUnready_);
}

const RenderSceneStaticLighting::Data*
RenderSceneStaticLighting::FindUsed(uint64 serial) const noexcept {
    const uint32* number = dataNumbers_.Find(serial);
    return number != nullptr && IsUsed(data_[*number]) ? &data_[*number] : nullptr;
}

RenderSceneInstanceLighting
RenderSceneStaticLighting::FindInstance(World& world, ObjectHandle component, uint32 lod,
                                        uint32 texCoordIndex,
                                        [[maybe_unused]] const AssetId& mesh) const noexcept {
    using namespace render_scene_static_lighting_cpp;
    RenderSceneInstanceLighting lighting;
    auto* registry = world.GetSubsystem<LevelLightingRegistry>();
#if ROCKS_WITH_EDITOR_DATA
    if (const LightmapPreview* source = registry != nullptr ? registry->Preview() : nullptr;
        ShownPreview().IsShowing(source)) {
        const auto key = MakeLightBakeKey(world, allocator_, component);
        if (key && ShownPreview().Find(*source, key.Value(), lod, mesh, texCoordIndex, lighting)) {
            return lighting;
        }
    }
#endif

    if (registry == nullptr || data_.IsEmpty()) {
        return lighting;
    }

    const LightmapInstanceFound found = registry->FindValidInstance(component, lod);
    const Data* data = found.IsFound() ? FindUsed(found.serial) : nullptr;
    if (data == nullptr) {
        return lighting;
    }

    lighting.serial = found.serial;
    lighting.isBaked = true;
    const LightmapInstanceEntry& entry = *found.entry;
    const usize atlas = static_cast<usize>(entry.atlas);
    if (found.atlas == nullptr || atlas >= data->atlases.Size()) {
        return lighting;
    }

    const uint32 first =
        data->highQuality ? HighQualityFirstCoefficient : LowQualityFirstCoefficient;
    lighting.desc.atlas = data->atlases[atlas].id;
    lighting.desc.texCoordIndex = texCoordIndex;
    lighting.desc.coordinateScaleBias = entry.lightmapCoordinateScaleBias;
    for (uint32 index = 0; index < render::RenderLightmapCoefficientCount; ++index) {
        lighting.desc.scaleVectors[index] = entry.scaleVectors[first + index];
        lighting.desc.addVectors[index] = entry.addVectors[first + index];
    }

    lighting.desc.shadowChannelMask = entry.shadowChannelMask;
    lighting.desc.invUniformPenumbraSize = entry.invUniformPenumbraSize;
    return lighting;
}

RenderSceneInstanceLighting
RenderSceneStaticLighting::FindInstances(World& world,
                                         const LightBakeInstanceQuery& query) const noexcept {
    RenderSceneInstanceLighting lighting;
    auto* registry = world.GetSubsystem<LevelLightingRegistry>();
    if (registry == nullptr || data_.IsEmpty()) {
        return lighting;
    }

    const LightmapInstanceFound found = registry->FindValidInstances(query);
    if (found.IsFound() && FindUsed(found.serial) != nullptr) {
        lighting.serial = found.serial;
        lighting.isBaked = true;
    }

    return lighting;
}

RenderSceneLightLighting
RenderSceneStaticLighting::FindLight(World& world, ObjectHandle component) const noexcept {
    using namespace render_scene_static_lighting_cpp;
    RenderSceneLightLighting lighting;
    auto* registry = world.GetSubsystem<LevelLightingRegistry>();
#if ROCKS_WITH_EDITOR_DATA
    if (const LightmapPreview* source = registry != nullptr ? registry->Preview() : nullptr;
        ShownPreview().IsShowing(source)) {
        // 미리보기에는 구운 그림자가 없다. 구운 그림자를 쓰는 광원은 미리보기 물체에서 모두 가려진
        // 것으로 읽혀 빛이 사라진다.
        if (!IsStaticComponent(world, component)) {
            lighting.isPreviewed = true;
            return lighting;
        }

        const auto key = MakeLightBakeKey(world, allocator_, component);
        if (key && source->HasStaticLight(key.Value())) {
            lighting.isValid = true;
            lighting.hasStaticLighting = true;
            lighting.isPreviewed = true;
            return lighting;
        }
    }
#endif

    if (registry == nullptr || data_.IsEmpty()) {
        return lighting;
    }

    const LightBakeLightFound found = registry->FindValidLight(component);
    if (!found.IsFound() || FindUsed(found.serial) == nullptr) {
        return lighting;
    }

    lighting.isValid = true;
    lighting.hasStaticLighting = found.entry->hasStaticLighting;
    lighting.shadowMapChannel = found.entry->shadowMapChannel;
    return lighting;
}

bool RenderSceneStaticLighting::HasUsedLevels() const noexcept {
#if ROCKS_WITH_EDITOR_DATA
    if (ShownPreview().IsShown()) {
        return true;
    }
#endif

    for (const Data& data : data_) {
        if (IsUsed(data)) {
            return true;
        }
    }

    return false;
}

bool RenderSceneStaticLighting::UsesLowQualityLightmaps() const noexcept {
    for (const Data& data : data_) {
        if (IsUsed(data) && !data.highQuality && !IsHiddenByPreview(data)) {
            return true;
        }
    }

    return false;
}

uint32 RenderSceneStaticLighting::PendingAtlases() const noexcept {
    usize count = 0;
    for (const Data& data : data_) {
        count += data.state == DataState::Waiting ? data.atlases.Size() : 0;
    }

    return static_cast<uint32>(count);
}

uint32 RenderSceneStaticLighting::PendingLoads() const noexcept {
    return pendingData_ + PendingAtlases() + volumes_.PendingVolumes();
}

} // namespace rocks
