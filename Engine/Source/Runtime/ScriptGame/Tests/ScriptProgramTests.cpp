#include <Base/InitializerList.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <ScriptGame/ScriptProgram.h>
#include <ScriptGame/Tests/ScriptProgramTestFiles.h>
#include <SparksVm/BytecodeFile.h>
#include <SparksVm/Opcode.h>
#include <TestSupport/Test.h>

// ScriptProgram 시험이다(Docs/Design/ScriptRuntime/34-EI6e.ko.md 32.92절 e-D4·EI6e2 상세 e2-D3):
// 정상 목록의 묶음 경계·모듈 수·모듈 경로, 빈 목록, 섞인 읽기(목록을 읽은 뒤 모듈 파일이 바뀜·
// 사라짐 — Busy), 형식 거부(format·modules·키·fileHash·file 경로·같은 path·떨어진 cycle·크기 상한·
// JSON 아님·깨진 bytecode·목록과 다른 모듈 경로), 목록 없음.
using namespace rocks;
using namespace rocks::test::script_game;
namespace script_program_tests_file {

namespace {

constexpr StringView ListPath = "Game/Sparks/Program.sparkprogram.json";
constexpr StringView ListFolder = "Game/Sparks/";

// 목록 크기 상한(16 MiB)과 모듈 크기 상한(64 MiB)을 하나 넘는 크기다(ScriptProgram.cpp와 같은 값).
constexpr uint64 OversizedList = 16ull * 1024 * 1024 + 1;
constexpr uint64 OversizedModule = 64ull * 1024 * 1024 + 1;

// 목록에 넣을 모듈 하나다. cycle이 음수면 `cycle` 키가 없다.
struct ProgramModuleSpec {
    StringView path;
    int64 cycle = -1;
};

// 실패 사유(reason 글자)를 실패 기록으로 남기고 거짓을 돌려준다(CHECK는 식만 보이므로 — 실패할
// 때만 부른다).
bool ProgramFail(const char* stage, StringView detail) noexcept {
    char buffer[512];
    FixedStringBuilder text(Span<char>(buffer, sizeof(buffer)));
    text.Append(detail);
    ::rocks::test::RecordFailure(text.CString(), stage, 0);
    return false;
}

// module에 문자열 하나를 더하고 그 번호를 돌려준다.
uint32 AddProgramString(sparks::BytecodeModule& module, StringView text) noexcept {
    const uint32 index = static_cast<uint32>(module.stringOffsets.Size());
    CHECK(module.stringOffsets.TryPushBack(static_cast<uint32>(module.stringBytes.Size())));
    CHECK(module.stringLengths.TryPushBack(static_cast<uint32>(text.ByteCount())));
    for (usize at = 0; at < text.ByteCount(); ++at) {
        CHECK(module.stringBytes.TryPushBack(text.Data()[at]));
    }

    return index;
}

// 경로가 path인 빈 모듈의 `.sparkc` byte다.
bool ProgramModuleBytes(Allocator& allocator, StringView path, Array<uint8>& out) noexcept {
    sparks::BytecodeModule module(allocator);
    module.compiler = AddProgramString(module, "test");
    module.path = AddProgramString(module, path);
    out.Clear();
    return WriteBytecodeFile(module, out).IsOk();
}

// byte의 BLAKE3 소문자 hex다.
void ProgramHex(Span<const uint8> bytes, String& out) noexcept {
    char text[ContentHash::HexBytes + 1];
    ContentHasher::Hash(bytes).ToHex(text);
    CHECK(out.TryAssign(StringView(text, ContentHash::HexBytes)));
}

// 모듈 파일을 두고 목록을 쓰는 장면이다. 모듈 파일은 `Game/Sparks/Modules/<path>.sparkc`이다.
struct ProgramScene {
    ProgramScene() noexcept : files(allocator), list(allocator), reason(allocator) {
    }

