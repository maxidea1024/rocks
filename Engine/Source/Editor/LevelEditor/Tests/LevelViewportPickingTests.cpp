#include "../Private/Viewport/LevelSelectionOutline.h"
#include "../Private/Viewport/LevelViewportPicking.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/ModuleRegistration.h>
#include <Object/NativeClass.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/ChildActorComponent.generated.h>
#include <World/ChildActorComponent.h>
#include <World/Lights/PointLightComponent.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/TriggerBox.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 레벨 viewport picking·외곽선 시험이다(Docs/Design/RocksStrata 42.9절 3–5·6): 대기열 상태(대기 →
// 실림 → 보냄, 거부 프레임 뒤 다시 실음), 출력 픽셀 변환(floor·자름), 도착 순 적용(앞 번호 늦은
// 결과 버림·잃은 결과가 뒤를 막지 않음·모르는 번호·Rejected 닫음), 레벨이 바뀐 뒤 옛 결과 무시,
// 점 고르기 규칙(자른 영역 가운데·비면 행 순서 첫 칸·모두 빔), id → actor(지난 generation·파괴
// 대기는 빈 곳), 편집 요소(트리거 볼륨 선 등) 고르기, 싣기 실패·잃은 결과, UE 클릭 규칙 표
// 전부(선택·기록 수·제목), 사각형 규칙(Replace·빈 결과 Clear·Shift Add·직교 Ctrl Remove·직교
// Ctrl+Shift Remove·원근 Ctrl Replace, Spawn 순서·중복 없음), 외곽선 표시 차이(고름·해제·컴포넌트
// 추가·아이콘 컴포넌트·레벨 바뀜·Unbind), 컴포넌트 고르기(47장 47.1절 — 그 Actor만 골라진 채 두 번
// 누르기, 컴포넌트가 골라졌으면 한 번 누르기, Ctrl·Shift, 직교 빼기, 나머지는 Subdued).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace level_viewport_picking_tests_file {

using editor::EditCommands;
using editor::EditDocuments;
using editor::EditorPickedItem;
using editor::EditorViewportButton;
using editor::EditorViewportClick;
using editor::EditorViewportMarquee;
using editor::EditorViewportModifiers;
using editor::LevelSelectionMarkSink;
using editor::LevelSelectionOutline;
using editor::LevelViewportComponentResolver;
using editor::LevelViewportElementResolver;
using editor::LevelViewportPickedHandler;
using editor::LevelViewportPicking;
using editor::LevelViewportPickState;
using editor::LevelViewportTerrainResolver;
using editor::WorldDocument;

namespace {

constexpr double PickFrameSeconds = 1.0 / 60.0;
// 시험 viewport 출력 크기(물리 픽셀)다.
constexpr IntVec2 PickViewSize(100, 50);
constexpr StringView ElementsTitle = "Clicking on Elements";
constexpr StringView BackgroundTitle = "Clicking Background";
constexpr StringView MarqueeTitle = "Marquee Select";
// 가짜 인스턴스 표의 칸 수다.
constexpr usize PickInstanceSlots = 8;
// 가짜 편집 요소 표를 남긴 packet 프레임 번호다.
constexpr uint64 PickElementFrame = 21;

// 정해 준 Actor를 누른 것으로 치는 Actor다.
class PickForwarder final : public Actor {
    ROCKS_NATIVE_TYPE(PickForwarder, Actor, 0x5069636b466f7277ull, 0x0000000000000001ull)

public:
    explicit PickForwarder(Allocator& allocator) noexcept : Actor(allocator) {
    }

    ObjectHandle PickTarget() const noexcept override {
        return target;
    }

    ObjectHandle target{};
};

// 편집 World 하나와 그 문서·명령, 가짜 인스턴스 표다(소멸: 문서 표 해제 → 문서 → World → 등록).
struct PickFixture {
    PickFixture() noexcept
        : types(allocator), modules(types, allocator), documents(allocator),
          commands(allocator, documents), picking(allocator) {
        registered = RegisterWorldTypes(modules).IsOk();
        auto token = RegisterNativeClass<PickForwarder>(types);
        registered = registered && token;
        if (token) {
            forwarderToken = token.Value();
            forwarderRegistered = true;
        }

        WorldDesc desc;
        desc.name = "LevelViewportPicking";
        desc.context = {0x4C5650494B31ull, 1u};
        desc.timeStep = {PickFrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return;
        }

        world = Move(created.Value());
        auto made = UniquePtr<WorldDocument>::TryMake(allocator, allocator, *world);
        if (made) {
            document = Move(made.Value());
        }
    }

