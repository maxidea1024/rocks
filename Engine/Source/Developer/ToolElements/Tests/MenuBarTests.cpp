#include <UiFramework/Tests/RegionMapCheck.h>

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Tests/TextContextTestSupport.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <ToolElements/Menus/MenuBar.h>
#include <UiFramework/Menus/MenuHeading.h>
#include <Localization/CultureTag.h>
#include <Localization/Catalog.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <UiFramework/Menus/MenuSeparator.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Window/WindowChrome.h>

namespace rocks::ui {

namespace {

constexpr uint8 Utf8ContinuationMask = 0xC0;
constexpr uint8 Utf8ContinuationBits = 0x80;

double menuClock = 0;
// 창 높이(300)를 넘는 메뉴 항목 수다.
constexpr usize LongMenuRows = 40;
constexpr VectorImageKey SaveIcon = VectorImageKey::FromPath("Common/Save");
// 번역되는 막대 메뉴 하나(원문 Tools, 독일어 Werkzeuge)다 — 가속키는 원문 첫 글자 T다.
constexpr TextId ToolsMenuId{0x4C5A32423342524DULL, 1};
constexpr uint64 ToolsMenuRevision = 1;
constexpr char ToolsMenuSource[] = "Tools";
constexpr char ToolsMenuGerman[] = "Werkzeuge";
// Tools 메뉴의 막대 순서다(File · Edit · View 뒤).
constexpr usize ToolsMenuIndex = 3;
// 글 바꾸기 시험 명령이다(UiToolkit 32.6절).
constexpr Guid MenuBrowseCommandId{0x4C4142454C4F5652ULL, 1};

double ReadMenuClock() noexcept {
    return menuClock;
}

// 코드 포인트마다 폭 6으로 셰이핑하는 시험 셰이퍼다(UTF-8 여러 byte 글자 — 넘침 표시 » — 는 한
// 클러스터). 메뉴 레이블 factory가 이것으로 레이블을 묶는다(MakeStyledLabel).
class FixedWidthShaper final : public TextShaper {
public:
    Result<void> Shape(TextLabel& label, const Text& text, float fontSize) noexcept override {
        return ShapeStyled(label, text.SourcePattern(), FontStyle{.size = fontSize});
    }

    Result<void> ShapeStyled(TextLabel& label, StringView text,
                             const FontStyle& font) noexcept override;
};

Result<void> FixedWidthShaper::ShapeStyled(TextLabel& label, StringView text,
                                           const FontStyle& font) noexcept {
    constexpr usize MaxClusters = 48;
    text::TextCluster clusters[MaxClusters];
    usize count = 0;
    usize bytes = 0;
    while (bytes < text.ByteCount() && count < MaxClusters) {
        // UTF-8 이어지는 byte(10xxxxxx)는 앞 글자에 붙인다.
        usize end = bytes + 1;
        while (end < text.ByteCount() && (static_cast<uint8>(text.Data()[end]) &
                                          Utf8ContinuationMask) == Utf8ContinuationBits) {
            ++end;
        }

        clusters[count++] = {.byteEnd = end, .advance = 6};
        bytes = end;
    }

    return label.SetShapedText(text.SliceBytes(0, bytes), {clusters, count}, {}, font.size + 4,
                               false);
}

struct MenuBench {
    SystemAllocator allocator;
    Application app{allocator};
    SharedPtr<Overlay> root;
    SharedPtr<AnchorCanvas> canvas;
    SharedPtr<MenuContext> context;
    SharedPtr<MenuBar> bar;
    SharedPtr<TextShaper> shaper;
    // 메뉴 밖의 초점 받는 요소(입력 상자 자리)다 — 초점 복원 시험용.
    SharedPtr<Button> editor;
    uint32 saved = 0;
    uint32 recent = 0;
    uint32 subMenuExecuted = 0;
    bool enabled = false;
    bool checked = true;
    // 참이면 File 메뉴 끝에 위젯 칸(Find — 초점 받는 단추)을 더한다.
    bool withWidget = false;
    // 참이면 File 메뉴 끝에 위젯 칸 하나뿐인 하위 메뉴(Pick)를 더한다.
    bool withWidgetSubMenu = false;
    // Save가 메뉴를 닫지 않는다.
    bool saveKeepsOpen = false;
    SharedPtr<Button> menuWidget;

    bool Build() noexcept {
        auto madeRoot = SharedPtr<Overlay>::TryMake(allocator, allocator);
        auto madeCanvas = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
        auto madeEditor = SharedPtr<Button>::TryMake(allocator, allocator);
        if (!madeEditor) {
            return false;
        }

        editor = Move(madeEditor.Value());
        auto madeShaper = SharedPtr<FixedWidthShaper>::TryMake(allocator);
        if (!madeShaper) {
            return false;
        }

        shaper = madeShaper.Value();
        auto madeContext = SharedPtr<MenuContext>::TryMake(
            allocator, allocator, app,
            MenuLabelFactory::CreateLambda(
                [this](const Text& text, const FontStyle& font) noexcept {
                    return MakeStyledLabel(allocator, shaper, text, font);
                }));
        if (!madeRoot || !madeCanvas || !madeContext) {
            return false;
        }

        root = Move(madeRoot.Value());
        canvas = Move(madeCanvas.Value());
        context = Move(madeContext.Value());
        auto madeBar = SharedPtr<MenuBar>::TryMake(allocator, allocator, context);
        if (!madeBar) {
            return false;
        }

        bar = Move(madeBar.Value());
        auto added = bar->AddMenu(
            Text::FromValue("File"), MenuFill::CreateLambda([this](MenuBuilder& menu) noexcept {
                menu.AddEntry(
                    Text::FromValue("Save"),
                    {.execute = Delegate<void()>::CreateLambda([this]() noexcept { ++saved; }),
                     .icon = SaveIcon,
                     .toolTip = Text::FromValue("Saves the level"),
                     .keepsMenuOpen = saveKeepsOpen},
                    {.key = input::Key::S, .control = true});
                menu.AddEntry(Text::FromValue("Disabled"),
                              {.canExecute = Delegate<bool()>::CreateLambda(
                                   [this]() noexcept { return enabled; })});
                menu.AddSeparator();
                menu.AddSubMenu(Text::FromValue("Recent"),
                                MenuFill::CreateLambda([this](MenuBuilder& sub) noexcept {
                                    sub.AddEntry(Text::FromValue("Level"),
                                                 {.execute = Delegate<void()>::CreateLambda(
                                                      [this]() noexcept { ++recent; })});
                                    return Result<void>::Success();
                                }));
                // action을 받는 하위 메뉴 행이다(라디오·툴팁 — 누르면 execute를 부른다).
                menu.AddSubMenu(
                    Text::FromValue("Other"), MenuFill::CreateLambda([](MenuBuilder& sub) noexcept {
                        sub.AddEntry(Text::FromValue("Item"), {});
                        return Result<void>::Success();
                    }),
                    {.execute =
                         Delegate<void()>::CreateLambda([this]() noexcept { ++subMenuExecuted; }),
                     .isChecked =
                         Delegate<bool()>::CreateLambda([this]() noexcept { return checked; }),
                     .check = MenuCheckKind::Radio,
                     .toolTip = Text::FromValue("Other things")});
                menu.BeginSection(Text::FromValue("Section"));
                menu.AddEntry(Text::FromValue("Toggle"),
                              {.isChecked = Delegate<bool()>::CreateLambda(
                                   [this]() noexcept { return checked; }),
                               .check = MenuCheckKind::Check});
                if (withWidget) {
                    auto made = SharedPtr<Button>::TryMake(allocator, allocator);
                    if (!made) {
                        return Result<void>::Failure(ErrorCode::OutOfMemory);
                    }

                    menuWidget = Move(made.Value());
                    menuWidget->SetDesiredSize({60, 16});
                    menu.AddWidget(Text::FromValue("Find"), menuWidget);
                }

                if (withWidgetSubMenu) {
                    menu.AddSubMenu(Text::FromValue("Pick"),
                                    MenuFill::CreateLambda([this](MenuBuilder& sub) noexcept {
                                        sub.AddWidget(Text(), menuWidget);
                                        return Result<void>::Success();
                                    }));
                }

                return Result<void>::Success();
            }));
        if (added) {
            added = bar->AddMenu(Text::FromValue("Edit"),
                                 MenuFill::CreateLambda([](MenuBuilder& menu) noexcept {
                                     menu.AddEntry(Text::FromValue("Undo"), {});
                                     return Result<void>::Success();
                                 }));
        }

        // 창(300)보다 긴 메뉴다(스크롤 시험).
        if (added) {
            added = bar->AddMenu(Text::FromValue("View"),
                                 MenuFill::CreateLambda([](MenuBuilder& menu) noexcept {
                                     for (usize i = 0; i < LongMenuRows; ++i) {
                                         menu.AddEntry(Text::FromValue("Row"), {});
                                     }

                                     return Result<void>::Success();
                                 }));
        }

        if (!added || !root->TryAddChild(canvas) ||
            !canvas->TryAddSlot(bar, {.offset = {0, 0, 200, 24}, .alignment = {0, 0}}) ||
            !canvas->TryAddSlot(editor, {.offset = {300, 250, 60, 20}, .alignment = {0, 0}})) {
            return false;
        }

        app.SetRoot(root);
        menuClock = 0;
        app.SetClock(ClockFunction::CreateStatic(&ReadMenuClock));
        return Frame();
    }

