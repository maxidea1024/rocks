#include "../Private/MessageLog/MessageLogCategoryRow.h"
#include "../Private/MessageLog/MessageLogMessageRow.h"
#include "../Private/MessageLog/MessageLogView.h"

#include <EditorFramework/MessageLog/MessageLogListSource.h>
#include <EditorFramework/MessageLog/MessageLogListView.h>
#include <EditorFramework/MessageLog/MessageLogListing.h>
#include <EditorFramework/MessageLog/MessageLogRegistry.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/SourceCode/SourceCodeAccess.h>

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <SourceCodeAccess/SourceCodeLauncher.h>
#include <TestSupport/Test.h>
#include <UiCore/KeyEvent.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/Hyperlink.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShapeRun.h>
#include <UiFramework/Text/TextShaper.h>

// Message Log 패널 시험이다(Docs/Design/ScriptRuntime/37-EI6f4d.ko.md 32.126절 d3-D5·d3-D6
// EI6f4d3b): 빈 등록부 안내, 범주 고르기(처음 첫 listing·목록 누름·보이기 요청), SHOW 거르기, 행
// 글(코드·메시지·`파일 이름:줄:열`), Copy 글(보이는 순서, Ctrl+C), 원천 열기(Enter·위치 글 누름 →
// 가짜 실행기, 위치 없는 행은 Open Source 비활성), Version 갱신(직접·0.2 s 타이머).

namespace message_log_view_tests_file {

using namespace rocks;
using namespace rocks::editor;

namespace {

constexpr Vec2 MessageLogTestViewport{900, 300};
constexpr float MessageLogTestGlyphAdvance = 7.0f;
// 타이머 간격(0.2 s)을 넘는 시각이다(2진 소수로 정확한 값).
constexpr double MessageLogTestTimerStep = 0.25;
constexpr StringView FirstLogId = "Sparks";
constexpr StringView SecondLogId = "Build";
constexpr StringView ThirdLogId = "Third";
// Ctrl+C가 쓰지 않았음을 보는 클립보드 처음 글이다.
constexpr StringView MessageLogTestKeptClipboard = "kept";
constexpr StringView MessageLogTestCode = "C:/Tools/Code/Code.exe";
constexpr StringView MessageLogTestPath = "C:/Game/Scripts/Main.spark";
constexpr StringView MessageLogTestOtherPath = "C:/Game/Scripts/Other.spark";
constexpr StringView MessageLogTestLocation = "C:/Game/Scripts/Main.spark:12:5";
constexpr StringView MessageLogTestStatus = "Compiling...";
constexpr StringView MessageLogTestStatusToolTip = "What the status means";
constexpr StringView MessageLogTestEmpty = "Nothing to show";

// Ctrl+C가 쓴 클립보드 글이다(시험 전역 — 실제 클립보드를 건드리지 않는다).
String* gMessageLogClipboard = nullptr;

Result<void> WriteMessageLogClipboard(StringView text) noexcept {
    return gMessageLogClipboard ? gMessageLogClipboard->TryAssign(text)
                                : Result<void>::Failure(ErrorCode::NotReady);
}

// run이 없을 때 시험 shaper가 쓰는 글자 크기다.
constexpr float MessageLogTestRunFontSize = 10.0f;

// UTF-8 글자의 둘째 byte부터다.
bool IsMessageLogTestContinuation(char byte) noexcept {
    return (static_cast<uint8>(byte) & 0xC0u) == 0x80u;
}

// 글자마다 같은 폭으로 자르는 시험 shaper다.
class MessageLogTestShaper final : public ui::TextShaper {
public:
    explicit MessageLogTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> ShapeStyled(ui::TextLabel& label, StringView resolved,
                             const ui::FontStyle& style) noexcept override {
        return ShapePlain(label, resolved, style.size);
    }

    Result<void> Shape(ui::TextLabel& label, const Text& text, float size) noexcept override {
        TextPersistentView view;
        auto got = text.TryGetPersistentForm(view);
        if (!got) {
            return got;
        }

        return ShapePlain(label, view.source, size);
    }

    Result<void> ShapeRuns(Allocator&, ui::TextLabel& label, StringView plain,
                           Span<const ui::TextShapeRun> runs,
                           const ui::ParagraphShapeOptions&) noexcept override {
        return ShapePlain(label, plain,
                          runs.IsEmpty() ? MessageLogTestRunFontSize : runs[0].font.size);
    }

private:
    Result<void> ShapePlain(ui::TextLabel& label, StringView plain, float size) noexcept {
        Array<text::TextCluster> clusters(allocator_);
        for (usize end = 1; end <= plain.ByteCount(); ++end) {
            if (end < plain.ByteCount() && IsMessageLogTestContinuation(plain.Data()[end])) {
                continue;
            }

            if (auto added =
                    clusters.TryPushBack({.byteEnd = end, .advance = MessageLogTestGlyphAdvance});
                !added) {
                return added;
            }
        }

        return label.SetShapedText(plain, clusters.View(), {}, size + 4, false);
    }

