#include <AssetRuntime/Tests/AssetTestSupport.h>

#include <Ai/AiModule.h>
#include <Ai/AiSystem.h>
#include <Ai/AiTypes.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <Ai/Blackboard/BlackboardData.generated.h>
#include <Ai/Blackboard/BlackboardData.h>
#include <Ai/Blackboard/BlackboardKeySelector.h>
#include <Ai/Blackboard/BlackboardLayout.h>
#include <Ai/Blackboard/BlackboardTypes.generated.h>
#include <AssetTestFixtures/CombinationAssets.generated.h>
#include <AssetTestFixtures/CombinationAssets.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Engine/Engine.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/BrainComponent.generated.h>
#include <Gameplay/Ai/BrainComponent.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <string.h>

// blackboard 시험이다(Docs/Design/AiRuntime 2.10절, CR31 AI1a): 실행 사본(부모 사슬·거부), 종류별
// 기본값·지우기·시험·설명, 쓰기 결과와 관찰자, 비교·복사, World 객체 값, 동기 key, 재초기화, key
// 선택자, SelfActor key. AI1b: Struct key(2.11.1절 — fixture struct ComboPoint·ComboChecked).
namespace rocks::test {

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
ModuleLoader& ProcessModules() noexcept;

namespace ai_blackboard_tests_file {

namespace {

constexpr uint64 TestIdHigh = 0x4149424c; // "AIBL"
constexpr double FrameSeconds = 1.0 / 60.0;
constexpr double Tolerance = 1.0e-6;
constexpr uint32 DeepChainLength = MaxBlackboardParentDepth + 1;

uint64 nextContext = 1;

bool Near(double value, double expected, double tolerance = Tolerance) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

// --- 로그 기록 ---

class TemplateCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 64;
    static constexpr usize TextBytes = 160;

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
struct CapturedLogs {
    CapturedLogs() noexcept : logs(allocator, MakeConfig()) {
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
    TemplateCapture capture;
    LogSystem logs;
};

constexpr const char* RejectedTemplate = "Blackboard asset ({Asset}) has errors and can't be used!";
constexpr const char* DuplicateTemplate =
    "Blackboard asset ({Asset}) has duplicated key ({Key}) in parent chain!";
constexpr const char* CycleTemplate = "Blackboard asset ({Asset}) has a cycle in its parent chain";
constexpr const char* DepthTemplate =
    "Blackboard asset ({Asset}) has more than {Limit} assets in its parent chain";
constexpr const char* SelectorTemplate =
    "Failed to find key '{Key}' in BB asset {Asset}. BB Key Selector will be set to 'Invalid'";

// --- 에셋 ---

// 패키지 없는 에셋 Registry다(blackboard 에셋을 코드로 만든다). pool은 Registry보다 오래 산다.
struct AssetEnv {
    // layouts는 사본 allocator다(component가 쥔 사본이 이 Registry보다 오래 살 수 있으면 더 오래
    // 사는 allocator를 준다 — 없으면 이 환경의 allocator).
    explicit AssetEnv(NamePool& pool, Allocator* layouts = nullptr) noexcept
        : layoutAllocator(layouts ? layouts : &allocator), names(pool), types(allocator),
          registration(types, allocator),
          registered(RegisterAiTypes(registration).IsOk() &&
                     asset_test::RegisterAssetTestTypes(registration).IsOk()),
          objects(allocator, types, Guid{TestIdHigh, nextContext++}, Options(pool)),
          access(objects.OwnerAccess()), roots(allocator) {
    }

    static RegistryOptions Options(NamePool& pool) noexcept {
        RegistryOptions options;
        options.names = &pool;
        return options;
    }

    Name N(StringView text) noexcept {
        auto interned = names.TryIntern(text);
        return interned ? interned.Value() : Name{};
    }

    // keys 종류의 key(이름 순서대로)를 가진 blackboard를 만든다. 이름은 name, 부모는 parent다.
    ObjectHandle Make(StringView name, ObjectHandle parent,
                      std::initializer_list<const char*> keyNames,
                      std::initializer_list<BlackboardKeyKind> kinds) noexcept {
        auto made = objects.NewObject<BlackboardData>(access, TypeIdOf<BlackboardData>(),
                                                      ObjectHandle{}, name);
        if (!made) {
            return {};
        }

        const ObjectHandle handle = made.Value().Handle();
        if (!roots.TryPushBack(Move(made.Value()))) {
            return {};
        }

        const bool edited = Edit(handle, [&](BlackboardData& data) noexcept {
            if (!parent.IsNull()) {
                (void)objects.SetReference(access, handle, data.parent, parent);
            }

            const BlackboardKeyKind* kind = kinds.begin();
            for (const char* keyName : keyNames) {
                auto added = data.keys.TryEmplaceBack(allocator);
                if (!added) {
                    return;
                }

                added.Value()->entryName = N(keyName);
                added.Value()->keyType.kind = *kind++;
            }
        });
        return edited ? handle : ObjectHandle{};
    }

    template <class Function>
    bool Edit(ObjectHandle handle, Function&& function) noexcept {
        auto writable = objects.ResolveForWrite<BlackboardData>(access, handle);
        if (!writable) {
            return false;
        }

        auto data = writable.Value().Get();
        if (!data) {
            return false;
        }

        function(*data.Value());
        return true;
    }

    // index번 key 설정을 바꾼다.
    template <class Function>
    bool EditKey(ObjectHandle handle, usize index, Function&& function) noexcept {
        return Edit(handle, [&](BlackboardData& data) noexcept {
            if (index < data.keys.Size()) {
                function(data.keys[index]);
            }
        });
    }

    Result<SharedPtr<const BlackboardLayout>> Build(ObjectHandle blackboard) noexcept {
        return BuildBlackboardLayout(objects, access, blackboard, *layoutAllocator);
    }

    SharedPtr<const BlackboardLayout> Layout(ObjectHandle blackboard) noexcept {
        auto built = Build(blackboard);
        return built ? Move(built.Value()) : SharedPtr<const BlackboardLayout>();
    }

    SystemAllocator allocator;
    Allocator* layoutAllocator = nullptr;
    NamePool& names;
    TypeRegistry types;
    ModuleRegistration registration;
    bool registered = false;
    ObjectRegistry objects;
    ObjectAccessContext access;
    Array<RootRef<BlackboardData>> roots;
};

// 시험 전용 이름 pool이다(World 없는 시험).
struct OwnNames {
    OwnNames() noexcept : pool(allocator) {
        if (!pool.Initialize()) {
            platform::Fatal("Name pool did not start");
        }
    }

    ~OwnNames() {
        (void)pool.Shutdown();
    }

    SystemAllocator allocator;
    NamePool pool;
};

// --- World ---

// 판단 기록 없는 brain이다(동기 판단의 AI 주인 찾기).
class TestBrain final : public BrainComponent {
    ROCKS_NATIVE_TYPE(TestBrain, BrainComponent, 0x2b7e41c9a05d3f68ull, 0x9c13e8f47a26b05dull)

public:
    explicit TestBrain(Allocator& allocator) noexcept : BrainComponent(allocator) {
    }
};

// blackboard 동기를 거절하는 AI Controller다(ShouldSyncBlackboardWith 거짓).
class LonerAi final : public AiController {
    ROCKS_NATIVE_TYPE(LonerAi, AiController, 0x6d0f93b2e1c47a85ull, 0x47ae2c95d81f6b30ull)

public:
    explicit LonerAi(Allocator& allocator) noexcept : AiController(allocator) {
    }

    bool ShouldSyncBlackboardWith(const AiBlackboardBase& otherBlackboard) const noexcept override {
        (void)otherBlackboard;
        return false;
    }
};

template <class T>
Result<void> RegisterOne(TypeRegistry& types) noexcept {
    auto registered = RegisterNativeClass<T>(types);
    return registered ? Result<void>::Success() : Result<void>::Failure(registered.Error());
}

Result<void> RegisterTestTypes(TypeRegistry& types) noexcept {
    Result<void> registered = RegisterOne<TestBrain>(types);
    if (registered) {
        registered = RegisterOne<LonerAi>(types);
    }

    return registered;
}

struct Fixture {
    explicit Fixture(bool withAiSystem = true) noexcept {
        game.timeStep = {FrameSeconds, 0.25, 8};
        game.defaultMap.name = "Field";
        if (withAiSystem) {
            subsystems[0] = AiSystem::Type();
            game.worldSubsystems = Span<const WorldSubsystemType>(subsystems, 1);
        }

        config.modules = &test::ProcessModules();
        config.fixedFrameDeltaSeconds = FrameSeconds;
        config.registerTypes = &RegisterTestTypes;
    }

