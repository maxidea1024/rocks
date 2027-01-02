#pragma once

#include "../../AssetRuntime/Tests/AssetTestSupport.h"
#include "../../AssetRuntime/Tests/GateStreamedIoTestSupport.h"
#include "../../AssetRuntime/Tests/ManagerTestSupport.h"
#include "../../AssetRuntime/Tests/SavedEntriesPreparer.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ValueSame.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <StaticLighting/LevelLightingData.generated.h>
#include <StaticLighting/LevelLightingData.h>
#include <StaticLighting/LightBakeKey.generated.h>
#include <StaticLighting/LightingPart.h>
#include <StaticLighting/LightingPartPayload.h>
#include <StaticLighting/Lightmap/LightmapInstanceEntry.generated.h>
#include <StaticLighting/Volume/PackedVolumeLayers.h>
#include <StaticLighting/Volume/VolumeLightmapData.generated.h>
#include <StaticLighting/Volume/VolumeLightmapEntry.generated.h>
#include <StaticLighting/Volume/VolumeLightmapLayer.generated.h>
#include <StaticLighting/StaticLightingModule.h>
#include <StaticLightingWorld/ComponentLightBakeKey.h>
#include <StaticLightingWorld/LevelLightingRegistry.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/EntityRef.h>
#include <World/Level.generated.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightComponent.h>
#include <World/Lights/PointLightComponent.generated.h>
#include <World/Lights/PointLightComponent.h>
#include <World/World.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/WorldCreationPermit.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <string.h>

// 등록부 시험의 장면이다(Docs/Design/Ignis 14.6.8절 — 시험 지원, 공개 헤더가 아니다). 쿠킹
// LevelLightingData 패키지(atlas 텍스처 패키지 넷, 패키지 안 깊이 맵 bulk)를 시험 AssetManager에
// 두고, 바깥 World(author)에서 지은 Level을 대상 World로 옮겨 편입한다. 등록부 시험과 유효성
// 시험이 나눠 쓴다.
namespace rocks::lighting_registry_test {

using asset_test::AssetEnv;
using asset_test::FixedId;

// 조명 자료 에셋 id다(A·B·C), 색인에 없는 id, atlas 텍스처 패키지 id(hq·lq·sky·shadow 순).
inline constexpr uint64 LitAId = 5701;
inline constexpr uint64 LitBId = 5702;
inline constexpr uint64 LitCId = 5703;
inline constexpr uint64 LitMissingId = 5799;
inline constexpr uint64 LitTextureIds[] = {5711, 5712, 5713, 5714};
inline constexpr usize LitTextureCount = 4;
// 다시 구운 자료의 텍스처 id다. 굽기는 텍스처를 늘 새 id로 만든다(14.16.2절).
inline constexpr uint64 LitNextTextureIds[] = {5721, 5722, 5723, 5724};

// 깊이 맵(2 × 2 half)과 그 bulk id다.
inline constexpr uint32 LitDepthSize = 2;
inline constexpr usize LitDepthBytes = LitDepthSize * LitDepthSize * 2;
inline constexpr uint32 LitDepthBulkId = 1;
// 셀 몫의 벽돌 bulk id다(MakePart).
inline constexpr uint32 LitPackedBulkId = 2;

// 자료 id를 round번 다시 구운 것의 LevelLightingData::publishId다.
inline constexpr Guid LitPublishId(uint64 id, uint64 round = 0) noexcept {
    return Guid{0x5055424c + round, id};
}

// 시험 굽기 키의 high다.
inline constexpr uint64 LitKeyHigh = 0x51;

// 볼륨 몫을 가진 인스턴스 Guid와 볼륨 몫이 없는 인스턴스 Guid다.
inline constexpr Guid LitInstanceGuid{0x1A57, 7};
inline constexpr Guid LitBareInstanceGuid{0x1A57, 8};

// 볼륨 bounds.min.x로 어느 항목인지 구별한다(자기 몫·인스턴스 몫).
inline constexpr double LitOwnVolumeMark = -100.0;
inline constexpr double LitInstanceVolumeMark = -200.0;

// 벽돌이 있는 볼륨의 배치다: 색인 2 × 2 × 1칸, 벽돌 하나(한 변 1칸 — atlas에서 2 texel)다. 조각의
// 벽돌은 색인의 LitPartCell 자리다.
inline constexpr IntVec3 LitVolumeCells = IntVec3(2, 2, 1);
inline constexpr int32 LitVolumeBrickSize = 1;
inline constexpr IntVec3 LitVolumeBricks = IntVec3(2, 2, 2);
inline constexpr usize LitVolumeTexels = 8;
inline constexpr usize LitVolumeIndirectionBytes = 4 * 4;
inline constexpr IntVec3 LitPartCell = IntVec3(1, 0, 0);
// 층 byte를 만드는 씨앗이다(자기 몫, 인스턴스 몫). 층마다 하나씩 오른다.
inline constexpr uint8 LitOwnVolumeSeed = 10;
inline constexpr uint8 LitInstanceVolumeSeed = 40;

// 볼륨 층 byte다(씨앗과 자리마다 다르다).
inline uint8 LitVolumeByte(uint8 seed, usize index) noexcept {
    return static_cast<uint8>(seed * 7 + index * 3);
}

// 적재 규칙이 고치는 LQ 값(음수 scale·작은 add — NormalizeLightmapScaleAdd)이다.
inline constexpr float LitNegativeScale = -1.0f;
inline constexpr float LitTinyAdd = 0.001f;

// 손상 자료의 atlas 번호다(atlas는 하나뿐 — Validate가 CorruptData로 거른다).
inline constexpr int32 LitCorruptAtlas = 5;

inline LightBakeKey LitKey(uint64 low) noexcept {
    LightBakeKey key;
    key.high = LitKeyHigh;
    key.low = low;
    return key;
}

// 조명 자료 하나의 모양이다.
struct LitSpec {
    uint64 id = 0;
    LightBakeKey instanceKey;
    LightBakeKey lightKey;
    // 자기 몫 볼륨(빈 Guid)과 LitInstanceGuid 몫 볼륨을 둔다.
    bool ownVolume = true;
    bool instanceVolume = false;
    // 볼륨에 벽돌을 둔다(거짓이면 범위만 있는 빈 볼륨).
    bool hasVolumeBricks = false;
    // 자기 몫 볼륨이 색인 대신 조각의 자리를 갖는다(주 Level이면 쓸 수 없는 배치).
    bool isOwnVolumePart = false;
    // 볼륨 층을 sidecar에 둔다(RegistryScene::streamedIo로 읽는다).
    bool isVolumeStreamed = false;
    // 참이면 인스턴스 항목이 없는 atlas를 가리킨다(Validate 실패).
    bool corrupt = false;
    // 인스턴스 항목이 라이트맵 없이 빛을 가리기만 한 것이다.
    bool occluderOnly = false;
    // 고품질 계수가 없는 atlas를 만든다(고품질을 굽지 않았거나 쿠킹이 뺀 자료).
    bool lowQualityOnly = false;
    // 광원 항목의 값이다. 기본은 Static 광원이다.
    bool hasStaticLighting = true;
    int32 shadowMapChannel = 0;
    // 다시 구운 횟수다(publishId가 달라진다).
    uint64 round = 0;
    // 거짓이면 publishId가 비어 있다(이 칸이 생기기 전에 구운 자료).
    bool hasPublishId = true;
};

// 등록부 Warning을 센다("could not be loaded"·"already provided"·"could not be used"·"did not
// arrive"). 렌더 장면이 볼륨을 쓰지 않는다는 Warning("The volume lightmap of level")도 센다.
class RegistryWarningCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning &&
            Contains(event.messageTemplate, "The volume lightmap of level")) {
            ++unusedVolumes;
        }

        if (event.level != LogLevel::Warning ||
            !(event.category == StringView("StaticLightingWorld"))) {
            return Result<void>::Success();
        }

        if (Contains(event.messageTemplate, "could not be loaded")) {
            ++unloadable;
        } else if (Contains(event.messageTemplate, "already provided")) {
            ++duplicates;
        } else if (Contains(event.messageTemplate, "could not be used")) {
            ++unusable;
        } else if (Contains(event.messageTemplate, "did not arrive")) {
            ++undelivered;
        }

        return Result<void>::Success();
    }

    static bool Contains(StringView text, const char* needle) noexcept {
        const usize bytes = strlen(needle);
        for (usize start = 0; start + bytes <= text.ByteCount(); ++start) {
            if (memcmp(text.Data() + start, needle, bytes) == 0) {
                return true;
            }
        }

        return false;
    }

    uint32 unloadable = 0;
    uint32 duplicates = 0;
    uint32 unusable = 0;
    uint32 undelivered = 0;
    uint32 unusedVolumes = 0;
};

