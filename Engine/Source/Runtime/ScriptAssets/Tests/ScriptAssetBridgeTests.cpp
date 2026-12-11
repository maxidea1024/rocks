#include "../../AssetRuntime/Tests/LoaderTestSupport.h"

#include <AssetRuntime/AssetManager.h>
#include <AssetTestFixtures/EditableAssets.generated.h>
#include <AssetTestFixtures/EditableAssets.h>
#include <AssetTestFixtures/ScriptSoftAssets.generated.h>
#include <AssetTestFixtures/ScriptSoftAssets.h>
#include <Core/Error.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringBuilder.h>
#include <Object/PropertyPath.h>
#include <ScriptAssets/ScriptAssetBridge.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>
#include <stdio.h>

// ScriptAssets bridge 시험이다(Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md 29.5절 — EI4a1): 쿠킹한
// 패키지 장면(AssetManager)에서 Sparks `want.Load()`의 성공(같은 에셋 두 번 로드의 같은 값), 없는
// 에셋 `Error.NotFound`, 타입이 다른 에셋 `Error.LoadFailed`와 Warning, 결과를 꺼내기 전 요청
// 해제의 관심 반환, 표시 회수(정지 frame이 쥔 값은 유지 — 놓으면 다음 회수와 프레임 끝 회수가
// lease를 놓음), runtime 닫힘의 전부 해제, bind 거부(AssetManager 없음·에셋이 아닌 타입 인자),
// 에셋 타입 Sparks 필드 등록 거부(a1-D8)를 본다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_asset_bridge_tests_file {

namespace {

constexpr usize SchemaBytes = 2048;
constexpr usize PathCapacity = 128;
constexpr double Frame = 1.0 / 60.0;
constexpr uint64 RegistryContextHigh = 0x5343524153ull;
// Pump·Tick 한 쌍을 되풀이하는 상한이다(로드 완료는 몇 번의 Pump 안에 정해진다 — 시간 기다림이
// 아니다).
constexpr uint32 MaxSettleRounds = 16;

// 장면 패키지 id다(asset_test::FixedId 하위 값 — 매니페스트는 오름차순).
constexpr uint64 PackPackage = 1;
constexpr uint64 EditablePackage = 2;
constexpr uint64 MissingPackage = 99;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object" },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "ScriptableComponent", "id": @{ScriptableComponent}, "kind": "object", "base": "Component", "scriptExtensible": true },
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] },
{ "name": "ScriptPack", "id": @{ScriptPack}, "kind": "asset" },
{ "name": "Fake", "id": @{ScriptSoftTarget}, "kind": "asset" }
] })";

