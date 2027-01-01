#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiCore/TextInputService.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiWebBrowser/WebBrowserPresenter.h>
#include <UiWebBrowser/WebBrowserWidget.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>

// 웹 화면 요소·위젯 시험이다(Docs/Design/UiToolkit/54-WebBrowser.ko.md). 엔진은 받은 호출을 적고
// 시험이 시킨 알림을 내는 대역이다.
namespace rocks::ui {

namespace {

constexpr Vec2 BrowserTestSize{200, 100};
constexpr float BrowserTestScale = 2.0f;
constexpr StringView BrowserTestUrl = "https://example.com/";

// 마지막으로 받은 호출을 적는 페이지다.
class FakeBrowser final : public web::Browser {
public:
    struct Calls {
        explicit Calls(Allocator& allocator) noexcept
            : url(allocator), html(allocator), script(allocator), composition(allocator),
              committed(allocator) {
        }

        web::BrowserObserver* observer = nullptr;
        web::BrowserDesc desc{};
        String url;
        String html;
        String script;
        Array<char16_t> composition;
        Array<char16_t> committed;
        web::BrowserPointer pointer{};
        web::BrowserKey key{};
        web::BrowserTouch touch{};
        Vec2 wheelPosition{};
        float wheel = 0;
        uint32 character = 0;
        uint32 created = 0;
        uint32 live = 0;
        uint32 loads = 0;
        uint32 resizes = 0;
        uint32 backs = 0;
        uint32 cancels = 0;
        bool canGoBack = false;
        bool visible = true;
        bool focused = false;
    };

    explicit FakeBrowser(Calls& calls) noexcept : calls_(calls) {
        ++calls_.created;
        ++calls_.live;
    }

    ~FakeBrowser() noexcept override {
        --calls_.live;
        calls_.observer = nullptr;
    }

    Result<void> LoadUrl(StringView url) noexcept override {
        ++calls_.loads;
        calls_.html.Clear();
        return calls_.url.TryAssign(url);
    }

    Result<void> LoadText(StringView html, StringView url) noexcept override {
        ++calls_.loads;
        if (auto copied = calls_.html.TryAssign(html); !copied) {
            return copied;
        }

        return calls_.url.TryAssign(url);
    }

    void Reload() noexcept override {
    }

    void StopLoad() noexcept override {
    }

    bool CanGoBack() const noexcept override {
        return calls_.canGoBack;
    }

    bool CanGoForward() const noexcept override {
        return false;
    }

    void GoBack() noexcept override {
        ++calls_.backs;
    }

    void GoForward() noexcept override {
    }

    Result<void> ExecuteScript(StringView script) noexcept override {
        return calls_.script.TryAssign(script);
    }

    Result<void> SetViewport(const web::BrowserViewport& viewport) noexcept override {
        ++calls_.resizes;
        calls_.desc.viewport = viewport;
        return Result<void>::Success();
    }

    void SetVisible(bool visible) noexcept override {
        calls_.visible = visible;
    }

    void SetFocused(bool focused) noexcept override {
        calls_.focused = focused;
    }

    void SendPointer(const web::BrowserPointer& pointer) noexcept override {
        calls_.pointer = pointer;
    }

    void SendWheel(Vec2 position, float steps, web::BrowserModifiers) noexcept override {
        calls_.wheelPosition = position;
        calls_.wheel = steps;
    }

    void SendTouch(const web::BrowserTouch& touch) noexcept override {
        calls_.touch = touch;
    }

    void SendKey(const web::BrowserKey& key) noexcept override {
        calls_.key = key;
    }

    void SendCharacter(uint32 codePoint, web::BrowserModifiers) noexcept override {
        calls_.character = codePoint;
    }

    void SetComposition(Span<const char16_t> text, uint32, uint32) noexcept override {
        calls_.composition.Clear();
        (void)calls_.composition.TryAppend(text);
    }

    void CommitComposition(Span<const char16_t> text) noexcept override {
        calls_.committed.Clear();
        (void)calls_.committed.TryAppend(text);
    }

    void CancelComposition() noexcept override {
        ++calls_.cancels;
    }

private:
    Calls& calls_;
};

class FakeBrowserEngine final : public web::BrowserEngine {
public:
    explicit FakeBrowserEngine(Allocator& allocator) noexcept : calls(allocator) {
    }

