#include <TestSupport/Test.h>
#include <ToolElements/Controls/IconButton.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Tests/BasicsBench.h>

// 줄 안 아이콘 단추의 시험이다(Docs/Design/RocksStrata 29장 ST6d19와 함께 옮김).
namespace rocks::ui {

// 누르면 동작을 부른다. 글이나 셰이퍼가 없으면 만들지 않는다.
TEST(ToolElements_IconButtonRunsItsAction) {
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    REQUIRE(bench.shaper);
    uint32 clicks = 0;
    const auto count = [&clicks]() noexcept {
        return Delegate<void()>::CreateLambda([&clicks]() noexcept { ++clicks; });
    };
    auto button = MakeIconButton(bench.allocator, bench.shaper, icons::PlusCircle,
                                 Text::FromValue("Add"), count());
    REQUIRE(button);
    (void)button.Value()->SendKey(0, input::InputEvent::KeyDown(input::Key::Space));
    (void)button.Value()->SendKey(0, input::InputEvent::KeyUp(input::Key::Space));
    CHECK(clicks == 1);

    CHECK(MakeIconButton(bench.allocator, bench.shaper, icons::Delete, {}, count()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(MakeIconButton(bench.allocator, {}, icons::Delete, Text::FromValue("Remove"), count())
              .Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::ui