    ~PickFixture() {
        picking.Bind(nullptr, nullptr, nullptr);
        if (document && started) {
            documents.Unregister(*document);
        }

        document.Reset();
        world.Reset();
        if (forwarderRegistered) {
            CHECK(types.Unregister(forwarderToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    bool Start() noexcept {
        if (!registered || !world || !document || !world->Initialize().IsOk() ||
            !document->Start().IsOk() || !documents.Register(*document).IsOk()) {
            return false;
        }

        started = true;
        picking.Bind(world.Get(), document.Get(), &commands);
        PickFixture* self = this;
        picking.SetResolver(LevelViewportComponentResolver::CreateLambda(
            [self](render::RenderInstanceId instance,
                   render::EditorPickInstanceSlot slot) noexcept {
                return self->Resolve(instance, slot);
            }));
        picking.SetElementResolver(LevelViewportElementResolver::CreateLambda(
            [self](uint64 frame, uint32 element) noexcept {
                return self->ResolveElement(frame, element);
            }));
        return true;
    }

    // 루트 BoxComponent를 가진 Actor를 Spawn하고 인스턴스 칸 slot에 그 컴포넌트를 건다(기록 없이).
    template <class T = Actor>
    ObjectHandle Spawn(usize slot) noexcept {
        auto spawned = world->SpawnActor<T>(SpawnParams{});
        if (!spawned) {
            return {};
        }

        const ObjectHandle actor = spawned.Value();
        auto added = world->AddComponent<BoxComponent>(actor);
        if (!added) {
            return {};
        }

        auto rooted = world->With<Actor>(
            actor, [&](Actor& value) noexcept { return value.SetRootComponent(added.Value()); });
        if (!rooted || slot >= PickInstanceSlots) {
            return {};
        }

        components[slot] = added.Value();
        return actor;
    }

    static render::RenderInstanceId Instance(usize slot) noexcept {
        return render::RenderInstanceId{SlotHandle{static_cast<uint32>(slot), 1}};
    }

    // 묶음의 자리는 세대 1만 살아 있다. 자리의 번호를 인스턴스 번호로 쓴다.
    Optional<EditorPickedItem> Resolve(render::RenderInstanceId instance,
                                       render::EditorPickInstanceSlot picked) noexcept {
        ++resolves;
        const usize slot = instance.slot.index;
        if (instance.slot.generation != 1 || picked.generation > 1 || slot >= PickInstanceSlots ||
            components[slot].IsNull()) {
            return NullOpt;
        }

        return EditorPickedItem{components[slot],
                                picked.IsNull() ? -1 : static_cast<int32>(picked.slot)};
    }

    // 편집 요소 id는 칸 + 1이고 PickElementFrame 결과만 안다(NoteEditorPickFrame 고리 대신).
    Optional<ObjectHandle> ResolveElement(uint64 frame, uint32 element) const noexcept {
        const usize slot = element - 1;
        if (frame != PickElementFrame || slot >= PickInstanceSlots || components[slot].IsNull()) {
            return Optional<ObjectHandle>();
        }

        return Optional<ObjectHandle>(components[slot]);
    }

    // 클릭을 요청해 프레임에 싣고 보낸 뒤 그 요청 번호를 돌려준다(0이면 실패).
    uint64 SendClick(EditorViewportButton button, EditorViewportModifiers modifiers,
                     bool doubleClick = false) noexcept {
        EditorViewportClick click;
        click.pointer.pixel = Vec2d(40.0, 20.0);
        click.pointer.modifiers = modifiers;
        click.button = button;
        click.doubleClick = doubleClick;
        if (!picking.RequestClick(click, PickViewSize)) {
            return 0;
        }

        Array<render::EditorPickRequest> out(allocator);
        if (!picking.Collect(out) || out.IsEmpty()) {
            return 0;
        }

        picking.NoteDrawn();
        return out[out.Size() - 1].request;
    }

    // 점 결과(1×1 — 가운데 칸 하나)를 적용한다. slot이 PickInstanceSlots면 빈 칸이다.
    void ApplyPoint(uint64 request, usize slot) noexcept {
        render::EditorPickResult result(allocator);
        result.request = request;
        result.kind = render::EditorPickKind::Point;
        result.size = IntVec2(1, 1);
        (void)result.instances.TryPushBack(slot < PickInstanceSlots ? Instance(slot)
                                                                    : render::RenderInstanceId{});
        picking.ApplyResult(result);
    }

    // 클릭 하나를 끝까지 처리한다(slot이 PickInstanceSlots면 빈 곳).
    void Click(EditorViewportButton button, EditorViewportModifiers modifiers, usize slot,
               bool doubleClick = false) noexcept {
        const uint64 request = SendClick(button, modifiers, doubleClick);
        CHECK(request != 0);
        ApplyPoint(request, slot);
    }

    // 사각형 하나를 끝까지 처리한다(결과 집합은 slots 순서 그대로).
    void Marquee(EditorViewportModifiers modifiers, bool orthographic,
                 Span<const usize> slots) noexcept {
        EditorViewportMarquee marquee;
        marquee.start = IntVec2(10, 10);
        marquee.end = IntVec2(60, 40);
        marquee.modifiers = modifiers;
        marquee.orthographic = orthographic;
        CHECK(picking.RequestMarquee(marquee));
        Array<render::EditorPickRequest> out(allocator);
        CHECK(picking.Collect(out));
        REQUIRE(out.Size() == 1);
        CHECK(out[0].kind == render::EditorPickKind::Rect);
        CHECK(out[0].rectMin == IntVec2(10, 10));
        CHECK(out[0].rectMax == IntVec2(60, 40));
        picking.NoteDrawn();
        render::EditorPickResult result(allocator);
        result.request = out[0].request;
        result.kind = render::EditorPickKind::Rect;
        for (const usize slot : slots) {
            (void)result.instances.TryPushBack(Instance(slot));
        }

        picking.ApplyResult(result);
    }

    usize Records() const noexcept {
        return document->History().UndoCount();
    }

    bool SelectionIs(Span<const ObjectHandle> expected) const noexcept {
        const Span<const ObjectHandle> actual = document->Selection().Elements();
        if (actual.Size() != expected.Size()) {
            return false;
        }

        for (usize index = 0; index < actual.Size(); ++index) {
            if (actual[index] != expected[index]) {
                return false;
            }
        }

        return true;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    EditDocuments documents;
    EditCommands commands;
    UniquePtr<World> world;
    UniquePtr<WorldDocument> document;
    LevelViewportPicking picking;
    ObjectHandle components[PickInstanceSlots]{};
    // 인스턴스를 컴포넌트로 바꾼 횟수다.
    uint32 resolves = 0;
    TypeRegistrationToken forwarderToken{};
    bool forwarderRegistered = false;
    bool registered = false;
    bool started = false;
};

constexpr EditorViewportModifiers NoKeys{};
constexpr EditorViewportModifiers CtrlKey{.control = true};
constexpr EditorViewportModifiers ShiftKey{.shift = true};
constexpr EditorViewportModifiers AltKey{.alt = true};
constexpr EditorViewportModifiers CtrlShiftKeys{.control = true, .shift = true};
constexpr usize Empty = PickInstanceSlots;

} // namespace

TEST(LevelViewportPicking_QueueStatesAndOutputPixel) {
    PickFixture fixture;
    REQUIRE(fixture.Start());
    LevelViewportPicking& picking = fixture.picking;
    EditorViewportClick click;
    // floor 뒤 [0, 크기 − 1]로 자른다(42.9절 2).
    click.pointer.pixel = Vec2d(10.7, -3.0);
    REQUIRE(picking.RequestClick(click, PickViewSize));
    click.pointer.pixel = Vec2d(150.0, 60.0);
    REQUIRE(picking.RequestClick(click, PickViewSize));
    REQUIRE(picking.Entries().Size() == 2);
    CHECK(picking.Entries()[0].state == LevelViewportPickState::Waiting);

    Array<render::EditorPickRequest> out(fixture.allocator);
    REQUIRE(picking.Collect(out));
    REQUIRE(out.Size() == 2);
    CHECK(out[0].kind == render::EditorPickKind::Point);
    CHECK(out[0].point == IntVec2(10, 0));
    CHECK(out[1].point == IntVec2(99, 49));
    CHECK(out[0].request == 1);
    CHECK(out[1].request == 2);
    CHECK(picking.Entries()[0].state == LevelViewportPickState::Loaded);

    // 받아들여지지 않은 프레임(NoteDrawn 없음) 뒤에는 같은 요청을 다시 싣는다.
    out.Clear();
    REQUIRE(picking.Collect(out));
    REQUIRE(out.Size() == 2);
    CHECK(out[0].request == 1);

    picking.NoteDrawn();
    CHECK(picking.Entries()[1].state == LevelViewportPickState::Sent);
    out.Clear();
    REQUIRE(picking.Collect(out));
    CHECK(out.IsEmpty());
    CHECK(picking.HasPending());

    // 크기가 빈 viewport·대상 없는 picking은 받지 않는다.
    CHECK(picking.RequestClick(click, IntVec2(0, 10)).Error() == ErrorCode::InvalidArgument);
    LevelViewportPicking unbound(fixture.allocator);
    CHECK(unbound.RequestClick(click, PickViewSize).Error() == ErrorCode::InvalidArgument);
}

TEST(LevelViewportPicking_ResultsApplyInArrivalOrder) {
    PickFixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle a = fixture.Spawn(0);
    const ObjectHandle b = fixture.Spawn(1);
    REQUIRE(!a.IsNull());
    REQUIRE(!b.IsNull());

    const uint64 first = fixture.SendClick(EditorViewportButton::Left, NoKeys);
    const uint64 second = fixture.SendClick(EditorViewportButton::Left, NoKeys);
    REQUIRE(first != 0);
    REQUIRE(second == first + 1);

    // 뒤 결과가 먼저 오면 적용하고, 앞 번호 보낸 원소는 뺀다(잃은 결과가 뒤를 막지 않는다).
    fixture.ApplyPoint(second, 1);
    const ObjectHandle onlyB[] = {b};
    CHECK(fixture.SelectionIs(onlyB));
    CHECK(fixture.picking.Entries().IsEmpty());
    CHECK(!fixture.picking.HasPending());

    // 늦게 온 앞 번호 결과는 버린다.
    const usize records = fixture.Records();
    fixture.ApplyPoint(first, 0);
    CHECK(fixture.SelectionIs(onlyB));
    CHECK(fixture.Records() == records);

    // 모르는 번호는 버린다.
    fixture.ApplyPoint(999, 0);
    CHECK(fixture.SelectionIs(onlyB));

    // Rejected는 원소를 아무 일 없이 닫는다.
    const uint64 rejected = fixture.SendClick(EditorViewportButton::Left, NoKeys);
    render::EditorPickResult result(fixture.allocator);
    result.request = rejected;
    result.status = render::EditorPickStatus::Rejected;
    const uint64 applied = fixture.picking.AppliedResults();
    fixture.picking.ApplyResult(result);
    CHECK(fixture.picking.AppliedResults() == applied + 1);
    CHECK(fixture.picking.Entries().IsEmpty());
    CHECK(fixture.SelectionIs(onlyB));
    CHECK(fixture.Records() == records);
}

// 싣지 못한 프레임(Collect 실패)은 요청 없이 나간다 — 실렸다 거부된 원소가 그 프레임으로 보냄이
// 되면 안 된다. 잃은 결과는 기다림을 끝내고, 그 뒤 온 결과는 모르는 번호로 버린다.
TEST(LevelViewportPicking_FailedCollectAndLostResult) {
    PickFixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(!fixture.Spawn(0).IsNull());
    LevelViewportPicking& picking = fixture.picking;
    EditorViewportClick click;
    REQUIRE(picking.RequestClick(click, PickViewSize));
    Array<render::EditorPickRequest> out(fixture.allocator);
    REQUIRE(picking.Collect(out));
    REQUIRE(picking.Entries()[0].state == LevelViewportPickState::Loaded);

    test::NFailAllocator failing(fixture.allocator);
    failing.FailFromAttempt(1);
    Array<render::EditorPickRequest> full(failing);
    CHECK(picking.Collect(full).Error() == ErrorCode::OutOfMemory);
    CHECK(full.IsEmpty());
    picking.NoteDrawn();
    CHECK(picking.Entries()[0].state == LevelViewportPickState::Waiting);

    out.Clear();
    REQUIRE(picking.Collect(out));
    REQUIRE(out.Size() == 1);
    picking.NoteDrawn();
    // 아직 싣지 않은 요청은 잃은 결과와 상관없다.
    REQUIRE(picking.RequestClick(click, PickViewSize));
    picking.DropSent();
    REQUIRE(picking.Entries().Size() == 1);
    CHECK(picking.Entries()[0].state == LevelViewportPickState::Waiting);
    fixture.ApplyPoint(out[0].request, 0);
    CHECK(fixture.document->Selection().Count() == 0);

    out.Clear();
    REQUIRE(picking.Collect(out));
    picking.NoteDrawn();
    picking.DropSent();
    CHECK(!picking.HasPending());
}

// 같은 view의 다른 요청을 싣지 못한 프레임이면 실림을 대기로 돌린다(42.10절 5) — 그 프레임이
// 그려져도 보냄이 되지 않고 다음에 다시 싣는다.
TEST(LevelViewportPicking_ReleaseLoadedWaitsAgain) {
    PickFixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.picking.RequestClick(EditorViewportClick{}, PickViewSize));
    Array<render::EditorPickRequest> out(fixture.allocator);
    REQUIRE(fixture.picking.Collect(out));
    CHECK(fixture.picking.Entries()[0].state == LevelViewportPickState::Loaded);
    fixture.picking.ReleaseLoaded();
    fixture.picking.NoteDrawn();
    CHECK(fixture.picking.Entries()[0].state == LevelViewportPickState::Waiting);
    out.Clear();
    REQUIRE(fixture.picking.Collect(out));
    CHECK(out.Size() == 1);
    fixture.picking.NoteDrawn();
    fixture.picking.ReleaseLoaded();
    CHECK(fixture.picking.Entries()[0].state == LevelViewportPickState::Sent);
}

// 편집 요소(트리거 볼륨 선·화살표·billboard — Renderer 49.8절): 인스턴스가 빈 칸의 요소 id가 그
// 컴포넌트의 actor다. 가운데 요소가 옆 메시보다 먼저고, 모르는 프레임의 요소는 빈 곳이다. 사각형은
// 인스턴스와 요소를 합친다(중복 없이 Spawn 순서).
TEST(LevelViewportPicking_PicksEditorElements) {
    PickFixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle mesh = fixture.Spawn(0);
    const ObjectHandle trigger = fixture.Spawn(1);
    REQUIRE(!mesh.IsNull());
    REQUIRE(!trigger.IsNull());

    // 1×3: 메시, 요소 2(칸 1), 빈 칸.
    const auto apply = [&fixture](uint64 frame) noexcept {
        render::EditorPickResult result(fixture.allocator);
        result.request = fixture.SendClick(EditorViewportButton::Left, NoKeys);
        result.frame = frame;
        result.size = IntVec2(3, 1);
        (void)result.instances.TryPushBack(PickFixture::Instance(0));
        (void)result.instances.TryPushBack(render::RenderInstanceId{});
        (void)result.instances.TryPushBack(render::RenderInstanceId{});
        (void)result.elements.TryPushBack(0u);
        (void)result.elements.TryPushBack(2u);
        (void)result.elements.TryPushBack(0u);
        fixture.picking.ApplyResult(result);
    };
    apply(PickElementFrame);
    const ObjectHandle onlyTrigger[] = {trigger};
    CHECK(fixture.SelectionIs(onlyTrigger));
    apply(PickElementFrame + 1);
    const ObjectHandle onlyMesh[] = {mesh};
    CHECK(fixture.SelectionIs(onlyMesh));

    EditorViewportMarquee marquee;
    marquee.end = IntVec2(60, 40);
    REQUIRE(fixture.picking.RequestMarquee(marquee));
    Array<render::EditorPickRequest> out(fixture.allocator);
    REQUIRE(fixture.picking.Collect(out));
    fixture.picking.NoteDrawn();
    render::EditorPickResult result(fixture.allocator);
    result.request = out[0].request;
    result.kind = render::EditorPickKind::Rect;
    result.frame = PickElementFrame;
    REQUIRE(result.instances.TryPushBack(PickFixture::Instance(1)));
    REQUIRE(result.elements.TryPushBack(2u));
    REQUIRE(result.elements.TryPushBack(1u));
    fixture.picking.ApplyResult(result);
    const ObjectHandle both[] = {mesh, trigger};
    CHECK(fixture.SelectionIs(both));
}

// 다른 Actor가 만든 Actor(Actor::PickTarget — 지형 spline의 메시)를 누르면 만든 Actor가 골라진다.
// 그 Actor가 없거나 지워지면 빈 곳이다. 사각형은 만든 Actor와 겹치지 않게 하나만 고른다.
TEST(LevelViewportPicking_FollowsPickTarget) {
    PickFixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle maker = fixture.Spawn(0);
    const ObjectHandle made = fixture.Spawn<PickForwarder>(1);
    REQUIRE(!maker.IsNull() && !made.IsNull());
    const auto forward = [&](ObjectHandle target) noexcept {
        CHECK(fixture.world->With<PickForwarder>(
            made, [&](PickForwarder& value) noexcept { value.target = target; }));
    };
    const ObjectHandle onlyMaker[] = {maker};
    forward(maker);
    fixture.Click(EditorViewportButton::Left, NoKeys, 1);
    CHECK(fixture.SelectionIs(onlyMaker));
    // 만든 Actor가 골라진 채 두 번 눌러도 눌린 Actor의 컴포넌트를 고르지 않는다.
    fixture.Click(EditorViewportButton::Left, NoKeys, 1, true);
    CHECK(fixture.SelectionIs(onlyMaker));

    const usize slots[] = {0, 1};
    fixture.Marquee(NoKeys, false, slots);
    CHECK(fixture.SelectionIs(onlyMaker));

    forward({});
    fixture.Click(EditorViewportButton::Left, NoKeys, 1);
    CHECK(fixture.document->Selection().Count() == 0);

    // 자신을 돌려주면 여느 Actor와 같다.
    forward(made);
    fixture.Click(EditorViewportButton::Left, NoKeys, 1);
    const ObjectHandle onlyMade[] = {made};
    CHECK(fixture.SelectionIs(onlyMade));

    forward(maker);
    REQUIRE(fixture.world->DestroyActor(maker));
    fixture.Click(EditorViewportButton::Left, NoKeys, 1);
    CHECK(fixture.document->Selection().Count() == 0);
}

// 클릭의 결과는 편집 모드에 먼저 묻는다(51.5절): 바꾸기 전의 컴포넌트를 주고, 받으면 선택이
// 그대로고, 받지 않으면 보통 선택이다. 사각형, 거부, 잃은 결과는 묻지 않고, 그 사이 모드가 바뀌면
// 묻지 않는다.
TEST(LevelViewportPicking_AsksModeFirst) {
    PickFixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle maker = fixture.Spawn(0);
    const ObjectHandle made = fixture.Spawn<PickForwarder>(1);
    REQUIRE((!maker.IsNull() && !made.IsNull()));

    struct Asked {
        usize count = 0;
        ObjectHandle component;
        int32 instance = -1;
        EditorViewportClick click;
        bool takes = false;
    } asked;
    fixture.picking.SetOnPicked(LevelViewportPickedHandler::CreateLambda(
        [&asked](const EditorViewportClick& click, const EditorPickedItem& item) noexcept {
            ++asked.count;
            asked.component = item.component;
            asked.instance = item.instance;
            asked.click = click;
            return asked.takes;
        }));

    // 받지 않으면 보통 선택이다.
    fixture.Click(EditorViewportButton::Left, ShiftKey, 0);
    const ObjectHandle onlyMaker[] = {maker};
    CHECK(asked.count == 1 && asked.component == fixture.components[0]);
    CHECK(asked.click.pointer.modifiers.shift && asked.click.pointer.pixel == Vec2d(40.0, 20.0));
    CHECK(fixture.SelectionIs(onlyMaker));

    // 고를 것이 없는 Actor라도 맞은 컴포넌트는 그대로 준다.
    asked.takes = true;
    fixture.Click(EditorViewportButton::Left, NoKeys, 1);
    CHECK(asked.count == 2 && asked.component == fixture.components[1]);
    fixture.Click(EditorViewportButton::Right, NoKeys, Empty);
    CHECK(asked.count == 3 && asked.component.IsNull());
    CHECK(asked.click.button == EditorViewportButton::Right);
    CHECK(fixture.SelectionIs(onlyMaker) && fixture.Records() == 1);

    // 사각형은 묻지 않는다.
    const usize slots[] = {0};
    fixture.Marquee(NoKeys, false, slots);
    CHECK(asked.count == 3 && fixture.SelectionIs(onlyMaker));

    // 누른 뒤에 모드가 바뀌었으면 그 클릭은 보통 선택이다. 다음 클릭은 다시 묻는다.
    const uint64 before = fixture.SendClick(EditorViewportButton::Left, NoKeys);
    REQUIRE(before != 0);
    fixture.picking.ForgetMode();
    fixture.ApplyPoint(before, Empty);
    CHECK(asked.count == 3 && fixture.document->Selection().Count() == 0);
    fixture.Click(EditorViewportButton::Left, NoKeys, 0);
    CHECK(asked.count == 4 && fixture.document->Selection().Count() == 0);

    // 거부한 것과 잃은 것은 묻지 않는다.
    render::EditorPickResult rejected(fixture.allocator);
    rejected.request = fixture.SendClick(EditorViewportButton::Left, NoKeys);
    rejected.status = render::EditorPickStatus::Rejected;
    fixture.picking.ApplyResult(rejected);
    REQUIRE(fixture.SendClick(EditorViewportButton::Left, NoKeys) != 0);
    fixture.picking.DropSent();
    CHECK(asked.count == 4 && !fixture.picking.HasPending());

    // 지워지는 것은 빈 곳이다.
    REQUIRE(fixture.world->DestroyActor(maker));
    fixture.Click(EditorViewportButton::Left, NoKeys, 0);
    CHECK(asked.count == 5 && asked.component.IsNull());
}

// 인스턴스 묶음의 클릭은 맞은 인스턴스의 번호를 준다(51.5절). 결과가 오기 전에 그 자리가 바뀌었으면
// 옆 칸의 것을 대신 주지 않는다. 모드가 받지 않은 클릭의 보통 선택은 그대로 옆 칸을 본다.
TEST(LevelViewportPicking_GivesInstances) {
    PickFixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle grass = fixture.Spawn(0);
    const ObjectHandle rock = fixture.Spawn(1);
    REQUIRE((!grass.IsNull() && !rock.IsNull()));
    EditorPickedItem asked;
    fixture.picking.SetOnPicked(LevelViewportPickedHandler::CreateLambda(
        [&asked](const EditorViewportClick&, const EditorPickedItem& item) noexcept {
            asked = item;
            return false;
        }));

    // 3×1: 바위, 풀의 자리 7(가운데), 바위.
    const auto apply = [&](uint32 generation) noexcept {
        render::EditorPickResult result(fixture.allocator);
        result.request = fixture.SendClick(EditorViewportButton::Left, NoKeys);
        result.size = IntVec2(3, 1);
        for (const usize slot : {usize{1}, usize{0}, usize{1}}) {
            CHECK(result.instances.TryPushBack(PickFixture::Instance(slot)));
            CHECK(result.instanceSlots.TryPushBack(
                slot == 0 ? render::EditorPickInstanceSlot{7, generation}
                          : render::EditorPickInstanceSlot{}));
        }

        fixture.picking.ApplyResult(result);
    };
    apply(1);
    const ObjectHandle onlyGrass[] = {grass};
    CHECK(asked.component == fixture.components[0] && asked.instance == 7);
    CHECK(fixture.SelectionIs(onlyGrass));
    apply(2);
    const ObjectHandle onlyRock[] = {rock};
    CHECK(asked.IsEmpty() && asked.instance == -1 && fixture.SelectionIs(onlyRock));
    fixture.Click(EditorViewportButton::Left, NoKeys, 1);
    CHECK(asked.component == fixture.components[1] && asked.instance == -1);
}

// 지형(Renderer 45.2.13절 TNR1e): 지형 칸은 그 component의 actor다. 지난 generation은 빈 곳이다.
// 사각형은 인스턴스와 지형을 합친다. 지형 component 여럿이 걸린 actor는 하나만 남는다.
TEST(LevelViewportPicking_PicksTerrain) {
    PickFixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle mesh = fixture.Spawn(0);
    const ObjectHandle terrain = fixture.Spawn(1);
    REQUIRE((!mesh.IsNull() && !terrain.IsNull()));
    PickFixture* owner = &fixture;
    fixture.picking.SetTerrainResolver(
        LevelViewportTerrainResolver::CreateLambda([owner](render::RenderTerrainId id) noexcept {
            return id.slot.generation == 1 ? Optional<ObjectHandle>(owner->components[1])
                                           : Optional<ObjectHandle>();
        }));

    // 1×3: 메시, 지형, 빈 칸.
    const auto apply = [&fixture](uint32 generation) noexcept {
        render::EditorPickResult result(fixture.allocator);
        result.request = fixture.SendClick(EditorViewportButton::Left, NoKeys);
        result.size = IntVec2(3, 1);
        (void)result.instances.TryPushBack(PickFixture::Instance(0));
        (void)result.instances.TryPushBack(render::RenderInstanceId{});
        (void)result.instances.TryPushBack(render::RenderInstanceId{});
        (void)result.terrains.TryPushBack(render::RenderTerrainId{});
        (void)result.terrains.TryPushBack(render::RenderTerrainId{SlotHandle{3, generation}});
        (void)result.terrains.TryPushBack(render::RenderTerrainId{});
        fixture.picking.ApplyResult(result);
    };
    apply(1);
    const ObjectHandle onlyTerrain[] = {terrain};
    CHECK(fixture.SelectionIs(onlyTerrain));
    apply(2);
    const ObjectHandle onlyMesh[] = {mesh};
    CHECK(fixture.SelectionIs(onlyMesh));

    EditorViewportMarquee marquee;
    marquee.end = IntVec2(60, 40);
    REQUIRE(fixture.picking.RequestMarquee(marquee));
    Array<render::EditorPickRequest> out(fixture.allocator);
    REQUIRE(fixture.picking.Collect(out));
    fixture.picking.NoteDrawn();
    render::EditorPickResult result(fixture.allocator);
    result.request = out[0].request;
    result.kind = render::EditorPickKind::Rect;
    REQUIRE(result.instances.TryPushBack(PickFixture::Instance(0)));
    REQUIRE(result.terrains.TryPushBack(render::RenderTerrainId{SlotHandle{3, 1}}));
    REQUIRE(result.terrains.TryPushBack(render::RenderTerrainId{SlotHandle{4, 1}}));
    fixture.picking.ApplyResult(result);
    const ObjectHandle both[] = {mesh, terrain};
    CHECK(fixture.SelectionIs(both));
}

TEST(LevelViewportPicking_BindDropsOldRequests) {
    PickFixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle a = fixture.Spawn(0);
    REQUIRE(!a.IsNull());
    const uint64 old = fixture.SendClick(EditorViewportButton::Left, NoKeys);
    REQUIRE(old != 0);

    // 레벨이 바뀌면 대기열을 비운다 — 옛 결과는 모르는 번호로 버려진다.
    fixture.picking.Bind(fixture.world.Get(), fixture.document.Get(), &fixture.commands);
    CHECK(fixture.picking.Entries().IsEmpty());
    fixture.ApplyPoint(old, 0);
    CHECK(fixture.document->Selection().Count() == 0);

    // 번호는 다시 쓰지 않는다.
    const uint64 next = fixture.SendClick(EditorViewportButton::Left, NoKeys);
    CHECK(next > old);
}

TEST(LevelViewportPicking_PointPicksCenterThenFirstCell) {
    PickFixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle a = fixture.Spawn(0);
    const ObjectHandle b = fixture.Spawn(1);
    REQUIRE(!a.IsNull());
    REQUIRE(!b.IsNull());

    auto apply = [&](IntVec2 size, Span<const usize> cells) noexcept {
        const uint64 request = fixture.SendClick(EditorViewportButton::Left, NoKeys);
        render::EditorPickResult result(fixture.allocator);
        result.request = request;
        result.kind = render::EditorPickKind::Point;
        result.size = size;
        for (const usize cell : cells) {
            (void)result.instances.TryPushBack(cell < PickInstanceSlots
                                                   ? PickFixture::Instance(cell)
                                                   : render::RenderInstanceId{});
        }

        fixture.picking.ApplyResult(result);
    };

    // 3×3: 가운데(4번 칸)가 b면 첫 칸 a보다 먼저다.
    const usize centerB[] = {0, Empty, Empty, Empty, 1, Empty, Empty, Empty, 0};
    apply(IntVec2(3, 3), centerB);
    const ObjectHandle onlyB[] = {b};
    CHECK(fixture.SelectionIs(onlyB));

    // 가운데가 비면 행 순서 첫 칸이다.
    const usize firstA[] = {Empty, Empty, 0, 1, Empty, Empty, Empty, Empty, Empty};
    apply(IntVec2(3, 3), firstA);
    const ObjectHandle onlyA[] = {a};
    CHECK(fixture.SelectionIs(onlyA));

    // 자른 영역(가장자리 클릭 — 2×3)의 가운데 칸은 (1, 1) — 행 1의 둘째 칸이다.
    const usize clipped[] = {0, Empty, Empty, 1, Empty, Empty};
    apply(IntVec2(2, 3), clipped);
    CHECK(fixture.SelectionIs(onlyB));

    // 모두 비면 빈 곳(왼쪽 → 해제)이다.
    const usize none[] = {Empty, Empty, Empty, Empty};
    apply(IntVec2(2, 2), none);
    CHECK(fixture.document->Selection().Count() == 0);
}

TEST(LevelViewportPicking_IdToActorSkipsStaleAndPendingDestroy) {
    PickFixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle a = fixture.Spawn(0);
    const ObjectHandle b = fixture.Spawn(1);
    REQUIRE(!a.IsNull());
    REQUIRE(!b.IsNull());
    fixture.Click(EditorViewportButton::Left, NoKeys, 0);
    const ObjectHandle onlyA[] = {a};
    REQUIRE(fixture.SelectionIs(onlyA));

    // 지난 generation id는 빈 곳이다(왼쪽 → 해제).
    const uint64 request = fixture.SendClick(EditorViewportButton::Left, NoKeys);
    render::EditorPickResult result(fixture.allocator);
    result.request = request;
    result.size = IntVec2(1, 1);
    (void)result.instances.TryPushBack(render::RenderInstanceId{SlotHandle{0, 2}});
    fixture.picking.ApplyResult(result);
    CHECK(fixture.document->Selection().Count() == 0);

    // 파괴 대기 actor는 고르지 않는다.
    REQUIRE(fixture.world->DestroyActor(b));
    REQUIRE(fixture.world->IsPendingDestroy(b));
    fixture.Click(EditorViewportButton::Left, NoKeys, 1);
    CHECK(fixture.document->Selection().Count() == 0);
}

// 묶음의 인스턴스는 자리와 함께 온다(Renderer 55.5절 RSI3a). 지워진 자리는 빈 곳이고, 사각형은
// 묶음마다 살아 있는 자리 하나를 찾으면 그만 본다.
TEST(LevelViewportPicking_InstanceSlots) {
    PickFixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle a = fixture.Spawn(0);
    const ObjectHandle b = fixture.Spawn(1);
    REQUIRE((!a.IsNull() && !b.IsNull()));

    // 1×2: 지워진 자리, 살아 있는 자리.
    render::EditorPickResult point(fixture.allocator);
    point.request = fixture.SendClick(EditorViewportButton::Left, NoKeys);
    point.size = IntVec2(2, 1);
    REQUIRE((point.instances.TryPushBack(PickFixture::Instance(1)) &&
             point.instances.TryPushBack(PickFixture::Instance(0))));
    REQUIRE((point.instanceSlots.TryPushBack(render::EditorPickInstanceSlot{7, 2}) &&
             point.instanceSlots.TryPushBack(render::EditorPickInstanceSlot{7, 1})));
    fixture.picking.ApplyResult(point);
    const ObjectHandle onlyA[] = {a};
    CHECK(fixture.SelectionIs(onlyA));

    EditorViewportMarquee marquee;
    marquee.end = IntVec2(60, 40);
    REQUIRE(fixture.picking.RequestMarquee(marquee));
    Array<render::EditorPickRequest> out(fixture.allocator);
    REQUIRE(fixture.picking.Collect(out));
    fixture.picking.NoteDrawn();
    render::EditorPickResult rect(fixture.allocator);
    rect.request = out[0].request;
    rect.kind = render::EditorPickKind::Rect;
    constexpr uint32 Slots = 100;
    for (uint32 slot = 0; slot < Slots; ++slot) {
        // 묶음 1의 앞 셋은 지워졌다.
        REQUIRE((rect.instances.TryPushBack(PickFixture::Instance(1)) &&
                 rect.instanceSlots.TryPushBack(
                     render::EditorPickInstanceSlot{slot, slot < 3 ? 2u : 1u})));
    }

    REQUIRE((rect.instances.TryPushBack(PickFixture::Instance(0)) &&
             rect.instanceSlots.TryPushBack(render::EditorPickInstanceSlot{})));
    fixture.resolves = 0;
    fixture.picking.ApplyResult(rect);
    const ObjectHandle both[] = {a, b};
    CHECK(fixture.SelectionIs(both) && fixture.resolves == 5);
}

TEST(LevelViewportPicking_ClickRulesFollowUnreal) {
    PickFixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle a = fixture.Spawn(0);
    const ObjectHandle b = fixture.Spawn(1);
    const ObjectHandle c = fixture.Spawn(2);
    REQUIRE(!a.IsNull());
    REQUIRE(!b.IsNull());
    REQUIRE(!c.IsNull());
    usize records = fixture.Records();

    // 왼쪽: 그 actor만(Replace), 제목 "Clicking on Elements".
    fixture.Click(EditorViewportButton::Left, NoKeys, 0);
    const ObjectHandle onlyA[] = {a};
    CHECK(fixture.SelectionIs(onlyA));
    CHECK(fixture.Records() == ++records);
    CHECK(fixture.document->History().NextUndoTitle() == ElementsTitle);

    // Ctrl: 뒤집기.
    fixture.Click(EditorViewportButton::Left, CtrlKey, 1);
    const ObjectHandle ab[] = {a, b};
    CHECK(fixture.SelectionIs(ab));
    CHECK(fixture.Records() == ++records);
    fixture.Click(EditorViewportButton::Left, CtrlKey, 0);
    const ObjectHandle onlyB[] = {b};
    CHECK(fixture.SelectionIs(onlyB));
    CHECK(fixture.Records() == ++records);

    // Ctrl이 Shift보다 먼저다(Ctrl+Shift도 뒤집기).
    fixture.Click(EditorViewportButton::Left, CtrlShiftKeys, 1);
    CHECK(fixture.document->Selection().Count() == 0);
    CHECK(fixture.Records() == ++records);

    // Shift: 더하기(이미 있으면 그대로 — 기록 없음).
    fixture.Click(EditorViewportButton::Left, ShiftKey, 1);
    fixture.Click(EditorViewportButton::Left, ShiftKey, 0);
    const ObjectHandle ba[] = {b, a};
    CHECK(fixture.SelectionIs(ba));
    records += 2;
    CHECK(fixture.Records() == records);
    fixture.Click(EditorViewportButton::Left, ShiftKey, 0);
    CHECK(fixture.SelectionIs(ba));
    CHECK(fixture.Records() == records);

    // Ctrl 빈 곳: 그대로.
    fixture.Click(EditorViewportButton::Left, CtrlKey, Empty);
    CHECK(fixture.SelectionIs(ba));
    CHECK(fixture.Records() == records);

    // 오른쪽: 선택에 있으면 그대로, 없으면 Replace(Shift 무관), 빈 곳은 그대로, Ctrl은 그대로.
    fixture.Click(EditorViewportButton::Right, NoKeys, 0);
    CHECK(fixture.SelectionIs(ba));
    fixture.Click(EditorViewportButton::Right, NoKeys, Empty);
    CHECK(fixture.SelectionIs(ba));
    fixture.Click(EditorViewportButton::Right, CtrlKey, 2);
    CHECK(fixture.SelectionIs(ba));
    CHECK(fixture.Records() == records);
    fixture.Click(EditorViewportButton::Right, ShiftKey, 2);
    const ObjectHandle onlyC[] = {c};
    CHECK(fixture.SelectionIs(onlyC));
    CHECK(fixture.Records() == ++records);
    CHECK(fixture.document->History().NextUndoTitle() == ElementsTitle);

    // Shift 빈 곳: 해제, 제목 "Clicking Background".
    fixture.Click(EditorViewportButton::Left, ShiftKey, Empty);
    CHECK(fixture.document->Selection().Count() == 0);
    CHECK(fixture.Records() == ++records);
    CHECK(fixture.document->History().NextUndoTitle() == BackgroundTitle);

    // 빈 곳에서 이미 비었으면 기록이 없다.
    fixture.Click(EditorViewportButton::Left, NoKeys, Empty);
    CHECK(fixture.Records() == records);

    // Alt만은 수정키 없음과 같다.
    fixture.Click(EditorViewportButton::Left, AltKey, 1);
    CHECK(fixture.SelectionIs(onlyB));
    CHECK(fixture.Records() == ++records);

    // 더블클릭: Replace(Ctrl이어도 — 42.9절 4 표·42.7절 1), 빈 곳은 해제.
    fixture.Click(EditorViewportButton::Left, ShiftKey, 0);
    ++records;
    fixture.Click(EditorViewportButton::Left, CtrlKey, 2, true);
    CHECK(fixture.SelectionIs(onlyC));
    CHECK(fixture.Records() == ++records);
    fixture.Click(EditorViewportButton::Left, NoKeys, Empty, true);
    CHECK(fixture.document->Selection().Count() == 0);
    CHECK(fixture.Records() == ++records);
}

// 오른쪽 클릭의 선택이 끝나면 메뉴를 연다(42.13절). Ctrl과 왼쪽은 열지 않는다.
TEST(LevelViewportPicking_RightClickOpensMenuAfterSelecting) {
    PickFixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle a = fixture.Spawn(0);
    REQUIRE(!a.IsNull());
    usize opened = 0;
    usize selectedAtOpen = 0;
    PickFixture* shown = &fixture;
    fixture.picking.SetOnMenu(editor::LevelViewportMenuHandler::CreateLambda(
        [&opened, &selectedAtOpen, shown](const EditorViewportClick&,
                                          const render::EditorPickResult&) noexcept {
            ++opened;
            selectedAtOpen = shown->document->Selection().Count();
        }));

    // 빈 곳이면 고른 것 없이 연다.
    fixture.Click(EditorViewportButton::Right, NoKeys, Empty);
    CHECK(opened == 1 && selectedAtOpen == 0);
    // 누른 Actor는 메뉴가 열릴 때 이미 골라져 있다.
    fixture.Click(EditorViewportButton::Right, NoKeys, 0);
    CHECK(opened == 2 && selectedAtOpen == 1);
    // 빈 곳은 선택을 그대로 두고 연다.
    fixture.Click(EditorViewportButton::Right, NoKeys, Empty);
    CHECK(opened == 3 && selectedAtOpen == 1);
    fixture.Click(EditorViewportButton::Right, CtrlKey, 0);
    fixture.Click(EditorViewportButton::Left, NoKeys, 0);
    CHECK(opened == 3);

    // 잃은 결과는 열지 않는다.
    REQUIRE(fixture.SendClick(EditorViewportButton::Right, NoKeys) != 0);
    fixture.picking.DropSent();
    CHECK(opened == 3);
    fixture.picking.SetOnMenu({});
    fixture.Click(EditorViewportButton::Right, NoKeys, 0);
    CHECK(opened == 3);
}

// 컴포넌트 고르기(47장 47.1절 — UE GetSelectionElementStatic·SelectComponentElement). 칸 0·3은 a의
// 두 컴포넌트, 1은 b의 것이다.
TEST(LevelViewportPicking_ClickPicksComponents) {
    PickFixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle a = fixture.Spawn(0);
    const ObjectHandle b = fixture.Spawn(1);
    REQUIRE(!a.IsNull());
    REQUIRE(!b.IsNull());
    auto extra = fixture.world->AddComponent<BoxComponent>(a);
    REQUIRE(extra);
    fixture.components[3] = extra.Value();
    const ObjectHandle rootA = fixture.components[0];
    const ObjectHandle onlyA[] = {a};
    const ObjectHandle onlyB[] = {b};
    const ObjectHandle withRoot[] = {a, rootA};
    const ObjectHandle withExtra[] = {a, extra.Value()};

    // 고르지 않은 Actor는 두 번 눌러도 Actor다. 그 뒤 두 번 누르면 맞은 컴포넌트다.
    fixture.Click(EditorViewportButton::Left, NoKeys, 0, true);
    CHECK(fixture.SelectionIs(onlyA));
    usize records = fixture.Records();
    fixture.Click(EditorViewportButton::Left, NoKeys, 0, true);
    CHECK(fixture.SelectionIs(withRoot));
    CHECK(fixture.Records() == ++records);
    CHECK(fixture.document->History().NextUndoTitle() == ElementsTitle);

    // 컴포넌트가 골라졌으면 한 번 누르기가 다른 컴포넌트를 고르고, 두 번 누르기는 Actor로 돌아간다.
    fixture.Click(EditorViewportButton::Left, NoKeys, 3);
    CHECK(fixture.SelectionIs(withExtra));
    fixture.Click(EditorViewportButton::Left, NoKeys, 3, true);
    CHECK(fixture.SelectionIs(onlyA));

    // Shift는 컴포넌트를 더하고 Ctrl은 뒤집는다(소유 Actor는 남는다).
    REQUIRE(fixture.document->History().Undo());
    REQUIRE(fixture.SelectionIs(withExtra));
    fixture.Click(EditorViewportButton::Left, ShiftKey, 0);
    const ObjectHandle withBoth[] = {a, extra.Value(), rootA};
    CHECK(fixture.SelectionIs(withBoth));
    fixture.Click(EditorViewportButton::Left, CtrlKey, 0);
    CHECK(fixture.SelectionIs(withExtra));

    // 이미 고른 컴포넌트의 오른쪽 누르기는 그대로다.
    records = fixture.Records();
    fixture.Click(EditorViewportButton::Right, NoKeys, 3);
    CHECK(fixture.SelectionIs(withExtra));
    CHECK(fixture.Records() == records);

    // 컴포넌트가 골라진 채 다른 Actor를 누르면 Ctrl이어도 그 Actor만이다.
    fixture.Click(EditorViewportButton::Left, CtrlKey, 1);
    CHECK(fixture.SelectionIs(onlyB));
}

// 직교 Ctrl 사각형은 뺀 Actor의 고른 컴포넌트도 뺀다(47.4.1절).
TEST(LevelViewportPicking_MarqueeRemoveDropsComponents) {
    PickFixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(!fixture.Spawn(0).IsNull());
    fixture.Click(EditorViewportButton::Left, NoKeys, 0);
    fixture.Click(EditorViewportButton::Left, NoKeys, 0, true);
    REQUIRE(fixture.document->Selection().Count() == 2);
    const usize hit[] = {0};
    fixture.Marquee(CtrlKey, true, hit);
    CHECK(fixture.document->Selection().Count() == 0);
}

TEST(LevelViewportPicking_MarqueeRulesFollowUnreal) {
    PickFixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle a = fixture.Spawn(0);
    const ObjectHandle b = fixture.Spawn(1);
    const ObjectHandle c = fixture.Spawn(2);
    REQUIRE(!a.IsNull());
    REQUIRE(!b.IsNull());
    REQUIRE(!c.IsNull());
    usize records = fixture.Records();

    // Replace: 결과 순서와 상관없이 Spawn 순서, 같은 actor는 한 번(기록 하나, 제목 "Marquee
    // Select").
    const usize cba[] = {2, 0, 2, 1};
    fixture.Marquee(NoKeys, false, cba);
    const ObjectHandle abc[] = {a, b, c};
    CHECK(fixture.SelectionIs(abc));
    CHECK(fixture.Records() == ++records);
    CHECK(fixture.document->History().NextUndoTitle() == MarqueeTitle);

    // 원근 Ctrl은 시작 조건이라 빼기가 아니다(Replace).
    const usize onlyB[] = {1};
    fixture.Marquee(CtrlKey, false, onlyB);
    const ObjectHandle b1[] = {b};
    CHECK(fixture.SelectionIs(b1));
    CHECK(fixture.Records() == ++records);

    // Shift: 더하기.
    const usize ac[] = {0, 2};
    fixture.Marquee(ShiftKey, false, ac);
    const ObjectHandle bac[] = {b, a, c};
    CHECK(fixture.SelectionIs(bac));
    CHECK(fixture.Records() == ++records);

    // 직교 Ctrl: 빼기, 직교 Ctrl+Shift도 빼기(Ctrl 먼저).
    const usize a1[] = {0};
    fixture.Marquee(CtrlKey, true, a1);
    const ObjectHandle bc[] = {b, c};
    CHECK(fixture.SelectionIs(bc));
    CHECK(fixture.Records() == ++records);
    const usize c1[] = {2};
    fixture.Marquee(CtrlShiftKeys, true, c1);
    CHECK(fixture.SelectionIs(b1));
    CHECK(fixture.Records() == ++records);

    // 빈 결과의 Replace는 해제다.
    fixture.Marquee(NoKeys, true, {});
    CHECK(fixture.document->Selection().Count() == 0);
    CHECK(fixture.Records() == ++records);
}

TEST(LevelSelectionOutline_MarksEveryComponentOfSelection) {
    PickFixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle a = fixture.Spawn(0);
    const ObjectHandle b = fixture.Spawn(1);
    REQUIRE(!a.IsNull());
    REQUIRE(!b.IsNull());
    // a에 프리미티브 하나와 프리미티브가 아닌 컴포넌트 하나를 더한다.
    auto extra = fixture.world->AddComponent<BoxComponent>(a);
    auto plain = fixture.world->AddComponent<SceneComponent>(a);
    REQUIRE(extra);
    REQUIRE(plain);

    struct Mark {
        ObjectHandle component;
        EditorSelectionMark mark;
    };

    Array<Mark> marks(fixture.allocator);
    Array<Mark>* sink = &marks;
    usize changes = 0;
    usize* changed = &changes;
    LevelSelectionOutline outline(fixture.allocator);
    outline.SetSink(LevelSelectionMarkSink::CreateLambda(
        [sink](ObjectHandle component, EditorSelectionMark mark) noexcept {
            (void)sink->TryPushBack(Mark{component, mark});
        }));
    outline.SetOnChanged(Delegate<void()>::CreateLambda([changed]() noexcept { ++*changed; }));
    REQUIRE(outline.Bind(fixture.world.Get(), fixture.document.Get()));
    CHECK(marks.IsEmpty());
    CHECK(changes == 0);

    auto count = [&](ObjectHandle component, EditorSelectionMark mark) noexcept {
        usize found = 0;
        for (const Mark& entry : marks) {
            if (entry.component == component && entry.mark == mark) {
                ++found;
            }
        }

        return found;
    };

    // a를 고르면 a의 컴포넌트 셋에 Selected다. 프리미티브가 아닌 것도 고른 동안 그림을 그릴 수
    // 있다.
    fixture.Click(EditorViewportButton::Left, NoKeys, 0);
    CHECK(marks.Size() == 3);
    CHECK(count(fixture.components[0], EditorSelectionMark::Selected) == 1);
    CHECK(count(extra.Value(), EditorSelectionMark::Selected) == 1);
    CHECK(count(plain.Value(), EditorSelectionMark::Selected) == 1);
    CHECK(outline.Marked().Size() == 3);
    CHECK(changes == 1);

    // b로 바꾸면 a의 셋은 None, b의 것은 Selected(차이만).
    marks.Clear();
    fixture.Click(EditorViewportButton::Left, NoKeys, 1);
    CHECK(marks.Size() == 4);
    CHECK(count(fixture.components[0], EditorSelectionMark::None) == 1);
    CHECK(count(extra.Value(), EditorSelectionMark::None) == 1);
    CHECK(count(plain.Value(), EditorSelectionMark::None) == 1);
    CHECK(count(fixture.components[1], EditorSelectionMark::Selected) == 1);

    // 같은 선택으로 다시 맞추면 보낼 것이 없다.
    marks.Clear();
    outline.Sync();
    CHECK(marks.IsEmpty());

    // 선택된 actor에 컴포넌트가 더해지면(문서 revision 통지 → Sync) 그것만 Selected다.
    auto added = fixture.world->AddComponent<BoxComponent>(b);
    REQUIRE(added);
    outline.Sync();
    CHECK(marks.Size() == 1);
    CHECK(count(added.Value(), EditorSelectionMark::Selected) == 1);

    // 표시가 그대로여도 고른 것이 있을 때 내용을 고치면 다시 그리기를 청한다(고른 컴포넌트의 선은
    // 고친 값을 따른다).
    const auto rename = [&](ObjectHandle actor, StringView label) noexcept {
        PropertyPathBuffer path;
        FieldValue value(fixture.allocator);
        value.kind = ValueKind::Utf8String;
        CHECK(ParsePropertyPath(fixture.world->Objects(), fixture.world->Access(), actor,
                                Actor::LabelFieldName, path));
        CHECK(value.string.TryAssign(label));
        const ObjectHandle targets[] = {actor};
        return fixture.commands
            .SetProperty({.document = fixture.document->Id()}, targets, path.View(), value)
            .IsSuccess();
    };
    marks.Clear();
    changes = 0;
    REQUIRE(rename(b, "Renamed"));
    CHECK(marks.IsEmpty() && changes == 1);

    // 같은 문서를 다시 걸면 먼저 풀고(None) 새로 맞춘다(Selected).
    marks.Clear();
    REQUIRE(outline.Bind(fixture.world.Get(), fixture.document.Get()));
    CHECK(marks.Size() == 4);
    CHECK(count(added.Value(), EditorSelectionMark::None) == 1);
    CHECK(count(added.Value(), EditorSelectionMark::Selected) == 1);
    CHECK(outline.Marked().Size() == 2);

    // Unbind하면 표시한 것을 모두 None으로 되돌리고 구독을 놓는다(뒤 선택 변경을 듣지 않는다).
    marks.Clear();
    outline.Unbind();
    CHECK(marks.Size() == 2);
    CHECK(count(fixture.components[1], EditorSelectionMark::None) == 1);
    CHECK(count(added.Value(), EditorSelectionMark::None) == 1);
    CHECK(outline.Marked().IsEmpty());
    marks.Clear();
    fixture.Click(EditorViewportButton::Left, NoKeys, 0);
    CHECK(marks.IsEmpty());
}

// 자식 Actor의 컴포넌트를 누르면 부모가 골라지고, 자식도 함께 표시된다.
TEST(LevelSelectionOutline_ChildActorFollowsParent) {
    PickFixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle parent = fixture.Spawn(0);
    REQUIRE(!parent.IsNull());
    auto mount = world.AddComponent<ChildActorComponent>(parent);
    REQUIRE(mount);
    REQUIRE(world.With<ChildActorComponent>(mount.Value(), [](ChildActorComponent& value) noexcept {
        return value.SetChildActorClass(ClassRef<Actor>(ObjectTypeIdOf<TriggerBox>()));
    }));
    const ObjectHandle child = world.ChildActorOf(mount.Value());
    REQUIRE(!child.IsNull());
    auto target =
        world.With<Actor>(child, [](Actor& value) noexcept { return value.PickTarget(); });
    REQUIRE(target);
    CHECK(target.Value() == parent);
    auto childRoot =
        world.With<Actor>(child, [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(childRoot);

    LevelSelectionOutline outline(fixture.allocator);
    REQUIRE(outline.Bind(fixture.world.Get(), fixture.document.Get()));
    fixture.Click(EditorViewportButton::Left, NoKeys, 0);
    bool marked = false;
    for (const editor::LevelSelectionMark& entry : outline.Marked()) {
        marked = marked || (entry.component == childRoot.Value() &&
                            entry.mark == EditorSelectionMark::Selected);
    }

    CHECK(marked);
}

// 직접 고른 컴포넌트는 SelectedComponent, 같은 Actor의 나머지는 Subdued다(47.4절 — UE
// GetStencilValue).
TEST(LevelSelectionOutline_SubduesTheRestOfTheActor) {
    PickFixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle a = fixture.Spawn(0);
    REQUIRE(!a.IsNull());
    auto extra = fixture.world->AddComponent<BoxComponent>(a);
    REQUIRE(extra);
    LevelSelectionOutline outline(fixture.allocator);
    REQUIRE(outline.Bind(fixture.world.Get(), fixture.document.Get()));
    const auto markOf = [&outline](ObjectHandle component) noexcept {
        for (const editor::LevelSelectionMark& entry : outline.Marked()) {
            if (entry.component == component) {
                return entry.mark;
            }
        }

        return EditorSelectionMark::None;
    };

    fixture.Click(EditorViewportButton::Left, NoKeys, 0);
    CHECK(markOf(fixture.components[0]) == EditorSelectionMark::Selected);
    CHECK(markOf(extra.Value()) == EditorSelectionMark::Selected);
    fixture.Click(EditorViewportButton::Left, NoKeys, 0, true);
    CHECK(markOf(fixture.components[0]) == EditorSelectionMark::SelectedComponent);
    CHECK(markOf(extra.Value()) == EditorSelectionMark::Subdued);
    REQUIRE(fixture.document->History().Undo());
    CHECK(markOf(extra.Value()) == EditorSelectionMark::Selected);
    outline.Unbind();
}

// 모양이 없는 컴포넌트(광원 등)도 표시를 받고, 직접 고르지 않으면 약한 표시다. 고르기를 풀면 모두
// 사라진다.
TEST(LevelSelectionOutline_MarksComponentsWithoutShapes) {
    PickFixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle a = fixture.Spawn(0);
    REQUIRE(!a.IsNull());
    auto light = fixture.world->AddComponent<PointLightComponent>(a);
    auto plain = fixture.world->AddComponent<SceneComponent>(a);
    REQUIRE(light);
    REQUIRE(plain);
    LevelSelectionOutline outline(fixture.allocator);
    REQUIRE(outline.Bind(fixture.world.Get(), fixture.document.Get()));
    const auto markOf = [&outline](ObjectHandle component) noexcept {
        for (const editor::LevelSelectionMark& entry : outline.Marked()) {
            if (entry.component == component) {
                return entry.mark;
            }
        }

        return EditorSelectionMark::None;
    };

    fixture.Click(EditorViewportButton::Left, NoKeys, 0);
    CHECK(outline.Marked().Size() == 3);
    CHECK(markOf(fixture.components[0]) == EditorSelectionMark::Selected);
    CHECK(markOf(light.Value()) == EditorSelectionMark::Selected);
    CHECK(markOf(plain.Value()) == EditorSelectionMark::Selected);
    // 상자만 고르면 광원은 약한 표시다.
    fixture.Click(EditorViewportButton::Left, NoKeys, 0, true);
    CHECK(markOf(light.Value()) == EditorSelectionMark::Subdued);
    REQUIRE(fixture.document->History().Undo());
    REQUIRE(fixture.document->History().Undo());
    CHECK(outline.Marked().IsEmpty());
    outline.Unbind();
}

// 외곽선은 문서 통지만으로 따라간다(Sync를 직접 부르지 않는다): 선택된 actor에 기록된 컴포넌트가
// 더해지고 undo로 빠짐, actor 삭제와 undo로 되살림.
TEST(LevelSelectionOutline_FollowsDocumentEdits) {
    PickFixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle a = fixture.Spawn(0);
    REQUIRE(!a.IsNull());
    LevelSelectionOutline outline(fixture.allocator);
    REQUIRE(outline.Bind(fixture.world.Get(), fixture.document.Get()));
    fixture.Click(EditorViewportButton::Left, NoKeys, 0);
    REQUIRE(outline.Marked().Size() == 1);

    editor::TransactionHistory& history = fixture.document->History();
    {
        editor::TransactionScope scope(history, "Add Box");
        REQUIRE(editor::AddComponentRecorded<BoxComponent>(history, *fixture.world, a));
    }

    CHECK(outline.Marked().Size() == 2);
    REQUIRE(history.Undo());
    CHECK(outline.Marked().Size() == 1);

    // 삭제는 사용자가 쓰는 명령으로 한다: 명령이 선택 해제까지 기록해 undo가 선택도 되살린다.
    editor::WorldCommands worldCommands(fixture.allocator, fixture.documents);
    editor::CommandHeader header;
    header.document = fixture.document->Id();
    header.expectedRevision = fixture.document->Revision();
    const ObjectHandle doomed[] = {a};
    REQUIRE(worldCommands.DestroyObjects(header, doomed).IsSuccess());
    CHECK(outline.Marked().IsEmpty());
    REQUIRE(history.Undo());
    CHECK(fixture.document->Selection().Contains(a));
    CHECK(outline.Marked().Size() == 1);
}

// 레벨이 바뀜: 옛 World·문서를 부수기 전에 푼다. 부서진 뒤에는 옛 컴포넌트에 아무것도 보내지
// 않고, 새 레벨에 걸면 그 선택만 표시한다.
TEST(LevelSelectionOutline_ForgetsClosedLevel) {
    SystemAllocator allocator;
    LevelSelectionOutline outline(allocator);
    usize sent = 0;
    usize* sink = &sent;
    outline.SetSink(LevelSelectionMarkSink::CreateLambda(
        [sink](ObjectHandle, EditorSelectionMark) noexcept { ++*sink; }));
    {
        PickFixture closed;
        REQUIRE(closed.Start());
        REQUIRE(!closed.Spawn(0).IsNull());
        REQUIRE(outline.Bind(closed.world.Get(), closed.document.Get()));
        closed.Click(EditorViewportButton::Left, NoKeys, 0);
        REQUIRE(outline.Marked().Size() == 1);
        outline.Unbind();
        CHECK(outline.Marked().IsEmpty());
    }

    sent = 0;
    REQUIRE(outline.Bind(nullptr, nullptr));
    CHECK(outline.Marked().IsEmpty());
    CHECK(sent == 0);

    PickFixture opened;
    REQUIRE(opened.Start());
    REQUIRE(!opened.Spawn(0).IsNull());
    REQUIRE(outline.Bind(opened.world.Get(), opened.document.Get()));
    opened.Click(EditorViewportButton::Left, NoKeys, 0);
    CHECK(outline.Marked().Size() == 1);
    CHECK(sent == 1);
    outline.Unbind();
}

} // namespace level_viewport_picking_tests_file

#endif