// 시험 구간의 로그(Manual 모드 — Pump로 받는다)다.
struct RegistryLogs {
    RegistryLogs() noexcept : logs(logAllocator, Config()), installed(logs) {
        started = logs.Start().IsOk() && logs.AddSink(counter).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Unloadable() noexcept {
        (void)logs.Pump();
        return counter.unloadable;
    }

    uint32 Duplicates() noexcept {
        (void)logs.Pump();
        return counter.duplicates;
    }

    uint32 Unusable() noexcept {
        (void)logs.Pump();
        return counter.unusable;
    }

    uint32 Undelivered() noexcept {
        (void)logs.Pump();
        return counter.undelivered;
    }

    uint32 UnusedVolumes() noexcept {
        (void)logs.Pump();
        return counter.unusedVolumes;
    }

    RegistryWarningCounter counter;
    SystemAllocator logAllocator;
    LogSystem logs;
    LogInstallScope installed;
    bool started = false;
};

// 바뀜 알림 기록이다.
struct ChangeRecord {
    static void Record(void* owner, World& world, ObjectHandle level,
                       LevelLightingChange change) noexcept {
        auto* record = static_cast<ChangeRecord*>(owner);
        if (record->count < Capacity) {
            record->levels[record->count] = level;
            record->changes[record->count] = change;
        }

        ++record->count;
        auto* registry = world.GetSubsystem<LevelLightingRegistry>();
        if (registry != nullptr) {
            // 알림 안에서는 찾기만 된다(더하기·지우기는 Busy, 새 판 요청은 무동작).
            registry->RequestChangedData();
            auto added = registry->AddChangeListener(&Record, nullptr);
            record->addBusy = !added && added.Error() == ErrorCode::Busy;
            auto removed = registry->RemoveChangeListener(&Record, owner);
            record->removeBusy = !removed && removed.Error() == ErrorCode::Busy;
            if (!record->watched.IsNull()) {
                record->watchedFound = registry->FindInstance(record->watchedKey, 0).IsFound();
            }

            // 알림 안에서도 주 Level 볼륨은 기준 볼륨이다(World가 알림 앞에서 주 Level을 정한다).
            if (record->count <= Capacity) {
                record->isBase[record->count - 1] = registry->FindVolume(level).isBase;
            }

            if (AssetManager* manager = registry->Manager(); manager != nullptr) {
                auto bound = registry->BindManager(*manager);
                record->bindBusy = !bound && bound.Error() == ErrorCode::Busy;
            }
        }
    }

