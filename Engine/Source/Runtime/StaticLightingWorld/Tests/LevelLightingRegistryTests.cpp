#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <AssetRuntime/Tests/ManagerTestSupport.h>
#include <Base/Compiler.h>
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
#include <StaticLighting/Lightmap/LightmapInstanceEntry.generated.h>
#include <StaticLighting/Volume/VolumeLightmapData.generated.h>
#include <StaticLighting/Volume/VolumeLightmapEntry.generated.h>
#include <StaticLighting/Volume/VolumeLightmapLayer.generated.h>
#include <StaticLighting/StaticLightingModule.h>
#include <StaticLightingWorld/ComponentLightBakeKey.h>
#include <StaticLightingWorld/LevelLightingRegistry.h>
#include <StaticLightingWorld/LightingValidityProvider.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/EntityRef.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/WorldCreationPermit.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <string.h>
#include "../Private/LevelLightingCopy.h"
#include "../Private/LightingKeysValid.h"

// 레벨 조명 자료 등록부 시험이다(Docs/Design/Ignis 14.6.8절). 쿠킹 LevelLightingData 패키지(atlas
// 텍스처 패키지 넷, 패키지 안 깊이 맵 bulk)를 시험 AssetManager에 두고, 바깥 World(author)에서 지은
// Level을 대상 World로 옮겨 편입한다.
namespace rocks {

namespace {

using asset_test::AssetEnv;
using asset_test::FixedId;

// 조명 자료 에셋 id다(A·B·C), 색인에 없는 id, atlas 텍스처 패키지 id(hq·lq·sky·shadow 순).
constexpr uint64 LitAId = 5701;
constexpr uint64 LitBId = 5702;
constexpr uint64 LitCId = 5703;
constexpr uint64 LitMissingId = 5799;
constexpr uint64 LitTextureIds[] = {5711, 5712, 5713, 5714};
constexpr usize LitTextureCount = 4;

// 깊이 맵(2 × 2 half)과 그 bulk id다.
constexpr uint32 LitDepthSize = 2;
constexpr usize LitDepthBytes = LitDepthSize * LitDepthSize * 2;
constexpr uint32 LitDepthBulkId = 1;

// 시험 굽기 키의 high다.
constexpr uint64 LitKeyHigh = 0x51;

// 볼륨 몫을 가진 인스턴스 Guid와 볼륨 몫이 없는 인스턴스 Guid다.
constexpr Guid LitInstanceGuid{0x1A57, 7};
constexpr Guid LitBareInstanceGuid{0x1A57, 8};

// 볼륨 bounds.min.x로 어느 항목인지 구별한다(자기 몫·인스턴스 몫).
constexpr double LitOwnVolumeMark = -100.0;
constexpr double LitInstanceVolumeMark = -200.0;

// 적재 규칙이 고치는 LQ 값(음수 scale·작은 add — NormalizeLightmapScaleAdd)이다.
constexpr float LitNegativeScale = -1.0f;
constexpr float LitTinyAdd = 0.001f;

// 손상 자료의 atlas 번호다(atlas는 하나뿐 — Validate가 CorruptData로 거른다).
constexpr int32 LitCorruptAtlas = 5;

LightBakeKey LitKey(uint64 low) noexcept {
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
    // 참이면 인스턴스 항목이 없는 atlas를 가리킨다(Validate 실패).
    bool corrupt = false;
};

// 등록부 Warning을 센다("could not be loaded"·"already provided").
class RegistryWarningCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level != LogLevel::Warning ||
            !(event.category == StringView("StaticLightingWorld"))) {
            return Result<void>::Success();
        }

