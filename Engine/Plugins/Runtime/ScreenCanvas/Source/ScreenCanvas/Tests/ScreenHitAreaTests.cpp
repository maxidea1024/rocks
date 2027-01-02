#include "ScreenCanvasTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/LocalPlayer.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <Gameplay/ScreenHitTarget.h>
#include <Platform/PlatformMath.h>
#include <ScreenCanvas/Private/ScreenCanvasLayer.h>
#include <ScreenCanvas/Private/ScreenHitList.h>
#include <ScreenCanvas/ScreenCanvasSource.h>
#include <ScreenCanvas/ScreenCanvasSubsystem.h>
#include <ScreenCanvas/ScreenHitEvent.h>
#include <UiWorld/ShowPlayerScreens.h>
#include <UiWorld/WorldWidgetSubsystem.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// 눌림 영역의 시험이다(Docs/Design/ScreenCanvas 6장). 플레이어의 화면은 창의 (20, 0)부터 160×100
// 픽셀이고, 영역의 좌표는 그 화면의 것이다. PlayerController가 부르는 차례는 Gameplay의
// PlayerPointerTests가 본다.
namespace rocks::screen_canvas_tests {

namespace {

constexpr Vec2 ScreenOrigin(20.0f, 0.0f);
constexpr Vec2 ScreenSize(160.0f, 100.0f);
constexpr input::InputKey LeftButton = input::InputKey::FromMouseButton(input::MouseButton::Left);
constexpr usize HitLogCapacity = 256;

// 온 순서대로 "<이름 첫 글자><p: 누름, r: 안에서 놓음, o: 밖에서 놓음, x: 취소된 놓음, e: 들어옴,
// l: 나감> "을 적는다.
struct HitLog {
    void Add(const ScreenHitEvent& event) noexcept {
        char edge = 'l';
        switch (event.kind) {
        case ScreenHitEventKind::Pressed:
            edge = 'p';
            break;
        case ScreenHitEventKind::Released:
            edge = event.cancelled ? 'x' : event.inside ? 'r' : 'o';
            break;
        case ScreenHitEventKind::Entered:
            edge = 'e';
            break;
        case ScreenHitEventKind::Left:
            break;
        }

        const char entry[] = {event.name.IsEmpty() ? '?' : event.name.Data()[0], edge, ' '};
        for (const char letter : entry) {
            if (size + 1 < HitLogCapacity) {
                text[size++] = letter;
            }
        }

        text[size] = '\0';
        last = event;
        last.name = {};
    }

    // 지금까지 적힌 것이 expected인지 보고 비운다.
    bool Take(const char* expected) noexcept {
        const bool same = StringView(text) == StringView(expected);
        size = 0;
        text[0] = '\0';
        return same;
    }

    char text[HitLogCapacity] = {};
    usize size = 0;
    ScreenHitEvent last;
};

struct HitArea {
    const char* name = nullptr;
    Box2<float> rect;
    ScreenHitOptions options;
};

// 정한 영역을 프레임마다 넣는 소스다.
class AreaSource final : public ScreenCanvasSource {
public:
    explicit AreaSource(HitLog& log) noexcept : log_(log) {
    }

    void DrawScreen(ScreenCanvas& canvas) noexcept override {
        const auto placed = canvas.Transform(transform);
        const auto clipped = canvas.Clip(clip);
        for (usize index = 0; index < count; ++index) {
            canvas.AddHitArea(areas[index].name, areas[index].rect, areas[index].options);
        }

        error = canvas.FirstError();
    }

    void OnHitArea(const ScreenHitEvent& event) noexcept override {
        log_.Add(event);
        if (removeFrom != nullptr) {
            CHECK(removeFrom->RemoveSource(*this));
            removeFrom = nullptr;
            // 이름은 이 호출이 끝날 때까지 남는다.
            CHECK(!event.name.IsEmpty() && event.name.Data()[0] == areas[0].name[0]);
        }
    }

