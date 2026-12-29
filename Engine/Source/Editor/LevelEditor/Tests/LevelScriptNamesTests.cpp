#include "../Private/LevelScript/LevelScriptNames.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 레벨 스크립트 이름 짓기 시험이다(Docs/Design/LevelScript 4.8절 — LS4a): 구간 바꾸기, 숫자 시작,
// 버린 글자, Windows 예약 이름, 충돌 번호, 할당 실패.
using namespace rocks;
using editor::LevelScriptFieldPrefix;
using editor::LevelScriptNameDraft;
using editor::LevelScriptNameQuery;
using editor::LevelScriptPathPrefix;
using editor::MakeLevelScriptName;
using editor::MakeLevelScriptPath;
using editor::PickLevelScriptName;

namespace level_script_names_tests_file {

namespace {

constexpr uint32 MaxNameAttempts = 256;

struct NameCase {
    StringView source;
    StringView expected;
    bool needsReview = false;
};

} // namespace

TEST(LevelScriptPath_ConvertsLevelNameSegments) {
    const NameCase cases[] = {
        {"stage_01", "Stage01"},
        {"forest-night", "ForestNight"},
        {"01_Intro", "Level01Intro"},
        {"Boss Arena", "BossArena"},
        {"a.b__c", "ABC"},
        {"MainMenu", "MainMenu"},
        {"_hidden_", "Hidden"},
        {"stages/act_1/01_intro", "Stages/Act1/Level01Intro"},
        {"/stages//town/", "Stages/Town"},
    };
    SystemAllocator allocator;
    LevelScriptNameDraft draft(allocator);
    for (const NameCase& expected : cases) {
        REQUIRE(MakeLevelScriptPath(expected.source, draft));
        CHECK(draft.text.View() == expected.expected);
        CHECK(!draft.needsReview);
    }
}

TEST(LevelScriptPath_NonAsciiAsksForName) {
    const NameCase cases[] = {
        {"\xEC\x88\xB2_night", "Night", true},
        {"\xEC\x88\xB2", "Level", true},
        {"\xEC\x88\xB2/town", "Level/Town", true},
        {"town/\xEC\x88\xB2"
         "01",
         "Town/Level01", true},
        {"___", "Level", true},
        {"", "Level", true},
        {"///", "Level", true},
    };
    SystemAllocator allocator;
    LevelScriptNameDraft draft(allocator);
    for (const NameCase& expected : cases) {
        REQUIRE(MakeLevelScriptPath(expected.source, draft));
        CHECK(draft.text.View() == expected.expected);
        CHECK(draft.needsReview == expected.needsReview);
    }
}

TEST(LevelScriptPath_FieldNamesUseTheirOwnPrefix) {
    SystemAllocator allocator;
    LevelScriptNameDraft draft(allocator);
    REQUIRE(MakeLevelScriptName("big door 2", LevelScriptFieldPrefix, draft));
    CHECK(draft.text.View() == "BigDoor2" && !draft.needsReview);
    REQUIRE(MakeLevelScriptName("3rd door", LevelScriptFieldPrefix, draft));
    CHECK(draft.text.View() == "Actor3rdDoor" && !draft.needsReview);
    // 이름 하나이므로 '/'도 나누는 글자다.
    REQUIRE(MakeLevelScriptName("left/right", LevelScriptFieldPrefix, draft));
    CHECK(draft.text.View() == "LeftRight");
}

TEST(LevelScriptPath_AvoidsWindowsDeviceNames) {
    const NameCase cases[] = {
        {"aux", "Aux2"},           {"CON", "CON2"},        {"com1", "Com1V2"},
        {"nul/town", "Nul2/Town"}, {"console", "Console"},
    };
    SystemAllocator allocator;
    LevelScriptNameDraft draft(allocator);
    for (const NameCase& expected : cases) {
        REQUIRE(MakeLevelScriptPath(expected.source, draft));
        CHECK(draft.text.View() == expected.expected);
    }
}

TEST(LevelScriptPath_CaseInsensitiveCollisionGetsSuffix) {
    SystemAllocator allocator;
    String picked(allocator);
    const auto taken = LevelScriptNameQuery::CreateLambda([](StringView name) noexcept {
        for (const StringView used : {"forest", "FOREST2", "Stage01", "Com"}) {
            if (EqualsIgnoringAsciiCase(name, used)) {
                return true;
            }
        }

        return false;
    });
    REQUIRE(PickLevelScriptName("Town", taken, picked));
    CHECK(picked.View() == "Town");
    REQUIRE(PickLevelScriptName("Forest", taken, picked));
    CHECK(picked.View() == "Forest3");
    REQUIRE(PickLevelScriptName("Stage01", taken, picked));
    CHECK(picked.View() == "Stage01V2");
    // Com2–Com9는 장치 이름이라 건너뛴다.
    REQUIRE(PickLevelScriptName("Com", taken, picked));
    CHECK(picked.View() == "Com10");
    CHECK(PickLevelScriptName("Town", {}, picked).Error() == ErrorCode::InvalidArgument);
    CHECK(picked.View() == "Com10");
}

TEST(LevelScriptPath_AllocationFailureKeepsTheOldName) {
    constexpr StringView LongPath =
        "a folder with a name longer than inline storage/another folder with a long name/aux";
    SystemAllocator allocator;
    const auto taken = LevelScriptNameQuery::CreateLambda([](StringView name) noexcept {
        return name.ByteCount() ==
               StringView("ALongNameThatDoesNotFitInlineStorageAtAll").ByteCount();
    });
    for (const bool path : {true, false}) {
        bool done = false;
        uint32 failures = 0;
        for (uint32 attempt = 1; attempt <= MaxNameAttempts && !done; ++attempt) {
            test::NFailAllocator failing(allocator);
            LevelScriptNameDraft draft(failing);
            REQUIRE(draft.text.TryAssign("Old"));
            failing.FailOnAttempt(attempt);
            auto made = path ? MakeLevelScriptPath(LongPath, draft)
                             : PickLevelScriptName("ALongNameThatDoesNotFitInlineStorageAtAll",
                                                   taken, draft.text);
            done = made.IsOk();
            failures += done ? 0 : 1;
            CHECK(done || (made.Error() == ErrorCode::OutOfMemory && draft.text.View() == "Old"));
        }

        CHECK(done && failures > 0);
    }
}

} // namespace level_script_names_tests_file