        if (Contains(event.messageTemplate, "could not be loaded")) {
            ++unloadable;
        } else if (Contains(event.messageTemplate, "already provided")) {
            ++duplicates;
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
            // 알림 안에서는 찾기만 된다(더하기·지우기는 Busy).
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
        : env(sceneEnv), rig(sceneEnv), depth(sceneEnv.allocator) {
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
        desc.context = {0x4c4155ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        author = Move(made.Value());
        return true;
    }

    // author에 Level을 짓는다(main이면 WorldSettings 먼저, 다음 Actor 하나와 SceneComponent).
    AuthoredLevel Author(bool main) noexcept {
        AuthoredLevel authored;
        auto level = author->CreateLevel("Lit");
        if (!level) {
            return authored;
        }

        SpawnParams params;
        params.level = level.Value();
        if (main && !author->SpawnActor<WorldSettings>(params)) {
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

    // author 컴포넌트의 단독 편입 뒤 키다(단독 편입은 Entity ID가 그대로다).
    LightBakeKey AuthoredKey(const AuthoredLevel& authored) noexcept {
        auto key = MakeLightBakeKey(*author, env.allocator, authored.component);
        return key ? key.Value() : LightBakeKey{};
    }

    // atlas 텍스처 패키지 넷을 쓴다.
    bool WriteTextures() noexcept {
        ObjectRegistry& registry = *env.source;
        for (usize index = 0; index < LitTextureCount; ++index) {
            auto made = NewPackage(registry, registry.OwnerAccess(), FixedId(LitTextureIds[index]),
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
                      LitTextureIds[index])) {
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

        asset_test::TestBulkSource bulkSource;
        const BulkDataRef depthRef = bulkSource.Add(LitDepthBulkId, depth.View());
        const bool filled = asset_test::WithBorrow<LevelLightingData>(
            registry, handle, [&](LevelLightingData& value) noexcept {
                auto at = registry.AddElement(access, handle, value.atlases);
                if (!at) {
                    return false;
                }

                const usize index = at.Value();
                LightmapAtlas& atlas = value.atlases[index];
                if (!registry
                         .SetElementReference(access, handle, value.atlases, index,
                                              atlas.hqCoefficients, textures[0])
                         .IsOk() ||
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
                entry.atlas = spec.corrupt ? LitCorruptAtlas : 0;
                entry.lightmapCoordinateScaleBias = Vec4(0.5f, 0.5f, 0.25f, 0.0f);
                entry.scaleVectors[2] = Vec4(LitNegativeScale, 1.0f, 1.0f, 1.0f);
                entry.addVectors[2] = Vec4(LitTinyAdd, 0.5f, 0.5f, 0.0f);
                entry.shadowChannelMask = 1;
                if (!entry.irrelevantLights.TryPushBack(LitKey(0x99))) {
                    return false;
                }

                LightBakeLightEntry light;
                light.key = spec.lightKey;
                light.shadowMapChannel = 0;
                light.hasStaticLighting = true;
                light.depthMap.sizeX = LitDepthSize;
                light.depthMap.sizeY = LitDepthSize;
                light.depthMap.depthSamples = depthRef;
                if (!value.lights.TryPushBack(light)) {
                    return false;
                }

                if (spec.ownVolume && !AddVolume(value, Guid{}, LitOwnVolumeMark)) {
                    return false;
                }

                return !spec.instanceVolume ||
                       AddVolume(value, LitInstanceGuid, LitInstanceVolumeMark);
            });
        if (!filled) {
            return false;
        }

        PackageWriteOptions options = asset_test::CookedOptions();
        options.bulkSource = &bulkSource;
        return Keep(asset_test::Write(env.allocator, registry, package.Handle(), options), spec.id);
    }

    bool AddVolume(LevelLightingData& value, const Guid& instance, double mark) noexcept {
        auto volume = value.volumes.TryEmplaceBack(env.allocator);
        if (!volume) {
            return false;
        }

        volume.Value()->levelInstance = instance;
        volume.Value()->data.bounds.min = Vec3d(mark, -10.0, -10.0);
        volume.Value()->data.bounds.max = Vec3d(10.0, 10.0, 10.0);
        return true;
    }

    // 쓴 byte를 장면 노드로 둔다(쿠킹이 끝날 때까지 살아야 한다).
    bool Keep(Array<uint8>&& bytes, uint64 id) noexcept {
        if (bytes.IsEmpty() || packageCount == MaxPackages) {
            return false;
        }

        auto kept = UniquePtr<Array<uint8>>::TryMake(env.allocator, Move(bytes));
        if (!kept) {
            return false;
        }

        rig.scene.Add(id).cookedPackage = kept.Value()->View();
        packages[packageCount++] = Move(kept.Value());
        return true;
    }

    // 텍스처와 specs를 쓰고 AssetManager를 시작한다.
    bool Cook(Span<const LitSpec> specs) noexcept {
        if (!WriteTextures()) {
            return false;
        }

        for (const LitSpec& spec : specs) {
            if (!WriteLighting(spec)) {
                return false;
            }
        }

        return rig.Cook() && rig.Start();
    }

    // 등록부를 가진 대상 World를 만든다. bind면 AssetManager에 묶는다.
    bool MakeWorld(bool bind) noexcept {
        subsystems[0] = LevelLightingRegistry::Type();
        WorldDesc desc;
        desc.name = "LightingTarget";
        desc.context = {0x4c5447ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, 1);
        auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        world = Move(made.Value());
        registry = world->GetSubsystem<LevelLightingRegistry>();
        return registry != nullptr && (!bind || registry->BindManager(*rig.manager).IsOk());
    }

    // authored Level을 대상 World로 옮겨 편입한다(lighting이 0이면 자료 없음).
    ObjectHandle Adopt(const AuthoredLevel& authored, uint64 lighting, Guid instance = {},
                       bool main = false) noexcept {
        auto bytes =
            SaveObjectGraph(env.allocator, author->Objects(), author->Access(), authored.level);
        if (!bytes) {
            return {};
        }

        Result<RootRef<Object>> loaded = Result<RootRef<Object>>::Failure(ErrorCode::NotFound);
        {
            // 바깥 생성 허가는 읽는 동안만 쥔다(편입은 World API다).
            auto permit = world->BeginExternalCreation();
            if (!permit) {
                return {};
            }

            ObjectGraphLoadOptions load;
            load.worldOnlyCreationKey = permit.Value().CreationKey();
            loaded = LoadObjectGraph(env.allocator, world->Objects(), env.types, world->Access(),
                                     bytes.Value().View(), load);
        }

        if (!loaded) {
            return {};
        }

        const ObjectHandle level = loaded.Value().Handle();
        LevelAdoptOptions options;
        options.lightingData = lighting != 0 ? FixedId(lighting) : AssetId{};
        options.levelInstanceGuid = instance;
        options.main = main;
        auto adopted = world->AdoptLevel(Move(loaded.Value()), Move(options));
        return adopted ? level : ObjectHandle{};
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

    static constexpr usize MaxPackages = 12;
    AssetEnv& env;
    // 쓴 패키지 byte다. AssetManager(rig)가 쿠킹 byte를 가리키므로 rig보다 먼저 선언해 늦게 놓는다.
    UniquePtr<Array<uint8>> packages[MaxPackages];
    usize packageCount = 0;
    asset_test::ManagerRig rig;
    Array<uint8> depth;
    RootRef<Package> texturePackages[LitTextureCount];
    ObjectHandle textures[LitTextureCount];
    WorldSubsystemType subsystems[1];
    UniquePtr<World> author;
    UniquePtr<World> world;
    LevelLightingRegistry* registry = nullptr;
};

bool RegisterRegistryTypes(AssetEnv& env) noexcept {
    return env.Ready() && RegisterWorldTypes(env.modules).IsOk() &&
           RegisterStaticLightingTypes(env.modules).IsOk();
}

LitSpec SpecOf(uint64 id, uint64 keyLow, bool instanceVolume = false) noexcept {
    LitSpec spec;
    spec.id = id;
    spec.instanceKey = LitKey(keyLow);
    spec.lightKey = LitKey(keyLow + 0x100);
    spec.instanceVolume = instanceVolume;
    return spec;
}

} // namespace

// 상주한 자료는 편입 때 바로, 상주하지 않은 자료는 다음 Pump에 올라 Registered가 온다. 찾기 결과는
// 테이블 사본(적재 규칙 적용)·atlas 텍스처 id·lease를 주고, 다른 Level을 올린 뒤에도 같은 주소다.
// 내리면 Unregistering이 사본이 아직 있을 때 오고 그 뒤에는 찾지 못한다.
TEST(StaticLightingWorld_RegistryRegistersResidentAndRequested) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryLogs logs;
    REQUIRE(logs.started);
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel first = scene.Author(true);
    const AuthoredLevel second = scene.Author(false);
    REQUIRE(!first.level.IsNull() && !second.level.IsNull());
    const LitSpec specs[] = {SpecOf(LitAId, 1), SpecOf(LitBId, 2)};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(true));
    LevelLightingRegistry& registry = *scene.registry;
    ChangeRecord changes;
    REQUIRE(registry.AddChangeListener(&ChangeRecord::Record, &changes));

    // A는 미리 상주한다 — 편입 알림 안에서 바로 올라간다.
    AssetLease resident;
    REQUIRE(scene.MakeResident(LitAId, resident));
    const ObjectHandle levelA = scene.Adopt(first, LitAId, {}, true);
    REQUIRE(!levelA.IsNull());
    CHECK(registry.IsRegistered(levelA));
    REQUIRE(changes.count == 1u);
    CHECK(changes.Has(0, levelA, LevelLightingChange::Registered));
    CHECK(changes.addBusy && changes.removeBusy && changes.bindBusy);
    // 편입 알림 안에서 올라갔어도 주 Level 볼륨은 기준 볼륨이다.
    CHECK(changes.isBase[0]);
    const LightmapInstanceFound foundA = registry.FindInstance(LitKey(1), 0);
    REQUIRE(foundA.IsFound());
    CHECK(foundA.level == levelA);
    CHECK(foundA.entry->key == LitKey(1));
    // 적재 규칙(UE LightMap.cpp:3214–3221): LQ scale ≥ 0, add ≥ 0.01.
    CHECK(foundA.entry->scaleVectors[2].x == 0.0f);
    CHECK(foundA.entry->addVectors[2].x >= 0.01f);
    REQUIRE(foundA.entry->irrelevantLights.Size() == 1u);
    CHECK(foundA.entry->irrelevantLights[0] == LitKey(0x99));
    REQUIRE(foundA.atlas != nullptr);
    CHECK(foundA.atlas->hqCoefficients == FixedId(LitTextureIds[0]));
    CHECK(foundA.atlas->lqCoefficients == FixedId(LitTextureIds[1]));
    CHECK(foundA.atlas->skyOcclusion == FixedId(LitTextureIds[2]));
    CHECK(foundA.atlas->staticShadow == FixedId(LitTextureIds[3]));
    REQUIRE(foundA.lease != nullptr);
    CHECK(foundA.lease->IsValid() && foundA.lease->Asset() == FixedId(LitAId));
    CHECK(!registry.FindInstance(LitKey(1), 1).IsFound());
    const LightBakeLightFound lightA = registry.FindLight(LitKey(0x101));
    REQUIRE(lightA.IsFound());
    CHECK(lightA.entry->depthMap.sizeX == LitDepthSize);
    const VolumeLightmapFound volumeA = registry.FindVolume(levelA);
    REQUIRE(volumeA.IsFound());
    CHECK(volumeA.level == levelA && volumeA.dataLevel == levelA && volumeA.isBase);
    CHECK(volumeA.entry->data.bounds.min.x == LitOwnVolumeMark);

    // B는 상주하지 않는다 — 요청하고 다음 Pump에 올라간다.
    const ObjectHandle levelB = scene.Adopt(second, LitBId);
    REQUIRE(!levelB.IsNull());
    CHECK(registry.IsPending(levelB));
    CHECK(!registry.FindInstance(LitKey(2), 0).IsFound());
    CHECK(changes.count == 1u);
    REQUIRE(scene.rig.Settle());
    CHECK(registry.IsRegistered(levelB));
    REQUIRE(changes.count == 2u);
    CHECK(changes.Has(1, levelB, LevelLightingChange::Registered));
    const LightmapInstanceFound foundB = registry.FindInstance(LitKey(2), 0);
    CHECK(foundB.IsFound() && foundB.level == levelB);
    const VolumeLightmapFound volumeB = registry.FindVolume(levelB);
    CHECK(volumeB.IsFound() && !volumeB.isBase);
    // A의 결과는 B를 올린 뒤에도 같은 사본이다.
    const LightmapInstanceFound again = registry.FindInstance(LitKey(1), 0);
    CHECK(again.entry == foundA.entry && again.atlas == foundA.atlas &&
          again.lease == foundA.lease);
    usize volumes = 0;
    registry.ForEachVolume([&volumes](const VolumeLightmapFound& found) noexcept {
        volumes += found.IsFound() ? 1 : 0;
    });
    CHECK(volumes == 2u);
    LevelLightingRegistryStats stats = registry.Stats();
    CHECK(stats.registered == 2u && stats.pending == 0u && stats.failed == 0u);

    // 내리기: Unregistering은 사본이 아직 있을 때 온다.
    changes.watched = levelA;
    changes.watchedKey = LitKey(1);
    REQUIRE(scene.world->DestroyLevel(levelA));
    REQUIRE(changes.count == 3u);
    CHECK(changes.Has(2, levelA, LevelLightingChange::Unregistering));
    CHECK(changes.watchedFound);
    // 내리는 알림 안에서도 아직 주 Level이다.
    CHECK(changes.isBase[2]);
    CHECK(!registry.FindInstance(LitKey(1), 0).IsFound());
    CHECK(!registry.IsRegistered(levelA));
    CHECK(registry.FindInstance(LitKey(2), 0).IsFound());
    CHECK(registry.Stats().registered == 1u);
    CHECK(logs.Unloadable() == 0u);
    REQUIRE(registry.RemoveChangeListener(&ChangeRecord::Record, &changes));
}

// 색인에 없는 자료·형이 다른 자료(상주 경로와 요청 경로)·손상 자료(Validate 실패)는 Warning 하나
// 뒤 올리지 않는다. 자료 id가 없는 Level은 맡지 않는다.
TEST(StaticLightingWorld_RegistryRejectsUnloadableData) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryLogs logs;
    REQUIRE(logs.started);
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    AuthoredLevel levels[5];
    for (AuthoredLevel& level : levels) {
        level = scene.Author(false);
        REQUIRE(!level.level.IsNull());
    }

    LitSpec corrupt = SpecOf(LitCId, 3);
    corrupt.corrupt = true;
    const LitSpec specs[] = {SpecOf(LitAId, 1), corrupt};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(true));
    LevelLightingRegistry& registry = *scene.registry;

    const ObjectHandle missing = scene.Adopt(levels[0], LitMissingId);
    REQUIRE(!missing.IsNull());
    CHECK(!registry.IsRegistered(missing) && !registry.IsPending(missing));
    CHECK(logs.Unloadable() == 1u);

    // 상주한 텍스처를 조명 자료로 가리킨다 — AcquireResidentLease는 형을 보지 않으므로 등록부가
    // 본다.
    AssetLease texture;
    REQUIRE(scene.MakeResident(LitTextureIds[0], texture));
    const ObjectHandle residentWrong = scene.Adopt(levels[1], LitTextureIds[0]);
    REQUIRE(!residentWrong.IsNull());
    CHECK(!registry.IsRegistered(residentWrong));
    CHECK(logs.Unloadable() == 2u);

    // 상주하지 않은 텍스처 — 요청의 형 검사(TypeMismatch)가 준비 callback으로 온다.
    const ObjectHandle requestedWrong = scene.Adopt(levels[2], LitTextureIds[1]);
    REQUIRE(!requestedWrong.IsNull());
    CHECK(registry.IsPending(requestedWrong));
    REQUIRE(scene.rig.Settle());
    CHECK(!registry.IsRegistered(requestedWrong) && !registry.IsPending(requestedWrong));
    CHECK(logs.Unloadable() == 3u);

    // 손상 자료 — 형은 맞지만 Validate가 거른다(사본을 남기지 않는다).
    const ObjectHandle corrupted = scene.Adopt(levels[3], LitCId);
    REQUIRE(!corrupted.IsNull());
    REQUIRE(scene.rig.Settle());
    CHECK(!registry.IsRegistered(corrupted) && !registry.IsPending(corrupted));
    CHECK(!registry.FindInstance(LitKey(3), 0).IsFound());
    CHECK(logs.Unloadable() == 4u);

    const ObjectHandle unlit = scene.Adopt(levels[4], 0);
    REQUIRE(!unlit.IsNull());
    CHECK(!registry.IsRegistered(unlit) && !registry.IsPending(unlit));
    const LevelLightingRegistryStats stats = registry.Stats();
    CHECK(stats.registered == 0u && stats.pending == 0u && stats.failed == 4u);
    CHECK(logs.Unloadable() == 4u);
}

// Level 인스턴스: 주 자료가 올라 있으면 편입 때 Registered, 볼륨은 인스턴스 Guid 몫(주 Level 자료,
// isBase 거짓)이고 볼륨 몫이 없는 인스턴스도 알림을 받는다. 인스턴스가 남은 채 주 Level을 내리면
// 주와 인스턴스 모두 Unregistering이다. 인스턴스를 먼저 편입하고 주 자료가 늦게 오면 그때 둘 다
// Registered다. 자료가 둘일 때 하나를 내리면 인스턴스는 Unregistering 뒤 남은 자료로 Registered다.
TEST(StaticLightingWorld_RegistryNotifiesLevelInstances) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel mainSource = scene.Author(true);
    const AuthoredLevel body = scene.Author(false);
    const AuthoredLevel lateMain = scene.Author(true);
    REQUIRE(!mainSource.level.IsNull() && !body.level.IsNull() && !lateMain.level.IsNull());
    const LitSpec specs[] = {SpecOf(LitAId, 1, true), SpecOf(LitBId, 2, true)};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(true));
    LevelLightingRegistry& registry = *scene.registry;
    ChangeRecord changes;
    REQUIRE(registry.AddChangeListener(&ChangeRecord::Record, &changes));

