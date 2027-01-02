#include <TestSupport/HostFailure.h>
#include <TestSupport/ProcessProbe.h>
#include <TestSupport/Test.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/CultureTag.h>
#include <Localization/Catalog.h>
#include <Localization/TextContext.h>
#include <Platform/Fatal.h>
#include <Platform/PlatformMath.h>
#include <Platform/Process.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/ErrorHint.h>
#include <UiFramework/Controls/Hyperlink.h>
#include <UiFramework/Controls/InlineErrorText.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Controls/SegmentedControl.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Controls/VectorInputBox.h>
#include <UiFramework/Layout/ExpandableArea.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Menus/MenuSeparator.h>
#include <UiFramework/Popups/DragDecorator.h>
#include <UiFramework/Popups/TextEntryPopup.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

#include "TextContextTestSupport.h"
#include <string.h>

// 레이블의 문구 묶음과 호스트 해석 문맥이다(Docs/Design/Localization 9.2a절 — LZ2a): 문맥이 바뀌면
// 다음 측정 전에 다시 풀기, 같은 글자면 셰이핑 생략, 잠정 원문 셰이핑의 교체, 글꼴 양식 유지,
// SetShapedText가 묶음을 풂, 트리 밖 레이블의 RefreshText, Application 공급자와 기본 공급자,
// 부모 아래·다른 앱으로 옮긴 레이블, Application 소멸, 문맥 없는 호스트에서 묶인 레이블을 재거나
// 잠정 글자를 그리면 Fatal. 같은 글자 다시 묶기·평문 레이블·ResolveDisplayText(9.2b절 — LZ2b1),
// 접근성·툴팁 문구를 질의 때 그 창의 언어로 풂(LZ2b2), 메뉴 글자가 창의 언어를 따름·변환
// 정책(LZ2b3), 열 머리·오류 글자·하이퍼링크가 창의 언어를 따름(LZ2b4a).

namespace rocks::test {
bool RegisterProcessProbe(const char* mode,
                          int (*function)(int, const char* const*) noexcept) noexcept;
} // namespace rocks::test

namespace rocks::ui {

namespace text_label_context_tests_file {

namespace {

constexpr TextId GreetingId{0x4C5A3241544C4231ULL, 1};
constexpr uint64 GreetingRevision = 3;
constexpr char GreetingSource[] = "Hello";
constexpr char GreetingGerman[] = "Hallo";
constexpr char GreetingSourceUpper[] = "HELLO";
constexpr char GreetingGermanUpper[] = "HALLO";
constexpr char GreetingGermanLower[] = "hallo";
constexpr float ClusterAdvance = 8.0f;
constexpr Vec2 ContextViewport{200, 40};
// 해석 깊이 한도를 넘기는 Format 겹침 수다(겹침마다 깊이가 적어도 1 는다).
constexpr uint32 ResolveFailureNesting = TextResolveLimits{}.maxDepth + 1;
// 오버레이 슬롯 하나의 z 순서다.
constexpr int32 OverlayZOrder = 0;
// 평문 레이블 시험의 글꼴 크기다.
constexpr float PlainFontSize = 12.0f;
// 툴팁 층 시험의 창 크기·포인터 자리·툴팁 지연과 연 뒤 시각이다.
constexpr Vec2 ContextToolTipView{120, 60};
constexpr Vec2 ContextToolTipPointer{8, 4};
constexpr double ContextToolTipDelay = 0.1;
constexpr double ContextToolTipOpened = 1.0;
constexpr double ContextToolTipLater = 1.5;
// 툴팁 층 시험 시계다(Application 시계 함수가 읽는다).
double contextToolTipClock = 0;

double ReadContextToolTipClock() noexcept {
    return contextToolTipClock;
}

// probe 실행 파일 경로와 자식 stderr를 담는 버퍼 크기다.
constexpr usize ExecutablePathCapacity = 4096;
constexpr usize ProbeErrorCapacity = 4096;

// 코드 포인트마다 ClusterAdvance 폭 클러스터 하나로 셰이핑한다.
Result<void> ShapeFixed(Allocator& allocator, TextLabel& label, StringView source,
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

        auto added = clusters.TryPushBack({.byteEnd = offset.Value(), .advance = ClusterAdvance});
        if (!added) {
            return added;
        }
    }

    return label.SetShapedText(source, clusters.View(), {}, size, false);
}

// 셰이핑 호출을 센다. ShapeStyled는 받은 글꼴 양식을 기록한다.
class RecordingShaper final : public TextShaper {
public:
    explicit RecordingShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> Shape(TextLabel& label, const Text& text, float size) noexcept override {
        ++plainShapes;
        TextPersistentView view;
        auto got = text.TryGetPersistentForm(view);
        if (!got) {
            return got;
        }

        return ShapeFixed(allocator_, label, view.source, size);
    }

    Result<void> ShapeStyled(TextLabel& label, StringView resolved,
                             const FontStyle& style) noexcept override {
        ++styledShapes;
        lastStyle = style;
        if (failStyled) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        return ShapeFixed(allocator_, label, resolved, style.size);
    }

    uint64 ShapingGeneration() const noexcept override {
        return generation;
    }

    uint32 plainShapes = 0;
    uint32 styledShapes = 0;
    FontStyle lastStyle{};
    // 글꼴 언어 세대다(시험이 올려 글꼴 언어 변경을 흉내 낸다 — 9.3절 LZ3f1).
    uint64 generation = 0;
    // 참이면 ShapeStyled가 실패한다(셰이핑 실패 복원 시험).
    bool failStyled = false;

private:
    Allocator& allocator_;
};

// Shape만 구현한다(기본 ShapeStyled를 본다).
class PlainShaper final : public TextShaper {
public:
    explicit PlainShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> Shape(TextLabel& label, const Text& text, float size) noexcept override {
        ++shapes;
        lastSize = size;
        TextPersistentView view;
        auto got = text.TryGetPersistentForm(view);
        if (!got) {
            return got;
        }

        return ShapeFixed(allocator_, label, view.source, size);
    }

    uint32 shapes = 0;
    float lastSize = 0.0f;

private:
    Allocator& allocator_;
};

// 기본 접근성 글자로 인사 문구를 주는 요소다.
class GreetingElement final : public Element {
    ROCKS_UI_ELEMENT(GreetingElement, Element)

public:
    using Element::Element;

