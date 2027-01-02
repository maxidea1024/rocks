#include "ScreenCanvasTestSupport.h"

#include <Core/Error.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Font/FontModule.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/LocalPlayer.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <Gameplay/ScreenHitTarget.h>
#include <Object/PropertyPath.h>
#include <ScreenCanvas/Private/ScreenCanvasComponentPainter.h>
#include <ScreenCanvas/Private/ScreenCanvasLayer.h>
#include <ScreenCanvas/ScreenCanvasSource.h>
#include <ScreenCanvas/ScreenCanvasSubsystem.h>
#include <ScreenCanvasBase/ScreenCanvasBaseModule.h>
#include <ScreenCanvasBase/ScreenCanvasComponent.generated.h>
#include <ScreenCanvasBase/ScreenCanvasComponentList.h>
#include <ScriptRuntime/Tests/EngineSchemaTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <UiWorld/ShowPlayerScreens.h>
#include <UiWorld/WorldWidgetSubsystem.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// Sparks로 화면에 그리기의 시험이다(Docs/Design/ScreenCanvas 12장). 빌드가 만든 schema로 컴파일한
// 컴포넌트를 게임 World에 놓는다. ScreenCanvas 모듈에는 리플렉션 형식이 없으므로, 여기서 컴파일되는
// 스크립트는 그 모듈이 없는 서버에서도 컴파일된다.
namespace rocks::screen_canvas_tests {

namespace {

using test::script_runtime::Compiled;
using test::script_runtime::FailWith;
using test::script_runtime::NamedProgram;
using test::script_world::Logs;

// Mode: 1 모든 함수, 2 오류를 돌려줌, 3 자르기를 남기고 중단, 4 짝이 없는 Pop, 5 자기를 끔,
// 6 자기를 파괴, 7 저장한 다른 표시의 함수를 부름, 8 누르면 자기를 파괴.
constexpr StringView MarkProgram = R"(class Mark : ScreenCanvasComponent {
    var Mode: int = 0;
    var Draws: int = 0;
    var Width: int = 0;
    var Player: int = -1;
    var HasController: int = 0;
    var Pressed: int = 0;
    var Released: int = 0;
    var Disabled: int = 0;
    var Found: int = -1;
    var InFront: int = 0;
    var Ray: int = 0;
    var Ready: int = 0;
    var Art: Soft<Texture>? = null;
    var Paint: Soft<MaterialBase>? = null;
    var Other: Mark? = null;

    override fn ReceiveDrawScreen(info: ScreenDrawInfo): Result<void> {
        Draws += 1;
        Width = Math.RoundToInt(info.Size.X);
        Player = int(info.PlayerIndex);
        if (info.Controller != null) { HasController = 1; }
        if (Mode == 1) { DrawEverything(); }
        if (Mode == 2) { return Error.Failed; }
        if (Mode == 3) {
            PushClip(vec2(0.0, 0.0), vec2(1.0, 1.0));
            Found = Math.Div(Found, Mode - 3);
        }
        if (Mode == 4) { Pop(); }
        if (Mode == 5) { _ = SetEnabled(false); }
        if (Mode == 6) { RequestDestroy(); }
        if (Mode == 7) {
            if (let target = Other) { target.FillRect(vec2(0.0, 0.0), vec2(9.0, 9.0), Color(R: 1.0, A: 1.0)); }
        }
        FillRect(vec2(10.0, 10.0), vec2(20.0, 30.0), Color(R: 1.0, A: 1.0));
        AddHitArea("Mark", vec2(10.0, 10.0), vec2(20.0, 30.0), ScreenHitOptions());
    }

    override fn ReceiveHitArea(hit: ScreenAreaHit): Result<void> {
        if (hit.Kind == ScreenHitEventKind.Pressed && hit.Button == "LeftMouseButton" && hit.Name == "Mark") {
            Pressed += 1;
            if (Mode == 8) { RequestDestroy(); }
        }
        if (hit.Kind == ScreenHitEventKind.Released && hit.Inside && !hit.Cancelled) { Released += 1; }
    }

    on Disable() {
        Disabled += 1;
    }

