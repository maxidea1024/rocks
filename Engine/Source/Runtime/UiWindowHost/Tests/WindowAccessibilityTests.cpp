#include "../Private/Services/AccessibilityConversion.h"

#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <PlatformWindowTestFixtures/AccessibilityClient.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Tests/RichTextTestSupport.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiWindowHost/Services/WindowAccessibility.h>
#include <UiWindowHost/Window/UiWindowSet.h>

// 창과 접근성 트리의 연결이다(Docs/Design/UiToolkit 53.14.5절): 번호 유지, 발행 간격(시험 시계),
// 사라진 요소의 요청, 막힌 창, 할당 실패, 창 집합의 모달·쉬는 시간, 실제 OS 클라이언트. 앞의
// 시험은 발행을 받아 두는 가짜 창을 쓴다.
namespace rocks::ui::window_accessibility_tests {

using platform::AccessibilityAction;
using platform::AccessibilityNode;
using platform::AccessibilityRole;
using platform::AccessibilitySnapshot;

constexpr uint32 FakeWidth = 200;
constexpr uint32 FakeHeight = 100;
constexpr double ShortFrame = 0.016;
// 발행 간격을 넘기는 전진량이다. 시각을 더하고 빼며 생기는 오차에 걸리지 않게 조금 더 간다.
constexpr double PublishInterval =
    static_cast<double>(WindowAccessibility::PublishIntervalMilliseconds) / 1000.0 + 0.001;
// 실제 창에서 첫 발행을 기다리며 읽어 보는 최대 횟수다.
constexpr uint32 PatientReads = 5000;

// 발행한 스냅샷과 문구를 받아 두고, 시험이 넣은 요청을 내주는 창이다.
class AccessibleFakeWindow final : public platform::Window {
public:
    explicit AccessibleFakeWindow(Allocator& allocator) noexcept
        : requests(allocator), announced(allocator) {
    }

    void TakeEvents(input::InputQueue&) noexcept override {
    }

    bool IsCloseRequested() const noexcept override {
        return false;
    }

    void ClearCloseRequest() noexcept override {
    }

    uint32 Width() const noexcept override {
        return FakeWidth;
    }

    uint32 Height() const noexcept override {
        return FakeHeight;
    }

    bool ConsumeResize(uint32&, uint32&) noexcept override {
        return false;
    }

    bool HasFocus() const noexcept override {
        return focused;
    }

    bool IsMinimized() const noexcept override {
        return false;
    }

    bool ConsumeRepaint() noexcept override {
        return false;
    }

    platform::NativeWindowHandle NativeHandle() const noexcept override {
        return {};
    }

    Result<void> SetTitle(StringView) noexcept override {
        return Result<void>::Success();
    }

    void SetAccessibilityEnabled(bool value) noexcept override {
        enabled = value;
    }

    bool IsAccessibilityActive() const noexcept override {
        return enabled && active;
    }

    void PublishAccessibility(UniquePtr<AccessibilitySnapshot> next) noexcept override {
        snapshot = Move(next);
        ++publishes;
        active = active && !leaveOnPublish;
    }

    Result<void>
    TakeAccessibilityRequests(Array<platform::AccessibilityRequest>& out) noexcept override {
        for (platform::AccessibilityRequest& request : requests) {
            if (auto added = out.TryPushBack(Move(request)); !added) {
                return added;
            }
        }

        requests.Clear();
        return Result<void>::Success();
    }

    void AnnounceAccessibility(StringView text) noexcept override {
        CHECK(announced.TryAssign(text));
    }

    void Ask(uint32 node, AccessibilityAction action,
             platform::AccessibilityTextSpan span = {}) noexcept {
        platform::AccessibilityRequest request(requests.GetAllocator());
        request.node = node;
        request.action = action;
        request.span = span;
        CHECK(requests.TryPushBack(Move(request)));
    }

    const AccessibilityNode* Find(StringView name) const noexcept {
        if (snapshot) {
            for (const AccessibilityNode& node : snapshot->Nodes()) {
                if (node.name.View() == name) {
                    return &node;
                }
            }
        }

        return nullptr;
    }