    Text DefaultAccessibleText() const noexcept override;
};

Text Greeting() noexcept {
    auto text = Text::Localized(GreetingId, GreetingRevision, GreetingSource);
    if (!text) {
        platform::Fatal("The test greeting text could not be created");
    }

    return Move(text.Value());
}

Text GreetingElement::DefaultAccessibleText() const noexcept {
    return Greeting();
}

// 독일어 번역 하나를 가진 사슬 하나짜리 문맥이다. 부를 때마다 새 revision이다.
TextContextSnapshot GermanContext() noexcept {
    const CatalogEntry entries[] = {{GreetingId, GreetingRevision, GreetingGerman}};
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

Geometry Viewport() noexcept {
    return Geometry::Root(ContextViewport, {});
}

// 트리에 붙은 요소의 호스트 서비스다(없으면 Fatal — 시험이 SetRoot한 뒤에만 부른다).
const UiHostServices& HostOf(const Element& element) noexcept {
    const UiHostServices* host = element.FindUiHostServices();
    if (host == nullptr) {
        platform::Fatal("The test element is not attached to a UI host");
    }

    return *host;
}

// element 아래(자신 포함, 접힌 자식 포함)에 글자가 text인 TextLabel이 있는지다.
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

constexpr char ContextProbeMode[] = "ui-text-label-context-fatal";
// probe가 시나리오 이름을 받는 인자 위치다(실행 파일, --process-probe, 모드, 시나리오).
constexpr int ScenarioArgument = 3;

// 자식 쪽이다. Fatal이 나면 돌아오지 않는다. 돌아오면 검출이 빠졌다는 뜻이라 0으로 끝내 부모가
// 실패로 본다.
int ContextProbe(int argc, const char* const* argv) noexcept {
    rocks::test::PrepareFatalTestProcess();
    if (argc <= ScenarioArgument) {
        return 0;
    }

    const StringView scenario(argv[ScenarioArgument], strlen(argv[ScenarioArgument]));
    SystemAllocator allocator;
    // 기본 공급자를 "없음"으로 덮는다(시험 실행기가 원문 공급자를 걸어 둔다).
    const TextContextProviderScope noProvider(nullptr);
    auto shaper = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    if (!shaper || !label) {
        return 0;
    }

    if (scenario == "bound-label-without-context") {
        if (!label.Value()->BindText(Greeting(), shaper.Value(), FontStyle{})) {
            return 0;
        }

        Application app(allocator);
        app.SetRoot(label.Value());
        (void)app.PrepareLayout(Viewport(), 1);
    } else if (scenario == "provisional-label-painted") {
        // 트리 밖 레이블을 RefreshText 없이 그리면 잠정(원문) 글자가 화면에 나간다.
        if (!label.Value()->BindText(Greeting(), shaper.Value(), FontStyle{})) {
            return 0;
        }

        PaintList list(allocator);
        (void)label.Value()->OnPaint(list, 0);
    } else if (scenario == "display-text-without-context") {
        // 공급자 없는 호스트에 붙은 요소가 표시 문구를 풀면 계약 위반이다(8.3절).
        Application app(allocator);
        app.SetRoot(label.Value());
        (void)app.PrepareLayout(Viewport(), 1);
        String out(allocator);
        (void)label.Value()->ResolveDisplayText(Greeting(), out);
    } else if (scenario == "accessible-text-without-context") {
        // 묶이지 않은 레이블도 접근성 글자를 풀면 문맥이 필요하다(공급자 없는 호스트는 없다).
        if (!shaper.Value()->Shape(*label.Value(), Text::FromValue("Plain"), 10.0f)) {
            return 0;
        }

        Application app(allocator);
        app.SetRoot(label.Value());
        (void)app.PrepareLayout(Viewport(), 1);
        String out(allocator);
        (void)label.Value()->GetAccessibleText(out);
    } else if (scenario == "provider-returns-invalid") {
        // 늘 무효 문맥을 주는 공급자는 계약 위반이다(8.3절 — Acquire는 늘 유효).
        SwitchingTextContextProvider provider(allocator);
        provider.Set(TextContextSnapshot());
        Application app(allocator);
        app.SetTextContextProvider(&provider);
        app.SetRoot(label.Value());
        (void)app.PrepareLayout(Viewport(), 1);
    }

    return 0;
}

const bool ContextProbeRegistered =
    rocks::test::RegisterProcessProbe(ContextProbeMode, &ContextProbe);

struct FatalRun {
    bool ran = false;
    bool abnormal = false;
    char error[ProbeErrorCapacity] = {};
};

// 자식을 띄워 끝날 때까지 기다린다(시간 한도를 두지 않는다 — 기계 부하로 결과가 바뀌지 않게).
FatalRun RunContextProbe(const char* scenario) noexcept {
    FatalRun result;
    char executable[ExecutablePathCapacity];
    usize executableBytes = 0;
    if (!platform::GetExecutablePath(executable, sizeof(executable), executableBytes)) {
        return result;
    }

    constexpr char ProbeSwitch[] = "--process-probe";
    const platform::ProcessArgument arguments[] = {{ProbeSwitch, sizeof(ProbeSwitch) - 1},
                                                   {ContextProbeMode, sizeof(ContextProbeMode) - 1},
                                                   {scenario, strlen(scenario)}};
    platform::ProcessStartInfo info;
    info.executable = executable;
    info.executableBytes = executableBytes;
    info.arguments = arguments;
    info.argumentCount = sizeof(arguments) / sizeof(arguments[0]);
    info.output = platform::ProcessStreamMode::Null;
    info.error = platform::ProcessStreamMode::Pipe;
    platform::ProcessRunOptions options;
    options.error = result.error;
    options.errorCapacity = sizeof(result.error) - 1;
    const platform::ProcessRunResult run = platform::RunProcess(info, options);
    if (!run.status || run.timedOut) {
        return result;
    }

    result.ran = true;
    result
        .error[run.errorBytes < sizeof(result.error) ? run.errorBytes : sizeof(result.error) - 1] =
        '\0';
    result.abnormal = run.exit.kind != platform::ProcessExitKind::Exited || run.exit.code != 0;
    return result;
}

void CheckFatal(const char* scenario, const char* message) {
    if (!rocks::test::ProcessSpawnExpected()) {
        return;
    }

    REQUIRE(ContextProbeRegistered);
    const FatalRun run = RunContextProbe(scenario);
    REQUIRE(run.ran);
    CHECK(run.abnormal);
    CHECK(strstr(run.error, message) != nullptr);
}

} // namespace

TEST(UiFramework_BoundLabelIsResolvedAgainWhenTheHostContextChanges) {
    SystemAllocator allocator;
    SwitchingTextContextProvider provider(allocator);
    provider.Set(GermanContext());
    auto shaper = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    REQUIRE(shaper && label);

    // 트리 밖에서 묶으면 원문으로 잠정 셰이핑한다.
    REQUIRE(label.Value()->BindText(Greeting(), shaper.Value(), FontStyle{}));
    CHECK(label.Value()->IsTextBound());
    CHECK(label.Value()->GetText() == StringView(GreetingSource));
    CHECK(shaper.Value()->styledShapes == 1);

    // 첫 측정이 호스트 문맥으로 바꾼다(그리기 전).
    Application app(allocator);
    app.SetTextContextProvider(&provider);
    app.SetRoot(label.Value());
    REQUIRE(app.PrepareLayout(Viewport(), 1));
    CHECK(provider.acquires >= 1);
    CHECK(HostOf(*label.Value()).TextRevision() == provider.Acquire().Revision());
    CHECK(label.Value()->GetText() == StringView(GreetingGerman));
    CHECK(shaper.Value()->styledShapes == 2);

    // 문맥이 그대로면 다시 풀지 않는다.
    REQUIRE(app.PrepareLayout(Viewport(), 1));
    CHECK(shaper.Value()->styledShapes == 2);

    // 언어 전환(원문)이면 다음 측정 전에 다시 셰이핑한다.
    provider.Set(TextContextSnapshot::Source());
    REQUIRE(app.PrepareLayout(Viewport(), 1));
    CHECK(HostOf(*label.Value()).TextRevision() == SourceTextContextRevision);
    CHECK(label.Value()->GetText() == StringView(GreetingSource));
    CHECK(shaper.Value()->styledShapes == 3);
    CHECK(shaper.Value()->plainShapes == 0);
}

TEST(UiFramework_SameResolvedTextSkipsShaping) {
    SystemAllocator allocator;
    SwitchingTextContextProvider provider(allocator);
    provider.Set(GermanContext());
    auto shaper = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    REQUIRE(shaper && label);
    Application app(allocator);
    app.SetTextContextProvider(&provider);
    app.SetRoot(label.Value());
    REQUIRE(app.PrepareLayout(Viewport(), 1));

    // 호스트에 문맥이 있으면 묶을 때 바로 그 문맥으로 풀고 기록한다(다음 측정에 다시 풀지 않는다).
    REQUIRE(label.Value()->BindText(Greeting(), shaper.Value(), FontStyle{}));
    CHECK(label.Value()->GetText() == StringView(GreetingGerman));
    CHECK(shaper.Value()->styledShapes == 1);
    REQUIRE(app.PrepareLayout(Viewport(), 1));
    CHECK(shaper.Value()->styledShapes == 1);

    // 같은 번역의 재게시(새 revision)는 다시 풀지만 글자가 같아 셰이핑하지 않는다.
    const uint64 before = HostOf(*label.Value()).TextRevision();
    provider.Set(GermanContext());
    REQUIRE(app.PrepareLayout(Viewport(), 1));
    CHECK(HostOf(*label.Value()).TextRevision() != before);
    CHECK(label.Value()->GetText() == StringView(GreetingGerman));
    CHECK(shaper.Value()->styledShapes == 1);

    // 글꼴 언어가 바뀌면(셰이퍼 세대) 글자가 같아도 다시 셰이핑한다(9.3절 LZ3f1).
    shaper.Value()->generation = 1;
    provider.Set(GermanContext());
    REQUIRE(app.PrepareLayout(Viewport(), 1));
    CHECK(label.Value()->GetText() == StringView(GreetingGerman));
    CHECK(shaper.Value()->styledShapes == 2);
    // 세대가 그대로인 다음 재게시는 다시 건너뛴다.
    provider.Set(GermanContext());
    REQUIRE(app.PrepareLayout(Viewport(), 1));
    CHECK(shaper.Value()->styledShapes == 2);

    // 문맥이 그대로면 세대만 올라도 측정이 다시 보지 않는다. 글꼴을 쥔 쪽이 InvalidateTextShaping을
    // 걸면 다음 측정에서 다시 셰이핑한다(UE InvalidateAllWidgets).
    shaper.Value()->generation = 2;
    REQUIRE(app.PrepareLayout(Viewport(), 1));
    CHECK(shaper.Value()->styledShapes == 2);
    const uint64 epoch = HostOf(*label.Value()).TextEpoch();
    app.InvalidateTextShaping();
    CHECK(HostOf(*label.Value()).TextEpoch() != epoch);
    REQUIRE(app.PrepareLayout(Viewport(), 1));
    CHECK(shaper.Value()->styledShapes == 3);
    CHECK(label.Value()->GetText() == StringView(GreetingGerman));
    REQUIRE(app.PrepareLayout(Viewport(), 1));
    CHECK(shaper.Value()->styledShapes == 3);
}

TEST(UiFramework_BoundLabelKeepsTheFontStyle) {
    SystemAllocator allocator;
    SwitchingTextContextProvider provider(allocator);
    auto shaper = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    REQUIRE(shaper && label);
    const FontStyle style{.typeface = Typeface::Bold, .size = 14.0f, .letterSpacing = 2};
    REQUIRE(label.Value()->BindText(Greeting(), shaper.Value(), style));
    CHECK(shaper.Value()->lastStyle == style);

    Application app(allocator);
    app.SetTextContextProvider(&provider);
    app.SetRoot(label.Value());
    provider.Set(GermanContext());
    REQUIRE(app.PrepareLayout(Viewport(), 1));
    CHECK(shaper.Value()->styledShapes == 2);
    CHECK(shaper.Value()->lastStyle == style);
}

TEST(UiFramework_DefaultShapeStyledSupportsOnlyPlainStyles) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<PlainShaper>::TryMake(allocator, allocator);
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    REQUIRE(shaper && label);

    // 보통 굵기·자간 0은 Shape로 넘긴다(크기 포함).
    const FontStyle plain{.size = 13.0f};
    REQUIRE(label.Value()->BindText(Greeting(), shaper.Value(), plain));
    CHECK(shaper.Value()->shapes == 1);
    CHECK(shaper.Value()->lastSize == plain.size);
    CHECK(label.Value()->GetText() == StringView(GreetingSource));