    fn DrawEverything() {
        let white = Color(R: 1.0, G: 1.0, B: 1.0, A: 1.0);
        let style = ScreenTextStyle(Size: 12.0, CenterX: true, Shadow: true, Tint: white);
        let image = ScreenImageStyle(Rotation: 45.0, Blend: ScreenBlend.Additive);
        let points: Array<vec2> = [vec2(1.0, 2.0), vec2(8.0, 3.0), vec2(4.0, 9.0)];
        let corners: Array<ScreenTrianglePoint> = [
            ScreenTrianglePoint(Position: vec2(1.0, 1.0), Tint: white),
            ScreenTrianglePoint(Position: vec2(9.0, 1.0), Uv: vec2(1.0, 0.0), Tint: white),
            ScreenTrianglePoint(Position: vec2(1.0, 9.0), Uv: vec2(0.0, 1.0), Tint: white)];
        DrawText("Text", vec2(5.0, 5.0), style);
        let size = MeasureText("Text", style);
        DrawLine(vec2(0.0, 0.0), size, white, 1.0);
        DrawDashedLine(vec2(0.0, 0.0), vec2(40.0, 20.0), white, 4.0, 1.0);
        DrawPolyline(points, white, 2.0);
        PushClip(vec2(0.0, 0.0), vec2(100.0, 50.0));
        PushTransform(vec2(5.0, 6.0), 90.0, vec2(2.0, 1.0));
        DrawBox(vec2(1.0, 1.0), vec2(8.0, 8.0), white, 1.0, 0.0);
        Pop();
        Pop();
        FillPolygon(vec2(20.0, 20.0), vec2(5.0, 5.0), 6, white);
        FillTriangles(corners, ScreenBlend.Translucent);
        DrawTexture(Art, vec2(1.0, 1.0), vec2(9.0, 9.0), image);
        DrawMaterial(Paint, vec2(1.0, 1.0), vec2(9.0, 9.0), ScreenImageStyle());
        DrawTriangles(Art, corners, ScreenBlend.Modulate);
        DrawMaterialTriangles(Paint, corners);
        if (Preload(Art) || PreloadMaterial(Paint)) { Ready = 1; }
        let at = Project(vec3(0.0, 0.0, 100.0));
        if (at.InFront) { InFront = 1; }
        if (let through = Deproject(vec2(5.0, 5.0)).Value) {
            if (through.Direction.Length() > 0.5) { Ray = 1; }
        }
        Found = SelectActors(vec2(0.0, 0.0), vec2(200.0, 100.0), null, false, false).AliveCount();
    }
}

class Silent : ScreenCanvasComponent {
}
)";

constexpr StringView MarkNames[] = {
    "Mark",          "Mark.Mode",     "Mark.Draws",         "Mark.Width",   "Mark.Player",
    "Mark.Released", "Mark.Disabled", "Mark.HasController", "Mark.Pressed", "Mark.Found",
    "Mark.InFront",  "Mark.Ray",      "Mark.Ready",         "Mark.Art",     "Mark.Paint",
    "Mark.Other",    "Silent"};

constexpr NamedProgram MarkScript{.text = MarkProgram, .names = MarkNames};

// 프로그램이 쓰는 엔진 모듈의 선언이다.
constexpr StringView MarkSchemas[] = {
    "ScriptRuntime.sparkbind.json5",   "Collision.sparkbind.json",
    "CoreTypeBindings.sparkbind.json", "Font.sparkbind.json",
    "Gameplay.sparkbind.json",         "InputActions.sparkbind.json",
    "Material.sparkbind.json",         "ScreenCanvasBase.sparkbind.json",
    "ScriptWorld.sparkbind.json",      "ScriptWorld.sparkbind.json5",
    "Texture.sparkbind.json",          "World.sparkbind.json"};

constexpr double Frame = 1.0 / 60.0;
constexpr Vec2 PlayerScreenSize(ViewWidth, ViewHeight);
constexpr input::InputKey ClickButton = input::InputKey::FromMouseButton(input::MouseButton::Left);

// 그릴 때 표시의 Draws를 적어 둘의 차례를 본다.
class OrderSource final : public ScreenCanvasSource {
public:
    void DrawScreen(ScreenCanvas&) noexcept override {
        seen = read(context);
    }

    int64 (*read)(void* context) noexcept = nullptr;
    void* context = nullptr;
    int64 seen = -1;
};

