#include <TestSupport/Test.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/CodeTextId.h>
#include <Localization/Loc.h>
#include <Localization/TextKeyView.h>
#include <Platform/PlatformMath.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Switcher.h>
#include <UiFramework/Text/TextKeyViewer.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

#include "TextContextTestSupport.h"

// 키 보기 UI(Docs/Design/Localization 7.8절 "키 보기 구현 규칙", 10장 "키 보기 UI(LZ3k2b)"):
// ShowToolTipAt(지연 없이 열림·자리·대체·인자 오류·루트 없음·같은 자리 합성 이동·이동·키·누름으로
// 닫힘), DescribeTextKeyLines(코드 문구·Format·키 없는 Localized·부분 없음·넘침·무효 문맥),
// TextKeyViewer(단축키 툴팁·버튼 안 레이블·버튼 여백·겹침과 숨김·접힘·Switcher 숨은 페이지·clip 밖·
// 비활성 버튼·묶이지 않은 레이블·빈 자리·감싼 루트의 빈 자리·위치 없음·터치 위치·수정키·반복·
// 다른 키·떼기).

namespace rocks::ui {

namespace text_key_viewer_tests_file {

namespace {

constexpr float KeyViewerAdvance = 8.0f;
constexpr float KeyViewerTextSize = 12;
constexpr Vec2 KeyViewerWindow{300, 100};
constexpr Vec2 KeyViewerTipPoint{20, 20};
constexpr Vec2 KeyViewerElsewhere{60, 60};
// 툴팁 무대 내용의 크기와 루트 안 자리다.
constexpr Vec2 KeyViewerTipSize{30, 10};
constexpr Vec4 KeyViewerTipSlot{0, 0, 10, 10};
constexpr TextId KeyViewerAssetId{0x00000000000000abULL, 0x0123456789abcdefULL};
constexpr uint64 KeyViewerAssetRevision = 5;
// 키 없는 Localized 줄이다(TextId는 Core Guid "{}" 표준형).
constexpr char KeyViewerAssetLine[] = "id 00000000-0000-00ab-0123-456789abcdef  (missing)";
// 메타데이터 문구 줄이다(Text::Metadata — 키 없이 meta와 TextId).
constexpr char KeyViewerMetadataLine[] = "meta 00000000-0000-00ab-0123-456789abcdef  (missing)";
// 넘침 시험의 부분 수다(TextKeyViewMaxParts보다 하나 많다).
constexpr usize KeyViewerOverflowParts = TextKeyViewMaxParts + 1;
// 키 보기 무대 버튼의 내용 여백이다(여백을 가리켜도 버튼의 레이블을 찾는다).
constexpr Vec4 KeyViewerButtonPadding{10, 10, 10, 10};

// 코드 포인트마다 KeyViewerAdvance 폭 클러스터 하나로 셰이핑한다(줄바꿈은 셈하지 않는다).
Result<void> ShapeKeyViewerFixed(Allocator& allocator, TextLabel& label, StringView source,
                                 float size) noexcept {
    Array<text::TextCluster> clusters(allocator);
    auto points = source.TryCodePoints();
    if (!points) {
        return Result<void>::Failure(points.Error());
    }

    usize index = 0;
    for (char32_t point : points.Value()) {
        (void)point;
        auto offset = source.TryByteOffsetOfCodePoint(++index);
        if (!offset) {
            return Result<void>::Failure(offset.Error());
        }

        auto added = clusters.TryPushBack({.byteEnd = offset.Value(), .advance = KeyViewerAdvance});
        if (!added) {
            return added;
        }
    }

    return label.SetShapedText(source, clusters.View(), {}, size, false);
}

// 마지막으로 셰이핑한 글자를 기록한다(툴팁 줄 확인).
class KeyViewerShaper final : public TextShaper {
public:
    explicit KeyViewerShaper(Allocator& allocator) noexcept
        : allocator_(allocator), last(allocator) {
    }

    Result<void> Shape(TextLabel& label, const Text& text, float size) noexcept override {
        TextPersistentView view;
        auto got = text.TryGetPersistentForm(view);
        if (!got) {
            return got;
        }

        if (auto copied = last.TryAssign(view.source); !copied) {
            return copied;
        }

        return ShapeKeyViewerFixed(allocator_, label, view.source, size);
    }