    bool Frame() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root({400, 300}, {}), 1));
    }

    static Vec2 Center(const Element& element) noexcept {
        auto bounds = element.GetGeometry().WindowBounds();
        return bounds ? (bounds.Value().min + bounds.Value().max) * 0.5f : Vec2{};
    }

    bool Click(const Element& element) noexcept {
        const Vec2 point = Center(element);
        return app.RoutePointer({PointerEventType::Down, point}) &&
               app.RoutePointer({PointerEventType::Up, point});
    }

    bool Press(const Element& element) noexcept {
        return static_cast<bool>(app.RoutePointer({PointerEventType::Down, Center(element)}));
    }

    bool Release(const Element& element) noexcept {
        return static_cast<bool>(app.RoutePointer({PointerEventType::Up, Center(element)}));
    }

    bool Hover(const Element& element) noexcept {
        return static_cast<bool>(app.RoutePointer({PointerEventType::Move, Center(element)}));
    }

    bool Key(input::Key key) noexcept {
        return static_cast<bool>(app.RouteKey(0, input::InputEvent::KeyDown(key))) &&
               static_cast<bool>(app.RouteKey(0, input::InputEvent::KeyUp(key)));
    }

    bool Wheel(const Element& element, float notches) noexcept {
        return static_cast<bool>(app.RoutePointer(
            {.type = PointerEventType::Wheel, .position = Center(element), .wheel = notches}));
    }

    // index 막대 메뉴의 열린 패널이다.
    MenuPanel* Panel(usize index) const noexcept {
        auto* button = bar->Button(index);
        return button ? StaticElementCast<MenuPanel>(button->MenuContent()) : nullptr;
    }

    // 열린 File 메뉴 패널이다.
    MenuPanel* FilePanel() const noexcept {
        auto* button = bar->Button(0);
        if (!button || !button->IsOpen()) {
            return nullptr;
        }

        // 막대 버튼의 메뉴는 가장 바깥 Overlay의 마지막 팝업 층 안에 있다.
        for (usize i = root->ChildCount(); i > 0; --i) {
            Element* layer = root->ChildAt(i - 1);
            if (layer->ChildCount() == 1) {
                return StaticElementCast<MenuPanel>(layer->ChildAt(0));
            }
        }

        return nullptr;
    }

    ~MenuBench() noexcept {
        app.SetClock({});
    }
};

MenuRow* RowAt(MenuPanel& panel, usize index) noexcept {
    return StaticElementCast<MenuRow>(panel.ChildAt(index));
}

// element 아래(자신 포함) 첫 레이블이다(툴팁 글 — 없으면 null).
TextLabel* MenuToolTipLabel(Element& element) noexcept {
    if (TextLabel* label = ElementCast<TextLabel>(&element)) {
        return label;
    }

    for (usize at = 0; at < element.ChildCount(); ++at) {
        if (TextLabel* found = MenuToolTipLabel(*element.ChildAt(at))) {
            return found;
        }
    }

    return nullptr;
}

} // namespace

TEST(ToolElements_MenuBuilderLaysOutEntriesSeparatorsAndSections) {
    MenuBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.Click(*bench.bar->Button(0)));
    REQUIRE(bench.Frame());
    MenuPanel* panel = bench.FilePanel();
    REQUIRE(panel);
    // Save · Disabled · 구분선 · Recent · Other · 제목 · Toggle (묶음 앞에는 구분선이 없다).
    REQUIRE(panel->ChildCount() == 7);
    CHECK(panel->ChildAt(2)->GetVisibility() == Visibility::HitTestInvisible);
    CHECK(panel->ChildAt(5)->GetVisibility() == Visibility::HitTestInvisible);
    // 단축키 칸은 KeyChordText를 묶은 레이블이다(Docs/Design/Localization 8.5절 LZ3k3b).
    MenuRow* save = RowAt(*panel, 0);
    REQUIRE(save->ChildCount() == 2);
    CHECK(StaticElementCast<TextLabel>(save->ChildAt(1))->GetText() == "CTRL+S");
    auto saveChord = KeyChordText({.key = input::Key::S, .control = true});
    REQUIRE(saveChord);
    CHECK(save->KeybindingText().IsIdentical(saveChord.Value()));
    // 실행할 수 없는 항목은 꺼진다. 하위 메뉴·체크 표시.
    CHECK(!RowAt(*panel, 1)->IsEnabled());
    CHECK(RowAt(*panel, 3)->HasSubMenu());
    CHECK(RowAt(*panel, 6)->CheckKind() == MenuCheckKind::Check && RowAt(*panel, 6)->IsChecked());
    // 묶음 제목은 대문자로 보인다(UE SHeadingBlock).
    REQUIRE(panel->ChildAt(5)->ChildCount() == 1);
    CHECK(StaticElementCast<TextLabel>(panel->ChildAt(5)->ChildAt(0))->GetText() == "SECTION");
    // 체크 칸의 폭은 모든 항목이 함께 쓰므로 아이콘 없는 항목의 이름은 나란하고, 아이콘이 있는
    // 항목만 그 칸만큼 더 들어간다.
    const auto labelLeft = [](MenuRow& row) noexcept {
        return row.ChildAt(0)->GetGeometry().render.Apply(Vec2{}).x -
               row.GetGeometry().render.Apply(Vec2{}).x;
    };
    const MenuStyle& style = DefaultMenuStyle();
    const float plain = labelLeft(*RowAt(*panel, 3));
    CHECK(plain == 26 + style.checkBoxSize + style.checkGap);
    CHECK(labelLeft(*RowAt(*panel, 6)) == plain && labelLeft(*save) == plain + 24);
    // 아이콘과 설명 툴팁이 항목에 붙는다.
    CHECK(RowAt(*panel, 0)->Icon() == SaveIcon && RowAt(*panel, 0)->HasToolTip());
    CHECK(!RowAt(*panel, 3)->HasToolTip());
    // action을 받은 하위 메뉴 행은 라디오 체크·툴팁을 보인다.
    MenuRow* other = RowAt(*panel, 4);
    CHECK(other->HasSubMenu() && other->CheckKind() == MenuCheckKind::Radio && other->IsChecked() &&
          other->HasToolTip());
    CHECK(RowAt(*panel, 3)->CheckKind() == MenuCheckKind::None);
    // 단축키 없는 항목은 단축키 칸이 없다("None"을 쓰지 않는다 — 빈 단축키 글자는
    // UiFramework_KeyChordTextEmptyAndInvalidChords).
    CHECK(RowAt(*panel, 3)->ChildCount() == 1);
    CHECK(!RowAt(*panel, 3)->KeybindingText().IsValid());
    // action을 받은 하위 메뉴 행을 누르면 메뉴를 닫고 실행한다(UE SMenuEntryBlock::OnClicked).
    // 행과 패널은 여기서 해제된다.
    other->Invoke();
    REQUIRE(bench.Frame());
    CHECK(bench.subMenuExecuted == 1 && bench.bar->OpenIndex() == IndexNone);
}