    HitArea areas[3];
    usize count = 0;
    Box2<float> clip{Vec2{}, ScreenSize};
    ui::AffineTransform2D transform{};
    ErrorCode error = ErrorCode::None;
    // 처음 사건에서 자신을 뺀다.
    ScreenCanvasSubsystem* removeFrom = nullptr;

private:
    HitLog& log_;
};

// 플레이어 하나와 그 PlayerController가 있는 World다.
struct HitBench {
    HitBench() noexcept : types(allocator), modules(types, allocator), viewport(allocator, host) {
        const WorldSubsystemType subsystems[] = {GameplayWorldSubsystem::Type(),
                                                 ui::WorldWidgetSubsystem::Type(),
                                                 ScreenCanvasSubsystem::Type()};
        WorldDesc desc;
        desc.name = "ScreenHits";
        desc.context = {0x53434849, 1};
        desc.subsystems = Span<const WorldSubsystemType>(subsystems);
        if (!RegisterGameplayTypes(modules) || !ui::RegisterUiWorldTypes(modules)) {
            return;
        }

        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!made || !made.Value()->Initialize() || !made.Value()->BeginPlay()) {
            return;
        }

        world = Move(made.Value());
        auto owner = world->SpawnActor<Actor>();
        auto spawned = world->SpawnActor<PlayerController>();
        if (!owner || !spawned) {
            return;
        }

        player = owner.Value();
        controller = spawned.Value();
        ui::WorldWidgetPlayerView view;
        view.viewProjection = LayerView().viewProjection;
        view.rectMin = ScreenOrigin;
        view.rectSize = ScreenSize;
        ready = world->With<PlayerController>(controller,
                                              [&](PlayerController& value) noexcept {
                                                  value.SetPlayer(player, nullptr, 0);
                                              }) &&
                viewport.Create() && viewport.Resize(200, 100, 1.0f) &&
                viewport.AddPlayerLayer(player) &&
                world->GetSubsystem<ui::WorldWidgetSubsystem>()->SetPlayerView(0, view);
    }

    ~HitBench() noexcept {
        if (world) {
            CHECK(world->Shutdown());
        }
    }

    ScreenCanvasSubsystem& Canvases() noexcept {
        return *world->GetSubsystem<ScreenCanvasSubsystem>();
    }

    bool Draw() noexcept {
        return ui::ShowPlayerScreens(world.Get(), viewport, {}).IsOk();
    }

    static ScreenPointer At(Vec2 pixel, bool isOver = true) noexcept {
        return {.position = pixel + ScreenOrigin, .isOver = isOver};
    }

    template <class Body>
    bool Ask(Body&& body) noexcept {
        ScreenHitTarget* const target =
            world->GetSubsystem<GameplayWorldSubsystem>()->GetScreenHitTarget();
        bool answer = false;
        CHECK(target != nullptr);
        CHECK(target != nullptr &&
              world->With<PlayerController>(controller, [&](PlayerController& value) noexcept {
                  answer = body(*target, value);
              }));
        return answer;
    }

    bool Press(const ScreenPointer& at, input::InputKey key = LeftButton) noexcept {
        return Ask([&](ScreenHitTarget& target, PlayerController& value) noexcept {
            return target.PressScreen(value, at, key);
        });
    }

    bool Release(const ScreenPointer& at, bool cancelled = false,
                 input::InputKey key = LeftButton) noexcept {
        return Ask([&](ScreenHitTarget& target, PlayerController& value) noexcept {
            return target.ReleaseScreen(value, at, key, cancelled);
        });
    }

    bool MoveTo(const ScreenPointer& at) noexcept {
        return Ask([&](ScreenHitTarget& target, PlayerController& value) noexcept {
            return target.MoveOverScreen(value, at);
        });
    }

    void Cancel(const ScreenPointer& at) noexcept {
        (void)Ask([&](ScreenHitTarget& target, PlayerController& value) noexcept {
            target.CancelScreen(value, at);
            return true;
        });
    }

    // 화면에 걸린 기록의 수다.
    usize ShownBoxes() const noexcept {
        const auto drawing = viewport.ScreenDrawing(player);
        return drawing ? ui::ElementCast<ScreenCanvasLayer>(drawing.Get())->Shown().Boxes().Size()
                       : 0;
    }

    CanvasSettings settings;
    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    IdleViewportHost host;
    UniquePtr<World> world;
    GameViewportUi viewport;
    ObjectHandle player;
    ObjectHandle controller;
    HitLog log;
    bool ready = false;
};

} // namespace