    uint32 IdOf(StringView name) const noexcept {
        const AccessibilityNode* node = Find(name);
        return node ? node->id : 0;
    }

    UniquePtr<AccessibilitySnapshot> snapshot{};
    Array<platform::AccessibilityRequest> requests;
    String announced;
    uint32 publishes = 0;
    bool enabled = false;
    // 도구가 물었다.
    bool active = true;
    // 발행하는 사이에 도구가 떠난 것으로 한다.
    bool leaveOnPublish = false;
    bool focused = true;
};

SharedPtr<Button> MakeButton(Allocator& allocator, StringView name, uint32* clicks) noexcept {
    auto button = SharedPtr<Button>::TryMake(allocator, allocator);
    auto face = SharedPtr<Frame>::TryMake(allocator, allocator);
    if (!button || !face) {
        return {};
    }

    face.Value()->SetDesiredSize({40, 20});
    if (!button.Value()->Construct(
            {.content = face.Value(),
             .onClicked = Delegate<void()>::CreateLambda([clicks]() noexcept { ++*clicks; })}) ||
        !button.Value()->SetAccessibility(Text::FromValue(name), {}, AccessibleBehavior::Custom,
                                          AccessibleBehavior::Auto, true)) {
        return {};
    }

    return button.Value();
}

// 세로 묶음에 버튼 둘("Save"·"Load")을 둔 화면과 그 창이다.
struct AccessibilityBench {
    SystemAllocator allocator;
    rocks::test::NFailAllocator failing{allocator};
    ManualClock clock;
    Application app{allocator};
    AccessibleFakeWindow window{allocator};
    SharedPtr<VerticalStack> stack;
    SharedPtr<Button> save;
    SharedPtr<Button> load;
    SharedPtr<WindowAccessibility> bridge;
    uint32 clicks = 0;

    bool Build() noexcept {
        auto made = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
        save = MakeButton(allocator, "Save", &clicks);
        load = MakeButton(allocator, "Load", &clicks);
        if (!made || !save || !load || !made.Value()->TryAddSlot(save, {}) ||
            !made.Value()->TryAddSlot(load, {})) {
            return false;
        }

        stack = made.Value();
        app.SetClock(clock.Function());
        app.SetRoot(stack);
        auto attached = WindowAccessibility::Attach(failing, app, window);
        if (!attached) {
            return false;
        }

        bridge = Move(attached.Value());
        return Frame();
    }

    ~AccessibilityBench() noexcept {
        if (bridge) {
            bridge->Detach();
        }
    }

