#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Json.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabSpawners.h>
#include <UiCore/ManualClock.h>
#include <UiCore/OsFileDragOperation.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/StyleSet.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Tests/BasicsBench.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 독 배치 시험이다(Docs/Design/RocksStrata 5장 — FrameTests에서 옮김): 탭 옮기기·복원과
// 배치 JSON 검사.

using namespace rocks;
using namespace rocks::ui;

TEST(ToolElements_DockTabCloseButtonFollowsSelectionAndPointer) {
    SystemAllocator allocator;
    auto manager = SharedPtr<DockManager>::TryMake(allocator, allocator);
    auto firstTitle = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto secondTitle = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto firstBody = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto secondBody = SharedPtr<Frame>::TryMake(allocator, allocator);
    REQUIRE(manager && firstTitle && secondTitle && firstBody && secondBody);
    firstTitle.Value()->SetDesiredSize({100, 16});
    secondTitle.Value()->SetDesiredSize({100, 16});
    REQUIRE(manager.Value()->RegisterTab({"First", firstTitle.Value(), firstBody.Value()}));
    REQUIRE(manager.Value()->RegisterTab({"Second", secondTitle.Value(), secondBody.Value()}));
    REQUIRE(manager.Value()->OpenTab("First"));
    REQUIRE(manager.Value()->Dock("Second", "First", DockSide::Center));

    Application app(allocator);
    app.SetRoot(manager.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({500, 300}, {}), 1));
    Element* firstHeader = firstTitle.Value()->Parent()->Parent();
    Element* secondHeader = secondTitle.Value()->Parent()->Parent();
    Element* close = firstHeader->ChildAt(1);
    Element* selectedClose = secondHeader->ChildAt(1);
    REQUIRE(close && selectedClose);
    CHECK(close->GetRenderOpacity() == 0.0f);
    CHECK(!close->IsAccessible());
    CHECK(selectedClose->GetRenderOpacity() == 1.0f);
    CHECK(selectedClose->IsAccessible());
    CHECK(selectedClose->SupportsKeyboardFocus());
    REQUIRE(app.SetFocus(0, *selectedClose));
    REQUIRE(manager.Value()->ActivateTab("First"));
    CHECK(!app.GetFocus(0));
    CHECK(close->IsAccessible());
    REQUIRE(manager.Value()->ActivateTab("Second"));
    const Geometry& bounds = close->GetGeometry();
    const Vec2 point = bounds.render.Apply(bounds.size * 0.5f);
    REQUIRE(app.RoutePointer({PointerEventType::Move, point}));
    CHECK(close->GetRenderOpacity() == 1.0f);
    REQUIRE(app.RoutePointer({PointerEventType::Down, point}));
    REQUIRE(app.RoutePointer({PointerEventType::Move, {0, 100}}));
    REQUIRE(app.RoutePointer({PointerEventType::Move, point}));
    REQUIRE(app.RoutePointer({PointerEventType::Up, point}));
    // 닫기는 다음 프레임이다(버튼 콜백 안에서 그 버튼이 든 탭 머리를 지우지 않는다 — 6.1절).
    CHECK(manager.Value()->IsOpen("First"));
    app.BeginFrame();
    REQUIRE(app.UpdatePaintCache(Geometry::Root({500, 300}, {}), 1));
    CHECK(!manager.Value()->IsOpen("First"));
    CHECK(manager.Value()->IsOpen("Second"));
    app.SetRoot({});
}

namespace {

// 코드 포인트마다 폭 7인 클러스터 하나를 내는 시험 셰이퍼다(닫기 툴팁 글자).
class DockTipShaper final : public TextShaper {
public:
    explicit DockTipShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> Shape(TextLabel& label, const Text& text, float size) noexcept override {
        TextPersistentView view;
        if (auto got = text.TryGetPersistentForm(view); !got) {
            return got;
        }

        Array<text::TextCluster> clusters(allocator_);
        for (usize i = 0; i < view.source.ByteCount(); ++i) {
            if (auto added = clusters.TryPushBack({.byteEnd = i + 1, .advance = 7}); !added) {
                return added;
            }
        }

        return label.SetShapedText(view.source, clusters.View(), {}, size + 4, false);
    }

private:
    Allocator& allocator_;
};

} // namespace

// 셰이퍼를 준 도킹 영역의 닫기 단추는 툴팁 "Close Tab"을 단다(UE SDockTab 743–757행 — 6.1절).
// 셰이퍼가 없으면 툴팁이 없다.
TEST(ToolElements_DockTabCloseButtonShowsToolTipWithShaper) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<DockTipShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    constexpr bool ShaperCases[] = {false, true};
    for (const bool withShaper : ShaperCases) {
        auto manager = SharedPtr<DockManager>::TryMake(allocator, allocator);
        auto title = SharedPtr<Frame>::TryMake(allocator, allocator);
        auto body = SharedPtr<Frame>::TryMake(allocator, allocator);
        REQUIRE(manager && title && body);
        if (withShaper) {
            manager.Value()->SetTextShaper(shaper.Value());
        }

        REQUIRE(manager.Value()->RegisterTab({"Tab", title.Value(), body.Value()}));
        REQUIRE(manager.Value()->OpenTab("Tab"));
        Element* close = title.Value()->Parent()->Parent()->ChildAt(1);
        REQUIRE(close);
        CHECK(close->HasToolTip() == withShaper);
        if (withShaper) {
            CHECK(close->MakeToolTip());
        }
    }
}

// 탭 이름은 탭이 이름보다 좁을 때만 끝을 줄이고 전체 이름을 툴팁으로 보인다(UE SDockTab
// LabelOverflowPolicy 기본값 Ellipsis).
TEST(ToolElements_DockTabLabelShortensOnlyWhenNarrow) {
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    REQUIRE(bench.shaper);
    auto label = MakeDockTabLabel(bench.allocator, bench.shaper, Invariant("Preview Scene"));
    REQUIRE(label);
    REQUIRE(bench.Make(label.Value()));
    TextLabel& name = *label.Value();
    const Vec2 full = name.GetDesiredSize();
    REQUIRE(full.x > 0);
    REQUIRE(name.ArrangeIfNeeded(Geometry::Root(full, {})));
    CHECK(!name.IsElided());
    REQUIRE(name.ArrangeIfNeeded(Geometry::Root({full.x * 0.5f, full.y}, {})));
    CHECK(name.IsElided() && name.HasToolTip());
    bench.app.SetRoot({});
}

