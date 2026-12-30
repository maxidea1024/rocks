#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/GameWidgetStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/Hyperlink.h>
#include <UiFramework/Layout/ExpandableArea.h>
#include <UiFramework/Layout/SizeBox.h>

// 스타일 등록부·앱 스타일 시험이다(Docs/Design/UiToolkit 20.11절 — UE
// FSlateStyleRegistry·FAppStyle· ParentStyleName): 부모 사슬, 명시하지 않은 부품이 활성 집합의 값을
// 받음, 명시 스타일은 그대로, 값이 바뀌면 다시 받음, 없는 집합은 거부.

namespace rocks::ui {

namespace {

struct StyleBench {
    explicit StyleBench(Allocator& allocator) noexcept : app(allocator) {
    }

    SharedPtr<StyleRegistry> registry;
    SharedPtr<StyleSet> core;
    SharedPtr<StyleSet> editor;
    Application app;
};

bool BuildStyleBench(Allocator& allocator, StyleBench& bench) noexcept {
    auto registry = SharedPtr<StyleRegistry>::TryMake(allocator, allocator);
    auto core = SharedPtr<StyleSet>::TryMake(allocator, allocator);
    auto editor = SharedPtr<StyleSet>::TryMake(allocator, allocator);
    if (!registry || !core || !editor || !AddCoreStyles(*core.Value()) ||
        !editor.Value()->SetParentName(CoreStyleName) ||
        !registry.Value()->Register(CoreStyleName, core.Value()) ||
        !registry.Value()->Register(EditorStyleName, editor.Value())) {
        return false;
    }

    bench.registry = registry.Value();
    bench.core = core.Value();
    bench.editor = editor.Value();
    bench.app.SetStyleRegistry(bench.registry);
    return true;
}

} // namespace

TEST(UiFramework_StyleRegistryWalksParentSets) {
    SystemAllocator allocator;
    StyleBench bench(allocator);
    REQUIRE(BuildStyleBench(allocator, bench));
    // EditorStyle에 없는 이름은 부모 CoreStyle에서 찾는다.
    CHECK(bench.registry->FindStyle<ButtonStyle>(*bench.editor, "PrimaryButton") != nullptr);
    CHECK(*bench.registry->FindStyle<ButtonStyle>(*bench.editor, "PrimaryButton") ==
          PrimaryButtonStyle());
    // 자기 값이 부모보다 먼저다.
    ButtonStyle custom = DefaultButtonStyle();
    custom.normalPadding = {7, 7, 7, 7};
    REQUIRE(bench.editor->Set<ButtonStyle>("PrimaryButton", custom));
    CHECK(bench.registry->FindStyle<ButtonStyle>(*bench.editor, "PrimaryButton")->normalPadding ==
          Vec4(7, 7, 7, 7));
    CHECK(!bench.registry->FindStyle<ButtonStyle>(*bench.editor, "Nothing"));
    // 없는 집합 이름은 거부하고 바꾸지 않는다.
    CHECK(bench.app.SetAppStyle("Missing").Error() == ErrorCode::NotFound);
}

TEST(UiFramework_ButtonTakesTheActiveAppStyleUnlessExplicit) {
    SystemAllocator allocator;
    StyleBench bench(allocator);
    REQUIRE(BuildStyleBench(allocator, bench));
    ButtonStyle editorButton = DefaultButtonStyle();
    editorButton.normalPadding = {9, 3, 9, 3};
    REQUIRE(bench.editor->Set<ButtonStyle>("Button", editorButton));

    auto root = SharedPtr<Element>::TryMake(allocator, allocator);
    auto plain = SharedPtr<Button>::TryMake(allocator, allocator);
    auto fixed = SharedPtr<Button>::TryMake(allocator, allocator);
    REQUIRE(root && plain && fixed);
    REQUIRE(plain.Value()->Construct({}));
    ButtonStyle explicitStyle = DefaultButtonStyle();
    explicitStyle.normalPadding = {1, 1, 1, 1};
    REQUIRE(fixed.Value()->Construct({.style = explicitStyle}));
    REQUIRE(root.Value()->TryAddChild(plain.Value()));
    REQUIRE(root.Value()->TryAddChild(fixed.Value()));
    bench.app.SetRoot(root.Value());
    const auto viewport = Geometry::Root({200, 100}, {});

    // CoreStyle이 활성이면 기본 버튼 값이다.
    REQUIRE(bench.app.SetAppStyle(CoreStyleName));
    REQUIRE(bench.app.PrepareLayout(viewport, 1));
    CHECK(plain.Value()->GetStyle() == DefaultButtonStyle());
    // EditorStyle로 바꾸면 명시하지 않은 버튼만 바뀐다(측정 때 — 측정과 그리기가 같은 값).
    REQUIRE(bench.app.SetAppStyle(EditorStyleName));
    REQUIRE(bench.app.PrepareLayout(viewport, 1));
    CHECK(plain.Value()->GetStyle().normalPadding == Vec4(9, 3, 9, 3));
    CHECK(fixed.Value()->GetStyle().normalPadding == Vec4(1, 1, 1, 1));
    // 집합의 값이 바뀌면 다음 배치에서 다시 받는다.
    editorButton.normalPadding = {4, 4, 4, 4};
    REQUIRE(bench.editor->Set<ButtonStyle>("Button", editorButton));
    REQUIRE(bench.app.PrepareLayout(viewport, 1));
    CHECK(plain.Value()->GetStyle().normalPadding == Vec4(4, 4, 4, 4));
}

TEST(UiFramework_StandardStyleRegistryHoldsTheThreeUeSets) {
    SystemAllocator allocator;
    auto made = CreateStandardStyleRegistry(allocator);
    REQUIRE(made);
    const auto& registry = *made.Value();
    auto core = registry.FindSet(CoreStyleName);
    auto editor = registry.FindSet(EditorStyleName);
    auto game = registry.FindSet(GameWidgetStyleName);
    REQUIRE(core && editor && game);
    // 에디터 집합은 코어 값을 부모에서 받는다(UE 에디터 스타일이 다시 정하지 않음 — 20.11절).
    CHECK(*registry.FindStyle<ButtonStyle>(*editor, "Button") == DefaultButtonStyle());
    CHECK(*registry.FindStyle<ButtonStyle>(*editor, "PrimaryButton") == PrimaryButtonStyle());
    CHECK(*registry.FindStyle<Vec4>(*editor, "Menu.Label.ContentPadding") == Vec4(10, 2, 10, 2));
    // 게임 집합은 부모가 없다 — UMG에 없는 키는 찾지 못하고 부품 기본값이 쓰인다.
    CHECK(*registry.FindStyle<ButtonStyle>(*game, "Button") == GameButtonStyle());
    CHECK(!registry.FindStyle<ButtonStyle>(*game, "PrimaryButton"));

    // 앱 스타일이 게임 집합이면 명시하지 않은 버튼은 게임 값, 없는 키의 부품은 기본값이다.
    Application app(allocator);
    app.SetStyleRegistry(made.Value());
    REQUIRE(app.SetAppStyle(GameWidgetStyleName));
    auto root = SharedPtr<Element>::TryMake(allocator, allocator);
    auto plain = SharedPtr<Button>::TryMake(allocator, allocator);
    REQUIRE(root && plain);
    REQUIRE(plain.Value()->Construct({}));
    REQUIRE(root.Value()->TryAddChild(plain.Value()));
    app.SetRoot(root.Value());
    REQUIRE(app.PrepareLayout(Geometry::Root({200, 100}, {}), 1));
    CHECK(plain.Value()->GetStyle() == GameButtonStyle());
    // 에디터 집합으로 바꾸면 부모(코어)의 값이다.
    REQUIRE(app.SetAppStyle(EditorStyleName));
    REQUIRE(app.PrepareLayout(Geometry::Root({200, 100}, {}), 1));
    CHECK(plain.Value()->GetStyle() == DefaultButtonStyle());
}

TEST(UiFramework_StyleRevisionNeverRepeatsAndMissingKeysFallBack) {
    SystemAllocator allocator;
    StyleBench bench(allocator);
    REQUIRE(BuildStyleBench(allocator, bench));
    auto root = SharedPtr<Element>::TryMake(allocator, allocator);
    auto plain = SharedPtr<Button>::TryMake(allocator, allocator);
    REQUIRE(root && plain);
    REQUIRE(plain.Value()->Construct({}));
    REQUIRE(root.Value()->TryAddChild(plain.Value()));
    bench.app.SetRoot(root.Value());
    const auto viewport = Geometry::Root({200, 100}, {});
    REQUIRE(bench.app.SetAppStyle(EditorStyleName));

    // 값을 여러 번 바꾼 집합을 덜 바꾼 집합으로 같은 이름에 다시 등록해도 revision이 줄지 않고,
    // 버튼은 새 집합 값을 받는다(활성 집합을 이름으로 푼다).
    ButtonStyle custom = DefaultButtonStyle();
    for (int32 i = 0; i < 3; ++i) {
        custom.normalPadding = {static_cast<float>(i), 0, 0, 0};
        REQUIRE(bench.editor->Set<ButtonStyle>("Button", custom));
    }

    REQUIRE(bench.app.PrepareLayout(viewport, 1));
    CHECK(plain.Value()->GetStyle().normalPadding == Vec4(2, 0, 0, 0));
    auto replacement = SharedPtr<StyleSet>::TryMake(allocator, allocator);
    REQUIRE(replacement);
    REQUIRE(replacement.Value()->SetParentName(CoreStyleName));
    custom.normalPadding = {6, 6, 6, 6};
    REQUIRE(replacement.Value()->Set<ButtonStyle>("Button", custom));
    const uint64 before = bench.registry->Revision();
    REQUIRE(bench.registry->Register(EditorStyleName, replacement.Value()));
    CHECK(bench.registry->Revision() > before);
    REQUIRE(bench.app.PrepareLayout(viewport, 1));
    CHECK(plain.Value()->GetStyle().normalPadding == Vec4(6, 6, 6, 6));

    // 루트를 바꾼 사이에 집합이 바뀌어도, 깨끗한 트리를 다시 붙이면 새 값을 받는다.
    auto other = SharedPtr<Element>::TryMake(allocator, allocator);
    REQUIRE(other);
    bench.app.SetRoot(other.Value());
    REQUIRE(bench.app.PrepareLayout(viewport, 1));
    REQUIRE(bench.app.SetAppStyle(CoreStyleName));
    REQUIRE(bench.app.PrepareLayout(viewport, 1));
    bench.app.SetRoot(root.Value());
    REQUIRE(bench.app.PrepareLayout(viewport, 1));
    CHECK(plain.Value()->GetStyle() == DefaultButtonStyle());

    // 활성 집합에 키가 없으면 앞서 받은 값이 아니라 내장 기본값이다.
    REQUIRE(bench.app.SetAppStyle(EditorStyleName));
    REQUIRE(bench.app.PrepareLayout(viewport, 1));
    CHECK(plain.Value()->GetStyle().normalPadding == Vec4(6, 6, 6, 6));
    auto empty = SharedPtr<StyleSet>::TryMake(allocator, allocator);
    REQUIRE(empty);
    REQUIRE(bench.registry->Register(EditorStyleName, empty.Value()));
    REQUIRE(bench.app.PrepareLayout(viewport, 1));
    CHECK(plain.Value()->GetStyle() == DefaultButtonStyle());
}

// 링크·펼침 영역 스타일(31.10절): 명시하지 않으면 활성 앱 스타일 "Hyperlink"·"ExpandableArea"를
// 받고(값이 바뀌면 다시 받음), 명시 SetStyle은 그대로다.
TEST(UiFramework_StyleRegistryAppliesLinkAndExpandableStyles) {
    SystemAllocator allocator;
    StyleBench bench(allocator);
    REQUIRE(BuildStyleBench(allocator, bench));
    auto root = SharedPtr<Element>::TryMake(allocator, allocator);
    auto link = SharedPtr<Hyperlink>::TryMake(allocator, allocator, SharedPtr<TextShaper>{});
    auto pinnedLink = SharedPtr<Hyperlink>::TryMake(allocator, allocator, SharedPtr<TextShaper>{});
    auto area = SharedPtr<ExpandableArea>::TryMake(allocator, allocator, SharedPtr<TextShaper>{});
    auto pinnedArea =
        SharedPtr<ExpandableArea>::TryMake(allocator, allocator, SharedPtr<TextShaper>{});
    REQUIRE(root && link && pinnedLink && area && pinnedArea);
    REQUIRE(area.Value()->Initialize({}));
    // pinnedArea는 Args::border로 테두리를 정한다(스타일 border보다 앞선다).
    const StyleBrush ownBorder = StyleBrush::RoundedBox(ThemeSlot::Error, 2);
    REQUIRE(pinnedArea.Value()->Initialize({.border = ownBorder}));
    HyperlinkStyle pinnedLinkStyle = DefaultHyperlinkStyle();
    pinnedLinkStyle.normal = LabelUnderline::None;
    REQUIRE(pinnedLink.Value()->SetHyperlinkStyle(pinnedLinkStyle));
    ExpandableAreaStyle pinnedAreaStyle = DefaultExpandableAreaStyle();
    pinnedAreaStyle.arrowGap = 9;
    REQUIRE(pinnedArea.Value()->SetStyle(pinnedAreaStyle));
    REQUIRE(root.Value()->TryAddChild(link.Value()));
    REQUIRE(root.Value()->TryAddChild(pinnedLink.Value()));
    REQUIRE(root.Value()->TryAddChild(area.Value()));
    REQUIRE(root.Value()->TryAddChild(pinnedArea.Value()));
    bench.app.SetRoot(root.Value());
    const auto viewport = Geometry::Root({200, 100}, {});
    REQUIRE(bench.app.SetAppStyle(EditorStyleName));
    REQUIRE(bench.app.PrepareLayout(viewport, 1));
    CHECK(link.Value()->GetHyperlinkStyle() == DefaultHyperlinkStyle());
    CHECK(link.Value()->CurrentUnderline() == LabelUnderline::Dotted);
    CHECK(area.Value()->GetStyle() == DefaultExpandableAreaStyle());
    CHECK(area.Value()->Border() == DefaultExpandableAreaStyle().border);
    CHECK(pinnedArea.Value()->Border() == ownBorder);
    // 뿌리가 기본 Element라 자식을 놓지 않는다 — 펼침 영역을 직접 놓는다.
    const auto arrangeArea = [&]() noexcept {
        return static_cast<bool>(area.Value()->Arrange(Geometry::Root({200, 100}, {})));
    };
    REQUIRE(arrangeArea());
    const auto leftOf = [&](const Element& element) noexcept {
        return element.GetGeometry().render.tx - area.Value()->GetGeometry().render.tx;
    };
    const float headerSlotX = leftOf(*area.Value()->HeaderSlot());
    const float bodySlotX = leftOf(*area.Value()->BodySlot());

    // 앱 스타일 값을 바꾸면 명시하지 않은 부품만 새 값을 받는다.
    HyperlinkStyle appLink = DefaultHyperlinkStyle();
    appLink.normal = LabelUnderline::Solid;
    appLink.underlineThickness = 2;
    ExpandableAreaStyle appArea = DefaultExpandableAreaStyle();
    appArea.headerPadding = {6, 3, 6, 3};
    appArea.bodyPadding = {5, 5, 5, 5};
    appArea.arrowGap = 7;
    appArea.border = StyleBrush::RoundedBox(ThemeSlot::Warning, 6);
    appArea.rolloutSeconds = 0.25;
    REQUIRE(bench.editor->Set<HyperlinkStyle>("Hyperlink", appLink));
    REQUIRE(bench.editor->Set<ExpandableAreaStyle>("ExpandableArea", appArea));
    REQUIRE(bench.app.PrepareLayout(viewport, 1));
    CHECK(link.Value()->GetHyperlinkStyle() == appLink);
    CHECK(link.Value()->CurrentUnderline() == LabelUnderline::Solid);
    CHECK(area.Value()->GetStyle() == appArea);
    REQUIRE(area.Value()->HeaderButton());
    CHECK(area.Value()->HeaderButton()->GetContentPadding() == appArea.headerPadding);
    // 본문 여백·화살표 뒤 간격도 그 칸에 다시 적용되고, 테두리는 Args::border가 없을 때만 바뀐다.
    REQUIRE(arrangeArea());
    const ExpandableAreaStyle& base = DefaultExpandableAreaStyle();
    CHECK(leftOf(*area.Value()->BodySlot()) - bodySlotX ==
          appArea.bodyPadding.x - base.bodyPadding.x);
    CHECK(leftOf(*area.Value()->HeaderSlot()) - headerSlotX ==
          (appArea.headerPadding.x - base.headerPadding.x) + (appArea.arrowGap - base.arrowGap));
    CHECK(area.Value()->Border() == appArea.border);
    CHECK(pinnedArea.Value()->Border() == ownBorder);
    CHECK(pinnedLink.Value()->GetHyperlinkStyle() == pinnedLinkStyle);
    CHECK(pinnedArea.Value()->GetStyle() == pinnedAreaStyle);

    // 잘못된 값은 거부한다.
    HyperlinkStyle broken = DefaultHyperlinkStyle();
    broken.dotStep = 0;
    CHECK(link.Value()->SetHyperlinkStyle(broken).Error() == ErrorCode::InvalidArgument);
    bench.app.Shutdown();
}

} // namespace rocks::ui