// 영역은 보이지 않는다. 콘솔에서 켜면 바로 다음 그리기부터 테두리를 그린다.
TEST(ScreenHitArea_ShowsTheAreasOnRequest) {
    HitBench bench;
    REQUIRE(bench.ready);
    AreaSource source(bench.log);
    source.areas[0] = {"Play", {Vec2(10, 10), Vec2(50, 50)}, {}};
    source.count = 1;
    REQUIRE(bench.Canvases().AddSource(source));
    REQUIRE(bench.Draw());
    CHECK(bench.ShownBoxes() == 0);

    for (const bool shown : {true, false}) {
        REQUIRE(bench.settings.config->AddAssignment(config::ConfigLayer::Console, "test",
                                                     "screen_canvas.show_hit_areas",
                                                     shown ? "true" : "false"));
        REQUIRE(bench.settings.config->Sync());
        REQUIRE(bench.Draw());
        CHECK((bench.ShownBoxes() > 0) == shown);
    }
}

// 겹친 영역은 priority 순으로 받고 consumesInput에서 멈춘다. 놓음은 누른 영역에 온다.
TEST(ScreenHitArea_PressesInOrder) {
    HitBench bench;
    REQUIRE(bench.ready);
    AreaSource source(bench.log);
    const Box2<float> rect{Vec2(10, 10), Vec2(50, 50)};
    source.areas[0] = {"Low", rect, {}};
    source.areas[1] = {"Middle", rect, {.priority = 1}};
    source.areas[2] = {"Top", rect, {.consumesInput = false, .priority = 2}};
    source.count = 3;
    REQUIRE(bench.Canvases().AddSource(source));
    // 아직 그리지 않아 영역이 없다.
    CHECK(!bench.Press(HitBench::At({20, 20})) && bench.log.Take(""));
    REQUIRE(bench.Draw());

    CHECK(bench.Press(HitBench::At({20, 30})) && bench.log.Take("Tp Mp "));
    CHECK(bench.log.last.position == Vec2(20, 30) && bench.log.last.inside);
    CHECK(bench.log.last.key == LeftButton && bench.log.last.player == bench.player);
    CHECK(bench.log.last.controller == bench.controller);
    CHECK(bench.Release(HitBench::At({20, 30})) && bench.log.Take("Tr Mr "));
    // 다시 놓아도 보낼 곳이 없지만, 영역이 덮은 자리라 World에는 보내지 않는다.
    CHECK(bench.Release(HitBench::At({20, 30})) && bench.log.Take(""));

    // 밖에서 놓아도 누른 영역이 받는다. 화면 밖이나 UI 위에서 놓은 것은 안쪽이 아니다.
    CHECK(bench.Press(HitBench::At({20, 20})) && bench.log.Take("Tp Mp "));
    CHECK(bench.Release(HitBench::At({80, 20})) && bench.log.Take("To Mo "));
    CHECK(bench.Press(HitBench::At({20, 20})) && bench.log.Take("Tp Mp "));
    CHECK(bench.Release(HitBench::At({20, 20}, false)) && bench.log.Take("To Mo "));
    CHECK(bench.Press(HitBench::At({20, 20})) && bench.log.Take("Tp Mp "));
    CHECK(bench.Release(HitBench::At({20, 20}), true) && bench.log.Take("Tx Mx "));

    // 단추마다 따로 누른다.
    const auto right = input::InputKey::FromMouseButton(input::MouseButton::Right);
    CHECK(bench.Press(HitBench::At({20, 20})) && bench.log.Take("Tp Mp "));
    CHECK(!bench.Release(HitBench::At({80, 20}), false, right) && bench.log.Take(""));
    CHECK(bench.Release(HitBench::At({80, 20})) && bench.log.Take("To Mo "));

    // 오른쪽과 아래 변, 빈 자리는 밖이다.
    CHECK(!bench.Press(HitBench::At({50, 20})) && !bench.Press(HitBench::At({5, 5})));
    CHECK(!bench.Press(HitBench::At({20, 20}, false)) && bench.log.Take(""));

    // 막지 않는 영역만 있으면 World도 받는다.
    source.areas[0] = source.areas[2];
    source.count = 1;
    REQUIRE(bench.Draw());
    CHECK(!bench.Press(HitBench::At({20, 20})) && bench.log.Take("Tp "));
    CHECK(!bench.Release(HitBench::At({20, 20})) && bench.log.Take("Tr "));
}

