#include "../Private/Shell/ShellOutputLogPreferences.h"

#include <Core/Diagnostics/LogEvent.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Text/TextShaper.h>

// Output Log 사용자 설정의 시험이다(Docs/Design/RocksStrata 21.8절): 다음에 여는 창이 마지막
// 거르기를 이어받는다.
using namespace rocks;

using editor::ShellOutputLogPreferences;

TEST(ShellOutputLogPreferences_NewViewTakesTheLastFilters) {
    SystemAllocator allocator;
    ShellOutputLogPreferences preferences(allocator);
    auto first = SharedPtr<ui::OutputLog>::TryMake(allocator, allocator,
                                                   SharedPtr<ui::TextShaper>(), ui::Platform{});
    REQUIRE(first);
    REQUIRE(preferences.Show(first.Value()));
    CHECK(first.Value()->Timestamps() == ui::OutputLogTimestamps::None);
    first.Value()->SetLevelFilter(ui::OutputLogVerbosity::Warnings, ui::OutputLogLevelFilter::None);
    first.Value()->SetLevelFilter(ui::OutputLogVerbosity::Errors, ui::OutputLogLevelFilter::All);
    Array<String> names(allocator);
    String name(allocator);
    REQUIRE(name.TryAssign("Asset"));
    REQUIRE(names.TryPushBack(Move(name)));
    REQUIRE(first.Value()->HideCategories(names.View()));
    preferences.SaveFilters(*first.Value());

    auto second = SharedPtr<ui::OutputLog>::TryMake(allocator, allocator,
                                                    SharedPtr<ui::TextShaper>(), ui::Platform{});
    REQUIRE(second);
    REQUIRE(preferences.Show(second.Value()));
    CHECK(second.Value()->LevelFilter(ui::OutputLogVerbosity::Messages) ==
          ui::OutputLogLevelFilter::Filtered);
    CHECK(second.Value()->LevelFilter(ui::OutputLogVerbosity::Warnings) ==
          ui::OutputLogLevelFilter::None);
    CHECK(second.Value()->LevelFilter(ui::OutputLogVerbosity::Errors) ==
          ui::OutputLogLevelFilter::All);
    Array<String> hidden(allocator);
    REQUIRE(second.Value()->HiddenCategories(hidden));
    CHECK(hidden.Size() == 1 && hidden[0].View() == "Asset");
}
