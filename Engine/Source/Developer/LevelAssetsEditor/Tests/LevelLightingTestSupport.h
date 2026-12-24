#pragma once

#include "CookedStreamingLevelTestSupport.h"
#include "LevelCellCookTestSupport.h"
#include "LevelStreamingTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <GraphicsTypes/PixelFormat.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <StaticLighting/LevelLightingData.generated.h>
#include <StaticLighting/LevelLightingData.h>
#include <StaticLightingCook/LightingDataTags.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <World/Actor.generated.h>

// 구운 조명이 있는 스트리밍 레벨의 시험 장면이다(LevelLightingCookTests·LevelLightingLoadTests).
namespace rocks::level_lighting_test {

using namespace cooked_streaming_level_test;
using namespace level_cell_cook_test;
using namespace level_streaming_test;

inline constexpr uint64 LightingId = 5600;
inline constexpr StringView LightingPath = "/Game/Maps/Main_BuiltData";

// atlas 텍스처다(가까운 셀 HQ·LQ, 먼 셀 HQ·그림자, 주 몫 HQ, 어느 항목도 쓰지 않는 것).
inline constexpr uint64 NearHqId = 5611;
inline constexpr uint64 NearLqId = 5612;
inline constexpr uint64 FarHqId = 5613;
inline constexpr uint64 FarShadowId = 5614;
inline constexpr uint64 MainHqId = 5615;
inline constexpr uint64 UnusedId = 5616;
inline constexpr uint64 TextureIds[] = {NearHqId,    NearLqId, FarHqId,
                                        FarShadowId, MainHqId, UnusedId};

// 자료의 atlas 번호다. 셀 몫에서는 0부터 다시 매긴다.
inline constexpr int32 UnusedAtlas = 0;
inline constexpr int32 FarAtlas = 1;
inline constexpr int32 NearAtlas = 2;
inline constexpr int32 MainAtlas = 3;

// key 순이 셀 순과 다르다.
inline constexpr LightBakeKey FarKey{1, 1};
inline constexpr LightBakeKey NearKey{1, 2};
inline constexpr LightBakeKey MainKey{1, 3};
inline constexpr LightBakeKey PlacedKey{1, 4};
inline constexpr LightBakeKey GoneKey{1, 5};
inline constexpr LightBakeKey BareKey{1, 6};
inline constexpr LightBakeKey LightKey{2, 1};
inline constexpr LightBakeKey SunKey{2, 2};

// 배치 행의 Guid와 같은 Actor entity는 없지만, 지운 배치의 값이다.
inline constexpr Guid GoneInstance{0x504c4344ull, 77};

inline constexpr int64 FarCellX = 5;
inline constexpr int64 PlacedCellX = 9;
inline constexpr double PlacedX = 9100.0;

inline constexpr uint32 DepthSize = 2;
inline constexpr uint8 DepthBytes[DepthSize * DepthSize * 2] = {1, 2, 3, 4, 5, 6, 7, 8};
inline constexpr int32 IndirectionExtent = 2;
inline constexpr uint8
    IndirectionBytes[IndirectionExtent * IndirectionExtent * IndirectionExtent * 4] = {9, 8, 7, 6};

inline constexpr float NearScale = 0.25f;
inline constexpr float FarScale = 0.5f;

inline bool AppendEntry(LevelLightingData& data, const LightBakeKey& key, uint32 lod, int32 atlas,
                        const Guid& owner, bool isPlacement, float scale) noexcept {
    auto added = data.instances.TryEmplaceBack(data.instances.GetAllocator());
    if (!added) {
        return false;
    }

    LightmapInstanceEntry& entry = *added.Value();
    entry.key = key;
    entry.lod = lod;
    entry.atlas = atlas;
    entry.lightmapCoordinateScaleBias = Vec4(scale, scale, 0.125f, 0.0625f);
    entry.scaleVectors[0] = Vec4(1.0f, 2.0f, 3.0f, 4.0f);
    entry.addVectors[1] = Vec4(5.0f, 6.0f, 7.0f, 8.0f);
    entry.invUniformPenumbraSize = Vec4(1.0f, 0.5f, 0.25f, 0.125f);
    entry.owner = owner;
    entry.ownerIsPlacement = isPlacement;
    return entry.irrelevantLights.TryPushBack(SunKey).IsOk();
}

// 텍스처 하나를 atlas 칸에 건다.
inline bool SetSlot(DescriptorScene& scene, ObjectHandle asset, LevelLightingData& data,
                    int32 atlas, ObjectRef<Texture2D> LightmapAtlas::* slot,
                    uint64 texture) noexcept {
    const usize at = static_cast<usize>(atlas);
    return scene.set.Registry()
        .SetElementReference(scene.set.Access(), asset, data.atlases, at, data.atlases[at].*slot,
                             RepresentativeOf(scene.set, texture))
        .IsOk();
}

struct LitLevelOptions {
    bool isStreaming = true;
    // 거짓이면 셋째 셀에 배치 대신 Actor를 둔다(배치를 펼치지 않는 World에 올리는 시험).
    bool hasPlacement = true;
};

// scene의 Main에 지은 구운 레벨이다: 가까운 Actor(LOD 둘), 먼 Actor, 셋째 셀의 배치나 Actor, 늘
// 읽는 Actor. scene보다 먼저 사라져야 한다(hook 등록).
struct LitLevel {
    explicit LitLevel(DescriptorScene& descriptorScene) noexcept
        : scene(descriptorScene), tokens(descriptorScene.env.allocator) {
    }