// Loader는 Start에서 Want를 로드한다(로드 대기는 Start가 기다릴 수 있는 준비 대기다 — `on Tick()`은
// 기다릴 수 없다). 시험은 component를 붙인 뒤 첫 Tick 전에 필드를 쓴다. Mode 0은 로드해 세기, 2는
// 같은 에셋을 한 번 더 로드하기(에셋 값은 Sparks `==`로 비교할 수 없다 — 같은 값은 에셋 표 칸 수로
// 본다), 3은 요청만 내고 그 결과를 기다리지 않기(곧 끝나는 Other 로드 하나를 기다린 뒤 Start가
// 끝나 아직 진행 중인 요청 handle이 놓인다). Hold가 참인 동안은
// 처음 결과를 지역에 쥔 채 로드를 되풀이해 정지해 있는다(`while`은 프레임 대기 문맥 전용이라 상한
// 있는 `for` — 64번이면 시험보다 길다).
constexpr StringView Program = R"(class Loader : ScriptableComponent {
    var Want: Soft<ScriptPack>? = null;
    var Other: Soft<ScriptPack>? = null;
    var Mode: int = 0;
    var Hold = false;
    var Loaded: int = 0;
    var Missing: int = 0;
    var Failed: int = 0;
    var Pending = false;

    on Start() {
        if (let target = Want) {
            if (Mode == 3) {
                let ticket = target.Load();
                Pending = !ticket.IsDone;
                if (let second = Other) {
                    let absent = await second.Load();
                    if (absent.Value == null) {
                        Missing = Missing + 1;
                    }
                }

                return;
            }

            let result = await target.Load();
            if (result.Value != null) {
                Loaded = Loaded + 1;
                if (Mode == 2) {
                    let again = await target.Load();
                    if (again.Value != null) {
                        Loaded = Loaded + 1;
                    }
                }

                for (round in 0..<64) {
                    if (!Hold) {
                        break;
                    }

                    let more = await target.Load();
                    if (more.Value == null) {
                        Failed = Failed + round;
                    }
                }
            } else if (result.Error == Error.NotFound) {
                Missing = Missing + 1;
            } else if (result.Error == Error.LoadFailed) {
                Failed = Failed + 1;
            }
        }
    }
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Loader", "id": "00000000000000000000000000000d01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Loader.Want", "id": "00000000000000000000000000000d11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Loader.Mode", "id": "00000000000000000000000000000d14", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Loader.Hold", "id": "00000000000000000000000000000d15", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Loader.Loaded", "id": "00000000000000000000000000000d16", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Loader.Missing", "id": "00000000000000000000000000000d17", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Loader.Failed", "id": "00000000000000000000000000000d18", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Loader.Pending", "id": "00000000000000000000000000000d19", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Loader.Other", "id": "00000000000000000000000000000d1b", "aliases": [], "retired": false }
] })json";

// 에셋이 아닌 타입 인자의 로드다(bind 거부 — Fake는 에셋 schema로 적었지만 엔진 클래스는
// rocks::Asset 파생이 아니다).
constexpr StringView FakeProgram = R"(class Faker : ScriptableComponent {
    var Want: Soft<Fake>? = null;
    var Done = false;

    on Start() {
        if (let target = Want) {
            let result = await target.Load();
            Done = result.Value != null;
        }
    }
}
)";

constexpr StringView FakeManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Faker", "id": "00000000000000000000000000000d02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Faker.Want", "id": "00000000000000000000000000000d21", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Faker.Done", "id": "00000000000000000000000000000d22", "aliases": [], "retired": false }
] })json";

// 에셋 타입 Sparks 필드다(EI4a2까지 등록 거부 — a1-D8).
constexpr StringView FieldProgram = R"(class Keeper : ScriptableComponent {
    var Got: ScriptPack? = null;
}
)";

constexpr StringView FieldManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Keeper", "id": "00000000000000000000000000000d03", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Got", "id": "00000000000000000000000000000d31", "aliases": [], "retired": false }
] })json";

constexpr StringView PlainPackage = R"({ name: "Game", sparks: 1, profile: "full" })";

constexpr TypeId LoaderType{0, 0xd01};
constexpr Guid WantId{0, 0xd11};
constexpr Guid ModeId{0, 0xd14};
constexpr Guid HoldId{0, 0xd15};
constexpr Guid LoadedId{0, 0xd16};
constexpr Guid MissingId{0, 0xd17};
constexpr Guid FailedId{0, 0xd18};
constexpr Guid PendingId{0, 0xd19};
constexpr Guid OtherId{0, 0xd1b};

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// 쿠킹 패키지 장면이다(InputActions InputAssetScene과 같은 방법): AssetEnv의 source Registry에
// 패키지를 만들어 쿠킹 byte로 쓰고, 메모리 io·매니페스트로 AssetManager를 띄운다.
class AssetScene {
public:
    explicit AssetScene(asset_test::AssetEnv& env) noexcept
        : manifest(env.allocator), io(env.allocator), worker(env.allocator), env_(env),
          packages_(env.allocator), ids_(env.allocator), files_(env.allocator) {
    }

    AssetScene(const AssetScene&) = delete;
    AssetScene& operator=(const AssetScene&) = delete;

