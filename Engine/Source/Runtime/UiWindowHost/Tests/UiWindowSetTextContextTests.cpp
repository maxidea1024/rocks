#include "../../TextLayoutBackend/Tests/TextLibrariesTestSupport.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <Localization/CultureTag.h>
#include <Localization/Catalog.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Window/WindowTitleBar.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextKeyViewer.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiRender/VectorImageAtlas.h>
#include <TextLayout/FontFaceData.h>
#include <TextLayoutBackend/TextLayoutBackend.h>
#include <UiWindowHost/Text/FontText.h>
#include <UiWindowHost/Text/FontTextShaper.h>
#include <UiWindowHost/Window/UiWindowSet.h>

// 창 집합의 해석 문맥 공급자다(Docs/Design/Localization 9.2a절): 건 공급자가 지금 창과 나중에
// 더한 창의 Application에 걸리고, 문맥이 바뀌면 다음 Step에서 창마다 묶인 레이블이 다시 풀린다.
// 창 제목(9.2b절 LZ2b5)도 OS 제목·제목 막대·모달 창이 언어 전환을 따른다. 글꼴 언어는 공급자
// 문맥 언어를 따른다(9.3절 LZ3f1). OS 창 대신 가짜 창을 쓴다.

namespace rocks::ui {

namespace window_text_context_tests_file {

namespace {

constexpr uint32 TextFakeWidth = 320;
constexpr uint32 TextFakeHeight = 200;
constexpr TextId GreetingId{0x4C5A3241554957ULL, 1};
constexpr uint64 GreetingRevision = 2;
constexpr char GreetingSource[] = "Hello";
constexpr char GreetingGerman[] = "Hallo";
// 창 닫기 단추 툴팁의 독일어 번역이다(키는 WindowTitleBar.cpp의 CloseToolTip과 같다).
constexpr char CloseToolTipGerman[] = "Schliessen";
constexpr float ClusterAdvance = 8.0f;
// 영역 가운데를 구하는 비율이다.
constexpr float HalfSpan = 0.5f;
// 직접 그린 제목 막대가 그리는 창 버튼·앱 아이콘 경로다(UiCore/Styles/CoreIcons.h와 같다). 시험
// atlas에는 이 경로에 작은 사각형을 등록한다(엔진 아이콘 폴더에 기대지 않는다).
constexpr StringView TitleBarIconPaths[] = {
    "CoreWidgets/Window/Minimize",       "CoreWidgets/Window/Maximize",
    "CoreWidgets/Window/Restore",        "CoreWidgets/Window/Close",
    "CoreWidgets/Window/ExitFullscreen", "Common/RocksLogo"};
constexpr StringView TitleBarIconSvg =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"16\" height=\"16\" viewBox=\"0 0 16 16\">"
    "<rect x=\"0\" y=\"0\" width=\"16\" height=\"16\" fill=\"#FFFFFF\"/></svg>";

// 받은 OS 제목과 횟수를 남기는 가짜 창이다.
class FakeTextWindow final : public platform::Window {
public:
    explicit FakeTextWindow(Allocator& allocator,
                            platform::WindowFrame frame = platform::WindowFrame::System) noexcept
        : title(allocator), frame_(frame) {
    }

    void TakeEvents(input::InputQueue&) noexcept override {
    }

    bool IsCloseRequested() const noexcept override {
        return closeRequested;
    }

    void ClearCloseRequest() noexcept override {
        closeRequested = false;
        ++closeClears;
    }

    uint32 Width() const noexcept override {
        return TextFakeWidth;
    }

    uint32 Height() const noexcept override {
        return TextFakeHeight;
    }

    bool ConsumeResize(uint32&, uint32&) noexcept override {
        return false;
    }

    bool HasFocus() const noexcept override {
        return true;
    }

    bool IsMinimized() const noexcept override {
        return minimized;
    }

    platform::WindowFrame Frame() const noexcept override {
        return frame_;
    }

    platform::NativeWindowHandle NativeHandle() const noexcept override {
        return {};
    }

    Result<void> SetTitle(StringView value) noexcept override {
        ++titleSets;
        if (titleError != ErrorCode::None) {
            return Result<void>::Failure(titleError);
        }

        return title.TryAssign(value);
    }

    Result<void> SetOsFileDropHandler(OsFileDropHandler&&) noexcept override {
        return Result<void>::Success();
    }

    Result<void> SetOsFileDragHandler(OsFileDragHandler&&) noexcept override {
        return Result<void>::Success();
    }

    bool ConsumeRepaint() noexcept override {
        return osRepaint;
    }

    String title;
    int32 titleSets = 0;
    // OS가 매 Step 다시 그리기를 요청하는지다(기본 platform::Window와 같다). 거짓이면 바뀐 것이
    // 없는 Step은 그리지 않는다(거리장 반영 다시 그리기 시험).
    bool osRepaint = true;
    bool minimized = false;
    // 닫기 요청(시험이 켠다)과 그것을 지운 횟수다(33.15절 닫기 guard).
    bool closeRequested = false;
    int32 closeClears = 0;
    // None이 아니면 SetTitle이 이 오류로 실패한다(제목은 그대로).
    ErrorCode titleError = ErrorCode::None;

private:
    platform::WindowFrame frame_;
};

// 코드 포인트마다 ClusterAdvance 폭 클러스터 하나로 셰이핑한다.
class FixedShaper final : public TextShaper {
public:
    explicit FixedShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> Shape(TextLabel& label, const Text& text, float size) noexcept override {
        TextPersistentView view;
        auto got = text.TryGetPersistentForm(view);
        if (!got) {
            return got;
        }

        return ShapeView(label, view.source, size);
    }

    Result<void> ShapeStyled(TextLabel& label, StringView resolved,
                             const FontStyle& style) noexcept override {
        ++styledShapes;
        return ShapeView(label, resolved, style.size);
    }

    // 글꼴을 주면 그 글꼴 언어 세대를 따른다(FontTextShaper와 같다 — Localization 9.3절 LZ3f1).
    uint64 ShapingGeneration() const noexcept override {
        return font != nullptr ? font->ShapingGeneration() : 0;
    }

    const FontText* font = nullptr;
    uint32 styledShapes = 0;

private:
    Result<void> ShapeView(TextLabel& label, StringView source, float size) noexcept {
        Array<text::TextCluster> clusters(allocator_);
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

            auto added =
                clusters.TryPushBack({.byteEnd = offset.Value(), .advance = ClusterAdvance});
            if (!added) {
                return added;
            }
        }