// priority가 같으면 위에 그린 소스가, 한 소스 안에서는 먼저 넣은 것이 먼저다.
TEST(ScreenHitArea_UpperSourceComesFirst) {
    HitBench bench;
    REQUIRE(bench.ready);
    AreaSource below(bench.log);
    AreaSource above(bench.log);
    const Box2<float> rect{Vec2(10, 10), Vec2(50, 50)};
    below.areas[0] = {"Below", rect, {.consumesInput = false}};
    below.count = 1;
    above.areas[0] = {"First", rect, {.consumesInput = false}};
    above.areas[1] = {"Second", rect, {.consumesInput = false}};
    above.count = 2;
    REQUIRE(bench.Canvases().AddSource(above, 1));
    REQUIRE(bench.Canvases().AddSource(below));
    REQUIRE(bench.Draw());
    CHECK(!bench.Press(HitBench::At({20, 20})) && bench.log.Take("Fp Sp Bp "));
}

// 포인터가 멈춰 있어도 영역이 움직이면 들어오고 나간다. 손가락과 마우스는 따로다.
TEST(ScreenHitArea_EntersAndLeaves) {
    HitBench bench;
    REQUIRE(bench.ready);
    AreaSource source(bench.log);
    source.areas[0] = {"Area", {Vec2(10, 10), Vec2(50, 50)}, {}};
    source.count = 1;
    REQUIRE(bench.Canvases().AddSource(source));
    REQUIRE(bench.Draw());
    const ScreenPointer mouse = HitBench::At({80, 20});
    CHECK(!bench.MoveTo(mouse) && bench.log.Take(""));
    source.areas[0].rect = {Vec2(70, 10), Vec2(90, 50)};
    REQUIRE(bench.Draw());
    CHECK(bench.MoveTo(mouse) && bench.log.Take("Ae "));
    CHECK(bench.MoveTo(mouse) && bench.log.Take(""));

    ScreenPointer finger = mouse;
    finger.source = PointerHitSource::Touch;
    finger.finger = 1;
    CHECK(bench.MoveTo(finger) && bench.log.Take("Ae "));
    CHECK(bench.log.last.source == PointerHitSource::Touch && bench.log.last.finger == 1);
    CHECK(!bench.log.last.key.IsValid());
    finger.isOver = false;
    CHECK(!bench.MoveTo(finger) && bench.log.Take("Al "));
    CHECK(!bench.log.last.inside);
    CHECK(bench.MoveTo(mouse) && bench.log.Take(""));
    source.areas[0].rect = {Vec2(10, 10), Vec2(50, 50)};
    REQUIRE(bench.Draw());
    CHECK(!bench.MoveTo(mouse) && bench.log.Take("Al "));
}

// 넣지 않게 된 영역은 취소된 놓음과 나감을 받고, 그 단추를 놓을 때까지 World를 막는다.
TEST(ScreenHitArea_EndsWhenTheAreaIsGone) {
    HitBench bench;
    REQUIRE(bench.ready);
    AreaSource source(bench.log);
    source.areas[0] = {"Area", {Vec2(10, 10), Vec2(50, 50)}, {}};
    source.count = 1;
    REQUIRE(bench.Canvases().AddSource(source));
    REQUIRE(bench.Draw());
    const ScreenPointer at = HitBench::At({20, 20});
    CHECK(bench.Press(at) && bench.MoveTo(at) && bench.log.Take("Ap Ae "));
    source.count = 0;
    REQUIRE(bench.Draw());
    // 그리는 중에는 알리지 않는다.
    CHECK(bench.log.Take(""));
    CHECK(!bench.MoveTo(at) && bench.log.Take("Ax Al "));
    CHECK(bench.Release(at) && bench.log.Take(""));
    CHECK(!bench.Release(at) && bench.log.Take(""));

    // 없어진 프레임에 놓아도 취소다.
    source.count = 1;
    REQUIRE(bench.Draw());
    CHECK(bench.Press(at) && bench.log.Take("Ap "));
    source.count = 0;
    REQUIRE(bench.Draw());
    CHECK(bench.Release(at) && bench.log.Take("Ax "));

    // 입력을 잃으면 모두 끝난다.
    source.count = 1;
    REQUIRE(bench.Draw());
    CHECK(bench.Press(at) && bench.MoveTo(at) && bench.log.Take("Ap Ae "));
    bench.Cancel(at);
    CHECK(bench.log.Take("Ax Al "));
    bench.Cancel(at);
    CHECK(bench.log.Take(""));

    // 놓음을 받지 못한 채 다시 누르면 앞의 누름은 취소다.
    CHECK(bench.Press(at) && bench.log.Take("Ap "));
    CHECK(bench.Press(at) && bench.log.Take("Ax Ap "));
    CHECK(bench.Release(at) && bench.log.Take("Ar "));
}