// 명령 항목의 바꾼 글(UiToolkit 32.6절 — UE LabelOverride): 바꾼 글이 명령 이름 대신 보이고 툴팁·
// 단축키·실행은 명령 그대로다. 바꾼 글이 비면 명령 이름이다.
TEST(ToolElements_MenuCommandLabelOverride) {
    MenuBench bench;
    REQUIRE(bench.Build());
    CommandSet set(bench.allocator);
    BindingManager bindings(bench.allocator);
    REQUIRE(set.Add(MenuBrowseCommandId, Invariant("Browse to Asset"),
                    Invariant("Browses the asset"),
                    {.primary = {.key = input::Key::B, .control = true}, .secondary = {}}));
    REQUIRE(bindings.Register(set));
    CommandList commands(bench.allocator, set, bindings);
    uint32 browsed = 0;
    REQUIRE(commands.Map(MenuBrowseCommandId, {.execute = Delegate<void()>::CreateLambda(
                                                   [&browsed]() noexcept { ++browsed; })}));
    // 막대 하나짜리 막대를 벤치 막대 아래에 둔다(벤치 막대는 폭이 차 넷째 메뉴가 넘친다).
    auto made = SharedPtr<MenuBar>::TryMake(bench.allocator, bench.allocator, bench.context);
    REQUIRE(made);
    SharedPtr<MenuBar> asset = Move(made.Value());
    REQUIRE(asset->AddMenu(
        Text::FromValue("Asset"), MenuFill::CreateLambda([&commands](MenuBuilder& menu) noexcept {
            menu.AddCommand(MenuBrowseCommandId, commands, MenuCheckKind::None, {},
                            Text::FromValue("Find in Asset Browser..."));
            menu.AddCommand(MenuBrowseCommandId, commands);
            menu.AddCommand(MenuBrowseCommandId, commands, MenuCheckKind::None, {}, {}, true);
            return Result<void>::Success();
        })));
    REQUIRE(bench.canvas->TryAddSlot(asset, {.offset = {0, 30, 200, 24}, .alignment = {0, 0}}));
    REQUIRE(bench.Frame());
    REQUIRE(bench.Click(*asset->Button(0)));
    REQUIRE(bench.Frame());
    MenuPanel* panel = StaticElementCast<MenuPanel>(asset->Button(0)->MenuContent());
    REQUIRE(panel != nullptr);
    REQUIRE(panel->ChildCount() == 3);
    MenuRow* overridden = RowAt(*panel, 0);
    MenuRow* plain = RowAt(*panel, 1);
    REQUIRE(overridden->ChildCount() == 2 && plain->ChildCount() == 2);
    CHECK(StaticElementCast<TextLabel>(overridden->ChildAt(0))->GetText() ==
          "Find in Asset Browser...");
    CHECK(StaticElementCast<TextLabel>(plain->ChildAt(0))->GetText() == "Browse to Asset");
    CHECK(StaticElementCast<TextLabel>(overridden->ChildAt(1))->GetText() == "CTRL+B");
    // 툴팁은 명령 설명 그대로다.
    auto tip = overridden->MakeToolTip();
    REQUIRE(tip);
    TextLabel* tipLabel = MenuToolTipLabel(*tip.Value());
    REQUIRE(tipLabel != nullptr);
    CHECK(tipLabel->GetText() == "Browses the asset");
    overridden->Invoke();
    CHECK(browsed == 1);
    REQUIRE(bench.Frame());

    // 열어 두기로 한 명령 항목은 골라도 메뉴가 닫히지 않는다.
    REQUIRE(bench.Click(*asset->Button(0)) && bench.Frame());
    panel = StaticElementCast<MenuPanel>(asset->Button(0)->MenuContent());
    REQUIRE(panel != nullptr && panel->ChildCount() == 3);
    REQUIRE(bench.Click(*RowAt(*panel, 2)) && bench.Frame());
    CHECK(browsed == 2 && asset->Button(0)->IsOpen());
    REQUIRE(bench.Click(*RowAt(*panel, 1)) && bench.Frame());
    CHECK(browsed == 3 && !asset->Button(0)->IsOpen());
    REQUIRE(bench.canvas->RemoveChild(*asset));
    asset.Reset();
    bindings.Unregister(set);
}

TEST(ToolElements_MenuBarLabelsAreBoundToTheirText) {
    MenuBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.Frame());
    // 막대 버튼과 넘침 버튼 글자는 문구에 묶인다(언어가 바뀌면 다시 푼다 — Docs/Design/
    // Localization 9.2b절 LZ2b3).
    auto* file = StaticElementCast<TextLabel>(bench.bar->Button(0)->ChildAt(0));
    CHECK(file->IsTextBound() && file->GetText() == "File");
    auto* overflow = StaticElementCast<TextLabel>(bench.bar->OverflowButton()->ChildAt(0));
    CHECK(overflow->IsTextBound() && overflow->GetText() == "\xC2\xBB");

    // 빈 label은 받지 않는다.
    const usize count = bench.bar->MenuCount();
    CHECK(bench.bar->AddMenu(Text(), {}).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.bar->AddMenu(Text::FromValue(""), {}).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.bar->MenuCount() == count);
}

TEST(ToolElements_MenuBarLabelsFollowTheHostLanguage) {
    MenuBench bench;
    SwitchingTextContextProvider provider(bench.allocator);
    bench.app.SetTextContextProvider(&provider);
    REQUIRE(bench.Build());
    auto tools = Text::Localized(ToolsMenuId, ToolsMenuRevision, ToolsMenuSource);
    REQUIRE(tools);
    REQUIRE(
        bench.bar->AddMenu(tools.Value(), MenuFill::CreateLambda([](MenuBuilder& menu) noexcept {
                               menu.AddEntry(Text::FromValue("Options"), {});
                               return Result<void>::Success();
                           })));
    REQUIRE(bench.Frame());
    auto* label = StaticElementCast<TextLabel>(bench.bar->Button(ToolsMenuIndex)->ChildAt(0));
    CHECK(label->GetText() == StringView(ToolsMenuSource));

    // 언어가 바뀌면 막대를 다시 짓지 않아도 버튼 글자가 새 언어로 풀린다.
    const CatalogEntry entries[] = {{ToolsMenuId, ToolsMenuRevision, ToolsMenuGerman}};
    auto catalog = CatalogSnapshot::Create("de", 1, Span<const CatalogEntry>(entries));
    REQUIRE(catalog);
    auto german = TextContextSnapshot::Create(CultureTag::Parse(catalog.Value().Culture()).Value(),
                                              Span<const CatalogSnapshot>(&catalog.Value(), 1));
    REQUIRE(german);
    provider.Set(german.Value());
    REQUIRE(bench.Frame());
    CHECK(label->GetText() == StringView(ToolsMenuGerman));

    // Alt+글자는 번역 글자(W)가 아니라 원문 첫 글자(T)다 — 언어가 바뀌어도 같은 키. 독일어 글자가
    // 막대 폭(200)을 넘으면 Tools는 넘쳐 숨고 Alt+T는 넘침 메뉴를 연다.
    REQUIRE(bench.bar->RegisterAccelerators());
    REQUIRE(bench.app.SetFocus(0, bench.editor, FocusCause::Pointer));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftAlt)));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::W)));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftAlt)));
    REQUIRE(bench.Frame());
    CHECK(bench.bar->OpenIndex() == IndexNone);
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftAlt)));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::T)));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftAlt)));
    REQUIRE(bench.Frame());
    const usize expected =
        bench.bar->IsMenuHidden(ToolsMenuIndex) ? bench.bar->MenuCount() : ToolsMenuIndex;
    CHECK(bench.bar->OpenIndex() == expected);
}

