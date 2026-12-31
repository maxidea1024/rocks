#include "../Private/Shell/ShellOutputFolder.h"
#include "../Private/Shell/ShellSelfTestPlan.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

using namespace rocks;
using namespace rocks::editor;

namespace shell_self_test_plan_tests {

Allocator& Memory() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

// 준비 하나(Setup)에 비싼 둘과 싼 하나가 기대고, 그 밖의 셋은 홀로 돈다.
constexpr ShellSelfTestCheck Table[] = {
    {.name = "Panels", .seconds = 100},
    {.name = "Window.Read", .seconds = 10},
    {.name = "Window.Edit", .seconds = 300, .scratchOnly = true},
    {.name = "Setup", .seconds = 20, .scratchOnly = true},
    {.name = "Setup.Play", .seconds = 600, .scratchOnly = true, .needs = {"Setup"}},
    {.name = "Setup.Look", .seconds = 400, .scratchOnly = true, .needs = {"Setup"}},
    {.name = "Setup.Small", .seconds = 5, .scratchOnly = true, .needs = {"Setup"}},
};

// 실패하면 Value가 멈춘다.
ShellSelfTestPlan MustMake(const ShellSelfTestOptions& options, bool scratch = true) {
    auto plan = ShellSelfTestPlan::Make(Memory(), Table, options, scratch);
    return Move(plan.Value());
}

bool Fails(const ShellSelfTestOptions& options, bool scratch = true) {
    auto plan = ShellSelfTestPlan::Make(Memory(), Table, options, scratch);
    return !plan && plan.Error() == ErrorCode::InvalidArgument;
}

} // namespace shell_self_test_plan_tests

using namespace shell_self_test_plan_tests;

TEST(ShellSelfTestPlan_ChoosesEverythingWithoutOptions) {
    const ShellSelfTestPlan all = MustMake({});
    CHECK(all.ChosenCount() == 7);
    CHECK(all.ChosenSeconds() == 1435);

    // 사용자 프로젝트에는 콘텐츠를 바꾸는 검사가 없다.
    const ShellSelfTestPlan user = MustMake({}, false);
    CHECK(user.ChosenCount() == 2);
    CHECK(!user.IsChosen("Window.Edit"));
}

TEST(ShellSelfTestPlan_ChoosesByName) {
    const ShellSelfTestPlan one = MustMake({.only = "Panels"});
    CHECK(one.ChosenCount() == 1);
    CHECK(one.IsChosen("Panels"));

    const ShellSelfTestPlan group = MustMake({.only = "window.*,PANELS"});
    CHECK(group.ChosenCount() == 3);
    CHECK(group.IsChosen("Window.Read"));
    CHECK(group.IsChosen("Window.Edit"));

    // 이름만으로는 그 아래가 따라오지 않는다.
    CHECK(MustMake({.only = "Setup"}).ChosenCount() == 1);
    CHECK(MustMake({.only = "*"}).ChosenCount() == 7);
}

TEST(ShellSelfTestPlan_AddsWhatACheckNeeds) {
    const ShellSelfTestPlan plan = MustMake({.only = "Setup.Look"});
    CHECK(plan.ChosenCount() == 2);
    CHECK(plan.IsChosen("Setup"));
    CHECK(!plan.IsChosen("Setup.Play"));
}

// 둘에 기대는 검사는 둘과, 그 둘이 기대는 것까지 같은 몫에서 돈다. 함께 기대는 것은 한 번만 센다.
TEST(ShellSelfTestPlan_AddsEveryNeedOfACheck) {
    constexpr ShellSelfTestCheck Shared[] = {
        {.name = "Base", .seconds = 10},
        {.name = "Sound", .seconds = 20, .needs = {"Base"}},
        {.name = "Level", .seconds = 30, .needs = {"Base"}},
        {.name = "Drop", .seconds = 40, .needs = {"Level", "Sound"}},
        {.name = "Other", .seconds = 90},
    };
    auto chosen = ShellSelfTestPlan::Make(Memory(), Shared, {.only = "Drop"}, true);
    REQUIRE(chosen);
    CHECK(chosen.Value().ChosenCount() == 4);
    CHECK(chosen.Value().ChosenSeconds() == 100);
    CHECK(!ShellSelfTestPlan::Make(Memory(), Shared, {.skip = "Sound"}, true));

    auto first = ShellSelfTestPlan::Make(Memory(), Shared, {.part = "1/2"}, true);
    auto second = ShellSelfTestPlan::Make(Memory(), Shared, {.part = "2/2"}, true);
    REQUIRE(first && second);
    CHECK(first.Value().ChosenSeconds() == 90);
    CHECK(second.Value().ChosenSeconds() == 100);
}