    // 그 밖의 양식은 기본 구현이 모른다.
    const FontStyle bold{.typeface = Typeface::Bold};
    auto refused = label.Value()->BindText(Greeting(), shaper.Value(), bold);
    REQUIRE(!refused);
    CHECK(refused.Error() == ErrorCode::Unsupported);
    const FontStyle spaced{.letterSpacing = 1};
    auto spacedResult = label.Value()->BindText(Greeting(), shaper.Value(), spaced);
    REQUIRE(!spacedResult);
    CHECK(spacedResult.Error() == ErrorCode::Unsupported);
    const FontStyle skewed{.skew = 0.25f};
    auto skewedResult = label.Value()->BindText(Greeting(), shaper.Value(), skewed);
    REQUIRE(!skewedResult);
    CHECK(skewedResult.Error() == ErrorCode::Unsupported);
    CHECK(shaper.Value()->shapes == 1);

    // 유한하지 않은 기울임은 기본 구현에서도 지원 여부보다 먼저 잘못된 인자다(FontText와 같다).
    const FontStyle brokenSkew{.skew = platform::PlatformMath::QuietNaN<float>()};
    auto broken = shaper.Value()->ShapeStyled(*label.Value(), GreetingSource, brokenSkew);
    REQUIRE(!broken);
    CHECK(broken.Error() == ErrorCode::InvalidArgument);
    CHECK(shaper.Value()->shapes == 1);

    // 셰이핑에 실패한 묶기는 이전 묶음(보통 양식)과 이전 글자를 그대로 둔다.
    CHECK(label.Value()->IsTextBound());
    CHECK(label.Value()->GetText() == StringView(GreetingSource));
    REQUIRE(label.Value()->RefreshText(GermanContext()));
    CHECK(shaper.Value()->shapes == 2);
    CHECK(shaper.Value()->lastSize == plain.size);
    CHECK(label.Value()->GetText() == StringView(GreetingGerman));
}

TEST(UiFramework_BindTextRejectsEmptyArguments) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    REQUIRE(shaper && label);

    auto noText = label.Value()->BindText(Text(), shaper.Value(), FontStyle{});
    REQUIRE(!noText);
    CHECK(noText.Error() == ErrorCode::InvalidArgument);
    auto noShaper = label.Value()->BindText(Greeting(), SharedPtr<TextShaper>(), FontStyle{});
    REQUIRE(!noShaper);
    CHECK(noShaper.Error() == ErrorCode::InvalidArgument);
    const float badSizes[] = {0.0f, -1.0f, platform::PlatformMath::QuietNaN<float>()};
    for (const float size : badSizes) {
        auto badSize = label.Value()->BindText(Greeting(), shaper.Value(), FontStyle{.size = size});
        REQUIRE(!badSize);
        CHECK(badSize.Error() == ErrorCode::InvalidArgument);
    }

    const FontStyle badSkew{.skew = platform::PlatformMath::Infinity<float>()};
    auto badSkewResult = label.Value()->BindText(Greeting(), shaper.Value(), badSkew);
    REQUIRE(!badSkewResult);
    CHECK(badSkewResult.Error() == ErrorCode::InvalidArgument);

    CHECK(!label.Value()->IsTextBound());
    CHECK(shaper.Value()->styledShapes == 0);
}

// 외곽선은 셰이핑 뒤 넣는 그리기 값이다(Docs/Design/UiToolkit 45.2절 3항). 외곽선만 바뀐 다시
// 묶기는 셰이핑하지 않고, SetOutline은 쥔 양식도 바꿔 언어 전환 뒤에도 남는다. 문단 값 복사도
// 외곽선을 옮긴다. 무효 외곽선은 묶기 전에 InvalidArgument다.
TEST(UiFramework_BoundLabelOutlineSurvivesWithoutReshaping) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    REQUIRE(shaper && label);
    FontStyle style{.size = PlainFontSize};
    REQUIRE(label.Value()->BindText(Greeting(), shaper.Value(), style));
    REQUIRE(shaper.Value()->styledShapes == 1);

    style.outline = {.size = 2};
    REQUIRE(label.Value()->BindText(Greeting(), shaper.Value(), style));
    CHECK(shaper.Value()->styledShapes == 1);
    CHECK(label.Value()->GetOutline().size == 2);

    REQUIRE(label.Value()->SetOutline({.size = 3, .mitered = true}));
    REQUIRE(label.Value()->RefreshText(GermanContext()));
    CHECK(shaper.Value()->styledShapes == 2);
    CHECK(label.Value()->GetText() == StringView(GreetingGerman));
    CHECK(label.Value()->GetOutline().size == 3 && label.Value()->GetOutline().mitered);
    CHECK(shaper.Value()->lastStyle.outline.size == 3);

    TextLabel copy(allocator);
    REQUIRE(label.Value()->CopyParagraphTo(copy));
    CHECK(copy.GetOutline() == label.Value()->GetOutline());

    FontStyle invalid = style;
    invalid.outline.size = -1;
    auto refused = label.Value()->BindText(Greeting(), shaper.Value(), invalid);
    REQUIRE(!refused);
    CHECK(refused.Error() == ErrorCode::InvalidArgument);
    CHECK(label.Value()->GetOutline().size == 3);
}

// skew는 셰이핑한 글리프가 들고 가는 래스터 값이라 바뀌면 다시 셰이핑한다(Docs/Design/UiToolkit
// 49.2절 UO1b3 — UE FShapedGlyphFaceData::FontSkew).
TEST(UiFramework_BoundLabelReshapesWhenTheSkewChanges) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    REQUIRE(shaper && label);
    FontStyle style{.size = PlainFontSize};
    REQUIRE(label.Value()->BindText(Greeting(), shaper.Value(), style));
    REQUIRE(shaper.Value()->styledShapes == 1);

    style.skew = 0.25f;
    CHECK(!style.SameShaping(FontStyle{.size = PlainFontSize}));
    REQUIRE(label.Value()->BindText(Greeting(), shaper.Value(), style));
    CHECK(shaper.Value()->styledShapes == 2);
    CHECK(shaper.Value()->lastStyle.skew == 0.25f);

    REQUIRE(label.Value()->BindText(Greeting(), shaper.Value(), style));
    CHECK(shaper.Value()->styledShapes == 2);
}

TEST(UiFramework_DirectShapingUnbindsTheLabel) {
    SystemAllocator allocator;
    SwitchingTextContextProvider provider(allocator);
    auto shaper = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    REQUIRE(shaper && label);
    Application app(allocator);
    app.SetTextContextProvider(&provider);
    app.SetRoot(label.Value());
    REQUIRE(label.Value()->BindText(Greeting(), shaper.Value(), FontStyle{}));
    REQUIRE(app.PrepareLayout(Viewport(), 1));
    CHECK(label.Value()->IsTextBound());

    // 묶음 밖에서 글자를 바꾸면 묶음이 풀리고 언어 전환이 그 글자를 덮지 않는다.
    REQUIRE(shaper.Value()->Shape(*label.Value(), Text::FromValue("Manual"), 10.0f));
    CHECK(!label.Value()->IsTextBound());
    provider.Set(GermanContext());
    REQUIRE(app.PrepareLayout(Viewport(), 1));
    CHECK(label.Value()->GetText() == StringView("Manual"));
    CHECK(shaper.Value()->styledShapes == 1);
}

TEST(UiFramework_RefreshTextResolvesOffTreeLabels) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    REQUIRE(shaper && label);

    // 묶이지 않은 레이블은 아무것도 하지 않는다.
    REQUIRE(label.Value()->RefreshText(TextContextSnapshot::Source()));
    CHECK(shaper.Value()->styledShapes == 0);

    REQUIRE(label.Value()->BindText(Greeting(), shaper.Value(), FontStyle{}));
    const TextContextSnapshot german = GermanContext();
    REQUIRE(label.Value()->RefreshText(german));
    CHECK(label.Value()->GetText() == StringView(GreetingGerman));
    CHECK(shaper.Value()->styledShapes == 2);

    // 풀었으면 그려도 된다(잠정 표시가 지워졌다).
    PaintList list(allocator);
    REQUIRE(label.Value()->OnPaint(list, 0));

    // 같은 글자면 셰이핑하지 않는다.
    REQUIRE(label.Value()->RefreshText(GermanContext()));
    CHECK(shaper.Value()->styledShapes == 2);

    auto invalid = label.Value()->RefreshText(TextContextSnapshot());
    REQUIRE(!invalid);
    CHECK(invalid.Error() == ErrorCode::InvalidArgument);
    CHECK(label.Value()->GetText() == StringView(GreetingGerman));
}

TEST(UiFramework_ApplicationUsesTheInstalledDefaultProvider) {
    SystemAllocator allocator;
    SwitchingTextContextProvider fallback(allocator);
    fallback.Set(GermanContext());
    auto shaper = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    REQUIRE(shaper && label);
    REQUIRE(label.Value()->BindText(Greeting(), shaper.Value(), FontStyle{}));

    {
        const TextContextProviderScope installed(&fallback);
        CHECK(DefaultTextContextProvider() == &fallback);
        Application app(allocator);
        app.SetRoot(label.Value());
        REQUIRE(app.PrepareLayout(Viewport(), 1));
        CHECK(fallback.acquires >= 1);
        CHECK(label.Value()->GetText() == StringView(GreetingGerman));

        // 건 공급자가 기본 공급자보다 앞선다.
        SwitchingTextContextProvider own(allocator);
        app.SetTextContextProvider(&own);
        REQUIRE(app.PrepareLayout(Viewport(), 1));
        CHECK(HostOf(*label.Value()).TextRevision() == SourceTextContextRevision);
        CHECK(label.Value()->GetText() == StringView(GreetingSource));
        app.SetTextContextProvider(nullptr);
    }

    CHECK(DefaultTextContextProvider() != &fallback);
}

