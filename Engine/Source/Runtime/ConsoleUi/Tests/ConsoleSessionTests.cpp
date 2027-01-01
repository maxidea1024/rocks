#include "ConsoleTestScene.h"

#include <ConsoleUi/ConsoleSession.h>

// 콘솔 실행기 시험이다(Docs/Design/RocksStrata 44.4.3 2): 실행, 이력, 제안, 문맥 고르기.
namespace console_session_tests_file {

using namespace rocks;
using namespace rocks::ui;
using namespace rocks::ui::console_test;

TEST(ConsoleSession_RunsLinesAndRemembersThem) {
    ConsoleScene scene;
    ConsoleSession console(scene.allocator, scene.config.Get(), {});
    REQUIRE(console.IsAvailable());
    console.Execute("   ");
    CHECK(console.History().Lines().IsEmpty());
    console.Execute("strata.console_test.amount 8");
    CHECK(AmountIs(scene, 8));
    // 모르는 이름도 이력에 남는다(고쳐서 다시 넣을 수 있게 — UE와 같다).
    console.Execute("strata.console_test.nothing 1");
    REQUIRE(console.History().Lines().Size() == 2);
    CHECK(console.History().Lines()[0].View() == "strata.console_test.amount 8");

    Array<String> listed(scene.allocator);
    console.ListHistory(listed);
    REQUIRE(listed.Size() == 2);
    CHECK(listed[1].View() == "strata.console_test.nothing 1");
}

TEST(ConsoleSession_SuggestsNamesUntilTheValue) {
    ConsoleScene scene;
    ConsoleSession console(scene.allocator, scene.config.Get(), {});
    Array<String> names(scene.allocator);
    console.Suggest("CONSOLE_TEST", names);
    REQUIRE(names.Size() == 1);
    CHECK(names[0].View() == ConsoleTestName);
    names.Clear();
    console.Suggest("strata.console_test.amount ", names);
    CHECK(names.IsEmpty());
    console.Suggest("", names);
    CHECK(names.IsEmpty());
    console.Suggest(".", names);
    CHECK(!names.IsEmpty() && names.Size() <= MaxConsoleSuggestions);
}

TEST(ConsoleSession_SpeaksToTheActiveSettings) {
    ConsoleScene editor;
    ConsoleScene session;
    config::ConfigContext* active = nullptr;
    ConsoleSession console(
        editor.allocator, editor.config.Get(),
        ConsoleSession::ActiveSettings::CreateLambda([&active]() noexcept { return active; }));
    active = session.config.Get();
    console.Execute("strata.console_test.amount 5");
    CHECK(AmountIs(session, 5) && AmountIs(editor, 3));
    active = nullptr;
    console.Execute("strata.console_test.amount 6");
    CHECK(AmountIs(session, 5) && AmountIs(editor, 6));

    ConsoleSession none(editor.allocator, nullptr, {});
    CHECK(!none.IsAvailable());
    none.Execute("strata.console_test.amount 7");
    CHECK(none.History().Lines().IsEmpty() && AmountIs(editor, 6));
}

} // namespace console_session_tests_file