        return label.SetShapedText(source, clusters.View(), {}, size, false);
    }

    Allocator& allocator_;
};

// 시험이 문맥을 바꿔 끼우는 공급자다.
class SwitchingProvider final : public TextContextProvider {
public:
    explicit SwitchingProvider(Allocator& allocator) noexcept
        : changed_(allocator), current_(TextContextSnapshot::Source()) {
    }

    void Set(const TextContextSnapshot& context) noexcept {
        current_ = context;
    }

    TextContextSnapshot Acquire() const noexcept override {
        return current_;
    }

    MulticastDelegate<void(uint64)>& OnTextRevisionChanged() noexcept override {
        return changed_;
    }

private:
    MulticastDelegate<void(uint64)> changed_;
    TextContextSnapshot current_;
};

Text Greeting() noexcept {
    auto text = Text::Localized(GreetingId, GreetingRevision, GreetingSource);
    if (!text) {
        platform::Fatal("The test greeting text could not be created");
    }

    return Move(text.Value());
}

TextContextSnapshot GermanContext() noexcept {
    // 창 닫기 단추 툴팁 문구(공용 Close)의 id·revision이다.
    const Text close = CommonText::Close;
    TextPersistentView closeView;
    if (!close.TryGetPersistentForm(closeView)) {
        platform::Fatal("The test close tool tip text could not be read");
    }

    const CatalogEntry entries[] = {{GreetingId, GreetingRevision, GreetingGerman},
                                    {closeView.id, closeView.sourceRevision, CloseToolTipGerman}};
    auto catalog = CatalogSnapshot::Create("de", 1, Span<const CatalogEntry>(entries));
    if (!catalog) {
        platform::Fatal("The test German catalog could not be created");
    }

    auto context = TextContextSnapshot::Create(CultureTag::Parse(catalog.Value().Culture()).Value(),
                                               Span<const CatalogSnapshot>(&catalog.Value(), 1));
    if (!context) {
        platform::Fatal("The test German context could not be created");
    }

    return Move(context.Value());
}

// element 아래(자신 포함)에 글자가 text인 TextLabel이 있는지다.
bool ContainsLabelText(Element& element, StringView text) noexcept {
    if (const TextLabel* label = ElementCast<TextLabel>(&element);
        label && label->GetText() == text) {
        return true;
    }

    for (usize i = 0; i < element.ChildCount(); ++i) {
        if (ContainsLabelText(*element.ChildAt(i), text)) {
            return true;
        }
    }

    return false;
}

// element 아래(자신 포함) TextLabel 수다.
usize CountLabels(Element& element) noexcept {
    usize count = ElementCast<TextLabel>(&element) != nullptr ? 1 : 0;
    for (usize i = 0; i < element.ChildCount(); ++i) {
        count += CountLabels(*element.ChildAt(i));
    }

    return count;
}

// element 아래(자신 포함) 첫 제목 막대다(없으면 null).
WindowTitleBar* FindTitleBar(Element& element) noexcept {
    if (WindowTitleBar* bar = ElementCast<WindowTitleBar>(&element)) {
        return bar;
    }

    for (usize i = 0; i < element.ChildCount(); ++i) {
        if (WindowTitleBar* found = FindTitleBar(*element.ChildAt(i))) {
            return found;
        }
    }

    return nullptr;
}

// element 아래(자신 포함) 첫 TextLabel이다(없으면 null).
TextLabel* FindLabel(Element& element) noexcept {
    if (TextLabel* label = ElementCast<TextLabel>(&element)) {
        return label;
    }

    for (usize i = 0; i < element.ChildCount(); ++i) {
        if (TextLabel* found = FindLabel(*element.ChildAt(i))) {
            return found;
        }
    }

    return nullptr;
}

// 창 Application에서 label 가운데에 마우스를 두고 Ctrl+Alt+K(shift면 Shift도)를 누른다. K가
// 소비됐으면 참이다.
bool PressKeyViewerOver(Application& app, const TextLabel& label, bool shift) noexcept {
    auto bounds = label.GetGeometry().WindowBounds();
    if (!bounds) {
        return false;
    }

    const Vec2 center = (bounds.Value().min + bounds.Value().max) * HalfSpan;
    if (!app.RoutePointer({PointerEventType::Move, center})) {
        return false;
    }

    (void)app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl));
    (void)app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftAlt));
    if (shift) {
        (void)app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift));
    }

    auto pressed = app.RouteKey(0, input::InputEvent::KeyDown(input::Key::K));
    (void)app.RouteKey(0, input::InputEvent::KeyUp(input::Key::K));
    if (shift) {
        (void)app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftShift));
    }

    (void)app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftAlt));
    (void)app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl));
    return pressed && pressed.Value();
}

// 직접 그린 제목 막대의 아이콘을 atlas에 등록한다.
bool RegisterTitleBarIcons(VectorImageAtlas& icons) noexcept {
    for (const StringView path : TitleBarIconPaths) {
        if (!icons.Register(path, {reinterpret_cast<const uint8*>(TitleBarIconSvg.Data()),
                                   TitleBarIconSvg.ByteCount()})) {
            return false;
        }
    }

    return true;
}

constexpr const char* DistanceFieldFontPath =
    "Engine/Source/ThirdParty/TestFontRoboto/roboto-3-classic-v3.016/hinted/static/"
    "Roboto-Regular.ttf";
// 거리장 견본 레이블 크기다(24 pt = 96 DPI 32 px).
constexpr float DistanceFieldLabelSize = 24.0f;

// font를 거리장 설정을 켠 Roboto Regular 하나로 준비하고 정책을 Msdf로 둔다.
bool InitializeDistanceFieldFont(Allocator& allocator, FontText& font) noexcept {
    if (!textlayouttest::EnsureTextLibraries()) {
        return false;
    }

    auto backend = text::CreateTextBackend({.allocator = &allocator});
    Array<uint8> bytes(allocator);
    if (!backend || !textlayouttest::ReadTestFile(DistanceFieldFontPath, bytes)) {
        return false;
    }

    auto data =
        text::FontFaceData::TryCreate(allocator, Span<const uint8>(bytes.Data(), bytes.Size()));
    if (!data) {
        return false;
    }

    text::FontDistanceFieldSettings settings;
    settings.enabled = true;
    const text::CompositeTypefaceEntry regular[] = {
        {.name = "Regular", .face = {.data = Move(data.Value()), .distanceField = settings}}};
    if (!font.Initialize(Move(backend.Value()), {.defaultTypeface = regular})) {
        return false;
    }

    text::FontRasterPolicy policy;
    policy.mode = text::FontRasterMode::Msdf;
    font.SetRasterPolicy(policy);
    return true;
}