    Result<UniquePtr<web::Browser>>
    CreateBrowser(Allocator& allocator, const web::BrowserDesc& desc,
                  web::BrowserObserver& observer) noexcept override {
        ++attempts;
        if (failure != ErrorCode::None) {
            return Result<UniquePtr<web::Browser>>::Failure(failure);
        }

        auto made = UniquePtr<FakeBrowser>::TryMake(allocator, calls);
        if (!made) {
            return Result<UniquePtr<web::Browser>>::Failure(made.Error());
        }

        calls.desc = desc;
        calls.observer = &observer;
        return Result<UniquePtr<web::Browser>>::Success(Move(made.Value()));
    }

    void Pump() noexcept override {
        ++pumps;
        if (auto notify = Move(onPump); notify.IsBound()) {
            notify.Execute();
        }
    }

    FakeBrowser::Calls calls;
    ErrorCode failure = ErrorCode::None;
    uint32 attempts = 0;
    uint32 pumps = 0;
    // 다음 Pump가 한 번 부르는 알림이다.
    Delegate<void()> onPump;
};

// 활성 문맥을 적는 텍스트 입력 서비스다.
class RecordingTextInput final : public TextInputService {
public:
    void Activate(TextInputContext& context) noexcept override {
        active = &context;
    }

    void Deactivate(TextInputContext& context) noexcept override {
        active = active == &context ? nullptr : active;
    }

    void CancelComposition(TextInputContext&) noexcept override {
        ++cancels;
    }

    void NotifyLayoutChanged(TextInputContext&) noexcept override {
        ++layouts;
    }

    void Process(uint32) noexcept override {
    }

    TextInputContext* active = nullptr;
    uint32 cancels = 0;
    uint32 layouts = 0;
};

// 웹 화면 하나를 품은 Application이다.
struct BrowserBench {
    BrowserBench() noexcept : renderer(allocator), engine(allocator), app(allocator) {
    }

    ~BrowserBench() noexcept {
        app.Shutdown();
    }

    // attachLast면 루트를 놓은 뒤 엔진을 잇는다(UiWindowSetListener가 부르는 순서).
    bool Build(bool attachLast = false) noexcept {
        auto service = SharedPtr<RecordingTextInput>::TryMake(allocator);
        auto overlay = SharedPtr<Overlay>::TryMake(allocator, allocator);
        auto made = SharedPtr<WebBrowserView>::TryMake(allocator, allocator);
        if (!service || !overlay || !made) {
            return false;
        }

        input = Move(service.Value());
        root = Move(overlay.Value());
        view = Move(made.Value());
        if (!app.SetTextInputService(input) || !root->TryAddChild(view)) {
            return false;
        }

        if (attachLast) {
            app.SetRoot(root);
            return WebBrowserPresenter::Attach(app, allocator, engine, renderer).IsOk();
        }

        if (!WebBrowserPresenter::Attach(app, allocator, engine, renderer)) {
            return false;
        }

        app.SetRoot(root);
        return true;
    }

    // 프레임 하나를 돌고 배치한다.
    bool Step(Vec2 size = BrowserTestSize) noexcept {
        app.BeginFrame();
        AffineTransform2D scale;
        scale.m00 = BrowserTestScale;
        scale.m11 = BrowserTestScale;
        return app.UpdatePaintCache(Geometry::Root(size, scale), BrowserTestScale).IsOk();
    }

    // 배치한 뒤 페이지가 만들어진 상태로 둔다.
    bool Open() noexcept {
        return Build() && view->LoadUrl(BrowserTestUrl) && Step() && Step() && view->HasPage();
    }

    bool Paint(uint32 width, uint32 height, uint8 blue = 0) noexcept {
        Array<uint8> pixels(allocator);
        if (!pixels.TryResize(static_cast<usize>(width) * height *
                              web::BrowserFrameBytesPerPixel)) {
            return false;
        }

        pixels[0] = blue;
        engine.calls.observer->OnFramePainted({width, height, pixels.View()});
        return true;
    }