TEST(ToolElements_FixedDockTabsSelectWithoutDraggingOrTransferring) {
    SystemAllocator allocator;
    auto dialog = SharedPtr<DockManager>::TryMake(allocator, allocator, DockTabMode::Fixed);
    REQUIRE(dialog);
    DockManager workspace(allocator);
    auto add = [&](DockManager& area, StringView id) {
        auto header = SharedPtr<Frame>::TryMake(allocator, allocator);
        auto body = SharedPtr<Frame>::TryMake(allocator, allocator);
        if (!header || !body) {
            return false;
        }

        header.Value()->SetDesiredSize({80, 16});
        return area.RegisterTab({id, header.Value(), body.Value()}) && area.OpenTab(id);
    };
    REQUIRE(add(*dialog.Value(), "General"));
    REQUIRE(add(*dialog.Value(), "Input"));
    REQUIRE(add(workspace, "Inspector"));
    REQUIRE(dialog.Value()->ActivateTab("Input"));

    Application app(allocator);
    app.SetRoot(dialog.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({400, 240}, {}), 1));
    const auto& bounds = dialog.Value()->TabHeader("General")->GetGeometry();
    const Vec2 point = bounds.render.Apply(bounds.size * 0.5f);
    REQUIRE(app.RoutePointer({PointerEventType::Down, point}));
    CHECK(dialog.Value()->IsActive("General"));
    CHECK(!app.HasAnyPointerCapture());
    CHECK(dialog.Value()->AcceptDrop(workspace, "Inspector", point).Error() ==
          ErrorCode::Unsupported);
    CHECK(workspace.TransferTabTo("Inspector", *dialog.Value()).Error() == ErrorCode::Unsupported);
    CHECK(dialog.Value()->TransferTabTo("General", workspace).Error() == ErrorCode::Unsupported);
    CHECK(workspace.IsOpen("Inspector"));
    CHECK(dialog.Value()->IsOpen("General"));

    // Fixed에서도 가운데 누름은 닫는다(닫기 유지 — 끌기만 막는다).
    REQUIRE(app.RoutePointer({.type = PointerEventType::Down,
                              .position = point,
                              .source = PointerSource::Mouse,
                              .button = input::MouseButton::Middle}));
    CHECK(!dialog.Value()->IsOpen("General"));
    app.SetRoot({});
}

namespace {

constexpr Vec2 DockInkSize{5, 5};

// 물려받은 전경색으로 작은 상자를 그리는 탭 내용이다.
class DockInkBody final : public Element {
    ROCKS_UI_ELEMENT(DockInkBody, Element)

public:
    explicit DockInkBody(Allocator& allocator) noexcept : Element(allocator) {
    }

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override {
        return list.TryAddBox(
            {GetGeometry().MakeChild(DockInkSize, {}, {}, {}), list.ForegroundColor(), layer});
    }
};

} // namespace

// 창 밖으로 끄는 탭의 그림은 창 안에서 그린 것과 같은 전경색을 쓴다(53.16.2절).
TEST(ToolElements_DockFloatingPreviewKeepsTheWindowForeground) {
    SystemAllocator allocator;
    auto manager = SharedPtr<DockManager>::TryMake(allocator, allocator);
    auto title = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto body = SharedPtr<DockInkBody>::TryMake(allocator, allocator);
    REQUIRE(manager && title && body);
    title.Value()->SetDesiredSize({100, 16});
    REQUIRE(manager.Value()->RegisterTab({"Ink", title.Value(), body.Value()}));
    REQUIRE(manager.Value()->OpenTab("Ink"));

    Application app(allocator);
    REQUIRE(app.SetForegroundColor(ColorRef::FromTheme(ThemeSlot::AccentGreen)));
    app.SetRoot(manager.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({500, 300}, {}), 1));
    PaintList list(allocator);
    app.PreparePaintList(list);
    CHECK(manager.Value()->PaintFloatingPreview(list).Error() == ErrorCode::NotReady);

    const Geometry& header = manager.Value()->TabHeader("Ink")->GetGeometry();
    REQUIRE(app.RoutePointer({PointerEventType::Down, header.render.Apply(header.size * 0.5f)}));
    REQUIRE(app.RoutePointer({PointerEventType::Move, {700, 400}}));
    REQUIRE(manager.Value()->PaintFloatingPreview(list));
    uint32 inks = 0;
    for (const PaintBox& box : list.Boxes()) {
        if (box.geometry.size == DockInkSize) {
            ++inks;
            CHECK(box.color == app.Theme().Get(ThemeSlot::AccentGreen));
        }
    }

    CHECK(inks == 1);
    app.ResetInput();
    app.SetRoot({});
}

// 닫을 수 없는 탭 머리에는 닫기 버튼이 없다(6.1절).
TEST(ToolElements_DockTabWithoutCloseHasNoCloseButton) {
    SystemAllocator allocator;
    auto manager = SharedPtr<DockManager>::TryMake(allocator, allocator);
    auto title = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto body = SharedPtr<Frame>::TryMake(allocator, allocator);
    REQUIRE(manager && title && body);
    title.Value()->SetDesiredSize({100, 16});
    REQUIRE(manager.Value()->RegisterTab(
        {.id = "Pinned", .header = title.Value(), .content = body.Value(), .closable = false}));
    REQUIRE(manager.Value()->OpenTab("Pinned"));
    Application app(allocator);
    app.SetRoot(manager.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({300, 200}, {}), 1));
    Element* header = title.Value()->Parent()->Parent();
    REQUIRE(header);
    CHECK(header->ChildCount() == 1);
    CHECK(manager.Value()->CloseTab("Pinned").Error() == ErrorCode::Unsupported);
    app.SetRoot({});
}

TEST(ToolElements_DockTransferAndRestorePreserveOpenTabs) {
    SystemAllocator allocator;
    DockManager main(allocator);
    DockManager floating(allocator);
    constexpr StringView ids[] = {"Scene", "Inspector", "Assets"};
    for (StringView id : ids) {
        auto header = SharedPtr<Frame>::TryMake(allocator, allocator);
        auto panel = SharedPtr<Frame>::TryMake(allocator, allocator);
        REQUIRE(header && panel);
        REQUIRE(main.RegisterTab({id, header.Value(), panel.Value()}));
    }

    REQUIRE(main.OpenTab("Scene"));
    REQUIRE(main.Dock("Inspector", "Scene", DockSide::Right));
    REQUIRE(main.Dock("Assets", "Scene", DockSide::Center));
    Array<uint8> saved(allocator);
    REQUIRE(main.SaveLayout(1, saved));
    JsonDocument document(allocator);
    REQUIRE(
        document.Parse({reinterpret_cast<const char*>(saved.Data()), saved.Size()}).Succeeded());
    const auto split = document.Root().Find("root");
    REQUIRE(split.Find("type").IsString());
    CHECK(split.Find("type").GetString() == "horizontal");
    CHECK(split.Find("first").Find("activeTab").GetString() == "Assets");
    CHECK(split.Find("second").Find("activeTab").GetString() == "Inspector");
    REQUIRE(main.TransferTabTo("Inspector", floating));
    CHECK(floating.IsActive("Inspector"));
    CHECK(!main.IsOpen("Inspector"));
    REQUIRE(floating.TransferTabTo("Inspector", main, "Assets"));
    CHECK(main.IsActive("Inspector"));

    CHECK(!main.RestoreLayout(2, saved.View()));
    CHECK(main.IsActive("Inspector"));
    REQUIRE(main.RestoreLayout(1, saved.View()));
    CHECK(main.IsActive("Inspector"));
    CHECK(main.IsActive("Assets"));
    CHECK(!main.IsActive("Scene"));
    Array<uint8> restored(allocator);
    REQUIRE(main.SaveLayout(1, restored));
    REQUIRE(restored.Size() == saved.Size());
    for (usize i = 0; i < saved.Size(); ++i) {
        CHECK(saved[i] == restored[i]);
    }
}