    Allocator& allocator_;
};

// 시험이 메시지를 정하는 listing이다. 복사 글은 "코드: 메시지"다.
class TestListing final : public MessageLogListing {
public:
    explicit TestListing(Allocator& allocator) noexcept : messages(allocator) {
    }

    uint64 Version() const noexcept override {
        return version;
    }

    usize Count() const noexcept override {
        return messages.Size();
    }

    MessageLogMessageView At(usize index) const noexcept override {
        return messages[index];
    }

    Result<void> AppendCopyText(usize index, StringBuilderBase& out) const noexcept override {
        return out.TryAppendFormat("{}: {}", messages[index].code, messages[index].text);
    }

    Text StatusText() const noexcept override {
        return status ? Text::FromValue(MessageLogTestStatus) : Text();
    }

    Text StatusToolTip() const noexcept override {
        return statusToolTip ? Text::FromValue(MessageLogTestStatusToolTip) : Text();
    }

    bool ShowsEmptyText() const noexcept override {
        return showsEmptyText;
    }

    bool AllowsClear() const noexcept override {
        return allowsClear;
    }

    bool CanOpen(usize index) const noexcept override {
        (void)index;
        return opensItself;
    }

    void Open(usize index) noexcept override {
        opened = index;
        ++opens;
    }

    void OpenDoubleClicked(usize index) noexcept override {
        opened = index;
        ++doubleClicks;
    }

    // 메시지를 더하고 Version을 올린다.
    void Add(MessageLogMessageView message) noexcept {
        REQUIRE(messages.TryPushBack(message));
        ++version;
    }

    // 메시지를 모두 빼고 Version을 올린다(새 compile이 목록을 줄인 것과 같다).
    void Clear() noexcept override {
        messages.Clear();
        ++version;
    }

    Array<MessageLogMessageView> messages;
    uint64 version = 1;
    bool status = false;
    bool statusToolTip = false;
    bool showsEmptyText = true;
    bool allowsClear = false;
    // 위치를 listing이 여는가와 그 요청이다.
    bool opensItself = false;
    usize opened = 0;
    uint32 opens = 0;
    uint32 doubleClicks = 0;
};

// listing 하나만 보이는 화면의 출처다.
class SingleListingSource final : public MessageLogListSource {
public:
    explicit SingleListingSource(TestListing& listing) noexcept : listing_(listing) {
    }

    MessageLogListing* Listing() const noexcept override {
        return &listing_;
    }

    uint64 Version() const noexcept override {
        return 1;
    }

private:
    TestListing& listing_;
};

// 오류·경고·정보 세 메시지다(위치: 줄 있음 · 파일만 · 없음).
void AddThreeMessages(TestListing& listing) noexcept {
    listing.Add({.severity = MessageLogSeverity::Error,
                 .code = "SPK100",
                 .text = "first",
                 .location = {.path = MessageLogTestPath, .line = 12, .column = 5}});
    listing.Add({.severity = MessageLogSeverity::Warning,
                 .code = "SPK200",
                 .text = "second",
                 .location = {.path = MessageLogTestOtherPath}});
    listing.Add({.severity = MessageLogSeverity::Info, .code = "SPK300", .text = "third"});
}

// 부른 것을 적는 가짜 실행기다(VS Code만 찾는다).
class ViewTestLauncher final : public source_code::SourceCodeLauncher {
public:
    explicit ViewTestLauncher(Allocator& allocator) noexcept : lastLocation(allocator) {
    }

    Result<void> CheckSourceFile(StringView path) noexcept override {
        (void)path;
        return Result<void>::Success();
    }

    Result<void> FindVisualStudioCode(String& found) noexcept override {
        return found.TryAssign(MessageLogTestCode);
    }