// 플레이어 하나와 PlayerController, 스크립트 session이 있는 게임 World다. withScreen이 거짓이면
// 전용 서버처럼 ScreenCanvas 모듈의 것이 없다.
struct MarkBench {
    explicit MarkBench(bool withScreen = true) noexcept
        : types(allocator), modules(types, allocator), names(allocator), compiled(allocator),
          reloaded(allocator), session(allocator), viewport(allocator, host) {
        ready = Prepare(withScreen);
    }

    ~MarkBench() noexcept {
        if (world) {
            CHECK(world->Shutdown());
            if (session.BoundWorld() == world.Get()) {
                CHECK(session.EndWorld(*world, ScriptWorldEnd::Travel));
            }

            world.Reset();
        }

        CHECK(session.Close());
        CHECK(modules.Unregister());
        CHECK(names.Shutdown());
    }

    const sparks::BytecodeModule* Compile(Compiled& target) noexcept {
        for (const StringView file : MarkSchemas) {
            if (!test::script_runtime::detail::AddSchemaFile(allocator, target, file)) {
                return nullptr;
            }
        }

        return test::script_runtime::CompileNamed(allocator, target, MarkScript, StringView());
    }

    bool Prepare(bool withScreen) noexcept {
        if (!names.Initialize() || !RegisterGameplayTypes(modules) ||
            !ui::RegisterUiWorldTypes(modules) || !RegisterFontTypes(modules) ||
            !RegisterScriptWorldTypes(modules) || !RegisterScreenCanvasBaseTypes(modules)) {
            return FailWith("register", "types");
        }

        const sparks::BytecodeModule* const module = Compile(compiled);
        StringBuilder<256> reason(allocator);
        if (module == nullptr || !session.AddModule(*module, reason)) {
            return FailWith("session", reason.View());
        }

        const WorldSubsystemType subsystems[] = {
            ScriptWorldSubsystem::Type(), GameplayWorldSubsystem::Type(),
            ScreenCanvasComponentList::Type(), ui::WorldWidgetSubsystem::Type(),
            ScreenCanvasSubsystem::Type()};
        WorldDesc desc;
        desc.name = "ScreenMarks";
        desc.context = {0x53434d4b, 1};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, withScreen ? 5 : 3);
        desc.objects.names = &names;
        desc.outerSubsystems = {&test::script_world::FindSession, &session};
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!made || !made.Value()->Initialize() || !made.Value()->BeginPlay()) {
            return FailWith("world", "start");
        }

        world = Move(made.Value());
        auto spawned = world->SpawnActor<Actor>();
        auto controls = world->SpawnActor<PlayerController>();
        if (!spawned || !controls) {
            return FailWith("world", "actors");
        }

        player = spawned.Value();
        controller = controls.Value();
        if (!world->With<PlayerController>(controller, [&](PlayerController& value) noexcept {
                value.SetPlayer(player, nullptr, 0);
            })) {
            return FailWith("world", "player");
        }

        return !withScreen ||
               (viewport.Create() && viewport.Resize(200, 100, 1.0f) &&
                viewport.AddPlayerLayer(player) &&
                world->GetSubsystem<ui::WorldWidgetSubsystem>()->SetPlayerView(0, View()));
    }

    static ui::WorldWidgetPlayerView View() noexcept {
        ui::WorldWidgetPlayerView view;
        view.viewProjection = LayerView().viewProjection;
        view.rectSize = PlayerScreenSize;
        return view;
    }

    // 새 Actor에 className 컴포넌트를 더한다. Tick 전이면 아직 시작하지 않았다.
    ObjectHandle Add(StringView className = "Mark") noexcept {
        auto actor = world->SpawnActor<Actor>();
        owner = actor ? actor.Value() : ObjectHandle{};
        auto added = world->AddComponent(owner, MarkScript.ClassId(className));
        CHECK(added);
        return added ? added.Value() : ObjectHandle{};
    }

    bool Tick() noexcept {
        return world->Tick(Frame).IsOk();
    }

    bool Draw() noexcept {
        return ui::ShowPlayerScreens(world.Get(), viewport, {}).IsOk();
    }

    // 화면에 걸린 기록의 수다.
    usize Shown() const noexcept {
        const auto drawing = viewport.ScreenDrawing(player);
        return drawing ? ui::ElementCast<ScreenCanvasLayer>(drawing.Get())->Shown().Boxes().Size()
                       : 0;
    }

    int64 Read(ObjectHandle mark, StringView field) noexcept {
        const PathStep step{MarkScript.IdOf(field)};
        FieldValue value(allocator);
        CHECK((PathRead(world->Objects(), world->Access(), mark,
                        PropertyPath{Span<const PathStep>(&step, 1)}, value)));
        return value.signedInteger;
    }

    void Write(ObjectHandle mark, StringView field, const FieldValue& value) noexcept {
        CHECK(test::script_runtime::SetFieldValue(world->Objects(), world->Access(), mark,
                                                  MarkScript.IdOf(field), value));
    }

    void SetMode(ObjectHandle mark, int64 mode) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Int64;
        value.signedInteger = mode;
        Write(mark, "Mark.Mode", value);
    }

    void SetAsset(ObjectHandle mark, StringView field, AssetId asset) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::SoftObjectReference;
        value.guid = asset.value;
        Write(mark, field, value);
    }

    template <class Body>
    void With(ObjectHandle mark, Body&& body) noexcept {
        CHECK(world->With<ScreenCanvasComponent>(mark, Forward<Body>(body)));
    }

    bool Click(Vec2 at, bool press) noexcept {
        ScreenHitTarget* const target =
            world->GetSubsystem<GameplayWorldSubsystem>()->GetScreenHitTarget();
        bool answer = false;
        CHECK(target != nullptr &&
              world->With<PlayerController>(controller, [&](PlayerController& value) noexcept {
                  const ScreenPointer pointer{.position = at, .isOver = true};
                  answer = press ? target->PressScreen(value, pointer, ClickButton)
                                 : target->ReleaseScreen(value, pointer, ClickButton, false);
              }));
        return answer;
    }

    CanvasSettings settings;
    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    Compiled compiled;
    Compiled reloaded;
    ScriptSession session;
    IdleViewportHost host;
    UniquePtr<World> world;
    GameViewportUi viewport;
    ObjectHandle player;
    ObjectHandle controller;
    // 마지막 Add의 Actor다.
    ObjectHandle owner;
    bool ready = false;
};

} // namespace