    AssetLease resident;
    REQUIRE(scene.MakeResident(LitAId, resident));
    const ObjectHandle mainLevel = scene.Adopt(mainSource, LitAId, {}, true);
    REQUIRE(!mainLevel.IsNull());
    REQUIRE(changes.count == 1u);
    const ObjectHandle instance = scene.Adopt(body, 0, LitInstanceGuid);
    const ObjectHandle bare = scene.Adopt(body, 0, LitBareInstanceGuid);
    REQUIRE(!instance.IsNull() && !bare.IsNull());
    REQUIRE(changes.count == 3u);
    CHECK(changes.Has(1, instance, LevelLightingChange::Registered));
    CHECK(changes.Has(2, bare, LevelLightingChange::Registered));
    const VolumeLightmapFound volume = registry.FindVolume(instance);
    REQUIRE(volume.IsFound());
    CHECK(volume.level == instance && volume.dataLevel == mainLevel && !volume.isBase);
    CHECK(volume.entry->data.bounds.min.x == LitInstanceVolumeMark);
    CHECK(!registry.FindVolume(bare).IsFound());
    CHECK(!registry.IsRegistered(instance) && !registry.IsPending(instance));

    // 인스턴스가 남은 채 주 Level을 내린다.
    REQUIRE(scene.world->DestroyLevel(mainLevel));
    REQUIRE(changes.count == 6u);
    CHECK(changes.Has(3, mainLevel, LevelLightingChange::Unregistering));
    CHECK(changes.Has(4, instance, LevelLightingChange::Unregistering));
    CHECK(changes.Has(5, bare, LevelLightingChange::Unregistering));
    CHECK(!registry.FindVolume(instance).IsFound());

