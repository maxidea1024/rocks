#pragma once

#include "GameFeatureTestScene.h"

#include <Core/Function.h>
#include <Engine/Engine.h>
#include <EngineAssets/Tests/EngineAssetsTestSupport.h>
#include <GameFeatures/GameFeatureComponentEntry.h>
#include <GameFeatures/GameFeatureHold.h>
#include <GameFeatures/GameFeatureInputContextEntry.h>
#include <GameFeatures/GameFeaturePolicy.h>
#include <GameFeatures/GameFeatureScriptEntry.h>
#include <GameFeatures/GameFeatureSubsystem.h>
#include <GameFeaturesTestFixtures/TestFeatureProbe.h>
#include <Gameplay/GameInstanceClient.h>
#include <Projects/ProjectPluginSet.h>
#include <Projects/Tests/ProjectTestTree.h>

// 기능을 가진 게임 하나를 진짜 Engine으로 띄우는 시험 장면이다(Docs/Design/ModularGameplay 6.9절).
// 기능마다 플러그인 기술자와 쿠킹한 데이터 패키지를 임시 폴더에 쓴다. 에셋은 시작할 때 모두 올려
// 둔다. 그래서 요청은 언제나 다음 프레임에 끝나고, 프레임 수로 단언해도 된다.
namespace rocks::game_feature_test {

// hook과 상태 알림과 답을 일어난 차례대로 한 줄에 적는다. 낱말 사이는 빈칸 하나다.
//   Fish.a+make  실행 객체를 만들었다(+reg +load +on은 들어가는 hook, -on -load -reg는 나오는 hook,
//                -make는 사라졌다)
//   Fish=Active  상태가 바뀌었다
//   Fish!Active:NotFound  Active로 가지 못했다
//   Fish.a+join:Client  Client 모드의 게임에 들어갔다(-join은 나왔다, ~net은 모드가 바뀌었다)
//   Fish.a+world:Harbor  그 이름의 World가 열렸다(-world는 끝났다). worlds를 켰을 때만 적는다
//   Fish.a+player  플레이어가 들어왔다. worlds를 켰을 때만 적는다
//   Fish.a~frame   World의 새 프레임이다. frames를 켰을 때만 적는다
//   up:ok        Answer("up")으로 만든 답이 성공이다(up:Cancelled는 그 오류다)
class FeatureLog final : public game_feature_fixture::TestFeatureProbe {
public:
    using Hook = game_feature_fixture::TestFeatureHook;

    explicit FeatureLog(Allocator& allocator) noexcept
        : holds(allocator), allocator_(allocator), text_(allocator) {
    }

    Result<void> OnFeatureHook(Hook hook, StringView feature, StringView label,
                               const Context& context) noexcept override;

    // 적은 것이 expected와 같은지다. 다르면 둘을 출력한다. 비교한 뒤 비운다.
    bool Took(StringView expected) noexcept;
    void Clear() noexcept {
        text_.Clear();
    }

    StringView Text() const noexcept {
        return text_.View();
    }

    void Add(StringView word) noexcept;
    // 답을 tag로 적는 callback이다.
    GameFeatureCallback Answer(StringView tag) noexcept;

    // hook을 적은 뒤 watcher(hook, `Fish.a`)를 부른다. failure를 바꾸면 이 hook부터 듣는다.
    template <class Callable>
    void Watch(Callable&& watcher) noexcept {
        auto made =
            Function<void(Hook, StringView)>::TryCreate(allocator_, Forward<Callable>(watcher));
        REQUIRE(made);
        onHook = Move(made.Value());
    }