    SystemAllocator allocator;
    NullUiRenderer renderer;
    FakeBrowserEngine engine;
    Application app;
    SharedPtr<RecordingTextInput> input;
    SharedPtr<Overlay> root;
    SharedPtr<WebBrowserView> view;
};

} // namespace

// 배치 전에 연 주소를 기억했다가 배치 크기·배율로 페이지를 만들고, 크기가 바뀌면 알린다.
TEST(UiWebBrowser_CreatesPageAfterLayoutAndFollowsSize) {
    BrowserBench bench;
    REQUIRE(bench.Build());
    CHECK(!bench.view->LoadUrl({}));
    REQUIRE(bench.view->LoadUrl(BrowserTestUrl));
    CHECK(!bench.view->HasPage() && bench.view->Url() == BrowserTestUrl);
    CHECK(bench.view->ExecuteScript("1").Error() == ErrorCode::NotReady);
    REQUIRE(bench.Step() && bench.Step());
    REQUIRE(bench.view->HasPage());
    const auto& calls = bench.engine.calls;
    CHECK(calls.created == 1 && calls.loads == 1 && calls.url.View() == BrowserTestUrl);
    CHECK((calls.desc.viewport == web::BrowserViewport{200, 100, BrowserTestScale}));
    CHECK(bench.view->SetTransparent(true).Error() == ErrorCode::Busy);

    REQUIRE(bench.Step({300, 100}) && bench.Step({300, 100}));
    CHECK(calls.created == 1 && calls.resizes == 1 && calls.desc.viewport.width == 300);

    // 숨기면 페이지는 남고 그리기만 멈춘다.
    bench.view->SetVisibility(Visibility::Hidden);
    REQUIRE(bench.Step() && bench.Step());
    CHECK(calls.live == 1 && !calls.visible);
}

// 창이 루트를 놓은 뒤 엔진을 이어도 이미 붙은 화면이 페이지를 만든다.
TEST(UiWebBrowser_AttachesToViewsAlreadyInTheTree) {
    BrowserBench bench;
    REQUIRE(bench.Build(true));
    REQUIRE(bench.view->LoadUrl(BrowserTestUrl));
    REQUIRE(bench.Step() && bench.Step());
    CHECK(bench.view->HasPage());
    CHECK(bench.engine.calls.created == 1 && bench.engine.calls.loads == 1);
}

// 만들지 못한 페이지는 프레임마다 다시 하지 않고, 다시 열 때 한 번 더 한다.
TEST(UiWebBrowser_ReportsCreationFailureOnce) {
    BrowserBench bench;
    REQUIRE(bench.Build());
    bench.engine.failure = ErrorCode::Unsupported;
    uint32 failures = 0;
    bench.view->SetOnStateChanged(
        Delegate<void(web::DocumentState)>::CreateLambda([&](web::DocumentState state) noexcept {
            failures += state == web::DocumentState::Failed ? 1 : 0;
        }));
    REQUIRE(bench.view->LoadUrl(BrowserTestUrl));
    REQUIRE(bench.Step() && bench.Step() && bench.Step());
    CHECK(bench.engine.attempts == 1 && failures == 1);
    CHECK(bench.view->State() == web::DocumentState::Failed);

    bench.engine.failure = ErrorCode::None;
    REQUIRE(bench.view->LoadUrl(BrowserTestUrl));
    REQUIRE(bench.Step());
    CHECK(bench.view->HasPage());
}

// 화면을 텍스처로 올린다: 같은 크기는 갱신, 다른 크기는 새 텍스처이고 닫으면 모두 놓는다.
TEST(UiWebBrowser_UploadsFramesAndReleasesOnShutdown) {
    BrowserBench bench;
    REQUIRE(bench.Open());
    REQUIRE(bench.Paint(4, 2) && bench.Paint(4, 2));
    CHECK(bench.renderer.LiveTextures() == 1 && bench.renderer.Statistics().textureUpdates == 1);
    REQUIRE(bench.Paint(8, 2));
    CHECK(bench.renderer.LiveTextures() == 1 && bench.renderer.Statistics().textureUpdates == 1);

    // 크기와 맞지 않는 화소는 버린다.
    const uint8 shortPixels[4] = {};
    bench.engine.calls.observer->OnFramePainted({8, 2, shortPixels});
    CHECK(bench.renderer.LiveTextures() == 1);

    bench.app.Shutdown();
    CHECK(bench.renderer.LiveTextures() == 0 && bench.engine.calls.live == 0);
    CHECK(!bench.view->HasPage() && bench.view->Url() == BrowserTestUrl);
}

// 알림은 엔진이 일을 마친 뒤 순서대로 오고, 처리기가 요소를 떼어 없애도 된다.
TEST(UiWebBrowser_DefersNoticesUntilEngineReturns) {
    BrowserBench bench;
    REQUIRE(bench.Open());
    bool inPump = false;
    uint32 order = 0;
    bench.view->SetOnUrlChanged(
        Delegate<void(StringView)>::CreateLambda([&](StringView url) noexcept {
            CHECK(!inPump && url == "https://example.com/next");
            order = order * 10 + 1;
        }));
    bench.view->SetOnTitleChanged(
        Delegate<void(StringView)>::CreateLambda([&](StringView title) noexcept {
            CHECK(title == "Next");
            order = order * 10 + 2;
            CHECK(bench.root->RemoveChild(*bench.view));
            bench.view.Reset();
        }));
    bench.view->SetOnScriptMessage(
        Delegate<void(StringView)>::CreateLambda([&](StringView message) noexcept {
            CHECK(message == "ready");
            order = order * 10 + 3;
        }));
    bench.engine.onPump = Delegate<void()>::CreateLambda([&]() noexcept {
        inPump = true;
        auto& observer = *bench.engine.calls.observer;
        observer.OnUrlChanged("https://example.com/next");
        observer.OnTitleChanged("Next");
        observer.OnScriptMessage("ready");
        CHECK(order == 0);
        inPump = false;
    });
    REQUIRE(bench.Step());
    CHECK(order == 123 && !bench.view);
    CHECK(bench.engine.calls.live == 0);

    // 뷰가 없으면 엔진을 더 돌리지 않는다.
    const uint32 pumps = bench.engine.pumps;
    REQUIRE(bench.Step() && bench.Step());
    CHECK(bench.engine.pumps == pumps);
}

// 포인터는 창 좌표에서 페이지 좌표로 바뀌고, 누르는 동안 밖으로 나가도 받는다.
TEST(UiWebBrowser_RoutesPointerInPageCoordinates) {
    BrowserBench bench;
    REQUIRE(bench.Open());
    auto& calls = bench.engine.calls;
    REQUIRE(bench.app.RoutePointer({.type = PointerEventType::Down, .position = {40, 20}}));
    CHECK(calls.pointer.action == web::BrowserPointerAction::Down);
    CHECK((calls.pointer.position == Vec2{20, 10}) && calls.pointer.heldButtons == 1);
    REQUIRE(bench.app.RoutePointer({.type = PointerEventType::Move, .position = {1000, 20}}));
    CHECK(calls.pointer.action == web::BrowserPointerAction::Move);
    CHECK((calls.pointer.position == Vec2{500, 10}));
    REQUIRE(bench.app.RoutePointer({.type = PointerEventType::Up, .position = {40, 20}}));
    CHECK(calls.pointer.action == web::BrowserPointerAction::Up && calls.pointer.heldButtons == 0);

    REQUIRE(bench.app.RoutePointer(
        {.type = PointerEventType::Wheel, .position = {60, 40}, .wheel = -1}));
    CHECK((calls.wheelPosition == Vec2{30, 20}) && calls.wheel == -1);

    // 옆 버튼은 갈 곳이 있을 때만 뒤로 간다.
    const PointerEvent back{
        .type = PointerEventType::Down, .position = {40, 20}, .button = input::MouseButton::X1};
    REQUIRE(bench.app.RoutePointer(back));
    CHECK(calls.backs == 0);
    calls.canGoBack = true;
    REQUIRE(bench.app.RoutePointer(back));
    CHECK(calls.backs == 1 && calls.pointer.button == input::MouseButton::Left);
}

// 초점을 쥔 동안 키·글자를 넘기고, 글자 칸에 초점이 있을 때만 IME를 켠다.
TEST(UiWebBrowser_RoutesKeysAndComposition) {
    BrowserBench bench;
    REQUIRE(bench.Open());
    auto& calls = bench.engine.calls;
    REQUIRE(bench.app.SetFocus(0, *bench.view));
    CHECK(calls.focused && bench.input->active == nullptr);
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Tab)));
    CHECK(calls.key.key == input::Key::Tab && calls.key.down);
    CHECK(bench.app.GetFocus(0) == bench.view);
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::Text('a')));
    CHECK(calls.character == 'a');

    calls.observer->OnTextInputChanged(true);
    REQUIRE(bench.input->active != nullptr);
    TextInputContext& context = *bench.input->active;
    CHECK(context.AllowsInputMethod() && !context.IsReadOnly());
    Box2<float> bounds;
    CHECK(!context.GetTextBounds(0, 0, bounds));
    calls.observer->OnCompositionBoundsChanged({{10, 5}, {20, 15}});
    REQUIRE(context.GetTextBounds(0, 0, bounds));
    CHECK((bounds.min == Vec2{20, 10}) && (bounds.max == Vec2{40, 30}));

    const char16_t syllable[] = {u'\uD55C'};
    context.BeginComposition();
    context.SetText(0, 0, syllable);
    CHECK(calls.composition.Size() == 1 && calls.composition[0] == syllable[0]);
    CHECK(context.GetTextLength() == 1 && calls.committed.IsEmpty());
    context.EndComposition();
    CHECK(calls.committed.Size() == 1 && context.GetTextLength() == 0);

    // 지워서 끝낸 조합은 취소다.
    context.BeginComposition();
    context.SetText(0, 0, syllable);
    context.SetText(0, 1, {});
    context.EndComposition();
    CHECK(calls.cancels == 1);

    calls.observer->OnTextInputChanged(false);
    CHECK(bench.input->active == nullptr);
}