TEST(ShellSelfTestPlan_LeavesOutSkippedChecks) {
    const ShellSelfTestPlan plan = MustMake({.skip = "Setup.Play,Window.*"});
    CHECK(plan.ChosenCount() == 4);
    CHECK(!plan.IsChosen("Setup.Play"));

    const ShellSelfTestPlan both = MustMake({.only = "Window.*", .skip = "Window.Edit"});
    CHECK(both.ChosenCount() == 1);

    // 남은 검사가 기대는 것은 뺄 수 없다. 기대는 쪽까지 빼면 된다.
    CHECK(Fails({.skip = "Setup"}));
    CHECK(MustMake({.skip = "Setup*"}).ChosenCount() == 3);
}

TEST(ShellSelfTestPlan_RefusesOptionsThatWouldTestNothing) {
    CHECK(Fails({.only = "Panel"}));
    CHECK(Fails({.only = "Panels,Windw.*"}));
    CHECK(Fails({.skip = "Panel"}));
    CHECK(Fails({.only = "Panels,"}));
    CHECK(Fails({.only = ","}));
    CHECK(Fails({.only = "Panels, Setup"}));
    CHECK(Fails({.only = "Panels", .skip = "Panels"}));
    CHECK(Fails({.skip = "*"}));
    // 이 실행에 없는 검사다.
    CHECK(Fails({.only = "Setup"}, false));
}

TEST(ShellSelfTestPlan_PartsCoverEveryCheckOnce) {
    for (const StringView count : {StringView("1"), StringView("2"), StringView("3")}) {
        usize runs[7] = {};
        const usize parts = static_cast<usize>(count.Data()[0] - '0');
        for (usize part = 1; part <= parts; ++part) {
            const char text[] = {static_cast<char>('0' + part), '/', count.Data()[0]};
            const ShellSelfTestPlan plan = MustMake({.part = {text, sizeof(text)}});
            for (usize index = 0; index < 7; ++index) {
                if (plan.IsChosen(Table[index].name)) {
                    ++runs[index];
                    // 기대는 검사가 같은 몫에 있다.
                    for (const StringView need : Table[index].needs) {
                        CHECK(need.IsEmpty() || plan.IsChosen(need));
                    }
                }
            }
        }

        for (usize index = 0; index < 7; ++index) {
            CHECK(runs[index] >= 1);
            // 여러 몫이 함께 도는 것은 준비뿐이다.
            CHECK(runs[index] == 1 || Table[index].name == "Setup");
        }
    }
}

TEST(ShellSelfTestPlan_PartsAreEvenAndRepeatable) {
    const ShellSelfTestPlan first = MustMake({.part = "1/2"});
    const ShellSelfTestPlan second = MustMake({.part = "2/2"});
    // 가장 긴 둘(600, 400)이 갈리고 준비를 두 번 해도 어느 몫도 850초를 넘지 않는다.
    CHECK(first.IsChosen("Setup.Play") != second.IsChosen("Setup.Play"));
    CHECK(first.IsChosen("Setup.Play") != first.IsChosen("Setup.Look"));
    CHECK(first.ChosenSeconds() <= 850);
    CHECK(second.ChosenSeconds() <= 850);

    const ShellSelfTestPlan again = MustMake({.part = "1/2"});
    for (const ShellSelfTestCheck& check : Table) {
        CHECK(again.IsChosen(check.name) == first.IsChosen(check.name));
    }
}

TEST(ShellSelfTestPlan_SplitsOnlyTheChosenChecks) {
    const ShellSelfTestPlan first = MustMake({.only = "Window.*", .part = "1/2"});
    const ShellSelfTestPlan second = MustMake({.only = "Window.*", .part = "2/2"});
    CHECK(first.ChosenCount() == 1);
    CHECK(second.ChosenCount() == 1);
    CHECK(first.IsChosen("Window.Edit") != second.IsChosen("Window.Edit"));
}

