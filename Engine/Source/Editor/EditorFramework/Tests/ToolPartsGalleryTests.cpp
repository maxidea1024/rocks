#include "../Private/Shell/ToolPartsGallery.h"

#include <EditorFramework/Panels/PanelContext.h>
#include <EditorFramework/Shell/ShellExtensions.h>

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShapeRun.h>
#include <UiFramework/Text/TextShaper.h>

// 부품 갤러리 시험이다(Docs/Design/RocksStrata/29-Inspector 29.8절 ST6e1): 쪽 등록 오류·같은
// id·토큰 놓기와 알림, 갤러리가 쪽 목록을 고르기에 보이고 고르기가 내용을 만들며 바꾸면 앞 내용을
// 놓음, 보고 있던 쪽을 놓으면 그 자리 다음 쪽·없으면 안내 글, 만들기 실패는 안내 글, 셸 self-test
// 검사(쪽마다 만들어 selfCheck — 끝나면 처음 쪽).
using namespace rocks;

namespace tool_parts_gallery_tests_file {

using editor::GalleryPageExtension;
using editor::PanelContentFactory;
using editor::PanelContext;
using editor::PanelLabelFactory;
using editor::PanelSelfCheck;
using editor::PanelSelfCheckContext;
using editor::ShellExtensions;
using editor::ShellExtensionToken;
using editor::ShellGalleryListener;
using editor::ToolPartsGallery;

namespace {

constexpr StringView FirstId = "First";
constexpr StringView SecondId = "Second";
constexpr StringView ThirdId = "Third";
constexpr StringView BrokenId = "Broken";
constexpr TextLiteral HintText = Loc("ToolPartsGalleryTests.Hint", "No parts yet.");
constexpr TextLiteral FailedText =
    Loc("ToolPartsGalleryTests.Failed", "The page could not be built.");
constexpr TextLiteral TestPageName = Loc("ToolPartsGalleryTests.Page", "Test Page");
constexpr float GalleryTestGlyphAdvance = 7.0f;
constexpr Vec2 GalleryTestSize{640.0f, 480.0f};

// 코드 포인트마다 같은 폭으로 자르는 시험 shaper다(고르기 머리 글자).
class GalleryTestShaper final : public ui::TextShaper {
public:
    explicit GalleryTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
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
        return ShapePlain(label, plain, runs.IsEmpty() ? ui::SmallFontSize : runs[0].font.size);
    }

private:
    Result<void> ShapePlain(ui::TextLabel& label, StringView plain, float size) noexcept {
        Array<text::TextCluster> clusters(allocator_);
        for (usize i = 0; i < plain.ByteCount(); ++i) {
            // 이어지는 UTF-8 byte는 앞 클러스터에 붙인다(말줄임 표지 "…").
            const bool continuation = (static_cast<uint8>(plain.Data()[i]) & 0xC0) == 0x80;
            if (continuation && !clusters.IsEmpty()) {
                clusters[clusters.Size() - 1].byteEnd = i + 1;
                continue;
            }

            if (auto added =
                    clusters.TryPushBack({.byteEnd = i + 1, .advance = GalleryTestGlyphAdvance});
                !added) {
                return added;
            }
        }

        return label.SetShapedText(plain, clusters.View(), {}, size + 4, false);
    }

    Allocator& allocator_;
};

// 쪽 하나의 기록이다.
struct PageCounters {
    uint32 made = 0;
    uint32 checked = 0;
    bool fails = false;
    // 마지막으로 만든 내용이다(놓였는지 본다).
    WeakPtr<ui::Element> last;
};

struct ListenCounter final : ShellGalleryListener {
    void OnGalleryPagesChanged() noexcept override {
        ++changed;
    }