    Result<void> Start() noexcept {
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
        auto initialized = engine->Initialize(config);
        if (!initialized) {
            return initialized;
        }

        auto madeAssets = UniquePtr<AssetEnv>::TryMake(allocator, engine->Names(), &allocator);
        if (!madeAssets) {
            return Result<void>::Failure(madeAssets.Error());
        }

        assets = Move(madeAssets.Value());
        return assets->registered ? Result<void>::Success()
                                  : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ~Fixture() {
        // 에셋 Registry는 엔진 이름 pool을 빌리므로 엔진보다 먼저 닫는다.
        assets.Reset();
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

    // 새 Actor에 BlackboardComponent를 붙인다(withBrain이면 brain을 먼저 붙인다).
    ObjectHandle AddBlackboard(ObjectHandle actor, bool withBrain = false) noexcept {
        World& world = Current();
        if (withBrain && !world.AddComponent<TestBrain>(actor)) {
            return {};
        }

        auto added = world.AddComponent<BlackboardComponent>(actor);
        return added ? added.Value() : ObjectHandle{};
    }

    ObjectHandle SpawnBlackboard() noexcept {
        auto actor = Current().SpawnActor<Actor>();
        return actor ? AddBlackboard(actor.Value()) : ObjectHandle{};
    }

    template <class Function>
    auto On(ObjectHandle blackboard, Function&& function) noexcept {
        return Current().With<BlackboardComponent>(blackboard, Forward<Function>(function));
    }

    Result<void> Initialize(ObjectHandle blackboard,
                            SharedPtr<const BlackboardLayout> layout) noexcept {
        return On(blackboard, [&](BlackboardComponent& value) noexcept {
            return value.InitializeBlackboard(Move(layout));
        });
    }

    SystemAllocator allocator;
    WorldSubsystemType subsystems[1];
    GameInstanceConfig game;
    EngineConfig config;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
    UniquePtr<AssetEnv> assets;
};

// 통지 수를 세는 관찰자다(result를 돌려준다).
BlackboardObserver CountingObserver(int32* counter,
                                    BlackboardNotificationResult result =
                                        BlackboardNotificationResult::ContinueObserving) noexcept {
    return BlackboardObserver::CreateLambda(
        [counter, result](const BlackboardComponent&, BlackboardKey) noexcept {
            ++*counter;
            return result;
        });
}

ObjectHandle SpawnMarker(World& world, const Vec3d& at, const Rotator<double>& rotation) noexcept {
    auto spawned = world.SpawnActor<Actor>(
        SpawnParams::At(Transform(rotation.ToQuaternion(), at, Vec3d::One())));
    if (!spawned) {
        return {};
    }

    auto root = world.AddComponent<SceneComponent>(spawned.Value());
    if (!root) {
        return {};
    }

    (void)world.With<Actor>(spawned.Value(), [&](Actor& actor) noexcept {
        (void)actor.SetRootComponent(root.Value());
    });
    (void)world.With<SceneComponent>(root.Value(), [&](SceneComponent& scene) noexcept {
        (void)scene.SetRelativeLocation(at);
        (void)scene.SetRelativeRotation(rotation.ToQuaternion());
    });
    return spawned.Value();
}

} // namespace

// 2.4절: 부모 key가 먼저 번호를 받고, 자식에서 부모 key를 찾고(대소문자 무시), 없는 이름·None은
// 무효다. 사슬·관련성 판단.
TEST(Blackboard_KeyIdsFollowParentChain) {
    OwnNames names;
    AssetEnv env(names.pool);
    REQUIRE(env.registered);
    const ObjectHandle root = env.Make("Root", {}, {"Health", "Alert"},
                                       {BlackboardKeyKind::Int, BlackboardKeyKind::Bool});
    const ObjectHandle child = env.Make("Child", root, {"Speed"}, {BlackboardKeyKind::Float});
    const ObjectHandle other = env.Make("Other", {}, {"Speed"}, {BlackboardKeyKind::Float});
    REQUIRE(!root.IsNull() && !child.IsNull() && !other.IsNull());

    auto childLayout = env.Layout(child);
    auto rootLayout = env.Layout(root);
    auto otherLayout = env.Layout(other);
    REQUIRE(childLayout && rootLayout && otherLayout);
    const BlackboardLayout& layout = *childLayout;
    CHECK(layout.NumKeys() == 3);
    CHECK(layout.KeyId(env.N("Health")) == 0);
    CHECK(layout.KeyId(env.N("Alert")) == 1);
    CHECK(layout.KeyId(env.N("Speed")) == 2);
    CHECK(layout.KeyId(env.N("health")) == 0);
    CHECK(layout.KeyId(env.N("Missing")) == InvalidBlackboardKey);
    CHECK(layout.KeyId(Name{}) == InvalidBlackboardKey);
    CHECK(layout.KeyName(2) == env.N("Speed"));
    CHECK(layout.KeyType(0)->kind == BlackboardKeyKind::Int);
    CHECK(layout.KeyType(3) == nullptr);
    CHECK(!layout.HasSynchronizedKeys());
    CHECK(layout.ValueBytes() >= sizeof(int32) + sizeof(float) + sizeof(bool));

    CHECK(layout.Asset() == child);
    CHECK(layout.ChainLength() == 2);
    CHECK(layout.ChainAsset(0) == child && layout.ChainAsset(1) == root);
    CHECK(layout.ChainFirstKey(0) == 2 && layout.ChainKeyCount(0) == 1);
    CHECK(layout.ChainFirstKey(1) == 0 && layout.ChainKeyCount(1) == 2);
    CHECK(layout.IsChildOf(root) && !layout.IsChildOf(child));
    CHECK(layout.IsRelatedTo(*rootLayout) && rootLayout->IsRelatedTo(layout));
    CHECK(!layout.IsRelatedTo(*otherLayout));
    CHECK(layout.AssetName() == StringView("Child"));

    // 값 자리는 겹치지 않고 정렬에 맞는다.
    for (BlackboardKey key = 0; key < layout.NumKeys(); ++key) {
        CHECK(layout.ValueOffset(key) < layout.ValueBytes());
    }

    CHECK(layout.ValueOffset(0) % alignof(int32) == 0);
    CHECK(layout.ValueOffset(2) % alignof(float) == 0);
    CHECK(layout.ValueOffset(0) != layout.ValueOffset(2));
}

// 2.4절: 부모 사슬 중복 이름·순환·깊이 초과·null 에셋이 사본 만들기 오류다.
TEST(Blackboard_InvalidAssetsRejected) {
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    OwnNames names;
    AssetEnv env(names.pool);
    REQUIRE(env.registered);

    const ObjectHandle root = env.Make("Root", {}, {"Target"}, {BlackboardKeyKind::Object});
    const ObjectHandle duplicate = env.Make("Dup", root, {"target"}, {BlackboardKeyKind::Int});
    auto built = env.Build(duplicate);
    CHECK(!built && built.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, DuplicateTemplate) == 1);

    const ObjectHandle first = env.Make("First", {}, {"A"}, {BlackboardKeyKind::Int});
    const ObjectHandle second = env.Make("Second", first, {"B"}, {BlackboardKeyKind::Int});
    REQUIRE(env.Edit(first, [&](BlackboardData& data) noexcept {
        (void)env.objects.SetReference(env.access, first, data.parent, second);
    }));
    built = env.Build(second);
    CHECK(!built && built.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, CycleTemplate) == 1);

    ObjectHandle chain;
    for (uint32 index = 0; index < DeepChainLength; ++index) {
        chain = env.Make({}, chain, {}, {});
        REQUIRE(!chain.IsNull());
    }

    built = env.Build(chain);
    CHECK(!built && built.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, DepthTemplate) == 1);

    // struct 없는 Struct key는 받는다(UE — 값 크기 0, 2.11.1절).
    const ObjectHandle withStruct =
        env.Make("Structs", {}, {"Payload"}, {BlackboardKeyKind::Struct});
    built = env.Build(withStruct);
    REQUIRE(built);
    CHECK(built.Value()->KeyType(0)->StructType() == TypeId{});
    CHECK(built.Value()->ValueBytes() == 0);

    built = env.Build(ObjectHandle{});
    CHECK(!built && built.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, RejectedTemplate) == 3);

    // 부모 사슬이 맞으면 같은 에셋들이 사본을 만든다.
    CHECK(env.Build(root));
}

// 2.2절 표: 종류마다 기본값, Clear 값, IsEmpty(지우기 통지로 본다), Vector·Rotator useDefaultValue.
TEST(Blackboard_DefaultsClearAndEmpty) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    AssetEnv& env = *fixture.assets;
    const ObjectHandle asset =
        env.Make("Defaults", {},
                 {"Flag", "Count", "Ratio", "Mode", "Label", "Text", "Spot", "NoSpot", "Facing",
                  "NoFacing", "Target", "Kind"},
                 {BlackboardKeyKind::Bool, BlackboardKeyKind::Int, BlackboardKeyKind::Float,
                  BlackboardKeyKind::Enum, BlackboardKeyKind::Name, BlackboardKeyKind::String,
                  BlackboardKeyKind::Vector, BlackboardKeyKind::Vector, BlackboardKeyKind::Rotator,
                  BlackboardKeyKind::Rotator, BlackboardKeyKind::Object, BlackboardKeyKind::Class});
    REQUIRE(!asset.IsNull());
    const Name hello = env.N("Hello");
    REQUIRE(env.Edit(asset, [&](BlackboardData& data) noexcept {
        data.keys[0].keyType.boolDefault = true;
        data.keys[1].keyType.intDefault = 7;
        data.keys[2].keyType.floatDefault = 2.5f;
        data.keys[3].keyType.enumDefault = 3;
        data.keys[4].keyType.nameDefault = hello;
        (void)data.keys[5].keyType.stringDefault.TryAssign("Words");
        data.keys[6].keyType.useDefaultValue = true;
        data.keys[6].keyType.vectorDefault = Vec3d(1.0, 2.0, 3.0);
        data.keys[7].keyType.vectorDefault = Vec3d(9.0, 9.0, 9.0);
        data.keys[8].keyType.useDefaultValue = true;
        data.keys[8].keyType.rotatorDefault = Rotator<double>(10.0, 20.0, 30.0);
        data.keys[11].keyType.classDefault = TypeIdOf<Actor>();
    }));