    Result<void> FindVisualStudio(String& devenv) noexcept override {
        (void)devenv;
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Result<source_code::VisualStudioOpen>
    OpenInRunningVisualStudio(StringView path, uint32 line, uint32 column) noexcept override {
        (void)path;
        (void)line;
        (void)column;
        return Result<source_code::VisualStudioOpen>::Failure(ErrorCode::NotFound);
    }

    Result<source_code::SourceLaunch> Launch(StringView executable,
                                             Span<const StringView> arguments) noexcept override {
        (void)executable;
        ++launches;
        if (!arguments.IsEmpty()) {
            if (auto kept = lastLocation.TryAssign(arguments[arguments.Size() - 1]); !kept) {
                return Result<source_code::SourceLaunch>::Failure(kept.Error());
            }
        }

        return Result<source_code::SourceLaunch>::Success({});
    }

    Result<void> OpenWithDefaultApp(StringView path) noexcept override {
        (void)path;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    uint32 launches = 0;
    String lastLocation;
};

// 패널 하나를 Application 루트에 두고 주입 시계로 프레임을 돌리는 시험대다.
struct ViewBench {
    explicit ViewBench(Allocator& allocator, SourceCodeAccess* sourceCode = nullptr) noexcept
        : allocator_(allocator), registry(allocator), app(allocator), sourceCode_(sourceCode) {
    }

    ~ViewBench() noexcept {
        app.SetRoot({});
    }

    bool Make() noexcept {
        auto shaper = SharedPtr<MessageLogTestShaper>::TryMake(allocator_, allocator_);
        auto root = SharedPtr<ui::Overlay>::TryMake(allocator_, allocator_);
        if (!shaper || !root) {
            return false;
        }

        auto made = SharedPtr<MessageLogView>::TryMake(
            allocator_, allocator_, SharedPtr<ui::TextShaper>(shaper.Value()), registry,
            sourceCode_, ui::Platform{.writeClipboardText = &WriteMessageLogClipboard});
        if (!made || !made.Value()->Initialize() || !root.Value()->TryAddChild(made.Value())) {
            return false;
        }

        view = made.Value();
        host = root.Value();
        app.SetClock(clock.Function());
        app.SetRoot(host);
        return Frame();
    }

    bool Frame(double seconds = 0) noexcept {
        clock.Advance(seconds);
        app.BeginFrame();
        return static_cast<bool>(
            app.UpdatePaintCache(ui::Geometry::Root(MessageLogTestViewport, {}), 1));
    }

    // 보이는 자리 row의 행이다(만들어지지 않았으면 nullptr).
    const MessageLogMessageRow* Row(usize row) const noexcept {
        ui::ListView& list = *view->List().Messages();
        for (usize at = 0; at < list.ChildCount(); ++at) {
            const auto* found = ui::ElementCast<MessageLogMessageRow>(list.ChildAt(at));
            if (found && found->Key() == MessageLogView::KeyOf(row)) {
                return found;
            }
        }

        return nullptr;
    }

    Allocator& allocator_;
    MessageLogRegistry registry;
    ui::ManualClock clock;
    ui::Application app;
    SourceCodeAccess* sourceCode_;
    SharedPtr<ui::Overlay> host;
    SharedPtr<MessageLogView> view;
};

ui::KeyReply PressKey(MessageLogView& view, input::Key key, bool control) noexcept {
    const auto down = input::InputEvent::KeyDown(key);
    return view.OnKeyEvent(ui::KeyEvent{.input = down, .chord = {.control = control}});
}

} // namespace

// 등록부가 비면 안내 글이 보이고 메시지 목록은 접힌다. 첫 등록은 다음 갱신에 범주와 목록을 보인다.
TEST(MessageLogView_EmptyRegistryShowsHint) {
    SystemAllocator allocator;
    ViewBench bench(allocator);
    REQUIRE(bench.Make());
    MessageLogView& view = *bench.view;
    CHECK(view.CategoryCount() == 0);
    CHECK(view.SelectedListing() == MessageLogView::NoListing);
    CHECK(view.EmptyHint()->GetVisibility() == ui::Visibility::Visible);
    CHECK(view.EmptyHint()->GetText() == "No message logs are registered.");
    CHECK(view.List().GetVisibility() == ui::Visibility::Collapsed);
    CHECK(view.List().StatusLabel()->GetVisibility() == ui::Visibility::Hidden);

    TestListing listing(allocator);
    AddThreeMessages(listing);
    REQUIRE(bench.registry.Register(FirstLogId, Text::FromValue("Sparks"), listing));
    view.Refresh();
    REQUIRE(view.CategoryCount() == 1);
    CHECK(view.CategoryName(0).SourcePattern() == "Sparks");
    CHECK(view.SelectedListing() == 0);
    CHECK(view.List().VisibleCount() == 3);
    CHECK(view.EmptyHint()->GetVisibility() == ui::Visibility::Collapsed);
    CHECK(view.List().GetVisibility() == ui::Visibility::Visible);

    // 해제하면 다시 안내 글이다.
    REQUIRE(bench.registry.Unregister(FirstLogId));
    view.Refresh();
    CHECK(view.CategoryCount() == 0);
    CHECK(view.SelectedListing() == MessageLogView::NoListing);
    CHECK(view.List().VisibleCount() == 0);
    CHECK(view.EmptyHint()->GetVisibility() == ui::Visibility::Visible);
}

// 처음에는 첫 listing을 고른다. 범주 목록을 고르면 그 listing이고, 보이기 요청은 다음 갱신에 그
// listing을 고른다. 범위 밖 index는 InvalidArgument다.
TEST(MessageLogView_SelectsCategory) {
    SystemAllocator allocator;
    ViewBench bench(allocator);
    TestListing first(allocator);
    TestListing second(allocator);
    AddThreeMessages(first);
    second.Add({.severity = MessageLogSeverity::Error, .code = "BLD1", .text = "only"});
    second.status = true;
    REQUIRE(bench.registry.Register(FirstLogId, Text::FromValue("Sparks"), first));
    REQUIRE(bench.registry.Register(SecondLogId, Text::FromValue("Build"), second));
    REQUIRE(bench.Make());
    MessageLogView& view = *bench.view;
    REQUIRE(view.CategoryCount() == 2);
    CHECK(view.CategoryName(1).SourcePattern() == "Build");
    CHECK(view.SelectedListing() == 0);
    CHECK(view.SelectedListingObject() == &first);
    CHECK(view.List().VisibleCount() == 3);
    CHECK(view.List().StatusLabel()->GetVisibility() == ui::Visibility::Hidden);

    // 범주 목록을 고르면(사용자 고름과 같은 선택 바뀜) 그 listing이고 상태 글이 보인다.
    REQUIRE(view.Categories()->SelectIndex(1));
    CHECK(view.SelectedListing() == 1);
    CHECK(view.List().VisibleCount() == 1);
    CHECK(view.List().StatusLabel()->GetVisibility() == ui::Visibility::Visible);
    CHECK(view.List().StatusLabel()->GetText() == MessageLogTestStatus);

    REQUIRE(view.SelectListing(0));
    CHECK(view.SelectedListing() == 0);
    CHECK(view.Categories()->IsSelected(MessageLogView::KeyOf(0)));
    CHECK(!view.Categories()->IsSelected(MessageLogView::KeyOf(1)));
    CHECK(!view.SelectListing(2));

    // 보이기 요청은 다음 갱신에 그 listing을 고른다.
    uint32 opened = 0;
    bench.registry.SetShowAction(
        MessageLogRegistry::ShowAction::CreateLambda([&opened]() noexcept { ++opened; }));
    REQUIRE(bench.registry.Show(SecondLogId));
    CHECK(opened == 1);
    view.Refresh();
    CHECK(view.SelectedListing() == 1);
    CHECK(view.Categories()->IsSelected(MessageLogView::KeyOf(1)));

    // 앞 listing이 빠져도 고른 listing을 잇는다(등록 번호).
    REQUIRE(bench.registry.Unregister(FirstLogId));
    view.Refresh();
    REQUIRE(view.CategoryCount() == 1);
    CHECK(view.SelectedListing() == 0);
    CHECK(view.SelectedListingObject() == &second);
    bench.registry.SetShowAction({});
}

// SHOW 거르기는 심각도마다 끄고 켜며, 보이는 자리는 listing index를 가리킨다.
TEST(MessageLogView_SeverityFilter) {
    SystemAllocator allocator;
    ViewBench bench(allocator);
    TestListing listing(allocator);
    AddThreeMessages(listing);
    REQUIRE(bench.registry.Register(FirstLogId, Text::FromValue("Sparks"), listing));
    REQUIRE(bench.Make());
    MessageLogView& view = *bench.view;
    CHECK(view.List().IsSeverityShown(MessageLogSeverity::Error));
    CHECK(view.List().IsSeverityShown(MessageLogSeverity::Warning));
    CHECK(view.List().IsSeverityShown(MessageLogSeverity::Info));
    REQUIRE(view.List().VisibleCount() == 3);

    view.List().SetSeverityShown(MessageLogSeverity::Warning, false);
    CHECK(!view.List().IsSeverityShown(MessageLogSeverity::Warning));
    REQUIRE(view.List().VisibleCount() == 2);
    CHECK(view.List().VisibleMessage(0) == 0);
    CHECK(view.List().VisibleMessage(1) == 2);

    view.List().SetSeverityShown(MessageLogSeverity::Error, false);
    view.List().SetSeverityShown(MessageLogSeverity::Info, false);
    CHECK(view.List().VisibleCount() == 0);
    // 거르기는 listing을 바꾸지 않는다(안내 글은 등록부가 빌 때만).
    CHECK(view.EmptyHint()->GetVisibility() == ui::Visibility::Collapsed);

    view.List().SetSeverityShown(MessageLogSeverity::Info, true);
    REQUIRE(view.List().VisibleCount() == 1);
    CHECK(view.List().VisibleMessage(0) == 2);
}

// 행은 코드·메시지·위치 글(`파일 이름:줄:열`, 줄이 없으면 파일 이름, 위치가 없으면 빈 칸)이다.
TEST(MessageLogView_RowText) {
    SystemAllocator allocator;
    ViewBench bench(allocator);
    TestListing listing(allocator);
    AddThreeMessages(listing);
    REQUIRE(bench.registry.Register(FirstLogId, Text::FromValue("Sparks"), listing));
    REQUIRE(bench.Make());

    const MessageLogMessageRow* first = bench.Row(0);
    const MessageLogMessageRow* second = bench.Row(1);
    const MessageLogMessageRow* third = bench.Row(2);
    REQUIRE(first != nullptr);
    REQUIRE(second != nullptr);
    REQUIRE(third != nullptr);
    CHECK(first->Severity() == MessageLogSeverity::Error);
    CHECK(first->CodeLabel()->GetText() == "SPK100");
    CHECK(first->TextLabelCell()->GetText() == "first");
    CHECK(first->HasLocation());
    CHECK(first->LocationLink()->GetText() == "Main.spark:12:5");
    CHECK(second->Severity() == MessageLogSeverity::Warning);
    CHECK(second->LocationLink()->GetText() == "Other.spark");
    CHECK(third->Severity() == MessageLogSeverity::Info);
    CHECK(!third->HasLocation());
    CHECK(third->LocationLink() == nullptr);
    // 위치 링크는 메시지 바로 뒤에 이어진다.
    const ui::Geometry& message = first->TextLabelCell()->GetGeometry();
    CHECK(first->LocationLink()->GetGeometry().render.Apply({}).x ==
          message.render.Apply({message.size.x, 0}).x + 8);
}

// 거르기 없이 listing 하나만 보이는 목록이다(머티리얼 편집기의 Stats). 비면 안내 글이 보이고, 상태
// 글의 툴팁은 listing이 정한다.
TEST(MessageLogView_SingleListingWithoutFilter) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<MessageLogTestShaper>::TryMake(allocator, allocator);
    auto root = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
    auto made = SharedPtr<MessageLogListView>::TryMake(allocator, allocator);
    REQUIRE(shaper && root && made);
    MessageLogListView& view = *made.Value();
    REQUIRE(view.Initialize({.shaper = SharedPtr<ui::TextShaper>(shaper.Value()),
                             .hasFilter = false,
                             .emptyText = Text::FromValue(MessageLogTestEmpty)}));
    REQUIRE(root.Value()->TryAddChild(made.Value()));
    ui::ManualClock clock;
    ui::Application app(allocator);
    app.SetClock(clock.Function());
    app.SetRoot(root.Value());
    TestListing listing(allocator);
    listing.status = true;
    SingleListingSource source(listing);
    view.SetSource(&source);
    REQUIRE(app.UpdatePaintCache(ui::Geometry::Root(MessageLogTestViewport, {}), 1));
    CHECK(view.ShowMenu() == nullptr);
    REQUIRE(view.EmptyLabel() != nullptr);
    CHECK(view.EmptyLabel()->GetText() == MessageLogTestEmpty);
    CHECK(view.EmptyLabel()->GetVisibility() == ui::Visibility::HitTestInvisible);
    CHECK(view.StatusLabel()->GetText() == MessageLogTestStatus);
    // 정한 툴팁이 없으면 줄여 보일 때만 전체 글이 툴팁이다.
    CHECK(!view.StatusLabel()->MakeToolTip());