    // id 패키지(쿠킹 종류)와 그 대표 에셋 T를 만든다.
    template <class T>
    bool AddAsset(uint64 id) noexcept {
        ObjectRegistry& source = *env_.source;
        auto made =
            NewPackage(source, source.OwnerAccess(), asset_test::FixedId(id), PackageKind::Cooked);
        if (!made) {
            return false;
        }

        const ObjectHandle asset =
            asset_test::Make<T>(source, TypeIdOf<T>(), made.Value().Handle(), "");
        return !asset.IsNull() && packages_.TryPushBack(Move(made.Value())) && ids_.TryPushBack(id);
    }

    // 만든 패키지를 쿠킹 byte로 써서 매니페스트·io에 넣고 AssetManager를 띄운다.
    bool Start() noexcept {
        ObjectRegistry& source = *env_.source;
        asset_test::FillManifestHeader(manifest);
        for (usize index = 0; index < packages_.Size(); ++index) {
            Array<uint8> file = asset_test::Write(env_.allocator, source, packages_[index].Handle(),
                                                  asset_test::CookedOptions());
            if (file.IsEmpty()) {
                return false;
            }

            auto added = manifest.entries.TryEmplaceBack(env_.allocator);
            if (!added ||
                !asset_test::FillLoaderEntry(env_.allocator, *added.Value(), file, ids_[index]) ||
                !files_.TryPushBack(Move(file))) {
                return false;
            }
        }

        for (usize index = 0; index < files_.Size(); ++index) {
            StringBuilder<PathCapacity> path(env_.allocator);
            if (!asset_test::LoaderPackagePath(path, Root, ids_[index],
                                               manifest.entries[index].packageHash) ||
                !io.Add(path.View(), files_[index].View())) {
                return false;
            }
        }

        if (!ValidateCookedManifest(manifest, env_.allocator)) {
            return false;
        }

        config.loader.allocator = &env_.allocator;
        config.loader.types = &env_.types;
        config.loader.manifest = &manifest;
        config.loader.cookedRoot = Root;
        config.loader.runtimeProfile = "Windows";
        config.loader.io = &io;
        config.loader.worker = &worker;
        config.registryContext = ContextId{RegistryContextHigh, 1};
        config.registryOptions.names = &env_.names;
        auto made = UniquePtr<AssetManager>::TryMake(env_.allocator, config);
        if (!made) {
            return false;
        }

        manager = Move(made.Value());
        return manager->Initialize().IsOk();
    }

    // id 에셋의 상주 단위를 붙잡은 lease 수다(상주가 아니면 0). lease 소멸은 다음 Pump가 반영한다.
    uint32 Leases(uint64 id) noexcept {
        AssetManagerSnapshot snapshot(env_.allocator);
        if (!manager->Describe(snapshot)) {
            return NumericLimits<uint32>::Max();
        }

        for (const AssetManagerUnitInfo& info : snapshot.units) {
            for (uint32 index = 0; index < info.assetCount; ++index) {
                if (snapshot.unitAssets[info.firstAsset + index] == asset_test::FixedId(id)) {
                    return info.leases;
                }
            }
        }

        return 0;
    }

    // 살아 있는 티켓 수다.
    uint32 Tickets() noexcept {
        AssetManagerSnapshot snapshot(env_.allocator);
        return manager->Describe(snapshot) ? snapshot.liveTickets : NumericLimits<uint32>::Max();
    }

    static constexpr StringView Root = "cooked";

    CookedManifest manifest;
    asset_test::TestPackageIo io;
    asset_test::TestLoaderWorker worker;
    AssetManagerConfig config;

private:
    asset_test::AssetEnv& env_;
    Array<RootRef<Package>> packages_;
    Array<uint64> ids_;
    Array<Array<uint8>> files_;

public:
    // 마지막 멤버라 가장 먼저 파괴된다(io·files_·매니페스트보다 먼저 — 로더가 그것을 본다).
    UniquePtr<AssetManager> manager;
};