    const ObjectHandle blackboard = fixture.SpawnBlackboard();
    REQUIRE(!blackboard.IsNull());
    REQUIRE(fixture.Initialize(blackboard, env.Layout(asset)));
    auto checked = fixture.On(blackboard, [&](BlackboardComponent& bb) noexcept {
        CHECK(bb.HasValidAsset() && bb.NumKeys() == 12);
        CHECK(bb.GetValueAsBool(BlackboardKey(0)));
        CHECK(bb.GetValueAsInt(BlackboardKey(1)) == 7);
        CHECK(bb.GetValueAsFloat(BlackboardKey(2)) == 2.5f);
        CHECK(bb.GetValueAsEnum(BlackboardKey(3)) == 3);
        CHECK(bb.GetValueAsName(BlackboardKey(4)) == hello);
        CHECK(bb.GetValueAsString(BlackboardKey(5)) == StringView("Words"));
        CHECK(bb.GetValueAsVector(BlackboardKey(6)) == Vec3d(1.0, 2.0, 3.0));
        CHECK(bb.GetValueAsVector(BlackboardKey(7)) == AiInvalidLocation);
        CHECK(bb.IsVectorValueSet(BlackboardKey(6)) && !bb.IsVectorValueSet(BlackboardKey(7)));
        CHECK(bb.GetValueAsRotator(BlackboardKey(8)) == Rotator<double>(10.0, 20.0, 30.0));
        CHECK(bb.GetValueAsRotator(BlackboardKey(9)) == AiInvalidRotation);
        CHECK(bb.GetValueAsObject(BlackboardKey(10)).IsNull());
        CHECK(bb.GetValueAsClass(BlackboardKey(11)) == TypeIdOf<Actor>());
        // Name판 읽기와 종류 다른 읽기(무효 값).
        CHECK(bb.GetValueAsInt(env.N("Count")) == 7);
        CHECK(bb.GetValueAsInt(BlackboardKey(0)) == 0);
        CHECK(bb.GetValueAsVector(BlackboardKey(1)) == AiInvalidLocation);
        CHECK(bb.GetValueAsString(env.N("Missing")).IsEmpty());

        int32 notified[12] = {};
        for (BlackboardKey key = 0; key < 12; ++key) {
            CHECK(bb.RegisterObserver(key, nullptr, CountingObserver(&notified[key])));
        }

        // 비어 있지 않은 값만 지우며 통지한다(UE ClearValue — IsEmpty).
        for (BlackboardKey key = 0; key < 12; ++key) {
            bb.ClearValue(key);
        }

        const int32 expected[12] = {1, 1, 1, 1, 1, 1, 1, 0, 1, 0, 0, 1};
        for (BlackboardKey key = 0; key < 12; ++key) {
            CHECK(notified[key] == expected[key]);
        }

        CHECK(!bb.GetValueAsBool(BlackboardKey(0)));
        CHECK(bb.GetValueAsInt(BlackboardKey(1)) == 0);
        CHECK(bb.GetValueAsFloat(BlackboardKey(2)) == 0.0f);
        CHECK(bb.GetValueAsEnum(BlackboardKey(3)) == 0);
        CHECK(bb.GetValueAsName(BlackboardKey(4)).IsNone());
        CHECK(bb.GetValueAsString(BlackboardKey(5)).IsEmpty());
        CHECK(bb.GetValueAsVector(BlackboardKey(6)) == AiInvalidLocation);
        CHECK(bb.GetValueAsRotator(BlackboardKey(8)) == AiInvalidRotation);
        CHECK(bb.GetValueAsClass(BlackboardKey(11)) == Guid{});

        // 두 번째 지우기는 빈 값이라 통지하지 않는다. -0은 비지 않다(UE memzero 검사).
        for (BlackboardKey key = 0; key < 12; ++key) {
            bb.ClearValue(key);
        }

        CHECK(notified[1] == 1 && notified[5] == 1);
        CHECK(bb.SetValueAsFloat(BlackboardKey(2), -0.0f));
        CHECK(notified[2] == 1); // -0 == 0이라 바뀜이 아니다
        bb.ClearValue(BlackboardKey(2));
        CHECK(notified[2] == 2);
    });
    CHECK(checked);
}

// 2.5절: 종류 다름 TypeMismatch, 없는 key·에셋 없음 NotFound, 바뀐 값만 통지.
TEST(Blackboard_SetValueResultsAndNotify) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    AssetEnv& env = *fixture.assets;
    const ObjectHandle asset =
        env.Make("Writes", {}, {"Flag", "Count", "Text"},
                 {BlackboardKeyKind::Bool, BlackboardKeyKind::Int, BlackboardKeyKind::String});
    const ObjectHandle blackboard = fixture.SpawnBlackboard();
    REQUIRE(!blackboard.IsNull());
    auto empty = fixture.On(blackboard, [](BlackboardComponent& bb) noexcept {
        auto written = bb.SetValueAsInt(BlackboardKey(0), 1);
        CHECK(!written && written.Error() == ErrorCode::NotFound);
        CHECK(!bb.HasValidAsset() && bb.KeyType(0) == nullptr);
    });
    CHECK(empty);
    CHECK(!fixture.Initialize(blackboard, SharedPtr<const BlackboardLayout>()));
    REQUIRE(fixture.Initialize(blackboard, env.Layout(asset)));

    const Name count = env.N("Count");
    auto checked = fixture.On(blackboard, [&](BlackboardComponent& bb) noexcept {
        int32 flagCalls = 0;
        int32 countCalls = 0;
        int32 textCalls = 0;
        CHECK(bb.RegisterObserver(0, nullptr, CountingObserver(&flagCalls)));
        CHECK(bb.RegisterObserver(1, nullptr, CountingObserver(&countCalls)));
        CHECK(bb.RegisterObserver(2, nullptr, CountingObserver(&textCalls)));
        auto missing = bb.RegisterObserver(9, nullptr, CountingObserver(&flagCalls));
        CHECK(!missing && missing.Error() == ErrorCode::NotFound);
        auto unbound = bb.RegisterObserver(0, nullptr, BlackboardObserver());
        CHECK(!unbound && unbound.Error() == ErrorCode::InvalidArgument);

        auto mismatch = bb.SetValueAsInt(BlackboardKey(0), 1);
        CHECK(!mismatch && mismatch.Error() == ErrorCode::TypeMismatch);
        auto unknown = bb.SetValueAsInt(BlackboardKey(7), 1);
        CHECK(!unknown && unknown.Error() == ErrorCode::NotFound);
        auto unnamed = bb.SetValueAsInt(env.N("Missing"), 1);
        CHECK(!unnamed && unnamed.Error() == ErrorCode::NotFound);

        CHECK(bb.SetValueAsBool(BlackboardKey(0), false)); // 같은 값
        CHECK(flagCalls == 0);
        CHECK(bb.SetValueAsBool(BlackboardKey(0), true));
        CHECK(flagCalls == 1);
        CHECK(bb.SetValueAsInt(count, 4));
        CHECK(bb.SetValueAsInt(count, 4));
        CHECK(countCalls == 1 && bb.GetValueAsInt(count) == 4);
        CHECK(bb.SetValueAsString(BlackboardKey(2), "Text"));
        CHECK(bb.SetValueAsString(BlackboardKey(2), "Text"));
        CHECK(textCalls == 1);
        // String 바뀜은 byte 비교다(대소문자 구분).
        CHECK(bb.SetValueAsString(BlackboardKey(2), "text"));
        CHECK(textCalls == 2 && bb.GetValueAsString(BlackboardKey(2)) == StringView("text"));
    });
    CHECK(checked);
}

// 2.5절 관찰자: RemoveObserver 반환, 통지 중 해제, owner 단위 해제, 멈춤 중 대기(한 번)와 재개.
TEST(Blackboard_ObserverRemovalAndPause) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    AssetEnv& env = *fixture.assets;
    const ObjectHandle asset = env.Make("Observers", {}, {"Count", "Other"},
                                        {BlackboardKeyKind::Int, BlackboardKeyKind::Int});
    const ObjectHandle blackboard = fixture.SpawnBlackboard();
    REQUIRE(fixture.Initialize(blackboard, env.Layout(asset)));
    auto checked = fixture.On(blackboard, [&](BlackboardComponent& bb) noexcept {
        int32 once = 0;
        int32 steady = 0;
        int32 victim = 0;
        int32 ownerCalls = 0;
        int32 other = 0;
        const int32 ownerTag = 0;

        CHECK(bb.RegisterObserver(
            0, nullptr, CountingObserver(&once, BlackboardNotificationResult::RemoveObserver)));
        // 앞 관찰자가 뒤 관찰자를 통지 중에 푼다(표시만 하고 건너뛴다).
        BlackboardObserverHandle victimHandle = InvalidBlackboardObserverHandle;
        BlackboardComponent* self = &bb;
        CHECK(bb.RegisterObserver(
            0, nullptr,
            BlackboardObserver::CreateLambda(
                [&steady, &victimHandle, self](const BlackboardComponent&, BlackboardKey) noexcept {
                    ++steady;
                    self->UnregisterObserver(0, victimHandle);
                    return BlackboardNotificationResult::ContinueObserving;
                })));
        auto victimRegistered = bb.RegisterObserver(0, nullptr, CountingObserver(&victim));
        REQUIRE(victimRegistered);
        victimHandle = victimRegistered.Value();
        CHECK(bb.RegisterObserver(0, &ownerTag, CountingObserver(&ownerCalls)));
        CHECK(bb.RegisterObserver(1, &ownerTag, CountingObserver(&ownerCalls)));
        CHECK(bb.RegisterObserver(1, nullptr, CountingObserver(&other)));

        CHECK(bb.SetValueAsInt(BlackboardKey(0), 1));
        CHECK(once == 1 && steady == 1 && victim == 0 && ownerCalls == 1);
        CHECK(bb.SetValueAsInt(BlackboardKey(0), 2));
        CHECK(once == 1 && steady == 2 && victim == 0 && ownerCalls == 2);

        bb.UnregisterObserversFrom(&ownerTag);
        CHECK(bb.SetValueAsInt(BlackboardKey(0), 3));
        CHECK(bb.SetValueAsInt(BlackboardKey(1), 3));
        CHECK(ownerCalls == 2 && steady == 3 && other == 1);

        // 멈춤 중 여러 번 바뀐 key는 한 번만 쌓인다.
        bb.PauseObserverNotifications();
        CHECK(bb.SetValueAsInt(BlackboardKey(1), 4));
        CHECK(bb.SetValueAsInt(BlackboardKey(1), 5));
        CHECK(other == 1);
        bb.ResumeObserverNotifications(true);
        CHECK(other == 2 && !bb.AreObserverNotificationsPaused());

        bb.PauseObserverNotifications();
        CHECK(bb.SetValueAsInt(BlackboardKey(1), 6));
        bb.ResumeObserverNotifications(false);
        CHECK(other == 2);
        CHECK(bb.SetValueAsInt(BlackboardKey(1), 7));
        CHECK(other == 3);
    });
    CHECK(checked);
}