    Result<void> ShapeStyled(TextLabel& label, StringView resolved,
                             const FontStyle& style) noexcept override {
        if (auto copied = last.TryAssign(resolved); !copied) {
            return copied;
        }

        return ShapeKeyViewerFixed(allocator_, label, resolved, style.size);
    }

private:
    Allocator& allocator_;

public:
    String last;
};

CatalogEntry KeyViewerEntry(StringView key, StringView source, StringView translation) noexcept {
    CatalogEntry entry;
    entry.id = CodeKeyTextId(key);
    entry.sourceRevision = CodeTextSourceRevision(source);
    entry.translation = translation;
    return entry;
}

String KeyViewerLines(Allocator& allocator, const Text& text,
                      const TextContextSnapshot& context) noexcept {
    String lines(allocator);
    if (!DescribeTextKeyLines(text, context, lines)) {
        platform::Fatal("The key viewer test lines could not be built");
    }

    return lines;
}

// 고정 폭 툴팁 무대: 빈 루트 캔버스와 툴팁 내용 둘.
struct PlacedTipBench {
    SystemAllocator allocator;
    Application app{allocator};
    SharedPtr<AnchorCanvas> root;
    SharedPtr<Frame> first;
    SharedPtr<Frame> second;

    bool Build() noexcept {
        auto madeRoot = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
        auto madeFirst = SharedPtr<Frame>::TryMake(allocator, allocator);
        auto madeSecond = SharedPtr<Frame>::TryMake(allocator, allocator);
        if (!madeRoot || !madeFirst || !madeSecond) {
            return false;
        }

        root = Move(madeRoot.Value());
        first = Move(madeFirst.Value());
        second = Move(madeSecond.Value());
        first->SetDesiredSize(KeyViewerTipSize);
        second->SetDesiredSize(KeyViewerTipSize);
        app.SetRoot(root);
        return app.SetToolTipTiming(0.5, 0) && Step();
    }

    bool Step() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root(KeyViewerWindow, {}), 1));
    }
};

} // namespace

TEST(TextKeyViewer_ShowToolTipAtOpensWithoutDelay) {
    PlacedTipBench bench;
    REQUIRE(bench.Build());
    Application& app = bench.app;

    // 인자 오류: 빈 내용·부모 있는 내용·유한하지 않은 자리.
    CHECK(app.ShowToolTipAt(0, {}, KeyViewerTipPoint).Error() == ErrorCode::InvalidArgument);
    const float infinite = platform::PlatformMath::Infinity<float>();
    CHECK(app.ShowToolTipAt(0, bench.first, {infinite, 0}).Error() == ErrorCode::InvalidArgument);
    REQUIRE(
        bench.root->TryAddSlot(bench.second, {.offset = KeyViewerTipSlot, .alignment = {0, 0}}));
    CHECK(app.ShowToolTipAt(0, bench.second, KeyViewerTipPoint).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(bench.root->RemoveChild(*bench.second));
    CHECK(!app.IsToolTipOpen(0));

    // 루트가 없으면 NotFound다.
    Application empty(bench.allocator);
    CHECK(empty.ShowToolTipAt(0, bench.first, KeyViewerTipPoint).Error() == ErrorCode::NotFound);

    // 지연 없이 열리고 커서 자리 규칙(오른쪽 아래)으로 놓인다.
    REQUIRE(app.ShowToolTipAt(0, bench.first, KeyViewerTipPoint));
    CHECK(app.IsToolTipOpen(0));
    REQUIRE(bench.Step());
    REQUIRE(bench.Step());
    auto bounds = bench.first->GetGeometry().WindowBounds();
    REQUIRE(bounds);
    CHECK(bounds.Value().min.x >= KeyViewerTipPoint.x);
    CHECK(bounds.Value().min.y >= KeyViewerTipPoint.y);
    CHECK(app.IsToolTipOpen(0));

    // 같은 자리의 이동(합성 이동과 같다)으로는 닫지 않는다.
    REQUIRE(app.RoutePointer({PointerEventType::Move, KeyViewerTipPoint}));
    CHECK(app.IsToolTipOpen(0));
    // 다른 사용자의 툴팁은 따로다.
    REQUIRE(app.ShowToolTipAt(1, bench.second, KeyViewerElsewhere));
    CHECK(app.IsToolTipOpen(0));
    CHECK(app.IsToolTipOpen(1));
    app.CloseToolTip(1);
    CHECK(!bench.second->Parent());

    // 다른 자리로 움직이면 닫는다.
    REQUIRE(app.RoutePointer({PointerEventType::Move, KeyViewerElsewhere}));
    CHECK(!app.IsToolTipOpen(0));
    CHECK(!bench.first->Parent());

    // 다시 열면 열린 툴팁을 바꾼다(앞 내용은 층에서 떨어진다).
    REQUIRE(app.ShowToolTipAt(0, bench.first, KeyViewerTipPoint));
    REQUIRE(app.ShowToolTipAt(0, bench.second, KeyViewerTipPoint));
    CHECK(app.IsToolTipOpen(0));
    CHECK(!bench.first->Parent());
    CHECK(bench.second->Parent());

    // 보조 키는 닫지 않고, 다른 키는 닫는다.
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift)));
    CHECK(app.IsToolTipOpen(0));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftShift)));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::A)));
    CHECK(!app.IsToolTipOpen(0));

    // 누르면 닫는다.
    REQUIRE(app.ShowToolTipAt(0, bench.first, KeyViewerTipPoint));
    REQUIRE(app.RoutePointer({PointerEventType::Down, KeyViewerTipPoint}));
    CHECK(!app.IsToolTipOpen(0));
}