    uint32 changed = 0;
};

PanelLabelFactory MakeLabels(Allocator& allocator) noexcept {
    Allocator* labels = &allocator;
    return PanelLabelFactory::CreateLambda(
        [labels](const Text&, const ui::FontStyle&) noexcept -> Result<SharedPtr<ui::TextLabel>> {
            return SharedPtr<ui::TextLabel>::TryMake(*labels, *labels);
        });
}

GalleryPageExtension MakePage(StringView id, PageCounters& counters) noexcept {
    PageCounters* target = &counters;
    return GalleryPageExtension{
        .id = id,
        .displayName = TestPageName,
        .owner = "TestModule",
        .makeContent = PanelContentFactory::CreateLambda(
            [target](const PanelContext& context) noexcept -> Result<SharedPtr<ui::Element>> {
                ++target->made;
                if (target->fails) {
                    return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::InvalidArgument);
                }

                auto frame = SharedPtr<ui::Frame>::TryMake(context.allocator, context.allocator);
                if (!frame) {
                    return Result<SharedPtr<ui::Element>>::Failure(frame.Error());
                }

                target->last = WeakPtr<ui::Element>(SharedPtr<ui::Element>(frame.Value()));
                return Result<SharedPtr<ui::Element>>::Success(frame.Value());
            }),
        .lease = {},
        .selfCheck = PanelSelfCheck::CreateLambda(
            [target](ui::Element&, const PanelSelfCheckContext&) noexcept {
                ++target->checked;
                return true;
            })};
}

// 갤러리 하나를 세우는 장면이다(쪽 등록은 시험이 한다).
struct GalleryScene {
    explicit GalleryScene(Allocator& allocator) noexcept
        : extensions(allocator), labels(MakeLabels(allocator)) {
        auto made = SharedPtr<GalleryTestShaper>::TryMake(allocator, allocator);
        if (made) {
            shaper = made.Value();
        }
    }

    Result<SharedPtr<ToolPartsGallery>> Make(Allocator& allocator) noexcept {
        const PanelContext context{.allocator = allocator, .shaper = shaper};
        auto gallery =
            SharedPtr<ToolPartsGallery>::TryMake(allocator, allocator, extensions, context, labels,
                                                 Vec4{4, 4, 4, 4}, HintText, FailedText);
        if (!gallery) {
            return gallery;
        }

        if (auto ready = gallery.Value()->Initialize(); !ready) {
            return Result<SharedPtr<ToolPartsGallery>>::Failure(ready.Error());
        }

        return gallery;
    }

    ShellExtensions extensions;
    PanelLabelFactory labels;
    SharedPtr<ui::TextShaper> shaper;
};

} // namespace