// 2.2절: Basic·Arithmetic·Text 시험(대소문자 무시 포함)과 설명 문자열.
TEST(Blackboard_KeyTests) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    AssetEnv& env = *fixture.assets;
    const ObjectHandle asset = env.Make(
        "Tests", {},
        {"Flag", "Count", "Ratio", "Mode", "Label", "Text", "Spot", "Facing", "Kind", "Plain"},
        {BlackboardKeyKind::Bool, BlackboardKeyKind::Int, BlackboardKeyKind::Float,
         BlackboardKeyKind::Enum, BlackboardKeyKind::Name, BlackboardKeyKind::String,
         BlackboardKeyKind::Vector, BlackboardKeyKind::Rotator, BlackboardKeyKind::Class,
         BlackboardKeyKind::Enum});
    REQUIRE(env.Edit(asset, [&](BlackboardData& data) noexcept {
        data.keys[3].keyType.enumType = TypeIdOf<BasicKeyOperation>();
        data.keys[8].keyType.baseClass = TypeIdOf<Pawn>();
    }));
    const ObjectHandle blackboard = fixture.SpawnBlackboard();
    REQUIRE(fixture.Initialize(blackboard, env.Layout(asset)));
    const Name label = env.N("Guard_Post");
    auto checked = fixture.On(blackboard, [&](BlackboardComponent& bb) noexcept {
        CHECK(bb.SetValueAsBool(BlackboardKey(0), true));
        CHECK(bb.SetValueAsInt(BlackboardKey(1), 7));
        CHECK(bb.SetValueAsFloat(BlackboardKey(2), 2.5f));
        CHECK(bb.SetValueAsEnum(BlackboardKey(3), 1));
        CHECK(bb.SetValueAsName(BlackboardKey(4), label));
        CHECK(bb.SetValueAsString(BlackboardKey(5), "Patrol Route"));
        CHECK(bb.SetValueAsVector(BlackboardKey(6), Vec3d(1.0, 2.0, 3.0)));
        CHECK(bb.SetValueAsRotator(BlackboardKey(7), Rotator<double>(10.0, 20.0, 30.0)));

        CHECK(bb.KeyTestOperation(0) == BlackboardKeyOperation::Basic);
        CHECK(bb.KeyTestOperation(1) == BlackboardKeyOperation::Arithmetic);
        CHECK(bb.KeyTestOperation(4) == BlackboardKeyOperation::Text);
        CHECK(bb.TestBasicOperation(0, BasicKeyOperation::Set));
        CHECK(!bb.TestBasicOperation(0, BasicKeyOperation::NotSet));
        CHECK(bb.TestBasicOperation(6, BasicKeyOperation::Set));
        CHECK(bb.TestBasicOperation(7, BasicKeyOperation::Set));
        CHECK(bb.TestBasicOperation(8, BasicKeyOperation::NotSet));
        CHECK(!bb.TestBasicOperation(1, BasicKeyOperation::Set)); // Int는 Basic이 아니다

        CHECK(bb.TestArithmeticOperation(1, ArithmeticKeyOperation::Equal, 7, 0.0f));
        CHECK(bb.TestArithmeticOperation(1, ArithmeticKeyOperation::NotEqual, 6, 0.0f));
        CHECK(bb.TestArithmeticOperation(1, ArithmeticKeyOperation::Less, 8, 0.0f));
        CHECK(bb.TestArithmeticOperation(1, ArithmeticKeyOperation::LessOrEqual, 7, 0.0f));
        CHECK(bb.TestArithmeticOperation(1, ArithmeticKeyOperation::Greater, 6, 0.0f));
        CHECK(bb.TestArithmeticOperation(1, ArithmeticKeyOperation::GreaterOrEqual, 7, 0.0f));
        CHECK(!bb.TestArithmeticOperation(1, ArithmeticKeyOperation::Greater, 7, 0.0f));
        CHECK(bb.TestArithmeticOperation(2, ArithmeticKeyOperation::Equal, 0, 2.5f));
        CHECK(!bb.TestArithmeticOperation(2, ArithmeticKeyOperation::Equal, 0, 2.50001f));
        CHECK(bb.TestArithmeticOperation(3, ArithmeticKeyOperation::Equal, 1, 0.0f));
        CHECK(!bb.TestArithmeticOperation(0, ArithmeticKeyOperation::Equal, 1, 0.0f));

        CHECK(bb.TestTextOperation(4, TextKeyOperation::Equal, "guard_post"));
        CHECK(bb.TestTextOperation(4, TextKeyOperation::Contain, "POST"));
        CHECK(bb.TestTextOperation(4, TextKeyOperation::NotContain, "gate"));
        CHECK(bb.TestTextOperation(5, TextKeyOperation::Equal, "patrol route"));
        CHECK(bb.TestTextOperation(5, TextKeyOperation::NotEqual, "Patrol"));
        CHECK(bb.TestTextOperation(5, TextKeyOperation::Contain, "ROUTE"));
        CHECK(!bb.TestTextOperation(5, TextKeyOperation::NotContain, "rout"));
        CHECK(!bb.TestTextOperation(1, TextKeyOperation::Equal, "7"));

        String text(fixture.allocator);
        const auto describe = [&](BlackboardKey key, BlackboardDescription mode) noexcept {
            text.Clear();
            CHECK(bb.DescribeKeyValue(key, mode, text));
            return text.View();
        };
        CHECK(describe(0, BlackboardDescription::OnlyValue) == StringView("true"));
        CHECK(describe(1, BlackboardDescription::OnlyValue) == StringView("7"));
        CHECK(describe(2, BlackboardDescription::OnlyValue) == StringView("2.500000"));
        CHECK(describe(3, BlackboardDescription::OnlyValue) == StringView("NotSet"));
        CHECK(describe(9, BlackboardDescription::OnlyValue) == StringView("UNKNOWN!"));
        CHECK(describe(4, BlackboardDescription::OnlyValue) == StringView("Guard_Post"));
        CHECK(describe(5, BlackboardDescription::OnlyValue) == StringView("Patrol Route"));
        CHECK(describe(6, BlackboardDescription::OnlyValue) ==
              StringView("X=1.000 Y=2.000 Z=3.000"));
        CHECK(describe(7, BlackboardDescription::OnlyValue) ==
              StringView("P=10.000000 Y=20.000000 R=30.000000"));
        CHECK(describe(8, BlackboardDescription::OnlyValue) == StringView("None"));
        CHECK(describe(1, BlackboardDescription::KeyWithValue) == StringView("Count: 7"));
        CHECK(describe(1, BlackboardDescription::DetailedKeyWithValue) ==
              StringView("Count [Int]: 7"));
        CHECK(bb.SetValueAsClass(BlackboardKey(8), TypeIdOf<Pawn>()));
        CHECK(describe(8, BlackboardDescription::OnlyValue) == StringView("Pawn"));
        bb.ClearValue(BlackboardKey(6));
        CHECK(describe(6, BlackboardDescription::OnlyValue) == StringView("(invalid)"));

        text.Clear();
        CHECK(bb.DescribeArithmeticParam(1, 5, 0.0f, text) && text.View() == StringView("5"));
        text.Clear();
        CHECK(bb.DescribeArithmeticParam(2, 0, 1.5f, text) &&
              text.View() == StringView("1.500000"));
        text.Clear();
        CHECK(bb.DescribeArithmeticParam(3, 0, 0.0f, text) && text.View() == StringView("Set"));

        // 머리 줄, 대소문자 무시 정렬한 key 줄, Full이면 관찰 key 목록.
        text.Clear();
        CHECK(bb.DebugInfoString(BlackboardDescription::KeyWithValue, text));
        CHECK(text.View().StartsWith("Blackboard (asset: Tests)\n  Count: 7\n  Facing: "));
        int32 calls = 0;
        CHECK(bb.RegisterObserver(1, nullptr, CountingObserver(&calls)));
        CHECK(bb.RegisterObserver(1, nullptr, CountingObserver(&calls)));
        text.Clear();
        CHECK(bb.DebugInfoString(BlackboardDescription::Full, text));
        CHECK(text.View().EndsWith("Observed Keys:\n  Count\n"));
    });
    CHECK(checked);
}

// 2.5절: 순서 있는 비교·NotEqual, 종류 다른 비교·복사 거부, 복사는 통지 없음.
TEST(Blackboard_CompareAndCopy) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    AssetEnv& env = *fixture.assets;
    const ObjectHandle asset = env.Make(
        "Compare", {}, {"Low", "High", "RatioA", "RatioB", "FlagA", "FlagB", "TextA", "TextB"},
        {BlackboardKeyKind::Int, BlackboardKeyKind::Int, BlackboardKeyKind::Float,
         BlackboardKeyKind::Float, BlackboardKeyKind::Bool, BlackboardKeyKind::Bool,
         BlackboardKeyKind::String, BlackboardKeyKind::String});
    const ObjectHandle blackboard = fixture.SpawnBlackboard();
    REQUIRE(fixture.Initialize(blackboard, env.Layout(asset)));
    auto checked = fixture.On(blackboard, [&](BlackboardComponent& bb) noexcept {
        CHECK(bb.SetValueAsInt(BlackboardKey(0), 3));
        CHECK(bb.SetValueAsInt(BlackboardKey(1), 5));
        CHECK(bb.CompareKeyValues(0, 1) == BlackboardCompare::Less);
        CHECK(bb.CompareKeyValues(1, 0) == BlackboardCompare::Greater);
        CHECK(bb.CompareKeyValues(0, 0) == BlackboardCompare::Equal);
        CHECK(bb.SetValueAsFloat(BlackboardKey(2), 1.0f));
        CHECK(bb.SetValueAsFloat(BlackboardKey(3), 1.00005f));
        CHECK(bb.CompareKeyValues(2, 3) == BlackboardCompare::Equal);
        CHECK(bb.SetValueAsFloat(BlackboardKey(3), 0.5f));
        CHECK(bb.CompareKeyValues(2, 3) == BlackboardCompare::Greater);
        CHECK(bb.SetValueAsBool(BlackboardKey(4), true));
        CHECK(bb.CompareKeyValues(4, 5) == BlackboardCompare::NotEqual);
        CHECK(bb.CompareKeyValues(0, 4) == BlackboardCompare::NotEqual);
        CHECK(bb.CompareKeyValues(0, 99) == BlackboardCompare::NotEqual);

        int32 calls = 0;
        CHECK(bb.RegisterObserver(1, nullptr, CountingObserver(&calls)));
        CHECK(bb.RegisterObserver(7, nullptr, CountingObserver(&calls)));
        auto copied = bb.CopyKeyValue(0, 1);
        CHECK(copied && copied.Value());
        CHECK(bb.GetValueAsInt(BlackboardKey(1)) == 3 && calls == 0);
        auto rejected = bb.CopyKeyValue(0, 4);
        CHECK(rejected && !rejected.Value());
        auto unknown = bb.CopyKeyValue(0, 99);
        CHECK(unknown && !unknown.Value());
        CHECK(bb.SetValueAsString(BlackboardKey(6), "Source"));
        auto text = bb.CopyKeyValue(6, 7);
        CHECK(text && text.Value());
        CHECK(bb.GetValueAsString(BlackboardKey(7)) == StringView("Source") && calls == 0);
        CHECK(bb.CompareKeyValues(6, 7) == BlackboardCompare::Equal);
    });
    CHECK(checked);
}