TEST(TextKeyViewer_DescribesLines) {
    SystemAllocator allocator;
    const CatalogEntry entries[] = {
        KeyViewerEntry("KeyViewer.Save", "Save", "Speichern"),
    };
    const TextContextSnapshot context =
        MakeTestTextContext("de", Span<const CatalogEntry>(entries));

    // 코드 문구 하나: 키·영역·상태.
    CHECK(KeyViewerLines(allocator, Loc("KeyViewer.Save", "Save"), context).View() ==
          "KeyViewer.Save  (KeyViewer \xC2\xB7 translated)");

    // Format: 패턴과 인자마다 한 줄, 값은 빠지고 줄 사이만 \n이다.
    const Text format = Text::Format(
        Loc("Dialog.Saved", "{Item} saved as {Name}"),
        {{"Item", Loc("KeyViewer.Save", "Save")}, {"Name", Text::FromValue("level.rmap")}});
    CHECK(
        KeyViewerLines(allocator, format, context).View() ==
        "Dialog.Saved  (Dialog \xC2\xB7 missing)\nKeyViewer.Save  (KeyViewer \xC2\xB7 translated)");

    // 키 없는 Localized(에셋 문구)는 id(Guid 표준형)다.
    const Text asset =
        MakeTestLocalizedText(KeyViewerAssetId, KeyViewerAssetRevision, "Asset title");
    CHECK(KeyViewerLines(allocator, asset, context).View() == KeyViewerAssetLine);

    // 메타데이터 문구(저장 형태가 없다 — 6.2절)는 meta와 id다. Format 인자로 들어가도 줄이 된다.
    auto metadata = Text::Metadata(KeyViewerAssetId, "Max Health");
    REQUIRE(metadata);
    CHECK(KeyViewerLines(allocator, metadata.Value(), context).View() == KeyViewerMetadataLine);
    const Text labelled =
        Text::Format(Text::FromValue("{Name}:"), {{"Name", metadata.Value().Clone()}});
    CHECK(KeyViewerLines(allocator, labelled, context).View() == KeyViewerMetadataLine);

    // 부분이 없으면 한 줄 안내다.
    CHECK(KeyViewerLines(allocator, Text::FromValue("42"), context).View() ==
          "Not localized (value or invariant text)");
    CHECK(KeyViewerLines(allocator, Invariant("Rocks"), context).View() ==
          "Not localized (value or invariant text)");

    // 넘치면 여덟 줄 뒤 "…and more"다.
    Text overflow = Loc("KeyViewer.Save", "Save");
    for (usize index = 1; index < KeyViewerOverflowParts; ++index) {
        overflow = Text::Format(Loc("KeyViewer.Wrap", "{A} {B}"),
                                {{"A", overflow},
                                 {"B", MakeTestLocalizedText(TextId{static_cast<uint64>(index),
                                                                    static_cast<uint64>(index)},
                                                             KeyViewerAssetRevision, "Part")}});
    }

    const String many = KeyViewerLines(allocator, overflow, context);
    usize breaks = 0;
    for (const char byte : many.View()) {
        breaks += byte == '\n' ? 1 : 0;
    }

    CHECK(breaks == TextKeyViewMaxParts);
    CHECK(many.View().EndsWith("\n\xE2\x80\xA6"
                               "and more"));

    // 무효 문맥은 InvalidArgument이고 out은 빈다.
    String lines(allocator);
    REQUIRE(lines.TryAssign("stale"));
    CHECK(
        DescribeTextKeyLines(Loc("KeyViewer.Save", "Save"), TextContextSnapshot(), lines).Error() ==
        ErrorCode::InvalidArgument);
    CHECK(lines.View().IsEmpty());
}