TEST(UiFramework_BoundLabelUnderAMeasuredParentIsResolvedAgain) {
    SystemAllocator allocator;
    SwitchingTextContextProvider provider(allocator);
    provider.Set(GermanContext());
    auto shaper = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    auto overlay = SharedPtr<Overlay>::TryMake(allocator, allocator);
    REQUIRE(shaper && label && overlay);
    REQUIRE(overlay.Value()->TryAddSlot(label.Value(), OverlayZOrder));
    REQUIRE(label.Value()->BindText(Greeting(), shaper.Value(), FontStyle{}));
    Application app(allocator);
    app.SetTextContextProvider(&provider);
    app.SetRoot(overlay.Value());
    REQUIRE(app.PrepareLayout(Viewport(), 1));
    CHECK(label.Value()->GetText() == StringView(GreetingGerman));

    // 부모가 이미 쟀고 바뀐 것이 없어도 언어 전환은 자식 레이블까지 닿는다.
    REQUIRE(app.PrepareLayout(Viewport(), 1));
    provider.Set(TextContextSnapshot::Source());
    REQUIRE(app.PrepareLayout(Viewport(), 1));
    CHECK(label.Value()->GetText() == StringView(GreetingSource));
    CHECK(shaper.Value()->styledShapes == 3);
}

TEST(UiFramework_BoundLabelMovedToAnotherHostIsResolvedAgain) {
    SystemAllocator allocator;
    SwitchingTextContextProvider german(allocator);
    german.Set(GermanContext());
    SwitchingTextContextProvider source(allocator);
    auto shaper = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    REQUIRE(shaper && label);
    REQUIRE(label.Value()->BindText(Greeting(), shaper.Value(), FontStyle{}));
    Application first(allocator);
    first.SetTextContextProvider(&german);
    first.SetRoot(label.Value());
    REQUIRE(first.PrepareLayout(Viewport(), 1));
    CHECK(label.Value()->GetText() == StringView(GreetingGerman));

    // 다른 문맥의 앱으로 옮기면 그 앱의 첫 측정이 다시 푼다.
    first.SetRoot({});
    Application second(allocator);
    second.SetTextContextProvider(&source);
    second.SetRoot(label.Value());
    REQUIRE(second.PrepareLayout(Viewport(), 1));
    CHECK(HostOf(*label.Value()).TextRevision() == SourceTextContextRevision);
    CHECK(label.Value()->GetText() == StringView(GreetingSource));
}

TEST(UiFramework_DestroyedApplicationClearsTheHostContext) {
    SystemAllocator allocator;
    SwitchingTextContextProvider provider(allocator);
    provider.Set(GermanContext());
    auto shaper = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    REQUIRE(shaper && label);
    REQUIRE(label.Value()->BindText(Greeting(), shaper.Value(), FontStyle{}));
    SharedPtr<UiHostServices> host;
    {
        Application app(allocator);
        app.SetTextContextProvider(&provider);
        app.SetRoot(label.Value());
        REQUIRE(app.PrepareLayout(Viewport(), 1));
        host = label.Value()->FindUiHostServicesRef();
        REQUIRE(host);
        CHECK(host->TextContext().IsValid());
    }

    // 앱보다 오래 사는 호스트 묶음이 catalog를 붙잡지 않는다.
    CHECK(!host->TextContext().IsValid());
    CHECK(label.Value()->FindUiHostServices() == nullptr);
}

TEST(UiFramework_RebindingTheSameTextSkipsShaping) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
    auto other = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    REQUIRE(shaper && other && label);
    REQUIRE(label.Value()->BindText(Greeting(), shaper.Value(), FontStyle{}));
    CHECK(shaper.Value()->styledShapes == 1);

    // 같은 shaper·양식·글자면 다시 묶어도 셰이핑하지 않는다(새 Text 객체여도).
    REQUIRE(label.Value()->BindText(Greeting(), shaper.Value(), FontStyle{}));
    CHECK(shaper.Value()->styledShapes == 1);
    CHECK(label.Value()->IsTextBound());

    // 글자·양식·shaper 중 하나가 바뀌면 셰이핑한다.
    REQUIRE(label.Value()->BindText(Text::FromValue("Other"), shaper.Value(), FontStyle{}));
    CHECK(shaper.Value()->styledShapes == 2);
    const FontStyle bold{.typeface = Typeface::Bold};
    REQUIRE(label.Value()->BindText(Text::FromValue("Other"), shaper.Value(), bold));
    CHECK(shaper.Value()->styledShapes == 3);
    REQUIRE(label.Value()->BindText(Text::FromValue("Other"), other.Value(), bold));
    CHECK(other.Value()->styledShapes == 1);
    CHECK(shaper.Value()->styledShapes == 3);

    // 직접 셰이핑으로 묶음이 풀린 뒤 같은 글자를 묶으면 처음 묶기다(셰이핑한다).
    REQUIRE(other.Value()->Shape(*label.Value(), Text::FromValue("Other"), 10.0f));
    REQUIRE(label.Value()->BindText(Text::FromValue("Other"), other.Value(), bold));
    CHECK(other.Value()->styledShapes == 2);
}

TEST(UiFramework_PlainLabelsAreBoundToTheirText) {
    SystemAllocator allocator;
    SwitchingTextContextProvider provider(allocator);
    provider.Set(GermanContext());
    auto shaper = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    const SharedPtr<TextShaper> plainShaper = shaper.Value();
    auto label = MakePlainLabel(allocator, plainShaper, Greeting(), PlainFontSize);
    REQUIRE(label);
    CHECK(label.Value()->IsTextBound());
    CHECK(shaper.Value()->lastStyle == FontStyle{.size = PlainFontSize});
    CHECK(label.Value()->GetText() == StringView(GreetingSource));

    // 같은 글자로 다시 묶으면 셰이핑하지 않는다(값이 자주 바뀌는 레이블).
    REQUIRE(BindPlainLabel(*label.Value(), plainShaper, Greeting(), PlainFontSize));
    CHECK(shaper.Value()->styledShapes == 1);

    // 언어가 바뀌면 스스로 다시 푼다.
    Application app(allocator);
    app.SetTextContextProvider(&provider);
    app.SetRoot(label.Value());
    REQUIRE(app.PrepareLayout(Viewport(), 1));
    CHECK(label.Value()->GetText() == StringView(GreetingGerman));

    auto empty = MakePlainLabel(allocator, plainShaper, Text(), PlainFontSize);
    REQUIRE(!empty);
    CHECK(empty.Error() == ErrorCode::InvalidArgument);
}

TEST(UiFramework_ResolveDisplayTextUsesTheHostContext) {
    SystemAllocator allocator;
    SwitchingTextContextProvider provider(allocator);
    provider.Set(GermanContext());
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    REQUIRE(label);
    String out(allocator);

    // 트리 밖은 원문 문맥이다.
    REQUIRE(label.Value()->ResolveDisplayText(Greeting(), out));
    CHECK(out.View() == StringView(GreetingSource));

    // 붙은 호스트의 문맥으로 푼다.
    Application app(allocator);
    app.SetTextContextProvider(&provider);
    app.SetRoot(label.Value());
    REQUIRE(app.PrepareLayout(Viewport(), 1));
    REQUIRE(label.Value()->ResolveDisplayText(Greeting(), out));
    CHECK(out.View() == StringView(GreetingGerman));

    // 해석 실패는 오류와 원문 패턴이다.
    Text nested = Text::FromValue("x");
    for (uint32 level = 0; level < ResolveFailureNesting; ++level) {
        nested = Text::Format(Text::FromValue("<{Inner}>"), {{"Inner", nested}});
    }

    auto failed = label.Value()->ResolveDisplayText(nested, out);
    REQUIRE(!failed);
    CHECK(failed.Error() == ErrorCode::CapacityExceeded);
    CHECK(out.View() == StringView("<{Inner}>"));

    auto invalid = label.Value()->ResolveDisplayText(Text(), out);
    REQUIRE(!invalid);
    CHECK(invalid.Error() == ErrorCode::InvalidArgument);
}

TEST(UiFramework_HostContextIsReadyBeforeTheFirstLayout) {
    SystemAllocator allocator;
    SwitchingTextContextProvider provider(allocator);
    provider.Set(GermanContext());
    // 나중에 바꿔 걸 공급자다(Application보다 오래 산다 — 먼저 선언).
    SwitchingTextContextProvider source(allocator);
    auto shaper = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    REQUIRE(shaper && label);
    Application app(allocator);
    app.SetTextContextProvider(&provider);
    app.SetRoot(label.Value());

    // 측정 전이어도 붙은 요소는 호스트 언어로 푼다.
    String out(allocator);
    REQUIRE(label.Value()->ResolveDisplayText(Greeting(), out));
    CHECK(out.View() == StringView(GreetingGerman));
    REQUIRE(label.Value()->BindText(Greeting(), shaper.Value(), FontStyle{}));
    CHECK(label.Value()->GetText() == StringView(GreetingGerman));
    CHECK(shaper.Value()->styledShapes == 1);
    PaintList list(allocator);
    REQUIRE(label.Value()->OnPaint(list, 0));

    // 공급자를 바꾸면 그 자리에서 호스트 문맥이 바뀐다(레이블은 다음 측정에 다시 푼다).
    app.SetTextContextProvider(&source);
    CHECK(HostOf(*label.Value()).TextRevision() == SourceTextContextRevision);
    REQUIRE(app.PrepareLayout(Viewport(), 1));
    CHECK(label.Value()->GetText() == StringView(GreetingSource));
}