    // 호스트의 프레임 하나다: 요청 → 배치 → 발행.
    bool Frame(double seconds = 0, bool blocked = false) noexcept {
        clock.Advance(seconds);
        app.BeginFrame();
        bridge->RunRequests(blocked);
        const Vec2 size{static_cast<float>(FakeWidth), static_cast<float>(FakeHeight)};
        const bool painted = static_cast<bool>(app.UpdatePaintCache(Geometry::Root(size, {}), 1));
        bridge->Publish(blocked);
        return painted;
    }
};

TEST(UiWindowHost_AccessibilityPublishesTheTree) {
    AccessibilityBench bench;
    bench.window.active = false;
    REQUIRE(bench.Build());
    // 도구가 묻기 전에는 만들지 않는다.
    CHECK(bench.window.enabled && bench.window.publishes == 0);
    bench.window.active = true;
    REQUIRE(bench.app.SetFocus(0, *bench.save, FocusCause::Navigation));
    REQUIRE(bench.Frame());
    REQUIRE(bench.window.publishes == 1);
    const Span<const AccessibilityNode> nodes = bench.window.snapshot->Nodes();
    REQUIRE(nodes.Size() == 3);
    CHECK(nodes[0].id == AccessibilitySnapshot::RootId);
    CHECK(nodes[0].role == AccessibilityRole::Window);
    CHECK((nodes[0].bounds == IntRect{{0, 0}, {FakeWidth, FakeHeight}}));
    CHECK(nodes[1].name.View() == "Save" && nodes[1].role == AccessibilityRole::Button);
    CHECK(nodes[1].className == "Button" && nodes[1].parent == 0);
    CHECK(nodes[1].actions.Contains(AccessibilityAction::Invoke));
    CHECK(nodes[1].focusable && nodes[1].focused && nodes[1].enabled && !nodes[1].offscreen);
    CHECK(nodes[1].bounds.min == IntVec2(0, 0) && nodes[1].bounds.max.y == nodes[2].bounds.min.y);
    CHECK(nodes[2].name.View() == "Load" && !nodes[2].focused);
    // 바뀐 것이 없으면 다시 내지 않는다.
    REQUIRE(bench.Frame(1.0));
    CHECK(bench.window.publishes == 1 && !bench.bridge->IsPublishPending());
    // 창이 OS 초점을 잃으면 초점 표시도 없다.
    bench.window.focused = false;
    REQUIRE(bench.Frame());
    CHECK(bench.window.publishes == 2 && bench.window.snapshot->FocusedId() == 0);
}

// 화면만 바뀐 발행은 100ms에 한 번까지다. 초점과 모달 막힘은 기다리지 않는다.
TEST(UiWindowHost_AccessibilityLimitsHowOftenItPublishes) {
    AccessibilityBench bench;
    REQUIRE(bench.Build());
    CHECK(bench.window.publishes == 1);
    bench.save->SetEnabled(false);
    REQUIRE(bench.Frame(ShortFrame));
    CHECK(bench.window.publishes == 1 && bench.bridge->IsPublishPending());
    REQUIRE(bench.Frame(PublishInterval));
    CHECK(bench.window.publishes == 2 && !bench.bridge->IsPublishPending());
    CHECK(!bench.window.Find("Save")->enabled);
    REQUIRE(bench.app.SetFocus(0, *bench.load, FocusCause::Navigation));
    REQUIRE(bench.Frame(ShortFrame));
    CHECK(bench.window.publishes == 3);
    CHECK(bench.window.snapshot->FocusedId() == bench.window.IdOf("Load"));
    // 모달에 막힌 창은 모두 꺼진 것으로 나가고 초점이 없다.
    REQUIRE(bench.Frame(ShortFrame, true));
    CHECK(bench.window.publishes == 4 && bench.window.snapshot->FocusedId() == 0);
    CHECK(!bench.window.snapshot->Nodes()[0].enabled && !bench.window.Find("Load")->enabled);
    REQUIRE(bench.Frame(ShortFrame));
    CHECK(bench.window.publishes == 5 && bench.window.Find("Load")->enabled);
    // 이름만 바꿔도 다시 낸다(화면은 그대로다).
    REQUIRE(bench.load->SetAccessibility(Text::FromValue("Open"), {}, AccessibleBehavior::Custom,
                                         AccessibleBehavior::Auto, true));
    REQUIRE(bench.Frame(PublishInterval));
    CHECK(bench.window.Find("Open") && !bench.window.Find("Load"));
}

// 같은 요소는 같은 번호이고, 사라진 요소의 번호는 다시 쓰지 않는다. 도구가 떠났다 와도 그렇다.
TEST(UiWindowHost_AccessibilityKeepsNodeNumbers) {
    AccessibilityBench bench;
    REQUIRE(bench.Build());
    const uint32 save = bench.window.IdOf("Save");
    const uint32 load = bench.window.IdOf("Load");
    REQUIRE(save != 0 && load != 0 && save != load);
    REQUIRE(bench.stack->RemoveChild(*bench.save));
    bench.save = MakeButton(bench.allocator, "New", &bench.clicks);
    REQUIRE(bench.save && bench.stack->TryAddSlot(bench.save, {}));
    REQUIRE(bench.Frame(PublishInterval));
    const uint32 added = bench.window.IdOf("New");
    CHECK(bench.window.IdOf("Load") == load && bench.window.IdOf("Save") == 0);
    CHECK(added > save && added > load);
    bench.window.active = false;
    REQUIRE(bench.Frame(PublishInterval));
    bench.window.active = true;
    REQUIRE(bench.Frame());
    CHECK(bench.window.IdOf("New") > added);
}

TEST(UiWindowHost_AccessibilityRunsRequests) {
    AccessibilityBench bench;
    REQUIRE(bench.Build());
    const uint32 save = bench.window.IdOf("Save");
    const uint32 load = bench.window.IdOf("Load");
    bench.window.Ask(save, AccessibilityAction::Invoke);
    bench.window.Ask(load, AccessibilityAction::Focus);
    bench.window.Ask(load + 100, AccessibilityAction::Invoke);
    REQUIRE(bench.Frame());
    CHECK(bench.clicks == 1 && bench.app.GetFocus(0).Get() == bench.load.Get());
    // 막힌 동안의 요청은 버린다(풀린 뒤에 하지 않는다).
    bench.window.Ask(save, AccessibilityAction::Invoke);
    REQUIRE(bench.Frame(0, true));
    REQUIRE(bench.Frame());
    CHECK(bench.clicks == 1);
    // 부탁한 뒤 사라진 요소는 건너뛴다. 앞 동작이 뒤 요소를 떼어도 같다.
    bench.window.Ask(save, AccessibilityAction::Invoke);
    REQUIRE(bench.stack->RemoveChild(*bench.save));
    bench.save = {};
    REQUIRE(bench.Frame());
    CHECK(bench.clicks == 1);
    // 앞 동작이 연결을 떼면 나머지는 하지 않는다.
    bench.load->SetOnClicked(Delegate<void()>::CreateLambda([&bench]() noexcept {
        ++bench.clicks;
        bench.bridge->Detach();
    }));
    bench.window.Ask(load, AccessibilityAction::Invoke);
    bench.window.Ask(load, AccessibilityAction::Invoke);
    bench.bridge->RunRequests();
    CHECK(bench.clicks == 2 && !bench.window.enabled);
}

// 발행하는 사이에 도구가 떠나 창이 꺼졌다가, 다음 발행 전에 다른 도구가 와도 트리를 새로 낸다.
TEST(UiWindowHost_AccessibilityRepublishesWhenAToolReturns) {
    AccessibilityBench bench;
    REQUIRE(bench.Build());
    bench.save->SetEnabled(false);
    bench.window.leaveOnPublish = true;
    REQUIRE(bench.Frame(PublishInterval));
    CHECK(bench.window.publishes == 2 && !bench.window.active);
    bench.window.leaveOnPublish = false;
    bench.window.active = true;
    REQUIRE(bench.Frame(ShortFrame));
    CHECK(bench.window.publishes == 3 && bench.window.IdOf("Save") != 0);
}

// 할당이 실패하면 앞 스냅샷과 번호가 남고 다음 프레임에 다시 만든다.
TEST(UiWindowHost_AccessibilitySurvivesFailedAllocations) {
    AccessibilityBench bench;
    REQUIRE(bench.Build());
    const uint32 load = bench.window.IdOf("Load");
    uint32 published = bench.window.publishes;
    bool failed = false;
    for (uint64 attempt = 1;; ++attempt) {
        bench.save->SetEnabled(attempt % 2 == 0);
        bench.failing.FailOnAttempt(attempt);
        REQUIRE(bench.Frame(PublishInterval));
        const bool reached = bench.failing.Attempts() >= attempt;
        bench.failing.DisableFailure();
        if (!reached) {
            // 할당을 다 지나 발행했다(간격에 걸려 만들지 않은 것이 아니다).
            CHECK(bench.window.publishes == published + 1);
            break;
        }

        failed = true;
        CHECK(bench.window.publishes == published && bench.bridge->IsPublishPending());
        REQUIRE(bench.Frame());
        ++published;
        CHECK(bench.window.publishes == published && !bench.bridge->IsPublishPending());
        CHECK(bench.window.IdOf("Load") == load);
    }

    CHECK(failed);
}

// 초점이 있는 편집 칸만 글을 내주고, 글이나 caret이 바뀌면 간격을 기다리지 않는다.
TEST(UiWindowHost_AccessibilityPublishesFocusedText) {
    AccessibilityBench bench;
    REQUIRE(bench.Build());
    auto shaper = SharedPtr<RichTestShaper>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(shaper);
    auto editor = SharedPtr<EditableText>::TryMake(bench.allocator, bench.allocator, shaper.Value(),
                                                   Platform{}, false);
    REQUIRE(editor && editor.Value()->Initialize("one two", 12));
    REQUIRE(editor.Value()->SetAccessibility(
        Text::FromValue("Memo"), {}, AccessibleBehavior::Custom, AccessibleBehavior::Auto, true));
    REQUIRE(bench.stack->TryAddSlot(editor.Value(), {}));
    REQUIRE(bench.Frame(PublishInterval));
    const AccessibilityNode* memo = bench.window.Find("Memo");
    REQUIRE(memo && !memo->document);
    CHECK(memo->actions.Contains(AccessibilityAction::SelectText));
    REQUIRE(bench.app.SetFocus(0, *editor.Value(), FocusCause::Navigation));
    REQUIRE(bench.Frame(ShortFrame));
    memo = bench.window.Find("Memo");
    REQUIRE(memo && memo->document);
    CHECK(memo->document->text.Size() == 7 && memo->document->words.Size() == 2);
    CHECK(memo->document->characters.Size() == 7 && memo->document->lines.Size() == 1);
    // 도구가 단어를 고르면 바로 다음 발행에 보인다.
    const uint32 published = bench.window.publishes;
    bench.window.Ask(memo->id, AccessibilityAction::SelectText, {.begin = 4, .end = 7});
    REQUIRE(bench.Frame(ShortFrame));
    CHECK(editor.Value()->SelectedText() == "two" && bench.window.publishes == published + 1);
    memo = bench.window.Find("Memo");
    CHECK(memo->document->anchor == 4 && memo->document->caret == 7);
    REQUIRE(editor.Value()->SetText("three"));
    REQUIRE(bench.Frame(ShortFrame));
    CHECK(bench.window.publishes == published + 2);
    CHECK(bench.window.Find("Memo")->document->text.Size() == 5);
    REQUIRE(bench.app.SetFocus(0, *bench.save, FocusCause::Navigation));
    REQUIRE(bench.Frame(ShortFrame));
    CHECK(!bench.window.Find("Memo")->document);
}

TEST(UiWindowHost_AccessibilityAnnounces) {
    AccessibilityBench bench;
    REQUIRE(bench.Build());
    bench.app.Announce(Text::FromValue("Level saved"));
    CHECK(bench.window.announced.View() == "Level saved");
    bench.app.Announce({});
    CHECK(bench.window.announced.View() == "Level saved");
    bench.bridge->Detach();
    bench.app.Announce(Text::FromValue("Too late"));
    CHECK(bench.window.announced.View() == "Level saved");
}

// 라디오 단추의 켜짐은 고른 항목이고, 비밀번호 글자와 거꾸로 된 범위는 나가지 않는다.
TEST(UiWindowHost_AccessibilityConvertsNodes) {
    SystemAllocator allocator;
    const Box2<float> client{{0, 0}, {100, 100}};
    {
        AccessibleNode radio(allocator);
        radio.role = AccessibleRole::RadioButton;
        radio.state.checked = AccessibleCheck::Checked;
        radio.visibleBounds = {{90, 10}, {130, 30}};
        AccessibilityNode node(allocator);
        FillAccessibilityNode(Move(radio), client, node);
        CHECK(node.selectable && node.selected);
        CHECK(node.toggle == platform::AccessibilityToggle::None);
        // 창 밖으로 나간 부분은 자른다.
        CHECK((node.bounds == IntRect{{90, 10}, {100, 30}}) && !node.offscreen);
    }

    {
        AccessibleNode box(allocator);
        box.role = AccessibleRole::CheckBox;
        box.state.checked = AccessibleCheck::Mixed;
        box.state.expanded = false;
        box.visibleBounds = {{200, 10}, {230, 30}};
        AccessibilityNode node(allocator);
        FillAccessibilityNode(Move(box), client, node);
        CHECK(node.toggle == platform::AccessibilityToggle::Mixed && !node.selectable);
        CHECK(node.expansion == platform::AccessibilityExpansion::Collapsed);
        CHECK(node.offscreen && node.bounds == IntRect{});
    }

    {
        AccessibleNode secret(allocator);
        secret.role = AccessibleRole::TextEdit;
        secret.value.kind = AccessibleValueKind::Text;
        secret.value.password = true;
        REQUIRE(secret.value.text.TryAssign("hunter2"));
        AccessibilityNode node(allocator);
        FillAccessibilityNode(Move(secret), client, node);
        CHECK(node.password && node.text.IsEmpty());
    }

    AccessibleNode reversed(allocator);
    reversed.role = AccessibleRole::Slider;
    reversed.value.SetNumber(1, 2, 0, 1, false);
    AccessibilityNode node(allocator);
    FillAccessibilityNode(Move(reversed), client, node);
    CHECK(node.valueKind == platform::AccessibilityValueKind::None);
}

// 가짜 창 둘(주 창과 모달)을 가진 창 집합이다.
struct AccessibleWindowSet {
    SystemAllocator allocator;
    ManualClock clock;
    NullUiRenderer renderer{allocator};
    VectorImageAtlas icons{allocator, renderer};
    UiWindowSet windows{allocator, renderer, {}, icons, {}};
    AccessibleFakeWindow* primary = nullptr;
    AccessibleFakeWindow* modal = nullptr;
    UiWindow* owner = nullptr;
    SharedPtr<Button> save;
    SharedPtr<Button> confirm;
    uint32 clicks = 0;

