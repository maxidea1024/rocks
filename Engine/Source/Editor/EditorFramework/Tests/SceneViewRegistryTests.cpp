#include <Config/ConfigContext.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <EditorFramework/Rendering/SceneViewRegistry.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/PostProcess/PostProcessAssets.generated.h>
#include <World/PostProcess/PostProcessComponent.generated.h>
#include <World/PostProcess/PostProcessComponent.h>
#include <World/PostProcess/PostProcessSettings.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 셸 장면 view 등록부 시험이다(Docs/Design/RocksStrata 37장 37.12절 2·10): 등록 순 채우기, view id
// generation(다시 쓴 슬롯), World별 분리, 칸을 넘는 공급자 Error 한 번, 거짓 공급자 건너뜀,
// 그려짐 알림은 채운 공급자만·알림 중 토큰 놓기, 프레임 버리기, 토큰 놓기·옮기기, 같은 쌍 거절,
// 장면 바뀜 알림은 그 장면 id를 적은 공급자만·이번 프레임에 그린 공급자는 건너뜀·장면 subsystem
// 없는 World는 적지 않음(37.13절 4). 레벨 내용 대기 cut(37.16절 STD236): 로드 중이면 없음, 끝난 첫
// 채우기에 켬, 받아들인 뒤·대기 없는 등록은 질의 없이 끔, 버린 프레임 뒤 다시 켬, 질의 없으면 첫
// 채우기에 켬, 다시 걸면 다시 대기. 후처리 볼륨이나 설정이 바뀌면 Realtime과 관계없이 다시 그리게
// 함 (37.13절 STD358).

using namespace rocks;

namespace scene_view_registry_tests_file {

using editor::SceneViewProvider;
using editor::SceneViewRegistration;
using editor::SceneViewRegistry;

namespace {

// World 하나당 view 칸이다(렌더 장면 연결 RenderSceneMaxViewsPerWorld와 같은 수).
constexpr usize ViewSlots = 8;
constexpr double TickSeconds = 1.0 / 60.0;

// 채울 때 자기 표시(nearPlane)를 남기고 부름·그려짐을 세는 공급자다.
class CountingProvider final : public SceneViewProvider {
public:
    explicit CountingProvider(double mark, bool fills = true) noexcept
        : mark_(mark), fills_(fills) {
    }

    bool FillSceneView(render::ViewDesc& view, render::ViewId id) noexcept override {
        ++fillCalls;
        lastId = id;
        if (!fills_) {
            return false;
        }

        view.nearPlane = mark_;
        view.preExposureMode = render::PreExposureMode::Automatic;
        view.id = id;
        return true;
    }

    void OnSceneViewDrawn() noexcept override {
        ++drawn;
        if (releaseOnDrawn != nullptr) {
            releaseOnDrawn->Reset();
        }
    }

    void OnWorldFrameStarting() noexcept override {
        ++worldFrames;
    }

    void OnSceneChanged() noexcept override {
        ++changed;
    }

    uint32 fillCalls = 0;
    uint32 drawn = 0;
    uint32 changed = 0;
    render::ViewId lastId{};
    SceneViewRegistration* releaseOnDrawn = nullptr;
    uint32 worldFrames = 0;

private:
    double mark_;
    bool fills_;
};

// 콘솔 출력을 버린다.
class SilentSink final : public config::ConsoleSink {
public:
    Result<void> Write(StringView) noexcept override {
        return Result<void>::Success();
    }
};

// 로드 질의 대역이다(부른 수를 센다).
struct LoadingStub {
    static bool Query(void* user) noexcept {
        auto* self = static_cast<LoadingStub*>(user);
        ++self->calls;
        return self->loading;
    }

    bool loading = true;
    uint32 calls = 0;
};

// world의 view를 새 칸에 채우고 첫 view의 cut을 돌려준다(채운 수는 하나여야 한다).
bool FillOneCut(SceneViewRegistry& registry, World& world) noexcept {
    render::ViewDesc views[ViewSlots];
    const uint32 filled = registry.FillViews(world, Span<render::ViewDesc>(views, ViewSlots));
    CHECK(filled == 1);
    // cut 프레임은 노출 전 배율도 새로 시작한다(Renderer 51.4.1절).
    CHECK(!views[0].cut || (views[0].preExposureMode == render::PreExposureMode::Fixed &&
                            views[0].preExposure == 1.0f));
    return filled == 1 && views[0].cut;
}

// 비교만 할 World 둘이다(등록부는 World를 역참조하지 않는다 — 그래도 실제 World로 시험한다).
struct WorldPair {
    WorldPair() noexcept : types(allocator), modules(types, allocator) {
        if (!RegisterWorldTypes(modules)) {
            return;
        }

        WorldDesc first;
        first.name = "First";
        first.context = {0x53565231ull, 1};
        WorldDesc second;
        second.name = "Second";
        second.context = {0x53565232ull, 1};
        auto madeFirst = UniquePtr<World>::TryMake(allocator, allocator, types, first);
        auto madeSecond = UniquePtr<World>::TryMake(allocator, allocator, types, second);
        if (!madeFirst || !madeSecond) {
            return;
        }

        a = Move(madeFirst.Value());
        b = Move(madeSecond.Value());
        ok = true;
    }