TEST(UiFramework_ProvisionalLabelReboundUnderTheHostIsPaintable) {
    SystemAllocator allocator;
    SwitchingTextContextProvider provider(allocator);
    auto shaper = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    REQUIRE(shaper && label);
    // 트리 밖에서 원문으로 잠정 셰이핑한다.
    REQUIRE(label.Value()->BindText(Greeting(), shaper.Value(), FontStyle{}));
    Application app(allocator);
    app.SetTextContextProvider(&provider);
    app.SetRoot(label.Value());

    // 붙은 뒤 같은 글자로 다시 묶으면 셰이핑은 건너뛰지만 호스트 문맥으로 푼 것이라 잠정이 아니다.
    REQUIRE(label.Value()->BindText(Greeting(), shaper.Value(), FontStyle{}));
    CHECK(shaper.Value()->styledShapes == 1);
    PaintList list(allocator);
    REQUIRE(label.Value()->OnPaint(list, 0));
}

TEST(UiFramework_AccessibleTextIsResolvedInTheHostLanguage) {
    SystemAllocator allocator;
    SwitchingTextContextProvider german(allocator);
    german.Set(GermanContext());
    SwitchingTextContextProvider source(allocator);
    auto named = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto tipped = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto greeting = SharedPtr<GreetingElement>::TryMake(allocator, allocator);
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    REQUIRE(named && tipped && greeting && root);
    REQUIRE(named.Value()->SetAccessibility(Greeting(), Greeting(), AccessibleBehavior::Custom,
                                            AccessibleBehavior::Custom, true));
    REQUIRE(tipped.Value()->SetToolTipFactory({}, Greeting()));
    REQUIRE(tipped.Value()->SetAccessibility({}, {}, AccessibleBehavior::ToolTip,
                                             AccessibleBehavior::ToolTip, true));
    REQUIRE(root.Value()->TryAddSlot(named.Value(), OverlayZOrder));
    REQUIRE(root.Value()->TryAddSlot(tipped.Value(), OverlayZOrder));
    REQUIRE(root.Value()->TryAddSlot(greeting.Value(), OverlayZOrder));
    String out(allocator);

    // 트리 밖은 원문이다.
    REQUIRE(named.Value()->GetAccessibleText(out));
    CHECK(out.View() == StringView(GreetingSource));

    // 붙으면 그 창의 언어로 푼다(이름·요약·툴팁 설명·기본 텍스트).
    Application app(allocator);
    app.SetTextContextProvider(&german);
    app.SetRoot(root.Value());
    REQUIRE(named.Value()->GetAccessibleText(out));
    CHECK(out.View() == StringView(GreetingGerman));
    REQUIRE(named.Value()->GetAccessibleText(out, true));
    CHECK(out.View() == StringView(GreetingGerman));
    REQUIRE(tipped.Value()->GetAccessibleText(out));
    CHECK(out.View() == StringView(GreetingGerman));
    REQUIRE(greeting.Value()->GetAccessibleText(out));
    CHECK(out.View() == StringView(GreetingGerman));

    // 언어가 바뀌면 다음 질의가 바뀐 언어다(쥔 것은 Text다).
    app.SetTextContextProvider(&source);
    REQUIRE(named.Value()->GetAccessibleText(out));
    CHECK(out.View() == StringView(GreetingSource));
    REQUIRE(greeting.Value()->GetAccessibleText(out));
    CHECK(out.View() == StringView(GreetingSource));

    // 해석 실패는 그 요소만 원문 패턴이고 질의(그래서 부모의 자식 잇기)는 끊기지 않는다.
    Text nested = Text::FromValue("x");
    for (uint32 level = 0; level < ResolveFailureNesting; ++level) {
        nested = Text::Format(Text::FromValue("<{Inner}>"), {{"Inner", nested}});
    }

    REQUIRE(named.Value()->SetAccessibility(nested, nested, AccessibleBehavior::Custom,
                                            AccessibleBehavior::Custom, true));
    REQUIRE(named.Value()->GetAccessibleText(out));
    CHECK(out.View() == StringView("<{Inner}>"));
    REQUIRE(root.Value()->GetAccessibleText(out));
    CHECK(out.View().Contains("<{Inner}>", StringComparison::CaseSensitive));
    CHECK(out.View().Contains(GreetingSource, StringComparison::CaseSensitive));
}

TEST(UiFramework_BoundLabelAccessibleTextUsesTheHostLanguage) {
    SystemAllocator allocator;
    SwitchingTextContextProvider provider(allocator);
    provider.Set(GermanContext());
    auto shaper = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    REQUIRE(shaper && label);
    // 트리 밖에서 묶어 잠정(원문) 글자를 가진다.
    REQUIRE(label.Value()->BindText(Greeting(), shaper.Value(), FontStyle{}));
    Application app(allocator);
    app.SetTextContextProvider(&provider);
    app.SetRoot(label.Value());

    // 첫 측정 전이어도 접근성 글자는 묶인 문구를 그 창의 언어로 푼다.
    String out(allocator);
    REQUIRE(label.Value()->GetAccessibleText(out));
    CHECK(out.View() == StringView(GreetingGerman));
    CHECK(label.Value()->GetText() == StringView(GreetingSource));
}

TEST(UiFramework_TextToolTipHoldsItsText) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
    auto target = SharedPtr<Overlay>::TryMake(allocator, allocator);
    REQUIRE(shaper && target);
    const SharedPtr<TextShaper> tipShaper = shaper.Value();
    REQUIRE(SetTextToolTip(*target.Value(), allocator, tipShaper, Greeting()));
    CHECK(target.Value()->HasToolTip());

    // 툴팁 레이블은 문구에 묶인다(언어가 바뀌면 다시 푼다).
    auto tip = target.Value()->MakeToolTip();
    REQUIRE(tip);
    CHECK(shaper.Value()->styledShapes == 1);
    CHECK(shaper.Value()->lastStyle.size == DefaultToolTipStyle().text.font.size);

    // 원문 형태가 없는 문구(숫자 이력)는 단다.
    REQUIRE(SetTextToolTip(*target.Value(), allocator, tipShaper, Text::Integer(42)));
    CHECK(target.Value()->HasToolTip());

    // 빈 Text·빈 원문은 툴팁을 뗀다.
    REQUIRE(SetTextToolTip(*target.Value(), allocator, tipShaper, Text::FromValue("")));
    CHECK(!target.Value()->HasToolTip());
    REQUIRE(SetTextToolTip(*target.Value(), allocator, tipShaper, Greeting()));
    REQUIRE(SetTextToolTip(*target.Value(), allocator, tipShaper, Text()));
    CHECK(!target.Value()->HasToolTip());
}

TEST(UiFramework_ResolveFailureShowsTheSourcePattern) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    REQUIRE(shaper && label);

    // 해석 깊이 한도(TextResolveLimits::maxDepth)를 넘게 Format을 겹친다.
    Text nested = Text::FromValue("x");
    for (uint32 level = 0; level < ResolveFailureNesting; ++level) {
        nested = Text::Format(Text::FromValue("<{Inner}>"), {{"Inner", nested}});
    }

    // 실패를 숨기지 않는다: 오류를 돌려주고 원문 패턴을 보이며 묶음은 남는다.
    auto bound = label.Value()->BindText(nested, shaper.Value(), FontStyle{});
    REQUIRE(!bound);
    CHECK(bound.Error() == ErrorCode::CapacityExceeded);
    CHECK(label.Value()->GetText() == StringView("<{Inner}>"));
    CHECK(label.Value()->IsTextBound());
    CHECK(shaper.Value()->styledShapes == 1);

    // 같은 실패를 다시 만나면 같은 패턴이라 셰이핑하지 않는다.
    auto again = label.Value()->RefreshText(TextContextSnapshot::Source());
    REQUIRE(!again);
    CHECK(again.Error() == ErrorCode::CapacityExceeded);
    CHECK(shaper.Value()->styledShapes == 1);
}

TEST(UiFramework_TransformPolicyAppliesToEveryResolution) {
    SystemAllocator allocator;
    SwitchingTextContextProvider provider(allocator);
    auto shaper = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    REQUIRE(shaper && label);
    REQUIRE(label.Value()->BindText(Greeting(), shaper.Value(), FontStyle{}));
    CHECK(label.Value()->GetTransformPolicy() == TextTransformPolicy::None);

    // 묶인 뒤 바꾸면 바로 다시 셰이핑한다.
    REQUIRE(label.Value()->SetTransformPolicy(TextTransformPolicy::ToUpper));
    CHECK(label.Value()->GetText() == StringView(GreetingSourceUpper));
    CHECK(shaper.Value()->styledShapes == 2);
    // 같은 정책은 아무것도 하지 않는다.
    REQUIRE(label.Value()->SetTransformPolicy(TextTransformPolicy::ToUpper));
    CHECK(shaper.Value()->styledShapes == 2);

    // 언어가 바뀌어 다시 풀어도 대문자다.
    provider.Set(GermanContext());
    Application app(allocator);
    app.SetTextContextProvider(&provider);
    app.SetRoot(label.Value());
    REQUIRE(app.PrepareLayout(Viewport(), 1));
    CHECK(label.Value()->GetText() == StringView(GreetingGermanUpper));
    REQUIRE(label.Value()->SetTransformPolicy(TextTransformPolicy::ToLower));
    CHECK(label.Value()->GetText() == StringView(GreetingGermanLower));
    // 같은 글자로 다시 묶어도 정책이 남는다(셰이핑 생략).
    const uint32 shapes = shaper.Value()->styledShapes;
    REQUIRE(label.Value()->BindText(Greeting(), shaper.Value(), FontStyle{}));
    CHECK(label.Value()->GetText() == StringView(GreetingGermanLower));
    CHECK(shaper.Value()->styledShapes == shapes);

    // 셰이핑에 실패하면 이전 정책과 이전 글자를 둔다.
    shaper.Value()->failStyled = true;
    auto failed = label.Value()->SetTransformPolicy(TextTransformPolicy::ToUpper);
    REQUIRE(!failed);
    CHECK(failed.Error() == ErrorCode::Unsupported);
    CHECK(label.Value()->GetTransformPolicy() == TextTransformPolicy::ToLower);
    CHECK(label.Value()->GetText() == StringView(GreetingGermanLower));
    shaper.Value()->failStyled = false;

    // 묶이지 않은 글자에는 적용하지 않는다(다음 BindText부터).
    auto plain = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    REQUIRE(plain);
    REQUIRE(shaper.Value()->Shape(*plain.Value(), Text::FromValue("Plain"), 10.0f));
    REQUIRE(plain.Value()->SetTransformPolicy(TextTransformPolicy::ToUpper));
    CHECK(plain.Value()->GetText() == StringView("Plain"));
}

