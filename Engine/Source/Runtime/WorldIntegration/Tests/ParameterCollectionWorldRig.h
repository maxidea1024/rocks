#pragma once

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <AssetRuntime/Tests/LoaderTestSupport.h>
#include <AssetRuntime/Tests/ManifestTestSupport.h>
#include <AssetRuntime/Tests/SavedEntriesPreparer.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Material/ParameterCollection.generated.h>
#include <Material/ParameterCollection.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <World/World.h>
#include <WorldIntegration/Materials/ParameterCollectionSubsystem.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

// 파라미터 컬렉션 World 값 시험의 장면이다(Docs/Design/MaterialSystem 9.8절 — 시험 지원, 공개
// 헤더가 아니다). 쿠킹 컬렉션 패키지를 손으로 돌리는 로더 IO 위의 AssetManager로 읽고, World 둘이
// 그것을 쓴다. 순서는 모두 시험이 정한다.
namespace rocks::collection_world_test {

using asset_test::FixedId;

// 시험 컬렉션 id다. Weather가 base이고 Storm이 그 자식이다. Twins는 한 컬렉션 안에 이름이 겹친다.
// WrongType은 컬렉션이 아닌 에셋이고 Missing은 어디에도 없다.
inline constexpr uint64 WeatherId = 701;
inline constexpr uint64 StormId = 702;
inline constexpr uint64 TwinsId = 703;
inline constexpr uint64 WrongTypeId = 704;
inline constexpr uint64 MissingId = 799;

inline constexpr AssetId Weather = FixedId(WeatherId);
inline constexpr AssetId Storm = FixedId(StormId);
inline constexpr AssetId Twins = FixedId(TwinsId);
inline constexpr AssetId WrongType = FixedId(WrongTypeId);
inline constexpr AssetId Missing = FixedId(MissingId);

// Weather와 Storm의 기본값이다. Shared는 둘에 다 있고, Storm은 Fog와 Tint의 기본값을 덮는다.
inline constexpr float WeatherFog = 0.25f;
inline constexpr float WeatherWind = 2.0f;
inline constexpr float WeatherShared = 1.0f;
inline constexpr LinearColor WeatherTint(0.1f, 0.2f, 0.3f, 0.4f);
inline constexpr float StormFog = 0.75f;
inline constexpr float StormRain = 5.0f;
inline constexpr float StormShared = 7.0f;
inline constexpr LinearColor StormTint(0.5f, 0.6f, 0.7f, 0.8f);
inline constexpr LinearColor StormGlow(1.0f, 0.0f, 0.0f, 1.0f);

// 컬렉션 안 index번째 파라미터의 id다.
inline constexpr Guid ScalarId(uint64 collection, usize index) noexcept {
    return Guid{collection, 1 + index};
}

inline constexpr Guid VectorId(uint64 collection, usize index) noexcept {
    return Guid{collection, 0x100 + index};
}

// 쿠킹한 컬렉션 묶음 하나다. 다시 저장한 판도 이것으로 만든다(시작한 rig에 Save로 넘긴다).
class CollectionAssets {
public:
    CollectionAssets() noexcept
        : manifest(env.allocator), files(env.allocator), paths(env.allocator) {
        ready = env.Ready() && RegisterWorldIntegrationTypes(env.modules).IsOk();
    }

    // 컬렉션 하나를 더한다. id 오름차순으로, base를 먼저 더한다.
    bool Add(uint64 id, uint64 base = 0) noexcept {
        if (!MakePackage(id)) {
            return false;
        }

        ObjectRegistry& registry = *env.source;
        Row& row = rows[count];
        row.object = asset_test::Make<ParameterCollection>(
            registry, GeneratedType<ParameterCollection>::Id(), row.package.Handle(), "");
        ++count;
        const Row* const parent = base != 0 ? Find(base) : nullptr;
        if (row.object.IsNull() || (base != 0 && parent == nullptr)) {
            return false;
        }

        return parent == nullptr || Edit(id, [&](ParameterCollection& value) noexcept {
                   return registry
                       .SetReference(registry.OwnerAccess(), row.object, value.base, parent->object)
                       .IsOk();
               });
    }