// 에셋 장면·컴파일·session·bridge와 World 한 벌이다. withManager가 거짓이면 bridge에
// AssetManager를 주지 않는다. 소멸은 Shutdown → EndWorld → World 소멸 → session 닫기 → bridge →
// AssetManager → 타입 순이다.
struct Fixture {
    explicit Fixture(StringView program = Program, StringView manifest = Manifest,
                     bool withManager = true) noexcept
        : scene(env), schema(env.allocator), compiled(env.allocator), session(env.allocator),
          reason(env.allocator) {
        prepared = Prepare(program, manifest, withManager);
    }

    ~Fixture() {
        Retire();
        CHECK(session.Close().IsOk());
        bridge.Reset();
    }

    bool Prepare(StringView program, StringView manifest, bool withManager) noexcept {
        if (!env.Ready() || !RegisterScriptWorldTypes(env.modules)) {
            return FailWith("register", "asset and ScriptWorld types");
        }

        if (!scene.AddAsset<asset_fixture::ScriptPack>(PackPackage) ||
            !scene.AddAsset<asset_fixture::EditableAsset>(EditablePackage) || !scene.Start()) {
            return FailWith("scene", "cooked packages");
        }

        auto made = UniquePtr<ScriptAssetBridge>::TryMake(
            env.allocator, withManager ? scene.manager.Get() : nullptr);
        if (!made) {
            return FailWith("bridge", "allocation");
        }

        bridge = Move(made.Value());
        if (!ExpandSchema(env.types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), program, "Main.spark", manifest, PlainPackage);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        if (!session.AddExtension(bridge->Extension())) {
            return FailWith("extension", "ScriptAssets");
        }

        return session.AddModule(*module, reason) ? true : FailWith("module", reason.View());
    }

    UniquePtr<World> Make(uint64 context) noexcept {
        WorldDesc desc;
        desc.name = "Assets";
        desc.context = {0x53415353ull, context};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.kind = WorldKind::Game;
        desc.outerSubsystems = {&FindSession, &session};
        auto created = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        return created ? Move(created.Value()) : UniquePtr<World>();
    }

    bool Start() noexcept {
        world = Make(1);
        if (!world || !world->Initialize()) {
            return FailWith("world", "Initialize");
        }

        return world->BeginPlay() ? true : FailWith("world", "BeginPlay");
    }

    void Retire() noexcept {
        if (!world) {
            return;
        }

        CHECK(world->Shutdown().IsOk());
        if (session.BoundWorld() == world.Get()) {
            CHECK(session.EndWorld(*world).IsOk());
        }

        world.Reset();
    }

    bool Tick() noexcept {
        return world->Tick(Frame).IsOk() ? true : FailWith("tick", "failed");
    }

    bool Ticks(uint32 count) noexcept {
        for (uint32 index = 0; index < count; ++index) {
            if (!Tick()) {
                return false;
            }
        }

        return true;
    }

    bool Pump() noexcept {
        return scene.manager->Pump() ? true : FailWith("pump", "failed");
    }