// 제목 레이블을 묶어 만드는 창 집합 factory다(제품과 같은 MakeStyledLabel 경로).
UiWindowSet::TitleFactory BoundTitles(Allocator& allocator,
                                      const SharedPtr<TextShaper>& shaper) noexcept {
    return UiWindowSet::TitleFactory::CreateLambda(
        [&allocator, shaper](const Text& text, const FontStyle& style) noexcept {
            return MakeStyledLabel(allocator, shaper, text, style);
        });
}

} // namespace

TEST(UiWindowHost_TextContextProviderReachesEveryWindow) {
    SystemAllocator allocator;
    // 공급자는 창 집합보다 오래 산다(먼저 선언).
    SwitchingProvider provider(allocator);
    provider.Set(GermanContext());
    NullUiRenderer renderer(allocator);
    VectorImageAtlas icons(allocator, renderer);
    UiWindowSet windows(allocator, renderer, {}, icons, {});
    auto shaper = SharedPtr<FixedShaper>::TryMake(allocator, allocator);
    auto first = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    auto second = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    auto firstNative = UniquePtr<FakeTextWindow>::TryMake(allocator, allocator);
    auto secondNative = UniquePtr<FakeTextWindow>::TryMake(allocator, allocator);
    REQUIRE(shaper && first && second && firstNative && secondNative);
    REQUIRE(first.Value()->BindText(Greeting(), shaper.Value(), FontStyle{}));
    REQUIRE(second.Value()->BindText(Greeting(), shaper.Value(), FontStyle{}));

    // 이미 있는 창에 건다.
    auto firstWindow = windows.Add(UniquePtr<platform::Window>(Move(firstNative.Value())),
                                   first.Value(), Invariant("First"));
    REQUIRE(firstWindow);
    windows.SetTextContextProvider(&provider);
    REQUIRE(windows.Step());
    CHECK(first.Value()->GetText() == StringView(GreetingGerman));

    // 나중에 더한 창도 같은 공급자를 받는다.
    auto secondWindow = windows.Add(UniquePtr<platform::Window>(Move(secondNative.Value())),
                                    second.Value(), Invariant("Second"));
    REQUIRE(secondWindow);
    REQUIRE(windows.Step());
    CHECK(second.Value()->GetText() == StringView(GreetingGerman));

    // 언어 전환은 다음 Step에서 두 창에 다 닿는다.
    provider.Set(TextContextSnapshot::Source());
    REQUIRE(windows.Step());
    CHECK(first.Value()->GetText() == StringView(GreetingSource));
    CHECK(second.Value()->GetText() == StringView(GreetingSource));
}

TEST(UiWindowHost_WindowTitleFollowsTheHostLanguage) {
    SystemAllocator allocator;
    SwitchingProvider provider(allocator);
    NullUiRenderer renderer(allocator);
    VectorImageAtlas icons(allocator, renderer);
    auto shaper = SharedPtr<FixedShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    UiWindowSet windows(allocator, renderer, {}, icons, BoundTitles(allocator, shaper.Value()));
    windows.SetTextContextProvider(&provider);
    auto content = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto native =
        UniquePtr<FakeTextWindow>::TryMake(allocator, allocator, platform::WindowFrame::Custom);
    REQUIRE(content && native && RegisterTitleBarIcons(icons));
    FakeTextWindow& fake = *native.Value();
    auto added =
        windows.Add(UniquePtr<platform::Window>(Move(native.Value())), content.Value(), Greeting());
    REQUIRE(added);
    CHECK(added.Value()->Title().IsIdentical(Greeting()));

    // 첫 Step이 OS 제목을 그 창의 언어로 넘기고, 직접 그린 제목 막대에도 같은 글자가 있다.
    REQUIRE(windows.Step());
    CHECK(fake.title.View() == StringView(GreetingSource));
    CHECK(fake.titleSets == 1);
    Element& root = *added.Value()->App().GetRoot();
    CHECK(ContainsLabelText(root, GreetingSource));
    // 같은 revision이면 다시 넘기지 않는다.
    REQUIRE(windows.Step());
    CHECK(fake.titleSets == 1);

    // 언어를 바꾸면 OS 제목과 제목 막대 레이블이 함께 바뀐다.
    provider.Set(GermanContext());
    REQUIRE(windows.Step());
    CHECK(fake.title.View() == StringView(GreetingGerman));
    CHECK(fake.titleSets == 2);
    CHECK(ContainsLabelText(root, GreetingGerman));
    CHECK(!ContainsLabelText(root, GreetingSource));
    // 창 단추 툴팁도 묶인 레이블이다(열 때 만든다 — 그 언어로 다시 풀린다).
    WindowTitleBar* bar = FindTitleBar(root);
    REQUIRE(bar != nullptr);
    auto tip = bar->ControlButton(WindowButtonRole::Close)->MakeToolTip();
    REQUIRE(tip && tip.Value());
    TextLabel* tipLabel = FindLabel(*tip.Value());
    REQUIRE(tipLabel != nullptr);
    REQUIRE(tipLabel->RefreshText(GermanContext()));
    CHECK(tipLabel->GetText() == StringView(CloseToolTipGerman));

    // 최소화한 창도 OS 제목을 맞춘다(작업 표시줄 제목 — 배치는 건너뛴다).
    fake.minimized = true;
    provider.Set(TextContextSnapshot::Source());
    REQUIRE(windows.Step());
    CHECK(fake.title.View() == StringView(GreetingSource));
    CHECK(fake.titleSets == 3);
    // 다시 보이면 제목 막대 레이블도 원문이다.
    fake.minimized = false;
    REQUIRE(windows.Step());
    CHECK(fake.titleSets == 3);
    CHECK(ContainsLabelText(root, GreetingSource));
}