// 시작하고 켜져 있는 동안만 불린다. 재정의하지 않은 컴포넌트는 조용히 지나간다.
TEST(ScreenCanvasComponent_DrawsWhileEnabled) {
    Logs logs;
    MarkBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle mark = bench.Add();
    const ObjectHandle actor = bench.owner;
    (void)bench.Add("Silent");
    REQUIRE(bench.Tick() && bench.Draw());
    CHECK(bench.Read(mark, "Mark.Draws") == 1 && bench.Shown() == 1);
    CHECK(bench.Read(mark, "Mark.Width") == 200 && bench.Read(mark, "Mark.Player") == 0);
    CHECK(bench.Read(mark, "Mark.HasController") == 1);

    bench.With(mark, [](ScreenCanvasComponent& value) noexcept { CHECK(value.SetEnabled(false)); });
    REQUIRE(bench.Draw());
    CHECK(bench.Read(mark, "Mark.Draws") == 1 && bench.Shown() == 0);
    CHECK(bench.Read(mark, "Mark.Disabled") == 1);
    bench.With(mark, [](ScreenCanvasComponent& value) noexcept { CHECK(value.SetEnabled(true)); });
    REQUIRE(bench.Draw());
    CHECK(bench.Read(mark, "Mark.Draws") == 2 && bench.Shown() == 1);

    // 주인 Actor를 꺼도 그리지 않는다.
    CHECK(bench.world->With<Actor>(actor,
                                   [](Actor& value) noexcept { CHECK(value.SetEnabled(false)); }));
    REQUIRE(bench.Draw());
    CHECK(bench.Read(mark, "Mark.Draws") == 2 && bench.Shown() == 0);
    CHECK(bench.world->With<Actor>(actor,
                                   [](Actor& value) noexcept { CHECK(value.SetEnabled(true)); }));
    REQUIRE(bench.Draw() && bench.Shown() == 1);

    REQUIRE(bench.world->DestroyActor(actor));
    REQUIRE(bench.Draw());
    CHECK(bench.Shown() == 0);
    CHECK(logs.Warnings() == 0);
}