// 가장자리 붙이기(Docs/Design/RocksStrata 20.9절): 지금 트리 전체를 감싸 오른쪽 기둥이 된다 —
// 뒤에 가운데 탭 아래에 붙인 묶음은 기둥 높이를 나누지 않는다. 빈 영역이면 루트가 되고, Center·
// 모르는 id는 거부한다.
TEST(ToolElements_DockAtEdgeWrapsTheWholeTree) {
    SystemAllocator allocator;
    DockManager main(allocator);
    constexpr StringView ids[] = {"Viewport", "Outliner", "Details", "Log"};
    for (StringView id : ids) {
        auto header = SharedPtr<Frame>::TryMake(allocator, allocator);
        auto panel = SharedPtr<Frame>::TryMake(allocator, allocator);
        REQUIRE(header && panel);
        REQUIRE(main.RegisterTab({id, header.Value(), panel.Value()}));
    }

    CHECK(main.DockAtEdge("Viewport", DockSide::Center).Error() == ErrorCode::InvalidArgument);
    CHECK(main.DockAtEdge("Missing", DockSide::Right).Error() == ErrorCode::NotFound);
    // 빈 영역에서는 그 탭이 루트다.
    REQUIRE(main.DockAtEdge("Viewport", DockSide::Left));
    CHECK(main.IsActive("Viewport"));
    REQUIRE(main.Dock("Log", "Viewport", DockSide::Bottom, 0.3f));
    REQUIRE(main.DockAtEdge("Outliner", DockSide::Right, 0.2f));
    REQUIRE(main.Dock("Details", "Outliner", DockSide::Bottom, 0.6f));

    Array<uint8> saved(allocator);
    REQUIRE(main.SaveLayout(1, saved));
    JsonDocument document(allocator);
    REQUIRE(
        document.Parse({reinterpret_cast<const char*>(saved.Data()), saved.Size()}).Succeeded());
    // 맨 위는 가로 분할: 왼쪽 = 세로(Viewport | Log), 오른쪽 = 세로(Outliner | Details).
    const auto root = document.Root().Find("root");
    REQUIRE(root.Find("type").IsString());
    CHECK(root.Find("type").GetString() == "horizontal");
    const auto left = root.Find("first");
    const auto right = root.Find("second");
    CHECK(left.Find("type").GetString() == "vertical");
    CHECK(left.Find("first").Find("activeTab").GetString() == "Viewport");
    CHECK(left.Find("second").Find("activeTab").GetString() == "Log");
    CHECK(right.Find("type").GetString() == "vertical");
    CHECK(right.Find("first").Find("activeTab").GetString() == "Outliner");
    CHECK(right.Find("second").Find("activeTab").GetString() == "Details");
}

TEST(ToolElements_DockJsonValidatesBeforeReplacingAndImportsLegacy) {
    SystemAllocator allocator;
    DockManager manager(allocator);
    auto header = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto panel = SharedPtr<Frame>::TryMake(allocator, allocator);
    REQUIRE(header && panel);
    REQUIRE(manager.RegisterTab({"A", header.Value(), panel.Value()}));
    constexpr uint8 legacy[] = {'D', 'O', 'C', 'K', 1, 0, 0, 0, 3, 0, 0, 0, 1,  0,
                                1,   0,   0,   0,   0, 0, 0, 0, 1, 0, 0, 0, 'A'};
    REQUIRE(manager.RestoreLegacyLayout(3, legacy));
    CHECK(manager.IsOpen("A"));

    const StringView invalid[] = {
        R"({"formatVersion":1,"layoutVersion":3})",
        R"({"formatVersion":1,"layoutVersion":3,"root":{"type":"horizontal","fraction":1}})",
        R"({"formatVersion":1,"layoutVersion":3,"root":{"type":"stack","tabs":["A","A"],"activeTab":"A"}})",
        R"({"formatVersion":1,"layoutVersion":3,"root":{"type":"stack","tabs":["A"],"activeTab":"B"}})",
        // 모르는 탭이어도 같은 ID가 두 번 나오면 손상이다(6.2절).
        R"({"formatVersion":1,"layoutVersion":3,"root":{"type":"stack","tabs":["X","A","X"],"activeTab":"A"}})",
    };
    for (const auto input : invalid) {
        CHECK(
            manager
                .RestoreLayout(3, {reinterpret_cast<const uint8*>(input.Data()), input.ByteCount()})
                .Error() == ErrorCode::CorruptData);
        CHECK(manager.IsActive("A"));
    }

    constexpr StringView empty = R"({"formatVersion":1,"layoutVersion":3,"root":null})";
    REQUIRE(manager.RestoreLayout(
        3, {reinterpret_cast<const uint8*>(empty.Data()), empty.ByteCount()}));
    CHECK(!manager.IsOpen("A"));
}

namespace {

// 도킹 Warning을 세고 마지막 메시지를 남긴다(6.2절 모르는 탭 알림).
class DockWarningSink final : public RuntimeLogSink {
public:
    explicit DockWarningSink(Allocator& allocator) noexcept : last(allocator) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning && event.category == "ToolElements.DockManager") {
            ++warnings;
            last.Clear();
            return last.TryAppend(event.message);
        }

        return Result<void>::Success();
    }

    uint32 warnings = 0;
    String last;
};

} // namespace

