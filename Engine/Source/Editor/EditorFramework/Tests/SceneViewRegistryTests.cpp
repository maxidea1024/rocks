#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorFramework/Rendering/SceneViewRegistry.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/World.h>

// 셸 장면 view 등록부 시험이다(Docs/Design/RocksStrata 37장 37.12절 2·10): 등록 순 채우기, view id
// generation(다시 쓴 슬롯), World별 분리, 칸을 넘는 공급자 Error 한 번, 거짓 공급자 건너뜀,
// 그려짐 알림은 채운 공급자만·알림 중 토큰 놓기, 프레임 버리기, 토큰 놓기·옮기기, 같은 쌍 거절.

using namespace rocks;

namespace scene_view_registry_tests_file {

using editor::SceneViewProvider;
using editor::SceneViewRegistration;
using editor::SceneViewRegistry;

namespace {

// World 하나당 view 칸이다(렌더 장면 연결 RenderSceneMaxViewsPerWorld와 같은 수).
constexpr usize ViewSlots = 8;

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
        view.id = id;
        return true;
    }

    void OnSceneViewDrawn() noexcept override {
        ++drawn;
        if (releaseOnDrawn != nullptr) {
            releaseOnDrawn->Reset();
        }
    }

    uint32 fillCalls = 0;
    uint32 drawn = 0;
    render::ViewId lastId{};
    SceneViewRegistration* releaseOnDrawn = nullptr;

private:
    double mark_;
    bool fills_;
};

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

} // namespace scene_view_registry_tests_file