// 모든 함수가 실제 bridge에 링크되고 돈다. 에셋은 읽는 중이어도 오류가 아니다.
TEST(ScreenCanvasComponent_CallsEveryFunction) {
    Logs logs;
    MarkBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle mark = bench.Add();
    bench.SetMode(mark, 1);
    REQUIRE(bench.Tick() && bench.Draw());
    // null 에셋은 그리지 않는다.
    CHECK(bench.Read(mark, "Mark.Draws") == 1 && bench.Read(mark, "Mark.Ready") == 0);
    CHECK(bench.Read(mark, "Mark.Ray") == 1 && bench.Read(mark, "Mark.InFront") == 1);
    CHECK(bench.Read(mark, "Mark.Found") == 0);
    CHECK(bench.Shown() > 5);
    CHECK(logs.Warnings() == 0);

    bench.SetAsset(mark, "Mark.Art", TextureAsset);
    bench.SetAsset(mark, "Mark.Paint", MaterialAsset);
    REQUIRE(bench.Draw());
    CHECK(bench.Read(mark, "Mark.Draws") == 2);
    CHECK(logs.Errors() == 0);
}

// priority가 작은 것부터, C++ 소스와 한 줄로 그린다. 바꾸면 다음 그리기부터 따른다.
TEST(ScreenCanvasComponent_SharesTheOrder) {
    struct Reader {
        MarkBench& bench;
        ObjectHandle mark;
    };

    MarkBench bench;
    REQUIRE(bench.ready);
    Reader reader{bench, bench.Add()};
    REQUIRE(bench.Tick());
    OrderSource source;
    source.context = &reader;
    source.read = [](void* context) noexcept -> int64 {
        const Reader& from = *static_cast<const Reader*>(context);
        return from.bench.Read(from.mark, "Mark.Draws");
    };
    REQUIRE(bench.world->GetSubsystem<ScreenCanvasSubsystem>()->AddSource(source, 1));
    REQUIRE(bench.Draw());
    CHECK(source.seen == 1);
    bench.With(reader.mark, [](ScreenCanvasComponent& value) noexcept { value.priority = 2; });
    REQUIRE(bench.Draw());
    CHECK(source.seen == 1);
    bench.With(reader.mark, [](ScreenCanvasComponent& value) noexcept { value.priority = 0; });
    REQUIRE(bench.Draw());
    CHECK(source.seen == 3);
}

// 오류와 중단, 짝이 맞지 않는 범위는 한 번 알리고, 다음 소스로 새지 않는다.
TEST(ScreenCanvasComponent_ReportsBadScripts) {
    Logs logs;
    MarkBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle failing = bench.Add();
    bench.SetMode(failing, 2);
    const ObjectHandle aborting = bench.Add();
    bench.SetMode(aborting, 3);
    const ObjectHandle popping = bench.Add();
    bench.SetMode(popping, 4);
    (void)bench.Add();
    REQUIRE(bench.Tick() && bench.Draw());
    // 오류를 돌려준 것과 중단한 것은 상자를 그리기 전에 끝난다.
    CHECK(bench.Shown() == 2);
    CHECK(logs.Contains("ReceiveDrawScreen of a screen canvas component failed"));
    CHECK(logs.Contains("does not pair PushClip and PushTransform with Pop"));
    const uint32 warnings = logs.Warnings();
    bench.SetMode(aborting, 0);
    REQUIRE(bench.Draw());
    CHECK(bench.Shown() == 3 && logs.Warnings() == warnings);
}

// 그리는 도중에 자기를 끄거나 파괴해도 된다. 그리지 않는 컴포넌트의 함수는 아무것도 하지 않는다.
TEST(ScreenCanvasComponent_ChangesItselfWhileDrawing) {
    Logs logs;
    MarkBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle disabling = bench.Add();
    bench.SetMode(disabling, 5);
    const ObjectHandle destroying = bench.Add();
    bench.SetMode(destroying, 6);
    const ObjectHandle calling = bench.Add();
    bench.SetMode(calling, 7);
    FieldValue other(bench.allocator);
    other.kind = ValueKind::WeakObjectReference;
    other.reference = disabling;
    bench.Write(calling, "Mark.Other", other);
    REQUIRE(bench.Tick() && bench.Draw());
    // 셋 모두 이번 그림은 남고, 다른 표시에 부른 그리기는 빠진다.
    CHECK(bench.Shown() == 3);
    CHECK(logs.Contains("is ignored outside its own ReceiveDrawScreen"));
    REQUIRE(bench.Draw());
    CHECK(bench.Shown() == 1);
    CHECK(bench.Read(disabling, "Mark.Draws") == 1 && bench.Read(calling, "Mark.Draws") == 2);
}