// 등록하지 않은 탭은 빼고 나머지 배치를 복원한다: 빈 묶음·분할 정리, 빠진 활성 탭은 마지막 남은
// 탭, Warning 하나(6.2절 — UE FTabManager가 생성기 없는 탭을 넘기는 것과 같다).
TEST(ToolElements_DockRestoreSkipsUnknownTabs) {
    SystemAllocator allocator;
    DockWarningSink sink(allocator);
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    config.globalMinimum = LogLevel::Trace;
    LogSystem logs(allocator, config);
    REQUIRE(logs.AddSink(sink));
    REQUIRE(logs.Start());
    {
        LogInstallScope installed(logs);
        DockManager manager(allocator);
        constexpr StringView ids[] = {"A", "B", "C"};
        for (StringView id : ids) {
            auto header = SharedPtr<Frame>::TryMake(allocator, allocator);
            auto panel = SharedPtr<Frame>::TryMake(allocator, allocator);
            REQUIRE(header && panel);
            REQUIRE(manager.RegisterTab({id, header.Value(), panel.Value()}));
        }

        // 왼쪽 묶음은 활성 탭 X가 빠져 A가 활성, 오른쪽 세로 분할은 Y 묶음이 없어져 B·C 묶음이
        // 분할 자리를 차지한다.
        constexpr StringView mixed = R"({"formatVersion":1,"layoutVersion":1,"root":{
            "type":"horizontal","fraction":0.25,
            "first":{"type":"stack","tabs":["X","A"],"activeTab":"X"},
            "second":{"type":"vertical","fraction":0.5,
                "first":{"type":"stack","tabs":["Y"],"activeTab":"Y"},
                "second":{"type":"stack","tabs":["B","C"],"activeTab":"C"}}}})";
        REQUIRE(manager.RestoreLayout(
            1, {reinterpret_cast<const uint8*>(mixed.Data()), mixed.ByteCount()}));
        (void)logs.Pump();
        CHECK(sink.warnings == 1);
        CHECK(sink.last.View().Contains("2 unregistered"));
        CHECK(sink.last.View().Contains("X, Y"));
        CHECK(manager.IsActive("A"));
        CHECK(manager.IsActive("C"));
        CHECK(manager.IsOpen("B"));
        CHECK(!manager.IsActive("B"));

        Array<uint8> saved(allocator);
        REQUIRE(manager.SaveLayout(1, saved));
        JsonDocument document(allocator);
        REQUIRE(document.Parse({reinterpret_cast<const char*>(saved.Data()), saved.Size()})
                    .Succeeded());
        const auto root = document.Root().Find("root");
        CHECK(root.Find("type").GetString() == "horizontal");
        CHECK(root.Find("first").Find("tabs").Size() == 1);
        CHECK(root.Find("second").Find("type").GetString() == "stack");
        CHECK(root.Find("second").Find("tabs").Size() == 2);
        CHECK(root.Find("second").Find("activeTab").GetString() == "C");

        // 올라간 B·C 묶음의 parent는 가로 분할이다: 둘을 닫으면 A 묶음만 보이고, 닫은 탭의 자리는
        // 문서에 남는다(UiToolkit 33.19절 1).
        REQUIRE(manager.CloseTab("B"));
        REQUIRE(manager.CloseTab("C"));
        CHECK(manager.IsActive("A"));
        {
            Array<uint8> collapsed(allocator);
            REQUIRE(manager.SaveLayout(1, collapsed));
            JsonDocument folded(allocator);
            REQUIRE(
                folded.Parse({reinterpret_cast<const char*>(collapsed.Data()), collapsed.Size()})
                    .Succeeded());
            const auto kept = folded.Root().Find("root");
            REQUIRE(kept.Find("type").GetString() == "horizontal");
            CHECK(kept.Find("first").Find("activeTab").GetString() == "A");
            CHECK(kept.Find("second").Find("tabs").Size() == 0u &&
                  kept.Find("second").Find("closed").Size() == 2u);
        }

        // 세로 분할의 양쪽이 다 비면 분할도 없어지고, 가로 분할의 남은 묶음이 root로 올라간다
        // (parent 없음 — 그 뒤 분할 도킹·닫기가 root에서 이어진다).
        constexpr StringView promoted = R"({"formatVersion":1,"layoutVersion":1,"root":{
            "type":"horizontal","fraction":0.4,
            "first":{"type":"vertical","fraction":0.5,
                "first":{"type":"stack","tabs":["P"],"activeTab":"P"},
                "second":{"type":"stack","tabs":["Q"],"activeTab":"Q"}},
            "second":{"type":"stack","tabs":["A","B"],"activeTab":"B"}}})";
        REQUIRE(manager.RestoreLayout(
            1, {reinterpret_cast<const uint8*>(promoted.Data()), promoted.ByteCount()}));
        CHECK(manager.IsActive("B"));
        REQUIRE(manager.Dock("C", "A", DockSide::Right));
        REQUIRE(manager.CloseTab("A"));
        REQUIRE(manager.CloseTab("B"));
        CHECK(manager.IsActive("C"));
        {
            Array<uint8> single(allocator);
            REQUIRE(manager.SaveLayout(1, single));
            JsonDocument folded(allocator);
            REQUIRE(folded.Parse({reinterpret_cast<const char*>(single.Data()), single.Size()})
                        .Succeeded());
            const auto kept = folded.Root().Find("root");
            REQUIRE(kept.Find("type").GetString() == "horizontal");
            CHECK(kept.Find("first").Find("tabs").Size() == 0u &&
                  kept.Find("first").Find("closed").Size() == 2u);
            CHECK(kept.Find("second").Find("activeTab").GetString() == "C");
        }

        // 손상된 ID가 로그 줄을 망치지 않는다: 64 byte에서 자르고 제어 문자는 '?'다.
        constexpr StringView odd = R"({"formatVersion":1,"layoutVersion":1,"root":{
            "type":"stack","activeTab":"A","tabs":[
            "LLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLL",
            "Q\u0001R","A"]}})";
        REQUIRE(manager.RestoreLayout(
            1, {reinterpret_cast<const uint8*>(odd.Data()), odd.ByteCount()}));
        (void)logs.Pump();
        CHECK(sink.last.View().Contains(
            "LLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLL..., Q?R"));
        const uint32 afterOdd = sink.warnings;

        // 모르는 탭이 많으면 앞의 8개만 이름으로 적는다.
        constexpr StringView many = R"({"formatVersion":1,"layoutVersion":1,"root":{
            "type":"stack","activeTab":"B",
            "tabs":["U1","U2","U3","U4","U5","U6","U7","U8","U9","U10","B"]}})";
        REQUIRE(manager.RestoreLayout(
            1, {reinterpret_cast<const uint8*>(many.Data()), many.ByteCount()}));
        (void)logs.Pump();
        CHECK(sink.warnings == afterOdd + 1);
        CHECK(sink.last.View().Contains("10 unregistered"));
        CHECK(sink.last.View().Contains("U8 and 2 more"));
        CHECK(!sink.last.View().Contains("U9"));
        CHECK(manager.IsActive("B"));
        CHECK(!manager.IsOpen("A"));

        // 바이너리 형식도 같다: 선택된 Z가 빠져 A가 활성이다.
        constexpr uint8 legacy[] = {'D', 'O', 'C', 'K', 1, 0, 0, 0, 1, 0, 0,   0, 1, 0, 2, 0,
                                    0,   0,   0,   0,   0, 0, 1, 0, 0, 0, 'Z', 1, 0, 0, 0, 'A'};
        REQUIRE(manager.RestoreLegacyLayout(1, legacy));
        (void)logs.Pump();
        CHECK(sink.warnings == afterOdd + 2);
        CHECK(sink.last.View().Contains("1 unregistered"));
        CHECK(manager.IsActive("A"));
        CHECK(!manager.IsOpen("B"));

        // 모두 아는 탭이면 Warning이 없다.
        REQUIRE(manager.RestoreLayout(1, saved.View()));
        (void)logs.Pump();
        CHECK(sink.warnings == afterOdd + 2);
    }

    logs.Stop();
}