    // 인스턴스는 이미 있고 주 자료가 늦게 온다.
    const ObjectHandle late = scene.Adopt(lateMain, LitBId, {}, false);
    REQUIRE(!late.IsNull());
    CHECK(changes.count == 6u);
    REQUIRE(scene.rig.Settle());
    REQUIRE(changes.count == 9u);
    CHECK(changes.Has(6, late, LevelLightingChange::Registered));
    CHECK(changes.Has(7, instance, LevelLightingChange::Registered));
    CHECK(changes.Has(8, bare, LevelLightingChange::Registered));
    const VolumeLightmapFound lateVolume = registry.FindVolume(instance);
    CHECK(lateVolume.IsFound() && lateVolume.dataLevel == late);

    // 인스턴스 Level만 내린다.
    REQUIRE(scene.world->DestroyLevel(bare));
    REQUIRE(changes.count == 10u);
    CHECK(changes.Has(9, bare, LevelLightingChange::Unregistering));
    CHECK(registry.IsRegistered(late));

    // 자료 A를 다시 올린다(상주 — 바로). 인스턴스 볼륨은 먼저 올린 B 것이다.
    const ObjectHandle again = scene.Adopt(mainSource, LitAId, {}, false);
    REQUIRE(!again.IsNull());
    REQUIRE(changes.count == 12u);
    CHECK(changes.Has(10, again, LevelLightingChange::Registered));
    CHECK(changes.Has(11, instance, LevelLightingChange::Registered));
    CHECK(registry.FindVolume(instance).dataLevel == late);