TEST(UiWindowHost_InvalidWindowTitleLeavesTheOsTitle) {
    SystemAllocator allocator;
    SwitchingProvider provider(allocator);
    NullUiRenderer renderer(allocator);
    VectorImageAtlas icons(allocator, renderer);
    auto shaper = SharedPtr<FixedShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    UiWindowSet windows(allocator, renderer, {}, icons, BoundTitles(allocator, shaper.Value()));
    windows.SetTextContextProvider(&provider);
    auto content = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto native =
        UniquePtr<FakeTextWindow>::TryMake(allocator, allocator, platform::WindowFrame::Custom);
    REQUIRE(content && native && RegisterTitleBarIcons(icons));
    FakeTextWindow& fake = *native.Value();
    auto added =
        windows.Add(UniquePtr<platform::Window>(Move(native.Value())), content.Value(), Text());
    REQUIRE(added);
    REQUIRE(windows.Step());
    provider.Set(GermanContext());
    REQUIRE(windows.Step());
    // 무효 제목은 OS 제목을 건드리지 않고 제목 막대에도 제목 레이블이 없다(내용과 창 단추에는
    // 레이블이 없다).
    CHECK(fake.titleSets == 0);
    Element& root = *added.Value()->App().GetRoot();
    CHECK(FindTitleBar(root) != nullptr);
    CHECK(CountLabels(root) == 0);
}

TEST(UiWindowHost_WindowTitleFailureRetriesOnTheNextLanguage) {
    SystemAllocator allocator;
    SwitchingProvider provider(allocator);
    NullUiRenderer renderer(allocator);
    VectorImageAtlas icons(allocator, renderer);
    UiWindowSet windows(allocator, renderer, {}, icons, {});
    windows.SetTextContextProvider(&provider);
    auto firstContent = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto secondContent = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto failing = UniquePtr<FakeTextWindow>::TryMake(allocator, allocator);
    auto unsupported = UniquePtr<FakeTextWindow>::TryMake(allocator, allocator);
    REQUIRE(firstContent && secondContent && failing && unsupported);
    FakeTextWindow& failingFake = *failing.Value();
    FakeTextWindow& unsupportedFake = *unsupported.Value();
    failingFake.titleError = ErrorCode::DependencyFailed;
    unsupportedFake.titleError = ErrorCode::Unsupported;
    REQUIRE(windows.Add(UniquePtr<platform::Window>(Move(failing.Value())), firstContent.Value(),
                        Greeting()));
    REQUIRE(windows.Add(UniquePtr<platform::Window>(Move(unsupported.Value())),
                        secondContent.Value(), Greeting()));

    // OS 실패는 Error 로그만 남기고 Step은 이어진다. 같은 revision으로는 다시 넘기지 않는다.
    REQUIRE(windows.Step());
    REQUIRE(windows.Step());
    CHECK(failingFake.titleSets == 1 && failingFake.title.IsEmpty());
    CHECK(unsupportedFake.titleSets == 1);

    // 다음 언어 전환에 다시 넘긴다. OS 제목이 없는 플랫폼(Unsupported)은 다시 넘기지 않는다.
    failingFake.titleError = ErrorCode::None;
    provider.Set(GermanContext());
    REQUIRE(windows.Step());
    CHECK(failingFake.titleSets == 2);
    CHECK(failingFake.title.View() == StringView(GreetingGerman));
    CHECK(unsupportedFake.titleSets == 1);
}

// 글꼴 언어는 창 묶음 공급자의 문맥 언어를 따른다(9.3절 LZ3f1): 글꼴을 걸 때 맞추고, 언어가 바뀌면
// 다음 Step에서 바뀌며 세대가 오른다. 같은 언어 재게시는 세대 그대로다. Initialize 전의 FontText도
// 언어를 기억한다(글꼴 backend 없이 시험한다).
TEST(UiWindowHost_FontCultureFollowsTheProviderLanguage) {
    SystemAllocator allocator;
    // 공급자와 글꼴은 창 집합보다 오래 산다(먼저 선언).
    SwitchingProvider provider(allocator);
    SwitchingProvider separate(allocator);
    NullUiRenderer renderer(allocator);
    FontText font(allocator, renderer);
    VectorImageAtlas icons(allocator, renderer);
    UiWindowSet windows(allocator, renderer, {}, icons, {});
    CHECK(font.Culture().IsEmpty());
    CHECK(font.ShapingGeneration() == 0);

    windows.SetTextContextProvider(&provider);
    windows.SetFontText(&font);
    CHECK(font.Culture() == SourceTextCulture);
    CHECK(font.ShapingGeneration() == 1);

    // 주 창은 번역 없는 문구, 둘째 창은 따로 건 공급자(언어가 바뀌지 않는다)의 번역 없는 문구다.
    auto shaper = SharedPtr<FixedShaper>::TryMake(allocator, allocator);
    auto main = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    auto other = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    auto mainNative = UniquePtr<FakeTextWindow>::TryMake(allocator, allocator);
    auto otherNative = UniquePtr<FakeTextWindow>::TryMake(allocator, allocator);
    REQUIRE(shaper && main && other && mainNative && otherNative);
    shaper.Value()->font = &font;
    REQUIRE(main.Value()->BindText(Invariant("Plain"), shaper.Value(), FontStyle{}));
    REQUIRE(other.Value()->BindText(Invariant("Other"), shaper.Value(), FontStyle{}));
    auto mainWindow = windows.Add(UniquePtr<platform::Window>(Move(mainNative.Value())),
                                  main.Value(), Invariant("Main"));
    auto otherWindow = windows.Add(UniquePtr<platform::Window>(Move(otherNative.Value())),
                                   other.Value(), Invariant("Other"));
    REQUIRE(mainWindow && otherWindow);
    otherWindow.Value()->App().SetTextContextProvider(&separate);
    REQUIRE(windows.Step());
    CHECK(font.ShapingGeneration() == 1);
    const uint32 settled = shaper.Value()->styledShapes;
    REQUIRE(windows.Step());
    CHECK(shaper.Value()->styledShapes == settled);

    // 언어 전환은 다음 Step의 배치 전에 글꼴에 닿고, 글자가 같은 레이블도 새 글꼴로 다시
    // 셰이핑한다. 문맥이 그대로인 둘째 창도 다시 셰이핑한다(글꼴은 묶음에 하나다).
    provider.Set(GermanContext());
    REQUIRE(windows.Step());
    CHECK(font.Culture() == StringView("de"));
    CHECK(font.ShapingGeneration() == 2);
    CHECK(main.Value()->GetText() == StringView("Plain"));
    CHECK(other.Value()->GetText() == StringView("Other"));
    CHECK(shaper.Value()->styledShapes == settled + 2);

    // 같은 언어의 재게시는 글꼴을 바꾸지 않고 같은 글자를 다시 셰이핑하지 않는다.
    provider.Set(GermanContext());
    REQUIRE(windows.Step());
    CHECK(font.ShapingGeneration() == 2);
    CHECK(shaper.Value()->styledShapes == settled + 2);

    // FontText 자체: 같은 언어는 아무것도 하지 않고, 다른 언어는 세대를 올린다.
    REQUIRE(font.SetCulture("de"));
    CHECK(font.ShapingGeneration() == 2);
    REQUIRE(font.SetCulture("ja"));
    CHECK(font.Culture() == StringView("ja"));
    CHECK(font.ShapingGeneration() == 3);
    windows.SetFontText(nullptr);
}