    // 컬렉션이 아닌 에셋을 더한다.
    bool AddWrongType(uint64 id) noexcept {
        if (!MakePackage(id)) {
            return false;
        }

        Row& row = rows[count++];
        row.object = asset_test::Make<Texture>(*env.source, GeneratedType<Texture>::Id(),
                                               row.package.Handle(), "");
        return !row.object.IsNull();
    }

    bool Scalar(uint64 id, StringView name, float value) noexcept {
        const Name interned = NameOf(name);
        return Edit(id, [&](ParameterCollection& target) noexcept {
            material::ScalarCollectionParameter parameter;
            parameter.id = ScalarId(id, target.scalars.Size());
            parameter.name = interned;
            parameter.defaultValue = value;
            return target.scalars.TryPushBack(parameter).IsOk();
        });
    }

    bool Vector(uint64 id, StringView name, const LinearColor& value) noexcept {
        const Name interned = NameOf(name);
        return Edit(id, [&](ParameterCollection& target) noexcept {
            material::VectorCollectionParameter parameter;
            parameter.id = VectorId(id, target.vectors.Size());
            parameter.name = interned;
            parameter.defaultValue = value;
            return target.vectors.TryPushBack(parameter).IsOk();
        });
    }

    bool OverrideScalar(uint64 id, Guid parameter, float value) noexcept {
        return Edit(id, [&](ParameterCollection& target) noexcept {
            material::ScalarCollectionBaseOverride row;
            row.parameterId = parameter;
            row.value = value;
            return target.scalarBaseOverrides.TryPushBack(row).IsOk();
        });
    }

    bool OverrideVector(uint64 id, Guid parameter, const LinearColor& value) noexcept {
        return Edit(id, [&](ParameterCollection& target) noexcept {
            material::VectorCollectionBaseOverride row;
            row.parameterId = parameter;
            row.value = value;
            return target.vectorBaseOverrides.TryPushBack(row).IsOk();
        });
    }

    // 더한 것을 모두 쿠킹 파일로 쓴다.
    bool Cook() noexcept {
        for (usize index = 0; index < count; ++index) {
            Array<uint8> file =
                asset_test::Write(env.allocator, *env.source, rows[index].package.Handle(),
                                  asset_test::CookedOptions());
            if (!AddFile(rows[index].id, Move(file))) {
                return false;
            }
        }

        asset_test::FillManifestHeader(manifest);
        return ValidateCookedManifest(manifest, env.allocator).IsOk();
    }

    // 위 상수의 Weather·Storm·Twins·WrongType을 만들어 쿠킹한다.
    bool CookStandard() noexcept {
        return ready && AddStandard() && Cook();
    }

    bool AddStandard() noexcept {
        return Add(WeatherId) && Scalar(WeatherId, "Fog", WeatherFog) &&
               Scalar(WeatherId, "Wind", WeatherWind) &&
               Scalar(WeatherId, "Shared", WeatherShared) &&
               Vector(WeatherId, "Tint", WeatherTint) && Add(StormId, WeatherId) &&
               Scalar(StormId, "Rain", StormRain) && Scalar(StormId, "Shared", StormShared) &&
               Vector(StormId, "Glow", StormGlow) &&
               OverrideScalar(StormId, ScalarId(WeatherId, 0), StormFog) &&
               OverrideVector(StormId, VectorId(WeatherId, 0), StormTint) && Add(TwinsId) &&
               Scalar(TwinsId, "Twin", 1.0f) && Scalar(TwinsId, "Twin", 2.0f) &&
               Vector(TwinsId, "Twin", WeatherTint) && AddWrongType(WrongTypeId);
    }

    Name NameOf(StringView text) noexcept {
        auto name = env.names.TryIntern(text);
        CHECK(name);
        return name ? name.Value() : Name();
    }