    // B를 내리면 인스턴스는 Unregistering 뒤 A로 다시 Registered다.
    REQUIRE(scene.world->DestroyLevel(late));
    REQUIRE(changes.count == 15u);
    CHECK(changes.Has(12, late, LevelLightingChange::Unregistering));
    CHECK(changes.Has(13, instance, LevelLightingChange::Unregistering));
    CHECK(changes.Has(14, instance, LevelLightingChange::Registered));
    const VolumeLightmapFound remaining = registry.FindVolume(instance);
    CHECK(remaining.IsFound() && remaining.dataLevel == again);
    REQUIRE(registry.RemoveChangeListener(&ChangeRecord::Record, &changes));
}

// 겹치는 키: Warning은 Level마다 한 번이고 먼저 올린 자료가 이긴다. 먼저 올린 쪽이 빠지면 뒤 자료가
// 드러난다.
TEST(StaticLightingWorld_RegistryDuplicateKeysFirstWins) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryLogs logs;
    REQUIRE(logs.started);
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel first = scene.Author(false);
    const AuthoredLevel second = scene.Author(false);
    LitSpec specs[] = {SpecOf(LitAId, 1), SpecOf(LitBId, 1)};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(true));
    LevelLightingRegistry& registry = *scene.registry;
    const ObjectHandle levelA = scene.Adopt(first, LitAId);
    REQUIRE(scene.rig.Settle());
    const ObjectHandle levelB = scene.Adopt(second, LitBId);
    REQUIRE(scene.rig.Settle());
    REQUIRE(registry.IsRegistered(levelA) && registry.IsRegistered(levelB));
    CHECK(logs.Duplicates() == 1u);
    CHECK(registry.Stats().duplicateWarnings == 1u);
    CHECK(registry.FindInstance(LitKey(1), 0).level == levelA);
    CHECK(registry.FindLight(LitKey(0x101)).level == levelA);
    REQUIRE(scene.world->DestroyLevel(levelA));
    CHECK(registry.FindInstance(LitKey(1), 0).level == levelB);
    CHECK(logs.Duplicates() == 1u);
}

// 묶이지 않은 등록부는 편입한 Level을 기다림에 두고 BindManager가 요청한다(기다리던 Level을 내리면
// 기다림에서 빠진다). 같은 manager는 성공, 다른 manager는 AlreadyExists다.
TEST(StaticLightingWorld_RegistryBindsLate) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel authored = scene.Author(false);
    const AuthoredLevel dropped = scene.Author(false);
    const LitSpec specs[] = {SpecOf(LitAId, 1)};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(false));
    LevelLightingRegistry& registry = *scene.registry;
    CHECK(registry.Manager() == nullptr);
    const ObjectHandle level = scene.Adopt(authored, LitAId);
    REQUIRE(!level.IsNull());
    const ObjectHandle droppedLevel = scene.Adopt(dropped, LitAId);
    REQUIRE(!droppedLevel.IsNull());
    CHECK(registry.IsPending(level) && registry.IsPending(droppedLevel));
    CHECK(registry.Stats().pending == 2u);
    REQUIRE(scene.world->DestroyLevel(droppedLevel));
    CHECK(!registry.IsPending(droppedLevel));
    CHECK(registry.Stats().pending == 1u);
    REQUIRE(registry.BindManager(*scene.rig.manager));
    REQUIRE(scene.rig.Settle());
    CHECK(registry.IsRegistered(level));
    CHECK(registry.BindManager(*scene.rig.manager));

    asset_test::ManagerRig other(env);
    other.scene.Add(LitCId);
    REQUIRE(other.Cook() && other.Start());
    CHECK(registry.BindManager(*other.manager).Error() == ErrorCode::AlreadyExists);
}