// 누름과 놓음이 오고, 꺼졌거나 없어진 컴포넌트에는 오지 않는다.
TEST(ScreenCanvasComponent_ReceivesHitAreas) {
    Logs logs;
    MarkBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle mark = bench.Add();
    REQUIRE(bench.Tick() && bench.Draw());
    CHECK(bench.Click({20, 20}, true) && bench.Click({20, 20}, false));
    CHECK(bench.Read(mark, "Mark.Pressed") == 1 && bench.Read(mark, "Mark.Released") == 1);
    CHECK(!bench.Click({100, 20}, true));

    bench.With(mark, [](ScreenCanvasComponent& value) noexcept { CHECK(value.SetEnabled(false)); });
    // 다시 그리기 전이라 영역은 남아 있지만 꺼진 컴포넌트는 부르지 않는다.
    (void)bench.Click({20, 20}, true);
    (void)bench.Click({20, 20}, false);
    CHECK(bench.Read(mark, "Mark.Pressed") == 1);

    bench.With(mark, [](ScreenCanvasComponent& value) noexcept { CHECK(value.SetEnabled(true)); });
    bench.SetMode(mark, 8);
    REQUIRE(bench.Draw());
    (void)bench.Click({20, 20}, true);
    (void)bench.Click({20, 20}, false);
    REQUIRE(bench.Draw());
    CHECK(bench.Shown() == 0 && !bench.Click({20, 20}, true));
    CHECK(logs.Warnings() == 0);
}

// 그리는 도중에 생긴 컴포넌트는 다음 그림부터 나온다.
TEST(ScreenCanvasComponent_AppearsAfterTheDrawing) {
    Logs logs;
    MarkBench bench;
    REQUIRE(bench.ready && bench.Tick());
    OrderSource source;
    source.context = &bench;
    source.read = [](void* context) noexcept -> int64 {
        (void)static_cast<MarkBench*>(context)->Add();
        return 0;
    };
    auto& canvases = *bench.world->GetSubsystem<ScreenCanvasSubsystem>();
    REQUIRE(canvases.AddSource(source));
    REQUIRE(bench.Draw());
    CHECK(source.seen == 0 && bench.Shown() == 0);
    REQUIRE(canvases.RemoveSource(source));
    REQUIRE(bench.Tick() && bench.Draw());
    CHECK(bench.Shown() == 1 && logs.Warnings() == 0);
}

// 플레이어마다 한 번 부르고 그 플레이어의 것을 알린다.
TEST(ScreenCanvasComponent_DrawsForEachPlayer) {
    MarkBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle mark = bench.Add();
    auto second = bench.world->SpawnActor<Actor>();
    REQUIRE(second && bench.viewport.AddPlayerLayer(second.Value()));
    ui::WorldWidgetPlayerView view = MarkBench::View();
    view.rectSize = Vec2(ViewWidth * 0.5f, ViewHeight);
    REQUIRE(bench.world->GetSubsystem<ui::WorldWidgetSubsystem>()->SetPlayerView(1, view));
    REQUIRE(bench.Tick() && bench.Draw());
    CHECK(bench.Read(mark, "Mark.Draws") == 2);
    CHECK(bench.Read(mark, "Mark.Player") == 1 && bench.Read(mark, "Mark.Width") == 100);
}