namespace {

// 키 보기 무대 자리다(창 300×100).
constexpr Vec4 KeyViewerButtonSlot{0, 0, 80, 40};
constexpr Vec4 KeyViewerOverlapSlot{0, 50, 80, 20};
constexpr Vec4 KeyViewerPlainSlot{100, 0, 80, 20};
constexpr Vec4 KeyViewerValueSlot{100, 50, 80, 20};
constexpr Vec4 KeyViewerSwitchSlot{200, 0, 80, 40};
// 자르는 캔버스(x 200..260)와 그 안에서 오른쪽으로 넘치는 레이블(x 240..320)이다.
constexpr Vec4 KeyViewerClipSlot{200, 50, 60, 40};
constexpr Vec4 KeyViewerClippedSlot{40, 0, 80, 20};
// 가리키는 점이다.
constexpr Vec2 KeyViewerPaddingPoint{3, 3};
constexpr Vec2 KeyViewerNudge{2, 0};
constexpr Vec2 KeyViewerOverlapPoint{10, 60};
constexpr Vec2 KeyViewerPlainPoint{110, 10};
constexpr Vec2 KeyViewerValuePoint{110, 60};
constexpr Vec2 KeyViewerEmptyPoint{150, 90};
constexpr Vec2 KeyViewerSwitchPaddingPoint{203, 3};
constexpr Vec2 KeyViewerClipInsidePoint{250, 60};
constexpr Vec2 KeyViewerClippedPoint{280, 60};
constexpr Vec2 KeyViewerShortcutPoint{10, 10};
// 툴팁 줄이다(문맥은 독일어 — Save만 번역).
constexpr char KeyViewerSaveLine[] = "KeyViewer.Save  (KeyViewer \xC2\xB7 translated)";
constexpr char KeyViewerUpperLine[] = "KeyViewer.Upper  (KeyViewer \xC2\xB7 missing)";
constexpr char KeyViewerLowerLine[] = "KeyViewer.Lower  (KeyViewer \xC2\xB7 missing)";
constexpr char KeyViewerShownLine[] = "KeyViewer.Shown  (KeyViewer \xC2\xB7 missing)";
constexpr char KeyViewerClippedLine[] = "KeyViewer.Clipped  (KeyViewer \xC2\xB7 missing)";
constexpr char KeyViewerValueLine[] = "Not localized (value or invariant text)";

// 영역 가운데를 구하는 비율이다.
constexpr float KeyViewerHalf = 0.5f;

// 단축키 한 번의 수정키다(기본은 Ctrl+Alt).
struct KeyViewerPress {
    bool control = true;
    bool alt = true;
    bool shift = false;
    bool super = false;
    bool repeat = false;
};

// 누를 수정키 하나다.
struct KeyViewerModifier {
    input::Key key = input::Key::None;
    bool held = false;
};

// 요소 창 영역의 가운데다.
Optional<Vec2> KeyViewerCenter(const Element& element) noexcept {
    auto bounds = element.GetGeometry().WindowBounds();
    if (!bounds) {
        return {};
    }

    return (bounds.Value().min + bounds.Value().max) * KeyViewerHalf;
}

// 요소 창 영역이 point를 덮는지다.
bool KeyViewerHolds(const Element& element, Vec2 point) noexcept {
    auto bounds = element.GetGeometry().WindowBounds();
    return bounds && point.x >= bounds.Value().min.x && point.x < bounds.Value().max.x &&
           point.y >= bounds.Value().min.y && point.y < bounds.Value().max.y;
}

// 키 보기 무대: 여백 10인 버튼 안 레이블, 겹친 레이블 둘, 묶이지 않은 레이블, 값 레이블, 내용이
// Switcher인 버튼(숨은 페이지에도 묶인 레이블), 자르는 캔버스 밖으로 넘친 레이블, 빈 자리. 문맥은
// 독일어(Save만 번역)다.
struct KeyViewerBench {
    SystemAllocator allocator;
    SwitchingTextContextProvider provider{allocator};
    SharedPtr<KeyViewerShaper> shaper;
    Application app{allocator};
    SharedPtr<AnchorCanvas> root;
    SharedPtr<Button> button;
    SharedPtr<TextLabel> buttonLabel;
    SharedPtr<TextLabel> lower;
    SharedPtr<TextLabel> upper;
    SharedPtr<TextLabel> plain;
    SharedPtr<TextLabel> value;
    SharedPtr<Button> switchButton;
    SharedPtr<Switcher> pages;
    SharedPtr<TextLabel> shown;
    SharedPtr<TextLabel> hidden;
    SharedPtr<AnchorCanvas> clip;
    SharedPtr<TextLabel> clipped;
    // Game 구간 전처리기가 본 K·J KeyDown 수다(viewer가 소비하면 늘지 않는다).
    uint32 passedKeys = 0;
    uint32 passedOtherKeys = 0;

    bool Bind(SharedPtr<TextLabel>& label, const Text& text) noexcept {
        auto made = SharedPtr<TextLabel>::TryMake(allocator, allocator);
        if (!made) {
            return false;
        }

        label = Move(made.Value());
        return static_cast<bool>(
            label->BindText(text, shaper, FontStyle{.size = KeyViewerTextSize}));
    }

    bool Place(AnchorCanvas& canvas, const SharedPtr<Element>& element, Vec4 offset) noexcept {
        return static_cast<bool>(
            canvas.TryAddSlot(element, {.offset = offset, .alignment = {0, 0}}));
    }