// 내린 뒤 온 Cancelled와 World 종료 뒤 온 callback은 버린다(Warning 없음).
TEST(StaticLightingWorld_RegistryDropsStaleCallbacks) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryLogs logs;
    REQUIRE(logs.started);
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel first = scene.Author(false);
    const AuthoredLevel second = scene.Author(false);
    const LitSpec specs[] = {SpecOf(LitAId, 1), SpecOf(LitBId, 2)};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(true));
    LevelLightingRegistry& registry = *scene.registry;
    const ObjectHandle level = scene.Adopt(first, LitAId);
    REQUIRE(registry.IsPending(level));
    REQUIRE(scene.world->DestroyLevel(level));
    CHECK(registry.Stats().pending == 0u);
    REQUIRE(scene.rig.Settle());
    CHECK(logs.Unloadable() == 0u);
    CHECK(registry.Stats().staleNotices == 1u);
    CHECK(registry.Stats().failed == 0u);

    // World를 닫은 뒤 온 callback은 등록부(이미 파괴)에 닿지 않고 받은 것을 놓기만 한다 — 닿으면
    // 해제된 등록부를 쓴다. 놓친 lease가 없다.
    const ObjectHandle pending = scene.Adopt(second, LitBId);
    REQUIRE(registry.IsPending(pending));
    REQUIRE(scene.world->Shutdown());
    scene.world.Reset();
    REQUIRE(scene.rig.Settle());
    CHECK(logs.Unloadable() == 0u);
    AssetManagerSnapshot snapshot(env.allocator);
    REQUIRE(scene.rig.manager->Describe(snapshot));
    CHECK(snapshot.liveLeases == 0u);
}

// Initialize는 이미 편입된 Level을 훑어 맡고, 파괴 대기 Level(Removing이 지났다)은 건너뛴다.
TEST(StaticLightingWorld_RegistryInitializeScansAdoptedLevels) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel kept = scene.Author(false);
    const AuthoredLevel removed = scene.Author(false);
    const LitSpec specs[] = {SpecOf(LitAId, 1), SpecOf(LitBId, 2)};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(true));
    const ObjectHandle keptLevel = scene.Adopt(kept, LitAId);
    const ObjectHandle removedLevel = scene.Adopt(removed, LitBId);
    REQUIRE(!keptLevel.IsNull() && !removedLevel.IsNull());
    REQUIRE(scene.rig.Settle());
    REQUIRE(scene.world->DestroyLevel(removedLevel));
    auto pending = scene.world->IsLevelPendingDestroy(removedLevel);
    REQUIRE(pending && pending.Value());

    // 늦게 만든 등록부다(엔진 AssetManager가 없어 묶이기를 기다린다).
    LevelLightingRegistry late(env.allocator);
    REQUIRE(late.Initialize(*scene.world));
    CHECK(late.IsPending(keptLevel));
    CHECK(!late.IsPending(removedLevel) && !late.IsRegistered(removedLevel));
    CHECK(late.Stats().pending == 1u);
    // 첫 등록부가 쥔 lease로 A가 상주한다 — 묶으면 바로 올라간다.
    REQUIRE(late.BindManager(*scene.rig.manager));
    CHECK(late.IsRegistered(keptLevel));
    CHECK(late.FindInstance(LitKey(1), 0).level == keptLevel);
    CHECK(!late.FindInstance(LitKey(2), 0).IsFound());
    const LevelLightingRegistryStats stats = late.Stats();
    CHECK(stats.registered == 1u && stats.pending == 0u && stats.failed == 0u);
    late.Deinitialize(*scene.world);
    CHECK(late.Stats().registered == 0u);
}