// 변환은 레이블을 푼 문맥의 언어 규칙을 쓴다(Localization 5.10절).
TEST(UiFramework_TransformPolicyUsesTheContextLanguage) {
    SystemAllocator allocator;
    auto turkish = TextContextSnapshot::Create(CultureTag::Parse("tr").Value(), {});
    REQUIRE(turkish);
    auto shaper = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    REQUIRE(shaper && label);
    REQUIRE(label.Value()->SetTransformPolicy(TextTransformPolicy::ToUpper));
    const Text title = Text::FromValue("diz stra\u00DFe");
    REQUIRE(label.Value()->BindText(title, shaper.Value(), FontStyle{}));
    CHECK(label.Value()->GetText() == StringView("DIZ STRASSE"));
    REQUIRE(label.Value()->RefreshText(turkish.Value()));
    CHECK(label.Value()->GetText() == StringView("D\u0130Z STRASSE"));
    REQUIRE(label.Value()->RefreshText(TextContextSnapshot::Source()));
    CHECK(label.Value()->GetText() == StringView("DIZ STRASSE"));
}

TEST(UiFramework_MenuTextsFollowTheHostLanguage) {
    SystemAllocator allocator;
    SwitchingTextContextProvider provider(allocator);
    auto shaper = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
    auto widget = SharedPtr<Overlay>::TryMake(allocator, allocator);
    REQUIRE(shaper && widget);
    const SharedPtr<TextShaper> menuShaper = shaper.Value();
    Application app(allocator);
    app.SetTextContextProvider(&provider);
    auto context = SharedPtr<MenuContext>::TryMake(
        allocator, allocator, app,
        MenuLabelFactory::CreateLambda(
            [&allocator, menuShaper](const Text& text, const FontStyle& font) noexcept {
                return MakeStyledLabel(allocator, menuShaper, text, font);
            }));
    REQUIRE(context);

    // 묶음 제목 · 항목(툴팁) · 위젯 줄이다. 빈 제목은 두지 않는다.
    MenuBuilder menu(context.Value(), nullptr);
    menu.BeginSection(Text::FromValue(""));
    menu.BeginSection(Greeting());
    menu.AddEntry(Greeting(), {.toolTip = Greeting()});
    menu.AddWidget(Greeting(), widget.Value());
    auto panel = menu.MakePanel();
    REQUIRE(panel);
    REQUIRE(panel.Value()->ChildCount() == 3);
    TextLabel* heading = FindLabel(*panel.Value()->ChildAt(0));
    auto* row = StaticElementCast<MenuRow>(panel.Value()->ChildAt(1));
    TextLabel* caption = FindLabel(*panel.Value()->ChildAt(2));
    REQUIRE(heading && caption);
    CHECK(heading->IsTextBound() && caption->IsTextBound());
    CHECK(heading->GetText() == StringView(GreetingSourceUpper));

    // 언어가 바뀌면 메뉴를 다시 짓지 않아도 다음 측정이 새 언어로 푼다(제목은 대문자 유지).
    app.SetRoot(panel.Value());
    REQUIRE(app.PrepareLayout(Viewport(), 1));
    provider.Set(GermanContext());
    REQUIRE(app.PrepareLayout(Viewport(), 1));
    CHECK(heading->GetText() == StringView(GreetingGermanUpper));
    CHECK(row->LabelText() == StringView(GreetingGerman));
    CHECK(caption->GetText() == StringView(GreetingGerman));

    // 항목 툴팁은 문구를 쥐고 열 때 묶는다.
    REQUIRE(row->HasToolTip());
    auto tip = row->MakeToolTip();
    REQUIRE(tip);
    TextLabel* tipLabel = FindLabel(*tip.Value());
    REQUIRE(tipLabel);
    CHECK(tipLabel->IsTextBound());
    REQUIRE(tipLabel->RefreshText(GermanContext()));
    CHECK(tipLabel->GetText() == StringView(GreetingGerman));
}

// 나란한 열은 메뉴 한 칸에 들고 폭이 같다. 하위 메뉴가 있는 명령은 단축키를 대문자로 보인다.
TEST(UiFramework_MenuColumnsAndCommandSubMenu) {
    SystemAllocator allocator;
    SwitchingTextContextProvider provider(allocator);
    auto shaper = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    const SharedPtr<TextShaper> menuShaper = shaper.Value();
    Application app(allocator);
    app.SetTextContextProvider(&provider);
    auto context = SharedPtr<MenuContext>::TryMake(
        allocator, allocator, app,
        MenuLabelFactory::CreateLambda(
            [&allocator, menuShaper](const Text& text, const FontStyle& font) noexcept {
                return MakeStyledLabel(allocator, menuShaper, text, font);
            }));
    REQUIRE(context);

    constexpr Guid SnapId{1, 2};
    CommandSet set(allocator);
    REQUIRE(set.Add(SnapId, Text::FromValue("Snap To Grid"), {},
                    {{.key = input::Key::K, .shift = true}, {}}));
    BindingManager bindings(allocator);
    CommandList commands(allocator, set, bindings);
    REQUIRE(commands.Map(SnapId, {.execute = Delegate<void()>::CreateLambda([]() noexcept {})}));

    const MenuFill columns[] = {MenuFill::CreateLambda([](MenuBuilder& column) noexcept {
                                    column.AddEntry(Text::FromValue("A rather long entry"), {});
                                    column.AddEntry(Text::FromValue("Second"), {});
                                    return Result<void>::Success();
                                }),
                                MenuFill::CreateLambda([](MenuBuilder& column) noexcept {
                                    column.AddEntry(Text::FromValue("B"), {});
                                    return Result<void>::Success();
                                })};
    MenuBuilder menu(context.Value(), nullptr);
    menu.AddCommandSubMenu(SnapId, commands, MenuFill::CreateLambda([](MenuBuilder&) noexcept {
                               return Result<void>::Success();
                           }),
                           MenuCheckKind::Check, {}, Text::FromValue("Location"));
    menu.AddColumns(columns);
    auto panel = menu.MakePanel();
    REQUIRE(panel);
    REQUIRE(panel.Value()->ChildCount() == 2);
    auto* row = StaticElementCast<MenuRow>(panel.Value()->ChildAt(0));
    app.SetRoot(panel.Value());
    REQUIRE(app.PrepareLayout(Viewport(), 1));
    CHECK(row->LabelText() == StringView("Location"));
    CHECK(row->KeybindingText().IsIdentical(
        KeyChordText({.key = input::Key::K, .shift = true}).Value().ToUpper()));

    const Element* grid = panel.Value()->ChildAt(1)->ChildAt(0);
    REQUIRE(grid->ChildCount() == 2);
    const Geometry& left = grid->ChildAt(0)->GetGeometry();
    const Geometry& right = grid->ChildAt(1)->GetGeometry();
    CHECK(left.size.x > 0.0f);
    CHECK(left.size.x == right.size.x);
    CHECK(left.size.y == right.size.y);
}

TEST(UiFramework_MenuSectionsWithoutItemsLeaveNothing) {
    SystemAllocator allocator;
    SwitchingTextContextProvider provider(allocator);
    auto shaper = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    const SharedPtr<TextShaper> menuShaper = shaper.Value();
    Application app(allocator);
    app.SetTextContextProvider(&provider);
    auto context = SharedPtr<MenuContext>::TryMake(
        allocator, allocator, app,
        MenuLabelFactory::CreateLambda(
            [&allocator, menuShaper](const Text& text, const FontStyle& font) noexcept {
                return MakeStyledLabel(allocator, menuShaper, text, font);
            }));
    REQUIRE(context);

    // 맨 앞·가운데·맨 끝의 빈 묶음은 제목도 구분선도 남기지 않는다. 남는 것은 [제목, 항목,
    // 구분선, 제목, 항목]이다.
    MenuBuilder menu(context.Value(), nullptr);
    menu.BeginSection(Greeting());
    menu.BeginSection(Greeting());
    menu.AddEntry(Greeting(), {});
    menu.BeginSection(Greeting());
    menu.BeginSection(Greeting());
    menu.AddEntry(Greeting(), {});
    menu.BeginSection(Greeting());
    auto panel = menu.MakePanel();
    REQUIRE(panel);
    REQUIRE(panel.Value()->ChildCount() == 5);
    CHECK(FindLabel(*panel.Value()->ChildAt(0)) != nullptr);
    CHECK(panel.Value()->ChildAt(1)->IsA<MenuRow>());
    CHECK(panel.Value()->ChildAt(2)->IsA<MenuSeparator>());
    CHECK(FindLabel(*panel.Value()->ChildAt(3)) != nullptr);
    CHECK(panel.Value()->ChildAt(4)->IsA<MenuRow>());
}