// 스크립트의 값은 C++로 그린 것과 같은 기록이 된다.
TEST(ScreenCanvasComponentPainter_MatchesTheCanvas) {
    const LinearColor tint{0.25f, 0.5f, 0.75f, 0.5f};
    const ScreenTrianglePoint points[] = {{Vec2(1, 1), Vec2(0, 0), tint},
                                          {Vec2(9, 1), Vec2(1, 0), tint},
                                          {Vec2(1, 9), Vec2(0, 1), tint}};
    const ScreenVertex vertices[] = {
        {{1, 1}, tint, {0, 0}}, {{9, 1}, tint, {1, 0}}, {{1, 9}, tint, {0, 1}}};
    const Vec2 line[] = {Vec2(1, 2), Vec2(8, 3), Vec2(4, 9)};
    CanvasBench script;
    SoftObjectRef<Texture> texture(script.allocator);
    texture.asset = TextureAsset;
    SoftObjectRef<MaterialBase> material(script.allocator);
    material.asset = MaterialAsset;
    ScreenCanvas drawn(script.target);
    ScreenCanvasComponentPainter painter(drawn, script.allocator);
    ScreenImageStyle style;
    style.uvEnd = Vec2(0.5f, 1.0f);
    style.color = tint;
    style.rotation = 30.0f;
    style.pivot = Vec2(0.0f, 1.0f);
    style.blend = ScreenBlend::Additive;
    ScreenTextStyle text(script.allocator);
    text.size = 20.0f;
    text.scale = 2.0f;
    text.color = tint;
    text.centerX = true;
    text.shadow = true;
    painter.PushTransform(Vec2(5, 6), 90.0f, Vec2(2, 1));
    painter.PushClip(Vec2(1, 2), Vec2(30, 40));
    painter.DrawText("Text", Vec2(5, 5), text);
    painter.DrawLine(Vec2(0, 0), Vec2(9, 0), tint, 2.0f);
    painter.DrawDashedLine(Vec2(0, 0), Vec2(9, 5), tint, 2.0f, 1.0f);
    painter.DrawPolyline(line, tint, 2.0f);
    painter.Pop();
    painter.FillRect(Vec2(1, 2), Vec2(3, 4), tint);
    painter.DrawBox(Vec2(1, 2), Vec2(30, 40), tint, 2.0f, 0.0f);
    painter.Pop();
    painter.FillPolygon(Vec2(20, 20), Vec2(5, 6), 6, tint);
    painter.FillTriangles(points, ScreenBlend::Modulate);
    painter.DrawTexture(texture, Vec2(1, 2), Vec2(3, 4), style);
    painter.DrawMaterial(material, Vec2(1, 2), Vec2(3, 4), ScreenImageStyle{});
    painter.DrawTriangles(texture, points, ScreenBlend::Opaque);
    painter.DrawMaterialTriangles(material, points);
    CHECK(painter.Finish() && drawn.FirstError() == ErrorCode::None);

    CanvasBench direct;
    ScreenCanvas canvas(direct.target);
    {
        const auto placed = canvas.Transform({0.0f, -1.0f, 2.0f, 0.0f, 5.0f, 6.0f});
        {
            const auto clipped = canvas.Clip({Vec2(1, 2), Vec2(31, 42)});
            ScreenTextOptions options;
            options.font.size = 20.0f;
            options.scale = 2.0f;
            options.color = tint;
            options.centerX = true;
            options.shadow = true;
            canvas.DrawText("Text", Vec2(5, 5), options);
            canvas.DrawLine(Vec2(0, 0), Vec2(9, 0), tint, 2.0f);
            canvas.DrawDashedLine(Vec2(0, 0), Vec2(9, 5), tint, 2.0f, 1.0f);
            canvas.DrawPolyline(line, tint, 2.0f);
        }

        canvas.FillRect({Vec2(1, 2), Vec2(4, 6)}, tint);
        canvas.DrawBox({Vec2(1, 2), Vec2(31, 42)}, tint, 2.0f, 0.0f);
    }

    canvas.FillPolygon(Vec2(20, 20), Vec2(5, 6), 6, tint);
    canvas.FillTriangles(vertices, ui::PaintBlend::Modulate);
    canvas.DrawTexture(TextureAsset, {Vec2(1, 2), Vec2(4, 6)},
                       {.uvEnd = Vec2(0.5f, 1.0f),
                        .color = tint,
                        .rotation = 30.0f,
                        .pivot = Vec2(0.0f, 1.0f),
                        .blend = ui::PaintBlend::Additive});
    canvas.DrawMaterial(MaterialAsset, {Vec2(1, 2), Vec2(4, 6)});
    canvas.DrawTriangles(TextureAsset, vertices, ui::PaintBlend::Opaque);
    canvas.DrawMaterialTriangles(MaterialAsset, vertices);
    REQUIRE(script.Boxes().Size() == direct.Boxes().Size());
    for (usize index = 0; index < script.Boxes().Size(); ++index) {
        const ui::PaintBox& one = script.Boxes()[index];
        const ui::PaintBox& other = direct.Boxes()[index];
        // 90도의 사인과 코사인은 반올림하므로 자리는 가까우면 같다.
        const Box2<float> place = direct.RectAt(index);
        CHECK(IsRect(script.RectAt(index), place.min, place.max));
        CHECK(one.color == other.color && one.blend == other.blend);
        CHECK(one.resource == other.resource && one.material == other.material);
        CHECK(one.uvStart == other.uvStart && one.uvEnd == other.uvEnd);
        CHECK(one.hasClip == other.hasClip);
    }

    CHECK(script.list.Points().Size() == direct.list.Points().Size());
}