    // 이 hook을 error로 실패시킨다(None이면 끈다). label은 `Fish.a`다.
    StringView failAt;
    Hook failHook = Hook::Create;
    ErrorCode failure = ErrorCode::None;
    // 끄는 hook에서 붙잡을 action이다(`Fish.a`, 모두면 `*`). 비면 붙잡지 않는다. 이유는 그
    // 이름이다.
    StringView holdAt;
    // 참이면 World와 플레이어의 hook도 적는다. 거짓이면 그 hook에서는 아무 일도 하지 않는다.
    bool worlds = false;
    // 참이면 프레임마다 오는 hook도 적는다.
    bool frames = false;
    // 마지막에 적은 World·플레이어 hook의 것이다.
    World* lastWorld = nullptr;
    ObjectHandle lastPlayer{};
    // hook을 적은 뒤 부른다.
    Function<void(Hook, StringView)> onHook;
    Array<GameFeatureHold> holds;

private:
    Allocator& allocator_;
    String text_;
};

struct FeatureGameOptions {
    DescriptorTargetType target = DescriptorTargetType::Game;
    // CVar game.features의 값이다.
    StringView overrides{};
    // CVar game.feature_hold_warning_ms의 값이다. 비면 기본값이다.
    StringView holdWarning{};
    GameFeaturePolicy* policy = nullptr;
    // 엔진이 쓸 allocator다. null이면 시스템 allocator다.
    Allocator* allocator = nullptr;
    // 거짓이면 플러그인 목록을 올리지 않는다.
    bool offerPlugins = true;
    // 거짓이면 에셋을 미리 올려 두지 않는다.
    bool warm = true;
    // 참이면 FeatureGame::game 설정의 게임을 함께 띄우고 기본 맵을 연다. 거짓이면 기능만 있는
    // 엔진이다.
    bool play = false;
    // 참이면 엔진에 GameFeatureSubsystem을 넣지 않는다. 그러면 FeatureGame::features는 null이다.
    bool omitFeatures = false;
    // EngineAssets와 GameFeatures 뒤에 넣는 엔진 Subsystem이다.
    Span<const EngineSubsystemType> subsystems{};
    // 비지 않으면 장면의 에셋을 쓰지 않고 이 쿠킹 루트를 읽는다.
    StringView cookedRoot{};
};

// FeatureGame이 엔진에 등록하는 모듈의 타입이다. 더 등록하는 쪽도 이것을 먼저 부른다.
Result<void> RegisterFeatureGameTypes(ModuleRegistration& modules) noexcept;

class FeatureGame {
public:
    using RegisterTypes = Result<void> (*)(ModuleRegistration& modules) noexcept;

    // tag는 임시 폴더 이름에 들어간다(시험마다 다르게). 다른 모듈의 action과 에셋을 쓰는 시험은
    // registerTypes를 준다. 시험 데이터를 만드는 곳과 엔진에서 한 번씩 부른다.
    explicit FeatureGame(const char* tag,
                         RegisterTypes registerTypes = &RegisterFeatureGameTypes) noexcept;
    ~FeatureGame();
    FeatureGame(const FeatureGame&) = delete;
    FeatureGame& operator=(const FeatureGame&) = delete;

    // 기능 하나를 더한다(Start 전). needs는 쉼표로 이은 기대는 플러그인, labels는 action 하나에 한
    // 글자다. 돌려준 데이터를 Start 전에 고쳐도 된다. 실패하면 null이다.
    GameFeatureData* Add(StringView name, StringView needs = "", StringView labels = "a",
                         StringView initial = "Installed") noexcept;
    // 기능이 아닌 플러그인이다.
    bool AddPlugin(StringView name, StringView needs = "") noexcept;
    // 데이터를 쿠킹하지 않는다.
    void OmitData(StringView name) noexcept;
    // 쿠킹한 데이터의 bundle이다. ids는 장면의 에셋(1·2·3)이고 오름차순이다.
    bool Bundle(StringView name, StringView bundle, Span<const uint64> ids) noexcept;
    // name의 데이터에 컴포넌트를 붙이는 action을 더한다(Start 전).
    bool AddComponents(StringView name, Span<const GameFeatureComponentEntry> entries) noexcept;
    // 입력 컨텍스트 에셋을 만든다(Start 전). id는 FirstInputContextId부터 오름차순이고 실효 id도 그
    // 에셋의 id다. counted면 넣은 횟수를 센다.
    bool AddInputContext(uint64 id, bool counted = false) noexcept;
    // name의 데이터에 입력 컨텍스트를 주는 action을 더하고 Client bundle에 넣는다(Start 전).
    struct InputEntry {
        uint64 context = 0;
        int32 priority = 0;
        bool registerWithSettings = true;
    };