    // specs의 모듈 파일을 두고 목록 원문을 list에 만든다(쓰지는 않는다).
    bool Prepare(Span<const ProgramModuleSpec> specs) noexcept {
        list.Clear();
        list.Append("{\"format\": 1, \"modules\": [");
        Array<uint8> bytes(allocator);
        String hex(allocator);
        for (usize at = 0; at < specs.Size(); ++at) {
            const ProgramModuleSpec& spec = specs[at];
            if (!ProgramModuleBytes(allocator, spec.path, bytes)) {
                return false;
            }

            StringBuilder<128> file(allocator);
            file.AppendFormat("{}Modules/{}.sparkc", ListFolder, spec.path);
            if (!files.Put(file.View(), bytes.View())) {
                return false;
            }

            ProgramHex(bytes.View(), hex);
            list.Append(at == 0 ? "" : ", ");
            list.Append("{\"package\": \"Game\", \"path\": \"");
            list.Append(spec.path);
            list.Append("\", \"file\": \"Modules/");
            list.Append(spec.path);
            list.Append(".sparkc\", \"fileHash\": \"");
            list.Append(hex.View());
            list.Append("\"");
            if (spec.cycle >= 0) {
                list.AppendFormat(", \"cycle\": {}", spec.cycle);
            }

            list.Append("}");
        }

        list.Append("]}\n");
        return !list.HasFailed();
    }

    bool Write() noexcept {
        return files.PutText(ListPath, list.View());
    }

    Result<UniquePtr<ScriptProgram>> Load() noexcept {
        reason.Clear();
        return ScriptProgram::Load(files, ListPath, reason);
    }

    // 목록 원문의 from을 to로 바꿔 쓴다(형식 거부 시험).
    bool WriteReplaced(StringView from, StringView to) noexcept {
        String text(allocator);
        if (!text.TryAssign(list.View()) ||
            !text.TryReplace(from, to, StringComparison::CaseSensitive)) {
            return false;
        }

        return files.PutText(ListPath, text.View());
    }

    // 목록을 text로 쓰고 읽어 error와 reason 조각을 본다.
    bool Refuses(StringView text, ErrorCode error, StringView fragment) noexcept {
        if (!files.PutText(ListPath, text)) {
            return false;
        }

        return RefusesWritten(error, fragment);
    }

    bool RefusesWritten(ErrorCode error, StringView fragment) noexcept {
        auto loaded = Load();
        if (loaded) {
            return ProgramFail("load", "succeeded");
        }

        if (loaded.Error() != error) {
            return ProgramFail(ErrorCodeName(loaded.Error()), reason.View());
        }

        return reason.View().Contains(fragment) || ProgramFail("reason", reason.View());
    }

