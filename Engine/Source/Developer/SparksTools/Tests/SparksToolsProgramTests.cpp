#include <Base/InitializerList.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Time/DateTime.h>
#include <Core/Text/Json.h>
#include <SparksCompiler/ScriptDeclarations.h>
#include <SparksVm/Bytecode.h>
#include <SparksVm/BytecodeFile.h>
#include "SparksToolsTestSupport.h"

// `sparks build --program`·`--issue-ids`
// 시험이다(Docs/Design/SparksTools/03-CheckBuildIds.ko.md 7.5절,
// Docs/Design/ScriptRuntime/33-EI6d.ko.md 32.83절 EI6d1): 프로그램 목록의 적재 순서(import SCC 위상
// 순·순환 묶음)와 hash, 내용 주소 모듈 이름, 같은 내용은 다시 쓰지 않음, 두 세대 정리, 출력 잠금,
// 진단이면 목록 그대로, 발급 대기 거부와 발급 뒤 쓰기.
using namespace rocks;
using namespace rocks::sparks;
namespace sparks_tools_program_tests_file {

using namespace rocks::test::sparks_tools;

namespace {

constexpr StringView ProgramGameManifest =
    "{ name: \"Game\", sparks: 1, profile: \"core\", dependencies: [\"Lib\"] }\n";
constexpr StringView ProgramLibManifest = "{ name: \"Lib\", sparks: 1, profile: \"core\" }\n";

// Ping·Pong은 서로 import한다(순환 묶음). Main은 Lib.Util과 Ping을, Zed는 아무것도 import하지
// 않는다.
constexpr StringView ProgramMain = R"(import Lib.Util;
import Ping;

fn Start(): int {
    return Base() + PingValue();
}
)";
constexpr StringView ProgramPing = R"(import Pong;

fn PingValue(): int {
    return 1;
}

fn PingNext(): int {
    return PongValue();
}
)";
constexpr StringView ProgramPong = R"(import Ping;

fn PongValue(): int {
    return PingValue();
}
)";
constexpr StringView ProgramUtil = "fn Base(): int {\n    return 1;\n}\n";

// Zed의 원문 세 판이다(세대마다 다른 byte).
constexpr StringView ProgramZedFirst = "fn Alone(): int {\n    return 3;\n}\n";
constexpr StringView ProgramZedSecond = "fn Alone(): int {\n    return 4;\n}\n";
constexpr StringView ProgramZedThird = "fn Alone(): int {\n    return 5;\n}\n";
// 목록 시각을 옛날로 둔다(같은 내용 build가 시각을 지금으로 바꾸는지 본다 — 7.5절 개정 25).
constexpr int64 ProgramOldTicks = 630822816000000000ll; // 2000-01-01 UTC

// Use는 Lib.Const의 상수를 쓴다. 상수 값만 바꾸면 Use 원문은 그대로인데 byte가 바뀐다.
constexpr StringView ProgramUse = R"(import Lib.Const;

fn Read(): int {
    return Seed;
}
)";
constexpr StringView ProgramConstFirst = "const Seed: int = 1;\n";
constexpr StringView ProgramConstSecond = "const Seed: int = 2;\n";
constexpr StringView ProgramConstThird = "const Seed: int = 3;\n";

// 관리 출력 모듈 이름의 hash hex 글자 수다.
constexpr usize ProgramNameHashDigits = 32;

bool ProgramWriteSources(TempFolder& temp) noexcept {
    return temp.Write("Src/Game/SparksPackage.json5", ProgramGameManifest) &&
           temp.Write("Src/Game/Main.spark", ProgramMain) &&
           temp.Write("Src/Game/Ping.spark", ProgramPing) &&
           temp.Write("Src/Game/Pong.spark", ProgramPong) &&
           temp.Write("Src/Game/Zed.spark", ProgramZedFirst) &&
           temp.Write("Src/Lib/SparksPackage.json5", ProgramLibManifest) &&
           temp.Write("Src/Lib/Util.spark", ProgramUtil);
}

bool ProgramReadBytes(StringView path, Array<uint8>& out) noexcept {
    platform::File file;
    if (!file.Open(platform::PhysicalFileSystem(), path.Data(), path.ByteCount(),
                   platform::FileOpenMode::ReadExisting)) {
        return false;
    }

    uint64 size = 0;
    const bool ok = file.Size(size) && out.TryResize(static_cast<usize>(size)) &&
                    (size == 0 || file.ReadExact(out.Data(), out.Size()).status);
    const bool closed = static_cast<bool>(file.Close());
    return ok && closed;
}

bool ProgramReadText(Allocator& allocator, StringView path, String& out) noexcept {
    Array<uint8> bytes(allocator);
    return ProgramReadBytes(path, bytes) &&
           out.TryAssign(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));
}

bool ProgramExists(StringView path) noexcept {
    bool exists = false;
    return platform::PhysicalFileSystem().FileExists(path.Data(), path.ByteCount(), exists) &&
           exists;
}

bool ProgramFolderExists(StringView path) noexcept {
    bool exists = false;
    return platform::PhysicalFileSystem().DirectoryExists(path.Data(), path.ByteCount(), exists) &&
           exists;
}

bool ProgramSameBytes(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    bool same = left.Size() == right.Size();
    for (usize at = 0; same && at < left.Size(); ++at) {
        same = left[at] == right[at];
    }

    return same;
}

// hash의 소문자 hex 64자다.
void ProgramHex(const ContentHash& hash, String& out) noexcept {
    char text[ContentHash::HexBytes + 1];
    hash.ToHex(text);
    CHECK(out.TryAssign(StringView(text, ContentHash::HexBytes)));
}

void ProgramHex(const uint8 (&bytes)[BytecodeHashBytes], String& out) noexcept {
    ContentHash hash;
    for (usize at = 0; at < BytecodeHashBytes; ++at) {
        hash.bytes[at] = bytes[at];
    }

    ProgramHex(hash, out);
}

// 목록 항목 하나의 기대값이다. stem은 `<패키지>/<모듈 경로>`다.
struct ProgramExpected {
    StringView package;
    StringView path;
    StringView stem;
    int64 cycle; // 순환 묶음이 아니면 -1
};

constexpr int64 ProgramNoCycle = -1;

// 목록 항목 file(목록 폴더 기준 — 7.5절 개정 24)의 파일 시스템 경로다. listFolder는 목록 폴더의
// temp 기준 경로(`Out/`이거나 빈 값)다.
String ProgramOutPath(Allocator& allocator, TempFolder& temp, StringView listFolder,
                      StringView file) noexcept {
    String relative(allocator);
    CHECK(relative.TryAppend(listFolder));
    CHECK(relative.TryAppend(file));
    return temp.PathOf(relative.View());
}