// 글꼴 래스터 정책은 창 묶음의 정책 공급자를 따른다(Docs/Design/UiToolkit 49.2절 UO1b1): 공급자를
// 걸 때와 창마다 그리기 앞에서 맞추고, 바뀌면 세대가 올라 모든 창이 다시 셰이핑한다. 같은 정책은
// 세대 그대로다. 공급자가 없으면 정책을 바꾸지 않는다.
TEST(UiWindowHost_FontRasterPolicyFollowsTheSource) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    FontText font(allocator, renderer);
    VectorImageAtlas icons(allocator, renderer);
    UiWindowSet windows(allocator, renderer, {}, icons, {});
    windows.SetFontText(&font);
    const uint64 start = font.ShapingGeneration();
    CHECK((font.RasterPolicy() == text::FontRasterPolicy{}));

    auto shaper = SharedPtr<FixedShaper>::TryMake(allocator, allocator);
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    auto native = UniquePtr<FakeTextWindow>::TryMake(allocator, allocator);
    REQUIRE(shaper && label && native);
    shaper.Value()->font = &font;
    REQUIRE(label.Value()->BindText(Invariant("Plain"), shaper.Value(), FontStyle{}));
    auto window = windows.Add(UniquePtr<platform::Window>(Move(native.Value())), label.Value(),
                              Invariant("Main"));
    REQUIRE(window);
    REQUIRE(windows.Step());
    const uint32 settled = shaper.Value()->styledShapes;
    CHECK(font.ShapingGeneration() == start);

    // 공급자를 걸면 바로 맞춘다(기본과 같은 정책이면 세대 그대로다).
    text::FontRasterPolicy policy;
    windows.SetFontRasterPolicySource(
        Delegate<text::FontRasterPolicy()>::CreateLambda([&policy]() noexcept { return policy; }));
    CHECK(font.ShapingGeneration() == start);

    // 모드가 바뀌면 다음 Step의 그리기 앞에서 세대가 오르고 레이블이 다시 셰이핑한다.
    policy.mode = text::FontRasterMode::Msdf;
    REQUIRE(windows.Step());
    CHECK(font.RasterPolicy().mode == text::FontRasterMode::Msdf);
    CHECK(font.ShapingGeneration() == start + 1);
    CHECK(shaper.Value()->styledShapes == settled + 1);

    // 같은 정책은 아무것도 하지 않는다.
    REQUIRE(windows.Step());
    CHECK(font.ShapingGeneration() == start + 1);
    CHECK(shaper.Value()->styledShapes == settled + 1);

    // 등급·켜기도 정책이다.
    policy.level = text::HighFontDistanceFieldLevel;
    REQUIRE(windows.Step());
    CHECK(font.ShapingGeneration() == start + 2);
    policy.enabled = false;
    REQUIRE(windows.Step());
    CHECK(font.ShapingGeneration() == start + 3);
    CHECK(!font.RasterPolicy().enabled);

    // 꺼진 정책끼리는 모드가 달라도 다시 셰이핑하지 않는다(모든 face가 비트맵이다).
    policy.mode = text::FontRasterMode::Sdf;
    REQUIRE(windows.Step());
    CHECK(font.ShapingGeneration() == start + 3);
    CHECK(font.RasterPolicy().mode == text::FontRasterMode::Sdf);

    // 공급자를 떼면 마지막 정책을 그대로 둔다.
    windows.SetFontRasterPolicySource({});
    policy.enabled = true;
    REQUIRE(windows.Step());
    CHECK(font.ShapingGeneration() == start + 3);
    CHECK(!font.RasterPolicy().enabled);

    // 한글 줄바꿈 공급자도 같은 규칙이다: 기본과 같으면 그대로, 바뀌면 다음 Step에 다시 셰이핑한다.
    const uint32 shaped = shaper.Value()->styledShapes;
    text::HangulWrapping wrapping = text::HangulWrapping::Word;
    windows.SetHangulWrappingSource(Delegate<text::HangulWrapping()>::CreateLambda(
        [&wrapping]() noexcept { return wrapping; }));
    CHECK(font.ShapingGeneration() == start + 3);
    wrapping = text::HangulWrapping::Syllable;
    REQUIRE(windows.Step());
    CHECK(font.HangulWrappingMethod() == text::HangulWrapping::Syllable);
    CHECK(font.ShapingGeneration() == start + 4);
    CHECK(shaper.Value()->styledShapes == shaped + 1);
    windows.SetFontText(nullptr);
}

TEST(UiWindowHost_ModalWindowTitleFollowsTheHostLanguage) {
    SystemAllocator allocator;
    SwitchingProvider provider(allocator);
    provider.Set(GermanContext());
    NullUiRenderer renderer(allocator);
    VectorImageAtlas icons(allocator, renderer);
    auto shaper = SharedPtr<FixedShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    UiWindowSet windows(allocator, renderer, {}, icons, BoundTitles(allocator, shaper.Value()));
    windows.SetTextContextProvider(&provider);
    // 모달 창 공장은 가짜 창을 만들고 만들 때의 제목을 남긴다.
    String createdTitle(allocator);
    FakeTextWindow* modalFake = nullptr;
    windows.SetWindowFactory(UiWindowSet::WindowFactory::CreateLambda(
        [&allocator, &createdTitle, &modalFake](
            const platform::WindowDesc& desc) noexcept -> Result<UniquePtr<platform::Window>> {
            auto window = UniquePtr<FakeTextWindow>::TryMake(allocator, allocator, desc.frame);
            if (!window) {
                return Result<UniquePtr<platform::Window>>::Failure(window.Error());
            }

            if (auto copied = createdTitle.TryAssign(desc.title); !copied) {
                return Result<UniquePtr<platform::Window>>::Failure(copied.Error());
            }

            modalFake = window.Value().Get();
            return Result<UniquePtr<platform::Window>>::Success(
                UniquePtr<platform::Window>(Move(window.Value())));
        }));
    auto ownerContent = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto modalContent = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto native = UniquePtr<FakeTextWindow>::TryMake(allocator, allocator);
    REQUIRE(ownerContent && modalContent && native);
    FakeTextWindow& ownerFake = *native.Value();
    auto owner = windows.Add(UniquePtr<platform::Window>(Move(native.Value())),
                             ownerContent.Value(), Invariant("Owner"));
    REQUIRE(owner);
    REQUIRE(windows.Step());
    CHECK(ownerFake.titleSets == 1);

    // OS 창은 owner 창의 언어로 푼 제목으로 만들고, 첫 Step은 같은 글자를 다시 넘기지 않는다.
    auto opened = windows.AddModalWindow({.title = Greeting(), .size = {160, 100}},
                                         modalContent.Value(), *owner.Value());
    REQUIRE(opened && modalFake != nullptr);
    CHECK(createdTitle.View() == StringView(GreetingGerman));
    REQUIRE(windows.Step());
    CHECK(modalFake->titleSets == 0);

    // 열린 뒤 언어가 바뀌면 모달 창 제목도 다시 푼다. 번역하지 않는 owner 제목은 같은 글자라 다시
    // 넘기지 않는다.
    provider.Set(TextContextSnapshot::Source());
    REQUIRE(windows.Step());
    CHECK(modalFake->titleSets == 1);
    CHECK(modalFake->title.View() == StringView(GreetingSource));
    CHECK(ownerFake.titleSets == 1);
}