// 2.2절 Object: Actor 위치·회전 뽑기, Actor가 죽으면 읽기 null·시험 NotSet·IsEmpty 거짓.
TEST(Blackboard_ObjectValuesFollowWorld) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    AssetEnv& env = *fixture.assets;
    const ObjectHandle asset = env.Make("Objects", {}, {"Target", "Spot"},
                                        {BlackboardKeyKind::Object, BlackboardKeyKind::Vector});
    World& world = fixture.Current();
    const ObjectHandle marker =
        SpawnMarker(world, Vec3d(100.0, 200.0, 300.0), Rotator<double>(0.0, 90.0, 0.0));
    REQUIRE(!marker.IsNull());
    const ObjectHandle blackboard = fixture.SpawnBlackboard();
    REQUIRE(fixture.Initialize(blackboard, env.Layout(asset)));
    int32 calls = 0;
    auto set = fixture.On(blackboard, [&](BlackboardComponent& bb) noexcept {
        CHECK(bb.RegisterObserver(0, nullptr, CountingObserver(&calls)));
        CHECK(bb.SetValueAsObject(BlackboardKey(0), marker));
        CHECK(calls == 1 && bb.GetValueAsObject(BlackboardKey(0)) == marker);
        CHECK(bb.TestBasicOperation(0, BasicKeyOperation::Set));
        Vec3d location;
        CHECK(bb.GetLocationFromEntry(0, location));
        CHECK(Near(location.x, 100.0) && Near(location.y, 200.0) && Near(location.z, 300.0));
        Rotator<double> rotation;
        CHECK(bb.GetRotationFromEntry(0, rotation));
        CHECK(Near(rotation.yaw, 90.0, 1.0e-4));
        // 무효 Vector는 위치를 주지 않는다.
        Vec3d untouched(7.0, 7.0, 7.0);
        CHECK(!bb.GetLocationFromEntry(1, untouched) && untouched == Vec3d(7.0, 7.0, 7.0));
        CHECK(bb.SetValueAsVector(BlackboardKey(1), Vec3d(4.0, 5.0, 6.0)));
        CHECK(bb.GetLocationFromEntry(1, untouched) && untouched == Vec3d(4.0, 5.0, 6.0));
    });
    REQUIRE(set);

    REQUIRE(world.DestroyActor(marker));
    auto dead = fixture.On(blackboard, [&](BlackboardComponent& bb) noexcept {
        CHECK(bb.GetValueAsObject(BlackboardKey(0)).IsNull());
        CHECK(bb.TestBasicOperation(0, BasicKeyOperation::NotSet));
        Vec3d location;
        CHECK(!bb.GetLocationFromEntry(0, location));
        String text(fixture.allocator);
        CHECK(bb.DescribeKeyValue(0, BlackboardDescription::OnlyValue, text));
        CHECK(text.View() == StringView("None"));
        // 죽었지만 null 아닌 handle은 비지 않으므로 지우기가 통지한다.
        bb.ClearValue(BlackboardKey(0));
        CHECK(calls == 2);
    });
    CHECK(dead);
}

// 2.5절 동기: 두 번째 component가 초기 값을 복사받고, 쓰기·지우기가 퍼지고 통지되며,
// ShouldSyncBlackboardWith 거짓이면 퍼지지 않고, AiSystem이 없으면 NotReady.
TEST(Blackboard_SyncedKeysPropagate) {
    {
        Fixture fixture;
        REQUIRE(fixture.Start());
        AssetEnv& env = *fixture.assets;
        const ObjectHandle root = env.Make("SquadBase", {}, {"Alarm", "Local"},
                                           {BlackboardKeyKind::Bool, BlackboardKeyKind::Int});
        const ObjectHandle squad = env.Make("Squad", root, {"Rally"}, {BlackboardKeyKind::String});
        REQUIRE(env.EditKey(root, 0,
                            [](BlackboardEntry& entry) noexcept { entry.instanceSynced = true; }));
        REQUIRE(env.EditKey(squad, 0,
                            [](BlackboardEntry& entry) noexcept { entry.instanceSynced = true; }));
        auto layout = env.Layout(squad);
        REQUIRE(layout && layout->HasSynchronizedKeys());
        World& world = fixture.Current();
        AiSystem* ai = world.GetSubsystem<AiSystem>();
        REQUIRE(ai != nullptr);

        const ObjectHandle first = fixture.SpawnBlackboard();
        REQUIRE(fixture.Initialize(first, layout));
        CHECK(ai->BlackboardComponentCount(squad) == 1 && ai->BlackboardComponentCount(root) == 1);
        REQUIRE(fixture.On(first, [](BlackboardComponent& bb) noexcept {
            CHECK(bb.SetValueAsBool(BlackboardKey(0), true));
            CHECK(bb.SetValueAsInt(BlackboardKey(1), 9));
            CHECK(bb.SetValueAsString(BlackboardKey(2), "Bridge"));
        }));

        // 두 번째는 자기 에셋 key 중 동기 key만 첫 동기 상대에서 복사한다(UE — 부모 key는 아니다).
        const ObjectHandle second = fixture.SpawnBlackboard();
        REQUIRE(fixture.Initialize(second, layout));
        int32 secondCalls = 0;
        REQUIRE(fixture.On(second, [&](BlackboardComponent& bb) noexcept {
            CHECK(!bb.GetValueAsBool(BlackboardKey(0)));
            CHECK(bb.GetValueAsInt(BlackboardKey(1)) == 0);
            CHECK(bb.GetValueAsString(BlackboardKey(2)) == StringView("Bridge"));
            CHECK(bb.RegisterObserver(0, nullptr, CountingObserver(&secondCalls)));
            CHECK(bb.RegisterObserver(2, nullptr, CountingObserver(&secondCalls)));
        }));

        // 부모 에셋을 쓰는 component도 부모 key를 나눈다(사슬 등록).
        const ObjectHandle base = fixture.SpawnBlackboard();
        REQUIRE(fixture.Initialize(base, env.Layout(root)));
        REQUIRE(fixture.On(first, [](BlackboardComponent& bb) noexcept {
            CHECK(bb.SetValueAsBool(BlackboardKey(0), false));
            CHECK(bb.SetValueAsBool(BlackboardKey(0), true));
            CHECK(bb.SetValueAsString(BlackboardKey(2), "Gate"));
            CHECK(bb.SetValueAsInt(BlackboardKey(1), 11));
        }));
        CHECK(secondCalls == 3);
        REQUIRE(fixture.On(second, [](BlackboardComponent& bb) noexcept {
            CHECK(bb.GetValueAsBool(BlackboardKey(0)));
            CHECK(bb.GetValueAsString(BlackboardKey(2)) == StringView("Gate"));
            CHECK(bb.GetValueAsInt(BlackboardKey(1)) == 0);
        }));
        REQUIRE(fixture.On(base, [](BlackboardComponent& bb) noexcept {
            CHECK(bb.GetValueAsBool(BlackboardKey(0)));
        }));

        // 지우기도 퍼진다.
        REQUIRE(fixture.On(
            base, [](BlackboardComponent& bb) noexcept { bb.ClearValue(BlackboardKey(0)); }));
        CHECK(secondCalls == 4);
        REQUIRE(fixture.On(first, [](BlackboardComponent& bb) noexcept {
            CHECK(!bb.GetValueAsBool(BlackboardKey(0)));
        }));

        // 양쪽 AI 주인이 거절하면 퍼지지 않는다(한쪽이라도 brain이 없으면 퍼진다 — UE OR 규칙).
        auto lonerA = world.SpawnActor<LonerAi>();
        auto lonerB = world.SpawnActor<LonerAi>();
        REQUIRE(lonerA && lonerB);
        const ObjectHandle guardA = fixture.AddBlackboard(lonerA.Value(), true);
        const ObjectHandle guardB = fixture.AddBlackboard(lonerB.Value(), true);
        REQUIRE(!guardA.IsNull() && !guardB.IsNull());
        REQUIRE(fixture.Initialize(guardA, layout));
        REQUIRE(fixture.Initialize(guardB, layout));
        REQUIRE(fixture.On(guardA, [&](BlackboardComponent& bb) noexcept {
            CHECK(!bb.Brain().IsNull());
            CHECK(bb.SetValueAsString(BlackboardKey(2), "Tower"));
        }));
        REQUIRE(fixture.On(guardB, [](BlackboardComponent& bb) noexcept {
            CHECK(bb.GetValueAsString(BlackboardKey(2)) == StringView("Gate"));
        }));
        REQUIRE(fixture.On(second, [](BlackboardComponent& bb) noexcept {
            CHECK(bb.GetValueAsString(BlackboardKey(2)) == StringView("Tower"));
        }));

        // 다른 에셋으로 다시 초기화하면 동기 등록이 풀린다.
        CHECK(ai->BlackboardComponentCount(squad) == 4);
        REQUIRE(fixture.Initialize(guardB, env.Layout(root)));
        CHECK(ai->BlackboardComponentCount(squad) == 3 && ai->BlackboardComponentCount(root) == 5);
    }

    {
        Fixture fixture(false);
        REQUIRE(fixture.Start());
        AssetEnv& env = *fixture.assets;
        const ObjectHandle synced = env.Make("Synced", {}, {"Alarm"}, {BlackboardKeyKind::Bool});
        const ObjectHandle plain = env.Make("Plain", {}, {"Alarm"}, {BlackboardKeyKind::Bool});
        REQUIRE(env.EditKey(synced, 0,
                            [](BlackboardEntry& entry) noexcept { entry.instanceSynced = true; }));
        const ObjectHandle blackboard = fixture.SpawnBlackboard();
        auto initialized = fixture.Initialize(blackboard, env.Layout(synced));
        CHECK(!initialized && initialized.Error() == ErrorCode::NotReady);
        REQUIRE(fixture.On(blackboard,
                           [](BlackboardComponent& bb) noexcept { CHECK(!bb.HasValidAsset()); }));
        CHECK(fixture.Initialize(blackboard, env.Layout(plain)));
        REQUIRE(fixture.On(blackboard, [](BlackboardComponent& bb) noexcept {
            CHECK(bb.SetValueAsBool(BlackboardKey(0), true));
        }));
    }
}