TEST(ToolElements_MenuBarOpensSwitchesAndClosesOnExecute) {
    MenuBench bench;
    REQUIRE(bench.Build());
    MenuBarButton& file = *bench.bar->Button(0);
    MenuBarButton& edit = *bench.bar->Button(1);
    // 닫힌 동안 막대 위 hover로는 열지 않는다.
    REQUIRE(bench.Hover(edit));
    CHECK(bench.bar->OpenIndex() == IndexNone);
    // 누르는 순간(놓기 전) 연다 — 눌림 색이 들어갔다 빠지지 않는다.
    REQUIRE(bench.Press(file));
    CHECK(bench.bar->OpenIndex() == 0);
    REQUIRE(bench.Release(file));
    REQUIRE(bench.Frame());
    CHECK(bench.bar->OpenIndex() == 0);
    // 열린 동안 다른 막대 버튼에 올리면 그 메뉴로 바꾼다(메뉴 층이 막대를 덮지 않는다).
    REQUIRE(bench.Hover(edit));
    REQUIRE(bench.Frame());
    CHECK(bench.bar->OpenIndex() == 1 && !file.IsOpen());
    REQUIRE(bench.Hover(file));
    REQUIRE(bench.Frame());
    CHECK(bench.bar->OpenIndex() == 0);
    // 열린 막대 버튼을 다시 누르면 닫는다.
    REQUIRE(bench.Click(file));
    CHECK(bench.bar->OpenIndex() == IndexNone);
    // 다시 File을 열어 항목을 누르면 실행하고 메뉴 전체를 닫는다.
    REQUIRE(bench.Click(file));
    REQUIRE(bench.Frame());
    REQUIRE(bench.bar->OpenIndex() == 0);
    MenuPanel* panel = bench.FilePanel();
    REQUIRE(panel);
    // 항목은 뗄 때 실행한다(UE 닫히는 메뉴 항목 MouseUp — 누름에서 닫으면 뗌이 아래로 간다).
    REQUIRE(bench.Press(*RowAt(*panel, 0)));
    CHECK(bench.saved == 0 && bench.bar->OpenIndex() == 0);
    REQUIRE(bench.Release(*RowAt(*panel, 0)));
    CHECK(bench.saved == 1 && bench.bar->OpenIndex() == IndexNone);
    // 바깥 누름은 아래 요소에 간 뒤 메뉴를 닫는다(20.15절).
    REQUIRE(bench.Click(file));
    REQUIRE(bench.Frame());
    auto outside = bench.app.RoutePointer({PointerEventType::Down, {350, 250}});
    REQUIRE(outside);
    CHECK(bench.bar->OpenIndex() == IndexNone);
}

// keepsMenuOpen 항목은 고를 때마다 실행하고 메뉴는 그대로다. 다른 항목은 전처럼 닫는다.
TEST(ToolElements_MenuEntryKeepsMenuOpen) {
    MenuBench bench;
    bench.saveKeepsOpen = true;
    REQUIRE(bench.Build());
    REQUIRE(bench.Click(*bench.bar->Button(0)) && bench.Frame());
    REQUIRE(bench.FilePanel() != nullptr);
    REQUIRE(bench.Click(*RowAt(*bench.FilePanel(), 0)) && bench.Frame());
    CHECK(bench.saved == 1 && bench.FilePanel() != nullptr);
    REQUIRE(bench.Click(*RowAt(*bench.FilePanel(), 0)) && bench.Frame());
    CHECK(bench.saved == 2 && bench.FilePanel() != nullptr);

    REQUIRE(bench.Click(*RowAt(*bench.FilePanel(), 7)) && bench.Frame());
    CHECK(bench.FilePanel() == nullptr);
}

TEST(ToolElements_MenuWindowChromeHostsMenuBarPopups) {
    // 회귀: 주 메뉴는 창 루트인 WindowChrome의 제목 막대 안에 있다. 위에 Overlay가 없어도 창
    // 테두리가 팝업 층을 받아야 한다.
    MenuBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.canvas->RemoveChild(*bench.bar));
    auto titleBar = SharedPtr<WindowTitleBar>::TryMake(bench.allocator, bench.allocator);
    auto chrome = SharedPtr<WindowChrome>::TryMake(bench.allocator, bench.allocator);
    auto body = SharedPtr<AnchorCanvas>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(titleBar && chrome && body);
    REQUIRE(titleBar.Value()->Construct({.leftContent = bench.bar}));
    REQUIRE(chrome.Value()->Construct({.titleBar = titleBar.Value(), .content = body.Value()}));
    bench.app.SetRoot(chrome.Value());
    REQUIRE(bench.Frame());
    MenuBarButton& file = *bench.bar->Button(0);
    REQUIRE(bench.Click(file));
    REQUIRE(bench.Frame());
    REQUIRE(file.IsOpen());
    // 팝업 층은 창 테두리의 마지막 자식이고 창 전체를 덮는다. 메뉴는 버튼 바로 아래다.
    REQUIRE(chrome.Value()->ChildCount() == 3);
    Element* layer = chrome.Value()->ChildAt(2);
    CHECK((layer->GetGeometry().size == Vec2{400, 300}));
    auto position = file.MenuPosition();
    auto bounds = file.GetGeometry().WindowBounds();
    REQUIRE(position && bounds);
    CHECK(position->y == bounds.Value().max.y);
    // 하위 메뉴도 같은 호스트에 붙고, 연 항목은 포인터가 하위 메뉴로 옮겨 가도 강조를 유지한다.
    auto* panel = StaticElementCast<MenuPanel>(file.MenuContent());
    REQUIRE(panel);
    // 팝업 위 지점은 Popup 영역이다(창 끝에 붙어도 크기 조절 가장자리보다 앞선다 — R6). 제목
    // 막대의 빈 곳은 Caption이다.
    CHECK(bench.app.QueryWindowRegion(MenuBench::Center(*RowAt(*panel, 0))) ==
          input::WindowRegion::Popup);
    CHECK(bench.app.QueryWindowRegion({220, 5}) == input::WindowRegion::Caption);
    // 영역 지도도 같은 답이고, 메뉴가 열려 있어 popupOpen이다(backend가 가장자리를 끈다 — 19.2절).
    {
        IntVec2 mismatch;
        CHECK(test::RegionMapMatchesQuery(bench.app, {400, 300}, mismatch));
        input::WindowRegionMap map;
        bench.app.BuildWindowRegionMap(map);
        CHECK(map.popupOpen);
        CHECK(map.Find({static_cast<int32>(MenuBench::Center(*RowAt(*panel, 0)).x),
                        static_cast<int32>(MenuBench::Center(*RowAt(*panel, 0)).y)}) ==
              input::WindowRegion::Popup);
    }

    MenuRow& recent = *RowAt(*panel, 3);
    REQUIRE(bench.Hover(recent));
    REQUIRE(bench.Frame());
    REQUIRE(recent.IsOpen() && chrome.Value()->ChildCount() == 4);
    auto* subPanel = recent.MenuContent();
    REQUIRE(subPanel);
    REQUIRE(bench.Hover(*subPanel->ChildAt(0)));
    REQUIRE(bench.Frame());
    CHECK(!recent.IsHovered() && recent.IsHighlighted());
    CHECK(file.IsOpen());
    // 창 테두리 누름(DismissPopups)도 호스트된 메뉴를 모두 닫는다.
    bench.app.DismissPopups();
    CHECK(!file.IsOpen() && chrome.Value()->ChildCount() == 2);
}