// 목록이 `Out/`에 있고 `--out`이 `Out`인 배치(file에 폴더 접두 없음)다.
constexpr StringView ProgramListInOut = "Out/";

// 목록 파일이 expected 순서·값인지, 모듈 이름이 내용 주소인지(moduleFolder — `--out`의 목록 폴더
// 기준 접두), hash가 파일 byte·`.sparkc` 머리와 같은지 본다. 항목마다 file 값을 files에 돌려준다.
void ProgramCheckList(Allocator& allocator, TempFolder& temp, StringView program,
                      Span<const ProgramExpected> expected, Array<String>& files,
                      StringView listFolder = ProgramListInOut,
                      StringView moduleFolder = StringView()) noexcept {
    files.Clear();
    Array<uint8> bytes(allocator);
    REQUIRE(ProgramReadBytes(program, bytes));
    const StringView text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    CHECK(text.EndsWith("}\n", StringComparison::CaseSensitive));
    JsonDocument document(allocator);
    REQUIRE(document.Parse(text).Succeeded());
    const JsonValue root = document.Root();
    auto format = root.Find("format").TryGetInt64();
    REQUIRE(format);
    CHECK(format.Value() == 1);
    const JsonValue modules = root.Find("modules");
    REQUIRE(modules.Size() == expected.Size());
    for (usize at = 0; at < expected.Size(); ++at) {
        const JsonValue item = modules.At(at);
        const ProgramExpected& want = expected[at];
        CHECK(item.Find("package").GetString() == want.package);
        CHECK(item.Find("path").GetString() == want.path);
        const JsonValue cycle = item.Find("cycle");
        if (want.cycle == ProgramNoCycle) {
            CHECK(!cycle.IsValid());
        } else {
            auto value = cycle.TryGetInt64();
            REQUIRE(value);
            CHECK(value.Value() == want.cycle);
        }

        // 파일 byte의 hash가 fileHash이고, 이름은 `<stem>.<fileHash 앞 32 hex>.sparkc`다.
        const StringView file = item.Find("file").GetString();
        String copy(allocator);
        REQUIRE(copy.TryAssign(file));
        REQUIRE(files.TryPushBack(Move(copy)));
        const String path = ProgramOutPath(allocator, temp, listFolder, file);
        Array<uint8> encoded(allocator);
        REQUIRE(ProgramReadBytes(path.View(), encoded));
        String hex(allocator);
        ProgramHex(ContentHasher::Hash(encoded.View()), hex);
        CHECK(item.Find("fileHash").GetString() == hex.View());
        String name(allocator);
        REQUIRE(name.TryAppend(moduleFolder));
        REQUIRE(name.TryAppend(want.stem));
        REQUIRE(name.TryAppend("."));
        REQUIRE(name.TryAppend(StringView(hex.Data(), ProgramNameHashDigits)));
        REQUIRE(name.TryAppend(".sparkc"));
        CHECK(file == name.View());

        // 머리 hash는 `.sparkc` 머리 값과 같다.
        BytecodeModule module(allocator);
        BytecodeRejection rejection;
        REQUIRE(ReadBytecodeFile(encoded.View(), module, rejection));
        ProgramHex(module.contentHash, hex);
        CHECK(item.Find("contentHash").GetString() == hex.View());
        ProgramHex(module.interfaceHash, hex);
        CHECK(item.Find("interfaceHash").GetString() == hex.View());
    }
}

// 목록 폴더(`Out/`)의 목록이 가리키는 선언 묶음을 읽고 목록 기준 경로를 file에 준다. 프로그램의
// 정체는 목록 순서로 읽은 모듈에서 구한다(게임과 같다).
bool ProgramReadDeclarations(Allocator& allocator, TempFolder& temp, StringView program,
                             String& file, ScriptDeclarations& out) noexcept {
    String text(allocator);
    JsonDocument document(allocator);
    if (!ProgramReadText(allocator, program, text) || !document.Parse(text.View()).Succeeded()) {
        return false;
    }

    const JsonValue entry = document.Root().Find("declarations");
    const JsonValue modules = document.Root().Find("modules");
    Array<BytecodeModule> loaded(allocator);
    Array<const BytecodeModule*> pointers(allocator);
    Array<uint8> bytes(allocator);
    if (!entry.IsObject() || !loaded.TryReserve(modules.Size())) {
        return false;
    }

    for (usize at = 0; at < modules.Size(); ++at) {
        const String path = ProgramOutPath(allocator, temp, ProgramListInOut,
                                           modules.At(at).Find("file").GetString());
        BytecodeRejection rejection;
        BytecodeModule module(allocator);
        if (!ProgramReadBytes(path.View(), bytes) ||
            !ReadBytecodeFile(bytes.View(), module, rejection) ||
            !loaded.TryPushBack(rocks::Move(module)) || !pointers.TryPushBack(&loaded[at])) {
            return false;
        }
    }

    const StringView name = entry.Find("file").GetString();
    const String path = ProgramOutPath(allocator, temp, ProgramListInOut, name);
    String hex(allocator);
    StringBuilder<128> expected(allocator);
    if (!file.TryAssign(name) || !ProgramReadBytes(path.View(), bytes)) {
        return false;
    }

    ProgramHex(ContentHasher::Hash(bytes.View()), hex);
    CHECK(entry.Find("fileHash").GetString() == hex.View());
    expected.AppendFormat("Declarations.{}.sparkdecl",
                          StringView(hex.Data(), ProgramNameHashDigits));
    CHECK(name == expected.View());
    StringBuilder<256> reason(allocator);
    return out.Read(bytes.View(), HashScriptProgram(pointers.View()), reason).IsOk();
}

int32 ProgramRun(Allocator& allocator, Span<const StringView> arguments,
                 BufferOutput& output) noexcept {
    return RunCommand(allocator, platform::PhysicalFileSystem(), arguments, output);
}

// Game.Use가 Lib.Const를 import하는 두 패키지를 쓴다.
bool ProgramWriteConstSources(TempFolder& temp) noexcept {
    return temp.Write("Src/Game/SparksPackage.json5", ProgramGameManifest) &&
           temp.Write("Src/Game/Use.spark", ProgramUse) &&
           temp.Write("Src/Lib/SparksPackage.json5", ProgramLibManifest) &&
           temp.Write("Src/Lib/Const.spark", ProgramConstFirst);
}