    bool Has(usize index, ObjectHandle level, LevelLightingChange change) const noexcept {
        return index < count && index < Capacity && levels[index] == level &&
               changes[index] == change;
    }

    static constexpr usize Capacity = 16;
    ObjectHandle levels[Capacity];
    LevelLightingChange changes[Capacity] = {};
    // 알림 때 그 Level의 FindVolume(...).isBase다.
    bool isBase[Capacity] = {};
    usize count = 0;
    bool addBusy = false;
    bool removeBusy = false;
    bool bindBusy = false;
    // 비지 않으면 알림 때 watchedKey가 찾아지는지 기록한다.
    ObjectHandle watched;
    LightBakeKey watchedKey;
    bool watchedFound = false;
};

// author World의 Level 하나와 그 첫 Actor 아래 컴포넌트다.
struct AuthoredLevel {
    ObjectHandle level;
    ObjectHandle component;
};

// 쿠킹 조명 자료를 올린 AssetManager와 등록부를 가진 대상 World, Level을 짓는 author World다.
struct RegistryScene {
    explicit RegistryScene(AssetEnv& sceneEnv) noexcept
        : env(sceneEnv), preparer(sceneEnv.allocator), rig(sceneEnv), depth(sceneEnv.allocator),
          volumeBytes(sceneEnv.allocator) {
    }

    ~RegistryScene() {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        if (author.Get() != nullptr) {
            CHECK(author->Shutdown());
        }

        author.Reset();
    }