// 2.6절 AiController 기본 동기 판단(UE ShouldSyncBlackboardWith): 자기 blackboard와 상대 에셋이
// 관련됐을 때만 나눈다. 공통 부모를 둔 형제 에셋은 관련됐고(UE IsRelatedTo), 자기 blackboard를
// 지정하지 않은 controller는 나누지 않는다.
TEST(Blackboard_ControllerSyncNeedsRelatedAssets) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    AssetEnv& env = *fixture.assets;
    const ObjectHandle root = env.Make("PatrolBase", {}, {"Alarm"}, {BlackboardKeyKind::Bool});
    const ObjectHandle scout = env.Make("Scout", root, {"Trail"}, {BlackboardKeyKind::String});
    const ObjectHandle sentry = env.Make("Sentry", root, {"Post"}, {BlackboardKeyKind::Int});
    REQUIRE(
        env.EditKey(root, 0, [](BlackboardEntry& entry) noexcept { entry.instanceSynced = true; }));
    World& world = fixture.Current();

    // 두 controller가 각자 blackboard를 지정하면 형제 에셋끼리 부모 동기 key를 나눈다.
    auto scoutAi = world.SpawnActor<AiController>();
    auto sentryAi = world.SpawnActor<AiController>();
    REQUIRE(scoutAi && sentryAi);
    const ObjectHandle scoutBoard = fixture.AddBlackboard(scoutAi.Value(), true);
    const ObjectHandle sentryBoard = fixture.AddBlackboard(sentryAi.Value(), true);
    REQUIRE(!scoutBoard.IsNull() && !sentryBoard.IsNull());
    REQUIRE(fixture.Initialize(scoutBoard, env.Layout(scout)));
    REQUIRE(fixture.Initialize(sentryBoard, env.Layout(sentry)));
    REQUIRE(world.With<AiController>(
        scoutAi.Value(), [&](AiController& ai) noexcept { return ai.SetBlackboard(scoutBoard); }));
    REQUIRE(world.With<AiController>(sentryAi.Value(), [&](AiController& ai) noexcept {
        return ai.SetBlackboard(sentryBoard);
    }));
    REQUIRE(fixture.On(scoutBoard, [](BlackboardComponent& bb) noexcept {
        CHECK(bb.SetValueAsBool(BlackboardKey(0), true));
    }));
    REQUIRE(fixture.On(sentryBoard, [](BlackboardComponent& bb) noexcept {
        CHECK(bb.GetValueAsBool(BlackboardKey(0)));
    }));

    // blackboard를 지정하지 않은 controller 둘은 brain이 있어도 나누지 않는다(기본은 참이 아니다).
    auto idleA = world.SpawnActor<AiController>();
    auto idleB = world.SpawnActor<AiController>();
    REQUIRE(idleA && idleB);
    const ObjectHandle idleBoardA = fixture.AddBlackboard(idleA.Value(), true);
    const ObjectHandle idleBoardB = fixture.AddBlackboard(idleB.Value(), true);
    REQUIRE(!idleBoardA.IsNull() && !idleBoardB.IsNull());
    REQUIRE(fixture.Initialize(idleBoardA, env.Layout(scout)));
    REQUIRE(fixture.Initialize(idleBoardB, env.Layout(scout)));
    // 부모 key는 초기화 때 복사하지 않으므로 둘 다 거짓에서 시작한다.
    REQUIRE(fixture.On(idleBoardA, [](BlackboardComponent& bb) noexcept {
        CHECK(!bb.GetValueAsBool(BlackboardKey(0)));
        CHECK(bb.SetValueAsBool(BlackboardKey(0), true));
    }));
    REQUIRE(fixture.On(idleBoardB, [](BlackboardComponent& bb) noexcept {
        CHECK(!bb.GetValueAsBool(BlackboardKey(0)));
    }));

    // 지정한 controller 쪽과는 나눈다(UE OR 규칙 — 한쪽 AI 주인이 허락하면 퍼진다).
    REQUIRE(fixture.On(scoutBoard, [](BlackboardComponent& bb) noexcept {
        CHECK(bb.SetValueAsBool(BlackboardKey(0), false));
    }));
    REQUIRE(fixture.On(idleBoardA, [](BlackboardComponent& bb) noexcept {
        CHECK(!bb.GetValueAsBool(BlackboardKey(0)));
    }));
}

// 2.12절 동기 전파 재진입: 전파는 쓴 값의 사본을 퍼뜨린다(상대 관찰자가 쓰는 쪽을 다시 써도 남은
// 상대는 처음 값을 받는다 — UE SetValue 인자 사본). 자기 관찰자가 다시 초기화하면 전파하지 않는다.
TEST(Blackboard_SyncedPropagationReentry) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    AssetEnv& env = *fixture.assets;
    const ObjectHandle radio = env.Make("Radio", {}, {"Call"}, {BlackboardKeyKind::String});
    const ObjectHandle other = env.Make("Other", {}, {"Note"}, {BlackboardKeyKind::String});
    REQUIRE(env.EditKey(radio, 0,
                        [](BlackboardEntry& entry) noexcept { entry.instanceSynced = true; }));
    auto layout = env.Layout(radio);
    REQUIRE(layout && layout->HasSynchronizedKeys());
    World& world = fixture.Current();

    const ObjectHandle writer = fixture.SpawnBlackboard();
    const ObjectHandle meddler = fixture.SpawnBlackboard();
    const ObjectHandle last = fixture.SpawnBlackboard();
    REQUIRE(fixture.Initialize(writer, layout));
    REQUIRE(fixture.Initialize(meddler, layout));
    REQUIRE(fixture.Initialize(last, layout));
    // 할당을 다시 하게 할 만큼 긴 값이다.
    constexpr StringView LongCall =
        "a long radio call that does not fit in the buffer of the short first call at all";
    bool meddled = false;
    REQUIRE(fixture.On(meddler, [&](BlackboardComponent& bb) noexcept {
        CHECK(bb.RegisterObserver(0, nullptr,
                                  BlackboardObserver::CreateLambda(
                                      [&world, &meddled, writer, LongCall](
                                          const BlackboardComponent&, BlackboardKey) noexcept {
                                          if (!meddled) {
                                              meddled = true;
                                              CHECK(world.With<BlackboardComponent>(
                                                  writer, [&](BlackboardComponent& w) noexcept {
                                                      CHECK(w.SetValueAsString(BlackboardKey(0),
                                                                               LongCall));
                                                  }));
                                          }

                                          return BlackboardNotificationResult::ContinueObserving;
                                      })));
    }));
    REQUIRE(fixture.On(writer, [](BlackboardComponent& bb) noexcept {
        CHECK(bb.SetValueAsString(BlackboardKey(0), "x"));
    }));
    CHECK(meddled);
    REQUIRE(fixture.On(writer, [&](BlackboardComponent& bb) noexcept {
        CHECK(bb.GetValueAsString(BlackboardKey(0)) == LongCall);
    }));
    REQUIRE(fixture.On(meddler, [&](BlackboardComponent& bb) noexcept {
        CHECK(bb.GetValueAsString(BlackboardKey(0)) == LongCall);
    }));
    // 바깥 전파는 처음 값 "x"의 사본을 끝까지 퍼뜨린다(UE와 같은 순서 — 안쪽 전파 뒤에 덮는다).
    REQUIRE(fixture.On(last, [](BlackboardComponent& bb) noexcept {
        CHECK(bb.GetValueAsString(BlackboardKey(0)) == StringView("x"));
    }));

    // 자기 관찰자가 다른 에셋으로 다시 초기화하면 전파하지 않는다(같은 번호가 다른 key다).
    auto otherLayout = env.Layout(other);
    REQUIRE(otherLayout);
    const ObjectHandle switcher = fixture.SpawnBlackboard();
    REQUIRE(fixture.Initialize(switcher, layout));
    bool switched = false;
    REQUIRE(fixture.On(switcher, [&](BlackboardComponent& bb) noexcept {
        CHECK(bb.RegisterObserver(0, nullptr,
                                  BlackboardObserver::CreateLambda(
                                      [&world, &switched, switcher, otherLayout](
                                          const BlackboardComponent&, BlackboardKey) noexcept {
                                          if (!switched) {
                                              switched = true;
                                              CHECK(world.With<BlackboardComponent>(
                                                  switcher, [&](BlackboardComponent& s) noexcept {
                                                      return s.InitializeBlackboard(otherLayout);
                                                  }));
                                          }

                                          return BlackboardNotificationResult::ContinueObserving;
                                      })));
        CHECK(bb.SetValueAsString(BlackboardKey(0), "switch"));
    }));
    CHECK(switched);
    REQUIRE(fixture.On(last, [](BlackboardComponent& bb) noexcept {
        CHECK(bb.GetValueAsString(BlackboardKey(0)) == StringView("x"));
    }));
}