    ~WorldPair() {
        a.Reset();
        b.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> a;
    UniquePtr<World> b;
    bool ok = false;
};

} // namespace

TEST(EditorFramework_SceneViewRegistryFillsInOrder) {
    WorldPair worlds;
    REQUIRE(worlds.ok);
    SystemAllocator allocator;
    SceneViewRegistry registry(allocator);
    CountingProvider first(1.0);
    CountingProvider second(2.0);
    CountingProvider other(3.0);
    auto tokenFirst = registry.Add(*worlds.a, first);
    auto tokenSecond = registry.Add(*worlds.a, second);
    auto tokenOther = registry.Add(*worlds.b, other);
    REQUIRE(tokenFirst && tokenSecond && tokenOther);
    CHECK(registry.Size() == 3);
    CHECK(registry.ViewCount(*worlds.a) == 2);
    CHECK(registry.ViewCount(*worlds.b) == 1);

    // 같은 World·같은 공급자는 한 번이다(다른 World에는 걸 수 있다).
    auto twice = registry.Add(*worlds.a, first);
    REQUIRE(!twice);
    CHECK(twice.Error() == ErrorCode::AlreadyExists);
    auto elsewhere = registry.Add(*worlds.b, first);
    REQUIRE(elsewhere);
    elsewhere.Value().Reset();

    // 등록 순으로 그 World 공급자만 채운다. id는 등록 슬롯이다.
    render::ViewDesc views[ViewSlots];
    CHECK(registry.FillViews(*worlds.a, Span<render::ViewDesc>(views, ViewSlots)) == 2);
    CHECK(views[0].nearPlane == 1.0);
    CHECK(views[1].nearPlane == 2.0);
    CHECK(views[0].id.slot == tokenFirst.Value().Slot());
    CHECK(views[1].id.slot == tokenSecond.Value().Slot());
    CHECK(!views[0].id.IsNull());
    CHECK(other.fillCalls == 0);

    // 연결 view 함수 꼴로도 같다.
    render::ViewDesc otherViews[ViewSlots];
    CHECK(SceneViewRegistry::ViewSource(&registry, *worlds.b,
                                        Span<render::ViewDesc>(otherViews, ViewSlots)) == 1);
    CHECK(otherViews[0].nearPlane == 3.0);

    // 받아들여진 프레임은 채운 공급자 셋에 한 번씩 알린다.
    registry.NotifyDrawn();
    CHECK(first.drawn == 1);
    CHECK(second.drawn == 1);
    CHECK(other.drawn == 1);
    registry.NotifyDrawn();
    CHECK(first.drawn == 1);

    // World 프레임 알림은 그린 것과 관계없이 등록한 공급자마다다.
    CHECK(first.worldFrames == 0);
    registry.NotifyWorldFrame();
    CHECK(first.worldFrames == 1);
    CHECK(second.worldFrames == 1);
    CHECK(other.worldFrames == 1);
    CHECK(first.drawn == 1);
}

TEST(EditorFramework_SceneViewRegistryGenerationAndRelease) {
    WorldPair worlds;
    REQUIRE(worlds.ok);
    SystemAllocator allocator;
    SceneViewRegistry registry(allocator);
    CountingProvider provider(1.0);
    auto token = registry.Add(*worlds.a, provider);
    REQUIRE(token);
    const SlotHandle firstSlot = token.Value().Slot();

    // 토큰을 놓으면 빠진다. 다시 건 등록은 같은 슬롯·다음 generation이다(옛 view history를 잇지
    // 않는다).
    token.Value().Reset();
    CHECK(!token.Value().IsActive());
    CHECK(registry.Size() == 0);
    token.Value().Reset();
    auto again = registry.Add(*worlds.a, provider);
    REQUIRE(again);
    CHECK(again.Value().Slot().index == firstSlot.index);
    CHECK(again.Value().Slot().generation == firstSlot.generation + 1);

    // 옮기면 원본은 비고 놓기는 한 번이다.
    SceneViewRegistration moved = Move(again.Value());
    CHECK(!again.Value().IsActive());
    CHECK(moved.IsActive());
    CHECK(registry.Size() == 1);
    {
        SceneViewRegistration scoped = Move(moved);
        CHECK(registry.Size() == 1);
    }

    CHECK(registry.Size() == 0);
    render::ViewDesc views[ViewSlots];
    CHECK(registry.FillViews(*worlds.a, Span<render::ViewDesc>(views, ViewSlots)) == 0);
}

TEST(EditorFramework_SceneViewRegistryOverflowAndSkips) {
    WorldPair worlds;
    REQUIRE(worlds.ok);
    SystemAllocator allocator;
    SceneViewRegistry registry(allocator);
    // 칸 둘에 공급자 넷이다: 둘째는 채우지 않고 넷째는 칸을 넘는다.
    CountingProvider first(1.0);
    CountingProvider empty(2.0, false);
    CountingProvider third(3.0);
    CountingProvider fourth(4.0);
    auto a = registry.Add(*worlds.a, first);
    auto b = registry.Add(*worlds.a, empty);
    auto c = registry.Add(*worlds.a, third);
    auto d = registry.Add(*worlds.a, fourth);
    REQUIRE(a && b && c && d);

    constexpr usize Narrow = 2;
    render::ViewDesc views[Narrow];
    CHECK(registry.FillViews(*worlds.a, Span<render::ViewDesc>(views, Narrow)) == 2);
    CHECK(views[0].nearPlane == 1.0);
    CHECK(views[1].nearPlane == 3.0);
    CHECK(empty.fillCalls == 1);
    // 넘친 공급자는 부르지 않는다(Error는 한 번 — 다음 프레임에도 빠진다).
    CHECK(fourth.fillCalls == 0);
    CHECK(registry.FillViews(*worlds.a, Span<render::ViewDesc>(views, Narrow)) == 2);
    CHECK(fourth.fillCalls == 0);

    // 버린 프레임은 알리지 않는다.
    registry.DiscardFrame();
    registry.NotifyDrawn();
    CHECK(first.drawn == 0);
    CHECK(empty.drawn == 0);

    // 채우지 않은 공급자는 그려짐 알림을 받지 않는다.
    CHECK(registry.FillViews(*worlds.a, Span<render::ViewDesc>(views, Narrow)) == 2);
    registry.NotifyDrawn();
    CHECK(first.drawn == 1);
    CHECK(third.drawn == 1);
    CHECK(empty.drawn == 0);
    CHECK(fourth.drawn == 0);
}

TEST(EditorFramework_SceneViewRegistryReleaseDuringNotify) {
    WorldPair worlds;
    REQUIRE(worlds.ok);
    SystemAllocator allocator;
    SceneViewRegistry registry(allocator);
    CountingProvider first(1.0);
    CountingProvider second(2.0);
    auto a = registry.Add(*worlds.a, first);
    auto b = registry.Add(*worlds.a, second);
    REQUIRE(a && b);
    // 첫 공급자가 알림 안에서 둘째 토큰을 놓는다 — 둘째는 알림을 받지 않고 등록에서 빠진다.
    first.releaseOnDrawn = &b.Value();
    render::ViewDesc views[ViewSlots];
    CHECK(registry.FillViews(*worlds.a, Span<render::ViewDesc>(views, ViewSlots)) == 2);
    registry.NotifyDrawn();
    CHECK(first.drawn == 1);
    CHECK(second.drawn == 0);
    CHECK(registry.Size() == 1);
    first.releaseOnDrawn = nullptr;

    // 그 뒤 프레임은 남은 하나만이다.
    CHECK(registry.FillViews(*worlds.a, Span<render::ViewDesc>(views, ViewSlots)) == 1);
    registry.NotifyDrawn();
    CHECK(first.drawn == 2);
}

// 자리 잡지 않은 view의 알림은 그 view의 공급자에만 간다. 그 사이 놓은 등록이면 아무 일도 없다.
TEST(EditorFramework_SceneViewRegistryViewUnsettled) {
    WorldPair worlds;
    REQUIRE(worlds.ok);
    SystemAllocator allocator;
    SceneViewRegistry registry(allocator);
    CountingProvider first(1.0);
    CountingProvider second(2.0);
    auto tokenFirst = registry.Add(*worlds.a, first);
    auto tokenSecond = registry.Add(*worlds.a, second);
    REQUIRE(tokenFirst && tokenSecond);
    render::ViewDesc views[ViewSlots];
    REQUIRE(registry.FillViews(*worlds.a, Span<render::ViewDesc>(views, ViewSlots)) == 2);
    registry.NotifyDrawn();

    registry.NotifyViewUnsettled(views[1].id);
    CHECK(first.changed == 0 && second.changed == 1);
    registry.NotifyViewUnsettled(render::ViewId{});
    tokenSecond.Value().Reset();
    registry.NotifyViewUnsettled(views[1].id);
    CHECK(first.changed == 0 && second.changed == 1);
}

// 장면 바뀜 알림은 NoteScene으로 그 장면 id를 적은 공급자에만 간다. 적기 전·모르는 장면·놓은
// 등록은 알림이 없다. 다시 적으면 새 id를 따른다.
TEST(EditorFramework_SceneViewRegistrySceneChanged) {
    WorldPair worlds;
    REQUIRE(worlds.ok);
    SystemAllocator allocator;
    SceneViewRegistry registry(allocator);
    CountingProvider first(1.0);
    CountingProvider second(2.0);
    CountingProvider other(3.0);
    auto tokenFirst = registry.Add(*worlds.a, first);
    auto tokenSecond = registry.Add(*worlds.a, second);
    auto tokenOther = registry.Add(*worlds.b, other);
    REQUIRE(tokenFirst && tokenSecond && tokenOther);

    constexpr render::RenderSceneId SceneA{.session = 1, .worldEpoch = 1, .index = 1};
    constexpr render::RenderSceneId SceneB{.session = 1, .worldEpoch = 1, .index = 2};
    constexpr render::RenderSceneId SceneUnknown{.session = 1, .worldEpoch = 1, .index = 9};

    // 적기 전에는 어느 장면도 공급자를 모른다.
    registry.NotifySceneChanged(SceneA);
    CHECK(first.changed == 0);
    CHECK(second.changed == 0);

    registry.NoteScene(*worlds.a, SceneA);
    registry.NoteScene(*worlds.b, SceneB);
    registry.NotifySceneChanged(SceneA);
    CHECK(first.changed == 1);
    CHECK(second.changed == 1);
    CHECK(other.changed == 0);
    registry.NotifySceneChanged(SceneB);
    CHECK(other.changed == 1);
    registry.NotifySceneChanged(SceneUnknown);
    CHECK(first.changed == 1);
    CHECK(other.changed == 1);

    // 놓은 등록은 알림이 없다.
    tokenSecond.Value().Reset();
    registry.NotifySceneChanged(SceneA);
    CHECK(first.changed == 2);
    CHECK(second.changed == 1);

    // World가 새 장면 id를 받으면(레벨 다시 열기) 옛 id는 닿지 않는다.
    registry.NoteScene(*worlds.a, SceneUnknown);
    registry.NotifySceneChanged(SceneA);
    CHECK(first.changed == 2);
    registry.NotifySceneChanged(SceneUnknown);
    CHECK(first.changed == 3);
}

// 이번 프레임에 view를 채운 공급자는 그 장면 바뀜 알림을 건너뛴다(렌더러가 바뀜을 적용한 뒤 그
// view를 그렸다). 채우지 않은 공급자는 알림을 받고, 그려짐 알림 뒤에는 다시 받는다.
TEST(EditorFramework_SceneViewRegistrySceneChangedSkipsDrawn) {
    WorldPair worlds;
    REQUIRE(worlds.ok);
    SystemAllocator allocator;
    SceneViewRegistry registry(allocator);
    CountingProvider drawing(1.0);
    CountingProvider idle(2.0, false);
    auto tokenDrawing = registry.Add(*worlds.a, drawing);
    auto tokenIdle = registry.Add(*worlds.a, idle);
    REQUIRE(tokenDrawing && tokenIdle);

    constexpr render::RenderSceneId Scene{.session = 1, .worldEpoch = 1, .index = 1};
    registry.NoteScene(*worlds.a, Scene);
    render::ViewDesc views[ViewSlots];
    CHECK(registry.FillViews(*worlds.a, Span<render::ViewDesc>(views, ViewSlots)) == 1);
    registry.NotifySceneChanged(Scene);
    CHECK(drawing.changed == 0);
    CHECK(idle.changed == 1);
    registry.NotifyDrawn();
    CHECK(drawing.drawn == 1);

    // 다음 프레임의 바뀜은 둘 다 받는다(아직 채우지 않았다).
    registry.NotifySceneChanged(Scene);
    CHECK(drawing.changed == 1);
    CHECK(idle.changed == 2);

    // 버린 프레임은 목록을 비우므로 채운 공급자도 받는다.
    CHECK(registry.FillViews(*worlds.a, Span<render::ViewDesc>(views, ViewSlots)) == 1);
    registry.DiscardFrame();
    registry.NotifySceneChanged(Scene);
    CHECK(drawing.changed == 2);
}

// 내용 바뀜은 장면 id와 상관없이 모든 공급자에 알린다(셰이더 컴파일이 끝남 — 37.16절 STD321).
TEST(EditorFramework_SceneViewRegistryContentChanged) {
    WorldPair worlds;
    REQUIRE(worlds.ok);
    SystemAllocator allocator;
    SceneViewRegistry registry(allocator);
    CountingProvider first(1.0);
    CountingProvider second(2.0, false);
    auto tokenFirst = registry.Add(*worlds.a, first);
    auto tokenSecond = registry.Add(*worlds.b, second);
    REQUIRE(tokenFirst && tokenSecond);
    registry.NotifyContentChanged();
    CHECK(first.changed == 1);
    CHECK(second.changed == 1);
    tokenSecond.Value().Reset();
    registry.NotifyContentChanged();
    CHECK(first.changed == 2);
    CHECK(second.changed == 1);
}

// 후처리 볼륨은 렌더 packet에 실리지 않는다. 값이 바뀌면 다음 채우기가 그 World의 공급자에만 한 번
// 알린다(STD358). 그대로면 알리지 않는다.
TEST(EditorFramework_SceneViewRegistryPostProcessChanged) {
    WorldPair worlds;
    REQUIRE(worlds.ok);
    World& world = *worlds.a;
    REQUIRE(world.Initialize() && worlds.b->Initialize());
    SystemAllocator allocator;
    SceneViewRegistry registry(allocator);
    // Realtime이 꺼져 그릴 것이 없는 view처럼 채우지 않는다.
    CountingProvider provider(1.0, false);
    CountingProvider other(2.0, false);
    auto token = registry.Add(world, provider);
    auto otherToken = registry.Add(*worlds.b, other);
    REQUIRE(token && otherToken);
    const auto fill = [&registry](World& target) noexcept {
        render::ViewDesc views[ViewSlots];
        (void)registry.FillViews(target, Span<render::ViewDesc>(views, ViewSlots));
        registry.DiscardFrame();
    };
    // 바꾼 뒤 한 번만 알리는가다.
    const auto notifies = [&]() noexcept {
        const uint32 before = provider.changed;
        fill(world);
        const uint32 once = provider.changed;
        fill(world);
        return once == before + 1 && provider.changed == once;
    };
    fill(world);
    fill(*worlds.b);
    CHECK(provider.changed == 0);

    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    auto added = world.AddComponent<PostProcessComponent>(actor.Value());
    REQUIRE(added);
    const ObjectHandle volume = added.Value();
    CHECK(notifies());

    const auto edit = [&](auto&& change) noexcept {
        return world.With<PostProcessComponent>(volume, change).IsOk() && notifies();
    };
    CHECK(edit([](PostProcessComponent& post) noexcept {
        PostProcessSettings settings = post.Settings();
        settings.overrideVignetteIntensity = true;
        settings.vignetteIntensity = 0.8f;
        return post.SetSettings(settings);
    }));
    CHECK(edit([&allocator](PostProcessComponent& post) noexcept {
        PostProcessAssets assets(allocator);
        assets.overrideAmbientCubemapIntensity = true;
        assets.ambientCubemapIntensity = 2.0f;
        return post.SetAssets(assets);
    }));
    CHECK(edit([](PostProcessComponent& post) noexcept { return post.SetBlendWeight(0.5f); }));
    CHECK(edit([](PostProcessComponent& post) noexcept { post.SetPostProcessEnabled(false); }));
    // 지운 Actor의 볼륨은 다음 Tick에 목록에서 빠진다.
    REQUIRE(world.DestroyActor(actor.Value()));
    REQUIRE(world.Tick(TickSeconds));
    CHECK(notifies());

    // 다른 World의 공급자는 듣지 않는다.
    fill(*worlds.b);
    CHECK(other.changed == 0);
}

// 경계 있는 볼륨은 옮기면 섞이는 자리가 바뀐다. 경계 없는 볼륨은 어디 있든 같다.
TEST(EditorFramework_SceneViewRegistryPostProcessVolumeMoves) {
    WorldPair worlds;
    REQUIRE(worlds.ok);
    World& world = *worlds.a;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    auto box = world.AddComponent<BoxComponent>(actor.Value());
    auto volume = world.AddComponent<PostProcessComponent>(actor.Value());
    REQUIRE(box && volume);
    const ObjectHandle parent = box.Value();
    REQUIRE(world.With<PostProcessComponent>(volume.Value(),
                                             [parent](PostProcessComponent& post) noexcept {
                                                 post.SetUnbound(false);
                                                 return post.AttachTo(parent);
                                             }));
    SystemAllocator allocator;
    SceneViewRegistry registry(allocator);
    CountingProvider provider(1.0, false);
    auto token = registry.Add(world, provider);
    REQUIRE(token);
    const auto changesAfterMove = [&](double x) noexcept {
        const auto moved = world.With<BoxComponent>(parent, [x](BoxComponent& shape) noexcept {
            return shape.SetRelativeLocation(Vec3d(x, 0.0, 0.0));
        });
        CHECK(moved);
        const uint32 before = provider.changed;
        render::ViewDesc views[ViewSlots];
        (void)registry.FillViews(world, Span<render::ViewDesc>(views, ViewSlots));
        registry.DiscardFrame();
        return provider.changed - before;
    };
    (void)changesAfterMove(0.0);
    CHECK(changesAfterMove(50.0) == 1);
    CHECK(changesAfterMove(50.0) == 0);
    REQUIRE(world.With<PostProcessComponent>(
        volume.Value(), [](PostProcessComponent& post) noexcept { post.SetUnbound(true); }));
    CHECK(changesAfterMove(50.0) == 1);
    CHECK(changesAfterMove(100.0) == 0);
}

// 콘솔 변수나 설정이 바뀐 Sync만 모든 공급자에 알린다(STD358). 등록부가 먼저 없어져도 된다.
TEST(EditorFramework_SceneViewRegistryFollowsSettings) {
    WorldPair worlds;
    REQUIRE(worlds.ok);
    SystemAllocator allocator;
    NamePool names(allocator);
    REQUIRE(names.Initialize());
    RegistryOptions options;
    options.names = &names;
    {
        ObjectRegistry objects(allocator, worlds.types, {0x53565233ull, 1}, options);
        {
            config::ConfigContext settings(allocator, objects, config::ConfigContextOptions{});
            REQUIRE(settings.Initialize());
            REQUIRE(settings.RegisterConsoleRegion("test"));
            config::DynamicVarDefinition definition;
            definition.name = "test.scene_view.amount";
            definition.help = "Scene view registry test value";
            definition.type = config::ConsoleValueType::Int32;
            definition.defaultValue = "1";
            REQUIRE(settings.RegisterDynamic(definition));
            REQUIRE(settings.Sync());

            auto madeSink = SharedPtr<SilentSink>::TryMake(allocator);
            REQUIRE(madeSink);
            const SharedPtr<config::ConsoleSink> sink = Move(madeSink.Value());
            CountingProvider provider(1.0, false);
            {
                SceneViewRegistry registry(allocator);
                auto token = registry.Add(*worlds.a, provider);
                REQUIRE(token);
                REQUIRE(registry.FollowSettings(settings));
                CHECK(registry.FollowSettings(settings).Error() == ErrorCode::AlreadyExists);
                REQUIRE(settings.Sync());
                CHECK(provider.changed == 0);
                REQUIRE(settings.ExecuteConsoleLine("test.scene_view.amount 2", sink));
                REQUIRE(settings.Sync());
                CHECK(provider.changed == 1);
                REQUIRE(settings.Sync());
                CHECK(provider.changed == 1);
            }

            REQUIRE(settings.ExecuteConsoleLine("test.scene_view.amount 3", sink));
            CHECK(settings.Sync());
            CHECK(provider.changed == 1);
        }

        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }

    CHECK(names.Shutdown());
}

// view 함수(ViewSource)는 렌더 장면 subsystem이 없는 World의 장면 id를 적지 않는다(바뀜 알림이
// 닿지 않는다 — 빈 id·관리용 장면도 마찬가지). 채우기는 그대로 한다.
TEST(EditorFramework_SceneViewRegistryViewSourceWithoutScene) {
    WorldPair worlds;
    REQUIRE(worlds.ok);
    SystemAllocator allocator;
    SceneViewRegistry registry(allocator);
    CountingProvider provider(1.0);
    auto token = registry.Add(*worlds.a, provider);
    REQUIRE(token);

    render::ViewDesc views[ViewSlots];
    CHECK(SceneViewRegistry::ViewSource(&registry, *worlds.a,
                                        Span<render::ViewDesc>(views, ViewSlots)) == 1);
    registry.NotifyDrawn();
    registry.NotifySceneChanged(render::RenderSceneId{});
    registry.NotifySceneChanged(render::RenderSceneId{.session = 1, .worldEpoch = 1, .index = 1});
    CHECK(provider.changed == 0);
    CHECK(provider.drawn == 1);
}

// 레벨 내용 대기 cut이다(37.16절 STD236): view가 World에 걸린 뒤 로드가 처음 다 끝난 프레임의
// view만 cut이고, 그 프레임이 받아들여져야 대기가 끝난다.
TEST(EditorFramework_SceneViewRegistryContentCut) {
    WorldPair worlds;
    REQUIRE(worlds.ok);
    SystemAllocator allocator;
    SceneViewRegistry registry(allocator);
    LoadingStub stub;
    registry.SetContentLoadingQuery(&LoadingStub::Query, &stub);
    CountingProvider provider(1.0);
    auto token = registry.Add(*worlds.a, provider);
    REQUIRE(token);

    // 로드 중이면 cut이 없고 대기가 남는다(받아들여져도).
    CHECK(!FillOneCut(registry, *worlds.a));
    CHECK(stub.calls == 1);
    registry.NotifyDrawn();
    CHECK(!FillOneCut(registry, *worlds.a));
    registry.NotifyDrawn();

    // 로드가 끝난 첫 채우기에 cut이다. 버린 프레임이면 다음 채우기에 다시 cut이다.
    stub.loading = false;
    CHECK(FillOneCut(registry, *worlds.a));
    registry.DiscardFrame();
    CHECK(FillOneCut(registry, *worlds.a));
    registry.NotifyDrawn();
    CHECK(provider.drawn == 3);
    // 내용이 준비된 뒤에는 공급자가 고른 자동 배율이다.
    {
        render::ViewDesc views[ViewSlots];
        CHECK(registry.FillViews(*worlds.a, Span<render::ViewDesc>(views, ViewSlots)) == 1);
        CHECK(views[0].preExposureMode == render::PreExposureMode::Automatic);
        registry.DiscardFrame();
    }

    // 받아들여진 뒤에는 cut이 없고, 대기 중인 등록이 없으니 질의도 부르지 않는다. 그 뒤 로드가
    // 생겨도(끌어 놓기 등) cut이 아니다.
    const uint32 asked = stub.calls;
    CHECK(!FillOneCut(registry, *worlds.a));
    registry.NotifyDrawn();
    stub.loading = true;
    CHECK(!FillOneCut(registry, *worlds.a));
    registry.NotifyDrawn();
    stub.loading = false;
    CHECK(!FillOneCut(registry, *worlds.a));
    registry.NotifyDrawn();
    CHECK(stub.calls == asked);

    // 다시 걸면(레벨을 다시 엶) 다시 대기다.
    token.Value().Reset();
    auto again = registry.Add(*worlds.a, provider);
    REQUIRE(again);
    stub.loading = true;
    CHECK(!FillOneCut(registry, *worlds.a));
    registry.NotifyDrawn();
    stub.loading = false;
    CHECK(FillOneCut(registry, *worlds.a));
    registry.NotifyDrawn();
    CHECK(!FillOneCut(registry, *worlds.a));
    registry.DiscardFrame();

    // 대기 중인 등록 둘은 한 채우기에 질의 한 번이다. 다른 World 등록은 따로 기다린다.
    CountingProvider second(2.0);
    CountingProvider other(3.0);
    auto secondToken = registry.Add(*worlds.a, second);
    auto otherToken = registry.Add(*worlds.b, other);
    REQUIRE(secondToken && otherToken);
    again.Value().Reset();
    auto third = registry.Add(*worlds.a, provider);
    REQUIRE(third);
    const uint32 before = stub.calls;
    render::ViewDesc views[ViewSlots];
    CHECK(registry.FillViews(*worlds.a, Span<render::ViewDesc>(views, ViewSlots)) == 2);
    CHECK(views[0].cut);
    CHECK(views[1].cut);
    CHECK(stub.calls == before + 1);
    registry.NotifyDrawn();
    CHECK(FillOneCut(registry, *worlds.b));
    registry.NotifyDrawn();
}

// 질의가 없으면 로드가 없는 것으로 보고 첫 채우기가 cut이다(시험·연결 없는 호스트).
TEST(EditorFramework_SceneViewRegistryContentCutWithoutQuery) {
    WorldPair worlds;
    REQUIRE(worlds.ok);
    SystemAllocator allocator;
    SceneViewRegistry registry(allocator);
    CountingProvider provider(1.0);
    auto token = registry.Add(*worlds.a, provider);
    REQUIRE(token);
    CHECK(FillOneCut(registry, *worlds.a));
    registry.NotifyDrawn();
    CHECK(!FillOneCut(registry, *worlds.a));
    registry.NotifyDrawn();
}

namespace {

// picking 요청을 내고 결과를 받는 공급자다(Docs/Design/RocksStrata 42.9절 3).
class PickingProvider final : public SceneViewProvider {
public:
    bool FillSceneView(render::ViewDesc& view, render::ViewId id) noexcept override {
        view.id = id;
        return true;
    }

