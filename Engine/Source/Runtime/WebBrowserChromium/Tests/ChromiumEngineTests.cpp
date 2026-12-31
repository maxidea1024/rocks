#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <Platform/Clock.h>
#include <Platform/Thread.h>
#include <TestSupport/Test.h>
#include <WebBrowser/Browser.h>
#include <WebBrowser/BrowserEngine.h>
#include <WebBrowser/BrowserObserver.h>
#include <WebBrowserChromium/Private/ChromiumFactory.h>

using namespace rocks;
namespace chromium_engine_tests_file {

namespace {

// 느린 CI 기계에서도 Chromium이 처음 뜨는 시간을 넉넉히 넘는 상한이다.
constexpr uint64 WaitMilliseconds = 30000;

struct PageObserver final : web::BrowserObserver {
    explicit PageObserver(Allocator& allocator) noexcept
        : url(allocator), title(allocator), message(allocator) {
    }

    void OnFramePainted(const web::BrowserFrame& frame) noexcept override {
        width = frame.width;
        height = frame.height;
        for (usize channel = 0; channel < 4; ++channel) {
            corner[channel] = frame.pixels[channel];
        }
    }

    void OnUrlChanged(StringView value) noexcept override {
        (void)url.TryAssign(value);
    }

    void OnTitleChanged(StringView value) noexcept override {
        (void)title.TryAssign(value);
    }

    void OnDocumentStateChanged(web::DocumentState value) noexcept override {
        state = value;
    }

    void OnTextInputChanged(bool value) noexcept override {
        editable = value;
    }

    void OnScriptMessage(StringView value) noexcept override {
        (void)message.TryAssign(value);
    }

    String url;
    String title;
    String message;
    web::DocumentState state = web::DocumentState::NoDocument;
    uint32 width = 0;
    uint32 height = 0;
    // 왼쪽 위 화소의 BGRA다.
    uint8 corner[4] = {};
    bool editable = false;
};

template <class Condition>
bool PumpUntil(web::BrowserEngine& engine, Condition&& condition) noexcept {
    const uint64 end = platform::MonotonicMilliseconds() + WaitMilliseconds;
    while (platform::MonotonicMilliseconds() < end) {
        engine.Pump();
        if (condition()) {
            return true;
        }

        platform::SleepFor(5);
    }

    return false;
}

void Click(web::Browser& page, Vec2 position) noexcept {
    using web::BrowserPointerAction;
    page.SendPointer({.action = BrowserPointerAction::Move, .position = position});
    page.SendPointer(
        {.action = BrowserPointerAction::Down, .position = position, .heldButtons = 1});
    page.SendPointer({.action = BrowserPointerAction::Up, .position = position});
}

} // namespace

// CEF는 한 프로세스에서 한 번만 띄울 수 있으므로 한 시험이 모두 본다. 네트워크는 쓰지 않는다.
TEST(ChromiumEngine_ShowsPageAndTakesInput) {
    SystemAllocator allocator;
    auto made = web::MakeChromiumEngine(allocator);
    if (!made && made.Error() == ErrorCode::NotFound) {
        // CEF가 없는 플랫폼이다.
        return;
    }

    REQUIRE(made);
    web::BrowserEngine& engine = *made.Value();
    PageObserver seen(allocator);
    {
        auto created = engine.CreateBrowser(allocator, {.viewport = {320, 200, 1.0f}}, seen);
        REQUIRE(created);
        web::Browser& page = *created.Value();
        page.SetFocused(true);

        // 화면·주소·제목.
        CHECK(page.LoadText("<!doctype html><title>Rocks</title><style>body{margin:0;background:"
                            "#ff0000}input{position:absolute;left:20px;top:20px;width:200px;height:"
                            "40px}</style><input id=field><script>"
                            "field.oninput=()=>rocks.postMessage(field.value)</script>",
                            "https://rocks.invalid/page"));
        CHECK(PumpUntil(engine, [&]() noexcept {
            return seen.state == web::DocumentState::Completed && seen.width == 320 &&
                   seen.height == 200 && seen.corner[2] == 255 && seen.corner[1] == 0;
        }));
        CHECK(seen.url.View() == "https://rocks.invalid/page");
        CHECK(seen.title.View() == "Rocks");
        CHECK(!page.CanGoBack());

        // 스크립트와 스크립트 메시지.
        CHECK(page.ExecuteScript("rocks.postMessage('size ' + innerWidth + ' ' + innerHeight)"));
        CHECK(PumpUntil(engine, [&]() noexcept { return seen.message.View() == "size 320 200"; }));

        // 마우스로 초점을 옮기고 글자와 조합 글자를 넣는다.
        Click(page, {60.0f, 40.0f});
        CHECK(PumpUntil(engine, [&]() noexcept { return seen.editable; }));
        page.SendCharacter('a', {});
        CHECK(PumpUntil(engine, [&]() noexcept { return seen.message.View() == "a"; }));
        constexpr char16_t Composed[] = {0xD55C};
        page.SetComposition(Composed, 1, 0);
        CHECK(PumpUntil(engine, [&]() noexcept { return seen.message.View() == "a\xED\x95\x9C"; }));
        page.CommitComposition(Composed);
        page.SendKey({.key = input::Key::Backspace});
        page.SendKey({.key = input::Key::Backspace, .down = false});
        CHECK(PumpUntil(engine, [&]() noexcept { return seen.message.View() == "a"; }));

        // 크기와 배율.
        CHECK(page.SetViewport({200, 100, 2.0f}));
        CHECK(
            PumpUntil(engine, [&]() noexcept { return seen.width == 400 && seen.height == 200; }));

        // 읽지 못한 주소와 잘못된 인자.
        seen.state = web::DocumentState::NoDocument;
        CHECK(page.LoadUrl("http://127.0.0.1:1/"));
        CHECK(
            PumpUntil(engine, [&]() noexcept { return seen.state == web::DocumentState::Failed; }));
        CHECK(page.LoadUrl("").Error() == ErrorCode::InvalidArgument);
        CHECK(page.LoadText("text", "about:blank").Error() == ErrorCode::InvalidArgument);
        CHECK(page.SetViewport({0, 0, 1.0f}).Error() == ErrorCode::InvalidArgument);
    }

    // 페이지가 모두 닫힌 뒤 엔진을 끝낸다.
    made.Value().Reset();
}

} // namespace chromium_engine_tests_file
