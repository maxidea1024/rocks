#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <ScriptGame/ScriptProgram.h>
#include <ScriptGame/Tests/ScriptProgramTestFiles.h>
#include <ScriptGame/Tests/ScriptProgramTestList.h>
#include <TestSupport/Test.h>

// 프로그램 합치기의 시험이다(Docs/Design/SparksRelease.ko.md 7.4절): 받은 순서와 묶음, 모듈 객체를
// 함께 쥐는지, 겹친 모듈 경로와 다른 뺀 코드의 거부, 빈 프로그램을 본다.
using namespace rocks;
using namespace rocks::test::script_game;
namespace script_program_merge_tests_file {

namespace {

struct MergeScene {
    // modules의 프로그램을 folder에 두고 읽는다. 실패하면 null이다.
    UniquePtr<ScriptProgram> Load(StringView folder, Span<const TestListModule> modules,
                                  StringView strip = {}) noexcept {
        StringBuilder<128> list(allocator);
        list.AppendFormat("{}/Program.sparkprogram.json", folder);
        if (!PutTestProgram(files, allocator, folder, modules, strip)) {
            return UniquePtr<ScriptProgram>();
        }

        auto loaded = ScriptProgram::Load(files, list.View(), reason);
        return loaded ? rocks::Move(loaded.Value()) : UniquePtr<ScriptProgram>();
    }

    SystemAllocator allocator;
    ProgramTestFiles files{allocator};
    StringBuilder<256> reason{allocator};
};

StringView PathOf(const ScriptProgram& program, usize index) noexcept {
    const sparks::BytecodeModule& module = program.Module(index);
    return module.String(module.path);
}

} // namespace

TEST(ScriptProgramMerge_KeepsOrderGroupsAndObjects) {
    MergeScene scene;
    const TestListModule gameModules[] = {{"Core"}, {"Main", 1}, {"Pair", 1}};
    const TestListModule modModules[] = {{"Racing.Track", 4, 0, 0, "Racing"},
                                         {"Racing.Car", 4, 0, 0, "Racing"},
                                         {"Racing.Start", -1, 0, 0, "Racing"}};
    auto game = scene.Load("Game", gameModules);
    auto mod = scene.Load("Mods/Racing", modModules);
    REQUIRE(game);
    REQUIRE(mod);
    const ScriptProgram* const parts[] = {game.Get(), mod.Get()};
    auto merged = ScriptProgram::Merge(parts, scene.reason);
    REQUIRE(merged);
    const ScriptProgram& program = *merged.Value();
    REQUIRE(program.ModuleCount() == 6);
    REQUIRE(program.Modules().Size() == 6);
    for (usize at = 0; at < 6; ++at) {
        const ScriptProgram& from = at < 3 ? *game : *mod;
        CHECK(&program.Module(at) == &from.Module(at % 3));
        CHECK(program.Modules()[at] == &program.Module(at));
        CHECK(program.ModuleFile(at) == from.ModuleFile(at % 3));
        CHECK(program.ModulePackage(at) == (at < 3 ? "Game" : "Racing"));
    }

    // 묶음: Core | Main·Pair | Track·Car | Start.
    constexpr usize Sizes[] = {1, 2, 2, 1};
    REQUIRE(program.GroupCount() == 4);
    for (usize at = 0; at < 4; ++at) {
        CHECK(program.Group(at).Size() == Sizes[at]);
    }

    CHECK(program.Group(2)[0] == &mod->Module(0));

    // 합친 프로그램이 모듈 객체를 살려 둔다.
    game.Reset();
    mod.Reset();
    CHECK(PathOf(program, 0) == "Core");
    CHECK(PathOf(program, 5) == "Racing.Start");
}

TEST(ScriptProgramMerge_RefusesTheSameModulePath) {
    MergeScene scene;
    const TestListModule gameModules[] = {{"Core"}, {"Main"}};
    const TestListModule modModules[] = {{"Start", -1, 0, 0, "Racing"},
                                         {"Main", -1, 0, 0, "Racing"}};
    auto game = scene.Load("Game", gameModules);
    auto mod = scene.Load("Mods/Racing", modModules);
    REQUIRE(game);
    REQUIRE(mod);
    const ScriptProgram* const parts[] = {game.Get(), mod.Get()};
    auto merged = ScriptProgram::Merge(parts, scene.reason);
    CHECK(!merged);
    CHECK(merged.Error() == ErrorCode::AlreadyExists);
    CHECK(scene.reason.View() == "module 'Main' of Mods/Racing/Modules/M1.sparkc already exists in "
                                 "Game/Modules/M1.sparkc");
}

TEST(ScriptProgramMerge_RefusesOtherStrippedCode) {
    MergeScene scene;
    const TestListModule gameModules[] = {{"Main"}};
    const TestListModule modModules[] = {{"Start", -1, 0, 0, "Racing"}};
    auto game = scene.Load("Game", gameModules, "server");
    auto mod = scene.Load("Mods/Racing", modModules);
    auto empty = UniquePtr<ScriptProgram>::TryMake(scene.allocator);
    REQUIRE(game);
    REQUIRE(mod);
    REQUIRE(empty);
    {
        const ScriptProgram* const parts[] = {game.Get(), mod.Get()};
        auto merged = ScriptProgram::Merge(parts, scene.reason);
        CHECK(!merged);
        CHECK(merged.Error() == ErrorCode::Unsupported);
        CHECK(scene.reason.View().Contains("no code left out"));
        CHECK(scene.reason.View().Contains("server code left out"));
    }

    // 모듈이 없는 프로그램은 어느 쪽에 있어도 뺀 코드를 정하지 않는다.
    const ScriptProgram* const before[] = {empty.Value().Get(), game.Get()};
    const ScriptProgram* const after[] = {game.Get(), empty.Value().Get()};
    auto first = ScriptProgram::Merge(before, scene.reason);
    auto second = ScriptProgram::Merge(after, scene.reason);
    REQUIRE(first);
    REQUIRE(second);
    CHECK(first.Value()->Strip() == game->Strip());
    CHECK(second.Value()->Strip() == game->Strip());
    CHECK(second.Value()->ModuleCount() == 1);
}

TEST(ScriptProgramMerge_EmptyInputs) {
    MergeScene scene;
    auto none = ScriptProgram::Merge(Span<const ScriptProgram* const>(), scene.reason);
    REQUIRE(none);
    CHECK(none.Value()->ModuleCount() == 0);
    CHECK(none.Value()->GroupCount() == 0);
    CHECK(none.Value()->Strip() == sparks::CodeStrip::None);
}

} // namespace script_program_merge_tests_file