    bool MakeParts() noexcept {
        auto madeShaper = SharedPtr<KeyViewerShaper>::TryMake(allocator, allocator);
        auto madeRoot = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
        auto madeButton = SharedPtr<Button>::TryMake(allocator, allocator);
        auto madePlain = SharedPtr<TextLabel>::TryMake(allocator, allocator);
        auto madeSwitchButton = SharedPtr<Button>::TryMake(allocator, allocator);
        auto madePages = SharedPtr<Switcher>::TryMake(allocator, allocator);
        auto madeClip = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
        if (!madeShaper || !madeRoot || !madeButton || !madePlain || !madeSwitchButton ||
            !madePages || !madeClip) {
            return false;
        }

        shaper = Move(madeShaper.Value());
        root = Move(madeRoot.Value());
        button = Move(madeButton.Value());
        plain = Move(madePlain.Value());
        switchButton = Move(madeSwitchButton.Value());
        pages = Move(madePages.Value());
        clip = Move(madeClip.Value());
        return Bind(buttonLabel, Loc("KeyViewer.Save", "Save")) &&
               Bind(lower, Loc("KeyViewer.Lower", "Lower")) &&
               Bind(upper, Loc("KeyViewer.Upper", "Upper")) && Bind(value, Text::FromValue("42")) &&
               Bind(shown, Loc("KeyViewer.Shown", "Shown")) &&
               Bind(hidden, Loc("KeyViewer.Hidden", "Hidden")) &&
               Bind(clipped, Loc("KeyViewer.Clipped", "Clipped")) &&
               ShapeKeyViewerFixed(allocator, *plain, "Plain", KeyViewerTextSize);
    }

    bool Build() noexcept {
        const CatalogEntry entries[] = {
            KeyViewerEntry("KeyViewer.Save", "Save", "Speichern"),
        };
        provider.Set(MakeTestTextContext("de", Span<const CatalogEntry>(entries)));
        if (!MakeParts() || !button->Construct({.content = buttonLabel}) ||
            !button->SetContentPadding(KeyViewerButtonPadding) || !pages->TryAddChild(shown) ||
            !pages->TryAddChild(hidden) || !pages->SetActiveIndex(0) ||
            !switchButton->Construct({.content = pages}) ||
            !switchButton->SetContentPadding(KeyViewerButtonPadding)) {
            return false;
        }

        clip->SetClipToBounds(true);
        if (!Place(*root, button, KeyViewerButtonSlot) ||
            !Place(*root, lower, KeyViewerOverlapSlot) ||
            !Place(*root, upper, KeyViewerOverlapSlot) ||
            !Place(*root, plain, KeyViewerPlainSlot) || !Place(*root, value, KeyViewerValueSlot) ||
            !Place(*root, switchButton, KeyViewerSwitchSlot) ||
            !Place(*root, clip, KeyViewerClipSlot) ||
            !Place(*clip, clipped, KeyViewerClippedSlot)) {
            return false;
        }

        app.SetTextContextProvider(&provider);
        app.SetRoot(root);
        auto counted = app.AddInputPreprocessor(
            Application::InputPreprocessor::CreateLambda(
                [this](const InputPreview& input) noexcept {
                    if (input.key && input.key->type == input::InputEventType::KeyDown) {
                        passedKeys += input.key->key == input::Key::K ? 1 : 0;
                        passedOtherKeys += input.key->key == input::Key::J ? 1 : 0;
                    }

                    return false;
                }),
            {.stage = InputPreprocessorStage::Game});
        return counted && app.SetToolTipTiming(0.5, 0) && Step();
    }

    bool Step() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root(KeyViewerWindow, {}), 1));
    }

    // 지금 포인터 자리에서 수정키와 key를 누르고 뗀다. key가 지나갔으면(Game 구간이 봤으면) 참이다.
    bool Press(KeyViewerPress press = {}, input::Key key = input::Key::K) noexcept {
        const uint32 before = passedKeys + passedOtherKeys;
        const KeyViewerModifier modifiers[] = {{input::Key::LeftControl, press.control},
                                               {input::Key::LeftAlt, press.alt},
                                               {input::Key::LeftShift, press.shift},
                                               {input::Key::LeftSuper, press.super}};
        const Span<const KeyViewerModifier> list(modifiers);
        for (const KeyViewerModifier& modifier : list) {
            if (modifier.held) {
                (void)app.RouteKey(0, input::InputEvent::KeyDown(modifier.key));
            }
        }

        (void)app.RouteKey(0, input::InputEvent::KeyDown(key, press.repeat));
        const bool passed = passedKeys + passedOtherKeys != before;
        (void)app.RouteKey(0, input::InputEvent::KeyUp(key));
        for (usize index = list.Size(); index > 0; --index) {
            if (list[index - 1].held) {
                (void)app.RouteKey(0, input::InputEvent::KeyUp(list[index - 1].key));
            }
        }

        return passed;
    }

    // 마우스를 at으로 옮긴 뒤 Press다.
    bool PressAt(Vec2 at, KeyViewerPress press = {}) noexcept {
        if (!app.RoutePointer({PointerEventType::Move, at})) {
            return false;
        }

        return Press(press);
    }
};

} // namespace