// SetTitle(33.15절 1): 제목 막대 레이블은 바로, OS 제목은 다음 Step에 바뀐다. 무효 Text는 막대
// 제목을 비우고 OS 제목을 건드리지 않는다. 다른 집합의 창은 NotFound다.
TEST(UiWindowHost_SetTitleReplacesTheWindowTitle) {
    SystemAllocator allocator;
    SwitchingProvider provider(allocator);
    NullUiRenderer renderer(allocator);
    VectorImageAtlas icons(allocator, renderer);
    auto shaper = SharedPtr<FixedShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    UiWindowSet windows(allocator, renderer, {}, icons, BoundTitles(allocator, shaper.Value()));
    windows.SetTextContextProvider(&provider);
    auto content = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto native =
        UniquePtr<FakeTextWindow>::TryMake(allocator, allocator, platform::WindowFrame::Custom);
    REQUIRE(content && native && RegisterTitleBarIcons(icons));
    FakeTextWindow& fake = *native.Value();
    auto added = windows.Add(UniquePtr<platform::Window>(Move(native.Value())), content.Value(),
                             Invariant("First"));
    REQUIRE(added);
    REQUIRE(windows.Step());
    CHECK(fake.title.View() == "First" && fake.titleSets == 1);
    Element& root = *added.Value()->App().GetRoot();

    REQUIRE(windows.SetTitle(*added.Value(), Invariant("Second")));
    CHECK(added.Value()->Title().IsIdentical(Invariant("Second")));
    CHECK(ContainsLabelText(root, "Second") && !ContainsLabelText(root, "First"));
    REQUIRE(windows.Step());
    CHECK(fake.title.View() == "Second" && fake.titleSets == 2);

    // 무효 제목: 막대 제목이 비고 OS 제목은 그대로다.
    REQUIRE(windows.SetTitle(*added.Value(), Text()));
    CHECK(CountLabels(root) == 0);
    REQUIRE(windows.Step());
    CHECK(fake.title.View() == "Second" && fake.titleSets == 2);

    // 다른 집합의 창이다.
    UiWindowSet others(allocator, renderer, {}, icons, {});
    others.SetTextContextProvider(&provider);
    auto otherContent = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto otherNative = UniquePtr<FakeTextWindow>::TryMake(allocator, allocator);
    REQUIRE(otherContent && otherNative);
    auto other = others.Add(UniquePtr<platform::Window>(Move(otherNative.Value())),
                            otherContent.Value(), Invariant("Other"));
    REQUIRE(other);
    CHECK(windows.SetTitle(*other.Value(), Invariant("Third")).Error() == ErrorCode::NotFound);
}

// 닫기 guard(33.15절 2): Run이 주 창 닫기 요청에 guard를 묻는다. 거짓이면 요청을 지우고 계속
// 돌고, 다시 요청돼 참이면 끝난다. guard가 없으면 바로 끝난다.
TEST(UiWindowHost_CloseGuardCanKeepThePrimaryWindowOpen) {
    SystemAllocator allocator;
    SwitchingProvider provider(allocator);
    NullUiRenderer renderer(allocator);
    VectorImageAtlas icons(allocator, renderer);
    UiWindowSet windows(allocator, renderer, {}, icons, {});
    windows.SetTextContextProvider(&provider);
    auto content = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto native = UniquePtr<FakeTextWindow>::TryMake(allocator, allocator);
    REQUIRE(content && native);
    FakeTextWindow& fake = *native.Value();
    REQUIRE(windows.Add(UniquePtr<platform::Window>(Move(native.Value())), content.Value(),
                        Invariant("Guarded")));

    int32 asked = 0;
    int32 steps = 0;
    windows.SetCloseGuard(Delegate<bool()>::CreateLambda([&asked]() noexcept {
        ++asked;
        return asked > 1;
    }));
    // 막힌 뒤 한 Step이 돌면 다시 닫기를 요청한다(물음에서 Don't Save를 고른 셈).
    windows.SetBackgroundUpdate(Delegate<bool()>::CreateLambda([&]() noexcept {
        ++steps;
        if (asked == 1 && !fake.closeRequested) {
            fake.closeRequested = true;
        }

        return false;
    }));
    fake.closeRequested = true;
    REQUIRE(windows.Run());
    CHECK(asked == 2 && fake.closeClears == 1 && steps >= 1);
    CHECK(fake.closeRequested);

    // guard를 비우면 묻지 않고 끝난다.
    windows.SetCloseGuard({});
    const int32 before = asked;
    REQUIRE(windows.Run());
    CHECK(asked == before);
}