// 문서에 탭이 있는데 등록한 탭이 하나도 남지 않으면 빈 창으로 바꾸지 않고 NotFound로 기존 배치를
// 둔다(6.2절). 모르는 ID 중복은 묶음 사이·바이너리에서도 CorruptData다.
TEST(ToolElements_DockRestoreKeepsLayoutWhenNoTabRemains) {
    SystemAllocator allocator;
    DockWarningSink sink(allocator);
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    config.globalMinimum = LogLevel::Trace;
    LogSystem logs(allocator, config);
    REQUIRE(logs.AddSink(sink));
    REQUIRE(logs.Start());
    {
        LogInstallScope installed(logs);
        DockManager manager(allocator);
        auto header = SharedPtr<Frame>::TryMake(allocator, allocator);
        auto panel = SharedPtr<Frame>::TryMake(allocator, allocator);
        REQUIRE(header && panel);
        REQUIRE(manager.RegisterTab({"A", header.Value(), panel.Value()}));
        REQUIRE(manager.OpenTab("A"));

        constexpr StringView unknownOnly = R"({"formatVersion":1,"layoutVersion":1,"root":{
            "type":"horizontal","fraction":0.5,
            "first":{"type":"stack","tabs":["X"],"activeTab":"X"},
            "second":{"type":"stack","tabs":["Y"],"activeTab":"Y"}}})";
        CHECK(manager
                  .RestoreLayout(1, {reinterpret_cast<const uint8*>(unknownOnly.Data()),
                                     unknownOnly.ByteCount()})
                  .Error() == ErrorCode::NotFound);
        (void)logs.Pump();
        CHECK(sink.warnings == 1);
        CHECK(sink.last.View().Contains("kept the current layout"));
        CHECK(sink.last.View().Contains("X, Y"));
        CHECK(manager.IsActive("A"));

        constexpr uint8 legacyUnknown[] = {'D', 'O', 'C', 'K', 1, 0, 0, 0, 1, 0, 0, 0, 1,  0,
                                           1,   0,   0,   0,   0, 0, 0, 0, 1, 0, 0, 0, 'Z'};
        CHECK(manager.RestoreLegacyLayout(1, legacyUnknown).Error() == ErrorCode::NotFound);
        CHECK(manager.IsActive("A"));

        constexpr StringView crossDuplicate = R"({"formatVersion":1,"layoutVersion":1,"root":{
            "type":"horizontal","fraction":0.5,
            "first":{"type":"stack","tabs":["X","A"],"activeTab":"A"},
            "second":{"type":"stack","tabs":["X"],"activeTab":"X"}}})";
        CHECK(manager
                  .RestoreLayout(1, {reinterpret_cast<const uint8*>(crossDuplicate.Data()),
                                     crossDuplicate.ByteCount()})
                  .Error() == ErrorCode::CorruptData);
        CHECK(manager.IsActive("A"));

        constexpr uint8 legacyDuplicate[] = {'D', 'O', 'C', 'K', 1,   0, 0, 0, 1, 0,  0,
                                             0,   1,   0,   2,   0,   0, 0, 0, 0, 0,  0,
                                             1,   0,   0,   0,   'Z', 1, 0, 0, 0, 'Z'};
        CHECK(manager.RestoreLegacyLayout(1, legacyDuplicate).Error() == ErrorCode::CorruptData);
        CHECK(manager.IsActive("A"));
        (void)logs.Pump();
        CHECK(sink.warnings == 2);
    }

    logs.Stop();
}

// 탭 머리는 활성 "Docking.Tab"을 따르고, 만든 관리자가 없어져도 옮겨 간 관리자에서 그대로
// 그린다(Docs/Design/UiToolkit 42.7절 UWS3c2 — 머리는 관리자를 가리키지 않는다).
TEST(ToolElements_DockTabHeaderFollowsThemeAfterTransfer) {
    SystemAllocator allocator;
    auto registry = CreateStandardStyleRegistry(allocator);
    auto main = SharedPtr<DockManager>::TryMake(allocator, allocator);
    auto floating = SharedPtr<DockManager>::TryMake(allocator, allocator);
    auto title = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto panel = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto other = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto otherPanel = SharedPtr<Frame>::TryMake(allocator, allocator);
    REQUIRE(registry && main && floating && title && panel && other && otherPanel);
    StyleSet* core = registry.Value()->FindSet(CoreStyleName).Get();
    REQUIRE(core && core->Find<DockTabStyle>(DockTabStyleName));
    title.Value()->SetDesiredSize({40, 10});
    // 머리는 떠 있는 관리자가 만든다.
    REQUIRE(main.Value()->RegisterTab({"Scene", other.Value(), otherPanel.Value()}));
    REQUIRE(main.Value()->OpenTab("Scene"));
    REQUIRE(floating.Value()->RegisterTab({"Inspector", title.Value(), panel.Value()}));
    REQUIRE(floating.Value()->OpenTab("Inspector"));
    REQUIRE(floating.Value()->TransferTabTo("Inspector", *main.Value(), "Scene"));
    // 머리를 만든 관리자를 놓는다(머리가 그 값을 가리켰다면 해제된 값을 읽는다).
    floating.Value() = SharedPtr<DockManager>{};

    Application app(allocator);
    app.SetStyleRegistry(registry.Value());
    REQUIRE(app.SetAppStyle(CoreStyleName));
    app.SetRoot(main.Value());
    const Geometry viewport = Geometry::Root({300, 200}, {});
    app.BeginFrame();
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    Element* header = title.Value()->Parent()->Parent();
    REQUIRE(header);
    const float before = header->GetDesiredSize().y;

    DockTabStyle taller = *core->Find<DockTabStyle>(DockTabStyleName);
    taller.tabPadding.y += 5;
    taller.tabPadding.w += 5;
    REQUIRE(core->Set<DockTabStyle>(DockTabStyleName, taller));
    app.BeginFrame();
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    // 위·아래 +5에 세로 배율을 곱한 만큼 커진다(float 곱이라 근사 비교).
    CHECK(math::IsNearlyEqual(header->GetDesiredSize().y, before + 10 * taller.verticalPaddingScale,
                              math::KindaSmallNumber<float>));
    app.SetRoot({});
}