    bool Build(const LitLevelOptions& options) noexcept {
        hasPlacement = options.hasPlacement;
        return RegisterLevelLightingDataTypeHooks(nullptr, scene.hooks, tokens).IsOk() &&
               (!options.isStreaming || EnableStreaming(scene)) && MakeActors() && MakeTextures() &&
               MakeLighting() && Link() && (!hasPlacement || PlaceRow());
    }

    bool MakeActors() noexcept {
        const ObjectHandle nearActor = PointActor<Actor>(scene, Vec3d(100.0, 100.0, 0.0));
        const ObjectHandle farActor = PointActor<Actor>(scene, Vec3d(5100.0, 100.0, 0.0));
        const ObjectHandle mainActor = scene.Spawn<Actor>();
        if (nearActor.IsNull() || farActor.IsNull() || mainActor.IsNull()) {
            return false;
        }

        nearOwner = scene.world->GetEntityId(nearActor);
        farOwner = scene.world->GetEntityId(farActor);
        mainOwner = scene.world->GetEntityId(mainActor);
        if (!hasPlacement) {
            const ObjectHandle third = PointActor<Actor>(scene, Vec3d(PlacedX, 100.0, 0.0));
            thirdOwner = third.IsNull() ? Guid{} : scene.world->GetEntityId(third);
            return !third.IsNull() && scene.Save().IsOk();
        }

        Array<InstancedStruct<>> placements(scene.env.allocator);
        InstancedStruct<> element;
        if (!element.Emplace<SavePlacement>(scene.env.types, scene.env.allocator)) {
            return false;
        }

        element.Get<SavePlacement>()->instance = PlacedInstance;
        return placements.TryPushBack(Move(element)).IsOk() &&
               scene.world->SetLevelPlacements(scene.level, Move(placements)).IsOk() &&
               scene.Save().IsOk();
    }

    bool MakeTextures() noexcept {
        for (const uint64 id : TextureIds) {
            auto text = TryFormat(scene.env.allocator, "/Game/Maps/Atlas{}", id);
            if (!text) {
                return false;
            }

            auto path = ParseLogicalPath(scene.env.allocator, text.Value().View());
            if (!path ||
                !scene.set.Create(path.Value(), GeneratedType<Texture2D>::Id(), FixedId(id)) ||
                !Save(id)) {
                return false;
            }
        }

        return true;
    }

    bool MakeLighting() noexcept {
        auto path = ParseLogicalPath(scene.env.allocator, LightingPath);
        if (!path || !scene.set.Create(path.Value(), GeneratedType<LevelLightingData>::Id(),
                                       FixedId(LightingId))) {
            return false;
        }

        auto depth = Stage(DepthBytes);
        auto indirection = Stage(IndirectionBytes);
        if (!depth || !indirection) {
            return false;
        }

        return EditLighting([&](LevelLightingData& data, ObjectHandle asset) noexcept {
                   return Fill(data, asset, depth.Value(), indirection.Value());
               }) &&
               Save(LightingId);
    }

