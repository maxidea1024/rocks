#include "../Private/Outliner/OutlinerView.h"

#include <Core/Move.h>
#include <Localization/TextContext.h>
#include <TestSupport/Test.h>

// Outliner가 게임 World를 부르는 글이다(Docs/Design/RocksStrata 54.4절, 57.4절 10).
namespace outliner_world_label_tests_file {

using namespace rocks;

TEST(OutlinerView_NumbersTryoutWorldsWhenSeveralPlay) {
    const auto shown = [](usize players, usize player) noexcept {
        const Text text = editor::MakeTryoutWorldLabel(players, player, Text::FromValue("Arena"));
        auto resolved = ResolveText(text, TextContextSnapshot::Source());
        return resolved ? Move(resolved.Value()) : ResolvedText();
    };
    CHECK(shown(1, 0).value.View() == "Arena (Tryout)");
    CHECK(shown(2, 0).value.View() == "Arena (Tryout 0)");
    CHECK(shown(3, 2).value.View() == "Arena (Tryout 2)");
}

} // namespace outliner_world_label_tests_file