// 탭 모양은 탭 머리를 꽉 채우고 머리는 영역의 맨 위에서 시작한다(UE — 탭 위 여백은 탭 밖 배치의
// 몫이다). 탭 높이는 최대 높이를 넘지 않는다.
TEST(ToolElements_DockTabShapeFillsItsHeader) {
    BasicsBench bench;
    auto area = SharedPtr<DockManager>::TryMake(bench.allocator, bench.allocator);
    auto title = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    auto panel = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(area && title && panel);
    title.Value()->SetDesiredSize({40, 16});
    REQUIRE(area.Value()->RegisterTab({"Log", title.Value(), panel.Value()}));
    REQUIRE(area.Value()->OpenTab("Log"));
    REQUIRE(bench.Make(area.Value()));
    const Element* header = area.Value()->TabHeader("Log");
    REQUIRE(header);
    PaintList list(bench.allocator);
    REQUIRE(header->OnPaint(list, 0) && !list.Boxes().IsEmpty());
    const auto whole = header->GetGeometry().WindowBounds();
    const auto shape = list.Boxes()[0].geometry.WindowBounds();
    REQUIRE(whole && shape);
    CHECK(whole.Value().min.y == 0.0f);
    CHECK(shape.Value().min.y == whole.Value().min.y && shape.Value().max.y == whole.Value().max.y);
    CHECK(header->GetGeometry().size.y == PanelTabMaxSize.y);
}

// 한 줄의 탭은 이름 길이와 관계없이 같은 너비다(UE SDockingTabWell::ComputeChildSize). 자리가
// 남으면 최대 너비이고, 모자라면 함께 줄어든다.
TEST(ToolElements_DockTabsShareOneWidth) {
    constexpr float Standard = PanelTabMaxSize.x;
    BasicsBench bench;
    auto area = SharedPtr<DockManager>::TryMake(bench.allocator, bench.allocator);
    auto longTitle = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    auto shortTitle = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    auto first = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    auto second = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(area && longTitle && shortTitle && first && second);
    longTitle.Value()->SetDesiredSize({Standard * 2, 16});
    shortTitle.Value()->SetDesiredSize({40, 16});
    REQUIRE(area.Value()->RegisterTab({"Long", longTitle.Value(), first.Value()}));
    REQUIRE(area.Value()->RegisterTab({"Short", shortTitle.Value(), second.Value()}));
    REQUIRE(area.Value()->OpenTab("Long") && area.Value()->OpenTab("Short"));
    REQUIRE(bench.Make(area.Value()));
    const Element* wide = area.Value()->TabHeader("Long");
    const Element* narrow = area.Value()->TabHeader("Short");
    REQUIRE(wide && narrow);
    const float gap = DefaultDockTabStyle().tabGap;
    const auto arrange = [&area](float width) noexcept {
        return static_cast<bool>(area.Value()->ArrangeIfNeeded(Geometry::Root({width, 200}, {})));
    };

    REQUIRE(arrange(Standard * 4));
    CHECK(wide->GetGeometry().size.x == Standard);
    CHECK(narrow->GetGeometry().size.x == Standard);

    REQUIRE(arrange(Standard + gap));
    CHECK(math::IsNearlyEqual(wide->GetGeometry().size.x, Standard * 0.5f,
                              math::KindaSmallNumber<float>));
    CHECK(wide->GetGeometry().size.x == narrow->GetGeometry().size.x);

    // 창의 앱 아이콘 몫을 비우면 첫 탭이 그만큼 뒤에서 시작하고, 모자란 줄은 남은 폭을 나눈다.
    constexpr float Inset = 57;
    area.Value()->SetTabWellInset(Inset);
    REQUIRE(arrange(Standard * 4));
    CHECK(wide->GetGeometry().size.x == Standard);
    const auto moved = wide->GetGeometry().WindowBounds();
    REQUIRE(moved);
    CHECK(moved.Value().min.x == Inset);
    REQUIRE(arrange(Inset + Standard + gap));
    CHECK(math::IsNearlyEqual(wide->GetGeometry().size.x, Standard * 0.5f,
                              math::KindaSmallNumber<float>));
    area.Value()->SetTabWellInset(-1);
    CHECK(area.Value()->TabWellInset() == 0);
}

// 지금 쓰는 탭은 모든 영역을 통틀어 하나다. 앞으로 가져오거나 묶음 안을 누르면 바뀌고, 메이저
// 탭은 되지 않으며, 탭이 사라지면 비운다(UE FGlobalTabmanager::SetActiveTab).
TEST(ToolElements_DockOneTabIsCurrentAcrossAreas) {
    BasicsBench bench;
    const auto makeArea = [&bench](DockTabLook look, SharedPtr<DockManager>& area) noexcept {
        auto made = SharedPtr<DockManager>::TryMake(bench.allocator, bench.allocator,
                                                    DockTabMode::Dockable, look);
        REQUIRE(made);
        constexpr StringView Ids[] = {"A", "B"};
        for (const StringView id : Ids) {
            auto title = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
            auto body = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
            REQUIRE(title && body);
            title.Value()->SetDesiredSize({40, 16});
            REQUIRE(made.Value()->RegisterTab({id, title.Value(), body.Value()}));
        }

        area = made.Value();
    };
    SharedPtr<DockManager> one;
    SharedPtr<DockManager> two;
    SharedPtr<DockManager> major;
    makeArea(DockTabLook::Panel, one);
    makeArea(DockTabLook::Panel, two);
    makeArea(DockTabLook::Major, major);
    REQUIRE(one && two && major);
    REQUIRE(one->OpenTab("A") && one->Dock("B", "A", DockSide::Right));
    CHECK(one->IsCurrentTab("B") && !one->IsCurrentTab("A"));
    REQUIRE(two->OpenTab("A"));
    CHECK(two->IsCurrentTab("A") && !one->IsCurrentTab("B"));
    REQUIRE(major->OpenTab("A"));
    CHECK(two->IsCurrentTab("A") && !major->IsCurrentTab("A"));

    // 왼쪽 묶음의 내용을 누르면 그 앞 탭이다. 표시 줄이 바탕 위에 더 그려진다.
    REQUIRE(bench.Make(one));
    const auto boxes = [&bench, &one](StringView id) noexcept {
        PaintList list(bench.allocator);
        const Element* header = one->TabHeader(id);
        return header != nullptr && header->OnPaint(list, 0) ? list.Boxes().Size() : usize{0};
    };
    CHECK(boxes("A") == 1);
    const Vec2 inside{8.0f, one->GetGeometry().size.y * 0.5f};
    (void)bench.app.RoutePointer({.type = PointerEventType::Down, .position = inside});
    (void)bench.app.RoutePointer({.type = PointerEventType::Up, .position = inside});
    CHECK(one->IsCurrentTab("A") && !two->IsCurrentTab("A"));
    CHECK(boxes("A") > 1 && boxes("B") == 1);

    bench.app.SetRoot({});
    one = {};
    CHECK(!two->IsCurrentTab("A"));
    REQUIRE(two->OpenTab("B"));
    CHECK(two->IsCurrentTab("B"));
    // 닫으면 남은 앞 탭이 이어받는다.
    REQUIRE(two->CloseTab("B"));
    CHECK(two->IsCurrentTab("A"));
}