    bool Fill(LevelLightingData& data, ObjectHandle asset, const BulkDataRef& depth,
              const BulkDataRef& indirection) noexcept {
        for (int32 atlas = UnusedAtlas; atlas <= MainAtlas; ++atlas) {
            if (!scene.set.Registry().AddElement(scene.set.Access(), asset, data.atlases)) {
                return false;
            }
        }

        const bool textured =
            SetSlot(scene, asset, data, UnusedAtlas, &LightmapAtlas::hqCoefficients, UnusedId) &&
            SetSlot(scene, asset, data, FarAtlas, &LightmapAtlas::hqCoefficients, FarHqId) &&
            SetSlot(scene, asset, data, FarAtlas, &LightmapAtlas::staticShadow, FarShadowId) &&
            SetSlot(scene, asset, data, NearAtlas, &LightmapAtlas::hqCoefficients, NearHqId) &&
            SetSlot(scene, asset, data, NearAtlas, &LightmapAtlas::lqCoefficients, NearLqId) &&
            SetSlot(scene, asset, data, MainAtlas, &LightmapAtlas::hqCoefficients, MainHqId);
        // 배치는 먼 셀과 텍스처를 나눠 쓴다.
        const bool filled =
            textured && AppendEntry(data, FarKey, 0, FarAtlas, farOwner, false, FarScale) &&
            AppendEntry(data, NearKey, 0, NearAtlas, nearOwner, false, NearScale) &&
            AppendEntry(data, NearKey, 1, NearAtlas, nearOwner, false, NearScale) &&
            AppendEntry(data, MainKey, 0, MainAtlas, mainOwner, false, FarScale) &&
            AppendEntry(data, PlacedKey, 0, FarAtlas, thirdOwner, hasPlacement, FarScale) &&
            AppendEntry(data, GoneKey, 0, MainAtlas, GoneInstance, true, FarScale) &&
            AppendEntry(data, BareKey, 0, NoLightmapAtlas, nearOwner, false, NearScale);
        LightBakeLightEntry light;
        light.key = LightKey;
        light.shadowMapChannel = 1;
        light.depthMap.sizeX = DepthSize;
        light.depthMap.sizeY = DepthSize;
        light.depthMap.depthSamples = depth;
        LightBakeLightEntry sun;
        sun.key = SunKey;
        sun.hasStaticLighting = true;
        auto volume = data.volumes.TryEmplaceBack(data.volumes.GetAllocator());
        if (!filled || !data.lights.TryPushBack(light) || !data.lights.TryPushBack(sun) ||
            !volume) {
            return false;
        }

        VolumeLightmapData& value = volume.Value()->data;
        value.bounds = Box<double>(Vec3d(0.0, 0.0, 0.0), Vec3d(100.0, 100.0, 100.0));
        value.indirectionDimensions =
            IntVec3(IndirectionExtent, IndirectionExtent, IndirectionExtent);
        value.indirection.pixelFormat = static_cast<uint8>(graphics::PixelFormat::RGBA8Uint);
        value.indirection.data = indirection;
        return data.Validate().IsOk();
    }

    // 레벨이 조명 자료를 가리키게 하고 저장한다.
    bool Link() noexcept {
        LevelAsset* level = EditAsset(scene);
        return level != nullptr && level->lightingData.TryAssign(FixedId(LightingId), "").IsOk() &&
               scene.Save().IsOk();
    }

    // 펼친 Actor가 없는 배치는 자리를 모르는 행이라 자리를 준다.
    bool PlaceRow() noexcept {
        LevelAsset* level = EditAsset(scene);
        StreamingActorDescriptor* row =
            level != nullptr ? EditRow(*level, PlacedInstance) : nullptr;
        if (row == nullptr) {
            return false;
        }

        row->spatiallyLoaded = true;
        row->boundsMin = Vec3d(PlacedX, 100.0, 0.0);
        row->boundsMax = Vec3d(PlacedX + 100.0, 200.0, 10.0);
        return true;
    }

    // 조명 자료를 fn(자료, handle)으로 고친다.
    template <class Fn>
    bool EditLighting(Fn&& fn) noexcept {
        const ObjectHandle asset = RepresentativeOf(scene.set, LightingId);
        auto borrowed =
            scene.set.Registry().ResolveForWrite<LevelLightingData>(scene.set.Access(), asset);
        if (!borrowed) {
            return false;
        }

        auto data = borrowed.Value().Get();
        return data && fn(*data.Value(), asset);
    }

    bool Save(uint64 id) noexcept {
        return scene.set.MarkDirty(FixedId(id)).IsOk() &&
               scene.set.Save(FixedId(id), scene.lock, EditorSaveOptions{}).IsOk();
    }

    Result<BulkDataRef> Stage(Span<const uint8> bytes) noexcept {
        Array<uint8> copy(scene.env.allocator);
        if (auto copied = copy.TryAppend(bytes); !copied) {
            return Result<BulkDataRef>::Failure(copied.Error());
        }

        return scene.set.StageBulk(FixedId(LightingId), Move(copy));
    }

    DescriptorScene& scene;
    Array<AssetTypeHookRegistration> tokens;
    bool hasPlacement = true;
    Guid nearOwner{};
    Guid farOwner{};
    Guid mainOwner{};
    // 셋째 셀의 주인이다(배치의 instance나 Actor의 entity).
    Guid thirdOwner = PlacedInstance;
};

// 구운 레벨 하나가 있는 장면이다.
struct LitScene {
    LitScene(const char* name, bool isStreaming) noexcept : scene(name), level(scene) {
        LitLevelOptions options;
        options.isStreaming = isStreaming;
        ready = scene.ready && level.Build(options);
    }

    DescriptorScene scene;
    LitLevel level;
    bool ready = false;
};

} // namespace rocks::level_lighting_test