// 호스트가 화면을 비우면 보이지 않는 영역은 눌리지 않는다.
TEST(ScreenHitArea_EndsWithTheHostView) {
    HitBench bench;
    REQUIRE(bench.ready);
    AreaSource source(bench.log);
    source.areas[0] = {"Area", {Vec2(10, 10), Vec2(50, 50)}, {}};
    source.count = 1;
    REQUIRE(bench.Canvases().AddSource(source));
    REQUIRE(bench.Draw());
    const ScreenPointer at = HitBench::At({20, 20});
    CHECK(bench.Press(at) && bench.log.Take("Ap "));
    bench.world->GetSubsystem<ui::WorldWidgetSubsystem>()->ClearPlayerView(0);
    REQUIRE(bench.Draw());
    CHECK(!bench.MoveTo(at) && bench.log.Take("Ax "));
    CHECK(bench.log.last.position == Vec2(20, 20));
    CHECK(bench.Release(at) && !bench.Press(at) && bench.log.Take(""));
}

// 뺀 소스에는 알리지 않는다. 사건을 받는 도중에 빼도 된다.
TEST(ScreenHitArea_ForgetsRemovedSources) {
    HitBench bench;
    REQUIRE(bench.ready);
    AreaSource source(bench.log);
    AreaSource below(bench.log);
    source.areas[0] = {"Area", {Vec2(10, 10), Vec2(50, 50)}, {}};
    source.areas[1] = {
        "Other", {Vec2(10, 10), Vec2(50, 50)}, {.consumesInput = false, .priority = -1}};
    source.count = 2;
    below.areas[0] = {"Below", {Vec2(10, 10), Vec2(50, 50)}, {.priority = -2}};
    below.count = 1;
    REQUIRE(bench.Canvases().AddSource(below));
    REQUIRE(bench.Canvases().AddSource(source));
    REQUIRE(bench.Draw());
    const ScreenPointer at = HitBench::At({20, 20});
    CHECK(bench.Press(at) && bench.MoveTo(at) && bench.log.Take("Ap Ae "));
    REQUIRE(bench.Canvases().RemoveSource(source));
    CHECK(bench.Release(at) && bench.log.Take(""));
    // 다시 그리기 전에도 뺀 소스의 영역은 없는 것과 같다.
    CHECK(bench.MoveTo(at) && bench.log.Take("Be "));

    source.areas[0].options.consumesInput = false;
    REQUIRE(bench.Canvases().AddSource(source));
    REQUIRE(bench.Draw());
    source.removeFrom = &bench.Canvases();
    CHECK(bench.Press(at) && bench.log.Take("Ap Bp "));
    CHECK(bench.Release(at) && bench.log.Take("Br "));
}

// PlayerController가 없어지면 그 누름을 끝낸다.
TEST(ScreenHitArea_EndsWithTheController) {
    HitBench bench;
    REQUIRE(bench.ready);
    AreaSource source(bench.log);
    source.areas[0] = {"Area", {Vec2(10, 10), Vec2(50, 50)}, {}};
    source.count = 1;
    REQUIRE(bench.Canvases().AddSource(source));
    REQUIRE(bench.Draw());
    const ScreenPointer at = HitBench::At({20, 20});
    CHECK(bench.Press(at) && bench.log.Take("Ap "));
    REQUIRE(bench.world->DestroyActor(bench.controller));
    REQUIRE(bench.world->Tick(1.0 / 60.0));
    CHECK(bench.log.Take("Ax "));
    CHECK(bench.log.last.controller == bench.controller);
}