// 사본은 반사 칸마다 원본과 같다(SameValue — 자료 타입에 칸을 더해도 비교가 따라간다). 편집 데이터
// 칸도 본다. 칸 하나만 달라도 다르다(비교가 칸을 실제로 본다).
TEST(StaticLightingWorld_RegistryCopiesEveryField) {
    SystemAllocator allocator;
    LightmapInstanceEntry source(allocator);
    source.key = LitKey(7);
    source.lod = 2;
    source.atlas = 1;
    source.lightmapCoordinateScaleBias = Vec4(0.5f, 0.25f, 0.125f, 0.0625f);
    source.shadowmapCoordinateScaleBias = Vec4(0.75f, 0.5f, 0.25f, 0.125f);
    for (usize index = 0; index < LightmapCoefficientCount; ++index) {
        const float value = static_cast<float>(index + 1);
        source.scaleVectors[index] = Vec4(value, value * 2.0f, value * 3.0f, value * 4.0f);
        source.addVectors[index] = Vec4(-value, value * 0.5f, 0.0f, 1.0f);
    }

    source.shadowChannelMask = 0x5;
    source.invUniformPenumbraSize = Vec4(1.0f, 2.0f, 3.0f, 4.0f);
    REQUIRE(source.irrelevantLights.TryPushBack(LitKey(0x31)));
#if ROCKS_WITH_EDITOR_DATA
    REQUIRE(source.relevantStaticLights.TryPushBack(LitKey(0x32)));
    source.inputFingerprint = 0xF1F2;
#endif
    LightmapInstanceEntry copy(allocator);
    REQUIRE(CopyLightmapInstanceEntry(copy, source));
    CHECK(detail::SameValue(copy, source));
    copy.shadowChannelMask = 0x6;
    CHECK(!detail::SameValue(copy, source));

    VolumeLightmapEntry volume(allocator);
    volume.levelInstance = LitInstanceGuid;
    VolumeLightmapData& data = volume.data;
    data.bounds.min = Vec3d(-1.0, -2.0, -3.0);
    data.bounds.max = Vec3d(4.0, 5.0, 6.0);
    data.indirectionDimensions = IntVec3(4, 4, 2);
    data.brickSize = 4;
    data.brickDataDimensions = IntVec3(10, 5, 5);
    data.indirection.pixelFormat = 1;
    data.ambientVector.pixelFormat = 2;
    for (usize index = 0; index < VolumeLightmapShLayerCount; ++index) {
        data.shCoefficients[index].pixelFormat = static_cast<uint8>(3 + index);
    }

    data.skyBentNormal.pixelFormat = 20;
    data.directionalLightShadowing.pixelFormat = 21;
    REQUIRE(data.subLevelBrickPositions.TryPushBack(IntVec3(1, 2, 3)));
    REQUIRE(data.indirectionOriginalValues.TryPushBack(0xABCDu));
#if ROCKS_WITH_EDITOR_DATA
    REQUIRE(data.includedStaticLights.TryPushBack(LitKey(0x33)));
#endif
    VolumeLightmapEntry volumeCopy(allocator);
    REQUIRE(CopyVolumeLightmapEntry(volumeCopy, volume));
    CHECK(detail::SameValue(volumeCopy, volume));
    volumeCopy.data.brickSize = 8;
    CHECK(!detail::SameValue(volumeCopy, volume));
}

// 바뀜 listener 규칙: null InvalidArgument, 같은 쌍 AlreadyExists, 없는 쌍 NotFound(알림 안 Busy는
// 앞 시험).
TEST(StaticLightingWorld_RegistryChangeListenerRules) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const LitSpec specs[] = {SpecOf(LitAId, 1)};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(true));
    LevelLightingRegistry& registry = *scene.registry;
    ChangeRecord changes;
    CHECK(registry.AddChangeListener(nullptr, &changes).Error() == ErrorCode::InvalidArgument);
    REQUIRE(registry.AddChangeListener(&ChangeRecord::Record, &changes));
    CHECK(registry.AddChangeListener(&ChangeRecord::Record, &changes).Error() ==
          ErrorCode::AlreadyExists);
    REQUIRE(registry.RemoveChangeListener(&ChangeRecord::Record, &changes));
    CHECK(registry.RemoveChangeListener(&ChangeRecord::Record, &changes).Error() ==
          ErrorCode::NotFound);
}

// 결과 lease로 패키지 안 bulk(깊이 맵)를 읽는다(AssetManager::With 안 Package::BulkBytes). sidecar
// 전용 OpenStreamedBulk는 패키지 안 bulk에 Unsupported다.
TEST(StaticLightingWorld_RegistryLeaseReadsPackageBulk) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel authored = scene.Author(false);
    const LitSpec specs[] = {SpecOf(LitAId, 1)};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(true));
    const ObjectHandle level = scene.Adopt(authored, LitAId);
    REQUIRE(scene.rig.Settle());
    REQUIRE(scene.registry->IsRegistered(level));
    const LightBakeLightFound light = scene.registry->FindLight(LitKey(0x101));
    REQUIRE(light.IsFound() && light.lease != nullptr);
    AssetManager& manager = *scene.rig.manager;
    bool same = false;
    REQUIRE(manager.With(*light.lease, [&](ObjectHandle) noexcept {
        const Package* package =
            asset_test::Pointer<Package>(manager.Registry(), light.lease->Package());
        if (package == nullptr) {
            return;
        }

        auto bytes = package->BulkBytes(light.entry->depthMap.depthSamples);
        same = bytes && bytes.Value().Size() == LitDepthBytes &&
               memcmp(bytes.Value().Data(), scene.depth.Data(), LitDepthBytes) == 0;
    }));
    CHECK(same);
    CHECK(manager.OpenStreamedBulk(*light.lease, light.entry->depthMap.depthSamples).Error() ==
          ErrorCode::Unsupported);
    // 등록부 밖에서 더 쥐려면 lease를 복제한다.
    auto copy = manager.DuplicateLease(*light.lease);
    CHECK(copy && copy.Value().IsValid());
}

// 컴포넌트 굽기 키는 MakeEntityRef 값의 키이고, 단독 편입은 author와 같고 Level 인스턴스 편입은
// 다르다. Actor 아래 객체가 아니면(Level) InvalidArgument다.
TEST(StaticLightingWorld_ComponentLightBakeKeyFollowsEntityRef) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel authored = scene.Author(false);
    const LightBakeKey authoredKey = scene.AuthoredKey(authored);
    REQUIRE(!authoredKey.IsNull());
    const LitSpec specs[] = {SpecOf(LitAId, 1)};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(true));
    World& world = *scene.world;
    const ObjectHandle standalone = scene.Adopt(authored, 0);
    const ObjectHandle instanced = scene.Adopt(authored, 0, LitInstanceGuid);
    REQUIRE(!standalone.IsNull() && !instanced.IsNull());
    const ObjectHandle component = scene.ComponentOf(standalone);
    const ObjectHandle instanceComponent = scene.ComponentOf(instanced);
    REQUIRE(!component.IsNull() && !instanceComponent.IsNull());
    auto key = MakeLightBakeKey(world, env.allocator, component);
    REQUIRE(key);
    auto ref = world.MakeEntityRef(env.allocator, component);
    REQUIRE(ref);
    CHECK(key.Value() == MakeLightBakeKey(ref.Value().entity, ref.Value().subPath.View()));
    CHECK(key.Value() == authoredKey);
    auto instanceKey = MakeLightBakeKey(world, env.allocator, instanceComponent);
    REQUIRE(instanceKey);
    CHECK(!(instanceKey.Value() == key.Value()));
    CHECK(MakeLightBakeKey(world, env.allocator, standalone).Error() == ErrorCode::InvalidArgument);
}