    // id의 쿠킹 파일 경로다(없으면 빈 값).
    StringView PathOf(uint64 id) const noexcept {
        for (usize index = 0; index < count; ++index) {
            if (rows[index].id == id && index < paths.Size()) {
                return paths[index].View();
            }
        }

        return StringView();
    }

    asset_test::AssetEnv env;
    CookedManifest manifest;
    Array<Array<uint8>> files;
    Array<String> paths;
    StringView root = "cooked";
    bool ready = false;

private:
    struct Row {
        uint64 id = 0;
        RootRef<Package> package;
        ObjectHandle object;
    };

    static constexpr usize Capacity = 8;

    bool MakePackage(uint64 id) noexcept {
        ObjectRegistry& registry = *env.source;
        auto package =
            NewPackage(registry, registry.OwnerAccess(), FixedId(id), PackageKind::Cooked);
        if (!package || count == Capacity) {
            return false;
        }

        rows[count].id = id;
        rows[count].package = Move(package.Value());
        return true;
    }

    const Row* Find(uint64 id) const noexcept {
        for (usize index = 0; index < count; ++index) {
            if (rows[index].id == id) {
                return &rows[index];
            }
        }

        return nullptr;
    }

    template <class Fn>
    bool Edit(uint64 id, Fn&& fn) noexcept {
        const Row* const row = Find(id);
        return row != nullptr &&
               asset_test::WithBorrow<ParameterCollection>(*env.source, row->object, fn);
    }

    bool AddFile(uint64 id, Array<uint8> file) noexcept {
        if (file.IsEmpty()) {
            return false;
        }

        auto added = manifest.entries.TryEmplaceBack(env.allocator);
        if (!added || !asset_test::FillLoaderEntry(env.allocator, *added.Value(), file, id)) {
            return false;
        }

        StringBuilder<128> path(env.allocator);
        String copy(env.allocator);
        return asset_test::LoaderPackagePath(path, root, id, added.Value()->packageHash) &&
               copy.TryAssign(path.View()).IsOk() && paths.TryPushBack(Move(copy)).IsOk() &&
               files.TryPushBack(Move(file)).IsOk();
    }

    Row rows[Capacity];
    usize count = 0;
};

// 컬렉션 Subsystem이 남긴 Warning과 Error를 센다.
class CollectionLogCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category == StringView("WorldIntegration.ParameterCollection")) {
            warnings += event.level == LogLevel::Warning ? 1u : 0u;
            errors += event.level == LogLevel::Error ? 1u : 0u;
        }

        return Result<void>::Success();
    }

    uint32 warnings = 0;
    uint32 errors = 0;
};

// 시험 구간의 로그다(Manual 모드).
struct CollectionLogs {
    CollectionLogs() noexcept : logs(allocator, Config()), installed(logs) {
        started = logs.Start().IsOk() && logs.AddSink(counter).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    // 지난번 뒤로 남긴 Warning과 Error 수가 맞는지다.
    bool Took(uint32 warnings, uint32 errors) noexcept {
        (void)logs.Pump();
        const bool same = counter.warnings == warnings && counter.errors == errors;
        counter.warnings = 0;
        counter.errors = 0;
        return started && same;
    }

    CollectionLogCounter counter;
    SystemAllocator allocator;
    LogSystem logs;
    LogInstallScope installed;
    bool started = false;
};

// 알림 기록이다. 부른 순서대로 쌓인다.
struct ChangeRecord {
    struct Row {
        AssetId collection;
        ParameterCollectionChangeKind kind = ParameterCollectionChangeKind::Values;
        usize scalars = 0;
        usize vectors = 0;
        Name firstScalar;
        Name firstVector;
    };

    static constexpr usize Capacity = 16;