// 영역은 넣을 때의 변환과 자르기를 따르고, 플레이어의 화면 밖은 눌리지 않는다.
TEST(ScreenHitArea_FollowsClipAndTransform) {
    HitBench bench;
    REQUIRE(bench.ready);
    AreaSource source(bench.log);
    source.areas[0] = {"Area", {Vec2(0, 0), Vec2(40, 20)}, {}};
    source.count = 1;
    // 90도 돌려 (60, 10)에 놓는다. 화면의 x 40–60, y 10–50을 차지한다.
    source.transform = {0, -1, 1, 0, 60, 10};
    // 변환한 좌표의 왼쪽 절반만 남긴다: 화면의 y 10–30이다.
    source.clip = {Vec2(0, 0), Vec2(20, 20)};
    REQUIRE(bench.Canvases().AddSource(source));
    REQUIRE(bench.Draw());
    CHECK(bench.Press(HitBench::At({50, 20})) && bench.log.Take("Ap "));
    CHECK(bench.Release(HitBench::At({50, 40})) && bench.log.Take("Ao "));
    CHECK(!bench.Press(HitBench::At({50, 40})) && !bench.Press(HitBench::At({70, 20})));

    source.transform = {};
    source.clip = {Vec2(-100, -100), Vec2(400, 400)};
    source.areas[0].rect = {Vec2(-50, 0), Vec2(400, 50)};
    REQUIRE(bench.Draw());
    CHECK(bench.Press(HitBench::At({0, 20})) && bench.log.Take("Ap "));
    CHECK(bench.Release(HitBench::At({-1, 20})) && bench.log.Take("Ao "));
    CHECK(!bench.Press(HitBench::At({-1, 20})) && !bench.Press(HitBench::At({160, 20})));
    CHECK(bench.log.Take(""));
}

// 잘못된 영역은 빠지고 오류가 남는다. 이름은 소스마다 따로다.
TEST(ScreenHitArea_RejectsBadAreas) {
    CanvasBench bench;
    HitLog log;
    AreaSource first(log);
    AreaSource second(log);
    ScreenHitList areas(bench.allocator);
    const Box2<float> rect{Vec2(0, 0), Vec2(10, 10)};
    {
        // 플레이어의 화면이 아니다.
        ScreenCanvas canvas(bench.target);
        canvas.AddHitArea("Area", rect);
        CHECK(canvas.FirstError() == ErrorCode::WrongContext);
    }

    bench.target.hits = &areas;
    REQUIRE(areas.Begin(ui::Geometry::Root(ScreenSize, {})));
    areas.BeginSource(first);
    {
        ScreenCanvas canvas(bench.target);
        canvas.AddHitArea("Area", rect);
        canvas.AddHitArea("area", rect);
        CHECK(canvas.FirstError() == ErrorCode::None && areas.Areas().Size() == 2);
        canvas.AddHitArea("Area", rect);
        CHECK(canvas.FirstError() == ErrorCode::AlreadyExists && areas.Areas().Size() == 2);
    }
    {
        ScreenCanvas canvas(bench.target);
        canvas.AddHitArea("", rect);
        CHECK(canvas.FirstError() == ErrorCode::InvalidArgument);
    }
    {
        ScreenCanvas canvas(bench.target);
        canvas.AddHitArea("NotANumber",
                          {Vec2(0, 0), Vec2(platform::PlatformMath::QuietNaN<float>(), 10)});
        CHECK(canvas.FirstError() == ErrorCode::InvalidArgument && areas.Areas().Size() == 2);
    }

    areas.BeginSource(second);
    ScreenCanvas canvas(bench.target);
    canvas.AddHitArea("Area", rect);
    CHECK(canvas.FirstError() == ErrorCode::None && areas.Areas().Size() == 3);
    char name[] = "a000";
    for (usize index = 3; index <= ScreenHitList::MaxAreas; ++index) {
        name[1] = static_cast<char>('0' + index / 256);
        name[2] = static_cast<char>('a' + index / 16 % 16);
        name[3] = static_cast<char>('a' + index % 16);
        canvas.AddHitArea(name, rect);
    }

    CHECK(canvas.FirstError() == ErrorCode::CapacityExceeded);
    CHECK(areas.Areas().Size() == ScreenHitList::MaxAreas);
}

} // namespace rocks::screen_canvas_tests