    bool AddInputContexts(StringView name, Span<const InputEntry> entries) noexcept;
    // name의 데이터에 Sparks 객체를 두는 action을 더한다(Start 전).
    bool AddScripts(StringView name, Span<const GameFeatureScriptEntry> entries) noexcept;
    // name의 데이터에 Action을 더하고 fill(Action&)로 채운다(Start 전). fill은 성공하면 참이다.
    template <class Action, class Fill>
    bool AddAction(StringView name, StringView label, Fill&& fill) noexcept {
        Definition* const definition = FindDefinition(name);
        if (definition == nullptr) {
            return false;
        }

        ObjectRegistry& registry = *disk.env.target;
        const ObjectHandle action =
            asset_test::Make<Action>(registry, TypeIdOf<Action>(), definition->data, label);
        return !action.IsNull() && asset_test::WithBorrow<Action>(registry, action, fill) &&
               Link(*definition, action);
    }

    // name의 데이터가 이미 가리키는 에셋 ids를 bundle에 넣는다(Start 전).
    bool PutInBundle(StringView name, StringView bundle, Span<const uint64> ids) noexcept;
    // 패키지 id에 T 에셋을 만들고 fill(T&)로 채운다(Start 전). fill은 성공하면 참이다. 돌려준
    // 에셋은 Start가 쿠킹할 때까지 고쳐도 된다. 실패하면 null이다. id는 FirstInputContextId보다
    // 크다.
    template <class T, class Fill>
    ObjectHandle AddAsset(uint64 id, Fill&& fill) noexcept {
        ObjectRegistry& registry = *disk.env.target;
        const ObjectHandle package = AddAssetPackage(id, TypeIdOf<T>());
        const ObjectHandle asset = package.IsNull()
                                       ? ObjectHandle{}
                                       : asset_test::Make<T>(registry, TypeIdOf<T>(), package, "");
        return !asset.IsNull() && asset_test::WithBorrow<T>(registry, asset, fill) ? asset
                                                                                   : ObjectHandle{};
    }

    // 플러그인 폴더의 파일이다(Start 전). path는 그 폴더 기준이다.
    bool AddFile(StringView plugin, StringView path, StringView text) noexcept;
    // index번째 action이다.
    game_feature_fixture::TestFeatureAction* Action(GameFeatureData& data, usize index) noexcept;

    bool Start(const FeatureGameOptions& options = {}) noexcept;
    // 엔진을 끝낸다. 여러 번 불러도 된다.
    bool Stop() noexcept;

    bool Frame(uint32 count = 1) noexcept;
    // 목표를 정한다. 답은 tag로 기록에 적힌다(빈 tag면 답을 받지 않는다). 오류를 돌려준다.
    ErrorCode Go(StringView feature, GameFeatureState target, StringView tag = "") noexcept;
    // 목표를 정하고 거기 이를 때까지 프레임을 돌린다.
    bool Reach(StringView feature, GameFeatureState target) noexcept;
    bool IsAt(StringView feature, GameFeatureState state) const noexcept;
    // 맵을 열 때마다 place(world)로 Actor를 놓는다.
    template <class Callable>
    void Populate(Callable&& place) noexcept {
        auto made = Function<void(World&)>::TryCreate(disk.env.allocator, Forward<Callable>(place));
        REQUIRE(made);
        onPopulate = Move(made.Value());
    }

    // 지금 연 World다(play로 띄운 게임).
    World& Current() noexcept;
    // 게임을 빌려 function을 부른다.
    template <class Function>
    auto WithGame(Function&& function) noexcept {
        return client->WithInstance(static_cast<Function&&>(function));
    }