TEST(TextKeyViewer_ShowsTheKeyUnderThePointer) {
    KeyViewerBench bench;
    REQUIRE(bench.Build());
    Application& app = bench.app;
    CHECK(TextKeyViewer::Attach(app, bench.allocator, {}).Error() == ErrorCode::InvalidArgument);
    auto viewer = TextKeyViewer::Attach(app, bench.allocator, bench.shaper);
    REQUIRE(viewer);
    CHECK(bench.buttonLabel->BoundText().IsValid());
    CHECK(!bench.plain->BoundText().IsValid());

    // 버튼 안 레이블: 레이블을 덮는 점은 맞은 요소 아래에서 찾고, 상태는 창 문맥(독일어)이다.
    const Optional<Vec2> labelPoint = KeyViewerCenter(*bench.buttonLabel);
    REQUIRE(labelPoint);
    REQUIRE(KeyViewerHolds(*bench.buttonLabel, *labelPoint));
    CHECK(!bench.PressAt(*labelPoint));
    CHECK(app.IsToolTipOpen(0));
    CHECK(bench.shaper->last.View() == KeyViewerSaveLine);
    // 수정키를 뗀 것(보조 키)으로는 닫지 않고, 포인터가 움직이면 닫는다.
    REQUIRE(app.RoutePointer({PointerEventType::Move, *labelPoint + KeyViewerNudge}));
    CHECK(!app.IsToolTipOpen(0));

    // 버튼 여백(레이블 밖)도 그 버튼의 레이블 하나다. 버튼이 비활성이어도 같다.
    REQUIRE(!KeyViewerHolds(*bench.buttonLabel, KeyViewerPaddingPoint));
    REQUIRE(bench.shaper->last.TryAssign(""));
    CHECK(!bench.PressAt(KeyViewerPaddingPoint));
    CHECK(app.IsToolTipOpen(0));
    CHECK(bench.shaper->last.View() == KeyViewerSaveLine);
    bench.button->SetEnabled(false);
    REQUIRE(bench.Step());
    REQUIRE(bench.shaper->last.TryAssign(""));
    CHECK(!bench.PressAt(KeyViewerPaddingPoint));
    CHECK(app.IsToolTipOpen(0));
    CHECK(bench.shaper->last.View() == KeyViewerSaveLine);
    bench.button->SetEnabled(true);
    REQUIRE(bench.Step());

    // 겹친 레이블은 위에 그린 것(나중 자식)이고, 숨기거나 접으면 아래 것이다.
    CHECK(!bench.PressAt(KeyViewerOverlapPoint));
    CHECK(bench.shaper->last.View() == KeyViewerUpperLine);
    bench.upper->SetVisibility(Visibility::Hidden);
    REQUIRE(bench.Step());
    CHECK(!bench.PressAt(KeyViewerOverlapPoint));
    CHECK(bench.shaper->last.View() == KeyViewerLowerLine);
    bench.upper->SetVisibility(Visibility::Collapsed);
    REQUIRE(bench.Step());
    REQUIRE(bench.shaper->last.TryAssign(""));
    CHECK(!bench.PressAt(KeyViewerOverlapPoint));
    CHECK(bench.shaper->last.View() == KeyViewerLowerLine);

    // Switcher의 숨은 페이지는 세지 않는다(버튼 여백 — 보이는 페이지 레이블 하나).
    CHECK(!bench.PressAt(KeyViewerSwitchPaddingPoint));
    CHECK(app.IsToolTipOpen(0));
    CHECK(bench.shaper->last.View() == KeyViewerShownLine);

    // 자르는 캔버스 안은 찾고, clip 밖으로 넘친 부분은 찾지 않는다(빈 자리와 같다).
    CHECK(!bench.PressAt(KeyViewerClipInsidePoint));
    CHECK(bench.shaper->last.View() == KeyViewerClippedLine);
    REQUIRE(KeyViewerHolds(*bench.clipped, KeyViewerClippedPoint));
    REQUIRE(app.RoutePointer({PointerEventType::Move, KeyViewerEmptyPoint}));
    REQUIRE(bench.shaper->last.TryAssign(""));
    CHECK(!bench.PressAt(KeyViewerClippedPoint));
    CHECK(!app.IsToolTipOpen(0));
    CHECK(bench.shaper->last.View().IsEmpty());

    // 값 레이블은 안내 줄이다.
    CHECK(!bench.PressAt(KeyViewerValuePoint));
    CHECK(app.IsToolTipOpen(0));
    CHECK(bench.shaper->last.View() == KeyViewerValueLine);

    // 묶이지 않은 레이블·빈 자리는 툴팁 없이 소비한다.
    REQUIRE(app.RoutePointer({PointerEventType::Move, KeyViewerEmptyPoint}));
    CHECK(!app.IsToolTipOpen(0));
    CHECK(!bench.PressAt(KeyViewerPlainPoint));
    CHECK(!app.IsToolTipOpen(0));
    CHECK(!bench.PressAt(KeyViewerEmptyPoint));
    CHECK(!app.IsToolTipOpen(0));

    // 터치·펜 자리는 기억하지 않는다(마지막 마우스 자리 — 빈 자리 — 로 본다).
    PointerEvent touch{PointerEventType::Move, *labelPoint};
    touch.source = PointerSource::Touch;
    (void)app.RoutePointer(touch);
    CHECK(!bench.Press());
    CHECK(!app.IsToolTipOpen(0));

    // 수정키가 다르거나(Ctrl만·Alt만·Shift·Super 더함) 반복이면 지나간다.
    CHECK(bench.PressAt(KeyViewerShortcutPoint, {.alt = false}));
    CHECK(bench.PressAt(KeyViewerShortcutPoint, {.control = false}));
    CHECK(bench.PressAt(KeyViewerShortcutPoint, {.shift = true}));
    CHECK(bench.PressAt(KeyViewerShortcutPoint, {.super = true}));
    CHECK(bench.PressAt(KeyViewerShortcutPoint, {.repeat = true}));
    CHECK(!app.IsToolTipOpen(0));
    // 다른 키(J)는 Ctrl+Alt와 함께여도 지나간다.
    const uint32 otherBefore = bench.passedOtherKeys;
    CHECK(bench.Press({}, input::Key::J));
    CHECK(bench.passedOtherKeys == otherBefore + 1);
    CHECK(!app.IsToolTipOpen(0));

    // 포인터 위치를 모르는 사용자는 툴팁 없이 소비한다.
    const uint32 before = bench.passedKeys;
    REQUIRE(app.RouteKey(1, input::InputEvent::KeyDown(input::Key::LeftControl)));
    REQUIRE(app.RouteKey(1, input::InputEvent::KeyDown(input::Key::LeftAlt)));
    REQUIRE(app.RouteKey(1, input::InputEvent::KeyDown(input::Key::K)));
    CHECK(bench.passedKeys == before);
    CHECK(!app.IsToolTipOpen(1));
    REQUIRE(app.RouteKey(1, input::InputEvent::KeyUp(input::Key::K)));
    REQUIRE(app.RouteKey(1, input::InputEvent::KeyUp(input::Key::LeftAlt)));
    REQUIRE(app.RouteKey(1, input::InputEvent::KeyUp(input::Key::LeftControl)));

    // viewer를 버리면 전처리기가 떨어진다.
    viewer.Value().Reset();
    CHECK(bench.PressAt(KeyViewerShortcutPoint));
    CHECK(!app.IsToolTipOpen(0));
}

