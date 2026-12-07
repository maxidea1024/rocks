#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/Catalog.h>
#include <Localization/TextContext.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiWindowHost/Window/UiWindowSet.h>

// 창 집합의 해석 문맥 공급자다(Docs/Design/Localization 9.2a절): 건 공급자가 지금 창과 나중에
// 더한 창의 Application에 걸리고, 문맥이 바뀌면 다음 Step에서 창마다 묶인 레이블이 다시 풀린다.
// OS 창 대신 가짜 창을 쓴다.

namespace rocks::ui {

namespace window_text_context_tests_file {

namespace {

constexpr uint32 TextFakeWidth = 320;
constexpr uint32 TextFakeHeight = 200;
constexpr TextId GreetingId{0x4C5A3241554957ULL, 1};
constexpr uint64 GreetingRevision = 2;
constexpr char GreetingSource[] = "Hello";
constexpr char GreetingGerman[] = "Hallo";
constexpr float ClusterAdvance = 8.0f;

class FakeTextWindow final : public platform::Window {
public:
    void TakeEvents(input::InputQueue&) noexcept override {
    }

    bool IsCloseRequested() const noexcept override {
        return false;
    }

    void ClearCloseRequest() noexcept override {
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
        return false;
    }

    platform::NativeWindowHandle NativeHandle() const noexcept override {
        return {};
    }

    Result<void> SetTitle(StringView) noexcept override {
        return Result<void>::Success();
    }

    Result<void> SetOsFileDropHandler(OsFileDropHandler&&) noexcept override {
        return Result<void>::Success();
    }

    Result<void> SetOsFileDragHandler(OsFileDragHandler&&) noexcept override {
        return Result<void>::Success();
    }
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
        return ShapeView(label, resolved, style.size);
    }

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
    const CatalogEntry entries[] = {{GreetingId, GreetingRevision, GreetingGerman}};
    auto catalog = CatalogSnapshot::Create("de", 1, Span<const CatalogEntry>(entries));
    if (!catalog) {
        platform::Fatal("The test German catalog could not be created");
    }

    auto context = TextContextSnapshot::Create(Span<const CatalogSnapshot>(&catalog.Value(), 1));
    if (!context) {
        platform::Fatal("The test German context could not be created");
    }

    return Move(context.Value());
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
    auto firstNative = UniquePtr<FakeTextWindow>::TryMake(allocator);
    auto secondNative = UniquePtr<FakeTextWindow>::TryMake(allocator);
    REQUIRE(shaper && first && second && firstNative && secondNative);
    REQUIRE(first.Value()->BindText(Greeting(), shaper.Value(), FontStyle{}));
    REQUIRE(second.Value()->BindText(Greeting(), shaper.Value(), FontStyle{}));

    // 이미 있는 창에 건다.
    auto firstWindow = windows.Add(UniquePtr<platform::Window>(Move(firstNative.Value())),
                                   first.Value(), "First");
    REQUIRE(firstWindow);
    windows.SetTextContextProvider(&provider);
    REQUIRE(windows.Step());
    CHECK(first.Value()->GetText() == StringView(GreetingGerman));

    // 나중에 더한 창도 같은 공급자를 받는다.
    auto secondWindow = windows.Add(UniquePtr<platform::Window>(Move(secondNative.Value())),
                                    second.Value(), "Second");
    REQUIRE(secondWindow);
    REQUIRE(windows.Step());
    CHECK(second.Value()->GetText() == StringView(GreetingGerman));

    // 언어 전환은 다음 Step에서 두 창에 다 닿는다.
    provider.Set(TextContextSnapshot::Source());
    REQUIRE(windows.Step());
    CHECK(first.Value()->GetText() == StringView(GreetingSource));
    CHECK(second.Value()->GetText() == StringView(GreetingSource));
}

} // namespace window_text_context_tests_file

} // namespace rocks::ui
