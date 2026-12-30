#include <WorldIntegration/Rendering/RenderSceneStaticLighting.h>

#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <StaticLightingWorld/LevelLightingRegistry.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>

namespace rocks {

namespace render_scene_static_lighting_cpp {

inline constexpr LogCategory LogRenderStaticLighting{"WorldIntegration.RenderScene"};

// 품질마다 계수 쌍의 첫 칸이다(LightmapInstanceEntry::scaleVectors — HQ 0·1, LQ 2·3).
inline constexpr uint32 HighQualityFirstCoefficient = 0;
inline constexpr uint32 LowQualityFirstCoefficient = 2;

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

    // 볼륨은 그 자료를 쓰는 동안만 켠다. atlas가 실패해 굽지 않은 것으로 그리는 장면에서 켜면
    // Static 광원의 간접광이 겹친다.
    const bool isVolumeChanged =
        volumes_.UpdateUsed([this](uint64 serial) noexcept { return FindUsed(serial) != nullptr; });
    change.usedLevels = change.usedLevels || isVolumeChanged;
    change.sky = hadUsedLevels != HasUsedLevels() || usedLowQuality != UsesLowQualityLightmaps();
    return change;
}

void RenderSceneStaticLighting::Clear(RenderSceneConnection& connection) noexcept {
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

bool RenderSceneStaticLighting::IsReadyCell(ObjectHandle level) const noexcept {
    return readyCells_.Contains(level);
}

void RenderSceneStaticLighting::Release(Data& data, RenderSceneConnection& connection) noexcept {
    for (const Atlas& atlas : data.atlases) {
        connection.UnuseLightmapAtlas(atlas.key);
    }

    data.atlases.Clear();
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
                                        uint32 texCoordIndex) const noexcept {
    using namespace render_scene_static_lighting_cpp;
    RenderSceneInstanceLighting lighting;
    auto* registry = world.GetSubsystem<LevelLightingRegistry>();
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

RenderSceneLightLighting
RenderSceneStaticLighting::FindLight(World& world, ObjectHandle component) const noexcept {
    RenderSceneLightLighting lighting;
    auto* registry = world.GetSubsystem<LevelLightingRegistry>();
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
    for (const Data& data : data_) {
        if (IsUsed(data)) {
            return true;
        }
    }

    return false;
}

bool RenderSceneStaticLighting::UsesLowQualityLightmaps() const noexcept {
    for (const Data& data : data_) {
        if (IsUsed(data) && !data.highQuality) {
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