    void OnSceneViewDrawn() noexcept override {
    }

    void OnSceneChanged() noexcept override {
    }

    Result<void> CollectEditorPicks(const render::ViewDesc&,
                                    Array<render::EditorPickRequest>& out) noexcept override {
        for (uint32 index = 0; index < requests; ++index) {
            render::EditorPickRequest request;
            request.request = 100 + index;
            if (auto pushed = out.TryPushBack(request); !pushed) {
                return pushed;
            }
        }

        return failure == ErrorCode::None ? Result<void>::Success()
                                          : Result<void>::Failure(failure);
    }

    void OnEditorPickResult(const render::EditorPickResult& result) noexcept override {
        ++results;
        lastRequest = result.request;
    }

    void OnEditorPickResultLost() noexcept override {
        ++lost;
    }

    uint32 requests = 0;
    ErrorCode failure = ErrorCode::None;
    uint32 results = 0;
    uint64 lastRequest = 0;
    uint32 lost = 0;
};

} // namespace

// 등록부 picking 길이다(42.9절 3): 이번 프레임에 채운 view만 묻고 요청의 view 칸을 채움, 공급자
// 오류면 그 view가 더한 요청을 되돌림, 결과는 view 슬롯의 공급자로·지난 generation과 풀린 등록은
// 버림.
TEST(EditorFramework_SceneViewRegistryPicks) {
    WorldPair worlds;
    REQUIRE(worlds.ok);
    SystemAllocator allocator;
    SceneViewRegistry registry(allocator);
    PickingProvider provider;
    provider.requests = 2;
    auto token = registry.Add(*worlds.a, provider);
    REQUIRE(token);

    Array<render::EditorPickRequest> picks(allocator);
    render::ViewDesc stray;
    stray.id = render::ViewId{token.Value().Slot()};
    // 아직 채우지 않은 view는 모른다.
    CHECK(registry.CollectPicks(stray, picks).Error() == ErrorCode::NotFound);
    CHECK(picks.IsEmpty());

    render::ViewDesc views[ViewSlots];
    REQUIRE(registry.FillViews(*worlds.a, Span<render::ViewDesc>(views, ViewSlots)) == 1);
    // 앞에 있던 요청은 건드리지 않는다.
    render::EditorPickRequest earlier;
    earlier.request = 7;
    REQUIRE(picks.TryPushBack(earlier));
    REQUIRE(registry.CollectPicks(views[0], picks));
    REQUIRE(picks.Size() == 3);
    CHECK(picks[0].view.IsNull());
    CHECK(picks[1].view == views[0].id);
    CHECK(picks[2].view == views[0].id);
    CHECK(picks[2].request == 101);

    // 공급자 오류면 그 view가 더한 요청은 빠진다.
    provider.failure = ErrorCode::OutOfMemory;
    CHECK(registry.CollectPicks(views[0], picks).Error() == ErrorCode::OutOfMemory);
    CHECK(picks.Size() == 3);
    // 장면 id를 적은 적 없는 장면의 picking 프레임은 모른다(렌더 장면이 없는 시험 World).
    CHECK(registry.NotePickFrame(render::RenderSceneId{}, 1).Error() == ErrorCode::NotFound);
    registry.NotifyDrawn();

    // 결과는 view 슬롯의 공급자로 간다.
    render::EditorPickResult result(allocator);
    result.request = 101;
    result.view = views[0].id;
    registry.DeliverPickResult(result);
    CHECK(provider.results == 1);
    CHECK(provider.lastRequest == 101);

    // 잃은 결과는 모든 공급자가 안다.
    registry.NotifyPickResultLost();
    CHECK(provider.lost == 1);

    // generation이 다른 슬롯·풀린 등록의 결과는 버린다.
    result.view =
        render::ViewId{SlotHandle{views[0].id.slot.index, views[0].id.slot.generation + 1}};
    registry.DeliverPickResult(result);
    CHECK(provider.results == 1);
    result.view = views[0].id;
    token.Value().Reset();
    registry.DeliverPickResult(result);
    CHECK(provider.results == 1);
}

} // namespace scene_view_registry_tests_file
