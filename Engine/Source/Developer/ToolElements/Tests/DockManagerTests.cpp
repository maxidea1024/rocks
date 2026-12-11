#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Json.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/StyleSet.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>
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
        R"({"formatVersion":1,"layoutVersion":3,"root":{"type":"stack","tabs":["X"],"activeTab":"X"}})",
    };
    for (const auto input : invalid) {
        CHECK(!manager.RestoreLayout(
            3, {reinterpret_cast<const uint8*>(input.Data()), input.ByteCount()}));
        CHECK(manager.IsActive("A"));
    }

    constexpr StringView empty = R"({"formatVersion":1,"layoutVersion":3,"root":null})";
    REQUIRE(manager.RestoreLayout(
        3, {reinterpret_cast<const uint8*>(empty.Data()), empty.ByteCount()}));
    CHECK(!manager.IsOpen("A"));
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