// FlashTab은 열린 탭 머리에 1초 동안 겹치는 brush 하나를 더 그리고, 끝나면 그치며, 다시 부르면
// 처음부터다. 닫힌 탭과 모르는 id는 거짓이다(UE SDockTab::FlashTab).
TEST(ToolElements_DockFlashTabFadesAfterASecond) {
    BasicsBench bench;
    auto area = SharedPtr<DockManager>::TryMake(bench.allocator, bench.allocator);
    auto title = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    auto panel = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(area && title && panel);
    title.Value()->SetDesiredSize({40, 10});
    REQUIRE(area.Value()->RegisterTab({"Log", title.Value(), panel.Value()}));
    CHECK(!area.Value()->FlashTab("Log") && !area.Value()->FlashTab("Missing"));
    REQUIRE(area.Value()->OpenTab("Log"));
    REQUIRE(bench.Make(area.Value()));
    const auto boxes = [&bench, &area]() noexcept {
        PaintList list(bench.allocator);
        const Element* header = area.Value()->TabHeader("Log");
        return header != nullptr && header->OnPaint(list, 0) ? list.Boxes().Size() : usize{0};
    };
    // 프레임 하나는 최대 1/8초만 나아간다 — 작은 걸음을 거듭한다.
    const auto advance = [&bench](uint32 steps) noexcept {
        constexpr double Step = 0.1;
        for (uint32 i = 0; i < steps; ++i) {
            if (!bench.Frame(Step)) {
                return false;
            }
        }

        return true;
    };
    // 연 탭은 지금 쓰는 탭이라 표시 줄도 그린다.
    const usize still = boxes();
    REQUIRE(still > 1);
    CHECK(area.Value()->FlashTab("Log"));
    CHECK(boxes() == still + 1);
    REQUIRE(advance(6));
    CHECK(boxes() == still + 1);
    // 다시 부르면 처음부터다(0.6 + 0.6초 뒤에도 깜빡인다).
    CHECK(area.Value()->FlashTab("Log"));
    REQUIRE(advance(6));
    CHECK(boxes() == still + 1);
    REQUIRE(advance(5));
    CHECK(boxes() == still);
    bench.app.SetRoot({});
}

// 생성기 탭의 표시 이름(Docs/Design/Localization 9.2d절 LZ2d3): 등록한 Text를 복제해 쥐고(목록
// 정보와 같은 주소) 다른 영역으로 옮겨도 같은 문구다. 이름 없이 등록한 탭과 모르는 id는 null이다.
TEST(ToolElements_DockSpawnerKeepsTheDisplayNameText) {
    SystemAllocator allocator;
    auto source = SharedPtr<DockManager>::TryMake(allocator, allocator);
    auto destination = SharedPtr<DockManager>::TryMake(allocator, allocator);
    REQUIRE(source && destination);
    const auto spawner = []() noexcept {
        return DockTabSpawner::CreateLambda([](Allocator&) noexcept -> Result<DockTabViews> {
            return Result<DockTabViews>::Failure(ErrorCode::NotReady);
        });
    };
    constexpr TextLiteral name = Loc("Test.Dock.OutputLog", "Output Log");
    REQUIRE(
        source.Value()->RegisterSpawner("Log", name, {}, DockRole::Panel, true, true, spawner()));
    REQUIRE(source.Value()->RegisterSpawner("Plain", Text(), {}, DockRole::Panel, true, true,
                                            spawner()));
    const Text* held = source.Value()->DisplayName("Log");
    REQUIRE(held != nullptr);
    CHECK(held->IsIdentical(name));
    auto info = source.Value()->TabInfo(0);
    REQUIRE(info);
    CHECK(info.Value().displayName == held);
    CHECK(source.Value()->DisplayName("Plain") == nullptr);
    CHECK(source.Value()->DisplayName("Missing") == nullptr);

    REQUIRE(source.Value()->TransferTabTo("Log", *destination.Value()));
    CHECK(source.Value()->DisplayName("Log") == nullptr);
    const Text* moved = destination.Value()->DisplayName("Log");
    REQUIRE(moved != nullptr);
    CHECK(moved->IsIdentical(name));
}