TEST(ShellSelfTestPlan_RefusesABadPart) {
    for (const StringView part :
         {StringView("2"), StringView("/"), StringView("0/2"), StringView("3/2"), StringView("1/0"),
          StringView("1/2/3"), StringView("a/2"), StringView("-1/2"), StringView("1/9")}) {
        CHECK(Fails({.part = part}));
    }

    // 검사가 둘뿐이면 셋째 몫은 빈다.
    CHECK(Fails({.only = "Window.*", .part = "3/3"}));
}

TEST(ShellSelfTestPlan_NoticesChecksThatDidNotRun) {
    ShellSelfTestPlan plan = MustMake({.only = "Panels,Window.Read"});
    CHECK(plan.Begin("Panels"));
    CHECK(!plan.Begin("Setup"));
    CHECK(!plan.Finish());
    CHECK(plan.Begin("Window.Read"));
    CHECK(plan.Finish());

    // 표에 없는 이름으로 물으면 다 돌았어도 실패다.
    CHECK(!plan.Begin("Window.Reed"));
    CHECK(!plan.Finish());
}

TEST(ShellSelfTestPlan_RefusesANeedThatRunsLater) {
    constexpr ShellSelfTestCheck Late[] = {{.name = "First", .needs = {"Second"}},
                                           {.name = "Second"}};
    CHECK(!ShellSelfTestPlan::Make(Memory(), Late, {}, true));
}

TEST(ShellSelfTestPlan_ShellTableIsConsistent) {
    const Span<const ShellSelfTestCheck> checks = ShellSelfTestChecks();
    REQUIRE(checks.Size() > 0);
    for (usize index = 0; index < checks.Size(); ++index) {
        CHECK(!checks[index].name.IsEmpty());
        CHECK(!checks[index].name.Contains(","));
        CHECK(!checks[index].name.Contains("*"));
        CHECK(checks[index].seconds > 0);
        for (usize before = 0; before < index; ++before) {
            CHECK(!EqualsIgnoringAsciiCase(checks[before].name, checks[index].name));
        }

        for (const StringView need : checks[index].needs) {
            bool isBefore = need.IsEmpty();
            for (usize before = 0; before < index; ++before) {
                if (checks[before].name == need) {
                    isBefore = true;
                    CHECK(checks[index].scratchOnly || !checks[before].scratchOnly);
                }
            }

            CHECK(isBefore);
        }

        // 저마다 홀로 고를 수 있다.
        CHECK(ShellSelfTestPlan::Make(Memory(), checks, {.only = checks[index].name}, true));
    }
}

TEST(ShellOutputFolder_NamesEveryFolderUnderTheChosenOne) {
    REQUIRE(SetShellOutputFolder("Saved/SelfTest-2"));
    CHECK(ShellOutputFolder() == "Saved/SelfTest-2");
    CHECK(SelfTestProjectFolder() == "Saved/SelfTest-2/SelfTestProject");
    CHECK(SelfTestContentFolder() == "Saved/SelfTest-2/SelfTestProject/Content");
    CHECK(SelfTestRecentFolder() == "Saved/SelfTest-2/SelfTestProject/Recent");
    CHECK(SelfTestMissingProjectFolder() == "Saved/SelfTest-2/SelfTestProject/MissingProject");

    // 끝의 /와 Windows의 구분자는 고친다.
    REQUIRE(SetShellOutputFolder("Saved\\SelfTest-2\\"));
    CHECK(SelfTestProjectFolder() == "Saved/SelfTest-2/SelfTestProject");

    // 너무 긴 폴더는 앞의 자리를 바꾸지 않는다.
    char longText[1024];
    for (char& letter : longText) {
        letter = 'a';
    }

    CHECK(!SetShellOutputFolder({longText, sizeof(longText)}));
    CHECK(ShellOutputFolder() == "Saved/SelfTest-2");
    REQUIRE(SetShellOutputFolder({}));
    CHECK(ShellOutputFolder() == DefaultShellOutputFolder);
}