TEST(ToolElements_MenuSubMenuOpensOnHoverAndClobbersAfterDelay) {
    MenuBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.Click(*bench.bar->Button(0)));
    REQUIRE(bench.Frame());
    MenuPanel* panel = bench.FilePanel();
    REQUIRE(panel);
    MenuRow& recent = *RowAt(*panel, 3);
    MenuRow& other = *RowAt(*panel, 4);
    // 하위 메뉴는 hover 즉시 연다(UE SubMenuOpenTime 0).
    REQUIRE(bench.Hover(recent));
    REQUIRE(bench.Frame());
    CHECK(recent.IsOpen() && panel->OpenSubMenu() == &recent);
    // 다른 하위 메뉴 항목으로 옮기면 지연(0.5초) 뒤 바꾼다.
    REQUIRE(bench.Hover(other));
    REQUIRE(bench.Frame());
    CHECK(recent.IsOpen() && !other.IsOpen());
    menuClock = SubMenuClobberDelay + 0.1;
    REQUIRE(bench.Frame());
    REQUIRE(bench.Frame());
    CHECK(!recent.IsOpen() && other.IsOpen());
    // 부모 메뉴의 다른 항목을 누르면 하위 메뉴만 닫힌다(UE OnMenuContentLostFocus — 20.15절).
    REQUIRE(bench.Press(*RowAt(*panel, 0)));
    CHECK(!other.IsOpen() && bench.bar->OpenIndex() == 0);
    REQUIRE(
        bench.app.RoutePointer({PointerEventType::Cancel, MenuBench::Center(*RowAt(*panel, 0))}));
    CHECK(bench.saved == 0);
    // 하위 메뉴 항목 실행도 메뉴 전체를 닫는다.
    REQUIRE(bench.Hover(recent));
    menuClock += SubMenuClobberDelay + 0.1;
    REQUIRE(bench.Frame());
    REQUIRE(bench.Frame());
    REQUIRE(recent.IsOpen());
    Element* subLayer = bench.root->ChildAt(bench.root->ChildCount() - 1);
    auto* subPanel = StaticElementCast<MenuPanel>(subLayer->ChildAt(0));
    REQUIRE(bench.Click(*RowAt(*subPanel, 0)));
    CHECK(bench.recent == 1 && bench.bar->OpenIndex() == IndexNone);
}

// 위젯 칸(검색 입력 등)에 포인터가 들어오면 열린 하위 메뉴가 항목 hover와 같은 지연 뒤 닫히고,
// 칸을 누르면 바로 닫힌다(UE SWidgetBlock::OnMouseEnter — 사람 확인 2026-12-08).
TEST(ToolElements_MenuWidgetEntryClosesOpenSubMenu) {
    MenuBench bench;
    bench.withWidget = true;
    REQUIRE(bench.Build());
    REQUIRE(bench.Click(*bench.bar->Button(0)));
    REQUIRE(bench.Frame());
    MenuPanel* panel = bench.FilePanel();
    REQUIRE(panel && bench.menuWidget);
    MenuRow& recent = *RowAt(*panel, 3);
    REQUIRE(bench.Hover(recent));
    REQUIRE(bench.Frame());
    REQUIRE(recent.IsOpen());
    // 칸에 올라가면 지연 동안은 남고, 지나면 닫힌다.
    REQUIRE(bench.Hover(*bench.menuWidget));
    REQUIRE(bench.Frame());
    CHECK(recent.IsOpen());
    CHECK(!recent.IsHighlighted());
    menuClock += SubMenuClobberDelay + 0.1;
    REQUIRE(bench.Frame());
    REQUIRE(bench.Frame());
    CHECK(!recent.IsOpen() && panel->OpenSubMenu() == nullptr);
    CHECK(bench.bar->Button(0)->IsOpen());
    // 지연 안에 칸을 떠나 열린 항목으로 돌아오면 그대로다.
    REQUIRE(bench.Hover(recent));
    REQUIRE(bench.Frame());
    REQUIRE(recent.IsOpen());
    REQUIRE(bench.Hover(*bench.menuWidget));
    REQUIRE(bench.Hover(recent));
    menuClock += SubMenuClobberDelay + 0.1;
    REQUIRE(bench.Frame());
    REQUIRE(bench.Frame());
    CHECK(recent.IsOpen());
    // 칸을 누르면 지연 없이 닫히고 누름은 위젯이 받는다(메뉴는 열린 채).
    REQUIRE(bench.Press(*bench.menuWidget));
    CHECK(!recent.IsOpen());
    CHECK(bench.menuWidget->IsPressed());
    REQUIRE(bench.Release(*bench.menuWidget));
    CHECK(bench.bar->Button(0)->IsOpen());
}

// 항목 없이 위젯 칸만 있는 하위 메뉴를 키보드로 열면 그 위젯이 초점을 받는다. 받을 것이 없으면
// 열기만 하고 NotFound다.
TEST(ToolElements_MenuSubMenuFocusesItsWidget) {
    MenuBench bench;
    bench.withWidgetSubMenu = true;
    auto widget = SharedPtr<Button>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(widget);
    bench.menuWidget = Move(widget.Value());
    bench.menuWidget->SetDesiredSize({60, 16});
    REQUIRE(bench.Build());
    REQUIRE(bench.bar->OpenMenu(0, true));
    REQUIRE(bench.Frame());
    MenuPanel* panel = bench.FilePanel();
    REQUIRE(panel);
    MenuRow& pick = *RowAt(*panel, panel->ChildCount() - 1);
    REQUIRE(pick.HasSubMenu());
    REQUIRE(pick.OpenSubMenuFocused(0));
    REQUIRE(bench.Frame());
    CHECK(pick.IsOpen() && bench.app.GetFocus(0).Get() == bench.menuWidget.Get());

    REQUIRE(bench.app.SetFocus(0, *panel));
    panel->SwitchSubMenu(nullptr);
    REQUIRE(bench.Frame());
    bench.menuWidget->SetEnabled(false);
    CHECK(pick.OpenSubMenuFocused(0).Error() == ErrorCode::NotFound);
    CHECK(pick.IsOpen() && bench.app.GetFocus(0).Get() == panel);
}

TEST(ToolElements_MenuKeyboardNavigation) {
    MenuBench bench;
    REQUIRE(bench.Build());
    // 키보드로 열면 첫 항목에 초점, 아래는 꺼진 항목을 건너뛴다(Save → Recent).
    REQUIRE(bench.bar->OpenMenu(0, true));
    REQUIRE(bench.Frame());
    MenuPanel* panel = bench.FilePanel();
    REQUIRE(panel);
    CHECK(bench.app.GetFocus(0).Get() == RowAt(*panel, 0));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Down)));
    CHECK(bench.app.GetFocus(0).Get() == RowAt(*panel, 3));
    // 오른쪽은 하위 메뉴를 열고 그 첫 항목으로, 왼쪽은 닫고 돌아온다.
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Right)));
    REQUIRE(bench.Frame());
    CHECK(RowAt(*panel, 3)->IsOpen());
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Left)));
    REQUIRE(bench.Frame());
    CHECK(!RowAt(*panel, 3)->IsOpen() && bench.app.GetFocus(0).Get() == RowAt(*panel, 3));
    // 루트 메뉴에서 오른쪽(하위 메뉴가 아닌 항목)은 막대의 다음 메뉴로 간다.
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Up)));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Right)));
    REQUIRE(bench.Frame());
    CHECK(bench.bar->OpenIndex() == 1);
    // 위는 끝에서 돌아간다. Esc는 메뉴를 닫는다.
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape)));
    CHECK(bench.bar->OpenIndex() == IndexNone);
}