// 목록의 Game.Use 항목(둘째 — Lib.Const 뒤)의 모듈 파일 경로다.
String ProgramUseFile(Allocator& allocator, TempFolder& temp, StringView program) noexcept {
    const ProgramExpected order[] = {
        {"Lib", "Const", "Lib/Const", ProgramNoCycle},
        {"Game", "Use", "Game/Use", ProgramNoCycle},
    };
    Array<String> files(allocator);
    ProgramCheckList(allocator, temp, program, order, files);
    CHECK(files.Size() == 2);
    return files.Size() == 2 ? ProgramOutPath(allocator, temp, ProgramListInOut, files[1].View())
                             : String(allocator);
}

} // namespace

// `--out`이 목록 폴더 밖이면 사용법 오류(2)이고 아무것도 쓰지 않는다(7.5절 개정 24 — 목록의 file은
// 목록 폴더 기준이다). 목록 폴더 그 자체는 받는다(file에 접두 없음).
TEST(SparksTools_BuildProgramNeedsOutInsideListFolder) {
    SystemAllocator allocator;
    {
        TempFolder temp(allocator);
        REQUIRE(ProgramWriteSources(temp));
        const String source = temp.PathOf("Src");
        const String out = temp.PathOf("Out");
        const String program = temp.PathOf("Lists/Program.sparkprogram.json");
        const StringView arguments[] = {"build",     "--out",        out.View(),
                                        "--program", program.View(), source.View()};
        BufferOutput output(allocator);
        CHECK(ProgramRun(allocator, arguments, output) == ExitUsage);
        CHECK(output.error.View().StartsWith("sparks: '--out' must be the folder of the --program "
                                             "file or a folder below it\n",
                                             StringComparison::CaseSensitive));
        CHECK(output.output.IsEmpty());
        CHECK(!ProgramFolderExists(out.View()));
        CHECK(!ProgramExists(program.View()));

        // 한 단계 위로 나갔다 들어오는 경로도 문자 단위로 정규화해 본다(`Lists/../Out` 밖).
        const String sibling = temp.PathOf("Lists/../Out");
        const StringView climbing[] = {"build",     "--out",        sibling.View(),
                                       "--program", program.View(), source.View()};
        BufferOutput climbed(allocator);
        CHECK(ProgramRun(allocator, climbing, climbed) == ExitUsage);
    }
}