    bool MakeAuthor() noexcept {
        WorldDesc desc;
        desc.name = "LightingAuthor";
        desc.kind = worldKind;
        desc.context = {0x4c4155ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        author = Move(made.Value());
        return true;
    }

    // author에 Level을 짓는다(main이면 WorldSettings 먼저, 다음 Actor 하나와 SceneComponent). 편집
    // World는 Level과 함께 WorldSettings를 만든다.
    AuthoredLevel Author(bool main) noexcept {
        AuthoredLevel authored;
        auto level = author->CreateLevel("Lit");
        if (!level) {
            return authored;
        }

        SpawnParams params;
        params.level = level.Value();
        if (main && worldKind != WorldKind::Editor && !author->SpawnActor<WorldSettings>(params)) {
            return authored;
        }

        auto actor = author->SpawnActor<Actor>(params);
        if (!actor) {
            return authored;
        }

        auto component = author->AddComponent<SceneComponent>(actor.Value());
        if (!component) {
            return authored;
        }

        authored.level = level.Value();
        authored.component = component.Value();
        return authored;
    }

    // authored Level에 Movable 점광원을 가진 Actor 하나를 더한다(실패하면 null).
    template <class T = PointLightComponent>
    ObjectHandle AuthorLight(const AuthoredLevel& authored) noexcept {
        SpawnParams params;
        params.level = authored.level;
        auto actor = author->SpawnActor<Actor>(params);
        if (!actor) {
            return {};
        }

        auto light = author->AddComponent<T>(actor.Value());
        return light ? light.Value() : ObjectHandle{};
    }

    // author 컴포넌트의 mobility를 바꾼다(편입 전).
    bool MakeMobility(ObjectHandle component, ComponentMobility mobility) noexcept {
        return author
            ->With<SceneComponent>(
                component,
                [mobility](SceneComponent& value) noexcept { value.SetMobility(mobility); })
            .IsOk();
    }

    bool MakeStatic(ObjectHandle component) noexcept {
        return MakeMobility(component, ComponentMobility::Static);
    }

    // author 컴포넌트의 단독 편입 뒤 키다(단독 편입은 Entity ID가 그대로다).
    LightBakeKey AuthoredKey(const AuthoredLevel& authored) noexcept {
        return AuthoredKey(authored.component);
    }

    LightBakeKey AuthoredKey(ObjectHandle component) noexcept {
        auto key = MakeLightBakeKey(*author, env.allocator, component);
        return key ? key.Value() : LightBakeKey{};
    }

    // atlas 텍스처 패키지 넷을 쓴다.
    bool WriteTextures() noexcept {
        ObjectRegistry& registry = *env.source;
        for (usize index = 0; index < LitTextureCount; ++index) {
            auto made = NewPackage(registry, registry.OwnerAccess(), FixedId(textureIds[index]),
                                   PackageKind::Cooked);
            if (!made) {
                return false;
            }

            texturePackages[index] = Move(made.Value());
            textures[index] = asset_test::Make<Texture2D>(registry, GeneratedType<Texture2D>::Id(),
                                                          texturePackages[index].Handle(), "");
            if (textures[index].IsNull() ||
                !Keep(asset_test::Write(env.allocator, registry, texturePackages[index].Handle(),
                                        asset_test::CookedOptions()),
                      textureIds[index])) {
                return false;
            }
        }

        return true;
    }

    // spec의 조명 자료 패키지를 쓴다.
    bool WriteLighting(const LitSpec& spec) noexcept {
        ObjectRegistry& registry = *env.source;
        const ObjectAccessContext& access = registry.OwnerAccess();
        auto made = NewPackage(registry, access, FixedId(spec.id), PackageKind::Cooked);
        if (!made) {
            return false;
        }

        RootRef<Package> package = Move(made.Value());
        const ObjectHandle handle = asset_test::Make<LevelLightingData>(
            registry, GeneratedType<LevelLightingData>::Id(), package.Handle(), "");
        if (handle.IsNull()) {
            return false;
        }

        if (depth.IsEmpty()) {
            if (!depth.TryResize(LitDepthBytes)) {
                return false;
            }

            for (usize index = 0; index < LitDepthBytes; ++index) {
                depth[index] = static_cast<uint8>(0x31 + index * 3);
            }
        }

        // 층 byte를 모두 담는 자리를 미리 잡는다(bulk가 그 자리를 가리킨다).
        volumeBytes.Clear();
        if (!volumeBytes.TryReserve(MaxVolumeBytes)) {
            return false;
        }

        asset_test::TestBulkSource bulkSource;
        const BulkDataRef depthRef = bulkSource.Add(LitDepthBulkId, depth.View());
        const bool filled = asset_test::WithBorrow<LevelLightingData>(
            registry, handle, [&](LevelLightingData& value) noexcept {
                value.publishId = spec.hasPublishId ? LitPublishId(spec.id, spec.round) : Guid{};
                auto at = registry.AddElement(access, handle, value.atlases);
                if (!at) {
                    return false;
                }

                const usize index = at.Value();
                LightmapAtlas& atlas = value.atlases[index];
                if ((!spec.lowQualityOnly &&
                     !registry
                          .SetElementReference(access, handle, value.atlases, index,
                                               atlas.hqCoefficients, textures[0])
                          .IsOk()) ||
                    !registry
                         .SetElementReference(access, handle, value.atlases, index,
                                              atlas.lqCoefficients, textures[1])
                         .IsOk() ||
                    !registry
                         .SetElementReference(access, handle, value.atlases, index,
                                              atlas.skyOcclusion, textures[2])
                         .IsOk() ||
                    !registry
                         .SetElementReference(access, handle, value.atlases, index,
                                              atlas.staticShadow, textures[3])
                         .IsOk()) {
                    return false;
                }

                auto instance = value.instances.TryEmplaceBack(env.allocator);
                if (!instance) {
                    return false;
                }

                LightmapInstanceEntry& entry = *instance.Value();
                entry.key = spec.instanceKey;
                entry.atlas = spec.corrupt        ? LitCorruptAtlas
                              : spec.occluderOnly ? NoLightmapAtlas
                                                  : 0;
                entry.lightmapCoordinateScaleBias = Vec4(0.5f, 0.5f, 0.25f, 0.0f);
                entry.scaleVectors[2] = Vec4(LitNegativeScale, 1.0f, 1.0f, 1.0f);
                entry.addVectors[2] = Vec4(LitTinyAdd, 0.5f, 0.5f, 0.0f);
                // 가리기만 한 물체의 항목에는 그림자 채널도 광원 목록도 없다(Ignis 9.6절).
                entry.shadowChannelMask = spec.occluderOnly ? 0 : 1;
                if (!spec.occluderOnly && !entry.irrelevantLights.TryPushBack(LitKey(0x99))) {
                    return false;
                }

                LightBakeLightEntry light;
                light.key = spec.lightKey;
                light.hasStaticLighting = spec.hasStaticLighting;
                light.shadowMapChannel = spec.shadowMapChannel;
                light.depthMap.sizeX = LitDepthSize;
                light.depthMap.sizeY = LitDepthSize;
                light.depthMap.depthSamples = depthRef;
                if (!value.lights.TryPushBack(light)) {
                    return false;
                }

                if (spec.ownVolume &&
                    !AddVolume(value, Guid{}, LitOwnVolumeMark, spec, bulkSource)) {
                    return false;
                }

                return !spec.instanceVolume ||
                       AddVolume(value, LitInstanceGuid, LitInstanceVolumeMark, spec, bulkSource);
            });
        if (!filled) {
            return false;
        }

        PackageWriteOptions options = asset_test::CookedOptions();
        options.bulkSource = &bulkSource;
        MemoryPackageSink sidecar(env.allocator);
        options.sidecar = &sidecar;
        Array<uint8> bytes = asset_test::Write(env.allocator, registry, package.Handle(), options);
        return Keep(Move(bytes), spec.id, sidecar.Take());
    }

    bool AddVolume(LevelLightingData& value, const Guid& instance, double mark, const LitSpec& spec,
                   asset_test::TestBulkSource& bulkSource) noexcept {
        auto volume = value.volumes.TryEmplaceBack(env.allocator);
        if (!volume) {
            return false;
        }

        volume.Value()->levelInstance = instance;
        volume.Value()->data.bounds.min = Vec3d(mark, -10.0, -10.0);
        volume.Value()->data.bounds.max = Vec3d(10.0, 10.0, 10.0);
        const bool isPart = instance != Guid{} || spec.isOwnVolumePart;
        const uint8 seed = instance == Guid{} ? LitOwnVolumeSeed : LitInstanceVolumeSeed;
        return !spec.hasVolumeBricks ||
               FillVolume(volume.Value()->data, isPart, seed, spec.isVolumeStreamed, bulkSource);
    }

    // 볼륨에 벽돌 하나를 채운다. 조각의 범위는 바탕과 같다.
    bool FillVolume(VolumeLightmapData& data, bool isPart, uint8 seed, bool isStreamed,
                    asset_test::TestBulkSource& bulkSource) noexcept {
        data.bounds.min = Vec3d(LitOwnVolumeMark, -10.0, -10.0);
        data.indirectionDimensions = LitVolumeCells;
        data.brickSize = LitVolumeBrickSize;
        data.brickDataDimensions = LitVolumeBricks;
        bool filled = true;
        const auto setLayer = [&](VolumeLightmapLayer& layer, graphics::PixelFormat format,
                                  usize bytes) noexcept {
            const usize first = volumeBytes.Size();
            for (usize index = 0; index < bytes; ++index) {
                filled = filled && volumeBytes.TryPushBack(LitVolumeByte(seed, index)).IsOk();
            }

            ++seed;
            layer.pixelFormat = static_cast<decltype(layer.pixelFormat)>(format);
            layer.data = bulkSource.Add(
                static_cast<uint32>(bulkSource.count + 1), volumeBytes.View().Slice(first, bytes),
                isStreamed ? PackageBulkPlacement::Sidecar : PackageBulkPlacement::Package);
        };
        constexpr usize ColorBytes = LitVolumeTexels * 4;
        setLayer(data.ambientVector, graphics::PixelFormat::RG11B10Ufloat, ColorBytes);
        for (VolumeLightmapLayer& layer : data.shCoefficients) {
            setLayer(layer, graphics::PixelFormat::BGRA8Unorm, ColorBytes);
        }

        setLayer(data.skyBentNormal, graphics::PixelFormat::BGRA8Unorm, ColorBytes);
        setLayer(data.directionalLightShadowing, graphics::PixelFormat::R8Unorm, LitVolumeTexels);
        if (isPart) {
            return filled && data.subLevelBrickPositions.TryPushBack(LitPartCell).IsOk();
        }

        setLayer(data.indirection, graphics::PixelFormat::RGBA8Uint, LitVolumeIndirectionBytes);
        return filled;
    }

    // 쓴 byte를 장면 노드로 둔다(쿠킹이 끝날 때까지 살아야 한다).
    bool Keep(Array<uint8>&& bytes, uint64 id) noexcept {
        return Keep(Move(bytes), id, Array<uint8>(env.allocator));
    }

    bool Keep(Array<uint8>&& bytes, uint64 id, Array<uint8>&& sidecar) noexcept {
        if (bytes.IsEmpty() || packageCount + 2 > MaxPackages) {
            return false;
        }

        auto kept = UniquePtr<Array<uint8>>::TryMake(env.allocator, Move(bytes));
        if (!kept) {
            return false;
        }

        auto keptSidecar = UniquePtr<Array<uint8>>::TryMake(env.allocator, Move(sidecar));
        if (!keptSidecar) {
            return false;
        }

        auto& node = rig.scene.Add(id);
        node.cookedPackage = kept.Value()->View();
        node.cookedSidecar = keptSidecar.Value()->View();
        packages[packageCount++] = Move(kept.Value());
        packages[packageCount++] = Move(keptSidecar.Value());
        return true;
    }

    // 텍스처와 specs를 쿠킹한다(AssetManager는 시작하지 않는다).
    bool Write(Span<const LitSpec> specs) noexcept {
        if (!WriteTextures()) {
            return false;
        }

        for (const LitSpec& spec : specs) {
            if (!WriteLighting(spec)) {
                return false;
            }
        }

        return rig.Cook();
    }

    // 텍스처와 specs를 쿠킹하고 AssetManager를 시작한다.
    bool Cook(Span<const LitSpec> specs) noexcept {
        if (!Write(specs)) {
            return false;
        }

        if (isRefreshable) {
            for (const CookedManifestEntry& entry : rig.scene.manifest.entries) {
                if (!preparer.Save(entry)) {
                    return false;
                }
            }

            rig.config.preparer = &preparer;
        }

        if (streamedIo != nullptr) {
            rig.config.streamedIo = streamedIo;
            for (usize index = 0; index < rig.scene.FileCount(); ++index) {
                if (!rig.scene.SidecarAt(index).IsEmpty() &&
                    !streamedIo->Add(rig.scene.SidecarPathAt(index),
                                     rig.scene.SidecarAt(index).View())) {
                    return false;
                }
            }
        }

        return rig.Start();
    }

    // 디스크의 파일을 version의 것으로 바꾼다(isRefreshable). AssetManager는 아직 모른다. version은
    // Write만 한 다른 장면이고 이 장면이 쓰는 동안 산다(LitVersion).
    bool SaveFiles(RegistryScene& version) noexcept {
        if (!rig.io.AddScene(version.rig.scene)) {
            return false;
        }

        for (const CookedManifestEntry& entry : version.rig.scene.manifest.entries) {
            if (!preparer.Save(entry)) {
                return false;
            }
        }

        return true;
    }

    // ids의 파일이 바뀌었다고 AssetManager에 알린다. 로드 중인 에셋은 다 읽은 뒤에 바뀐다.
    bool Refresh(std::initializer_list<uint64> ids) noexcept {
        Array<AssetId> assets(env.allocator);
        for (const uint64 id : ids) {
            if (!assets.TryPushBack(FixedId(id))) {
                return false;
            }
        }

        return rig.manager->RefreshAssets(assets.View()).IsOk() && rig.Pump();
    }

    bool Save(RegistryScene& version, std::initializer_list<uint64> ids) noexcept {
        return SaveFiles(version) && Refresh(ids);
    }

    // 바뀐 에셋이 모두 새 판이 되고 등록부가 그것을 올릴 때까지 프레임을 돌린다.
    bool SettleChanges() noexcept {
        // 바꾸기 → 요청 → 옛 판 놓기 → 로드 중에 또 바뀐 것의 요청 → 옛 판 놓기 순이다.
        constexpr uint32 Frames = 5;
        for (uint32 frame = 0; frame < Frames; ++frame) {
            registry->RequestChangedData();
            if (!rig.Settle()) {
                return false;
            }
        }

        return rig.manager->PendingRefreshes() == 0;
    }

    // 등록부를 가진 대상 World를 만든다. bind면 AssetManager에 묶는다.
    // isOuter면 묶는 대신 World 바깥 조회 창에 AssetManager를 둔다(에디터 편집 World와 같다).
    // extraSubsystem이 있으면 등록부 뒤에 함께 넣는다.
    bool MakeWorld(bool bind, bool isOuter = false,
                   const WorldSubsystemType* extraSubsystem = nullptr) noexcept {
        world = NewWorld(1, isOuter, extraSubsystem);
        registry = world.Get() != nullptr ? world->GetSubsystem<LevelLightingRegistry>() : nullptr;
        return registry != nullptr && (!bind || registry->BindManager(*rig.manager).IsOk());
    }

    // MakeWorld와 같은 World를 하나 더 만든다(실패하면 null). context는 World마다 다르다. 받은 쪽이
    // Shutdown한다.
    UniquePtr<World> NewWorld(uint64 context, bool isOuter = false,
                              const WorldSubsystemType* extraSubsystem = nullptr) noexcept {
        subsystems[0] = LevelLightingRegistry::Type();
        if (extraSubsystem != nullptr) {
            subsystems[1] = *extraSubsystem;
        }

        WorldDesc desc;
        desc.name = "LightingTarget";
        desc.kind = worldKind;
        desc.context = {0x4c5447ull, context};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.subsystems =
            Span<const WorldSubsystemType>(subsystems, extraSubsystem != nullptr ? 2 : 1);
        if (isOuter) {
            desc.outerSubsystems.context = rig.manager.Get();
            desc.outerSubsystems.find = [](const void* context,
                                           SubsystemKey key) noexcept -> void* {
                return key == SubsystemKeyOf<AssetManager>() ? const_cast<void*>(context) : nullptr;
            };
        }

        Allocator& used = worldAllocator != nullptr ? *worldAllocator : env.allocator;
        auto made = UniquePtr<World>::TryMake(env.allocator, used, env.types, desc);
        if (!made || !made.Value()->Initialize()) {
            return {};
        }

        return Move(made.Value());
    }

    // authored Level을 대상 World로 옮겨 편입한다(lighting이 0이면 자료 없음).
    ObjectHandle Adopt(const AuthoredLevel& authored, uint64 lighting, Guid instance = {},
                       bool main = false, AssetId levelAsset = {},
                       int32 streamingCell = NoStreamingCell,
                       SharedPtr<const LevelLightingPayload> payload = {}) noexcept {
        LevelAdoptOptions options;
        options.lightingData = lighting != 0 ? FixedId(lighting) : AssetId{};
        options.levelInstanceGuid = instance;
        options.levelAsset = levelAsset;
        options.main = main;
        options.streamingCell = streamingCell;
        options.lightingPayload = Move(payload);
        return AdoptInto(*world, authored, Move(options));
    }

    // authored Level을 target World로 옮겨 편입한다(실패하면 null). target은 env.types로 만든
    // 것이다.
    ObjectHandle AdoptInto(World& target, const AuthoredLevel& authored,
                           LevelAdoptOptions&& options) noexcept {
        auto bytes =
            SaveObjectGraph(env.allocator, author->Objects(), author->Access(), authored.level);
        if (!bytes) {
            return {};
        }

        Result<RootRef<Object>> loaded = Result<RootRef<Object>>::Failure(ErrorCode::NotFound);
        {
            // 바깥 생성 허가는 읽는 동안만 쥔다(편입은 World API다).
            auto permit = target.BeginExternalCreation();
            if (!permit) {
                return {};
            }

            ObjectGraphLoadOptions load;
            load.worldOnlyCreationKey = permit.Value().CreationKey();
            loaded = LoadObjectGraph(env.allocator, target.Objects(), env.types, target.Access(),
                                     bytes.Value().View(), load);
        }

        if (!loaded) {
            return {};
        }

        const ObjectHandle level = loaded.Value().Handle();
        auto adopted = target.AdoptLevel(Move(loaded.Value()), Move(options));
        return adopted ? level : ObjectHandle{};
    }

    // 로더가 읽어 둔 것과 같은 조명 몫이다. 항목은 instances의 키(순서는 상관없다)이고 첫 atlas를
    // 쓴다. isMain이면 광원 LitKey(0x101)과 자기 몫 볼륨도 든다. hasExtraVolume이면 주 몫에는
    // LitInstanceGuid의 볼륨을, 셀 몫에는 고운 벽돌 하나를 더한다. 실패하면 null이다.
    SharedPtr<const LevelLightingPayload> MakePart(Span<const LightBakeKey> instances,
                                                   AssetId texture, bool isMain,
                                                   bool hasExtraVolume = false) noexcept {
        LightingPart part(env.allocator);
        LightingAtlasTextures atlas;
        atlas.hqCoefficients = texture;
        bool filled = part.atlases.TryPushBack(atlas).IsOk();
        for (const LightBakeKey& key : instances) {
            LightmapInstanceEntry entry(env.allocator);
            entry.key = key;
            entry.atlas = 0;
            entry.addVectors[2] = Vec4(LitTinyAdd, 0.5f, 0.5f, 0.0f);
            entry.scaleVectors[2] = Vec4(LitNegativeScale, 1.0f, 1.0f, 1.0f);
            filled = filled && part.instances.TryPushBack(Move(entry)).IsOk();
        }

        part.instances.Sort(
            [](const LightmapInstanceEntry& left, const LightmapInstanceEntry& right) noexcept {
                return LightBakeKeyLess(left.key, right.key);
            });
        if (isMain) {
            LightBakeLightEntry light;
            light.key = LitKey(0x101);
            light.hasStaticLighting = true;
            filled =
                filled && part.lights.TryPushBack(light).IsOk() &&
                AddPartVolume(part, Guid{}, LitOwnVolumeMark) &&
                (!hasExtraVolume || AddPartVolume(part, LitInstanceGuid, LitInstanceVolumeMark));
        } else if (hasExtraVolume) {
            filled =
                filled && AddPartVolume(part, Guid{}, LitOwnVolumeMark) && PackPartVolume(part);
        }

        const Span<const BulkDataRef> bulk(&part.packedVolume, part.packedVolume.IsEmpty() ? 0 : 1);
        Array<uint8> bytes(env.allocator);
        auto made = SharedPtr<LightingPartPayload>::TryMake(env.allocator, env.allocator);
        if (!filled || !WriteLightingPart(part, bulk, bytes) || !made ||
            !made.Value()->Read(bytes.View(), bulk)) {
            return {};
        }

        return Move(made.Value());
    }

    // 범위만 있는 볼륨이다.
    bool AddPartVolume(LightingPart& part, const Guid& instance, double mark) noexcept {
        VolumeLightmapEntry volume(env.allocator);
        volume.levelInstance = instance;
        volume.data.bounds.min = Vec3d(mark, -10.0, -10.0);
        volume.data.bounds.max = Vec3d(10.0, 10.0, 10.0);
        return part.volumes.TryPushBack(Move(volume)).IsOk();
    }

    // 첫 볼륨을 층을 이은 벽돌 하나로 채운다. 등록부는 벽돌의 byte를 읽지 않으므로 ref만 있다.
    static bool PackPartVolume(LightingPart& part) noexcept {
        VolumeLightmapData& data = part.volumes[0].data;
        data.indirectionDimensions = LitVolumeCells;
        data.brickSize = LitVolumeBrickSize;
        data.brickDataDimensions = LitVolumeBricks;
        part.packedVolume.bulkId = LitPackedBulkId;
        part.packedVolume.hash.bytes[0] = 1;
        for (usize index = 0; index < PackedVolumeLayerCount; ++index) {
            VolumeLightmapLayer& layer = PackedVolumeLayer(data, index);
            const bool isShadowing = &layer == &data.directionalLightShadowing;
            const auto format = index == 0    ? graphics::PixelFormat::RG11B10Ufloat
                                : isShadowing ? graphics::PixelFormat::R8Unorm
                                              : graphics::PixelFormat::BGRA8Unorm;
            layer.pixelFormat = static_cast<decltype(layer.pixelFormat)>(format);
            layer.data.bulkId = LitPackedBulkId;
            layer.data.rawBytes = LitVolumeTexels * (isShadowing ? 1 : 4);
            part.packedVolume.rawBytes += layer.data.rawBytes;
        }

        return data.subLevelBrickPositions.TryPushBack(LitPartCell).IsOk();
    }

    // 자료 id의 자기 몫 볼륨(LitSpec::isOwnVolumePart)을 벽돌로 갖는 셀 몫이다. byte는 그
    // 패키지에서 읽는다. texture가 있으면 그것을 고품질 계수로 쓰는 atlas를 둔다. 실패하면
    // null이다.
    SharedPtr<const LevelLightingPayload> MakeBrickPart(uint64 id, AssetId texture = {}) noexcept {
        AssetLease lease;
        if (!MakeResident(id, lease)) {
            return {};
        }

        LightingPart part(env.allocator);
        Array<BulkDataRef> bulk(env.allocator);
        VolumeLightmapEntry volume(env.allocator);
        LightingAtlasTextures atlas;
        atlas.hqCoefficients = texture;
        bool filled = texture.IsNull() || part.atlases.TryPushBack(atlas).IsOk();
        const auto visited = rig.manager->With(lease, [&](ObjectHandle object) noexcept {
            const auto* lighting =
                asset_test::Pointer<LevelLightingData>(rig.manager->Registry(), object);
            if (lighting == nullptr || lighting->volumes.IsEmpty()) {
                filled = false;
                return;
            }

            const VolumeLightmapData& source = lighting->volumes[0].data;
            volume.data.bounds = source.bounds;
            volume.data.indirectionDimensions = source.indirectionDimensions;
            volume.data.brickSize = source.brickSize;
            volume.data.brickDataDimensions = source.brickDataDimensions;
            filled = filled && volume.data.subLevelBrickPositions
                                   .TryAppend(source.subLevelBrickPositions.View())
                                   .IsOk();
            for (usize index = 0; index < PackedVolumeLayerCount; ++index) {
                const VolumeLightmapLayer& layer = PackedVolumeLayer(source, index);
                PackedVolumeLayer(volume.data, index) = layer;
                filled = filled && bulk.TryPushBack(layer.data).IsOk();
            }
        });
        Array<uint8> bytes(env.allocator);
        auto made = SharedPtr<LightingPartPayload>::TryMake(env.allocator, env.allocator);
        if (!visited || !filled || !part.volumes.TryPushBack(Move(volume)) ||
            !WriteLightingPart(part, bulk.View(), bytes) || !made ||
            !made.Value()->Read(bytes.View(), bulk.View())) {
            return {};
        }

        made.Value()->SetPackage(Move(lease));
        return Move(made.Value());
    }

    // 에셋을 상주시킨다(lease를 쥔다 — 상주 경로 시험).
    bool MakeResident(uint64 id, AssetLease& lease) noexcept {
        AssetRequest request;
        request.id = FixedId(id);
        auto loaded = rig.manager->LoadBlocking(request, "LevelLightingRegistryTests");
        if (!loaded) {
            return false;
        }

        lease = Move(loaded.Value());
        return true;
    }

    // streamedIo에 쌓인 읽기를 모두 내보내고 검증한다.
    void CompleteStreamedReads() noexcept {
        while (!streamedIo->held.IsEmpty() || !rig.worker.pending.IsEmpty()) {
            streamedIo->Complete();
            rig.worker.RunAll();
        }
    }

    // 대상 World에서 굽기 키가 key인 컴포넌트다(없으면 null).
    ObjectHandle FindComponent(const LightBakeKey& key) noexcept {
        ObjectHandle found;
        world->ForEachActor([&](ObjectHandle actor) noexcept {
            (void)world->With<Actor>(actor, [&](Actor& value) noexcept {
                for (const ObjectHandle component : value.Components()) {
                    auto made = MakeLightBakeKey(*world, env.allocator, component);
                    if (made && made.Value() == key) {
                        found = component;
                    }
                }
            });
        });
        return found;
    }

    // 편입한 Level 첫 Actor의 첫 컴포넌트다.
    ObjectHandle ComponentOf(ObjectHandle level) noexcept {
        auto found = world->With<Level>(level, [this](Level& value) noexcept {
            for (const ObjectHandle actor : value.Actors()) {
                auto first = world->With<Actor>(actor, [](Actor& a) noexcept {
                    return a.Components().IsEmpty() ? ObjectHandle{} : a.Components()[0];
                });
                if (first && !first.Value().IsNull()) {
                    return first.Value();
                }
            }

            return ObjectHandle{};
        });
        return found ? found.Value() : ObjectHandle{};
    }

    // 패키지와 그 sidecar(없으면 빈 칸)를 센다.
    static constexpr usize MaxPackages = 24;
    // 자료 하나의 볼륨 층 byte를 담고 남는다.
    static constexpr usize MaxVolumeBytes = 1024;
    AssetEnv& env;
    // 쓴 패키지 byte다. AssetManager(rig)가 쿠킹 byte를 가리키므로 rig보다 먼저 선언해 늦게 놓는다.
    UniquePtr<Array<uint8>> packages[MaxPackages];
    usize packageCount = 0;
    // 볼륨 층을 sidecar에 두는 시험이 Cook 앞에 채운다. 장면보다 오래 살아야 한다.
    asset_test::GateStreamedIo* streamedIo = nullptr;
    // 다시 저장하는 시험이 Cook 앞에 켠다. 에디터처럼 준비자가 에셋을 넘긴다(Save·Refresh).
    bool isRefreshable = false;
    // AssetManager(rig)보다 오래 살아야 한다.
    asset_test::SavedEntriesPreparer preparer;
    asset_test::ManagerRig rig;
    Array<uint8> depth;
    Array<uint8> volumeBytes;
    // atlas 텍스처의 id다(hq·lq·sky·shadow 순). 다시 구운 장면은 LitNextTextureIds를 쓴다.
    uint64 textureIds[LitTextureCount] = {LitTextureIds[0], LitTextureIds[1], LitTextureIds[2],
                                          LitTextureIds[3]};
    RootRef<Package> texturePackages[LitTextureCount];
    ObjectHandle textures[LitTextureCount];
    WorldSubsystemType subsystems[2];
    // author와 대상 World의 종류다. 게임 World는 만든 뒤 Static 컴포넌트를 고치지 못하므로 편집하는
    // 시험은 Editor로 둔다(MakeAuthor 앞).
    WorldKind worldKind = WorldKind::Game;
    // MakeWorld 앞에 정하면 대상 World가 이것으로 할당한다. 장면보다 오래 산다.
    Allocator* worldAllocator = nullptr;
    UniquePtr<World> author;
    UniquePtr<World> world;
    LevelLightingRegistry* registry = nullptr;
};

inline bool RegisterRegistryTypes(AssetEnv& env) noexcept {
    return env.Ready() && RegisterWorldTypes(env.modules).IsOk() &&
           RegisterStaticLightingTypes(env.modules).IsOk();
}

inline LitSpec SpecOf(uint64 id, uint64 keyLow, bool instanceVolume = false) noexcept {
    LitSpec spec;
    spec.id = id;
    spec.instanceKey = LitKey(keyLow);
    spec.lightKey = LitKey(keyLow + 0x100);
    spec.instanceVolume = instanceVolume;
    return spec;
}

// 다시 구운 파일이다. 같은 id의 패키지를 다시 만들려면 Registry가 따로 있어야 하므로 장면을 하나 더
// 쓴다. 저장받는 장면보다 나중에 선언해도 된다(byte는 읽는 동안만 있으면 된다).
struct LitVersion {
    LitVersion() noexcept : scene(env) {
    }

    // specs를 새 텍스처로 쿠킹한다. keepsTextures면 앞 판의 텍스처 id를 그대로 쓴다.
    bool Write(Span<const LitSpec> specs, bool keepsTextures = false) noexcept {
        for (usize index = 0; index < LitTextureCount && !keepsTextures; ++index) {
            scene.textureIds[index] = LitNextTextureIds[index];
        }

        return RegisterRegistryTypes(env) && scene.Write(specs);
    }

    bool Write(const LitSpec& spec, bool keepsTextures = false) noexcept {
        return Write(Span<const LitSpec>(&spec, 1), keepsTextures);
    }

    AssetEnv env;
    RegistryScene scene;
};

} // namespace rocks::lighting_registry_test