TEST(ToolElements_MenuBarAccelerators) {
    MenuBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.bar->RegisterAccelerators());
    // 막대가 자기 목록을 창 단위 명령으로 붙인다 — 두 번 붙일 수 없다.
    CHECK(bench.bar->RegisterAccelerators().Error() == ErrorCode::AlreadyExists);
    REQUIRE(bench.app.SetFocus(0, bench.editor, FocusCause::Pointer));
    // Alt+E는 Edit 메뉴를 열고 첫 항목에 키보드 초점을 둔다.
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftAlt)));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::E)));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftAlt)));
    REQUIRE(bench.Frame());
    REQUIRE(bench.bar->OpenIndex() == 1);
    CHECK(bench.app.GetFocus(0).Get() == bench.Panel(1)->ChildAt(0));
    // Esc는 메뉴를 닫고 열기 전 초점(입력 상자)으로 돌아간다.
    REQUIRE(bench.Key(input::Key::Escape));
    CHECK(bench.bar->OpenIndex() == IndexNone && bench.app.GetFocus(0) == bench.editor);
    // F10은 첫 막대 버튼에 키보드 초점이다. 외곽선 대신 올림 강조로 보인다.
    REQUIRE(bench.Key(input::Key::F10));
    MenuBarButton& file = *bench.bar->Button(0);
    CHECK(bench.app.GetFocus(0).Get() == &file);
    CHECK(file.IsHighlighted() && !file.IsFocusOutlineVisible());
    // 막대에서 오른쪽은 옆 버튼, 아래는 그 메뉴 열기(첫 항목 초점)다.
    REQUIRE(bench.Key(input::Key::Right));
    CHECK(bench.app.GetFocus(0).Get() == bench.bar->Button(1));
    REQUIRE(bench.Key(input::Key::Down));
    REQUIRE(bench.Frame());
    CHECK(bench.bar->OpenIndex() == 1);
    // 메뉴를 닫으면 F10 전 초점(입력 상자)으로 돌아간다.
    REQUIRE(bench.Key(input::Key::Escape));
    CHECK(bench.app.GetFocus(0) == bench.editor);
    // F10을 두 번 누르면 막대에서 나가 원래 초점으로 돌아간다.
    REQUIRE(bench.Key(input::Key::F10));
    REQUIRE(bench.Key(input::Key::F10));
    CHECK(bench.app.GetFocus(0) == bench.editor);
    // 막대가 사라지면 가속키도 사라진다(해제된 막대를 부르지 않는다).
    REQUIRE(bench.canvas->RemoveChild(*bench.bar));
    bench.bar.Reset();
    auto handled = bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::F10));
    REQUIRE(handled);
    CHECK(!handled.Value());
}

TEST(ToolElements_MenuRestoresFocusAfterMouseUse) {
    MenuBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.app.SetFocus(0, bench.editor, FocusCause::Pointer));
    // 마우스로 열면 패널에 초점(외곽선 없음)을 둔다.
    REQUIRE(bench.Click(*bench.bar->Button(0)));
    REQUIRE(bench.Frame());
    MenuPanel* panel = bench.FilePanel();
    REQUIRE(panel);
    CHECK(bench.app.GetFocus(0).Get() == panel);
    // 항목을 마우스로 실행하면 열기 전 초점으로 돌아간 뒤 실행한다(Edit > Paste가 입력 상자로).
    REQUIRE(bench.Click(*RowAt(*panel, 0)));
    CHECK(bench.saved == 1 && bench.app.GetFocus(0) == bench.editor);
    // 바깥 누름으로 닫아도 돌아간다(누름은 삼킨다 — 입력 상자에 초점을 다시 주지 않는다).
    REQUIRE(bench.Click(*bench.bar->Button(0)));
    REQUIRE(bench.Frame());
    REQUIRE(bench.app.RoutePointer({PointerEventType::Down, {200, 200}}));
    CHECK(bench.bar->OpenIndex() == IndexNone && bench.app.GetFocus(0) == bench.editor);
    // 열린 막대 버튼을 다시 눌러 닫아도 돌아간다.
    REQUIRE(bench.Click(*bench.bar->Button(0)));
    REQUIRE(bench.Click(*bench.bar->Button(0)));
    CHECK(bench.bar->OpenIndex() == IndexNone && bench.app.GetFocus(0) == bench.editor);
}

TEST(ToolElements_MenuKeyboardAfterMouseOpen) {
    MenuBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.Click(*bench.bar->Button(0)));
    REQUIRE(bench.Frame());
    MenuPanel* panel = bench.FilePanel();
    REQUIRE(panel);
    // 마우스로 연 메뉴에서 첫 아래 방향키는 첫 항목으로, 꺼진 항목은 건너뛴다.
    REQUIRE(bench.Key(input::Key::Down));
    CHECK(bench.app.GetFocus(0).Get() == RowAt(*panel, 0));
    CHECK(RowAt(*panel, 0)->IsHighlighted() && !RowAt(*panel, 0)->IsFocusOutlineVisible());
    REQUIRE(bench.Key(input::Key::Down));
    CHECK(bench.app.GetFocus(0).Get() == RowAt(*panel, 3));
    // 위는 처음에서 끝으로 돌아가고, Home·End는 처음·끝이다.
    REQUIRE(bench.Key(input::Key::Home));
    CHECK(bench.app.GetFocus(0).Get() == RowAt(*panel, 0));
    REQUIRE(bench.Key(input::Key::Up));
    CHECK(bench.app.GetFocus(0).Get() == RowAt(*panel, 6));
    REQUIRE(bench.Key(input::Key::Home));
    REQUIRE(bench.Key(input::Key::End));
    CHECK(bench.app.GetFocus(0).Get() == RowAt(*panel, 6));
    // Tab은 아래와 같다(메뉴 밖으로 빠지지 않는다).
    REQUIRE(bench.Key(input::Key::Tab));
    CHECK(bench.app.GetFocus(0).Get() == RowAt(*panel, 0));
    // hover는 초점을 옮겨 강조가 하나다(키보드로 고른 항목의 강조가 꺼진다).
    REQUIRE(bench.Hover(*RowAt(*panel, 4)));
    CHECK(bench.app.GetFocus(0).Get() == RowAt(*panel, 4));
    CHECK(!RowAt(*panel, 0)->IsHighlighted() && RowAt(*panel, 4)->IsHighlighted());
}