// 다른 사용자가 텍스트 입력을 가져가면 만들던 글자를 확정하고, 돌려받으면 다시 켠다.
TEST(UiWebBrowser_YieldsTextInputToOwner) {
    constexpr uint32 OtherUser = 5;
    BrowserBench bench;
    REQUIRE(bench.Open());
    auto& calls = bench.engine.calls;
    REQUIRE(bench.app.SetFocus(0, *bench.view));
    calls.observer->OnTextInputChanged(true);
    REQUIRE(bench.input->active != nullptr);
    const char16_t syllable[] = {u'\uD55C'};
    bench.input->active->BeginComposition();
    bench.input->active->SetText(0, 0, syllable);
    REQUIRE(bench.app.SetTextInputOwner(OtherUser));
    CHECK(calls.committed.Size() == 1 && calls.cancels == 0);
    CHECK(bench.input->active == nullptr && calls.focused);
    // 그동안 페이지의 입력 칸이 바뀌어도 켜지 않는다.
    calls.observer->OnTextInputChanged(false);
    calls.observer->OnTextInputChanged(true);
    CHECK(bench.input->active == nullptr);
    REQUIRE(bench.app.SetTextInputOwner({}));
    CHECK(bench.input->active != nullptr);
}

// 위젯은 처음 주소를 열고 페이지의 알림을 사건으로 내며, 화면에서 놓으면 페이지를 닫는다.
TEST(UiWebBrowser_WidgetOpensUrlAndBroadcastsEvents) {
    BrowserBench bench;
    TypeRegistry types(bench.allocator);
    ModuleRegistration modules(types, bench.allocator);
    REQUIRE(RegisterWidgetTypes(modules) && RegisterWebBrowserTypes(modules));
    auto made = UniquePtr<ObjectRegistry>::TryMake(bench.allocator, bench.allocator, types,
                                                   ContextId{0x57454242, 1});
    REQUIRE(made);
    ObjectRegistry& objects = *made.Value();
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto tree = objects.NewObject<WidgetTree>(access, GeneratedType<WidgetTree>::Id());
    REQUIRE(tree);
    auto design = objects.ResolveForWrite<WidgetTree>(access, tree.Value().Handle());
    REQUIRE(design);
    auto created = design.Value().Get().Value()->ConstructWidget(
        objects, GeneratedType<WebBrowserWidget>::Id(), "Browser");
    REQUIRE(created);
    auto borrowed = objects.ResolveForWrite<WebBrowserWidget>(access, created.Value().Handle());
    REQUIRE(borrowed);
    WebBrowserWidget& widget = *borrowed.Value().Get().Value();
    uint32 completed = 0;
    uint32 messages = 0;
    REQUIRE(widget.OnLoadCompleted().TryAddLambda([&]() noexcept { ++completed; }));
    REQUIRE(widget.OnScriptMessage().TryAddLambda(
        [&](const String& message) noexcept { messages += message.View() == "hello" ? 1 : 0; }));
    CHECK(widget.LoadText("<p>", BrowserTestUrl).Error() == ErrorCode::NotReady);
    REQUIRE(widget.LoadUrl(BrowserTestUrl));
    REQUIRE(WebBrowserPresenter::Attach(bench.app, bench.allocator, bench.engine, bench.renderer));
    {
        auto element = widget.TakeElement(objects);
        REQUIRE(element);
        bench.app.SetRoot(element.Value());
    }

    REQUIRE(bench.Step() && bench.Step());
    REQUIRE(bench.engine.calls.observer != nullptr);
    CHECK(bench.engine.calls.url.View() == BrowserTestUrl);
    bench.engine.calls.observer->OnDocumentStateChanged(web::DocumentState::Completed);
    bench.engine.calls.observer->OnScriptMessage("hello");
    REQUIRE(bench.Step());
    CHECK(completed == 1 && messages == 1);
    bench.app.Shutdown();
    CHECK(bench.engine.calls.live == 0);
}

} // namespace rocks::ui