    listing.statusToolTip = true;
    AddThreeMessages(listing);
    view.Refresh();
    REQUIRE(app.UpdatePaintCache(ui::Geometry::Root(MessageLogTestViewport, {}), 1));
    CHECK(view.VisibleCount() == 3);
    CHECK(view.EmptyLabel()->GetVisibility() == ui::Visibility::Collapsed);
    CHECK(view.StatusLabel()->MakeToolTip());

    listing.statusToolTip = false;
    listing.Clear();
    view.Refresh();
    CHECK(view.EmptyLabel()->GetVisibility() == ui::Visibility::HitTestInvisible);
    CHECK(!view.StatusLabel()->MakeToolTip());

    // 만들지 못한 목록은 "없음"이라고 하지 않는다.
    listing.showsEmptyText = false;
    ++listing.version;
    view.Refresh();
    CHECK(view.EmptyLabel()->GetVisibility() == ui::Visibility::Collapsed);
    view.SetSource(nullptr);
    app.SetRoot({});
}

// 메시지와 위치 링크는 색을 정하지 않는다(고른 행의 글자색은 목록이 준다 — UiToolkit 53.16절).
TEST(MessageLogView_SelectedRowText) {
    SystemAllocator allocator;
    ViewBench bench(allocator);
    TestListing listing(allocator);
    AddThreeMessages(listing);
    REQUIRE(bench.registry.Register(FirstLogId, Text::FromValue("Sparks"), listing));
    REQUIRE(bench.Make());
    const MessageLogMessageRow* row = bench.Row(0);
    REQUIRE(row != nullptr);
    const ui::ColorRef inherited{ui::ColorSource::Foreground};
    CHECK(row->TextLabelCell()->GetColor() == inherited);
    CHECK(row->LocationLink()->Label()->GetColor() == inherited);

    REQUIRE(bench.view->List().Messages()->SelectIndex(0));
    row = bench.Row(0);
    REQUIRE(row != nullptr);
    CHECK(row->TextLabelCell()->GetColor() == inherited);
    CHECK(row->LocationLink()->Label()->GetColor() == inherited);
}

// 범주 행은 메시지 수를 보이고, CLEAR는 비울 수 있는 listing에만 있다. 메시지가 없으면 꺼진다.
TEST(MessageLogView_ClearAndCounts) {
    SystemAllocator allocator;
    ViewBench bench(allocator);
    TestListing listing(allocator);
    AddThreeMessages(listing);
    REQUIRE(bench.registry.Register(FirstLogId, Text::FromValue("Sparks"), listing));
    REQUIRE(bench.Make());
    MessageLogView& view = *bench.view;
    CHECK(view.CategoryMessageCount(0) == 3);
    auto* category = ui::ElementCast<MessageLogCategoryRow>(view.Categories()->ChildAt(0));
    REQUIRE(category != nullptr);
    CHECK(category->NameLabel()->GetText() == "Sparks (3)");
    ui::Button* clear = view.List().ClearButton();
    REQUIRE(clear != nullptr);
    CHECK(clear->GetVisibility() == ui::Visibility::Collapsed);

    listing.allowsClear = true;
    ++listing.version;
    view.Refresh();
    REQUIRE(bench.Frame());
    CHECK(clear->GetVisibility() == ui::Visibility::Visible);
    CHECK(clear->IsEnabled());
    const ui::Geometry& button = clear->GetGeometry();
    const Vec2 center = button.render.Apply(button.size * 0.5f);
    REQUIRE(bench.app.RoutePointer({ui::PointerEventType::Down, center}));
    REQUIRE(bench.app.RoutePointer({ui::PointerEventType::Up, center}));
    CHECK(listing.Count() == 0);
    CHECK(view.List().VisibleCount() == 0);
    CHECK(!clear->IsEnabled());
    view.Refresh();
    REQUIRE(bench.Frame());
    CHECK(view.CategoryMessageCount(0) == 0);
    category = ui::ElementCast<MessageLogCategoryRow>(view.Categories()->ChildAt(0));
    REQUIRE(category != nullptr);
    CHECK(category->NameLabel()->GetText() == "Sparks");
}

// Copy는 고른 메시지를 보이는 순서로 줄마다 쓴다(Ctrl+C와 같다). 고른 것이 없으면 쓰지 않는다.
TEST(MessageLogView_CopyText) {
    SystemAllocator allocator;
    ViewBench bench(allocator);
    TestListing listing(allocator);
    AddThreeMessages(listing);
    REQUIRE(bench.registry.Register(FirstLogId, Text::FromValue("Sparks"), listing));
    REQUIRE(bench.Make());
    MessageLogView& view = *bench.view;

    String text(allocator);
    REQUIRE(view.List().SelectedText(text));
    CHECK(text.IsEmpty());
    // 뒤 것을 먼저 골라도 보이는 순서다.
    REQUIRE(view.List().Messages()->SetItemSelection(MessageLogView::KeyOf(2), true));
    REQUIRE(view.List().Messages()->SetItemSelection(MessageLogView::KeyOf(0), true));
    REQUIRE(view.List().SelectedText(text));
    CHECK(text.View() == "SPK100: first\nSPK300: third");

    String clipboard(allocator);
    gMessageLogClipboard = &clipboard;
    CHECK(PressKey(view, input::Key::C, true).IsHandled());
    gMessageLogClipboard = nullptr;
    CHECK(clipboard.View() == "SPK100: first\nSPK300: third");

    // 거르기를 바꾸면 선택을 지운다(메시지에 안정 키가 없다).
    view.List().SetSeverityShown(MessageLogSeverity::Warning, false);
    REQUIRE(view.List().SelectedText(text));
    CHECK(text.IsEmpty());
}

// 원천 열기: Enter·위치 글 누름은 원천 열기 서비스로 연다(가짜 실행기 — VS Code `-g 경로:줄:열`).
// 위치 없는 행은 Open Source가 비활성이고 열지 않는다. 서비스가 없으면 열지 않는다.
TEST(MessageLogView_OpensSource) {
    SystemAllocator allocator;
    ViewTestLauncher launcher(allocator);
    EditorNotifications notifications;
    SourceCodeAccess access(allocator, launcher, nullptr, notifications);
    ViewBench bench(allocator, &access);
    TestListing listing(allocator);
    AddThreeMessages(listing);
    REQUIRE(bench.registry.Register(FirstLogId, Text::FromValue("Sparks"), listing));
    REQUIRE(bench.Make());
    MessageLogView& view = *bench.view;

    CHECK(!view.List().CanOpenSelected());
    REQUIRE(view.List().SelectRow(0));
    CHECK(view.List().CanOpenSelected());
    CHECK(PressKey(view, input::Key::Enter, false).IsHandled());
    CHECK(launcher.launches == 1);
    CHECK(launcher.lastLocation.View() == MessageLogTestLocation);

    // 위치 없는 행만 고르면 Open Source가 비활성이고 Enter는 처리하지 않는다.
    REQUIRE(view.List().SelectRow(2));
    CHECK(!view.List().CanOpenSelected());
    CHECK(!PressKey(view, input::Key::Enter, false).IsHandled());
    view.List().OpenSelected();
    CHECK(launcher.launches == 1);

    // 위치 글을 누르면(놓을 때) 그 행의 원천을 연다. 줄이 없는 위치는 줄 1이다.
    const MessageLogMessageRow* second = bench.Row(1);
    REQUIRE(second != nullptr);
    const ui::Geometry& location = second->LocationLink()->GetGeometry();
    const Vec2 center = location.render.Apply(location.size * 0.5f);
    REQUIRE(bench.app.RoutePointer({ui::PointerEventType::Down, center}));
    REQUIRE(bench.app.RoutePointer({ui::PointerEventType::Up, center}));
    CHECK(launcher.launches == 2);
    CHECK(launcher.lastLocation.View() == "C:/Game/Scripts/Other.spark:1:1");

    // 서비스가 없는 패널은 열지 않는다(Warning).
    ViewBench bare(allocator);
    REQUIRE(bare.registry.Register(FirstLogId, Text::FromValue("Sparks"), listing));
    REQUIRE(bare.Make());
    REQUIRE(bare.view->List().SelectRow(0));
    bare.view->List().OpenSelected();
    CHECK(launcher.launches == 2);
}

// listing이 위치를 여는 메시지는 위치 글과 두 번 누르기를 따로 알린다.
TEST(MessageLogView_ListingOpensItself) {
    SystemAllocator allocator;
    ViewBench bench(allocator);
    TestListing listing(allocator);
    AddThreeMessages(listing);
    listing.opensItself = true;
    REQUIRE(bench.registry.Register(FirstLogId, Text::FromValue("Sparks"), listing));
    REQUIRE(bench.Make());
    const auto press = [&](const ui::Geometry& at, Vec2 place, uint8 clicks) noexcept {
        ui::PointerEvent down{ui::PointerEventType::Down, at.render.Apply(at.size * place)};
        down.clickCount = clicks;
        ui::PointerEvent up{ui::PointerEventType::Up, down.position};
        return bench.app.RoutePointer(down).IsOk() && bench.app.RoutePointer(up).IsOk();
    };

    const MessageLogMessageRow* row = bench.Row(1);
    REQUIRE(row != nullptr && press(row->LocationLink()->GetGeometry(), {0.5f, 0.5f}, 1));
    CHECK(listing.opens == 1 && listing.doubleClicks == 0 && listing.opened == 1);

    // 위치 글이 아닌 왼쪽 끝이다.
    row = bench.Row(2);
    constexpr Vec2 RowStart{0.01f, 0.5f};
    REQUIRE(row != nullptr && press(row->GetGeometry(), RowStart, 1) &&
            press(row->GetGeometry(), RowStart, 2));
    CHECK(listing.opens == 1 && listing.doubleClicks == 1 && listing.opened == 2);
}

// listing Version이 바뀌면 갱신이 목록을 다시 짓는다(직접 Refresh와 0.2 s 타이머). 바뀌지 않으면
// 선택을 그대로 둔다.
TEST(MessageLogView_RefreshFollowsVersion) {
    SystemAllocator allocator;
    ViewBench bench(allocator);
    TestListing listing(allocator);
    listing.Add({.severity = MessageLogSeverity::Error, .code = "SPK100", .text = "first"});
    REQUIRE(bench.registry.Register(FirstLogId, Text::FromValue("Sparks"), listing));
    REQUIRE(bench.Make());
    MessageLogView& view = *bench.view;
    REQUIRE(view.List().VisibleCount() == 1);

    // 바뀐 것이 없으면 선택을 지우지 않는다.
    REQUIRE(view.List().SelectRow(0));
    view.Refresh();
    CHECK(view.List().Messages()->IsSelected(MessageLogView::KeyOf(0)));

    listing.Add({.severity = MessageLogSeverity::Warning, .code = "SPK200", .text = "second"});
    CHECK(view.List().VisibleCount() == 1);
    view.Refresh();
    CHECK(view.List().VisibleCount() == 2);
    CHECK(!view.List().Messages()->IsSelected(MessageLogView::KeyOf(0)));

    // 타이머가 같은 갱신을 부른다.
    listing.Add({.severity = MessageLogSeverity::Info, .code = "SPK300", .text = "third"});
    REQUIRE(bench.Frame());
    CHECK(view.List().VisibleCount() == 2);
    REQUIRE(bench.Frame(MessageLogTestTimerStep));
    CHECK(view.List().VisibleCount() == 3);
    REQUIRE(bench.Frame());
    CHECK(bench.Row(2) != nullptr);
}

// listing이 줄었는데 갱신 전이면(d3 리뷰 M1) 보이는 행 index가 범위를 넘거나 다른 메시지를
// 가리킨다. 사용자 동작(Ctrl+C·Enter·Open Source)은 먼저 다시 짓고(선택이 지워진다) 아무것도 하지
// 않는다. 읽기(고른 글·Open Source 활성)는 낡았으면 빈 값·거짓이다. 그리기는 옛 행을 둔다.
TEST(MessageLogView_StaleListingRebuildsBeforeActions) {
    SystemAllocator allocator;
    ViewTestLauncher launcher(allocator);
    EditorNotifications notifications;
    SourceCodeAccess access(allocator, launcher, nullptr, notifications);
    ViewBench bench(allocator, &access);
    TestListing listing(allocator);
    AddThreeMessages(listing);
    REQUIRE(bench.registry.Register(FirstLogId, Text::FromValue("Sparks"), listing));
    REQUIRE(bench.Make());
    MessageLogView& view = *bench.view;
    CHECK(view.List().IsCurrent());

    // Ctrl+C: 고른 index 2는 줄어든 listing 밖이다.
    REQUIRE(view.List().Messages()->SetItemSelection(MessageLogView::KeyOf(0), true));
    REQUIRE(view.List().Messages()->SetItemSelection(MessageLogView::KeyOf(2), true));
    listing.Clear();
    listing.Add({.severity = MessageLogSeverity::Error,
                 .code = "SPK900",
                 .text = "only",
                 .location = {.path = MessageLogTestOtherPath, .line = 3, .column = 1}});
    CHECK(!view.List().IsCurrent());
    CHECK(!view.List().CanOpenSelected());
    String text(allocator);
    REQUIRE(view.List().SelectedText(text));
    CHECK(text.IsEmpty());
    REQUIRE(bench.Frame());
    CHECK(view.List().VisibleCount() == 3);

    String clipboard(allocator);
    REQUIRE(clipboard.TryAssign(MessageLogTestKeptClipboard));
    gMessageLogClipboard = &clipboard;
    CHECK(PressKey(view, input::Key::C, true).IsHandled());
    gMessageLogClipboard = nullptr;
    CHECK(clipboard.View() == MessageLogTestKeptClipboard);
    CHECK(view.List().IsCurrent());
    CHECK(view.List().VisibleCount() == 1);
    CHECK(!view.List().Messages()->IsSelected(MessageLogView::KeyOf(0)));

    // Enter: 고른 행 0이 다시 지은 뒤엔 다른 메시지다 — 열지 않는다.
    REQUIRE(view.List().SelectRow(0));
    listing.Clear();
    listing.Add({.severity = MessageLogSeverity::Error,
                 .code = "SPK901",
                 .text = "replaced",
                 .location = {.path = MessageLogTestPath, .line = 12, .column = 5}});
    CHECK(!PressKey(view, input::Key::Enter, false).IsHandled());
    CHECK(launcher.launches == 0);
    CHECK(view.List().IsCurrent());
    CHECK(!view.List().Messages()->IsSelected(MessageLogView::KeyOf(0)));

    // Open Source(행 메뉴)도 다시 짓기만 한다. 다시 고르면 연다.
    REQUIRE(view.List().SelectRow(0));
    listing.Add({.severity = MessageLogSeverity::Info, .code = "SPK902", .text = "more"});
    view.List().OpenSelected();
    CHECK(launcher.launches == 0);
    CHECK(view.List().VisibleCount() == 2);
    REQUIRE(view.List().SelectRow(0));
    view.List().OpenSelected();
    CHECK(launcher.launches == 1);
    CHECK(launcher.lastLocation.View() == MessageLogTestLocation);
}

// 앞 listing이 빠지면(d3 리뷰 S1) 고른 listing은 등록 번호로 이어진다 — index가 줄어도 같은
// listing에 남는다.
TEST(MessageLogView_KeepsListingWhenEarlierUnregisters) {
    SystemAllocator allocator;
    ViewBench bench(allocator);
    TestListing first(allocator);
    TestListing second(allocator);
    TestListing third(allocator);
    first.Add({.severity = MessageLogSeverity::Error, .code = "SPK100", .text = "first"});
    AddThreeMessages(third);
    REQUIRE(bench.registry.Register(FirstLogId, Text::FromValue("Sparks"), first));
    REQUIRE(bench.registry.Register(SecondLogId, Text::FromValue("Build"), second));
    REQUIRE(bench.registry.Register(ThirdLogId, Text::FromValue("Third"), third));
    REQUIRE(bench.Make());
    MessageLogView& view = *bench.view;
    REQUIRE(view.SelectListing(2));
    REQUIRE(view.List().VisibleCount() == 3);

    REQUIRE(bench.registry.Unregister(FirstLogId));
    view.Refresh();
    CHECK(view.SelectedListing() == 1);
    CHECK(bench.registry.IdAt(view.SelectedListing()) == ThirdLogId);
    CHECK(view.List().VisibleCount() == 3);

    // 고른 listing이 빠지면 첫 listing으로 간다.
    REQUIRE(bench.registry.Unregister(ThirdLogId));
    view.Refresh();
    CHECK(view.SelectedListing() == 0);
    CHECK(bench.registry.IdAt(0) == SecondLogId);
    CHECK(view.List().VisibleCount() == 0);
}

} // namespace message_log_view_tests_file