TEST(ToolElements_MenuSubMenuSurvivesPassingOverSibling) {
    MenuBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.Click(*bench.bar->Button(0)));
    REQUIRE(bench.Frame());
    MenuPanel* panel = bench.FilePanel();
    REQUIRE(panel);
    MenuRow& recent = *RowAt(*panel, 3);
    MenuRow& other = *RowAt(*panel, 4);
    REQUIRE(bench.Hover(recent));
    REQUIRE(bench.Frame());
    REQUIRE(recent.IsOpen());
    auto* sub = StaticElementCast<MenuPanel>(recent.MenuContent());
    REQUIRE(sub);
    // 하위 메뉴 첫 항목은 부모 항목과 같은 높이에서 시작한다.
    auto rowBounds = recent.GetGeometry().WindowBounds();
    auto subRow = sub->ChildAt(0)->GetGeometry().WindowBounds();
    REQUIRE(rowBounds && subRow);
    CHECK(math::Abs(subRow.Value().min.y - rowBounds.Value().min.y) < 0.01f);
    // 형제 항목(Other)을 스치고 하위 메뉴로 들어가면 대기 중인 바꾸기가 취소된다.
    REQUIRE(bench.Hover(other));
    REQUIRE(bench.Frame());
    // 형제를 hover하는 동안 열린 항목의 강조는 꺼진다.
    CHECK(!recent.IsHighlighted());
    // 회귀(19.5절): 패널 위의 항목 아닌 곳(구분선)을 지나도 강조가 열린 항목으로 되돌아가지 않는다.
    REQUIRE(bench.Hover(*panel->ChildAt(2)));
    REQUIRE(bench.Frame());
    CHECK(!recent.IsHighlighted() && !other.IsHighlighted());
    CHECK(panel->IsPointerInside() && recent.IsOpen());
    REQUIRE(bench.Hover(*sub->ChildAt(0)));
    REQUIRE(bench.Frame());
    menuClock = SubMenuClobberDelay + 0.1;
    REQUIRE(bench.Frame());
    REQUIRE(bench.Frame());
    CHECK(recent.IsOpen() && !other.IsOpen());
    // 하위 메뉴 안에 있는 동안 연 항목은 강조를 유지한다.
    CHECK(recent.IsHighlighted());
    // 하위 메뉴의 일반 항목에서 왼쪽은 하위 메뉴를 닫고 그 항목으로 돌아온다.
    REQUIRE(bench.Key(input::Key::Left));
    REQUIRE(bench.Frame());
    CHECK(!recent.IsOpen() && bench.app.GetFocus(0).Get() == &recent);
}

TEST(ToolElements_MenuDragReleaseExecutesItem) {
    MenuBench bench;
    REQUIRE(bench.Build());
    MenuBarButton& file = *bench.bar->Button(0);
    // 막대 버튼을 누르면(놓기 전) 열리고, 같은 버튼 위에서 놓으면 열린 채다.
    REQUIRE(bench.Press(file));
    REQUIRE(bench.Frame());
    REQUIRE(bench.Release(file));
    CHECK(file.IsOpen());
    REQUIRE(bench.Click(file));
    REQUIRE(!file.IsOpen());
    // 누른 채 끌어 항목 위에서 놓으면 그 항목을 실행한다(Windows·macOS).
    REQUIRE(bench.Press(file));
    REQUIRE(bench.Frame());
    MenuPanel* panel = bench.FilePanel();
    REQUIRE(panel);
    REQUIRE(bench.Hover(*RowAt(*panel, 0)));
    REQUIRE(bench.Release(*RowAt(*panel, 0)));
    CHECK(bench.saved == 1 && !file.IsOpen());

    // 손가락도 같다(버튼이 누름을 잡고 있다가 놓은 자리의 항목을 실행한다 — 20.18절).
    const auto touch = [&bench](PointerEventType type, Vec2 at) noexcept {
        return bench.app.RoutePointer({type, at, 1, 0, PointerSource::Touch});
    };
    REQUIRE(touch(PointerEventType::Down, MenuBench::Center(file)));
    REQUIRE(bench.Frame());
    panel = bench.FilePanel();
    REQUIRE(file.IsOpen() && panel);
    const Vec2 save = MenuBench::Center(*RowAt(*panel, 0));
    REQUIRE(touch(PointerEventType::Move, save));
    REQUIRE(touch(PointerEventType::Up, save));
    CHECK(bench.saved == 2 && !file.IsOpen());
}

TEST(ToolElements_MenuLongPanelScrolls) {
    MenuBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.bar->OpenMenu(2, true));
    REQUIRE(bench.Frame());
    REQUIRE(bench.Frame());
    MenuPanel* panel = bench.Panel(2);
    REQUIRE(panel);
    // 패널은 창 안으로 줄고 그 안에서 스크롤한다.
    CHECK(panel->GetGeometry().size.y <= 300 - 24);
    REQUIRE(panel->MaxScrollOffset() > 0);
    CHECK(panel->ScrollOffset() == 0);
    // 휠 한 칸은 48 px 내린다.
    REQUIRE(bench.Wheel(*panel, -1));
    REQUIRE(bench.Frame());
    CHECK(panel->ScrollOffset() == MenuWheelScrollStep);
    // End는 마지막 항목으로 가며 보이게 맞춘다.
    REQUIRE(bench.Key(input::Key::End));
    REQUIRE(bench.Frame());
    CHECK(panel->ScrollOffset() == panel->MaxScrollOffset());
    auto last = panel->ChildAt(LongMenuRows - 1)->GetGeometry().WindowBounds();
    auto view = panel->GetGeometry().WindowBounds();
    REQUIRE(last && view);
    CHECK(last.Value().max.y <= view.Value().max.y + 0.01f);
    // Home은 처음으로 돌아간다.
    REQUIRE(bench.Key(input::Key::Home));
    REQUIRE(bench.Frame());
    CHECK(panel->ScrollOffset() == 0);
}

TEST(ToolElements_MenuTypeAheadJumpsAndExecutesUniqueMatch) {
    MenuBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.bar->OpenMenu(0, true));
    REQUIRE(bench.Frame());
    MenuPanel* panel = bench.FilePanel();
    REQUIRE(panel);
    // "R"로 시작하는 항목은 Recent 하나 — 동작이 없는 하위 메뉴라 연다.
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::Text('R')));
    REQUIRE(bench.Frame());
    CHECK(RowAt(*panel, 3)->IsOpen());
    // "T"로 시작하는 항목은 Toggle 하나 — 실행하면 메뉴가 닫힌다.
    REQUIRE(bench.Key(input::Key::Left));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::Text('t')));
    CHECK(bench.bar->OpenIndex() == IndexNone);
    // "O"로 시작하는 항목은 Other 하나 — 동작이 있는 하위 메뉴라 실행하고 메뉴가 닫힌다.
    REQUIRE(bench.bar->OpenMenu(0, true));
    REQUIRE(bench.Frame());
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::Text('O')));
    CHECK(bench.subMenuExecuted == 1 && bench.bar->OpenIndex() == IndexNone);
    // 맞는 항목이 없는 글자는 아무것도 하지 않는다.
    REQUIRE(bench.bar->OpenMenu(0, true));
    REQUIRE(bench.Frame());
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::Text('q')));
    CHECK(bench.bar->OpenIndex() == 0);
}

TEST(ToolElements_MenuBarOverflowHidesMenusThatDoNotFit) {
    MenuBench bench;
    REQUIRE(bench.Build());
    // 글자 폭 6 + 버튼 여백 24: File·Edit·View는 48씩, 넘침(»)은 한 글자라 30이다. 폭 100이면
    // 70(100 - 30)까지 File만 들어간다.
    REQUIRE(bench.canvas->RemoveChild(*bench.bar));
    REQUIRE(bench.canvas->TryAddSlot(bench.bar, {.offset = {0, 0, 100, 24}, .alignment = {0, 0}}));
    REQUIRE(bench.Frame());
    REQUIRE(bench.Frame());
    CHECK(!bench.bar->IsMenuHidden(0) && bench.bar->IsMenuHidden(1) && bench.bar->IsMenuHidden(2));
    MenuBarButton* overflow = bench.bar->OverflowButton();
    REQUIRE(overflow);
    CHECK(bench.bar->IsOverflowing());
    // 넘침 메뉴는 숨은 메뉴들(Edit·View)을 하위 메뉴로 보인다.
    REQUIRE(bench.Click(*overflow));
    REQUIRE(bench.Frame());
    auto* panel = StaticElementCast<MenuPanel>(overflow->MenuContent());
    REQUIRE(panel);
    REQUIRE(panel->ChildCount() == 2);
    CHECK(RowAt(*panel, 0)->HasSubMenu() && RowAt(*panel, 0)->LabelText() == "Edit");
    // 넓히면 모두 보이고 넘침 버튼은 접힌다(열린 넘침 메뉴도 닫힌다).
    REQUIRE(bench.canvas->RemoveChild(*bench.bar));
    REQUIRE(bench.canvas->TryAddSlot(bench.bar, {.offset = {0, 0, 300, 24}, .alignment = {0, 0}}));
    REQUIRE(bench.Frame());
    REQUIRE(bench.Frame());
    CHECK(!bench.bar->IsMenuHidden(1) && !bench.bar->IsMenuHidden(2));
    REQUIRE(bench.Frame());
    CHECK(!bench.bar->IsOverflowing() && !overflow->IsOpen());
}