    bool Build() noexcept {
        windows.SetWindowFactory(UiWindowSet::WindowFactory::CreateLambda(
            [this](const platform::WindowDesc&) noexcept -> Result<UniquePtr<platform::Window>> {
                auto made = UniquePtr<AccessibleFakeWindow>::TryMake(allocator, allocator);
                if (!made) {
                    return Result<UniquePtr<platform::Window>>::Failure(made.Error());
                }

                modal = made.Value().Get();
                return Result<UniquePtr<platform::Window>>::Success(
                    UniquePtr<platform::Window>(Move(made.Value())));
            }));
        auto native = UniquePtr<AccessibleFakeWindow>::TryMake(allocator, allocator);
        save = MakeButton(allocator, "Save", &clicks);
        confirm = MakeButton(allocator, "Confirm", &clicks);
        if (!native || !save || !confirm) {
            return false;
        }

        primary = native.Value().Get();
        auto added = windows.Add(UniquePtr<platform::Window>(Move(native.Value())), save,
                                 Invariant("Primary"));
        if (!added) {
            return false;
        }

        owner = added.Value();
        owner->App().SetClock(clock.Function());
        return Step();
    }

    bool Step(double seconds = 0) noexcept {
        clock.Advance(seconds);
        return static_cast<bool>(windows.Step());
    }
};

TEST(UiWindowHost_WindowSetServesAccessibility) {
    AccessibleWindowSet bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.primary->snapshot && bench.primary->IdOf("Save") != 0);
    bench.primary->Ask(bench.primary->IdOf("Save"), AccessibilityAction::Invoke);
    REQUIRE(bench.Step());
    CHECK(bench.clicks == 1);
    // 간격에 걸려 미룬 발행이 있으면 그 안에 깬다.
    bench.save->SetEnabled(false);
    REQUIRE(bench.Step(PublishInterval));
    const uint32 published = bench.primary->publishes;
    CHECK(!bench.primary->Find("Save")->enabled);
    bench.save->SetEnabled(true);
    REQUIRE(bench.Step(ShortFrame));
    CHECK(bench.primary->publishes == published);
    CHECK(bench.windows.IdleWaitMilliseconds() <= WindowAccessibility::PublishIntervalMilliseconds);
    REQUIRE(bench.Step(PublishInterval));
    CHECK(bench.primary->publishes == published + 1 && bench.primary->Find("Save")->enabled);
    // 모달이 열리면 주 창은 꺼진 것으로 나가고 요청을 받지 않는다. 모달 창은 대화상자다.
    REQUIRE(bench.windows.AddModalWindow({.title = Invariant("Ask")}, bench.confirm, *bench.owner));
    REQUIRE(bench.Step() && bench.Step());
    REQUIRE(bench.modal && bench.modal->snapshot && bench.primary->Find("Save"));
    CHECK(bench.modal->snapshot->Nodes()[0].role == AccessibilityRole::Dialog);
    CHECK(!bench.primary->Find("Save")->enabled && bench.modal->Find("Confirm")->enabled);
    bench.primary->Ask(bench.primary->IdOf("Save"), AccessibilityAction::Invoke);
    REQUIRE(bench.Step());
    CHECK(bench.clicks == 1);
    bench.modal->Ask(bench.modal->IdOf("Confirm"), AccessibilityAction::Invoke);
    REQUIRE(bench.Step());
    CHECK(bench.clicks == 2);
    // 설정이 끄면 창이 답하지 않는다.
    bench.windows.SetAccessibilityEnabledSource(
        Delegate<bool()>::CreateLambda([]() noexcept { return false; }));
    REQUIRE(bench.Step());
    CHECK(!bench.primary->enabled && !bench.modal->enabled);
}