// 키 보기(Docs/Design/Localization 7.8절 — UiWindowSet::SetTextKeyViewer): 이미 있는 창과 나중에
// 더한 창의 Application에 걸리고(레이블 위 Ctrl+Alt+K가 툴팁을 연다), 빈 shaper로 모든 창에서
// 떼며, 다시 걸면 한 번만 걸린다(앞 viewer는 버려진다).
TEST(UiWindowHost_TextKeyViewerReachesEveryWindow) {
    SystemAllocator allocator;
    SwitchingProvider provider(allocator);
    NullUiRenderer renderer(allocator);
    VectorImageAtlas icons(allocator, renderer);
    UiWindowSet windows(allocator, renderer, {}, icons, {});
    windows.SetTextContextProvider(&provider);
    auto shaper = SharedPtr<FixedShaper>::TryMake(allocator, allocator);
    auto first = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    auto second = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    auto firstNative = UniquePtr<FakeTextWindow>::TryMake(allocator, allocator);
    auto secondNative = UniquePtr<FakeTextWindow>::TryMake(allocator, allocator);
    REQUIRE(shaper && first && second && firstNative && secondNative);
    REQUIRE(first.Value()->BindText(Greeting(), shaper.Value(), FontStyle{}));
    REQUIRE(second.Value()->BindText(Greeting(), shaper.Value(), FontStyle{}));
    auto firstWindow = windows.Add(UniquePtr<platform::Window>(Move(firstNative.Value())),
                                   first.Value(), Invariant("First"));
    REQUIRE(firstWindow);
    REQUIRE(windows.Step());
    Application& firstApp = firstWindow.Value()->App();
    // 걸기 전에는 단축키가 지나간다.
    CHECK(!PressKeyViewerOver(firstApp, *first.Value(), false));
    CHECK(!firstApp.IsToolTipOpen(0));

    // 이미 있는 창에 건다.
    REQUIRE(windows.SetTextKeyViewer(shaper.Value()));
    CHECK(PressKeyViewerOver(firstApp, *first.Value(), false));
    CHECK(firstApp.IsToolTipOpen(0));

    // 나중에 더한 창도 받는다.
    auto secondWindow = windows.Add(UniquePtr<platform::Window>(Move(secondNative.Value())),
                                    second.Value(), Invariant("Second"));
    REQUIRE(secondWindow);
    REQUIRE(windows.Step());
    Application& secondApp = secondWindow.Value()->App();
    CHECK(PressKeyViewerOver(secondApp, *second.Value(), false));
    CHECK(secondApp.IsToolTipOpen(0));

    // 다시 걸어도 창마다 viewer는 하나다(앞 것을 버린다 — 떼면 단축키가 바로 지나간다).
    REQUIRE(windows.SetTextKeyViewer(shaper.Value()));
    CHECK(PressKeyViewerOver(firstApp, *first.Value(), false));
    REQUIRE(windows.SetTextKeyViewer({}));
    CHECK(!PressKeyViewerOver(firstApp, *first.Value(), false));
    CHECK(!PressKeyViewerOver(secondApp, *second.Value(), false));
}

// 고른 문구(7.10절 "LZ18c 구현 규칙" — UiWindowSet::SetOnTextPicked): 키 보기보다 먼저 걸어도 이미
// 있는 창과 나중 창의 Ctrl+Alt+Shift+K가 받을 쪽에 온다. 빈 delegate면 모든 창에서 뗀다.
TEST(UiWindowHost_PicksTextInEveryWindow) {
    SystemAllocator allocator;
    SwitchingProvider provider(allocator);
    NullUiRenderer renderer(allocator);
    VectorImageAtlas icons(allocator, renderer);
    UiWindowSet windows(allocator, renderer, {}, icons, {});
    windows.SetTextContextProvider(&provider);
    auto shaper = SharedPtr<FixedShaper>::TryMake(allocator, allocator);
    auto first = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    auto second = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    auto firstNative = UniquePtr<FakeTextWindow>::TryMake(allocator, allocator);
    auto secondNative = UniquePtr<FakeTextWindow>::TryMake(allocator, allocator);
    REQUIRE(shaper && first && second && firstNative && secondNative);
    REQUIRE(first.Value()->BindText(Greeting(), shaper.Value(), FontStyle{}));
    REQUIRE(second.Value()->BindText(Greeting(), shaper.Value(), FontStyle{}));
    auto firstWindow = windows.Add(UniquePtr<platform::Window>(Move(firstNative.Value())),
                                   first.Value(), Invariant("First"));
    REQUIRE(firstWindow);
    REQUIRE(windows.Step());
    Application& firstApp = firstWindow.Value()->App();
    struct Picked {
        UiWindowSet* windows = nullptr;
        uint32 count = 0;
        UiWindow* window = nullptr;
        Box2<float> area{};
        Result<void> captured = Result<void>::Success();
    } picked{.windows = &windows};
    const auto handler = [&picked]() noexcept {
        return UiWindowSet::TextPickHandler::CreateLambda([&picked](
                                                              const PickedText& pick) noexcept {
            ++picked.count;
            picked.window = pick.window;
            picked.area = pick.area;
            // 문구가 보이던 화면을 이 안에서 찍을 수 있다.
            SystemAllocator memory;
            Array<uint8> rgba(memory);
            uint32 width = 0;
            uint32 height = 0;
            if (pick.window != nullptr) {
                picked.captured = picked.windows->CaptureWindow(*pick.window, rgba, width, height);
            }
        });
    };
    windows.SetOnTextPicked(handler());
    CHECK(!PressKeyViewerOver(firstApp, *first.Value(), true));

    // 누른 다음 Step이 한 번 넘긴다. 그때까지 창 집합은 기다리지 않는다.
    REQUIRE(windows.SetTextKeyViewer(shaper.Value()));
    CHECK(PressKeyViewerOver(firstApp, *first.Value(), true));
    CHECK(picked.count == 0 && windows.IdleWaitMilliseconds() == 0);
    REQUIRE(windows.Step());
    CHECK(picked.count == 1 && picked.window == firstWindow.Value() && picked.captured);
    CHECK(picked.area.IsValid() && picked.area.Area() > 0);
    REQUIRE(windows.Step());
    CHECK(picked.count == 1);

    auto secondWindow = windows.Add(UniquePtr<platform::Window>(Move(secondNative.Value())),
                                    second.Value(), Invariant("Second"));
    REQUIRE(secondWindow);
    REQUIRE(windows.Step());
    Application& secondApp = secondWindow.Value()->App();
    CHECK(PressKeyViewerOver(secondApp, *second.Value(), true));
    REQUIRE(windows.Step());
    CHECK(picked.count == 2 && picked.window == secondWindow.Value() && picked.captured);

    // 떼면 아직 넘기지 않은 것도 버린다.
    CHECK(PressKeyViewerOver(secondApp, *second.Value(), true));
    windows.SetOnTextPicked({});
    windows.SetOnTextPicked(handler());
    REQUIRE(windows.Step());
    CHECK(picked.count == 2);
    windows.SetOnTextPicked({});
    CHECK(!PressKeyViewerOver(firstApp, *first.Value(), true));
    CHECK(!PressKeyViewerOver(secondApp, *second.Value(), true));

    // 그사이 창이 닫혔으면 창 없이 넘긴다.
    windows.SetOnTextPicked(handler());
    CHECK(PressKeyViewerOver(secondApp, *second.Value(), true));
    windows.Remove(*secondWindow.Value());
    REQUIRE(windows.Step());
    CHECK(picked.count == 3 && picked.window == nullptr);
}

