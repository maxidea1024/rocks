#include <AssetRuntime/Tests/LoaderTestSupport.h>

#include <Ai/AiModule.h>
#include <Ai/AiSystem.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <Ai/Blackboard/BlackboardData.generated.h>
#include <Ai/Blackboard/BlackboardData.h>
#include <Ai/Blackboard/BlackboardLayout.h>
#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <AssetTestFixtures/CombinationAssets.generated.h>
#include <AssetTestFixtures/CombinationAssets.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Engine/Engine.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Meta/GeneratedType.h>
#include <Object/SoftObjectRef.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/World.h>
#include <string.h>

// blackboard 에셋 시험이다(Docs/Design/AiRuntime 2.10·2.11.2·2.11.3절, CR31 AI1b): 에디터 패키지
// 왕복(모든 key 필드·Struct 기본값·EditorOnly·부모 Hard 의존·재저장 byte), 쿠킹 패키지의 EditorOnly
// 제거, 로드한 에셋의 사본, 기본 blackboard 에셋 로드(ComponentAssetLoader — 대기 중 시작 안 함,
// 통지 뒤 사본과 시작, 사본 공유)와 경계(등록 전·대기 중 초기화, 없는 id·하위 경로, 해제 뒤 통지).
// 쿠킹 장면(AssetManager)은 엔진보다 먼저 만들어 나중에 없앤다(엔진 종료가 lease를 놓는다).
namespace rocks::test {

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
ModuleLoader& ProcessModules() noexcept;

namespace ai_blackboard_asset_tests_file {

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;
// 에디터 왕복 패키지 id다(FixedId 하위 값).
constexpr uint64 EditorParent = 0x41;
constexpr uint64 EditorChild = 0x42;
constexpr uint64 CookedBoard = 0x43;
// 쿠킹 장면 패키지 id다(매니페스트는 id 오름차순).
constexpr uint64 SceneParent = 0x51;
constexpr uint64 SceneChild = 0x52;
constexpr uint64 SceneSpare = 0x53;
// 매니페스트에 없는 id다.
constexpr uint64 SceneMissing = 0x5f;
constexpr uint64 ManagerContextHigh = 0x4149424c4d47ull; // "AIBLMG"
constexpr usize PathCapacity = 128;
// 부모(Count·Spot)와 자식(Flag·Point) key 수다.
constexpr uint32 SceneParentKeys = 2;
constexpr uint32 SceneChildKeys = 2;
constexpr int32 SceneCount = 7;
constexpr int32 ScenePointX = 3;
// Settle 반복 상한이다.
constexpr uint32 SettleRounds = 1000;

constexpr const char* IgnoredDefaultTemplate =
    "InitializeComponent called while BlackboardAsset is not null (set to {Current}). Assuming "
    "it's been set via InitializeBlackboard prior to RegisterComponent call. Ignoring "
    "DefaultBlackboardAsset {Default}";
constexpr const char* RequestFailedTemplate = "Blackboard {Asset} could not be requested: {Error}";
constexpr const char* SubObjectTemplate =
    "Blackboard {Asset} is not loaded: sub-object paths are not supported";

// --- 로그 기록 ---

class BoardLogCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 64;
    static constexpr usize TextBytes = 256;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (count < MaxRecords) {
            levels[count] = event.level;
            const usize bytes = event.messageTemplate.ByteCount() < TextBytes - 1
                                    ? event.messageTemplate.ByteCount()
                                    : TextBytes - 1;
            memcpy(templates[count], event.messageTemplate.Data(), bytes);
            templates[count][bytes] = 0;
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 Count(LogLevel level, const char* text) const noexcept {
        uint32 matches = 0;
        for (uint32 index = 0; index < count; ++index) {
            if (levels[index] == level && strcmp(templates[index], text) == 0) {
                ++matches;
            }
        }

        return matches;
    }

    LogLevel levels[MaxRecords]{};
    char templates[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

// 시험 동안 Manual LogSystem에 capture를 붙여 설치한다(앞 시험이 남긴 알림은 버리는 설치로 비운다).
struct BoardLogs {
    BoardLogs() noexcept : logs(allocator, MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        if (!logs.Start() || !logs.AddSink(capture)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count(LogLevel level, const char* text) noexcept {
        (void)logs.Pump();
        return capture.Count(level, text);
    }

    SystemAllocator allocator;
    BoardLogCapture capture;
    LogSystem logs;
};

// --- 에셋 만들기 ---

Name Intern(asset_test::AssetEnv& env, StringView text) noexcept {
    auto interned = env.names.TryIntern(text);
    return interned ? interned.Value() : Name{};
}

// id 패키지(kind)와 그 대표 blackboard를 만든다. 실패하면 null handle이다.
ObjectHandle MakeBoard(asset_test::AssetEnv& env, uint64 id, PackageKind kind,
                       RootRef<Package>& package) noexcept {
    ObjectRegistry& source = *env.source;
    auto made = NewPackage(source, source.OwnerAccess(), asset_test::FixedId(id), kind);
    if (!made) {
        return ObjectHandle{};
    }

    package = Move(made.Value());
    return asset_test::Make<BlackboardData>(source, GeneratedType<BlackboardData>::Id(),
                                            package.Handle(), "");
}

// board의 key 끝에 name·kind key를 더하고 fill(entry)로 채운다.
template <class Fill>
bool AddKey(asset_test::AssetEnv& env, ObjectHandle board, StringView name, BlackboardKeyKind kind,
            Fill&& fill) noexcept {
    BlackboardData* data = asset_test::Pointer<BlackboardData>(*env.source, board);
    if (data == nullptr) {
        return false;
    }

    auto added = data->keys.TryEmplaceBack(env.allocator);
    if (!added) {
        return false;
    }

    BlackboardEntry& entry = *added.Value();
    entry.entryName = Intern(env, name);
    entry.keyType.kind = kind;
    return fill(entry);
}

bool SetParent(asset_test::AssetEnv& env, ObjectHandle child, ObjectHandle parent) noexcept {
    ObjectRegistry& source = *env.source;
    return asset_test::WithBorrow<BlackboardData>(
        source, child, [&](BlackboardData& data) noexcept {
            return source.SetReference(source.OwnerAccess(), child, data.parent, parent).IsOk();
        });
}

// key의 Struct 기본값을 ComboPoint(x, label)로 둔다.
bool SetPointDefault(asset_test::AssetEnv& env, BlackboardEntry& entry, int32 x,
                     StringView label) noexcept {
    if (!entry.keyType.structDefault.Emplace<asset_fixture::ComboPoint>(env.types, env.allocator)) {
        return false;
    }

    asset_fixture::ComboPoint* point = entry.keyType.structDefault.Get<asset_fixture::ComboPoint>();
    if (point == nullptr) {
        return false;
    }

    point->x = x;
    return point->label.TryAssign(label).IsOk();
}

#if ROCKS_WITH_EDITOR_DATA
bool SetEditorText(asset_test::AssetEnv& env, BlackboardEntry& entry, StringView description,
                   StringView category) noexcept {
    entry.entryCategory = Intern(env, category);
    return entry.entryDescription.TryAssign(description).IsOk();
}
#endif

// --- 왕복 ---

// 한 번에 로드하는 파일의 최대 수다.
constexpr usize MaxLoadedFiles = 2;

struct LoadedBoards {
    RootRef<Object> roots[MaxLoadedFiles];
    ObjectHandle packages[MaxLoadedFiles];
    ObjectHandle assets[MaxLoadedFiles];
};

// 저장한 파일들을 target Registry에 한 번에 로드한다.
bool LoadBoards(asset_test::AssetEnv& env, Span<const Array<uint8>> saved, PackageKind kind,
                LoadedBoards& out) noexcept {
    if (saved.Size() > MaxLoadedFiles) {
        return false;
    }

    Array<uint8> files[MaxLoadedFiles] = {Array<uint8>(env.allocator), Array<uint8>(env.allocator)};
    for (usize index = 0; index < saved.Size(); ++index) {
        files[index] = asset_test::Copy(env.allocator, saved[index].View());
    }

    if (!asset_test::LoadAll(env, *env.target, Span<Array<uint8>>(files, saved.Size()), kind,
                             nullptr, Span<RootRef<Object>>(out.roots, saved.Size()),
                             Span<ObjectHandle>(out.packages, saved.Size()))) {
        return false;
    }

    for (usize index = 0; index < saved.Size(); ++index) {
        auto asset =
            env.target->FindObject(env.target->OwnerAccess(), out.packages[index], StringView());
        if (!asset) {
            return false;
        }

        out.assets[index] = asset.Value();
    }

    return true;
}

bool ResaveSame(asset_test::AssetEnv& env, const Array<uint8>& first,
                ObjectHandle package) noexcept {
    auto contents =
        ReadPackage(env.allocator, first.View(), asset_test::LoadOptions(PackageKind::Editor).read);
    if (!contents) {
        return false;
    }

    const Array<uint8> resaved =
        asset_test::ResaveAsRead(env.allocator, *env.target, package, contents.Value());
    return asset_test::SameBytes(first.View(), resaved.View());
}

bool HasHardDependency(asset_test::AssetEnv& env, const Array<uint8>& file,
                       AssetId asset) noexcept {
    auto contents =
        ReadPackage(env.allocator, file.View(), asset_test::LoadOptions(PackageKind::Editor).read);
    if (!contents) {
        return false;
    }

    for (const PackageDependencyEntry& entry : contents.Value().dependencies) {
        if (entry.asset == asset && entry.kind == PackageDependencyKind::Hard) {
            return true;
        }
    }

    return false;
}

const asset_fixture::ComboPoint* PointDefault(const BlackboardKeyType& type) noexcept {
    return type.structDefault.Get<asset_fixture::ComboPoint>();
}

// 두 사본의 key 번호·이름·종류·주요 기본값이 같은가.
bool SameLayouts(const BlackboardLayout& left, const BlackboardLayout& right) noexcept {
    if (left.NumKeys() != right.NumKeys()) {
        return false;
    }

    for (BlackboardKey key = 0; key < left.NumKeys(); ++key) {
        const BlackboardKeyType& a = *left.KeyType(key);
        const BlackboardKeyType& b = *right.KeyType(key);
        if (left.KeyName(key) != right.KeyName(key) || a.kind != b.kind ||
            a.intDefault != b.intDefault || a.boolDefault != b.boolDefault ||
            a.floatDefault != b.floatDefault || a.stringDefault.View() != b.stringDefault.View() ||
            a.StructType() != b.StructType() ||
            left.IsKeyInstanceSynced(key) != right.IsKeyInstanceSynced(key)) {
            return false;
        }

        const asset_fixture::ComboPoint* leftPoint = PointDefault(a);
        const asset_fixture::ComboPoint* rightPoint = PointDefault(b);
        if ((leftPoint == nullptr) != (rightPoint == nullptr) ||
            (leftPoint && (leftPoint->x != rightPoint->x ||
                           leftPoint->label.View() != rightPoint->label.View()))) {
            return false;
        }
    }

    return true;
}

// --- 쿠킹 장면 ---

// 쿠킹 blackboard 패키지들을 메모리 io·매니페스트로 띄운 AssetManager다(InputActions
// InputAssetScene과 같은 구성). Registry 이름 pool은 env 것이다 — 사본 key 이름이 그 pool의
// Name이다.
class BoardScene {
public:
    explicit BoardScene(asset_test::AssetEnv& env) noexcept
        : manifest(env.allocator), io(env.allocator), worker(env.allocator), env_(env),
          packages_(env.allocator), ids_(env.allocator), files_(env.allocator) {
        registered_ = env.Ready() && RegisterAiTypes(env.modules).IsOk();
    }

    BoardScene(const BoardScene&) = delete;
    BoardScene& operator=(const BoardScene&) = delete;

    // 부모(Count Int 7·Spot Vector), 자식(부모 SceneParent — Flag Bool·Point Struct x=3), 따로 쓰는
    // Spare(Count만)를 만들고 AssetManager를 띄운다.
    bool Start() noexcept {
        if (!registered_) {
            return false;
        }

        const ObjectHandle parent = Add(SceneParent);
        const ObjectHandle child = Add(SceneChild);
        const ObjectHandle spare = Add(SceneSpare);
        if (parent.IsNull() || child.IsNull() || spare.IsNull()) {
            return false;
        }

        const auto count = [](BlackboardEntry& entry) noexcept {
            entry.keyType.intDefault = SceneCount;
            return true;
        };
        const bool filled = AddKey(env_, parent, "Count", BlackboardKeyKind::Int, count) &&
                            AddKey(env_, parent, "Spot", BlackboardKeyKind::Vector,
                                   [](BlackboardEntry&) noexcept { return true; }) &&
                            AddKey(env_, child, "Flag", BlackboardKeyKind::Bool,
                                   [](BlackboardEntry&) noexcept { return true; }) &&
                            AddKey(env_, child, "Point", BlackboardKeyKind::Struct,
                                   [&](BlackboardEntry& entry) noexcept {
                                       return SetPointDefault(env_, entry, ScenePointX, "Gate");
                                   }) &&
                            AddKey(env_, spare, "Count", BlackboardKeyKind::Int, count) &&
                            SetParent(env_, child, parent);
        return filled && Publish();
    }

    // 로더 IO·worker를 내보내며 Pump를 로더 단위가 없어질 때까지 되풀이한다(횟수 상한).
    bool Settle() noexcept {
        for (uint32 round = 0; round < SettleRounds; ++round) {
            io.Complete();
            worker.RunAll();
            if (!manager->Pump()) {
                return false;
            }

            AssetManagerSnapshot snapshot(env_.allocator);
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

    Name N(StringView text) noexcept {
        return Intern(env_, text);
    }

    static constexpr StringView Root = "cooked";

    CookedManifest manifest;
    asset_test::TestPackageIo io;
    asset_test::TestLoaderWorker worker;
    AssetManagerConfig config;

private:
    ObjectHandle Add(uint64 id) noexcept {
        RootRef<Package> package;
        const ObjectHandle board = MakeBoard(env_, id, PackageKind::Cooked, package);
        if (board.IsNull() || !packages_.TryPushBack(Move(package)) || !ids_.TryPushBack(id)) {
            return ObjectHandle{};
        }

        return board;
    }

    // 패키지를 쿠킹 byte로 써서 매니페스트·io에 넣고 AssetManager를 띄운다.
    bool Publish() noexcept {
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

        // io는 byte를 Span으로 본다 — files_가 다 찬 뒤에 넣는다.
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
        config.registryContext = ContextId{ManagerContextHigh, 1};
        config.registryOptions.names = &env_.names;
        auto made = UniquePtr<AssetManager>::TryMake(env_.allocator, config);
        if (!made) {
            return false;
        }

        manager = Move(made.Value());
        return manager->Initialize().IsOk();
    }

    asset_test::AssetEnv& env_;
    bool registered_ = false;
    Array<RootRef<Package>> packages_;
    Array<uint64> ids_;
    Array<Array<uint8>> files_;

public:
    // 마지막 멤버라 가장 먼저 파괴된다(io·files_·매니페스트보다 먼저 — 로더가 그것을 본다).
    UniquePtr<AssetManager> manager;
};

// --- World ---

// ComponentAssetLoader와 AiSystem을 가진 Game World의 엔진이다. Start가 loader를 장면 manager에
// 묶는다.
struct BoardWorld {
    BoardWorld() noexcept {
        game.timeStep = {FrameSeconds, 0.25, 8};
        game.defaultMap.name = "Field";
        subsystems[0] = ComponentAssetLoader::Type();
        subsystems[1] = AiSystem::Type();
        game.worldSubsystems = Span<const WorldSubsystemType>(subsystems, 2);
        config.modules = &test::ProcessModules();
        config.fixedFrameDeltaSeconds = FrameSeconds;
    }

    Result<void> Start(AssetManager& manager) noexcept {
        auto madeClient = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, game);
        if (!madeClient) {
            return Result<void>::Failure(madeClient.Error());
        }

        client = Move(madeClient.Value());
        config.client = client.Get();
        auto madeEngine = UniquePtr<Engine>::TryMake(allocator, allocator);
        if (!madeEngine) {
            return Result<void>::Failure(madeEngine.Error());
        }

        engine = Move(madeEngine.Value());
        if (auto initialized = engine->Initialize(config); !initialized) {
            return initialized;
        }

        ComponentAssetLoader* loader = Loader();
        if (loader == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        return loader->BindManager(manager);
    }

    ~BoardWorld() {
        if (engine) {
            CHECK(engine->Shutdown().IsOk());
        }

        engine.Reset();
        client.Reset();
    }

    World& Current() noexcept {
        auto world = client->WithInstance([](GameInstance& instance) noexcept {
            return reinterpret_cast<uptr>(instance.CurrentWorld());
        });
        return *reinterpret_cast<World*>(world.Value());
    }

    ComponentAssetLoader* Loader() noexcept {
        return Current().GetSubsystem<ComponentAssetLoader>();
    }

    // 지연 Spawn한 Actor에 BlackboardComponent를 붙여 기본 에셋(id — 0이면 없음, path는 하위
    // 경로)을 정하고, before(component)를 부른 뒤 FinishSpawning한다(등록이 요청한다).
    template <class Before>
    bool Spawn(uint64 id, StringView path, ObjectHandle& actor, ObjectHandle& component,
               Before&& before) noexcept {
        World& world = Current();
        auto spawned = world.SpawnActorDeferred<Actor>();
        if (!spawned) {
            return false;
        }

        actor = spawned.Value();
        auto added = world.AddComponent<BlackboardComponent>(actor);
        if (!added) {
            return false;
        }

        component = added.Value();
        SoftObjectRef<BlackboardData> asset(allocator);
        if (id != 0 && !asset.TryAssign(asset_test::FixedId(id), path)) {
            return false;
        }

        auto set =
            world.With<BlackboardComponent>(component, [&](BlackboardComponent& bb) noexcept {
                return bb.SetDefaultBlackboardAsset(asset).IsOk() && before(bb);
            });
        return set && set.Value() && world.FinishSpawning(actor).IsOk();
    }

    bool Spawn(uint64 id, ObjectHandle& actor, ObjectHandle& component) noexcept {
        return Spawn(id, StringView(), actor, component,
                     [](BlackboardComponent&) noexcept { return true; });
    }

    template <class Function>
    auto On(ObjectHandle component, Function&& function) noexcept {
        return Current().With<BlackboardComponent>(component, Forward<Function>(function));
    }

    bool Playing(ObjectHandle actor) noexcept {
        auto state = Current().GetActorState(actor);
        return state && state.Value() == ActorState::Playing;
    }

    bool Pending(ObjectHandle component) noexcept {
        return Loader()->IsPending(component, ComponentBlackboardAssetSlot);
    }

    SharedPtr<const BlackboardLayout> LayoutOf(ObjectHandle component) noexcept {
        auto layout = On(component, [](BlackboardComponent& bb) noexcept { return bb.Layout(); });
        return layout ? layout.Value() : SharedPtr<const BlackboardLayout>();
    }

    SystemAllocator allocator;
    WorldSubsystemType subsystems[2];
    GameInstanceConfig game;
    EngineConfig config;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
};

} // namespace

// 2.11.3절: 에디터 패키지 왕복(모든 key 필드·Struct 기본값·EditorOnly·부모 Hard 의존·재저장 byte),
// 쿠킹 패키지에 EditorOnly 없음, 로드한 에셋의 사본이 원본 사본과 같음.
TEST(BlackboardAsset_PackageRoundTrip) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterAiTypes(env.modules));
    RootRef<Package> parentPackage;
    RootRef<Package> childPackage;
    const ObjectHandle parent = MakeBoard(env, EditorParent, PackageKind::Editor, parentPackage);
    const ObjectHandle child = MakeBoard(env, EditorChild, PackageKind::Editor, childPackage);
    REQUIRE(!parent.IsNull() && !child.IsNull());
    // Enum key의 enum 형식은 Guid 값으로만 저장한다(등록 여부와 상관없다).
    const Guid enumType{0x454e554d54595045ull, 1}; // "ENUMTYPE"
    const Name hello = Intern(env, "Hello");
    REQUIRE(AddKey(env, parent, "Count", BlackboardKeyKind::Int, [](BlackboardEntry& entry) {
        entry.keyType.intDefault = 7;
        return true;
    }));
    REQUIRE(AddKey(env, parent, "Mode", BlackboardKeyKind::Enum, [&](BlackboardEntry& entry) {
        entry.keyType.enumType = enumType;
        entry.keyType.enumDefault = 2;
        return true;
    }));
    REQUIRE(AddKey(env, parent, "Spot", BlackboardKeyKind::Vector, [](BlackboardEntry& entry) {
        entry.keyType.useDefaultValue = true;
        entry.keyType.vectorDefault = Vec3d(1.0, 2.0, 3.0);
        return true;
    }));
    REQUIRE(AddKey(env, parent, "Facing", BlackboardKeyKind::Rotator, [](BlackboardEntry& entry) {
        entry.keyType.useDefaultValue = true;
        entry.keyType.rotatorDefault = Rotator<double>(10.0, 20.0, 30.0);
        return true;
    }));
    REQUIRE(AddKey(env, child, "Flag", BlackboardKeyKind::Bool, [](BlackboardEntry& entry) {
        entry.keyType.boolDefault = true;
        entry.instanceSynced = true;
        return true;
    }));
    REQUIRE(AddKey(env, child, "Ratio", BlackboardKeyKind::Float, [](BlackboardEntry& entry) {
        entry.keyType.floatDefault = 2.5f;
        return true;
    }));
    REQUIRE(AddKey(env, child, "Label", BlackboardKeyKind::Name, [&](BlackboardEntry& entry) {
        entry.keyType.nameDefault = hello;
        return true;
    }));
    REQUIRE(AddKey(env, child, "Text", BlackboardKeyKind::String, [&](BlackboardEntry& entry) {
#if ROCKS_WITH_EDITOR_DATA
        if (!SetEditorText(env, entry, "Shown text", "Debug")) {
            return false;
        }
#endif

        return entry.keyType.stringDefault.TryAssign("Words").IsOk();
    }));
    REQUIRE(AddKey(env, child, "Target", BlackboardKeyKind::Object, [](BlackboardEntry& entry) {
        entry.keyType.baseClass = GeneratedType<Actor>::Id();
        return true;
    }));
    REQUIRE(AddKey(env, child, "Kind", BlackboardKeyKind::Class, [](BlackboardEntry& entry) {
        entry.keyType.baseClass = GeneratedType<Actor>::Id();
        entry.keyType.classDefault = GeneratedType<Actor>::Id();
        return true;
    }));
    REQUIRE(AddKey(env, child, "Point", BlackboardKeyKind::Struct,
                   [&](BlackboardEntry& entry) { return SetPointDefault(env, entry, 4, "Gate"); }));
    REQUIRE(AddKey(env, child, "Hollow", BlackboardKeyKind::Struct,
                   [](BlackboardEntry&) noexcept { return true; }));
    REQUIRE(SetParent(env, child, parent));

    Array<uint8> saved[MaxLoadedFiles] = {
        asset_test::Write(env.allocator, *env.source, parentPackage.Handle(),
                          asset_test::EditorOptions()),
        asset_test::Write(env.allocator, *env.source, childPackage.Handle(),
                          asset_test::EditorOptions())};
    REQUIRE(!saved[0].IsEmpty() && !saved[1].IsEmpty());
    CHECK(HasHardDependency(env, saved[1], asset_test::FixedId(EditorParent)));

    LoadedBoards loaded;
    REQUIRE(LoadBoards(env, Span<const Array<uint8>>(saved, MaxLoadedFiles), PackageKind::Editor,
                       loaded));
    const BlackboardData* loadedChild =
        asset_test::Pointer<BlackboardData>(*env.target, loaded.assets[1]);
    const BlackboardData* loadedParent =
        asset_test::Pointer<BlackboardData>(*env.target, loaded.assets[0]);
    REQUIRE(loadedChild != nullptr && loadedParent != nullptr);
    CHECK(loadedChild->parent.Handle() == loaded.assets[0]);
    REQUIRE(loadedParent->keys.Size() == 4 && loadedChild->keys.Size() == 8);
    CHECK(loadedParent->keys[0].entryName == Intern(env, "Count"));
    CHECK(loadedParent->keys[0].keyType.intDefault == 7);
    CHECK(loadedParent->keys[1].keyType.enumType == enumType);
    CHECK(loadedParent->keys[1].keyType.enumDefault == 2);
    CHECK(loadedParent->keys[2].keyType.useDefaultValue);
    CHECK(loadedParent->keys[2].keyType.vectorDefault == Vec3d(1.0, 2.0, 3.0));
    CHECK(loadedParent->keys[3].keyType.rotatorDefault == Rotator<double>(10.0, 20.0, 30.0));
    const BlackboardEntry& flag = loadedChild->keys[0];
    CHECK(flag.keyType.kind == BlackboardKeyKind::Bool && flag.keyType.boolDefault);
    CHECK(flag.instanceSynced);
    CHECK(loadedChild->keys[1].keyType.floatDefault == 2.5f);
    CHECK(loadedChild->keys[2].keyType.nameDefault == hello);
    const BlackboardEntry& text = loadedChild->keys[3];
    CHECK(text.keyType.stringDefault.View() == StringView("Words"));
#if ROCKS_WITH_EDITOR_DATA
    CHECK(text.entryDescription.View() == StringView("Shown text"));
    CHECK(text.entryCategory == Intern(env, "Debug"));
#endif
    CHECK(loadedChild->keys[4].keyType.baseClass == GeneratedType<Actor>::Id());
    CHECK(loadedChild->keys[5].keyType.classDefault == GeneratedType<Actor>::Id());
    const asset_fixture::ComboPoint* point = PointDefault(loadedChild->keys[6].keyType);
    REQUIRE(point != nullptr);
    CHECK(point->x == 4 && point->label.View() == StringView("Gate"));
    CHECK(loadedChild->keys[7].keyType.structDefault.IsEmpty());

    CHECK(ResaveSame(env, saved[0], loaded.packages[0]));
    CHECK(ResaveSame(env, saved[1], loaded.packages[1]));

    // 로드한 에셋의 사본이 원본 사본과 같다.
    auto original =
        BuildBlackboardLayout(*env.source, env.source->OwnerAccess(), child, env.allocator);
    auto reloaded = BuildBlackboardLayout(*env.target, env.target->OwnerAccess(), loaded.assets[1],
                                          env.allocator);
    REQUIRE(original && reloaded);
    CHECK(original.Value()->NumKeys() == 12);
    CHECK(SameLayouts(*original.Value(), *reloaded.Value()));

#if ROCKS_WITH_EDITOR_DATA
    // 쿠킹 패키지에는 EditorOnly 필드가 없다(로드하면 빈 값).
    RootRef<Package> cookedPackage;
    const ObjectHandle cooked = MakeBoard(env, CookedBoard, PackageKind::Cooked, cookedPackage);
    REQUIRE(!cooked.IsNull());
    REQUIRE(AddKey(env, cooked, "Text", BlackboardKeyKind::String, [&](BlackboardEntry& entry) {
        return SetEditorText(env, entry, "Shown text", "Debug") &&
               entry.keyType.stringDefault.TryAssign("Words").IsOk();
    }));
    Array<uint8> cookedFile[1] = {asset_test::Write(
        env.allocator, *env.source, cookedPackage.Handle(), asset_test::CookedOptions())};
    REQUIRE(!cookedFile[0].IsEmpty());
    LoadedBoards cookedLoaded;
    REQUIRE(LoadBoards(env, Span<const Array<uint8>>(cookedFile, 1), PackageKind::Cooked,
                       cookedLoaded));
    const BlackboardData* cookedBoard =
        asset_test::Pointer<BlackboardData>(*env.target, cookedLoaded.assets[0]);
    REQUIRE(cookedBoard != nullptr && cookedBoard->keys.Size() == 1);
    CHECK(cookedBoard->keys[0].keyType.stringDefault.View() == StringView("Words"));
    CHECK(cookedBoard->keys[0].entryDescription.IsEmpty());
    CHECK(cookedBoard->keys[0].entryCategory.IsNone());
#endif
}

// 2.11.2절: 등록이 요청하고, 대기 중에는 Actor가 시작하지 않으며, 통지 뒤 사본(부모 사슬 key·Struct
// 기본값)이 들어가고 다음 프레임에 시작한다. 같은 에셋의 두 component는 사본 하나를 나눈다.
TEST(BlackboardAsset_DefaultAssetLoads) {
    asset_test::AssetEnv env;
    BoardScene scene(env);
    REQUIRE(scene.Start());
    {
        BoardWorld world;
        REQUIRE(world.Start(*scene.manager));
        ObjectHandle actor;
        ObjectHandle board;
        REQUIRE(world.Spawn(SceneChild, actor, board));
        CHECK(world.Pending(board));
        auto waiting = world.On(board, [](BlackboardComponent& bb) noexcept {
            return bb.IsDefaultBlackboardLoadPending() && !bb.HasValidAsset();
        });
        CHECK(waiting && waiting.Value());
        REQUIRE(world.engine->RunFrame());
        REQUIRE(world.engine->RunFrame());
        CHECK(!world.Playing(actor));

        REQUIRE(scene.Settle());
        CHECK(!world.Pending(board));
        REQUIRE(world.On(board, [&](BlackboardComponent& bb) noexcept {
            CHECK(bb.HasValidAsset() && !bb.IsDefaultBlackboardLoadPending());
            CHECK(bb.NumKeys() == SceneParentKeys + SceneChildKeys);
            CHECK(bb.GetValueAsInt(scene.N("Count")) == SceneCount);
            const asset_fixture::ComboPoint* point =
                bb.GetValueAsStruct<asset_fixture::ComboPoint>(scene.N("Point"));
            REQUIRE(point != nullptr);
            CHECK(point->x == ScenePointX && point->label.View() == StringView("Gate"));
        }));
        REQUIRE(world.engine->RunFrame());
        CHECK(world.Playing(actor));

        // 같은 에셋의 두 번째 component는 같은 사본을 받는다.
        ObjectHandle secondActor;
        ObjectHandle second;
        REQUIRE(world.Spawn(SceneChild, secondActor, second));
        REQUIRE(scene.Settle());
        const SharedPtr<const BlackboardLayout> first = world.LayoutOf(board);
        REQUIRE(first);
        CHECK(world.LayoutOf(second).Get() == first.Get());
        CHECK(world.Loader()->Stats().held == 2 && world.Loader()->Stats().pending == 0);
    }
}

// 2.11.2절 경계: 등록 전 초기화면 요청하지 않는다(Info). 대기 중 초기화면 늦은 사본을
// 무시한다(Info). 없는 id·하위 경로는 Warning이고 대기가 없다. 등록 해제 뒤 통지는 무동작이다.
TEST(BlackboardAsset_DefaultAssetEdgeCases) {
    BoardLogs logs;
    LogInstallScope installed(logs.logs);
    asset_test::AssetEnv env;
    BoardScene scene(env);
    REQUIRE(scene.Start());
    {
        BoardWorld world;
        REQUIRE(world.Start(*scene.manager));
        ObjectHandle spareActor;
        ObjectHandle spare;
        REQUIRE(world.Spawn(SceneSpare, spareActor, spare));
        REQUIRE(scene.Settle());
        const SharedPtr<const BlackboardLayout> spareLayout = world.LayoutOf(spare);
        REQUIRE(spareLayout && spareLayout->NumKeys() == 1);

        // 등록 전 InitializeBlackboard: 요청하지 않고 Info를 남긴다.
        const uint64 requestsBefore = world.Loader()->Stats().requests;
        ObjectHandle earlyActor;
        ObjectHandle early;
        REQUIRE(world.Spawn(SceneChild, StringView(), earlyActor, early,
                            [&](BlackboardComponent& bb) noexcept {
                                return bb.InitializeBlackboard(spareLayout).IsOk();
                            }));
        CHECK(!world.Pending(early) && world.Loader()->Stats().requests == requestsBefore);
        CHECK(logs.Count(LogLevel::Info, IgnoredDefaultTemplate) == 1);
        CHECK(world.LayoutOf(early).Get() == spareLayout.Get());

        // 대기 중 InitializeBlackboard: 늦게 온 기본 사본은 Info 뒤 무시한다.
        ObjectHandle lateActor;
        ObjectHandle late;
        REQUIRE(world.Spawn(SceneChild, lateActor, late));
        CHECK(world.Pending(late));
        REQUIRE(world.On(late, [&](BlackboardComponent& bb) noexcept {
            CHECK(bb.InitializeBlackboard(spareLayout));
        }));
        REQUIRE(scene.Settle());
        CHECK(logs.Count(LogLevel::Info, IgnoredDefaultTemplate) == 2);
        CHECK(world.LayoutOf(late).Get() == spareLayout.Get());

        // 없는 id와 하위 경로: Warning, 대기 없음, 다음 프레임 시작.
        ObjectHandle missingActor;
        ObjectHandle missing;
        REQUIRE(world.Spawn(SceneMissing, missingActor, missing));
        CHECK(!world.Pending(missing));
        CHECK(logs.Count(LogLevel::Warning, RequestFailedTemplate) == 1);
        ObjectHandle innerActor;
        ObjectHandle inner;
        REQUIRE(world.Spawn(SceneChild, "Inner", innerActor, inner,
                            [](BlackboardComponent&) noexcept { return true; }));
        CHECK(!world.Pending(inner));
        CHECK(logs.Count(LogLevel::Warning, SubObjectTemplate) == 1);
        REQUIRE(world.engine->RunFrame());
        CHECK(world.Playing(missingActor) && world.Playing(innerActor));
        CHECK(!world.LayoutOf(missing) && !world.LayoutOf(inner));

        // 대기 중 파괴: slot을 놓고 늦은 통지는 버려진다.
        ObjectHandle goneActor;
        ObjectHandle gone;
        REQUIRE(world.Spawn(SceneChild, goneActor, gone));
        CHECK(world.Pending(gone));
        REQUIRE(world.Current().DestroyActor(goneActor));
        REQUIRE(world.engine->RunFrame());
        CHECK(world.Loader()->Stats().pending == 0);
        const uint64 staleBefore = world.Loader()->Stats().staleNotices;
        REQUIRE(scene.Settle());
        CHECK(world.Loader()->Stats().staleNotices > staleBefore);
        CHECK(world.Loader()->Stats().pending == 0);
    }
}

} // namespace ai_blackboard_asset_tests_file

} // namespace rocks::test