// 2.5절: 같은 에셋 재초기화는 값을 지키고, 다른 에셋은 옛 값을 소멸한다. 호환 판단.
TEST(Blackboard_ReinitializeDestroysValues) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    AssetEnv& env = *fixture.assets;
    const ObjectHandle first = env.Make("First", {}, {"Text", "Count"},
                                        {BlackboardKeyKind::String, BlackboardKeyKind::Int});
    const ObjectHandle copy = env.Make("Copy", {}, {"Text", "Count"},
                                       {BlackboardKeyKind::String, BlackboardKeyKind::Int});
    const ObjectHandle second = env.Make("Second", {}, {"Other"}, {BlackboardKeyKind::Bool});
    const ObjectHandle blackboard = fixture.SpawnBlackboard();
    REQUIRE(fixture.Initialize(blackboard, env.Layout(first)));
    REQUIRE(fixture.On(blackboard, [](BlackboardComponent& bb) noexcept {
        CHECK(bb.SetValueAsString(BlackboardKey(0), "Remember"));
    }));

    // 같은 에셋의 새 사본이어도 값을 지킨다.
    REQUIRE(fixture.Initialize(blackboard, env.Layout(first)));
    auto copyLayout = env.Layout(copy);
    auto secondLayout = env.Layout(second);
    REQUIRE(copyLayout && secondLayout);
    REQUIRE(fixture.On(blackboard, [&](BlackboardComponent& bb) noexcept {
        CHECK(bb.GetValueAsString(BlackboardKey(0)) == StringView("Remember"));
        // key 목록(이름·종류)이 같은 에셋과는 호환이다(UE IsCompatibleWith).
        CHECK(bb.IsCompatibleWith(*copyLayout));
        CHECK(!bb.IsCompatibleWith(*secondLayout));
    }));

    REQUIRE(fixture.Initialize(blackboard, secondLayout));
    REQUIRE(fixture.On(blackboard, [&](BlackboardComponent& bb) noexcept {
        CHECK(bb.Layout()->Asset() == second && bb.NumKeys() == 1);
        CHECK(bb.KeyId(env.N("Text")) == InvalidBlackboardKey);
        CHECK(!bb.GetValueAsBool(BlackboardKey(0)));
    }));

    // 등록 해제(OnUnregister)는 값을 소멸하고 에셋 없음이 된다.
    REQUIRE(fixture.Initialize(blackboard, env.Layout(first)));
    REQUIRE(fixture.On(blackboard, [](BlackboardComponent& bb) noexcept {
        CHECK(bb.GetValueAsString(BlackboardKey(0)).IsEmpty());
        CHECK(bb.SetValueAsString(BlackboardKey(0), "Again"));
    }));
}

// 2.7절: 허용 종류로 key 고르기(파생 baseClass, UE InitSelection의 부모 덮어쓰기), None 허용,
// 없는 이름 Warning·무효.
TEST(Blackboard_KeySelectorResolves) {
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    OwnNames names;
    AssetEnv env(names.pool);
    REQUIRE(env.registered);
    const ObjectHandle root =
        env.Make("Base", {}, {"Count", "Target", "Spot"},
                 {BlackboardKeyKind::Int, BlackboardKeyKind::Object, BlackboardKeyKind::Vector});
    const ObjectHandle child = env.Make("Derived", root, {"Other", "Mood"},
                                        {BlackboardKeyKind::Object, BlackboardKeyKind::Int});
    REQUIRE(env.EditKey(root, 1, [](BlackboardEntry& entry) noexcept {
        entry.keyType.baseClass = TypeIdOf<Pawn>();
    }));
    REQUIRE(env.EditKey(child, 0, [](BlackboardEntry& entry) noexcept {
        entry.keyType.baseClass = TypeIdOf<Actor>();
    }));
    auto layout = env.Layout(child);
    REQUIRE(layout);

    // Actor filter: 자식의 Other가 먼저 맞지만 부모 Target(Pawn은 Actor 파생)이 덮는다(UE).
    BlackboardKeySelector actors(env.allocator);
    REQUIRE(actors.AddObjectFilter(TypeIdOf<Actor>()));
    CHECK(actors.ResolveSelectedKey(*layout, env.types));
    CHECK(actors.selectedKeyName == env.N("Target") && actors.SelectedKeyId() == 1);
    CHECK(actors.SelectedKeyKind() == BlackboardKeyKind::Object && actors.IsSet());

    // Pawn filter: Actor 기반 key는 맞지 않는다.
    BlackboardKeySelector pawns(env.allocator);
    REQUIRE(pawns.AddObjectFilter(TypeIdOf<Pawn>()));
    CHECK(pawns.ResolveSelectedKey(*layout, env.types));
    CHECK(pawns.selectedKeyName == env.N("Target"));

    BlackboardKeySelector numbers(env.allocator);
    REQUIRE(numbers.AddIntFilter());
    REQUIRE(numbers.AddFloatFilter());
    CHECK(numbers.ResolveSelectedKey(*layout, env.types));
    CHECK(numbers.selectedKeyName == env.N("Count") && numbers.SelectedKeyId() == 0);

    BlackboardKeySelector anything(env.allocator);
    CHECK(anything.ResolveSelectedKey(*layout, env.types));
    CHECK(anything.selectedKeyName == env.N("Count"));

    BlackboardKeySelector named(env.allocator);
    named.selectedKeyName = env.N("mood");
    CHECK(named.NeedsResolving());
    CHECK(named.ResolveSelectedKey(*layout, env.types));
    CHECK(named.SelectedKeyId() == 4 && !named.NeedsResolving());
    named.InvalidateResolvedKey();
    CHECK(!named.IsSet() && named.NeedsResolving());

    BlackboardKeySelector optional(env.allocator);
    optional.AllowNoneAsValue(true);
    CHECK(optional.ResolveSelectedKey(*layout, env.types));
    CHECK(optional.IsNone() && !optional.IsSet());

    BlackboardKeySelector missing(env.allocator);
    missing.selectedKeyName = env.N("Ghost");
    CHECK(!missing.ResolveSelectedKey(*layout, env.types));
    CHECK(!missing.IsSet());
    CHECK(logs.Count(LogLevel::Warning, SelectorTemplate) == 1);

    // 허용 종류 검사는 하지 않는다(UE — 이름이 있으면 그 key).
    BlackboardKeySelector strict(env.allocator);
    REQUIRE(strict.AddBoolFilter());
    strict.selectedKeyName = env.N("Spot");
    CHECK(strict.ResolveSelectedKey(*layout, env.types) && strict.SelectedKeyId() == 2);

    BlackboardKeySelector cloned(env.allocator);
    REQUIRE(cloned.TryCopyFrom(actors));
    CHECK(cloned.SelectedKeyId() == 1 && cloned.allowedTypes.Size() == 1);
}

// 2.3절: 부모 없으면 SelfActor 추가(Object, Actor 기반), 부모가 있으면 자기 항목 제거.
TEST(Blackboard_SelfKeyFollowsParent) {
    OwnNames names;
    AssetEnv env(names.pool);
    REQUIRE(env.registered);
    const Name self = env.N(BlackboardData::SelfKeyName);
    const ObjectHandle root = env.Make("Root", {}, {"Count"}, {BlackboardKeyKind::Int});
    const ObjectHandle child = env.Make("Child", root, {"SelfActor", "Mood"},
                                        {BlackboardKeyKind::Object, BlackboardKeyKind::Int});
    REQUIRE(env.Edit(root, [&](BlackboardData& data) noexcept {
        CHECK(data.UpdateSelfKey(self));
        CHECK(data.UpdateSelfKey(self)); // 두 번째는 그대로
        REQUIRE(data.keys.Size() == 2);
        CHECK(data.keys[1].entryName == self);
        CHECK(data.keys[1].keyType.kind == BlackboardKeyKind::Object);
        CHECK(data.keys[1].keyType.baseClass == TypeIdOf<Actor>());
        auto none = data.UpdateSelfKey(Name{});
        CHECK(!none && none.Error() == ErrorCode::InvalidArgument);
    }));
    REQUIRE(env.Edit(child, [&](BlackboardData& data) noexcept {
        CHECK(data.UpdateSelfKey(self));
        REQUIRE(data.keys.Size() == 1);
        CHECK(data.keys[0].entryName == env.N("Mood"));
    }));

    auto layout = env.Layout(child);
    REQUIRE(layout);
    CHECK(layout->KeyId(self) == 1 && layout->NumKeys() == 3);
}