TEST(ToolPartsGallery_RegisterPages) {
    SystemAllocator allocator;
    ShellExtensions extensions(allocator);
    PageCounters first;
    ListenCounter listener;
    REQUIRE(extensions.AddGalleryListener(listener));
    CHECK(extensions.AddGalleryListener(listener).Error() == ErrorCode::AlreadyExists);

    // 잘못된 등록: 빈 id·빈 표시 이름·내용 함수 없음.
    CHECK(extensions.RegisterGalleryPage(MakePage({}, first)).Error() ==
          ErrorCode::InvalidArgument);
    GalleryPageExtension unnamed = MakePage(FirstId, first);
    unnamed.displayName = Text();
    auto unnamedRegistered = extensions.RegisterGalleryPage(Move(unnamed));
    CHECK(!unnamedRegistered && unnamedRegistered.Error() == ErrorCode::InvalidArgument);
    GalleryPageExtension blank = MakePage(FirstId, first);
    blank.displayName = Text::FromValue("");
    auto blankRegistered = extensions.RegisterGalleryPage(Move(blank));
    CHECK(!blankRegistered && blankRegistered.Error() == ErrorCode::InvalidArgument);
    GalleryPageExtension empty = MakePage(FirstId, first);
    empty.makeContent = {};
    CHECK(extensions.RegisterGalleryPage(Move(empty)).Error() == ErrorCode::InvalidArgument);
    CHECK(extensions.GalleryPageCount() == 0 && listener.changed == 0);

    auto token = extensions.RegisterGalleryPage(MakePage(FirstId, first));
    REQUIRE(token);
    CHECK(listener.changed == 1);
    CHECK(extensions.RegisterGalleryPage(MakePage(FirstId, first)).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(extensions.GalleryPageCount() == 1 && extensions.GalleryPageIdAt(0) == FirstId);
    const Text expectedName = TestPageName;
    CHECK(extensions.GalleryPageNameAt(0).IsIdentical(expectedName));
    CHECK(extensions.GalleryPageIdAt(1).IsEmpty() && extensions.GalleryPageNameAt(1).IsEmpty());
    // 쪽 ID는 패널 ID와 따로다(같은 id 패널이 있어도 쪽 등록은 된다 — 쪽끼리만 겹침 검사).
    CHECK(extensions.PanelCount() == 0);

    // 쪽 만들기와 검사 중계.
    const PanelContext context{.allocator = allocator, .shaper = {}};
    auto content = extensions.MakeGalleryPage(FirstId, context);
    REQUIRE(content);
    CHECK(first.made == 1);
    CHECK(extensions.RunGalleryPageCheck(FirstId, *content.Value(), {}) && first.checked == 1);
    CHECK(extensions.MakeGalleryPage(SecondId, context).Error() == ErrorCode::NotFound);
    CHECK(!extensions.RunGalleryPageCheck(SecondId, *content.Value(), {}));

    // 토큰을 놓으면 빠지고 알린다.
    token.Value().Reset();
    CHECK(extensions.GalleryPageCount() == 0 && listener.changed == 2);
    CHECK(extensions.MakeGalleryPage(FirstId, context).Error() == ErrorCode::NotFound);
    extensions.RemoveGalleryListener(listener);
    auto again = extensions.RegisterGalleryPage(MakePage(FirstId, first));
    REQUIRE(again);
    CHECK(listener.changed == 2);
}

TEST(ToolPartsGallery_ChoosesAndDropsPages) {
    SystemAllocator allocator;
    GalleryScene scene(allocator);
    REQUIRE(scene.shaper);
    PageCounters first;
    PageCounters second;
    auto firstToken = scene.extensions.RegisterGalleryPage(MakePage(FirstId, first));
    auto secondToken = scene.extensions.RegisterGalleryPage(MakePage(SecondId, second));
    REQUIRE(firstToken && secondToken);

    auto made = scene.Make(allocator);
    REQUIRE(made);
    ToolPartsGallery& gallery = *made.Value();
    CHECK(gallery.Initialize().Error() == ErrorCode::AlreadyExists);
    // 처음은 첫 쪽이고, 고르기는 등록 순서의 쪽 목록이다.
    CHECK(gallery.CurrentPage() == FirstId && !gallery.ShowsHint());
    CHECK(gallery.PageContent() != nullptr && first.made == 1 && second.made == 0);
    ui::TextComboBox* choice = gallery.PageChoice();
    REQUIRE(choice != nullptr);
    CHECK(choice->OptionCount() == 2 && choice->OptionAt(0) == FirstId &&
          choice->OptionAt(1) == SecondId && choice->SelectedIndex() == 0);

    // 고르기로 바꾸면 새 쪽을 만들고 앞 내용을 놓는다.
    REQUIRE(choice->Select(1));
    CHECK(gallery.CurrentPage() == SecondId && second.made == 1);
    CHECK(first.last.IsExpired() && !second.last.IsExpired());
    // 보이는 쪽을 다시 고르면 다시 만들지 않는다.
    REQUIRE(gallery.ShowPage(SecondId));
    CHECK(second.made == 1);
    // ShowPage도 고르기를 맞춘다.
    REQUIRE(gallery.ShowPage(FirstId));
    CHECK(first.made == 2 && choice->SelectedIndex() == 0 && second.last.IsExpired());
    CHECK(gallery.ShowPage("Missing").Error() == ErrorCode::NotFound);
    CHECK(gallery.CurrentPage() == FirstId);

    // 셸 self-test 검사: 쪽마다 만들어 selfCheck를 부르고 처음 쪽으로 돌아간다.
    CHECK(gallery.RunSelfChecks({}));
    CHECK(first.checked == 1 && second.checked == 1);
    CHECK(gallery.CurrentPage() == FirstId && choice->SelectedIndex() == 0);
}

// 갤러리가 받은 크기를 자기 크기로 기록한다.
TEST(ToolPartsGallery_KeepsItsSize) {
    SystemAllocator allocator;
    GalleryScene scene(allocator);
    REQUIRE(scene.shaper);
    PageCounters first;
    auto token = scene.extensions.RegisterGalleryPage(MakePage(FirstId, first));
    REQUIRE(token);
    auto made = scene.Make(allocator);
    REQUIRE(made);

    REQUIRE(made.Value()->Prepass(1.0f));
    REQUIRE(made.Value()->ArrangeIfNeeded(ui::Geometry::Root(GalleryTestSize, {})));
    CHECK(made.Value()->GetGeometry().size == GalleryTestSize);
}

TEST(ToolPartsGallery_ReleaseMovesToNextPage) {
    SystemAllocator allocator;
    GalleryScene scene(allocator);
    REQUIRE(scene.shaper);
    // 쪽이 없으면 안내 글만이다.
    auto made = scene.Make(allocator);
    REQUIRE(made);
    ToolPartsGallery& gallery = *made.Value();
    CHECK(gallery.ShowsHint() && gallery.CurrentPage().IsEmpty() &&
          gallery.PageContent() == nullptr);
    CHECK(gallery.PageChoice()->OptionCount() == 0);
    CHECK(gallery.RunSelfChecks({}));

    // 쪽이 생기면 그 쪽을 보인다.
    PageCounters first;
    PageCounters second;
    PageCounters third;
    auto firstToken = scene.extensions.RegisterGalleryPage(MakePage(FirstId, first));
    REQUIRE(firstToken);
    CHECK(!gallery.ShowsHint() && gallery.CurrentPage() == FirstId && first.made == 1);
    auto secondToken = scene.extensions.RegisterGalleryPage(MakePage(SecondId, second));
    auto thirdToken = scene.extensions.RegisterGalleryPage(MakePage(ThirdId, third));
    REQUIRE(secondToken && thirdToken);
    // 쪽이 늘어도 보던 쪽은 그대로다.
    CHECK(gallery.CurrentPage() == FirstId && gallery.PageChoice()->OptionCount() == 3);

    // 보던 가운데 쪽을 놓으면 그 자리의 다음 쪽이다.
    REQUIRE(gallery.ShowPage(SecondId));
    secondToken.Value().Reset();
    CHECK(gallery.CurrentPage() == ThirdId && second.last.IsExpired() && third.made == 1);
    CHECK(gallery.PageChoice()->OptionCount() == 2 && gallery.PageChoice()->SelectedIndex() == 1);
    // 앞 쪽이 빠지면 보던 쪽은 남고 고르기 자리만 맞춘다.
    firstToken.Value().Reset();
    CHECK(gallery.CurrentPage() == ThirdId && third.made == 1);
    CHECK(gallery.PageChoice()->SelectedIndex() == 0);
    // 마지막 쪽을 놓으면 안내 글이다.
    thirdToken.Value().Reset();
    CHECK(gallery.ShowsHint() && gallery.CurrentPage().IsEmpty() && third.last.IsExpired());
    CHECK(gallery.PageContent() == nullptr && gallery.PageChoice()->OptionCount() == 0);
}

TEST(ToolPartsGallery_BuildFailureShowsNotice) {
    SystemAllocator allocator;
    GalleryScene scene(allocator);
    REQUIRE(scene.shaper);
    PageCounters broken;
    broken.fails = true;
    PageCounters good;
    auto brokenToken = scene.extensions.RegisterGalleryPage(MakePage(BrokenId, broken));
    auto goodToken = scene.extensions.RegisterGalleryPage(MakePage(FirstId, good));
    REQUIRE(brokenToken && goodToken);

    // 만들기 실패는 Warning과 안내 글이다(그 쪽을 고른 채로).
    auto made = scene.Make(allocator);
    REQUIRE(made);
    ToolPartsGallery& gallery = *made.Value();
    CHECK(gallery.CurrentPage() == BrokenId && broken.made == 1);
    CHECK(gallery.PageContent() == nullptr && !gallery.ShowsHint());
    // 다른 쪽은 그대로 고를 수 있다.
    REQUIRE(gallery.ShowPage(FirstId));
    CHECK(gallery.PageContent() != nullptr && good.made == 1);

    // self-test 검사는 실패한 쪽을 Error로 남기고 거짓이다(나머지 쪽은 검사한다).
    CHECK(!gallery.RunSelfChecks({}));
    CHECK(broken.checked == 0 && good.checked == 1);
    CHECK(gallery.CurrentPage() == FirstId);
}

} // namespace tool_parts_gallery_tests_file