// 거리장 글리프는 셰이핑 때 자리표시로 그려지고 생성 작업이 남는다. 그 Step 끝의 Pump가 생성
// Task를 띄우고(다음 Step까지 기다리지 않는다), Task가 끝난 뒤 Step의 Pump가 반영해 그 Step이 창을
// 그린다. 자리와 metric이 같아 다시 셰이핑하지 않고 batch도 같으므로, 반영 횟수가 아니면 그 Step은
// 그리지 않는다(바로 다음 조용한 Step이 그리지 않는 것으로 확인한다 — Docs/Design/UiToolkit 49.2절
// UO1b4).
TEST(UiWindowHost_DistanceFieldGlyphsRepaintAfterGeneration) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    FontText font(allocator, renderer);
    REQUIRE(InitializeDistanceFieldFont(allocator, font));
    VectorImageAtlas icons(allocator, renderer);
    UiWindowSet windows(allocator, renderer, {}, icons, {});
    windows.SetFontText(&font);

    auto shaper = SharedPtr<FontTextShaper>::TryMake(allocator, allocator, font);
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    auto native = UniquePtr<FakeTextWindow>::TryMake(allocator, allocator);
    REQUIRE(shaper && label && native);
    native.Value()->osRepaint = false;
    REQUIRE(label.Value()->BindText(Invariant("Field"), shaper.Value(),
                                    FontStyle{.size = DistanceFieldLabelSize}));
    auto window = windows.Add(UniquePtr<platform::Window>(Move(native.Value())), label.Value(),
                              Invariant("Main"));
    REQUIRE(window);
    // 반영은 소유 스레드의 Pump만 하므로 Task가 끝났어도 다음 Step 전에는 남은 작업으로 센다.
    REQUIRE(windows.Step());
    CHECK(font.PendingDistanceFieldCount() > 0);
    const uint64 generation = font.ShapingGeneration();

    REQUIRE(font.WaitDistanceFieldTask());
    auto replaced = windows.Step();
    REQUIRE(replaced);
    CHECK(replaced.Value());
    CHECK(font.PendingDistanceFieldCount() == 0);
    CHECK(font.ShapingGeneration() == generation);

    // 남은 작업이 없으면 Pump는 Task를 띄우지 않고 창도 다시 그리지 않는다.
    auto quiet = windows.Step();
    REQUIRE(quiet);
    CHECK(!quiet.Value());
    CHECK(font.PendingDistanceFieldCount() == 0);
    REQUIRE(font.WaitDistanceFieldTask());
}

// 막는 작업의 모달 프레임도 거리장 생성을 이어 간다(바깥 Step이 돌지 않는다 — 49.2절 UO1b4).
// 모달 프레임은 Task를 거둬 반영하고 남은 작업의 Task를 띄우며, 반영한 프레임은 맨 위 모달을 다시
// 그린다.
TEST(UiWindowHost_ModalFramePumpsDistanceFields) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    FontText font(allocator, renderer);
    REQUIRE(InitializeDistanceFieldFont(allocator, font));
    VectorImageAtlas icons(allocator, renderer);
    UiWindowSet windows(allocator, renderer, {}, icons, {});
    windows.SetFontText(&font);
    windows.SetWindowFactory(UiWindowSet::WindowFactory::CreateLambda(
        [&allocator](
            const platform::WindowDesc& desc) noexcept -> Result<UniquePtr<platform::Window>> {
            auto window = UniquePtr<FakeTextWindow>::TryMake(allocator, allocator, desc.frame);
            if (!window) {
                return Result<UniquePtr<platform::Window>>::Failure(window.Error());
            }

            window.Value()->osRepaint = false;
            return Result<UniquePtr<platform::Window>>::Success(
                UniquePtr<platform::Window>(Move(window.Value())));
        }));

    auto shaper = SharedPtr<FontTextShaper>::TryMake(allocator, allocator, font);
    auto ownerContent = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto modalLabel = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    auto native = UniquePtr<FakeTextWindow>::TryMake(allocator, allocator);
    REQUIRE(shaper && ownerContent && modalLabel && native);
    auto owner = windows.Add(UniquePtr<platform::Window>(Move(native.Value())),
                             ownerContent.Value(), Invariant("Owner"));
    REQUIRE(owner);
    REQUIRE(windows.Step());
    // 레이블은 문구를 묶을 때 거리장 작업을 남긴다. 바깥 Step이 그 Task를 띄우지 않게 Step 뒤에
    // 묶는다.
    REQUIRE(modalLabel.Value()->BindText(Invariant("Field"), shaper.Value(),
                                         FontStyle{.size = DistanceFieldLabelSize}));
    auto opened = windows.AddModalWindow({.title = Invariant("Modal"), .size = {160, 100}},
                                         modalLabel.Value(), *owner.Value());
    REQUIRE(opened);

    // 첫 모달 프레임이 Task를 띄우고 자리표시로 그린다. 반영은 다음 프레임의 Pump만 하므로 Task가
    // 벌써 끝났어도 남은 작업으로 센다.
    REQUIRE(windows.PumpModalFrame());
    CHECK(font.PendingDistanceFieldCount() > 0);
    REQUIRE(font.WaitDistanceFieldTask());

    // Task가 끝난 뒤의 모달 프레임이 반영하고 모달을 다시 그린다. 바로 다음 프레임은 조용하다.
    auto replaced = windows.PumpModalFrame();
    REQUIRE(replaced);
    CHECK(replaced.Value());
    CHECK(font.PendingDistanceFieldCount() == 0);
    auto quiet = windows.PumpModalFrame();
    REQUIRE(quiet);
    CHECK(!quiet.Value());
    // owner 창은 반영 뒤 아직 그리지 않아 Run이 기다리지 않는다. 모달이 닫힌 뒤 Step이 owner를
    // 그리면 다시 기다린다.
    CHECK(windows.IdleWaitMilliseconds() == 0);
    REQUIRE(windows.CloseModalWindow(opened.Value()));
    REQUIRE(windows.Step());
    CHECK(windows.IdleWaitMilliseconds() > 0);
    REQUIRE(font.WaitDistanceFieldTask());
}

} // namespace window_text_context_tests_file

} // namespace rocks::ui