// 2.11.1절: Struct key 기본값·읽기·쓰기 형식 검사·같은 값도
// 통지·지우기·IsEmpty·시험·비교·복사·설명, 빈 key, struct filter, 동기 전파.
TEST(Blackboard_StructKeys) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    AssetEnv& env = *fixture.assets;
    const ObjectHandle asset =
        env.Make("Structs", {}, {"Point", "Plain", "Checked", "Hollow", "Count", "Shared"},
                 {BlackboardKeyKind::Struct, BlackboardKeyKind::Struct, BlackboardKeyKind::Struct,
                  BlackboardKeyKind::Struct, BlackboardKeyKind::Int, BlackboardKeyKind::Struct});
    REQUIRE(!asset.IsNull());
    REQUIRE(env.Edit(asset, [&](BlackboardData& data) noexcept {
        for (usize index : {usize{0}, usize{1}, usize{5}}) {
            REQUIRE(data.keys[index].keyType.structDefault.Emplace<asset_fixture::ComboPoint>(
                env.types, env.allocator));
        }

        asset_fixture::ComboPoint* home =
            data.keys[0].keyType.structDefault.Get<asset_fixture::ComboPoint>();
        REQUIRE(home != nullptr);
        home->x = 5;
        REQUIRE(home->label.TryAssign("Home"));
        REQUIRE(data.keys[2].keyType.structDefault.Emplace<asset_fixture::ComboChecked>(
            env.types, env.allocator));
        data.keys[5].instanceSynced = true;
    }));
    auto layout = env.Layout(asset);
    REQUIRE(layout);
    const TypeId pointType = GeneratedType<asset_fixture::ComboPoint>::Id();
    const TypeId checkedType = GeneratedType<asset_fixture::ComboChecked>::Id();
    CHECK(layout->KeyType(0)->StructType() == pointType);
    CHECK(layout->KeyType(3)->StructType() == TypeId{});

    const ObjectHandle blackboard = fixture.SpawnBlackboard();
    REQUIRE(fixture.Initialize(blackboard, layout));
    auto checked = fixture.On(blackboard, [&](BlackboardComponent& bb) noexcept {
        // 기본값과 형식 다른 읽기.
        CHECK(bb.KeyStructType(0) == pointType && bb.KeyStructType(2) == checkedType);
        CHECK(bb.KeyStructType(3) == TypeId{} && bb.KeyStructType(4) == TypeId{});
        const asset_fixture::ComboPoint* point = bb.GetValueAsStruct<asset_fixture::ComboPoint>(0);
        REQUIRE(point != nullptr);
        CHECK(point->x == 5 && point->label.View() == StringView("Home"));
        CHECK(bb.GetValueAsStruct<asset_fixture::ComboPoint>(env.N("Point")) == point);
        CHECK(bb.GetValueAsStruct<asset_fixture::ComboChecked>(0) == nullptr);
        CHECK(bb.GetValueAsStruct<asset_fixture::ComboPoint>(3) == nullptr);
        CHECK(bb.GetValueAsStruct<asset_fixture::ComboPoint>(4) == nullptr);
        CHECK(bb.GetValueAsStruct(BlackboardKey(0), TypeId{}) == nullptr);

        int32 notified[4] = {};
        for (BlackboardKey key = 0; key < 4; ++key) {
            CHECK(bb.RegisterObserver(key, nullptr, CountingObserver(&notified[key])));
        }

        // 쓰기: 같은 값도 통지한다(UE Struct SetValue).
        asset_fixture::ComboPoint far(env.allocator);
        far.x = 9;
        REQUIRE(far.label.TryAssign("Far"));
        CHECK(bb.SetValueAsStruct(BlackboardKey(0), far));
        CHECK(bb.SetValueAsStruct(env.N("Point"), far));
        CHECK(notified[0] == 2);
        point = bb.GetValueAsStruct<asset_fixture::ComboPoint>(0);
        REQUIRE(point != nullptr);
        CHECK(point->x == 9 && point->label.View() == StringView("Far"));

        auto wrongType = bb.SetValueAsStruct(BlackboardKey(2), far);
        CHECK(!wrongType && wrongType.Error() == ErrorCode::TypeMismatch);
        auto hollow = bb.SetValueAsStruct(BlackboardKey(3), far);
        CHECK(!hollow && hollow.Error() == ErrorCode::TypeMismatch);
        auto notStruct = bb.SetValueAsStruct(BlackboardKey(4), far);
        CHECK(!notStruct && notStruct.Error() == ErrorCode::TypeMismatch);
        auto noType = bb.SetValueAsStruct(BlackboardKey(0), TypeId{}, &far);
        CHECK(!noType && noType.Error() == ErrorCode::TypeMismatch);
        auto noValue = bb.SetValueAsStruct(BlackboardKey(0), pointType, nullptr);
        CHECK(!noValue && noValue.Error() == ErrorCode::InvalidArgument);
        auto missing = bb.SetValueAsStruct(BlackboardKey(99), far);
        CHECK(!missing && missing.Error() == ErrorCode::NotFound);
        CHECK(notified[0] == 2 && notified[2] == 0 && notified[3] == 0);

        // 시험: Set은 기본값과 다름, 빈 key는 NotSet.
        CHECK(bb.TestBasicOperation(0, BasicKeyOperation::Set));
        CHECK(bb.TestBasicOperation(1, BasicKeyOperation::NotSet));
        CHECK(bb.TestBasicOperation(3, BasicKeyOperation::NotSet));

        // 비교와 복사: 같은 struct 형식만.
        CHECK(bb.CompareKeyValues(0, 1) == BlackboardCompare::NotEqual);
        CHECK(bb.CompareKeyValues(0, 2) == BlackboardCompare::NotEqual);
        CHECK(bb.CompareKeyValues(3, 3) == BlackboardCompare::NotEqual);
        auto copied = bb.CopyKeyValue(0, 1);
        CHECK(copied && copied.Value());
        CHECK(bb.CompareKeyValues(0, 1) == BlackboardCompare::Equal);
        const asset_fixture::ComboPoint* plain = bb.GetValueAsStruct<asset_fixture::ComboPoint>(1);
        REQUIRE(plain != nullptr);
        CHECK(plain->x == 9 && plain->label.View() == StringView("Far"));
        CHECK(bb.TestBasicOperation(1, BasicKeyOperation::Set));
        auto crossType = bb.CopyKeyValue(0, 2);
        CHECK(crossType && !crossType.Value());
        auto fromHollow = bb.CopyKeyValue(3, 3);
        CHECK(fromHollow && !fromHollow.Value());
        CHECK(notified[1] == 0); // 복사는 통지하지 않는다

        // 설명: 리플렉션 텍스트 줄을 괄호로 싼다, 빈 key는 None.
        String text(fixture.allocator);
        const auto describe = [&](BlackboardKey key, BlackboardDescription mode) noexcept {
            text.Clear();
            CHECK(bb.DescribeKeyValue(key, mode, text));
            return text.View();
        };
        CHECK(describe(0, BlackboardDescription::OnlyValue) == StringView("(x=9,label=Far)"));
        CHECK(describe(3, BlackboardDescription::OnlyValue) == StringView("None"));
        CHECK(describe(0, BlackboardDescription::DetailedKeyWithValue) ==
              StringView("Point [Struct]: (x=9,label=Far)"));

        // 지우기: 기본값으로 되돌린다. 기본값이 기본 생성 값이 아니면 IsEmpty가 거짓이라 늘
        // 통지한다. 기본 생성 값이면 두 번째 지우기는 통지하지 않는다.
        bb.ClearValue(BlackboardKey(0));
        point = bb.GetValueAsStruct<asset_fixture::ComboPoint>(0);
        REQUIRE(point != nullptr);
        CHECK(point->x == 5 && point->label.View() == StringView("Home"));
        CHECK(notified[0] == 3);
        bb.ClearValue(BlackboardKey(0));
        CHECK(notified[0] == 4);
        CHECK(bb.TestBasicOperation(0, BasicKeyOperation::NotSet));
        bb.ClearValue(BlackboardKey(1));
        bb.ClearValue(BlackboardKey(1));
        CHECK(notified[1] == 1);
        plain = bb.GetValueAsStruct<asset_fixture::ComboPoint>(1);
        REQUIRE(plain != nullptr);
        CHECK(plain->x == 0 && plain->label.IsEmpty());
        bb.ClearValue(BlackboardKey(3));
        CHECK(notified[3] == 0);
    });
    CHECK(checked);

    // struct filter: 같은 struct 형식만 받는다.
    BlackboardKeySelector checkedKeys(env.allocator);
    REQUIRE(checkedKeys.AddStructFilter(checkedType));
    CHECK(checkedKeys.ResolveSelectedKey(*layout, env.types));
    CHECK(checkedKeys.selectedKeyName == env.N("Checked") && checkedKeys.SelectedKeyId() == 2);
    BlackboardKeySelector points(env.allocator);
    REQUIRE(points.AddStructFilter(pointType));
    CHECK(points.ResolveSelectedKey(*layout, env.types));
    CHECK(points.selectedKeyName == env.N("Point") && points.SelectedKeyId() == 0);

    // 동기 key: 한 component의 쓰기가 같은 에셋 component로 퍼진다.
    const ObjectHandle other = fixture.SpawnBlackboard();
    REQUIRE(fixture.Initialize(other, layout));
    int32 otherCalls = 0;
    REQUIRE(fixture.On(other, [&](BlackboardComponent& bb) noexcept {
        CHECK(bb.RegisterObserver(5, nullptr, CountingObserver(&otherCalls)));
    }));
    REQUIRE(fixture.On(blackboard, [&](BlackboardComponent& bb) noexcept {
        asset_fixture::ComboPoint shared(env.allocator);
        shared.x = 42;
        REQUIRE(shared.label.TryAssign("Rally"));
        CHECK(bb.SetValueAsStruct(BlackboardKey(5), shared));
    }));
    CHECK(otherCalls == 1);
    REQUIRE(fixture.On(other, [&](BlackboardComponent& bb) noexcept {
        const asset_fixture::ComboPoint* shared = bb.GetValueAsStruct<asset_fixture::ComboPoint>(5);
        REQUIRE(shared != nullptr);
        CHECK(shared->x == 42 && shared->label.View() == StringView("Rally"));
        bb.ClearValue(BlackboardKey(5));
    }));
    REQUIRE(fixture.On(blackboard, [&](BlackboardComponent& bb) noexcept {
        const asset_fixture::ComboPoint* shared = bb.GetValueAsStruct<asset_fixture::ComboPoint>(5);
        REQUIRE(shared != nullptr);
        CHECK(shared->x == 0 && shared->label.IsEmpty());
    }));

    // 사본의 struct lease는 이 환경의 TypeRegistry 것이다. Fixture가 환경을 엔진보다 먼저 닫으므로
    // component가 struct 없는 사본으로 바꿔 그 lease를 놓게 한다.
    const ObjectHandle plainAsset = env.Make("NoStructs", {}, {"Count"}, {BlackboardKeyKind::Int});
    auto plainLayout = env.Layout(plainAsset);
    REQUIRE(plainLayout);
    CHECK(fixture.Initialize(blackboard, plainLayout));
    CHECK(fixture.Initialize(other, plainLayout));
}

} // namespace ai_blackboard_tests_file

} // namespace rocks::test