    bool Write(ObjectHandle object, Guid id, const FieldValue& value) noexcept {
        const PathStep step{id};
        auto written = PathWrite(world->Objects(), world->Access(), object,
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return written ? true : FailWith("write", ErrorCodeName(written.Error()));
    }

    bool WriteInt(ObjectHandle object, Guid id, int64 number) noexcept {
        FieldValue value(env.allocator);
        value.kind = ValueKind::Int64;
        value.signedInteger = number;
        return Write(object, id, value);
    }

    bool WriteSoft(ObjectHandle object, Guid id, uint64 package) noexcept {
        FieldValue value(env.allocator);
        value.kind = ValueKind::SoftObjectReference;
        value.guid = asset_test::FixedId(package).value;
        return Write(object, id, value);
    }

    bool WriteBool(ObjectHandle object, Guid id, bool flag) noexcept {
        FieldValue value(env.allocator);
        value.kind = ValueKind::Bool;
        value.boolean = flag;
        return Write(object, id, value);
    }

    // Loader component를 붙이고 Start 전에(다음 Tick 전) package 에셋·mode·hold를 쓴다. 실패하면
    // null handle이다.
    ObjectHandle AddLoader(uint64 package, int64 mode, bool hold) noexcept {
        auto actor = world->SpawnActor<Actor>();
        if (!actor) {
            return ObjectHandle{};
        }

        auto loader = world->AddComponent(actor.Value(), LoaderType);
        if (!loader) {
            return ObjectHandle{};
        }

        return WriteSoft(loader.Value(), WantId, package) &&
                       WriteInt(loader.Value(), ModeId, mode) &&
                       WriteBool(loader.Value(), HoldId, hold)
                   ? loader.Value()
                   : ObjectHandle{};
    }

    // 요청 handle이 모두 놓일 때까지(Start가 끝남) Pump·Tick 쌍을 되풀이한다.
    bool SettleRequests() noexcept {
        for (uint32 round = 0; round < MaxSettleRounds; ++round) {
            if (bridge->RequestCount() == 0) {
                return true;
            }

            if (!Pump() || !Tick()) {
                return false;
            }
        }

        return bridge->RequestCount() == 0 ? true : FailWith("settle", "requests stay");
    }

    Result<FieldValue> Read(ObjectHandle object, Guid id) noexcept {
        FieldValue value(env.allocator);
        const PathStep step{id};
        if (auto read = PathRead(world->Objects(), world->Access(), object,
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value);
            !read) {
            return Result<FieldValue>::Failure(read.Error());
        }

        return Result<FieldValue>::Success(Move(value));
    }

    int64 ReadInt(ObjectHandle object, Guid id) noexcept {
        auto read = Read(object, id);
        return read ? read.Value().signedInteger : -1;
    }

    bool IntIs(ObjectHandle object, Guid id, int64 expected) noexcept {
        const int64 actual = ReadInt(object, id);
        if (actual != expected) {
            char text[64];
            snprintf(text, sizeof(text), "actual %lld", static_cast<long long>(actual));
            return FailWith("int", StringView(text));
        }

        return true;
    }

    bool BoolIs(ObjectHandle object, Guid id, bool expected) noexcept {
        auto read = Read(object, id);
        if (!read) {
            return FailWith("read", ErrorCodeName(read.Error()));
        }

        return read.Value().boolean == expected ? true : FailWith("bool", "differs");
    }

    // Pump·Tick 쌍을 counter가 expected가 될 때까지 되풀이한다(MaxSettleRounds 안).
    bool Settle(ObjectHandle loader, Guid counter, int64 expected) noexcept {
        for (uint32 round = 0; round < MaxSettleRounds; ++round) {
            if (ReadInt(loader, counter) == expected) {
                return true;
            }

            if (!Pump() || !Tick()) {
                return false;
            }
        }

        return IntIs(loader, counter, expected);
    }

    asset_test::AssetEnv env;
    AssetScene scene;
    StringBuilder<SchemaBytes> schema;
    Compiled compiled;
    const sparks::BytecodeModule* module = nullptr;
    UniquePtr<ScriptAssetBridge> bridge;
    ScriptSession session;
    StringBuilder<256> reason;
    UniquePtr<World> world;
    bool prepared = false;
};

// fragment가 잡은 Warning 이상 기록에 있는지다. 없으면 잡은 기록을 찍는다(거부 사유가 바뀌었을 때
// 원인을 보이게).
bool LogHas(Logs& logs, StringView fragment) noexcept {
    if (logs.Contains(fragment)) {
        return true;
    }

    for (uint32 index = 0; index < CapturedWarnings.count; ++index) {
        printf("  captured: %s\n", CapturedWarnings.messages[index]);
    }

    return false;
}

} // namespace