TEST(UiFramework_ControlTextsFollowTheHostLanguage) {
    SystemAllocator allocator;
    SwitchingTextContextProvider provider(allocator);
    auto shaper = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
    auto column = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    REQUIRE(shaper && column);
    const SharedPtr<TextShaper> controlShaper = shaper.Value();
    auto header = SharedPtr<HeaderRow>::TryMake(allocator, allocator, controlShaper);
    auto error = SharedPtr<InlineErrorText>::TryMake(allocator, allocator, controlShaper);
    auto hint = SharedPtr<ErrorHint>::TryMake(allocator, allocator, controlShaper);
    auto link = SharedPtr<Hyperlink>::TryMake(allocator, allocator, controlShaper);
    REQUIRE(header && error && hint && link);
    REQUIRE(header.Value()->Initialize(PlainFontSize));
    REQUIRE(header.Value()->AddColumn({.id = "Name", .label = Greeting(), .toolTip = Greeting()}));
    REQUIRE(error.Value()->Initialize(PlainFontSize));
    REQUIRE(error.Value()->SetError(Greeting()));
    REQUIRE(hint.Value()->Initialize());
    REQUIRE(hint.Value()->SetError(Greeting()));
    REQUIRE(link.Value()->Initialize({.text = Greeting(), .fontSize = PlainFontSize}));
    REQUIRE(column.Value()->TryAddSlot(header.Value(), {}));
    REQUIRE(column.Value()->TryAddSlot(error.Value(), {}));
    REQUIRE(column.Value()->TryAddSlot(hint.Value(), {}));
    REQUIRE(column.Value()->TryAddSlot(link.Value(), {}));
    TextLabel* headerLabel = FindLabel(*header.Value());
    TextLabel* errorLabel = FindLabel(*error.Value());
    REQUIRE(headerLabel && errorLabel);
    CHECK(headerLabel->IsTextBound() && errorLabel->IsTextBound());
    // 오류 문구는 Text 그대로다(풀린 글자가 아니다).
    CHECK(error.Value()->Error().SourcePattern() == StringView(GreetingSource));
    CHECK(hint.Value()->Error().SourcePattern() == StringView(GreetingSource));

    // 언어가 바뀌면 다시 짓지 않아도 다음 측정이 새 언어로 푼다.
    Application app(allocator);
    app.SetTextContextProvider(&provider);
    app.SetRoot(column.Value());
    REQUIRE(app.PrepareLayout(Viewport(), 1));
    CHECK(headerLabel->GetText() == StringView(GreetingSource));
    provider.Set(GermanContext());
    REQUIRE(app.PrepareLayout(Viewport(), 1));
    CHECK(headerLabel->GetText() == StringView(GreetingGerman));
    CHECK(errorLabel->GetText() == StringView(GreetingGerman));
    CHECK(link.Value()->GetText() == StringView(GreetingGerman));
    // 오류 표지의 접근성 글자도 질의 때 그 창의 언어로 풀린다.
    String out(allocator);
    REQUIRE(hint.Value()->GetAccessibleText(out));
    CHECK(out.View() == StringView(GreetingGerman));
    REQUIRE(link.Value()->GetAccessibleText(out));
    CHECK(out.View() == StringView(GreetingGerman));
    // 머리 툴팁은 열 때 그 창의 언어로 묶는다(툴팁은 머리 칸 — 레이블의 조상 — 에 달린다).
    Element* headCell = headerLabel->Parent();
    while (headCell != nullptr && !headCell->HasToolTip()) {
        headCell = headCell->Parent();
    }

    REQUIRE(headCell);
    auto headTip = headCell->MakeToolTip();
    REQUIRE(headTip);
    TextLabel* headTipLabel = FindLabel(*headTip.Value());
    REQUIRE(headTipLabel && headTipLabel->IsTextBound());
    REQUIRE(headTipLabel->RefreshText(GermanContext()));
    CHECK(headTipLabel->GetText() == StringView(GreetingGerman));

    // 빈 문구는 오류를 지운다(무효 Text와 빈 원문 Invariant 모두).
    REQUIRE(error.Value()->SetError(Text::FromValue("")));
    CHECK(!error.Value()->HasError() && error.Value()->Error().IsEmpty());
    REQUIRE(error.Value()->SetError(Greeting()));
    REQUIRE(error.Value()->SetError(Text()));
    CHECK(!error.Value()->HasError());
    REQUIRE(hint.Value()->SetError(Text::FromValue("")));
    CHECK(!hint.Value()->HasError());
    // 하이퍼링크의 빈 문구는 InvalidArgument다(앞 문구를 둔다).
    CHECK(link.Value()->SetText(Text()).Error() == ErrorCode::InvalidArgument);
    CHECK(link.Value()->SetText(Text::FromValue("")).Error() == ErrorCode::InvalidArgument);
    CHECK(link.Value()->GetText() == StringView(GreetingGerman));
}

// 입력 부품 문구(Docs/Design/Localization 9.2b절 LZ2b4b2a): 콤보 표시 문구·검색 힌트·입력 팝업
// 라벨과 힌트·펼침 영역 제목·끌기 장식 글자는 Text로 쥐고 언어 전환을 따르고, 숫자 칸 미정 문구는
// 그 창의 언어로 다시 채우며, 벡터 성분 이름은 툴팁 앞말 Text가 된다.
TEST(UiFramework_InputTextsFollowTheHostLanguage) {
    SystemAllocator allocator;
    SwitchingTextContextProvider provider(allocator);
    auto shaper = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
    auto column = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    REQUIRE(shaper && column);
    const SharedPtr<TextShaper> inputShaper = shaper.Value();
    auto combo = SharedPtr<TextComboBox>::TryMake(allocator, allocator, inputShaper);
    auto search = SharedPtr<SearchBox>::TryMake(allocator, allocator, inputShaper, Platform{});
    auto popup = SharedPtr<TextEntryPopup>::TryMake(allocator, allocator, inputShaper, Platform{});
    auto area = SharedPtr<ExpandableArea>::TryMake(allocator, allocator, inputShaper);
    auto decorator = SharedPtr<DragDecorator>::TryMake(allocator, allocator, inputShaper);
    auto entry = SharedPtr<NumericEntryBox>::TryMake(allocator, allocator, inputShaper, Platform{});
    auto vector = SharedPtr<VectorInputBox>::TryMake(allocator, allocator, inputShaper, Platform{});
    REQUIRE(combo && search && popup && area && decorator && entry && vector);
    const StringView options[] = {"first", "second"};
    REQUIRE(combo.Value()->Initialize({.options = options,
                                       .selected = 0,
                                       .fontSize = PlainFontSize,
                                       .labelFor = TextComboBox::LabelFactory::CreateLambda(
                                           [](usize) noexcept { return Greeting(); })}));
    REQUIRE(search.Value()->Initialize({.hint = Greeting(), .fontSize = PlainFontSize}));
    REQUIRE(popup.Value()->Initialize(
        {.label = Greeting(), .hint = Greeting(), .fontSize = PlainFontSize}));
    REQUIRE(area.Value()->Initialize({.title = Greeting(), .fontSize = PlainFontSize}));
    REQUIRE(decorator.Value()->Initialize({.text = Greeting(), .fontSize = PlainFontSize}));
    REQUIRE(entry.Value()->Initialize(PlainFontSize, false));
    REQUIRE(entry.Value()->SetUndeterminedText(Greeting()));
    auto entryLabel = NumericEntryBox::MakeLabel(allocator, inputShaper, Greeting(), PlainFontSize,
                                                 ColorRef::FromTheme(ThemeSlot::White),
                                                 ColorRef::FromTheme(ThemeSlot::Primary));
    REQUIRE(entryLabel);
    REQUIRE(entry.Value()->SetLabel(entryLabel.Value(), NumericLabelLocation::Outside));
    CHECK(NumericEntryBox::MakeLabel(allocator, inputShaper, Text(), PlainFontSize,
                                     ColorRef::FromTheme(ThemeSlot::White),
                                     ColorRef::FromTheme(ThemeSlot::Primary))
              .Error() == ErrorCode::InvalidArgument);
    REQUIRE(vector.Value()->Initialize(PlainFontSize, {}));
    REQUIRE(vector.Value()->SetComponentName(0, Greeting()));
    const SharedPtr<Element> parts[] = {combo.Value(), search.Value(),    popup.Value(),
                                        area.Value(),  decorator.Value(), entry.Value(),
                                        vector.Value()};
    for (const SharedPtr<Element>& part : parts) {
        REQUIRE(column.Value()->TryAddSlot(part, {}));
    }

    TextLabel* comboLabel = FindLabel(*combo.Value());
    TextLabel* popupLabel = FindLabel(*popup.Value());
    TextLabel* areaLabel = FindLabel(*area.Value());
    REQUIRE(comboLabel && popupLabel && areaLabel);
    CHECK(comboLabel->IsTextBound() && popupLabel->IsTextBound() && areaLabel->IsTextBound());
    // 힌트는 Text 그대로 쥔다.
    CHECK(search.Value()->Box()->Editor().HintText().SourcePattern() == StringView(GreetingSource));
    CHECK(popup.Value()->Box()->Editor().HintText().SourcePattern() == StringView(GreetingSource));
    CHECK(entry.Value()->TextBox()->Editor().GetText() == StringView(GreetingSource));

    Application app(allocator);
    app.SetTextContextProvider(&provider);
    app.SetRoot(column.Value());
    REQUIRE(app.PrepareLayout(Viewport(), 1));
    CHECK(comboLabel->GetText() == StringView(GreetingSource));
    provider.Set(GermanContext());
    REQUIRE(app.PrepareLayout(Viewport(), 1));
    CHECK(comboLabel->GetText() == StringView(GreetingGerman));
    CHECK(popupLabel->GetText() == StringView(GreetingGerman));
    CHECK(areaLabel->GetText() == StringView(GreetingGerman));
    CHECK(decorator.Value()->GetText() == StringView(GreetingGerman));
    CHECK(entry.Value()->TextBox()->Editor().GetText() == StringView(GreetingGerman));
    TextLabel* entryGlyphs = FindLabel(*entryLabel.Value());
    REQUIRE(entryGlyphs);
    CHECK(entryGlyphs->GetText() == StringView(GreetingGerman));
    // 편집 상자 힌트 레이블도 다시 푼다.
    CHECK(ContainsLabelText(*search.Value()->Box(), GreetingGerman));
    CHECK(ContainsLabelText(*popup.Value()->Box(), GreetingGerman));
    // 성분 이름은 툴팁 앞말 문구가 된다("{Name}: " — 툴팁을 만들 때 그 창의 언어로 푼다).
    NumericEntryBox* first = vector.Value()->Entry(0);
    REQUIRE(first);
    auto tip = first->MakeToolTip();
    REQUIRE(tip);
    TextLabel* tipLabel = FindLabel(*tip.Value());
    REQUIRE(tipLabel);
    CHECK(tipLabel->GetText().Contains("Hallo: "));
    // 빈 이름은 앞말이 없다.
    REQUIRE(vector.Value()->SetComponentName(0, Text()));
    CHECK(first->ToolTipPrefix().IsEmpty());
    // 값이 생기면 미정 문구 대신 값이다(언어 전환이 값을 덮지 않는다).
    REQUIRE(entry.Value()->SetValue(2.0));
    String valueText(allocator);
    REQUIRE(valueText.TryAssign(entry.Value()->TextBox()->Editor().GetText()));
    CHECK(valueText.View() != StringView(GreetingGerman));
    provider.Set(TextContextSnapshot::Source());
    REQUIRE(app.PrepareLayout(Viewport(), 1));
    CHECK(entry.Value()->TextBox()->Editor().GetText() == valueText.View());
    // 콤보 표시 문구가 무효면 그 칸을 만들지 못한다.
    auto broken = SharedPtr<TextComboBox>::TryMake(allocator, allocator, inputShaper);
    REQUIRE(broken);
    CHECK(broken.Value()
              ->Initialize({.options = options,
                            .selected = 0,
                            .labelFor = TextComboBox::LabelFactory::CreateLambda(
                                [](usize) noexcept { return Text(); })})
              .Error() == ErrorCode::InvalidArgument);
}