// 남긴 범위는 다음 그림으로 새지 않는다. 잘못된 에셋은 그 그림만 빠진다.
TEST(ScreenCanvasComponentPainter_EndsWhatIsLeft) {
    CanvasBench bench;
    {
        ScreenCanvas canvas(bench.target);
        ScreenCanvasComponentPainter painter(canvas, bench.allocator);
        painter.PushClip(Vec2(0, 0), Vec2(1, 1));
        painter.PushTransform(Vec2(50, 0), 0.0f, Vec2(1, 1));
        CHECK(!painter.Finish());
    }

    {
        ScreenCanvas canvas(bench.target);
        ScreenCanvasComponentPainter painter(canvas, bench.allocator);
        painter.Pop();
        painter.FillRect(Vec2(1, 2), Vec2(3, 4), Red);
        CHECK(!painter.Finish() && canvas.FirstError() == ErrorCode::None);
        REQUIRE(bench.Boxes().Size() == 1);
        CHECK(!bench.Boxes()[0].hasClip && IsRect(bench.RectAt(0), {1, 2}, {4, 6}));
    }

    // 머티리얼을 텍스처로 그리지 못하고, null은 오류가 아니다.
    ScreenCanvas canvas(bench.target);
    ScreenCanvasComponentPainter painter(canvas, bench.allocator);
    SoftObjectRef<Texture> texture(bench.allocator);
    painter.DrawTexture(texture, Vec2(1, 2), Vec2(3, 4), {});
    CHECK(canvas.FirstError() == ErrorCode::None && !painter.Preload(texture));
    texture.asset = MaterialAsset;
    painter.DrawTexture(texture, Vec2(1, 2), Vec2(3, 4), {});
    CHECK(canvas.FirstError() == ErrorCode::InvalidArgument && bench.Boxes().Size() == 1);
}

// 프로그램을 다시 읽어도 그림과 누름이 이어진다.
TEST(ScreenCanvasComponent_SurvivesReload) {
    Logs logs;
    MarkBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle mark = bench.Add();
    REQUIRE(bench.Tick() && bench.Draw() && bench.Shown() == 1);
    const sparks::BytecodeModule* const module = bench.Compile(bench.reloaded);
    REQUIRE(module != nullptr);
    const sparks::BytecodeModule* const program[] = {module};
    REQUIRE(bench.session.RequestReload(program, sparks::VmReloadExecutions::Cancel));
    REQUIRE(bench.Tick() && bench.Draw());
    CHECK(bench.Shown() == 1 && bench.Read(mark, "Mark.Draws") == 2);
    CHECK(bench.Click({20, 20}, true) && bench.Read(mark, "Mark.Pressed") == 1);
    CHECK(logs.Errors() == 0);
}

// 전용 서버처럼 그리는 쪽이 없으면 컴포넌트만 생기고 없어진다.
TEST(ScreenCanvasComponent_LivesWithoutTheScreen) {
    Logs logs;
    MarkBench bench(false);
    REQUIRE(bench.ready);
    const ObjectHandle mark = bench.Add();
    REQUIRE(bench.Tick());
    const auto& list = *bench.world->GetSubsystem<ScreenCanvasComponentList>();
    CHECK(list.Components().Size() == 1 && bench.Read(mark, "Mark.Draws") == 0);
    REQUIRE(bench.world->DestroyActor(bench.owner) && bench.Tick());
    CHECK(list.Components().IsEmpty() && logs.Warnings() == 0);
}

} // namespace rocks::screen_canvas_tests