// 로드 성공: 정지한 Start가 Pump 뒤 에셋 값을 받고, 에셋 표 칸 하나가 lease를 쥔다. 값을 쥔 정지
// frame이 있는 동안 회수가 칸을 남기고, 놓은 뒤 회수가 칸과 lease를 놓는다.
TEST(ScriptAssets_LoadKeepsAssetWhileHeld) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    const ObjectHandle loader = fixture.AddLoader(PackPackage, 0, true);
    REQUIRE(!loader.IsNull());

    REQUIRE(fixture.Tick());
    CHECK(fixture.bridge->RequestCount() == 1);
    REQUIRE(fixture.Settle(loader, LoadedId, 1));
    CHECK(fixture.bridge->AssetCount() == 1);
    REQUIRE(fixture.Pump());
    CHECK(fixture.scene.Leases(PackPackage) >=
          1); // 표 칸 lease(되풀이 로드의 티켓도 붙잡을 수 있다)

    // 정지 frame의 지역이 값을 쥔다 — 회수가 남긴다.
    REQUIRE(fixture.bridge->Collect());
    CHECK(fixture.bridge->AssetCount() == 1);

    REQUIRE(fixture.WriteBool(loader, HoldId, false));
    REQUIRE(fixture.SettleRequests());
    REQUIRE(fixture.bridge->Collect());
    CHECK(fixture.bridge->AssetCount() == 0);
    REQUIRE(fixture.Pump());
    CHECK(fixture.scene.Leases(PackPackage) == 0);
    CHECK(fixture.scene.Tickets() == 0);
    CHECK(fixture.IntIs(loader, FailedId, 0));
    CHECK(logs.Warnings() == 0);
}

// 같은 에셋을 두 번 로드하면 같은 값이다(에셋 표 칸 하나 — 같은 bit).
TEST(ScriptAssets_SameAssetIsSameValue) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    const ObjectHandle loader = fixture.AddLoader(PackPackage, 2, false);
    REQUIRE(!loader.IsNull());

    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Settle(loader, LoadedId, 2));
    CHECK(fixture.bridge->AssetCount() == 1);
    CHECK(logs.Warnings() == 0);
}

// 없는 에셋은 `Error.NotFound`이고 타입이 다른 에셋은 `Error.LoadFailed`다(둘 다 Warning — 조용한
// 대체 금지). 칸은 남지 않는다.
TEST(ScriptAssets_FailedLoadsReportErrors) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    const ObjectHandle missing = fixture.AddLoader(MissingPackage, 0, false);
    const ObjectHandle mismatched = fixture.AddLoader(EditablePackage, 0, false);
    REQUIRE(!missing.IsNull());
    REQUIRE(!mismatched.IsNull());

    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Settle(missing, MissingId, 1));
    REQUIRE(fixture.Settle(mismatched, FailedId, 1));
    CHECK(fixture.IntIs(missing, LoadedId, 0));
    CHECK(fixture.IntIs(mismatched, LoadedId, 0));
    CHECK(fixture.IntIs(mismatched, MissingId, 0));
    CHECK(fixture.bridge->AssetCount() == 0);
    REQUIRE(fixture.SettleRequests());
    REQUIRE(fixture.Pump());
    CHECK(fixture.scene.Leases(EditablePackage) == 0);
    CHECK(fixture.scene.Tickets() == 0);
    CHECK(logs.Contains("Sparks load of asset"));
    CHECK(logs.Warnings() == 2);
}