// 메이저 모양의 영역(Docs/Design/RocksStrata 43.4.4절)은 "Docking.MajorTab"을 따른다. 이름을 숨긴
// 탭은 아이콘 폭이고, 이름은 접근 이름과 툴팁으로 남는다. 다시 보이면 이름 폭으로 돌아온다.
TEST(ToolElements_MajorDockTabsHideANameBehindItsIcon) {
    constexpr float NamelessWidth = 32.0f;
    constexpr float NamelessClosableWidth = 53.0f;
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    auto area = SharedPtr<DockManager>::TryMake(bench.allocator, bench.allocator,
                                                DockTabMode::Fixed, DockTabLook::Major);
    REQUIRE(bench.shaper && area);
    DockManager& docks = *area.Value();
    CHECK(docks.GetTabLook() == DockTabLook::Major);
    docks.SetTextShaper(bench.shaper);
    const auto spawner = []() noexcept {
        return DockTabSpawner::CreateLambda(
            [](Allocator& allocator) noexcept -> Result<DockTabViews> {
                auto header = SharedPtr<Frame>::TryMake(allocator, allocator);
                auto body = SharedPtr<Frame>::TryMake(allocator, allocator);
                if (!header || !body) {
                    return Result<DockTabViews>::Failure(ErrorCode::OutOfMemory);
                }

                header.Value()->SetDesiredSize({60, 16});
                return Result<DockTabViews>::Success({header.Value(), body.Value()});
            });
    };
    REQUIRE(docks.RegisterSpawner("Home", Loc("Test.Dock.Home", "Home"), {}, DockRole::Major, true,
                                  false, spawner()));
    REQUIRE(docks.RegisterSpawner("Level", Loc("Test.Dock.Level", "Level"), {}, DockRole::Major,
                                  true, true, spawner()));
    REQUIRE(docks.RegisterSpawner("Plain", Text(), {}, DockRole::Major, true, true, spawner()));
    CHECK(docks.SetTabNameHidden("Missing", true).Error() == ErrorCode::NotFound);
    CHECK(docks.SetTabNameHidden("Plain", true).Error() == ErrorCode::InvalidArgument);
    CHECK(docks.SetTabNameHidden("Plain", false));
    // 열기 전에 정한 숨김은 머리를 만들 때 입힌다.
    REQUIRE(docks.SetTabNameHidden("Home", true));
    REQUIRE(docks.OpenTab("Home") && docks.OpenTab("Level"));
    REQUIRE(bench.Make(area.Value()));
    const Element* home = docks.TabHeader("Home");
    const Element* level = docks.TabHeader("Level");
    REQUIRE(home && level);
    const auto arrange = [&area]() noexcept {
        return static_cast<bool>(
            area.Value()->ArrangeIfNeeded(Geometry::Root({MajorTabMaxSize.x * 3, 200}, {})));
    };
    REQUIRE(arrange());
    CHECK(home->GetGeometry().size.x == NamelessWidth);
    CHECK(level->GetGeometry().size.x == MajorTabMaxSize.x);
    // 툴팁은 이름을 숨겼는지와 관계없이 탭 이름이다(UE SDockTab ToolTipText = GetTabLabel).
    CHECK(home->HasToolTip() && level->HasToolTip());
    String name(bench.allocator);
    REQUIRE(home->GetAccessibleText(name));
    CHECK(name.View() == "Home");

    // 앞 탭의 이름을 숨기면 닫기 단추 자리까지 센 폭이다.
    REQUIRE(docks.SetTabNameHidden("Level", true));
    REQUIRE(bench.Frame());
    REQUIRE(arrange());
    CHECK(level->GetGeometry().size.x == NamelessClosableWidth);
    REQUIRE(docks.SetTabNameHidden("Level", false));
    REQUIRE(docks.SetTabNameHidden("Home", false));
    REQUIRE(bench.Frame());
    REQUIRE(arrange());
    CHECK(level->GetGeometry().size.x == MajorTabMaxSize.x);
    CHECK(home->GetGeometry().size.x == MajorTabMaxSize.x);
    CHECK(home->HasToolTip() && level->HasToolTip());
    bench.app.SetRoot({});
}

// 무언가를 끌면서 뒤에 있는 탭 위에 0.75초 머물면 그 탭이 앞으로 온다(UE SDockTab::OnDragEnter).
// 그 전에 떠나면 그대로다.
TEST(ToolElements_DockTabComesForwardUnderAHeldDrag) {
    SystemAllocator allocator;
    ManualClock clock(10.0);
    auto manager = SharedPtr<DockManager>::TryMake(allocator, allocator);
    REQUIRE(manager);
    constexpr StringView Ids[] = {"First", "Second"};
    for (const StringView id : Ids) {
        auto title = SharedPtr<Frame>::TryMake(allocator, allocator);
        auto body = SharedPtr<Frame>::TryMake(allocator, allocator);
        REQUIRE(title && body);
        title.Value()->SetDesiredSize({100, 16});
        REQUIRE(manager.Value()->RegisterTab({id, title.Value(), body.Value()}));
        REQUIRE(manager.Value()->OpenTab(id));
    }

    Application app(allocator);
    app.SetClock(clock.Function());
    app.SetRoot(manager.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({500, 300}, {}), 1));
    REQUIRE(manager.Value()->IsActive("Second"));
    const Geometry& first = manager.Value()->TabHeader("First")->GetGeometry();
    const Vec2 over = first.render.Apply(first.size * 0.5f);
    auto files = SharedPtr<OsFileDragOperation>::TryMake(allocator, allocator);
    REQUIRE(files);
    REQUIRE(app.BeginExternalDrag(files.Value(), over));
    clock.Advance(0.5);
    app.BeginFrame();
    CHECK(manager.Value()->IsActive("Second"));
    (void)app.UpdateExternalDrag({250, 200});
    clock.Advance(0.5);
    app.BeginFrame();
    CHECK(manager.Value()->IsActive("Second"));
    (void)app.UpdateExternalDrag(over);
    clock.Advance(0.8);
    app.BeginFrame();
    CHECK(manager.Value()->IsActive("First"));
    app.LeaveExternalDrag();
    app.SetRoot({});
}

// 옮긴 탭의 머리는 받은 영역의 모양을 따른다.
TEST(ToolElements_DockTabTakesTheLookOfItsNewArea) {
    BasicsBench bench;
    auto major = SharedPtr<DockManager>::TryMake(bench.allocator, bench.allocator,
                                                 DockTabMode::Dockable, DockTabLook::Major);
    auto panels = SharedPtr<DockManager>::TryMake(bench.allocator, bench.allocator);
    auto title = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    auto body = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(major && panels && title && body);
    CHECK(panels.Value()->GetTabLook() == DockTabLook::Panel);
    title.Value()->SetDesiredSize({40, 16});
    REQUIRE(major.Value()->RegisterTab({"Log", title.Value(), body.Value()}));
    REQUIRE(major.Value()->OpenTab("Log"));
    REQUIRE(bench.Make(major.Value()));
    const Element* header = major.Value()->TabHeader("Log");
    REQUIRE(header);
    const DockTabStyle& tall = DefaultMajorDockTabStyle();
    const DockTabStyle& low = DefaultDockTabStyle();
    const float before = header->GetDesiredSize().y;
    REQUIRE(major.Value()->TransferTabTo("Log", *panels.Value()));
    bench.app.SetRoot({});
    REQUIRE(bench.Make(panels.Value()));
    CHECK(panels.Value()->TabHeader("Log") == header);
    const float change = (low.tabPadding.y - tall.tabPadding.y) * low.verticalPaddingScale;
    CHECK(math::IsNearlyEqual(header->GetDesiredSize().y, before + change,
                              math::KindaSmallNumber<float>));
    bench.app.SetRoot({});
}
