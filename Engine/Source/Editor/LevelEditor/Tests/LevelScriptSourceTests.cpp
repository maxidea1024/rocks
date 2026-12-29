#include "../Private/LevelScript/LevelScriptSource.h"

#include <Core/Memory/SystemAllocator.h>
#include <Localization/TextContext.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 새 레벨 스크립트 파일의 내용 시험이다(Docs/Design/LevelScript 4.8절 "템플릿" — LS4c1): 기반
// 클래스, import 줄, 쓸 수 없는 기반과 그 까닭, 할당 실패.
using namespace rocks;
using editor::CheckLevelScriptBase;
using editor::LevelScriptBase;
using editor::LevelScriptBaseProblem;
using editor::LevelScriptBaseProblemText;
using editor::LevelScriptTarget;
using editor::MakeLevelScriptSource;

namespace level_script_source_tests_file {

namespace {

constexpr uint32 MaxSourceAttempts = 64;
constexpr StringView DependencyNames[] = {"Weapons", "Combat"};

constexpr LevelScriptBase EngineBase{
    .className = "LevelScript", .packageName = {}, .modulePath = {}, .canDerive = true};

LevelScriptTarget MakeTarget(bool fullProfile) noexcept {
    return {.className = "Stage01",
            .packageName = "Game",
            .fullProfile = fullProfile,
            .dependencies = Span<const StringView>(DependencyNames, 2)};
}

LevelScriptBase MakeSparksBase(StringView package) noexcept {
    return {.className = "StageBase",
            .packageName = package,
            .modulePath = "Stages.StageBase",
            .canDerive = true};
}

} // namespace

TEST(LevelScriptTemplate_UsesDefaultLevelScriptClass) {
    SystemAllocator allocator;
    String text(allocator);
    REQUIRE(MakeLevelScriptSource(MakeTarget(false), EngineBase, text));
    CHECK(text.View() == "class Stage01 : LevelScript {\n    on Start() {\n    }\n}\n");

    // 게임의 C++ 기반도 import 없이 쓴다.
    LevelScriptBase gameBase = EngineBase;
    gameBase.className = "CutsceneLevelScript";
    REQUIRE(MakeLevelScriptSource(MakeTarget(false), gameBase, text));
    CHECK(text.View() == "class Stage01 : CutsceneLevelScript {\n    on Start() {\n    }\n}\n");
}

TEST(LevelScriptTemplate_ImportsTheSparksBase) {
    SystemAllocator allocator;
    String text(allocator);
    REQUIRE(MakeLevelScriptSource(MakeTarget(true), MakeSparksBase("Game"), text));
    CHECK(text.View() == "import Stages.StageBase;\n\nclass Stage01 : StageBase {\n"
                         "    on Start() {\n    }\n}\n");
    REQUIRE(MakeLevelScriptSource(MakeTarget(true), MakeSparksBase("Combat"), text));
    CHECK(text.View() == "import Combat.Stages.StageBase;\n\nclass Stage01 : StageBase {\n"
                         "    on Start() {\n    }\n}\n");
}

TEST(LevelScriptTemplate_CoreRejectsSparksBase) {
    const LevelScriptTarget core = MakeTarget(false);
    const LevelScriptTarget full = MakeTarget(true);
    LevelScriptBase closed = MakeSparksBase("Game");
    closed.canDerive = false;
    LevelScriptBase locked = EngineBase;
    locked.canDerive = false;
    CHECK(CheckLevelScriptBase(core, EngineBase) == LevelScriptBaseProblem::None);
    CHECK(CheckLevelScriptBase(core, locked) == LevelScriptBaseProblem::NotExtensible);
    CHECK(CheckLevelScriptBase(full, locked) == LevelScriptBaseProblem::NotExtensible);
    CHECK(CheckLevelScriptBase(core, MakeSparksBase("Game")) ==
          LevelScriptBaseProblem::CorePackage);
    CHECK(CheckLevelScriptBase(full, MakeSparksBase("Game")) == LevelScriptBaseProblem::None);
    CHECK(CheckLevelScriptBase(full, MakeSparksBase("Combat")) == LevelScriptBaseProblem::None);
    CHECK(CheckLevelScriptBase(full, closed) == LevelScriptBaseProblem::NotOpen);
    CHECK(CheckLevelScriptBase(full, MakeSparksBase("Props")) ==
          LevelScriptBaseProblem::NotDependency);

    SystemAllocator allocator;
    String text(allocator);
    REQUIRE(text.TryAssign("Old"));
    CHECK(MakeLevelScriptSource(core, MakeSparksBase("Game"), text).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(MakeLevelScriptSource(core, locked, text).Error() == ErrorCode::InvalidArgument);
    CHECK(MakeLevelScriptSource(full, closed, text).Error() == ErrorCode::InvalidArgument);
    CHECK(MakeLevelScriptSource(full, MakeSparksBase("Props"), text).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(text.View() == "Old");
}

TEST(LevelScriptTemplate_RejectsUnusableNames) {
    SystemAllocator allocator;
    String text(allocator);
    LevelScriptTarget unnamed = MakeTarget(false);
    unnamed.className = {};
    LevelScriptTarget same = MakeTarget(false);
    same.className = EngineBase.className;
    LevelScriptBase noBase = EngineBase;
    noBase.className = {};
    CHECK(MakeLevelScriptSource(unnamed, EngineBase, text).Error() == ErrorCode::InvalidArgument);
    CHECK(MakeLevelScriptSource(same, EngineBase, text).Error() == ErrorCode::InvalidArgument);
    CHECK(MakeLevelScriptSource(MakeTarget(false), noBase, text).Error() ==
          ErrorCode::InvalidArgument);
}

TEST(LevelScriptTemplate_SaysWhyTheBaseIsRejected) {
    const auto shows = [](LevelScriptBaseProblem problem, StringView expected) noexcept {
        const Text text =
            LevelScriptBaseProblemText(problem, MakeTarget(false), MakeSparksBase("Props"));
        auto shown = ResolveText(text, TextContextSnapshot::Source());
        return shown && shown.Value().value.View() == expected;
    };
    CHECK(shows(LevelScriptBaseProblem::CorePackage,
                "The default level script class StageBase is a Sparks class, and the core package "
                "Game cannot derive from Sparks classes. Use a C++ class as the default, or change "
                "the package to the full profile."));
    CHECK(shows(LevelScriptBaseProblem::NotOpen,
                "The default level script class StageBase cannot be derived from. Declare it as an "
                "open class."));
    CHECK(shows(LevelScriptBaseProblem::NotExtensible,
                "The default level script class StageBase cannot be extended in Sparks. Choose a "
                "class that Sparks can see and derive from, and that has no abstract functions."));
    CHECK(
        shows(LevelScriptBaseProblem::NotDependency,
              "The default level script class StageBase is in the package Props. Add Props to the "
              "dependencies of the package Game."));
}

TEST(LevelScriptTemplate_AllocationFailureKeepsTheOldText) {
    SystemAllocator allocator;
    bool done = false;
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= MaxSourceAttempts && !done; ++attempt) {
        test::NFailAllocator failing(allocator);
        String text(failing);
        REQUIRE(text.TryAssign("Old"));
        failing.FailOnAttempt(attempt);
        auto made = MakeLevelScriptSource(MakeTarget(true), MakeSparksBase("Combat"), text);
        done = made.IsOk();
        failures += done ? 0 : 1;
        CHECK(done || (made.Error() == ErrorCode::OutOfMemory && text.View() == "Old"));
    }

    CHECK(done && failures > 0);
}

} // namespace level_script_source_tests_file