// 세그먼트 글자·툴팁(Docs/Design/Localization 9.2b절 LZ2b4b2b): 칸 레이블은 묶여 언어 전환을
// 따르고, 툴팁은 열 때 묶으며, 접근성 이름(키보드 자리 칸의 툴팁)도 그 창의 언어로 풀린다.
TEST(UiFramework_SegmentTextsFollowTheHostLanguage) {
    SystemAllocator allocator;
    SwitchingTextContextProvider provider(allocator);
    auto shaper = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    const SharedPtr<TextShaper> segmentShaper = shaper.Value();
    auto control = SharedPtr<SegmentedControl>::TryMake(allocator, allocator, segmentShaper);
    REQUIRE(control);
    const SegmentOption options[] = {
        {.value = 0, .text = Greeting(), .toolTip = Greeting()},
        {.value = 1, .text = Text::FromValue("Plain"), .toolTip = Text::FromValue("")}};
    REQUIRE(control.Value()->Initialize({.options = options}));
    CheckBox* first = control.Value()->Segment(0);
    REQUIRE(first);
    TextLabel* label = FindLabel(*first);
    REQUIRE(label && label->IsTextBound());
    // 빈 툴팁 문구인 칸은 툴팁이 없다.
    REQUIRE(control.Value()->Segment(1));
    CHECK(!control.Value()->Segment(1)->HasToolTip());

    Application app(allocator);
    app.SetTextContextProvider(&provider);
    app.SetRoot(control.Value());
    REQUIRE(app.PrepareLayout(Viewport(), 1));
    CHECK(label->GetText() == StringView(GreetingSource));
    provider.Set(GermanContext());
    REQUIRE(app.PrepareLayout(Viewport(), 1));
    CHECK(label->GetText() == StringView(GreetingGerman));
    String out(allocator);
    REQUIRE(control.Value()->GetAccessibleText(out));
    CHECK(out.View() == StringView(GreetingGerman));
    REQUIRE(first->HasToolTip());
    auto tip = first->MakeToolTip();
    REQUIRE(tip);
    TextLabel* tipLabel = FindLabel(*tip.Value());
    REQUIRE(tipLabel && tipLabel->IsTextBound());
    REQUIRE(tipLabel->RefreshText(GermanContext()));
    CHECK(tipLabel->GetText() == StringView(GreetingGerman));
    // 툴팁은 칸의 접근성 설명이기도 하다(이름을 툴팁 설명으로 읽게 한다).
    REQUIRE(first->SetAccessibility({}, {}, AccessibleBehavior::ToolTip, AccessibleBehavior::Auto,
                                    false));
    REQUIRE(first->GetAccessibleText(out));
    CHECK(out.View() == StringView(GreetingGerman));
    // 키보드 자리 칸에 툴팁이 없으면 접근성 이름은 자식 글자 잇기다.
    const uint64 second = 1;
    REQUIRE(control.Value()->SetValues(Span<const uint64>(&second, 1)));
    REQUIRE(control.Value()->GetAccessibleText(out));
    CHECK(out.View().Contains("Plain"));
}

TEST(UiFramework_HostWithoutProviderKeepsUnboundLabels) {
    SystemAllocator allocator;
    const TextContextProviderScope noProvider(nullptr);
    auto shaper = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    REQUIRE(shaper && label);
    REQUIRE(shaper.Value()->Shape(*label.Value(), Text::FromValue("Plain"), 10.0f));

    // 묶인 문구가 없으면 문맥 없는 호스트에서 재도 문제가 없다(Fatal은 묶인 레이블을 재거나 표시
    // 문구를 푸는 질의 — 접근성 글자 등).
    Application app(allocator);
    app.SetRoot(label.Value());
    REQUIRE(app.PrepareLayout(Viewport(), 1));
    CHECK(!HostOf(*label.Value()).TextContext().IsValid());
    CHECK(HostOf(*label.Value()).TextRevision() == 0);
    CHECK(label.Value()->GetText() == StringView("Plain"));
}

TEST(UiFramework_TextContextContractViolationsAreFatal) {
    CheckFatal("bound-label-without-context",
               "A bound text label was laid out under a UI host without a text context provider");
    CheckFatal("provider-returns-invalid", "A text context provider returned an invalid context");
    CheckFatal("display-text-without-context",
               "A display text was resolved under a UI host without a text context provider");
    CheckFatal("accessible-text-without-context",
               "A display text was resolved under a UI host without a text context provider");
    CheckFatal("provisional-label-painted",
               "A bound text label was painted before it was resolved against its text context");
}

// 실제 툴팁 층(Docs/Design/Localization 9.2c절 LZ2c4): Application이 연 툴팁의 묶인 레이블은 열린
// 채 창 언어가 바뀌면 다음 프레임에 번역 글자로 바뀐다(툴팁 층도 같은 호스트 문맥을 받는다).
TEST(UiFramework_OpenToolTipFollowsTheHostLanguage) {
    SystemAllocator allocator;
    // 공급자는 Application보다 오래 산다(먼저 선언).
    SwitchingTextContextProvider provider(allocator);
    auto shaper = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
    auto owner = SharedPtr<Button>::TryMake(allocator, allocator);
    REQUIRE(shaper && owner);
    SharedPtr<TextLabel> tipLabel;
    REQUIRE(owner.Value()->SetToolTipFactory(
        Element::ToolTipFactory::CreateLambda(
            [&allocator, &shaper, &tipLabel]() noexcept -> Result<SharedPtr<Element>> {
                auto made = MakePlainLabel(allocator, shaper.Value(), Greeting(), PlainFontSize);
                if (!made) {
                    return Result<SharedPtr<Element>>::Failure(made.Error());
                }

                tipLabel = made.Value();
                return Result<SharedPtr<Element>>::Success(made.Value());
            }),
        Greeting()));

    Application app(allocator);
    app.SetTextContextProvider(&provider);
    app.SetRoot(owner.Value());
    contextToolTipClock = 0;
    app.SetClock(ClockFunction::CreateStatic(&ReadContextToolTipClock));
    REQUIRE(app.SetToolTipTiming(ContextToolTipDelay, 0));
    const Geometry area = Geometry::Root(ContextToolTipView, {});
    REQUIRE(app.UpdatePaintCache(area, 1));
    REQUIRE(app.RoutePointer({PointerEventType::Move, ContextToolTipPointer}));
    contextToolTipClock = ContextToolTipOpened;
    app.BeginFrame();
    REQUIRE(app.UpdatePaintCache(area, 1));
    REQUIRE(app.IsToolTipOpen(0) && tipLabel);
    CHECK(tipLabel->GetText() == StringView(GreetingSource));

    provider.Set(GermanContext());
    contextToolTipClock = ContextToolTipLater;
    app.BeginFrame();
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(app.IsToolTipOpen(0));
    CHECK(tipLabel->GetText() == StringView(GreetingGerman));
    app.CloseToolTip(0);
    app.SetClock({});
    app.Shutdown();
}

} // namespace text_label_context_tests_file

} // namespace rocks::ui