// Ctrl+Alt+Shift+K(7.10절 "LZ18c 구현 규칙"): 받을 쪽이 없으면 지나간다. 있으면 레이블의 Text와 창
// 문맥을 넘기고, 값 문구는 툴팁으로 알리고, 레이블이 없으면 부르지 않는다. 받을 쪽이 그 레이블을
// 없애도 된다.
TEST(TextKeyViewer_PicksTheTextUnderThePointer) {
    KeyViewerBench bench;
    REQUIRE(bench.Build());
    Application& app = bench.app;
    auto viewer = TextKeyViewer::Attach(app, bench.allocator, bench.shaper);
    REQUIRE(viewer);
    const Optional<Vec2> labelPoint = KeyViewerCenter(*bench.buttonLabel);
    REQUIRE(labelPoint);
    CHECK(bench.PressAt(*labelPoint, {.shift = true}));

    struct Picked {
        uint32 count = 0;
        Text text;
        TextContextSnapshot context;
        Box2<float> area;
        AnchorCanvas* clearFrom = nullptr;
        Element* clear = nullptr;
    } picked;
    viewer.Value()->SetOnTextPicked(TextKeyViewer::TextPickHandler::CreateLambda(
        [&picked](const Text& text, const TextContextSnapshot& context,
                  const Box2<float>& area) noexcept {
            ++picked.count;
            picked.area = area;
            if (picked.clearFrom != nullptr) {
                (void)picked.clearFrom->RemoveChild(*picked.clear);
            }

            picked.text = text.Clone();
            picked.context = context;
        }));
    CHECK(!bench.PressAt(*labelPoint, {.shift = true}));
    CHECK(picked.count == 1 && !app.IsToolTipOpen(0));
    CHECK(picked.context.Culture() == "de");
    CHECK(picked.area.ContainsStrictly(*labelPoint));
    CHECK(KeyViewerLines(bench.allocator, picked.text, picked.context).View() == KeyViewerSaveLine);

    // 툴팁은 번역 대상 문구에만 단축키를 알린다.
    CHECK(!bench.PressAt(*labelPoint));
    CHECK(bench.shaper->last.View().StartsWith(KeyViewerSaveLine));
    CHECK(bench.shaper->last.View().EndsWith("\nCtrl+Alt+Shift+K to translate"));
    CHECK(!bench.PressAt(KeyViewerValuePoint));
    CHECK(bench.shaper->last.View() == KeyViewerValueLine);

    // 값 문구와 빈 자리는 넘기지 않는다.
    REQUIRE(app.RoutePointer({PointerEventType::Move, KeyViewerEmptyPoint}));
    CHECK(!bench.PressAt(KeyViewerValuePoint, {.shift = true}));
    CHECK(app.IsToolTipOpen(0) && picked.count == 1);
    CHECK(!bench.PressAt(KeyViewerEmptyPoint, {.shift = true}));
    CHECK(!app.IsToolTipOpen(0) && picked.count == 1);
    CHECK(bench.PressAt(*labelPoint, {.shift = true, .super = true}));
    CHECK(bench.PressAt(*labelPoint, {.shift = true, .repeat = true}));
    CHECK(picked.count == 1);

    // 받을 쪽이 화면을 바꿔도 넘긴 문구는 산다.
    picked.clearFrom = bench.root.Get();
    picked.clear = bench.upper.Get();
    bench.upper.Reset();
    CHECK(!bench.PressAt(KeyViewerOverlapPoint, {.shift = true}));
    CHECK(picked.count == 2);
    CHECK(KeyViewerLines(bench.allocator, picked.text, picked.context).View() ==
          KeyViewerUpperLine);
    REQUIRE(bench.Step());

    // 떼면 다시 지나간다.
    viewer.Value()->SetOnTextPicked({});
    CHECK(bench.PressAt(*labelPoint, {.shift = true}));
}