// 숨긴 실제 창에 OS 접근성 클라이언트를 붙여 UI 버튼을 누른다.
TEST(UiWindowHost_AccessibilityClientPressesAButton) {
    SystemAllocator allocator;
    auto created = platform::Window::Create(
        allocator,
        {.title = "Accessible UI", .width = FakeWidth, .height = FakeHeight, .visible = false});
    if (!created) {
        CHECK(created.Error() == ErrorCode::Unsupported);
        return;
    }

    platform::Window& window = *created.Value();
    Application app{allocator};
    uint32 clicks = 0;
    const SharedPtr<Button> save = MakeButton(allocator, "Save", &clicks);
    REQUIRE(save);
    save->SetOnClicked(Delegate<void()>::CreateLambda([&]() noexcept {
        ++clicks;
        app.Announce(Text::FromValue("Level saved"));
        save->SetEnabled(false);
    }));
    app.SetRoot(save);
    auto bridge = WindowAccessibility::Attach(allocator, app, window);
    REQUIRE(bridge);
    const auto frame = [&]() noexcept {
        app.BeginFrame();
        bridge.Value()->RunRequests();
        const Vec2 size{static_cast<float>(window.Width()), static_cast<float>(window.Height())};
        CHECK(app.UpdatePaintCache(Geometry::Root(size, {}), 1));
        bridge.Value()->Publish();
    };
    using platform::testing::AccessibilityClient;
    using platform::testing::AccessibilityClientEvent;
    auto ran = platform::testing::RunAccessibilityClient(
        allocator, window,
        platform::testing::AccessibilityScript::CreateLambda(
            [&](AccessibilityClient& client) noexcept {
                // 켜진 직후에는 창 노드만 있다.
                bool shown = false;
                for (uint32 i = 0; i < PatientReads && !shown; ++i) {
                    auto read = client.Read("Save");
                    shown = read && read.Value().role == AccessibilityRole::Button;
                    if (!read && read.Error() != ErrorCode::NotFound) {
                        break;
                    }
                }

                CHECK(shown);
                CHECK(client.Listen());
                CHECK(client.Perform("Save", AccessibilityAction::Invoke));
                CHECK(client.WaitForEvent(AccessibilityClientEvent::Announcement, "Level saved"));
                CHECK(client.WaitForEvent(AccessibilityClientEvent::EnabledChanged, "Save"));
            }),
        Delegate<void()>::CreateLambda([&frame]() noexcept { frame(); }));
    bridge.Value()->Detach();
    if (!ran) {
        CHECK(ran.Error() == ErrorCode::Unsupported);
        return;
    }

    CHECK(clicks == 1);
}

} // namespace rocks::ui::window_accessibility_tests