    void Record(const ParameterCollectionChange& change) noexcept {
        if (count < Capacity) {
            Row& row = rows[count];
            row.collection = change.collection;
            row.kind = change.kind;
            row.scalars = change.scalars.Size();
            row.vectors = change.vectors.Size();
            row.firstScalar = change.scalars.IsEmpty() ? Name() : change.scalars[0];
            row.firstVector = change.vectors.IsEmpty() ? Name() : change.vectors[0];
        }

        ++count;
    }

    ParameterCollectionObserver Observer() noexcept {
        return ParameterCollectionObserver::CreateRaw(this, &ChangeRecord::Record);
    }

    // 지난번 뒤로 알림이 하나뿐이고 그 내용이 맞는지다.
    bool TookOne(ParameterCollectionChangeKind kind, usize scalars, usize vectors) noexcept {
        const bool same = count == 1 && rows[0].kind == kind && rows[0].scalars == scalars &&
                          rows[0].vectors == vectors;
        count = 0;
        return same;
    }

    bool TookNone() noexcept {
        const bool none = count == 0;
        count = 0;
        return none;
    }

    Row rows[Capacity];
    usize count = 0;
};

// 쿠킹 묶음 위의 AssetManager와 World 둘이다. assets는 이 rig보다 오래 산다.
class CollectionWorldRig {
public:
    static constexpr usize WorldCount = 2;

    explicit CollectionWorldRig(CollectionAssets& cooked) noexcept
        : assets(cooked), preparer(cooked.env.allocator), io(cooked.env.allocator),
          worker(cooked.env.allocator), type(ParameterCollectionSubsystem::Type()) {
    }

    ~CollectionWorldRig() noexcept {
        CloseWorld(0);
        CloseWorld(1);
        if (manager) {
            CHECK(manager->Shutdown());
        }
    }

    // refreshable이면 준비자가 있는 원천 모드다(Save).
    bool StartAssets(bool refreshable = false) noexcept {
        constexpr uint64 ManagerContextHigh = 0x434f4c4c4d475200ull;
        if (!AddFiles(assets)) {
            return false;
        }

        AssetManagerConfig config;
        config.loader.allocator = &assets.env.allocator;
        config.loader.types = &assets.env.types;
        config.loader.manifest = &assets.manifest;
        config.loader.cookedRoot = assets.root;
        config.loader.runtimeProfile = "Windows";
        config.loader.io = &io;
        config.loader.worker = &worker;
        config.registryContext = ContextId{ManagerContextHigh, 1};
        config.registryOptions.names = &assets.env.names;
        config.preparer = refreshable ? &preparer : nullptr;
        auto made = UniquePtr<AssetManager>::TryMake(assets.env.allocator, config);
        if (!made) {
            return false;
        }

        manager = Move(made.Value());
        return manager->Initialize().IsOk();
    }

    bool StartWorld(usize slot = 0, WorldKind kind = WorldKind::Game, bool bind = true) noexcept {
        constexpr double FrameSeconds = 1.0 / 60.0;
        constexpr double MaxFrameSeconds = 0.25;
        constexpr uint32 MaxSteps = 8;
        constexpr uint64 WorldContextHigh = 0x434f4c4c574f5200ull;
        WorldDesc desc;
        desc.name = "Collections";
        desc.context = ContextId{WorldContextHigh, 1 + slot};
        desc.timeStep = {FrameSeconds, MaxFrameSeconds, MaxSteps};
        desc.kind = kind;
        desc.subsystems = Span<const WorldSubsystemType>(&type, 1);
        auto created = UniquePtr<World>::TryMake(assets.env.allocator, assets.env.allocator,
                                                 assets.env.types, desc);
        if (!created || !created.Value()->Initialize()) {
            return false;
        }

        worlds[slot] = Move(created.Value());
        return Collections(slot) == nullptr || !bind ||
               Collections(slot)->BindManager(*manager).IsOk();
    }

    // 표준 묶음으로 World 하나까지 시작한다.
    bool Start(bool refreshable = false) noexcept {
        return StartAssets(refreshable) && StartWorld();
    }