    // 다음 맵을 연다. mode가 지금과 다르면 먼저 바꾼다(Standalone과 Client 사이).
    bool OpenNext(NetMode mode = NetMode::Standalone) noexcept;
    template <class T>
    ObjectHandle Spawn() noexcept {
        auto spawned = Current().SpawnActor(ObjectTypeIdOf<T>());
        return spawned ? spawned.Value() : ObjectHandle{};
    }

    // actor에 있는 T(파생 포함) 컴포넌트의 수다(파괴를 요청한 것 제외).
    template <class T>
    uint32 Count(ObjectHandle actor) noexcept {
        return CountType(actor, ObjectTypeIdOf<T>());
    }

    uint32 CountType(ObjectHandle actor, TypeId type) noexcept;

    // 장면의 에셋 id가 메모리에 있는지다(미리 올려 두지 않은 게임에서만 뜻이 있다).
    bool IsAssetLoaded(uint64 id) noexcept;

    static constexpr uint64 FirstInputContextId = 500;

    engine_assets_test::DiskScene disk;
    FeatureLog log;
    GameFeatureSubsystem* features = nullptr;
    // play로 띄우는 게임의 설정이다. Start 전에 고친다.
    GameInstanceConfig game;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
    engine_assets_test::AssetConfigFixture settings;

private:
    Function<void(World&)> onPopulate;

    struct Definition {
        explicit Definition(Allocator& allocator) noexcept
            : name(allocator), needs(allocator), initial(allocator), cooked(allocator),
              bundles(allocator) {
        }

        struct BundleOf {
            explicit BundleOf(Allocator& allocator) noexcept : name(allocator), ids(allocator) {
            }

            String name;
            Array<uint64> ids;
        };

        String name;
        String needs;
        String initial;
        uint64 id = 0;
        bool isFeature = false;
        bool hasData = false;
        RootRef<Package> package;
        ObjectHandle data{};
        Array<uint8> cooked;
        Array<BundleOf> bundles;
    };

    struct PluginFile {
        explicit PluginFile(Allocator& allocator) noexcept : path(allocator), text(allocator) {
        }

        // 프로젝트의 부모 폴더 기준이다.
        String path;
        String text;
    };

    // 기능 데이터가 아닌 에셋이다.
    struct AssetFile {
        explicit AssetFile(Allocator& allocator) noexcept : cooked(allocator) {
        }

        uint64 id = 0;
        TypeId type{};
        RootRef<Package> package;
        Array<uint8> cooked;
    };

    ObjectHandle AddAssetPackage(uint64 id, TypeId type) noexcept;
    Definition* AddDefinition(StringView name, StringView needs) noexcept;
    Definition* FindDefinition(StringView name) noexcept;
    // 매니페스트에 적을 bundle을 더한다. ids는 데이터가 이미 가리키는 에셋이다.
    bool NameBundle(Definition& definition, StringView bundle, Span<const uint64> ids) noexcept;
    // definition의 데이터에 action을 잇는다.
    bool Link(Definition& definition, ObjectHandle action) noexcept;
    bool WriteProject() noexcept;
    bool WriteAssets() noexcept;
    bool PrepareSettings(const FeatureGameOptions& options) noexcept;

    Array<Definition> definitions_;
    Array<PluginFile> files_;
    Array<AssetFile> assets_;
    Array<AssetLease> warm_;
    RegisterTypes registerTypes_;
    // disk.env에 손으로 등록한 타입이다. 환경이 모듈을 내리기 전에 역순으로 해제한다.
    Array<TypeRegistrationToken> extensionTypes_;
    projects_test::ProjectTestTree tree_;
    ProjectPluginSet plugins_;
    GameFeaturePolicy* policy_ = nullptr;
    bool offered_ = false;
    bool typesReady_ = false;
};

} // namespace rocks::game_feature_test