TEST(ToolElements_MenuBarOverflowInTitleBarRecoversWhenWidened) {
    // 회귀(R16): 제목 막대는 왼쪽 내용에 min(원하는 폭, 남는 폭)을 준다. 숨은 메뉴가 원하는 크기를
    // 잃으면 다음 프레임에 앞 메뉴까지 연쇄로 접히고 넓혀도 돌아오지 않았다.
    MenuBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.canvas->RemoveChild(*bench.bar));
    auto titleBar = SharedPtr<WindowTitleBar>::TryMake(bench.allocator, bench.allocator);
    auto chrome = SharedPtr<WindowChrome>::TryMake(bench.allocator, bench.allocator);
    auto body = SharedPtr<AnchorCanvas>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(titleBar && chrome && body);
    REQUIRE(titleBar.Value()->Construct({.leftContent = bench.bar}));
    REQUIRE(chrome.Value()->Construct({.titleBar = titleBar.Value(), .content = body.Value()}));
    bench.app.SetRoot(chrome.Value());
    const auto frame = [&](float width) noexcept {
        return static_cast<bool>(bench.app.UpdatePaintCache(Geometry::Root({width, 300}, {}), 1));
    };
    // 넉넉하면 모두 보인다.
    REQUIRE(frame(800));
    REQUIRE(frame(800));
    CHECK(!bench.bar->IsMenuHidden(0) && !bench.bar->IsMenuHidden(2));
    // 막대 폭을 100으로 줄이면(File 48 + 넘침 30 = 78은 들어가고 Edit까지 126은 안 들어간다) 뒤
    // 메뉴만 숨고, 여러 프레임이 지나도 File은 남는다(연쇄로 접히지 않는다).
    // 막대가 받을 수 있는 폭은 창 버튼 왼쪽 끝까지다.
    const auto& minimize = titleBar.Value()->ControlButton(WindowButtonRole::Minimize);
    REQUIRE(minimize);
    auto buttons = minimize->GetGeometry().WindowBounds();
    auto barBounds = bench.bar->GetGeometry().WindowBounds();
    REQUIRE(buttons && barBounds);
    const float available = buttons.Value().min.x - barBounds.Value().min.x;
    const float narrow = 800 - (available - 100);
    for (int i = 0; i < 4; ++i) {
        REQUIRE(frame(narrow));
    }

    CHECK(!bench.bar->IsMenuHidden(0) && bench.bar->IsMenuHidden(2));
    // 다시 넓히면 모두 돌아온다.
    for (int i = 0; i < 3; ++i) {
        REQUIRE(frame(800));
    }

    CHECK(!bench.bar->IsMenuHidden(1) && !bench.bar->IsMenuHidden(2));
}

TEST(ToolElements_MenuHiddenMenuAcceleratorOpensItsSubMenu) {
    MenuBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.bar->RegisterAccelerators());
    REQUIRE(bench.canvas->RemoveChild(*bench.bar));
    REQUIRE(bench.canvas->TryAddSlot(bench.bar, {.offset = {0, 0, 100, 24}, .alignment = {0, 0}}));
    REQUIRE(bench.Frame());
    REQUIRE(bench.Frame());
    REQUIRE(bench.bar->IsMenuHidden(1));
    // Alt+E(숨은 Edit)는 넘침 메뉴를 열고 그 안의 Edit 하위 메뉴까지 연다(첫 항목 초점).
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftAlt)));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::E)));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftAlt)));
    REQUIRE(bench.Frame());
    MenuBarButton* overflow = bench.bar->OverflowButton();
    REQUIRE(overflow && overflow->IsOpen());
    auto* panel = StaticElementCast<MenuPanel>(overflow->MenuContent());
    REQUIRE(panel);
    MenuRow* edit = RowAt(*panel, 0);
    REQUIRE(edit->IsOpen());
    auto* sub = StaticElementCast<MenuPanel>(edit->MenuContent());
    REQUIRE(sub);
    CHECK(bench.app.GetFocus(0).Get() == sub->ChildAt(0));
}

TEST(ToolElements_MenuReleaseOverSubMenuRowKeepsMenuOpen) {
    MenuBench bench;
    REQUIRE(bench.Build());
    MenuBarButton& file = *bench.bar->Button(0);
    REQUIRE(bench.Press(file));
    REQUIRE(bench.Frame());
    MenuPanel* panel = bench.FilePanel();
    REQUIRE(panel);
    // 하위 메뉴 항목 위에서 놓으면 실행 대신 하위 메뉴를 연 채로 메뉴가 남는다.
    REQUIRE(bench.Hover(*RowAt(*panel, 3)));
    REQUIRE(bench.Release(*RowAt(*panel, 3)));
    REQUIRE(bench.Frame());
    CHECK(file.IsOpen() && RowAt(*panel, 3)->IsOpen());
}

TEST(ToolElements_MenuKeyboardMoveHidesHoverHighlight) {
    MenuBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.Click(*bench.bar->Button(0)));
    REQUIRE(bench.Frame());
    MenuPanel* panel = bench.FilePanel();
    REQUIRE(panel);
    MenuRow& save = *RowAt(*panel, 0);
    REQUIRE(bench.Hover(save));
    CHECK(save.IsHighlighted());
    // 포인터를 Save에 둔 채 아래 방향키: 강조는 키보드로 고른 Recent 하나다.
    REQUIRE(bench.Key(input::Key::Down));
    CHECK(!save.IsHighlighted() && RowAt(*panel, 3)->IsHighlighted());
    CHECK(panel->IsKeyboardNavigating());
    // 포인터가 다시 움직이면 hover 강조가 돌아온다.
    REQUIRE(bench.Hover(save));
    CHECK(!panel->IsKeyboardNavigating() && save.IsHighlighted());
}

TEST(ToolElements_MenuEnterOverEmptySpaceDoesNothing) {
    MenuBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.Click(*bench.bar->Button(0)));
    REQUIRE(bench.Frame());
    MenuPanel* panel = bench.FilePanel();
    REQUIRE(panel);
    REQUIRE(bench.Hover(*RowAt(*panel, 0)));
    // 패널 여백(항목 밖)으로 옮기면 초점이 패널로 돌아간다 — 강조 없는 Save를 Enter가 실행하지
    // 않는다.
    auto bounds = panel->GetGeometry().WindowBounds();
    REQUIRE(bounds);
    REQUIRE(bench.app.RoutePointer({PointerEventType::Move, bounds.Value().min + Vec2{2, 2}}));
    CHECK(bench.app.GetFocus(0).Get() == panel);
    REQUIRE(bench.Key(input::Key::Enter));
    CHECK(bench.saved == 0 && bench.bar->OpenIndex() == 0);
}

TEST(ToolElements_MenuTypeAheadUsesTypedCharacter) {
    MenuBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.bar->OpenMenu(0, true));
    REQUIRE(bench.Frame());
    MenuPanel* panel = bench.FilePanel();
    REQUIRE(panel);
    // 글자 점프는 입력 문자 기준이다(물리 키 R이 아니라 문자 'r'): Recent 하나 — 하위 메뉴를
    // 연다.
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::Text('r')));
    REQUIRE(bench.Frame());
    CHECK(RowAt(*panel, 3)->IsOpen());
}

} // namespace rocks::ui