    SystemAllocator allocator;
    ProgramTestFiles files;
    StringBuilder<1024> list;
    StringBuilder<512> reason;
};

bool PathIs(const sparks::BytecodeModule& module, StringView path) noexcept {
    return module.path != sparks::NoBytecodeIndex && module.String(module.path) == path;
}

} // namespace

// 정상 목록: 연속한 같은 cycle이 한 묶음이고 나머지는 하나짜리다. 모듈은 목록 순이고 그 파일
// 경로를 기억한다.
TEST(ScriptProgram_LoadsGroups) {
    ProgramScene scene;
    const ProgramModuleSpec specs[] = {
        {"Ping", 0}, {"Pong", 0}, {"Zed"}, {"Left", 1}, {"Right", 1}, {"Main"},
    };
    REQUIRE(scene.Prepare(specs));
    REQUIRE(scene.Write());
    auto loaded = scene.Load();
    if (!loaded) {
        ProgramFail("load", scene.reason.View());
    }

    REQUIRE(loaded);
    const ScriptProgram& program = *loaded.Value();
    REQUIRE(program.ModuleCount() == 6);
    for (usize at = 0; at < 6; ++at) {
        CHECK(PathIs(program.Module(at), specs[at].path));
    }

    CHECK(program.ModuleFile(2).EndsWith("Modules/Zed.sparkc", StringComparison::CaseSensitive) ||
          program.ModuleFile(2).EndsWith("Modules\\Zed.sparkc", StringComparison::CaseSensitive));
    REQUIRE(program.GroupCount() == 4);
    const usize sizes[] = {2, 1, 2, 1};
    usize first = 0;
    for (usize group = 0; group < 4; ++group) {
        const Span<const sparks::BytecodeModule* const> members = program.Group(group);
        REQUIRE(members.Size() == sizes[group]);
        for (usize at = 0; at < members.Size(); ++at) {
            CHECK(members[at] == &program.Module(first + at));
        }

        first += members.Size();
    }
}

// 구성원이 하나인 cycle 묶음은 하나짜리 묶음이다(도구는 쓰지 않지만 뜻이 분명하다 — e2-D3).
TEST(ScriptProgram_SingleMemberCycleIsOneGroup) {
    ProgramScene scene;
    const ProgramModuleSpec specs[] = {{"Solo", 7}, {"Next"}};
    REQUIRE(scene.Prepare(specs));
    REQUIRE(scene.Write());
    auto loaded = scene.Load();
    if (!loaded) {
        ProgramFail("load", scene.reason.View());
    }

    REQUIRE(loaded);
    REQUIRE(loaded.Value()->GroupCount() == 2);
    CHECK(loaded.Value()->Group(0).Size() == 1);
    CHECK(PathIs(*loaded.Value()->Group(0)[0], "Solo"));
    CHECK(loaded.Value()->Group(1).Size() == 1);
}

// 폴더 없는 목록 경로(작업 폴더의 목록)면 모듈 파일은 항목 file 그대로다.
TEST(ScriptProgram_ListWithoutFolder) {
    ProgramScene scene;
    const ProgramModuleSpec specs[] = {{"Ping"}};
    REQUIRE(scene.Prepare(specs));
    Array<uint8> bytes(scene.allocator);
    REQUIRE(ProgramModuleBytes(scene.allocator, "Ping", bytes));
    REQUIRE(scene.files.Put("Modules/Ping.sparkc", bytes.View()));
    constexpr StringView RootList = "Program.sparkprogram.json";
    REQUIRE(scene.files.PutText(RootList, scene.list.View()));
    auto loaded = ScriptProgram::Load(scene.files, RootList, scene.reason);
    if (!loaded) {
        ProgramFail("load", scene.reason.View());
    }

    REQUIRE(loaded);
    REQUIRE(loaded.Value()->ModuleCount() == 1);
    CHECK(loaded.Value()->ModuleFile(0) == "Modules/Ping.sparkc");
}

// 빈 목록은 모듈·묶음이 없는 프로그램이다(패키지를 모두 지운 프로젝트).
TEST(ScriptProgram_EmptyList) {
    ProgramScene scene;
    REQUIRE(scene.Prepare(Span<const ProgramModuleSpec>()));
    REQUIRE(scene.Write());
    auto loaded = scene.Load();
    REQUIRE(loaded);
    CHECK(loaded.Value()->ModuleCount() == 0);
    CHECK(loaded.Value()->GroupCount() == 0);
}

// 섞인 읽기: 목록을 읽은 뒤 모듈 파일이 바뀌거나 사라지면 Busy와 문장이다(다시 해 볼 수 있다).
TEST(ScriptProgram_MixedReadIsBusy) {
    ProgramScene scene;
    const ProgramModuleSpec specs[] = {{"Ping"}, {"Pong"}};
    REQUIRE(scene.Prepare(specs));
    REQUIRE(scene.Write());
    REQUIRE(scene.files.gateAfter.TryAssign(ListPath));
    REQUIRE(scene.files.gateTarget.TryAssign("Game/Sparks/Modules/Pong.sparkc"));
    REQUIRE(ProgramModuleBytes(scene.allocator, "Other", scene.files.gateContent));
    CHECK(scene.RefusesWritten(ErrorCode::Busy, "the Sparks program changed while it was read"));
    CHECK(scene.files.gateApplied);
    CHECK(scene.reason.View().Contains("Pong.sparkc"));

    // 다시 맞춘 목록(다음 저장)이면 읽힌다.
    REQUIRE(scene.Prepare(specs));
    REQUIRE(scene.Write());
    CHECK(scene.Load());

    REQUIRE(scene.files.gateAfter.TryAssign(ListPath));
    scene.files.gateRemove = true;
    scene.files.gateApplied = false;
    CHECK(scene.RefusesWritten(ErrorCode::Busy, "the Sparks module file is missing: "));
    CHECK(scene.reason.View().Contains("Pong.sparkc (the program changed while it was read, or the "
                                       "output is incomplete)",
                                       StringComparison::CaseSensitive));
    CHECK(scene.files.gateApplied);
}

// 목록의 `strip`(이 프로그램에서 뺀 코드 — SparksLanguage 14.7절)이다. 읽기는 실행 파일과 대조하지
// 않는다(쿠킹도 읽는다).
TEST(ScriptProgram_ReadsStrip) {
    ProgramScene scene;
    const ProgramModuleSpec specs[] = {{"Ping"}};
    REQUIRE(scene.Prepare(specs));
    REQUIRE(scene.Write());
    auto whole = scene.Load();
    REQUIRE(whole);
    CHECK(whole.Value()->Strip() == sparks::CodeStrip::None);

    REQUIRE(scene.WriteReplaced("\"modules\"", "\"strip\": \"server\", \"modules\""));
    auto server = scene.Load();
    REQUIRE(server);
    CHECK(server.Value()->Strip() == sparks::CodeStrip::Server);
    CHECK(server.Value()->ModuleCount() == 1);

    REQUIRE(scene.WriteReplaced("\"modules\"", "\"strip\": \"client\", \"modules\""));
    auto client = scene.Load();
    REQUIRE(client);
    CHECK(client.Value()->Strip() == sparks::CodeStrip::Client);

    for (const char* value : {"\"\"", "\"none\"", "\"Server\"", "1", "null"}) {
        StringBuilder<64> replaced(scene.allocator);
        replaced.AppendFormat("\"strip\": {}, \"modules\"", value);
        REQUIRE(scene.WriteReplaced("\"modules\"", replaced.View()));
        CHECK(scene.RefusesWritten(ErrorCode::CorruptData,
                                   "'strip' is not \"server\" or \"client\""));
    }
}

// 목록의 `declarations`(선언 묶음)는 byte 그대로 읽는다.
TEST(ScriptProgram_ReadsDeclarations) {
    ProgramScene scene;
    const ProgramModuleSpec specs[] = {{"Ping"}};
    REQUIRE(scene.Prepare(specs));
    REQUIRE(scene.Write());
    auto without = scene.Load();
    REQUIRE(without);
    CHECK(without.Value()->Declarations().IsEmpty());

    // 이 모듈은 내용을 보지 않는다. byte와 hash만 맞춘다.
    const uint8 content[] = {1, 2, 3};
    REQUIRE(scene.files.Put("Game/Sparks/Modules/D.sparkdecl", content));
    String hex(scene.allocator);
    ProgramHex(content, hex);
    StringBuilder<256> entry(scene.allocator);
    const auto with = [&](StringView file, StringView hash) noexcept {
        entry.Clear();
        entry.AppendFormat("\"declarations\": {{\"file\": \"{}\", \"fileHash\": \"{}\"}}, "
                           "\"modules\"",
                           file, hash);
        return scene.WriteReplaced("\"modules\"", entry.View());
    };
    REQUIRE(with("Modules/D.sparkdecl", hex.View()));
    auto loaded = scene.Load();
    REQUIRE(loaded);
    REQUIRE(loaded.Value()->Declarations().Size() == 3);
    CHECK(loaded.Value()->Declarations()[2] == 3);
    CHECK(loaded.Value()->ModuleCount() == 1);

    // 없는 파일과 다른 byte는 섞인 읽기다.
    REQUIRE(with("Modules/None.sparkdecl", hex.View()));
    CHECK(scene.RefusesWritten(ErrorCode::Busy, "the Sparks declaration file is missing: "));
    REQUIRE(scene.files.Put("Game/Sparks/Modules/D.sparkdecl", Span<const uint8>(content, 2)));
    REQUIRE(with("Modules/D.sparkdecl", hex.View()));
    CHECK(scene.RefusesWritten(ErrorCode::Busy, "changed while it was read"));

    constexpr StringView Shape = "'declarations' does not name a file";
    REQUIRE(with("../D.sparkdecl", hex.View()));
    CHECK(scene.RefusesWritten(ErrorCode::CorruptData, Shape));
    REQUIRE(with("Modules/D.sparkdecl", "00"));
    CHECK(scene.RefusesWritten(ErrorCode::CorruptData, Shape));
    REQUIRE(scene.WriteReplaced("\"modules\"", "\"declarations\": 1, \"modules\""));
    CHECK(scene.RefusesWritten(ErrorCode::CorruptData, Shape));
    REQUIRE(scene.WriteReplaced("\"modules\"", "\"declarations\": {}, \"modules\""));
    CHECK(scene.RefusesWritten(ErrorCode::CorruptData, Shape));
}

// 뺀 코드가 필요한 실행 파일에서는 돌지 않는다. 빼지 않은 프로그램은 어디서나 된다.
TEST(ScriptProgram_StripRuns) {
    using sparks::CodeStrip;
    using sparks::CodeStripRuns;
    static_assert(CodeStripRuns(CodeStrip::None, true, true));
    static_assert(CodeStripRuns(CodeStrip::None, false, true));
    static_assert(CodeStripRuns(CodeStrip::None, true, false));
    static_assert(!CodeStripRuns(CodeStrip::Server, true, true));
    static_assert(CodeStripRuns(CodeStrip::Server, false, true));
    static_assert(!CodeStripRuns(CodeStrip::Server, true, false));
    static_assert(!CodeStripRuns(CodeStrip::Client, true, true));
    static_assert(!CodeStripRuns(CodeStrip::Client, false, true));
    static_assert(CodeStripRuns(CodeStrip::Client, true, false));
    CodeStrip strip = CodeStrip::Client;
    CHECK(!sparks::ParseCodeStrip("", strip));
    CHECK(strip == CodeStrip::Client);
}

// 목록 형식 거부다.
TEST(ScriptProgram_RefusesListShape) {
    ProgramScene scene;
    CHECK(scene.RefusesWritten(ErrorCode::NotFound, "the Sparks program list was not found"));
    CHECK(scene.Refuses("{\"format\": 2, \"modules\": []}", ErrorCode::Unsupported,
                        "format 2 is not supported"));
    CHECK(scene.Refuses("{\"format\": 1}", ErrorCode::CorruptData, "'modules' is not an array"));
    CHECK(scene.Refuses("{\"modules\": []}", ErrorCode::CorruptData, "'format' is missing"));
    CHECK(scene.Refuses("[]", ErrorCode::CorruptData, "not a JSON object"));
    CHECK(scene.Refuses("{\"format\": 1, \"modules\": [", ErrorCode::CorruptData, "not JSON"));
    CHECK(scene.Refuses("{\"format\": 1, \"modules\": [3]}", ErrorCode::CorruptData,
                        "not an object"));

    const ProgramModuleSpec specs[] = {{"Ping"}};
    REQUIRE(scene.Prepare(specs));
    String hex(scene.allocator);
    {
        Array<uint8> bytes(scene.allocator);
        REQUIRE(ProgramModuleBytes(scene.allocator, "Ping", bytes));
        ProgramHex(bytes.View(), hex);
    }

    // 키 빠짐·빈 값.
    REQUIRE(scene.WriteReplaced("\"package\": \"Game\", ", ""));
    CHECK(scene.RefusesWritten(ErrorCode::CorruptData, "has no 'package' string"));
    REQUIRE(scene.WriteReplaced("\"path\": \"Ping\"", "\"path\": \"\""));
    CHECK(scene.RefusesWritten(ErrorCode::CorruptData, "has no 'path' string"));

    // fileHash 길이·대문자.
    String shorter(scene.allocator);
    REQUIRE(shorter.TryAssign(StringView(hex.Data(), hex.ByteCount() - 1)));
    REQUIRE(scene.WriteReplaced(hex.View(), shorter.View()));
    CHECK(scene.RefusesWritten(ErrorCode::CorruptData, "not 64 lowercase hex digits"));
    String upper(scene.allocator);
    REQUIRE(upper.TryAssign(hex.View()));
    REQUIRE(upper.TryReplace("a", "A", StringComparison::CaseSensitive));
    if (upper.View() == hex.View()) {
        REQUIRE(upper.TryReplace("b", "B", StringComparison::CaseSensitive));
    }

    REQUIRE(upper.View() != hex.View());
    REQUIRE(scene.WriteReplaced(hex.View(), upper.View()));
    CHECK(scene.RefusesWritten(ErrorCode::CorruptData, "not 64 lowercase hex digits"));

    // file 경로: 위로 나감·절대·드라이브·빈 구간·역슬래시·`.`.
    const StringView badFiles[] = {"../Ping.sparkc",         "/Modules/Ping.sparkc",
                                   "C:/Ping.sparkc",         "Modules//Ping.sparkc",
                                   "Modules\\\\Ping.sparkc", "./Modules/Ping.sparkc"};
    for (const StringView bad : badFiles) {
        REQUIRE(scene.WriteReplaced("Modules/Ping.sparkc", bad));
        CHECK(scene.RefusesWritten(ErrorCode::CorruptData, "not a relative path below the list"));
    }

    // cycle 음수·정수 아님.
    REQUIRE(scene.WriteReplaced("\"}", "\", \"cycle\": -1}"));
    CHECK(scene.RefusesWritten(ErrorCode::CorruptData, "'cycle' that is not a non-negative"));
    REQUIRE(scene.WriteReplaced("\"}", "\", \"cycle\": \"0\"}"));
    CHECK(scene.RefusesWritten(ErrorCode::CorruptData, "'cycle' that is not a non-negative"));
}

// 같은 path 둘·떨어진 cycle은 CorruptData다.
TEST(ScriptProgram_RefusesDuplicatesAndSplitCycles) {
    ProgramScene scene;
    const ProgramModuleSpec twice[] = {{"Ping"}, {"Ping"}};
    REQUIRE(scene.Prepare(twice));
    REQUIRE(scene.Write());
    CHECK(scene.RefusesWritten(ErrorCode::CorruptData, "module 'Ping' is listed twice"));

    const ProgramModuleSpec split[] = {{"Ping", 0}, {"Zed"}, {"Pong", 0}};
    REQUIRE(scene.Prepare(split));
    REQUIRE(scene.Write());
    CHECK(scene.RefusesWritten(ErrorCode::CorruptData, "cycle 0 is not contiguous"));

    // 다른 번호의 묶음이 이어지면 두 묶음이다(번호 순서는 보지 않는다).
    const ProgramModuleSpec next[] = {{"Ping", 1}, {"Pong", 1}, {"Left", 0}};
    REQUIRE(scene.Prepare(next));
    REQUIRE(scene.Write());
    auto loaded = scene.Load();
    REQUIRE(loaded);
    CHECK(loaded.Value()->GroupCount() == 2);
}

// 크기 상한·깨진 bytecode·목록과 다른 모듈 경로다.
TEST(ScriptProgram_RefusesModuleFiles) {
    ProgramScene scene;
    REQUIRE(scene.files.PutText(ListPath, "{}", OversizedList));
    CHECK(scene.RefusesWritten(ErrorCode::CorruptData, "larger than 16 MiB"));

    const ProgramModuleSpec specs[] = {{"Ping"}};
    REQUIRE(scene.Prepare(specs));
    REQUIRE(scene.Write());
    Array<uint8> bytes(scene.allocator);
    REQUIRE(ProgramModuleBytes(scene.allocator, "Ping", bytes));
    REQUIRE(scene.files.Put("Game/Sparks/Modules/Ping.sparkc", bytes.View(), OversizedModule));
    CHECK(scene.RefusesWritten(ErrorCode::CorruptData, "larger than 64 MiB"));

    // 깨진 bytecode(hash는 맞다 — 목록이 그 byte를 가리킨다).
    const StringView broken = "not a sparkc file";
    REQUIRE(scene.files.PutText("Game/Sparks/Modules/Ping.sparkc", broken));
    String hex(scene.allocator);
    ProgramHex(Span<const uint8>(reinterpret_cast<const uint8*>(broken.Data()), broken.ByteCount()),
               hex);
    String good(scene.allocator);
    ProgramHex(bytes.View(), good);
    REQUIRE(scene.WriteReplaced(good.View(), hex.View()));
    CHECK(
        scene.RefusesWritten(ErrorCode::CorruptData, "the Sparks module 'Ping' could not be read"));

    // 다른 형식 버전의 파일(hash는 맞다)은 손상이 아니라 다시 빌드할 파일이다. 앞 형식과 뒤 형식이
    // 같다. 버전은 네 byte magic 뒤의 U32다.
    REQUIRE(bytes[4] == sparks::BytecodeFormatVersion);
    for (const int32 step : {-1, 1}) {
        Array<uint8> stale(scene.allocator);
        REQUIRE(ProgramModuleBytes(scene.allocator, "Ping", stale));
        stale[4] = static_cast<uint8>(static_cast<int32>(stale[4]) + step);
        REQUIRE(scene.files.Put("Game/Sparks/Modules/Ping.sparkc", stale.View()));
        ProgramHex(stale.View(), hex);
        REQUIRE(scene.WriteReplaced(good.View(), hex.View()));
        CHECK(scene.RefusesWritten(ErrorCode::Unsupported,
                                   "the Sparks module 'Ping' was built by another engine version"));
        CHECK(scene.RefusesWritten(ErrorCode::Unsupported, "build the scripts again"));
    }

    // 다른 경로의 모듈 파일(hash는 맞다).
    Array<uint8> other(scene.allocator);
    REQUIRE(ProgramModuleBytes(scene.allocator, "Pong", other));
    REQUIRE(scene.files.Put("Game/Sparks/Modules/Ping.sparkc", other.View()));
    ProgramHex(other.View(), hex);
    REQUIRE(scene.WriteReplaced(good.View(), hex.View()));
    CHECK(scene.RefusesWritten(ErrorCode::CorruptData, "which holds module 'Pong'"));
}

} // namespace script_program_tests_file