namespace {

// 판정 결과를 정하고 부름을 세는 시험 hook이다.
class TestValidity final : public LightingValidityProvider {
public:
    bool IsInstanceValid(World&, ObjectHandle component,
                         const LightmapInstanceEntry&) noexcept override {
        ++instanceCalls;
        lastComponent = component;
        return instanceValid;
    }

    bool IsLightValid(World&, ObjectHandle lightComponent, const LightBakeKey& key,
                      const LightBakeLightEntry&) noexcept override {
        ++lightCalls;
        lastLight = lightComponent;
        return !(key == invalidLight);
    }

    bool IsVolumeValid(World&, ObjectHandle, const VolumeLightmapEntry&) noexcept override {
        ++volumeCalls;
        return volumeValid;
    }

    bool instanceValid = true;
    bool volumeValid = true;
    LightBakeKey invalidLight;
    uint32 instanceCalls = 0;
    uint32 lightCalls = 0;
    uint32 volumeCalls = 0;
    ObjectHandle lastComponent;
    ObjectHandle lastLight;
};

// hook을 바꾸고 끝날 때 되돌린다.
struct ValidityScope {
    explicit ValidityScope(LightingValidityProvider* provider) noexcept
        : previous(SetLightingValidityProvider(provider)) {
    }

    ~ValidityScope() {
        (void)SetLightingValidityProvider(previous);
    }

    LightingValidityProvider* previous;
};

} // namespace

// 유효성 hook(에디터 데이터 빌드): FindValidInstance·FindValidLight·FindValidVolume은 컴포넌트·
// Level을 hook에 넘기고 무효면 빈 결과다. hook이 없으면 찾기와 같다. 관련 광원 판정
// (LightingKeysValid)은 광원 테이블에 없거나 hook이 무효라 하면 거짓이다 — 쿠킹 패키지에는 관련
// 광원 칸이 없어 직접 부른다.
TEST(StaticLightingWorld_RegistryValidityHook) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    const AuthoredLevel authored = scene.Author(true);
    const LightBakeKey key = scene.AuthoredKey(authored);
    REQUIRE(!key.IsNull());
    LitSpec spec = SpecOf(LitAId, 1);
    spec.instanceKey = key;
    spec.lightKey = key;
    const LitSpec specs[] = {spec};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(true));
    LevelLightingRegistry& registry = *scene.registry;
    const ObjectHandle level = scene.Adopt(authored, LitAId, {}, true);
    REQUIRE(scene.rig.Settle());
    REQUIRE(registry.IsRegistered(level));
    const ObjectHandle component = scene.ComponentOf(level);
    REQUIRE(!component.IsNull());

    {
        ValidityScope none(nullptr);
        CHECK(registry.FindValidInstance(component, 0).IsFound());
        CHECK(registry.FindValidLight(component).IsFound());
        CHECK(registry.FindValidVolume(level).IsFound());
    }

    TestValidity validity;
    ValidityScope installed(&validity);
#if ROCKS_WITH_EDITOR_DATA
    CHECK(registry.FindValidInstance(component, 0).IsFound());
    CHECK(validity.instanceCalls == 1u && validity.lastComponent == component);
    validity.instanceValid = false;
    CHECK(!registry.FindValidInstance(component, 0).IsFound());
    CHECK(registry.FindInstance(key, 0).IsFound());
    CHECK(registry.FindValidLight(component).IsFound());
    CHECK(validity.lastLight == component);
    validity.invalidLight = key;
    CHECK(!registry.FindValidLight(component).IsFound());
    CHECK(registry.FindValidVolume(level).IsFound());
    validity.volumeValid = false;
    CHECK(!registry.FindValidVolume(level).IsFound());
    CHECK(validity.volumeCalls == 2u);
#else
    // 쿠킹 게임 빌드는 hook을 묻지 않는다.
    validity.instanceValid = false;
    CHECK(registry.FindValidInstance(component, 0).IsFound());
    CHECK(validity.instanceCalls == 0u);
#endif
    CHECK(!registry.FindValidInstance(level, 0).IsFound());

    // 관련 광원 판정.
    LightBakeLightEntry entry;
    const LightBakeKey keys[] = {LitKey(1), LitKey(2)};
    auto both = [&entry](const LightBakeKey&) noexcept -> const LightBakeLightEntry* {
        return &entry;
    };
    auto onlyFirst = [&entry](const LightBakeKey& light) noexcept -> const LightBakeLightEntry* {
        return light == LitKey(1) ? &entry : nullptr;
    };
    World& world = *scene.world;
    validity.invalidLight = LightBakeKey{};
    CHECK(LightingKeysValid(validity, world, Span<const LightBakeKey>(), both));
    CHECK(LightingKeysValid(validity, world, Span<const LightBakeKey>(keys), both));
    CHECK(!LightingKeysValid(validity, world, Span<const LightBakeKey>(keys), onlyFirst));
    validity.invalidLight = LitKey(2);
    CHECK(!LightingKeysValid(validity, world, Span<const LightBakeKey>(keys), both));
    CHECK(validity.lastLight.IsNull());
}

} // namespace rocks