// Windows에서는 대소문자·구분자만 다른 같은 폴더가 목록 폴더다(리뷰 nit — 호출자마다 표기가 다를 수
// 있다). 목록의 file은 `--out` 표기를 따른다.
TEST(SparksTools_BuildProgramFolderIgnoresCaseOnWindows) {
    if (Path::HostStyle() != PathStyle::Windows) {
        return;
    }

    SystemAllocator allocator;
    {
        TempFolder temp(allocator);
        REQUIRE(ProgramWriteSources(temp));
        const String source = temp.PathOf("Src");
        const String out = temp.PathOf("Out");
        String program = temp.PathOf("Program.sparkprogram.json");
        program.ToLowerAscii();
        REQUIRE(program.TryReplace("/", "\\", StringComparison::CaseSensitive));
        const StringView arguments[] = {"build",     "--out",        out.View(),
                                        "--program", program.View(), source.View()};
        BufferOutput output(allocator);
        CHECK(ProgramRun(allocator, arguments, output) == ExitSuccess);
        CHECK(output.error.IsEmpty());
        Array<uint8> bytes(allocator);
        REQUIRE(ProgramReadBytes(program.View(), bytes));
        const StringView list(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
        // file 값만 `Out/Game/`으로 시작한다(package·path에는 `Out/`이 없다).
        CHECK(list.Contains("\"Out/Game/", StringComparison::CaseSensitive));
    }
}

TEST(SparksTools_BuildWritesProgramList) {
    SystemAllocator allocator;
    {
        TempFolder temp(allocator);
        REQUIRE(ProgramWriteSources(temp));
        const String source = temp.PathOf("Src");
        const String out = temp.PathOf("Out");
        // 목록은 temp 뿌리, 모듈은 그 아래 `Out`이다: file은 `Out/<패키지>/…`다(7.5절 개정 24).
        const String program = temp.PathOf("Program.sparkprogram.json");
        const StringView arguments[] = {"build",     "--out",        out.View(),
                                        "--program", program.View(), source.View()};
        constexpr StringView ListFolder = "";
        constexpr StringView ModuleFolder = "Out/";

        // 놓을 수 있는 묶음 중 (패키지, 경로)가 앞선 것 먼저: {Ping, Pong}(순환 0) → Zed →
        // Lib.Util → Main(Lib.Util·Ping 뒤).
        const ProgramExpected all[] = {
            {"Game", "Ping", "Game/Ping", 0},
            {"Game", "Pong", "Game/Pong", 0},
            {"Game", "Zed", "Game/Zed", ProgramNoCycle},
            {"Lib", "Util", "Lib/Util", ProgramNoCycle},
            {"Game", "Main", "Game/Main", ProgramNoCycle},
        };
        constexpr usize ZedEntry = 2;
        // 목록 시각은 명령 시작 시각이다(개정 26): 실행 전 시각 이상, 잠금을 잡은 시각 이하(원천을
        // 읽기 전 — 끝 시각이 아니다).
        HookedFileSystem hooked;
        int64 lockedTicks = 0;
        hooked.hookContext = &lockedTicks;
        hooked.onLock = [](void* context) noexcept {
            *static_cast<int64*>(context) = DateTime::UtcNow().Ticks();
        };
        const auto checkListTime = [&](int64 before) noexcept {
            platform::FileInfo info;
            REQUIRE(platform::PhysicalFileSystem().Stat(program.Data(), program.ByteCount(), info));
            REQUIRE(lockedTicks != 0);
            CHECK(info.modifiedTicks >= before);
            CHECK(info.modifiedTicks <= lockedTicks);
            lockedTicks = 0;
        };
        {
            BufferOutput output(allocator);
            const int64 before = DateTime::UtcNow().Ticks();
            CHECK(RunCommand(allocator, hooked, arguments, output) == ExitSuccess);
            CHECK(output.output.View() ==
                  "0 errors in 5 modules\nwrote 5 of 5 modules\nprogram changed\n");
            CHECK(output.error.IsEmpty());
            CHECK(!ProgramExists(temp.PathOf("Out/.lock").View()));
            checkListTime(before);
        }

        Array<String> files(allocator);
        ProgramCheckList(allocator, temp, program.View(), all, files, ListFolder, ModuleFolder);
        const String zedFirst = ProgramOutPath(allocator, temp, ListFolder, files[ZedEntry].View());
        Array<uint8> first(allocator);
        REQUIRE(ProgramReadBytes(program.View(), first));

        // 같은 입력: 목록·모듈을 다시 쓰지 않는다. 목록 시각만 이번 시작 시각으로 바뀐다(개정 25·26
        // — 마지막 성공한 compile).
        REQUIRE(platform::PhysicalFileSystem().SetModifiedTime(program.Data(), program.ByteCount(),
                                                               ProgramOldTicks));
        {
            BufferOutput output(allocator);
            const int64 before = DateTime::UtcNow().Ticks();
            CHECK(RunCommand(allocator, hooked, arguments, output) == ExitSuccess);
            CHECK(output.output.View() ==
                  "0 errors in 5 modules\nwrote 0 of 5 modules\nprogram unchanged\n");
            checkListTime(before);
            Array<uint8> same(allocator);
            REQUIRE(ProgramReadBytes(program.View(), same));
            CHECK(ProgramSameBytes(same, first));
        }

        // 두 세대 목록 밖 `.sparkc`만 지운다(다른 파일은 둔다).
        REQUIRE(temp.Write("Out/Game/Old.sparkc", "stale"));
        REQUIRE(temp.Write("Out/Gone/Deep/Older.sparkc", "stale"));
        REQUIRE(temp.Write("Out/Game/Notes.txt", "keep"));
        {
            BufferOutput output(allocator);
            CHECK(ProgramRun(allocator, arguments, output) == ExitSuccess);
            CHECK(output.output.View() ==
                  "0 errors in 5 modules\nwrote 0 of 5 modules\nprogram unchanged\n"
                  "removed 2 files that are not in the program\n");
            CHECK(!ProgramExists(temp.PathOf("Out/Game/Old.sparkc").View()));
            CHECK(!ProgramExists(temp.PathOf("Out/Gone/Deep/Older.sparkc").View()));
            CHECK(ProgramExists(temp.PathOf("Out/Game/Notes.txt").View()));
            CHECK(!ProgramFolderExists(temp.PathOf("Out/Gone").View()));
            CHECK(ProgramFolderExists(temp.PathOf("Out/Game").View()));
        }

        // 바뀐 모듈은 새 이름으로 쓰고, 바로 앞 세대 파일은 남긴다(옛 목록을 막 읽은 쪽).
        REQUIRE(temp.Write("Src/Game/Zed.spark", ProgramZedSecond));
        {
            BufferOutput output(allocator);
            CHECK(ProgramRun(allocator, arguments, output) == ExitSuccess);
            CHECK(output.output.View() ==
                  "0 errors in 5 modules\nwrote 1 of 5 modules\nprogram changed\n");
            CHECK(ProgramExists(zedFirst.View()));
        }

        ProgramCheckList(allocator, temp, program.View(), all, files, ListFolder, ModuleFolder);
        const String zedSecond =
            ProgramOutPath(allocator, temp, ListFolder, files[ZedEntry].View());
        CHECK(zedSecond.View() != zedFirst.View());

        // 그다음 세대에서 첫 세대 파일이 지워진다.
        REQUIRE(temp.Write("Src/Game/Zed.spark", ProgramZedThird));
        {
            BufferOutput output(allocator);
            CHECK(ProgramRun(allocator, arguments, output) == ExitSuccess);
            CHECK(output.output.View() ==
                  "0 errors in 5 modules\nwrote 1 of 5 modules\nprogram changed\n"
                  "removed 1 files that are not in the program\n");
            CHECK(!ProgramExists(zedFirst.View()));
            CHECK(ProgramExists(zedSecond.View()));
        }

        Array<uint8> third(allocator);
        REQUIRE(ProgramReadBytes(program.View(), third));
        CHECK(!ProgramSameBytes(third, first));

        // 다른 compile이 출력을 쓰는 중(잠금): 1, 아무것도 쓰지 않는다.
        REQUIRE(temp.Write("Out/.lock", "held"));
        REQUIRE(temp.Write("Src/Game/Zed.spark", ProgramZedFirst));
        {
            BufferOutput output(allocator);
            CHECK(ProgramRun(allocator, arguments, output) == ExitFailure);
            CHECK(output.error.View().Contains(
                ".lock: another Sparks compile is using the folder (delete the lock file if no "
                "compile is running)",
                StringComparison::CaseSensitive));
            Array<uint8> after(allocator);
            REQUIRE(ProgramReadBytes(program.View(), after));
            CHECK(ProgramSameBytes(after, third));
            CHECK(ProgramExists(zedSecond.View()));
        }

        const String lock = temp.PathOf("Out/.lock");
        REQUIRE(platform::PhysicalFileSystem().Delete(lock.Data(), lock.ByteCount()));

        // 진단이 있으면 목록·모듈을 그대로 둔다.
        REQUIRE(temp.Write("Src/Game/Zed.spark", "fn Alone(): int {\n    return true;\n}\n"));
        {
            BufferOutput output(allocator);
            CHECK(ProgramRun(allocator, arguments, output) == ExitFailure);
            Array<uint8> after(allocator);
            REQUIRE(ProgramReadBytes(program.View(), after));
            CHECK(ProgramSameBytes(after, third));
        }

        // 모듈을 지우면 목록에서 빠진다. 그 파일은 바로 앞 세대라 남고, 그 앞 세대는 지워진다.
        ProgramCheckList(allocator, temp, program.View(), all, files, ListFolder, ModuleFolder);
        const String zedThird = ProgramOutPath(allocator, temp, ListFolder, files[ZedEntry].View());
        const String zed = temp.PathOf("Src/Game/Zed.spark");
        REQUIRE(platform::PhysicalFileSystem().Delete(zed.Data(), zed.ByteCount()));
        {
            BufferOutput output(allocator);
            CHECK(ProgramRun(allocator, arguments, output) == ExitSuccess);
            CHECK(output.output.View() ==
                  "0 errors in 4 modules\nwrote 0 of 4 modules\nprogram changed\n"
                  "removed 1 files that are not in the program\n");
            CHECK(!ProgramExists(zedSecond.View()));
            CHECK(ProgramExists(zedThird.View()));
        }

        const ProgramExpected kept[] = {
            {"Game", "Ping", "Game/Ping", 0},
            {"Game", "Pong", "Game/Pong", 0},
            {"Lib", "Util", "Lib/Util", ProgramNoCycle},
            {"Game", "Main", "Game/Main", ProgramNoCycle},
        };
        ProgramCheckList(allocator, temp, program.View(), kept, files, ListFolder, ModuleFolder);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// import한 모듈의 상수만 바뀌면 원문이 그대로인 모듈도 새 이름으로 쓰고(내용 주소 — 섞여 읽히지
// 않는다), 그 앞 세대 파일은 한 세대 남았다가 지워진다(32.83절 d-D3, 리뷰 M1).
TEST(SparksTools_BuildRenamesModuleOnImportedConst) {
    SystemAllocator allocator;
    {
        TempFolder temp(allocator);
        REQUIRE(ProgramWriteConstSources(temp));
        const String source = temp.PathOf("Src");
        const String out = temp.PathOf("Out");
        const String program = temp.PathOf("Out/Program.sparkprogram.json");
        const StringView arguments[] = {"build",     "--out",        out.View(),
                                        "--program", program.View(), source.View()};
        {
            BufferOutput output(allocator);
            CHECK(ProgramRun(allocator, arguments, output) == ExitSuccess);
            CHECK(output.output.View() ==
                  "0 errors in 2 modules\nwrote 2 of 2 modules\nprogram changed\n");
        }

        const String useFirst = ProgramUseFile(allocator, temp, program.View());
        REQUIRE(temp.Write("Src/Lib/Const.spark", ProgramConstSecond));
        {
            BufferOutput output(allocator);
            CHECK(ProgramRun(allocator, arguments, output) == ExitSuccess);
            CHECK(output.output.View() ==
                  "0 errors in 2 modules\nwrote 2 of 2 modules\nprogram changed\n");
            CHECK(ProgramExists(useFirst.View()));
        }

        const String useSecond = ProgramUseFile(allocator, temp, program.View());
        CHECK(useSecond.View() != useFirst.View());
        REQUIRE(temp.Write("Src/Lib/Const.spark", ProgramConstThird));
        {
            BufferOutput output(allocator);
            CHECK(ProgramRun(allocator, arguments, output) == ExitSuccess);
            CHECK(output.output.View() ==
                  "0 errors in 2 modules\nwrote 2 of 2 modules\nprogram changed\n"
                  "removed 2 files that are not in the program\n");
            CHECK(!ProgramExists(useFirst.View()));
            CHECK(ProgramExists(useSecond.View()));
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 바로 앞 목록을 읽지 못하면(깨진 JSON·다른 형식) 표준 오류에 한 줄을 쓰고 새 목록 밖 모듈을 모두
// 지운다. 성공이다(목록이 커밋 지점이다).
TEST(SparksTools_BuildPreviousProgramUnreadable) {
    SystemAllocator allocator;
    {
        TempFolder temp(allocator);
        REQUIRE(ProgramWriteConstSources(temp));
        const String source = temp.PathOf("Src");
        const String out = temp.PathOf("Out");
        const String program = temp.PathOf("Out/Program.sparkprogram.json");
        const StringView arguments[] = {"build",     "--out",        out.View(),
                                        "--program", program.View(), source.View()};
        const StringView previous[] = {
            "{ \"format\": 1, \"modules\": [",
            "{ \"format\": 2, \"modules\": [] }\n",
            "[]\n",
        };
        const StringView seeds[] = {ProgramConstSecond, ProgramConstThird, ProgramConstFirst};
        for (usize at = 0; at < 3; ++at) {
            {
                BufferOutput output(allocator);
                CHECK(ProgramRun(allocator, arguments, output) == ExitSuccess);
            }

            const String useBefore = ProgramUseFile(allocator, temp, program.View());
            REQUIRE(temp.Write("Out/Program.sparkprogram.json", previous[at]));
            REQUIRE(temp.Write("Src/Lib/Const.spark", seeds[at]));
            BufferOutput output(allocator);
            CHECK(ProgramRun(allocator, arguments, output) == ExitSuccess);
            CHECK(output.error.View().EndsWith(": cannot read the previous program\n"));
            CHECK(output.output.View().EndsWith(
                "program changed\nremoved 2 files that are not in the program\n"));
            CHECK(!ProgramExists(useBefore.View()));
            const String useAfter = ProgramUseFile(allocator, temp, program.View());
            CHECK(ProgramExists(useAfter.View()));
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 경로 없는 관리 출력 build는 빈 프로그램을 쓴다(패키지를 모두 지운 프로젝트 — SparksTools 7.5절
// 개정 23). 모듈은 두 세대 정리 규칙대로 한 세대 뒤에 지워지고, 빈 패키지 폴더도 지워진다.
TEST(SparksTools_BuildEmptyProgram) {
    SystemAllocator allocator;
    {
        TempFolder temp(allocator);
        REQUIRE(ProgramWriteConstSources(temp));
        const String source = temp.PathOf("Src");
        const String out = temp.PathOf("Out");
        const String program = temp.PathOf("Out/Program.sparkprogram.json");
        const StringView arguments[] = {"build",     "--out",        out.View(),
                                        "--program", program.View(), source.View()};
        const StringView empty[] = {"build", "--out", out.View(), "--program", program.View()};
        {
            BufferOutput output(allocator);
            CHECK(ProgramRun(allocator, arguments, output) == ExitSuccess);
        }

        const String use = ProgramUseFile(allocator, temp, program.View());
        {
            BufferOutput output(allocator);
            CHECK(ProgramRun(allocator, empty, output) == ExitSuccess);
            CHECK(output.output.View() ==
                  "0 errors in 0 modules\nwrote 0 of 0 modules\nprogram changed\n");
            CHECK(output.error.IsEmpty());
            CHECK(ProgramExists(use.View()));
        }

        Array<String> files(allocator);
        ProgramCheckList(allocator, temp, program.View(), Span<const ProgramExpected>(), files);
        {
            BufferOutput output(allocator);
            CHECK(ProgramRun(allocator, empty, output) == ExitSuccess);
            CHECK(output.output.View() ==
                  "0 errors in 0 modules\nwrote 0 of 0 modules\nprogram unchanged\n"
                  "removed 2 files that are not in the program\n");
            CHECK(!ProgramExists(use.View()));
            CHECK(!ProgramFolderExists(temp.PathOf("Out/Game").View()));
            CHECK(!ProgramFolderExists(temp.PathOf("Out/Lib").View()));
            CHECK(ProgramExists(program.View()));
        }

        // 관리 출력이 아닌 build와 다른 명령은 경로가 있어야 한다.
        const StringView plain[] = {"build", "--out", out.View()};
        const StringView check[] = {"check"};
        const Span<const StringView> usages[] = {Span<const StringView>(plain),
                                                 Span<const StringView>(check)};
        for (const Span<const StringView> usage : usages) {
            BufferOutput output(allocator);
            CHECK(ProgramRun(allocator, usage, output) == ExitUsage);
            CHECK(output.error.View().StartsWith("sparks: no path given\n"));
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 잠금 파일을 지우지 못하면 body의 성공·실패와 무관하게 한 줄을 쓴다(남은 잠금이 다음 실행을 막는
// 까닭). body가 성공이었으면 3이다.
TEST(SparksTools_BuildLockDeleteFailure) {
    SystemAllocator allocator;
    {
        TempFolder temp(allocator);
        REQUIRE(ProgramWriteConstSources(temp));
        const String source = temp.PathOf("Src");
        const String out = temp.PathOf("Out");
        const String program = temp.PathOf("Out/Program.sparkprogram.json");
        const String lock = temp.PathOf("Out/.lock");
        const StringView arguments[] = {"build",     "--out",        out.View(),
                                        "--program", program.View(), source.View()};
        {
            HookedFileSystem files;
            files.failLockDelete = true;
            BufferOutput output(allocator);
            CHECK(RunCommand(allocator, files, arguments, output) == ExitError);
            CHECK(output.output.View() ==
                  "0 errors in 2 modules\nwrote 2 of 2 modules\nprogram changed\n");
            CHECK(output.error.View().EndsWith(".lock: cannot delete the lock file\n"));
            CHECK(ProgramExists(lock.View()));
        }

        REQUIRE(platform::PhysicalFileSystem().Delete(lock.Data(), lock.ByteCount()));
        REQUIRE(temp.Write("Src/Lib/Const.spark", ProgramConstSecond));
        {
            HookedFileSystem files;
            files.failLockDelete = true;
            files.failReplace = true;
            BufferOutput output(allocator);
            CHECK(RunCommand(allocator, files, arguments, output) == ExitError);
            CHECK(output.error.View().Contains(": cannot write the file\n",
                                               StringComparison::CaseSensitive));
            CHECK(output.error.View().EndsWith(".lock: cannot delete the lock file\n"));
            CHECK(ProgramExists(lock.View()));
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// `--strip`은 목록의 `strip`에 적히고 뺀 본문이 모듈에 없다(SparksLanguage 14.7절). `--issue-ids`의
// 확인 컴파일도 같은 값을 쓴다. 빼지 않은 build의 목록에는 키가 없다. dump도 같은 옵션을 받는다.
TEST(SparksTools_BuildStrip) {
    SystemAllocator allocator;
    {
        TempFolder temp(allocator);
        REQUIRE(temp.Write("Schema/Engine.sparkbind.json",
                           R"({ "format": 1, "package": "Rocks", "module": "Engine", "types": [
{ "name": "Actor", "id": "5a7e0000000000000000000000000001", "kind": "object", "scriptExtensible": true },
{ "name": "Component", "id": "5a7e0000000000000000000000000002", "kind": "object", "fields": [ { "name": "Owner", "id": "5a7e0000000000000000000000000201", "type": "Actor" } ] },
{ "name": "ScriptableComponent", "id": "5a7e0000000000000000000000000003", "kind": "object", "base": "Component", "scriptExtensible": true }
] })"));
        REQUIRE(temp.Write("Pkg/SparksPackage.json5",
                           "{ name: \"Game\", sparks: 1, profile: \"full\" }\n"));
        REQUIRE(
            temp.Write("Pkg/Safe.spark",
                       "class Safe : ScriptableComponent {\n    @save var Label = \"\";\n\n"
                       "    @rpc(Server) fn Unlock() {\n        Label = \"secret\";\n    }\n}\n"));
        const String schema = temp.PathOf("Schema");
        const String folder = temp.PathOf("Pkg");
        const String out = temp.PathOf("Out/Modules");
        const String list = temp.PathOf("Out/Program.sparkprogram.json");
        const StringView stripped[] = {"build",    "--schema",    schema.View(), "--out",
                                       out.View(), "--program",   list.View(),   "--strip",
                                       "server",   "--issue-ids", folder.View()};
        const StringView whole[] = {"build",    "--schema",  schema.View(), "--out",
                                    out.View(), "--program", list.View(),   folder.View()};
        String strippedList(allocator);
        String text(allocator);
        // 발급이 있는 build(확인 컴파일의 결과를 쓴다)와 없는 build의 목록이 같다.
        {
            BufferOutput output(allocator);
            CHECK(ProgramRun(allocator, stripped, output) == ExitSuccess);
            CHECK(output.output.View().EndsWith("wrote 1 of 1 modules\nprogram changed\n"));
            REQUIRE(ProgramReadText(allocator, list.View(), strippedList));
            CHECK(strippedList.View().StartsWith(
                "{\n  \"format\": 1,\n  \"strip\": \"server\",\n  \"modules\": ["));
        }
        {
            BufferOutput output(allocator);
            CHECK(ProgramRun(allocator, stripped, output) == ExitSuccess);
            CHECK(output.output.View().StartsWith("0 errors in 1 modules\nwrote 0 of 1 modules\n"));
            REQUIRE(ProgramReadText(allocator, list.View(), text));
            CHECK(text.View() == strippedList.View());
        }
        {
            BufferOutput output(allocator);
            CHECK(ProgramRun(allocator, whole, output) == ExitSuccess);
            CHECK(output.output.View().EndsWith("wrote 1 of 1 modules\nprogram changed\n"));
            REQUIRE(ProgramReadText(allocator, list.View(), text));
            CHECK(text.View().StartsWith("{\n  \"format\": 1,\n  \"modules\": ["));
        }
        for (const StringView side : {StringView("server"), StringView("client")}) {
            BufferOutput output(allocator);
            const StringView dump[] = {"dump",     "--bytecode",  "--strip",    side,
                                       "--schema", schema.View(), folder.View()};
            CHECK(ProgramRun(allocator, dump, output) == ExitSuccess);
            CHECK(output.output.View().Contains("\"secret\"") == (side == "client"));
            CHECK(output.output.View().Contains("FAULT  5") == (side == "server"));
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// `--keep-locals`는 `--issue-ids`의 확인 컴파일에도 닿는다: 발급하며 쓴 모듈이 다음 build와 같은
// byte이고, 옵션을 빼면 다르다.
TEST(SparksTools_BuildKeepLocalsWhileIssuingIds) {
    SystemAllocator allocator;
    {
        TempFolder temp(allocator);
        REQUIRE(temp.Write("Schema/Engine.sparkbind.json",
                           R"({ "format": 1, "package": "Rocks", "module": "Engine", "types": [
{ "name": "Actor", "id": "5a7e0000000000000000000000000001", "kind": "object", "scriptExtensible": true },
{ "name": "Component", "id": "5a7e0000000000000000000000000002", "kind": "object", "fields": [ { "name": "Owner", "id": "5a7e0000000000000000000000000201", "type": "Actor" } ] },
{ "name": "ScriptableComponent", "id": "5a7e0000000000000000000000000003", "kind": "object", "base": "Component", "scriptExtensible": true }
] })"));
        REQUIRE(temp.Write("Pkg/SparksPackage.json5",
                           "{ name: \"Game\", sparks: 1, profile: \"full\" }\n"));
        REQUIRE(temp.Write("Pkg/Door.spark",
                           "class Door : ScriptableComponent {\n    @save var Open = false;\n\n"
                           "    fn Sum(count: int): int {\n        let early = count * 3;\n"
                           "        let late = early + 1;\n        let last = late * late;\n"
                           "        return last;\n    }\n}\n"));
        const String schema = temp.PathOf("Schema");
        const String folder = temp.PathOf("Pkg");
        const String out = temp.PathOf("Out");
        const StringView issuing[] = {"build",    "--schema",      schema.View(), "--out",
                                      out.View(), "--keep-locals", "--issue-ids", folder.View()};
        const StringView keeping[] = {"build",    "--schema",      schema.View(), "--out",
                                      out.View(), "--keep-locals", folder.View()};
        const StringView plain[] = {"build", "--schema", schema.View(),
                                    "--out", out.View(), folder.View()};
        {
            BufferOutput output(allocator);
            CHECK(ProgramRun(allocator, issuing, output) == ExitSuccess);
            CHECK(output.output.View().EndsWith("wrote 1 of 1 modules\n"));
        }

        {
            BufferOutput output(allocator);
            CHECK(ProgramRun(allocator, keeping, output) == ExitSuccess);
            CHECK(output.output.View() == "0 errors in 1 modules\nwrote 0 of 1 modules\n");
        }

        {
            BufferOutput output(allocator);
            CHECK(ProgramRun(allocator, plain, output) == ExitSuccess);
            CHECK(output.output.View() == "0 errors in 1 modules\nwrote 1 of 1 modules\n");
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// `--declarations`는 컴파일의 입력을 본문 없이 담은 묶음을 쓰고 목록에 적는다. 빌드한 기계의 폴더는
// 싣지 않는다. 본문만 고치면 묶음은 그대로다. 앞 세대 묶음은 한 세대 더 남는다.
TEST(SparksTools_BuildDeclarations) {
    SystemAllocator allocator;
    {
        TempFolder temp(allocator);
        REQUIRE(ProgramWriteSources(temp));
        const String source = temp.PathOf("Src");
        const String out = temp.PathOf("Out");
        const String program = temp.PathOf("Out/Program.sparkprogram.json");
        const StringView with[] = {"build",        "--out",          out.View(),   "--program",
                                   program.View(), "--declarations", source.View()};
        const StringView without[] = {"build",     "--out",        out.View(),
                                      "--program", program.View(), source.View()};
        String first(allocator);
        String second(allocator);
        String third(allocator);
        String unused(allocator);
        {
            BufferOutput output(allocator);
            REQUIRE(ProgramRun(allocator, with, output) == ExitSuccess);
            CHECK(output.output.View() ==
                  "0 errors in 5 modules\nwrote 5 of 5 modules\nprogram changed\n");
            ScriptDeclarations read(allocator);
            REQUIRE(ProgramReadDeclarations(allocator, temp, program.View(), first, read));
            CHECK(read.PackageCount() == 2);
            REQUIRE(read.Files().Size() == 7);
            uint32 manifests = 0;
            uint32 alone = 0;
            for (const DeclarationFile& file : read.Files()) {
                manifests += file.path.View() == "Game/SparksPackage.json5" ||
                                     file.path.View() == "Lib/SparksPackage.json5"
                                 ? 1
                                 : 0;
                alone +=
                    file.path.View() == "Zed.spark" && file.text.View() == "fn Alone(): int { }"
                        ? 1
                        : 0;
                CHECK(!file.path.View().Contains(source.View()));
            }

            CHECK(manifests == 2 && alone == 1);
        }

        // 같은 입력이면 아무것도 쓰지 않는다.
        {
            BufferOutput output(allocator);
            CHECK(ProgramRun(allocator, with, output) == ExitSuccess);
            CHECK(output.output.View() ==
                  "0 errors in 5 modules\nwrote 0 of 5 modules\nprogram unchanged\n");
        }

        // 본문만 고치면 선언도, 묶음 파일도 그대로다.
        REQUIRE(temp.Write("Src/Game/Zed.spark", ProgramZedSecond));
        {
            BufferOutput output(allocator);
            CHECK(ProgramRun(allocator, with, output) == ExitSuccess);
            ScriptDeclarations read(allocator);
            REQUIRE(ProgramReadDeclarations(allocator, temp, program.View(), second, read));
            CHECK(second.View() == first.View());
        }

        // 선언을 고치면 새 묶음이고, 앞 묶음은 이번까지 남는다.
        REQUIRE(temp.Write("Src/Game/Zed.spark", "fn Alone(): string {\n    return \"\";\n}\n"));
        {
            BufferOutput output(allocator);
            CHECK(ProgramRun(allocator, with, output) == ExitSuccess);
            ScriptDeclarations read(allocator);
            REQUIRE(ProgramReadDeclarations(allocator, temp, program.View(), third, read));
            CHECK(third.View() != first.View());
            CHECK(ProgramExists(
                ProgramOutPath(allocator, temp, ProgramListInOut, first.View()).View()));
        }

        // 옵션이 없으면 목록에 칸이 없다. 첫 묶음은 지워지고 바로 앞 묶음은 남았다가, 다음에
        // 지워진다.
        {
            BufferOutput output(allocator);
            CHECK(ProgramRun(allocator, without, output) == ExitSuccess);
            ScriptDeclarations read(allocator);
            CHECK(!ProgramReadDeclarations(allocator, temp, program.View(), unused, read));
            CHECK(!ProgramExists(
                ProgramOutPath(allocator, temp, ProgramListInOut, first.View()).View()));
            CHECK(ProgramExists(
                ProgramOutPath(allocator, temp, ProgramListInOut, third.View()).View()));
        }

        {
            BufferOutput output(allocator);
            CHECK(ProgramRun(allocator, without, output) == ExitSuccess);
            CHECK(!ProgramExists(
                ProgramOutPath(allocator, temp, ProgramListInOut, third.View()).View()));
        }

        // `--program` 없이, 다른 명령에, 두 번은 쓸 수 없다.
        const StringView alone[] = {"build", "--out", out.View(), "--declarations", source.View()};
        const StringView checking[] = {"check", "--declarations", source.View()};
        const StringView twice[] = {"build",          "--out",        out.View(),
                                    "--program",      program.View(), "--declarations",
                                    "--declarations", source.View()};
        BufferOutput refusal(allocator);
        CHECK(ProgramRun(allocator, alone, refusal) == ExitUsage);
        CHECK(refusal.error.View().Contains("'--declarations' needs --program <file>"));
        CHECK(ProgramRun(allocator, checking, refusal) == ExitUsage);
        CHECK(ProgramRun(allocator, twice, refusal) == ExitUsage);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 발급하며 쓴 묶음에는 발급한 뒤의 ID manifest가 든다: 다음 build의 묶음과 같다.
TEST(SparksTools_BuildDeclarationsWhileIssuingIds) {
    SystemAllocator allocator;
    {
        TempFolder temp(allocator);
        REQUIRE(temp.Write("Schema/Engine.sparkbind.json",
                           R"({ "format": 1, "package": "Rocks", "module": "Engine", "types": [
{ "name": "Actor", "id": "5a7e0000000000000000000000000001", "kind": "object", "scriptExtensible": true },
{ "name": "Component", "id": "5a7e0000000000000000000000000002", "kind": "object", "fields": [ { "name": "Owner", "id": "5a7e0000000000000000000000000201", "type": "Actor" } ] },
{ "name": "ScriptableComponent", "id": "5a7e0000000000000000000000000003", "kind": "object", "base": "Component", "scriptExtensible": true }
] })"));
        REQUIRE(temp.Write("Pkg/SparksPackage.json5",
                           "{ name: \"Game\", sparks: 1, profile: \"full\" }\n"));
        REQUIRE(temp.Write("Pkg/Door.spark",
                           "class Door : ScriptableComponent {\n    @save var Open = false;\n}\n"));
        const String schema = temp.PathOf("Schema");
        const String folder = temp.PathOf("Pkg");
        const String out = temp.PathOf("Out");
        const String program = temp.PathOf("Out/Program.sparkprogram.json");
        const StringView issuing[] = {"build",       "--schema",   schema.View(),  "--out",
                                      out.View(),    "--program",  program.View(), "--declarations",
                                      "--issue-ids", folder.View()};
        const StringView plain[] = {"build",        "--schema",       schema.View(),
                                    "--out",        out.View(),       "--program",
                                    program.View(), "--declarations", folder.View()};
        BufferOutput output(allocator);
        REQUIRE(ProgramRun(allocator, issuing, output) == ExitSuccess);
        String file(allocator);
        String manifest(allocator);
        ScriptDeclarations read(allocator);
        REQUIRE(ProgramReadDeclarations(allocator, temp, program.View(), file, read));
        REQUIRE(ProgramReadText(allocator, temp.PathOf("Pkg/Game.rocksids.json").View(), manifest));
        REQUIRE(read.Files().Size() == 4);
        CHECK(read.Files()[0].kind == DeclarationKind::Schema);
        CHECK(read.Files()[0].path.View() == "Engine.sparkbind.json");
        CHECK(read.Files()[2].kind == DeclarationKind::Ids);
        CHECK(read.Files()[2].path.View() == "Game/Game.rocksids.json");
        CHECK(read.Files()[2].text.View() == manifest.View());
        BufferOutput again(allocator);
        CHECK(ProgramRun(allocator, plain, again) == ExitSuccess);
        CHECK(again.output.View() ==
              "0 errors in 1 modules\nwrote 0 of 1 modules\nprogram unchanged\n");
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksTools_BuildPendingIds) {
    SystemAllocator allocator;
    {
        TempFolder temp(allocator);
        REQUIRE(temp.Write("Schema/Engine.sparkbind.json",
                           R"({ "format": 1, "package": "Rocks", "module": "Engine", "types": [
{ "name": "Actor", "id": "5a7e0000000000000000000000000001", "kind": "object", "scriptExtensible": true },
{ "name": "Component", "id": "5a7e0000000000000000000000000002", "kind": "object", "fields": [ { "name": "Owner", "id": "5a7e0000000000000000000000000201", "type": "Actor" } ] },
{ "name": "ScriptableComponent", "id": "5a7e0000000000000000000000000003", "kind": "object", "base": "Component", "scriptExtensible": true }
] })"));
        REQUIRE(temp.Write("Pkg/SparksPackage.json5",
                           "{ name: \"Game\", sparks: 1, profile: \"full\" }\n"));
        REQUIRE(temp.Write("Pkg/Door.spark",
                           "class Door : ScriptableComponent {\n    @save var Open = false;\n}\n"));
        const String schema = temp.PathOf("Schema");
        const String folder = temp.PathOf("Pkg");
        const String out = temp.PathOf("Out");
        const StringView plain[] = {"build", "--schema", schema.View(),
                                    "--out", out.View(), folder.View()};
        const StringView issuing[] = {"build",    "--schema",    schema.View(), "--out",
                                      out.View(), "--issue-ids", folder.View()};

        // 대기가 있으면 거부하고 아무것도 쓰지 않는다(ID 0 선언을 쓰지 않는다).
        {
            BufferOutput output(allocator);
            CHECK(ProgramRun(allocator, plain, output) == ExitFailure);
            CHECK(output.error.View() ==
                  "sparks: 2 stable IDs are pending; run 'sparks build --issue-ids' or 'sparks "
                  "ids' to issue them\n");
            CHECK(!ProgramFolderExists(out.View()));
            CHECK(!ProgramExists(temp.PathOf("Pkg/Game.rocksids.json").View()));
        }

        // `--issue-ids`: 발급해 manifest를 쓰고, 확인 컴파일의 결과로 모듈을 쓴다.
        {
            BufferOutput output(allocator);
            CHECK(ProgramRun(allocator, issuing, output) == ExitSuccess);
            CHECK(output.output.View().StartsWith("0 errors in 1 modules\n"));
            CHECK(output.output.View().Contains("Game.rocksids.json: 2 new, 0 renamed\n",
                                                StringComparison::CaseSensitive));
            CHECK(output.output.View().EndsWith("wrote 1 of 1 modules\n"));
            CHECK(ProgramExists(temp.PathOf("Out/Game/Door.sparkc").View()));
        }

        // 쓴 모듈은 대기 없는 컴파일과 같은 byte다(대기 없이 build — 다시 쓰지 않는다).
        {
            BufferOutput output(allocator);
            CHECK(ProgramRun(allocator, plain, output) == ExitSuccess);
            CHECK(output.output.View() == "0 errors in 1 modules\nwrote 0 of 1 modules\n");
        }

        // 대기가 없으면 `--issue-ids`는 발급하지 않는다.
        {
            BufferOutput output(allocator);
            CHECK(ProgramRun(allocator, issuing, output) == ExitSuccess);
            CHECK(output.output.View() == "0 errors in 1 modules\nwrote 0 of 1 modules\n");
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace sparks_tools_program_tests_file
