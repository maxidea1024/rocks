#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <ScriptGame/ScriptProgram.h>
#include <ScriptGame/Tests/ScriptProgramTestFiles.h>
#include <ScriptGame/Tests/ScriptProgramTestList.h>
#include <ScriptLevelHooks/ScriptCookPrograms.h>
#include <TestSupport/Test.h>

// 쿠킹할 Sparks 프로그램 묶음의 시험이다(Docs/Design/SparksRelease.ko.md 4절·EI9a2): 뺀 코드가
// 다른 목록 셋, 레벨 쿠킹에 쓸 목록의 선택, 겹친 구분과 다른 소스의 거부, 실패한 뒤의 상태.
using namespace rocks;
using namespace rocks::test::script_game;
namespace script_cook_programs_tests_file {

namespace {

constexpr StringView AllList = "All/Program.sparkprogram.json";
constexpr StringView ClientList = "Client/Program.sparkprogram.json";
constexpr StringView ServerList = "Server/Program.sparkprogram.json";

struct CookProgramsScene {
    CookProgramsScene() noexcept : files(allocator), reason(allocator), programs(allocator) {
    }

    bool Put(StringView folder, Span<const TestListModule> modules, StringView strip) noexcept {
        return PutTestProgram(files, allocator, folder, modules, strip);
    }

    // lists가 까닭 fragment로 거부되고 아무것도 남지 않는지다.
    bool Refuses(Span<const StringView> lists, StringView fragment) noexcept {
        reason.Clear();
        const auto loaded = programs.Load(files, lists, reason);
        if (!loaded && loaded.Error() == ErrorCode::InvalidArgument &&
            reason.View().Contains(fragment) && programs.Count() == 0 &&
            programs.CookFile().IsEmpty()) {
            return true;
        }

        ::rocks::test::RecordFailure(reason.CString(), loaded ? "loaded" : "refused", 0);
        return false;
    }

    SystemAllocator allocator;
    ProgramTestFiles files;
    StringBuilder<512> reason;
    ScriptCookPrograms programs;
};

} // namespace

// 구분마다 하나씩, 준 순서대로 묶는다. 묶음은 그 목록을 읽은 것과 같다. 레벨은 빼지 않은 목록으로
// 쿠킹하고, 없으면 서버 코드를 뺀 것, 그것도 없으면 클라이언트 코드를 뺀 것이다.
TEST(ScriptCookPrograms_PacksEveryStrip) {
    CookProgramsScene scene;
    const TestListModule modules[] = {{"Ping", 0, 1}, {"Pong", 0, 2}, {"Main", -1, 3}};
    REQUIRE(scene.Put("All", modules, {}) && scene.Put("Client", modules, "server") &&
            scene.Put("Server", modules, "client"));
    const StringView lists[] = {ServerList, AllList, ClientList};
    REQUIRE(scene.programs.Load(scene.files, lists, scene.reason));
    REQUIRE(scene.programs.Count() == 3);
    const sparks::CodeStrip strips[] = {sparks::CodeStrip::Client, sparks::CodeStrip::None,
                                        sparks::CodeStrip::Server};
    for (usize at = 0; at < 3; ++at) {
        CHECK(scene.programs.Strip(at) == strips[at]);
        auto read = ScriptProgram::LoadPack(scene.programs.Bytes(at), "Test", scene.reason);
        REQUIRE(read);
        CHECK(read.Value()->Strip() == strips[at] && read.Value()->ModuleCount() == 3 &&
              read.Value()->GroupCount() == 2);
    }

    CHECK(scene.programs.CookFile() == AllList);
    const StringView stripped[] = {ServerList, ClientList};
    REQUIRE(scene.programs.Load(scene.files, stripped, scene.reason));
    CHECK(scene.programs.Count() == 2 && scene.programs.CookFile() == ClientList);
    const StringView one[] = {ServerList};
    REQUIRE(scene.programs.Load(scene.files, one, scene.reason));
    CHECK(scene.programs.Count() == 1 && scene.programs.CookFile() == ServerList);
}

// 목록이 없거나, 구분이 겹치거나, 읽을 수 없으면 거부하고 앞서 만든 것도 버린다.
TEST(ScriptCookPrograms_RefusesLists) {
    CookProgramsScene scene;
    CHECK(scene.Refuses({}, "no Sparks program list was given"));
    const TestListModule modules[] = {{"Main"}};
    REQUIRE(scene.Put("All", modules, {}) && scene.Put("Client", modules, "server") &&
            scene.Put("Server", modules, "server"));
    const StringView twice[] = {ClientList, ServerList};
    CHECK(scene.Refuses(twice, "the Sparks programs Client/Program.sparkprogram.json and "
                               "Server/Program.sparkprogram.json leave out the same code"));

    const StringView good[] = {AllList};
    REQUIRE(scene.programs.Load(scene.files, good, scene.reason) && scene.programs.Count() == 1);
    const StringView missing[] = {AllList, "Missing/Program.sparkprogram.json"};
    scene.reason.Clear();
    CHECK(!scene.programs.Load(scene.files, missing, scene.reason));
    CHECK(scene.programs.Count() == 0 && !scene.reason.View().IsEmpty());
}

// 원문·의존의 모양·모듈 수·경로·묶음 가운데 하나라도 다르면 처음 다른 모듈을 말한다.
TEST(ScriptCookPrograms_RefusesOtherSources) {
    CookProgramsScene scene;
    const TestListModule modules[] = {{"A", 0}, {"B", 0}, {"C"}};
    REQUIRE(scene.Put("All", modules, {}));
    const TestListModule source[] = {{"A", 0}, {"B", 0, 9}, {"C"}};
    const TestListModule imports[] = {{"A", 0}, {"B", 0}, {"C", -1, 0, 9}};
    const TestListModule shorter[] = {{"A", 0}, {"B", 0}};
    const TestListModule longer[] = {{"A", 0}, {"B", 0}, {"C"}, {"D"}};
    const TestListModule renamed[] = {{"A", 0}, {"B", 0}, {"E"}};
    const TestListModule grouped[] = {{"A"}, {"B"}, {"C"}};
    struct Case {
        Span<const TestListModule> modules;
        StringView different;
    };
    const Case cases[] = {{source, "(module 'B')"},  {imports, "(module 'C')"},
                          {shorter, "(module 'C')"}, {longer, "(module 'D')"},
                          {renamed, "(module 'E')"}, {grouped, "(module 'A')"}};
    const StringView lists[] = {AllList, ClientList};
    for (const Case& entry : cases) {
        REQUIRE(scene.Put("Client", entry.modules, "server"));
        CHECK(scene.Refuses(lists, entry.different));
        CHECK(scene.reason.View().Contains("were built from different sources"));
    }
}

} // namespace script_cook_programs_tests_file