    ParameterCollectionSubsystem* Collections(usize slot = 0) const noexcept {
        return worlds[slot]->GetSubsystem<ParameterCollectionSubsystem>();
    }

    void CloseWorld(usize slot) noexcept {
        if (worlds[slot]) {
            CHECK(worlds[slot]->Shutdown());
            worlds[slot].Reset();
        }
    }

    // 로더 IO·worker를 내보내며 Pump를 로더 단위가 없어질 때까지 되풀이한다(횟수 상한).
    bool Settle() noexcept {
        constexpr uint32 SettleRounds = 1000;
        for (uint32 round = 0; round < SettleRounds; ++round) {
            io.Complete();
            worker.RunAll();
            if (!manager->Pump()) {
                return false;
            }

            AssetManagerSnapshot snapshot(assets.env.allocator);
            if (!manager->Describe(snapshot)) {
                return false;
            }

            if (snapshot.loader.units.IsEmpty() && io.held.IsEmpty() && worker.pending.IsEmpty() &&
                io.active == 0) {
                return true;
            }
        }

        return false;
    }

    // id를 상주시킨다. ticket을 쥐는 동안 남는다.
    bool MakeResident(uint64 id, LoadTicket& ticket) noexcept {
        AssetRequest request;
        request.id = FixedId(id);
        auto requested = manager->RequestAsset(request);
        if (!requested) {
            return false;
        }

        ticket = Move(requested.Value());
        return Settle() && manager->AcquireResidentLease(FixedId(id)).IsOk();
    }

    // 디스크의 ids가 version의 내용이 되고 AssetManager가 새 판으로 바꾼다. version은 이 rig보다
    // 오래 산다.
    bool Save(const CollectionAssets& version, std::initializer_list<uint64> ids) noexcept {
        if (!AddFiles(version)) {
            return false;
        }

        Array<AssetId> changed(assets.env.allocator);
        for (const uint64 id : ids) {
            if (!changed.TryPushBack(FixedId(id))) {
                return false;
            }
        }

        return manager->RefreshAssets(changed.View()).IsOk() && manager->Pump().IsOk();
    }

    // Save한 뒤 World 0이 새 판을 받을 때까지 돈다(프레임마다 렌더 연결이 하는 일).
    bool Refresh(const CollectionAssets& version, std::initializer_list<uint64> ids) noexcept {
        if (!Save(version, ids)) {
            return false;
        }

        Collections()->RequestChangedCollections();
        return Settle();
    }

    // version의 id 파일 읽기를 error로 끝낸다(None이면 다시 읽힌다).
    bool SetFileError(const CollectionAssets& version, uint64 id, ErrorCode error) noexcept {
        asset_test::TestPackageIo::File* const file = io.FindFile(version.PathOf(id));
        if (file == nullptr) {
            return false;
        }

        file->completeError = error;
        return true;
    }

    CollectionAssets& assets;
    asset_test::SavedEntriesPreparer preparer;
    asset_test::TestPackageIo io;
    asset_test::TestLoaderWorker worker;
    UniquePtr<AssetManager> manager;
    WorldSubsystemType type;
    UniquePtr<World> worlds[WorldCount];

private:
    bool AddFiles(const CollectionAssets& from) noexcept {
        for (usize index = 0; index < from.files.Size(); ++index) {
            if (!io.Add(from.paths[index].View(), from.files[index].View()) ||
                !preparer.Save(from.manifest.entries[index])) {
                return false;
            }
        }

        return true;
    }
};

// 오류 코드 비교다(성공이면 거짓).
template <class T>
bool FailedWith(const Result<T>& result, ErrorCode error) noexcept {
    return !result && result.Error() == error;
}

inline bool IsScalar(const Result<float>& value, float expected) noexcept {
    return value && value.Value() == expected;
}

inline bool IsVector(const Result<LinearColor>& value, const LinearColor& expected) noexcept {
    return value && value.Value() == expected;
}

} // namespace rocks::collection_world_test
