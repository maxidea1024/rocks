#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Text/TextShaper.h>

// TextShaper 기본 ShapeRuns·Resolve 시험이다(Docs/Design/UiToolkit 27.6절 UW4r2): 기본 글꼴 한
// run은 Shape로, 그 밖은 Unsupported(조용히 한 글꼴로 바꾸지 않는다), run이 원문을 덮지 않으면
// InvalidArgument다.

namespace rocks::ui {

namespace {

// Shape가 받은 글자·크기를 기록하고 글자 하나를 폭 5 클러스터 하나로 둔다.
class RunsTestShaper final : public TextShaper {
public:
    explicit RunsTestShaper(Allocator& allocator) noexcept : shapedText(allocator) {
    }

    Result<void> Shape(TextLabel& label, const Text& text, float size) noexcept override {
        TextPersistentView view;
        auto got = text.TryGetPersistentForm(view);
        if (!got) {
            return got;
        }

        shapedSize = size;
        auto stored = shapedText.TryAssign(view.source);
        if (!stored) {
            return stored;
        }

        const text::TextCluster cluster[] = {{.byteEnd = view.source.ByteCount(), .advance = 5}};
        return label.SetShapedText(view.source, cluster, {}, size, false);
    }

    String shapedText;
    float shapedSize = 0;
};

} // namespace

TEST(UiFramework_TextShaperDefaultShapeRunsUsesShapeOnlyForTheDefaultFont) {
    SystemAllocator allocator;
    RunsTestShaper shaper(allocator);
    TextLabel label(allocator);
    // 기본 글꼴(Regular·자간 0) 한 run은 Shape다.
    const TextShapeRun one[] = {
        {.byteEnd = 2, .font = {.typeface = Typeface::Regular, .size = 14}}};
    REQUIRE(shaper.ShapeRuns(allocator, label, "Hi", one, {}));
    CHECK(shaper.shapedText.View() == "Hi" && shaper.shapedSize == 14 && label.GetText() == "Hi");
    // 굵게·여러 run·객체는 글꼴 백엔드가 있어야 한다.
    const TextShapeRun bold[] = {{.byteEnd = 2, .font = {.typeface = Typeface::Bold, .size = 14}}};
    CHECK(shaper.ShapeRuns(allocator, label, "Hi", bold, {}).Error() == ErrorCode::Unsupported);
    const TextShapeRun two[] = {{.byteEnd = 1, .font = {.size = 14}},
                                {.byteEnd = 2, .font = {.size = 20}}};
    CHECK(shaper.ShapeRuns(allocator, label, "Hi", two, {}).Error() == ErrorCode::Unsupported);
    const TextShapeRun object[] = {{.byteEnd = 3, .object = true, .objectAdvance = 4}};
    CHECK(shaper.ShapeRuns(allocator, label, "\xEF\xBF\xBC", object, {}).Error() ==
          ErrorCode::Unsupported);
    // run이 원문을 덮지 않으면 InvalidArgument다. 실패는 레이블을 바꾸지 않는다.
    CHECK(shaper.ShapeRuns(allocator, label, "Hey", one, {}).Error() == ErrorCode::InvalidArgument);
    CHECK(label.GetText() == "Hi");
    // 기본 Resolve는 번역 없는 원문이다.
    auto text = Text::Invariant(allocator, "Plain");
    REQUIRE(text);
    String resolved(allocator);
    REQUIRE(shaper.Resolve(text.Value(), resolved));
    CHECK(resolved.View() == "Plain");
}

} // namespace rocks::ui