// 결과를 꺼내기 전에 요청 handle이 놓이면(Start 끝 — 진행 중) 관심을 놓는다: 요청 칸·티켓이 남지
// 않고, 늦게 온 취소 통지는 아무것도 하지 않는다. 기다린 Other 로드는 없는 에셋이다(Warning 하나).
TEST(ScriptAssets_ReleasedRequestDropsInterest) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    const ObjectHandle loader = fixture.AddLoader(PackPackage, 3, false);
    REQUIRE(!loader.IsNull());
    REQUIRE(fixture.WriteSoft(loader, OtherId, MissingPackage));

    REQUIRE(fixture.Tick());
    CHECK(fixture.BoolIs(loader, PendingId, true));
    CHECK(fixture.IntIs(loader, MissingId, 1));
    CHECK(fixture.bridge->RequestCount() == 0);
    for (uint32 round = 0; round < MaxSettleRounds; ++round) {
        REQUIRE(fixture.Pump());
    }

    CHECK(fixture.scene.Tickets() == 0);
    CHECK(fixture.scene.Leases(PackPackage) == 0);
    CHECK(fixture.bridge->AssetCount() == 0);
    CHECK(logs.Warnings() == 1);
}

// 프레임 끝 통지가 ScriptAssetCollectInterval 프레임마다 회수한다(공개 Collect를 부르지 않는다).
TEST(ScriptAssets_FrameEndCollects) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    const ObjectHandle loader = fixture.AddLoader(PackPackage, 0, false);
    REQUIRE(!loader.IsNull());

    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Settle(loader, LoadedId, 1));
    CHECK(fixture.bridge->AssetCount() == 1);
    REQUIRE(fixture.Ticks(ScriptAssetCollectInterval));
    CHECK(fixture.bridge->AssetCount() == 0);
    REQUIRE(fixture.Pump());
    CHECK(fixture.scene.Leases(PackPackage) == 0);
}

// runtime이 닫히면(World 끝 — session 닫기) 쥔 칸과 요청을 모두 놓는다.
TEST(ScriptAssets_ClosingReleasesEverything) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    const ObjectHandle loader = fixture.AddLoader(PackPackage, 0, true);
    REQUIRE(!loader.IsNull());

    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Settle(loader, LoadedId, 1));
    CHECK(fixture.bridge->AssetCount() == 1);
    CHECK(fixture.bridge->RequestCount() == 1);

    fixture.Retire();
    REQUIRE(fixture.session.Close());
    CHECK(fixture.bridge->AssetCount() == 0);
    CHECK(fixture.bridge->RequestCount() == 0);
    REQUIRE(fixture.Pump());
    CHECK(fixture.scene.Leases(PackPackage) == 0);
    CHECK(fixture.scene.Tickets() == 0);
}

// AssetManager가 없으면 `Soft.Load`를 쓰는 모듈의 링크가 실패한다(원인 사유).
TEST(ScriptAssets_LoadNeedsAssetManager) {
    Logs logs;
    Fixture fixture(Program, Manifest, false);
    REQUIRE(fixture.prepared);
    fixture.world = fixture.Make(1);
    REQUIRE(fixture.world);
    CHECK(!fixture.world->Initialize());
    CHECK(fixture.session.BoundWorld() == nullptr);
    CHECK(LogHas(logs, "no asset manager is given to the script asset bridge"));
}

// 타입 인자가 등록된 에셋 클래스가 아니면 bind가 거부한다.
TEST(ScriptAssets_LoadRejectsNonAssetType) {
    Logs logs;
    Fixture fixture(FakeProgram, FakeManifest);
    REQUIRE(fixture.prepared);
    fixture.world = fixture.Make(1);
    REQUIRE(fixture.world);
    CHECK(!fixture.world->Initialize());
    CHECK(LogHas(logs, "not a registered asset class"));
}

// 에셋 타입 Sparks 필드는 EI4a2까지 등록을 거부한다(a1-D8).
TEST(ScriptAssets_AssetFieldIsRejected) {
    Logs logs;
    Fixture fixture(FieldProgram, FieldManifest);
    REQUIRE(fixture.prepared);
    fixture.world = fixture.Make(1);
    REQUIRE(fixture.world);
    CHECK(!fixture.world->Initialize());
    CHECK(LogHas(logs, "EI4a2"));
}

} // namespace script_asset_bridge_tests_file