// 루트가 팝업 호스트가 아니면(AnchorCanvas) 툴팁이 루트를 임시 호스트로 감싼다. 그래도 빈 자리는
// 내용 루트(GetContentRoot)로 판정해 아무것도 고르지 않는다(창에 묶인 레이블이 하나뿐이어도).
TEST(TextKeyViewer_WrappedRootKeepsTheEmptyArea) {
    SystemAllocator allocator;
    SwitchingTextContextProvider provider(allocator);
    provider.Set(MakeTestTextContext("de", Span<const CatalogEntry>()));
    Application app(allocator);
    auto shaper = SharedPtr<KeyViewerShaper>::TryMake(allocator, allocator);
    auto root = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
    auto only = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    auto placed = SharedPtr<Frame>::TryMake(allocator, allocator);
    REQUIRE(shaper && root && only && placed);
    REQUIRE(only.Value()->BindText(Loc("KeyViewer.Only", "Only"), shaper.Value(),
                                   FontStyle{.size = KeyViewerTextSize}));
    REQUIRE(root.Value()->TryAddSlot(only.Value(),
                                     {.offset = KeyViewerButtonSlot, .alignment = {0, 0}}));
    placed.Value()->SetDesiredSize(KeyViewerTipSize);
    app.SetTextContextProvider(&provider);
    app.SetRoot(root.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root(KeyViewerWindow, {}), 1));
    auto viewer = TextKeyViewer::Attach(app, allocator, shaper.Value());
    REQUIRE(viewer);
    CHECK(app.GetContentRoot() == root.Value().Get());

    // 빈 자리에 툴팁을 열어 루트를 감싼다(같은 자리 이동으로는 닫히지 않는다).
    REQUIRE(app.RoutePointer({PointerEventType::Move, KeyViewerEmptyPoint}));
    REQUIRE(app.ShowToolTipAt(0, placed.Value(), KeyViewerEmptyPoint));
    REQUIRE(app.UpdatePaintCache(Geometry::Root(KeyViewerWindow, {}), 1));
    REQUIRE(app.RoutePointer({PointerEventType::Move, KeyViewerEmptyPoint}));
    CHECK(app.GetRoot().Get() != root.Value().Get());
    CHECK(app.GetContentRoot() == root.Value().Get());
    REQUIRE(shaper.Value()->last.TryAssign(""));

    // 같은 자리에서 단축키: 고를 레이블이 없어 앞 툴팁이 그대로다.
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl)));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftAlt)));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::K)));
    CHECK(shaper.Value()->last.View().IsEmpty());
    CHECK(app.IsToolTipOpen(0));
    CHECK(placed.Value()->Parent() != nullptr);
}

} // namespace text_key_viewer_tests_file

} // namespace rocks::ui
