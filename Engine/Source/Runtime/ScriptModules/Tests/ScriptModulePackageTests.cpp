#include <Base/Endian.h>
#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Hash/Crc32.h>
#include <Platform/Memory.h>
#include <ScriptModules/ScriptModulePackage.h>
#include <ScriptModules/Tests/ScriptModuleTestScene.h>
#include <SparksVm/Bytecode.h>
#include <TestSupport/Test.h>

// 외부 모듈 꾸러미(`.sparkmod`)의 시험이다(Docs/Design/SparksRelease.ko.md 7.1절·EI9c1): 패키지
// 하나와 게임 모듈 표로 나누기, 배치, 목록 순서와 무관한 byte, 이름 규칙, 모든 byte의 1 bit 변조와
// 자르기, 칸마다의 거부(crc를 다시 맞춘 파일).
using namespace rocks;
using rocks::test::script_game::TestListModule;
using rocks::test::script_modules::ModuleScene;

namespace script_module_package_tests_file {

namespace {

// 이름이 "Mod"인 꾸러미의 고정된 자리다(7.1절 배치): magic 4 + 형식 4 + 이름 길이 4 + 이름 3 +
// 게임 모듈 수 4.
constexpr usize FormatAt = 4;
constexpr usize NameBytesAt = 8;
constexpr usize NameAt = 12;
constexpr usize CountAt = 15;
constexpr usize FirstRowAt = 19;

void Seal(Array<uint8>& bytes) noexcept {
    const usize body = bytes.Size() - 4;
    StoreLittleEndian<uint32>(bytes.Data() + body, Crc32(bytes.View().Slice(0, body)));
}

bool Refuses(ModuleScene& scene, ErrorCode error, StringView fragment) noexcept {
    scene.reason.Clear();
    auto read = ScriptModulePackage::Read(scene.bytes.View(), scene.reason);
    if (!read && read.Error() == error && scene.reason.View().Contains(fragment)) {
        return true;
    }

    ::rocks::test::RecordFailure(scene.reason.CString(), read ? "read" : "refused", 0);
    return false;
}

bool RefusesU32(ModuleScene& scene, usize at, uint32 value, ErrorCode error,
                StringView fragment) noexcept {
    const uint32 before = LoadLittleEndian<uint32>(scene.bytes.Data() + at);
    StoreLittleEndian<uint32>(scene.bytes.Data() + at, value);
    Seal(scene.bytes);
    const bool refused = Refuses(scene, error, fragment);
    StoreLittleEndian<uint32>(scene.bytes.Data() + at, before);
    Seal(scene.bytes);
    return refused;
}

bool HasPath(const ScriptProgram& program, usize index, StringView path) noexcept {
    const sparks::BytecodeModule& module = program.Module(index);
    return module.String(module.path) == path;
}

TestListModule Entry(StringView path, StringView package, uint8 interfaceByte = 0,
                     int64 cycle = -1) noexcept {
    TestListModule entry{path};
    entry.package = package;
    entry.imports = interfaceByte;
    entry.cycle = cycle;
    return entry;
}

} // namespace

// 고른 패키지의 모듈은 적재 순과 묶음 그대로 담기고, 나머지는 경로 순의 표가 된다. 뺀 코드 종류도
// 남는다.
TEST(ScriptModulePackage_SplitsModuleAndGame) {
    ModuleScene scene;
    const TestListModule modules[] = {Entry("Track", "Game", 5),  Entry("Car", "Game", 9),
                                      Entry("Ping", "Mod", 1, 0), Entry("Pong", "Mod", 2, 0),
                                      Entry("Ground", "Lib", 7),  Entry("Entry", "Mod", 3)};
    REQUIRE(scene.Load(modules, "server"));
    REQUIRE(scene.Write("Mod"));
    auto read = ScriptModulePackage::Read(scene.bytes.View(), scene.reason);
    REQUIRE(read);
    const ScriptModulePackage& package = *read.Value();
    CHECK(package.Name() == "Mod");
    CHECK(package.Program().Strip() == sparks::CodeStrip::Server);
    REQUIRE(package.Program().ModuleCount() == 3);
    CHECK(HasPath(package.Program(), 0, "Ping"));
    CHECK(HasPath(package.Program(), 1, "Pong"));
    CHECK(HasPath(package.Program(), 2, "Entry"));
    CHECK(package.Program().ModuleFile(2) == "Mod:Entry");
    REQUIRE(package.Program().GroupCount() == 2);
    CHECK(package.Program().Group(0).Size() == 2);
    REQUIRE(package.Dependencies().Size() == 3);
    CHECK(package.Dependencies()[0].path.View() == "Car");
    CHECK(package.Dependencies()[0].interfaceHash.bytes[0] == 9);
    CHECK(package.Dependencies()[1].path.View() == "Ground");
    CHECK(package.Dependencies()[2].path.View() == "Track");
    REQUIRE(package.FindDependency("Track") != nullptr);
    CHECK(package.FindDependency("Track")->interfaceHash.bytes[0] == 5);
    CHECK(package.FindDependency("Ping") == nullptr);
    CHECK(package.FindDependency("") == nullptr);
    CHECK(package.FindDependency("Zebra") == nullptr);
}

// 게임 모듈 표에 없는 모듈을 쓰는 bytecode는 받지 않는다. 받으면 옛 interface를 견주지 않고 묶는다.
TEST(ScriptModulePackage_RefusesUnlistedReference) {
    ModuleScene scene;
    TestListModule modules[] = {Entry("Track", "Game", 5), Entry("Race/Entry", "Mod"),
                                Entry("Race/Help", "Mod")};
    for (const StringView known : {"Track:Car", "Race/Help:Tool", "Array<Track:Car>", "Actor.Do"}) {
        modules[1].reference = known;
        REQUIRE(scene.Load(modules));
        REQUIRE(scene.Write("Mod"));
        CHECK(ScriptModulePackage::Read(scene.bytes.View(), scene.reason));
    }

    for (const StringView unknown : {"Ground:Hill", "Map<Track:Car,Ground:Hill>"}) {
        modules[1].reference = unknown;
        REQUIRE(scene.Load(modules));
        REQUIRE(scene.Write("Mod"));
        CHECK(Refuses(scene, ErrorCode::CorruptData, "it uses the module 'Ground'"));
    }
}

// 게임 모듈의 적재 순서가 바뀌어도 꾸러미 byte는 같다. interface hash가 바뀌면 다르다.
TEST(ScriptModulePackage_BytesDoNotDependOnGameOrder) {
    ModuleScene first;
    ModuleScene second;
    ModuleScene changed;
    const TestListModule order[] = {Entry("A", "Game", 1), Entry("B", "Game", 2),
                                    Entry("M", "Mod")};
    const TestListModule other[] = {Entry("B", "Game", 2), Entry("A", "Game", 1),
                                    Entry("M", "Mod")};
    const TestListModule edited[] = {Entry("A", "Game", 1), Entry("B", "Game", 3),
                                     Entry("M", "Mod")};
    REQUIRE(first.Load(order) && first.Write("Mod"));
    REQUIRE(second.Load(other) && second.Write("Mod"));
    REQUIRE(changed.Load(edited) && changed.Write("Mod"));
    REQUIRE(first.bytes.Size() == second.bytes.Size());
    CHECK(platform::MemoryCompare(first.bytes.Data(), second.bytes.Data(), first.bytes.Size()) ==
          0);
    REQUIRE(first.bytes.Size() == changed.bytes.Size());
    CHECK(platform::MemoryCompare(first.bytes.Data(), changed.bytes.Data(), first.bytes.Size()) !=
          0);
}

// 게임 모듈을 쓰지 않는 모듈도 꾸러미다. 배치는 이름 뒤에 0개 표, 묶음 길이, 묶음, crc다.
TEST(ScriptModulePackage_Layout) {
    ModuleScene scene;
    const TestListModule modules[] = {Entry("M", "Mod")};
    REQUIRE(scene.Load(modules) && scene.Write("Mod"));
    const uint8* data = scene.bytes.Data();
    CHECK(platform::MemoryCompare(data, "SPMD", 4) == 0);
    CHECK(LoadLittleEndian<uint32>(data + FormatAt) == 1);
    CHECK(LoadLittleEndian<uint32>(data + NameBytesAt) == 3);
    CHECK(platform::MemoryCompare(data + NameAt, "Mod", 3) == 0);
    CHECK(LoadLittleEndian<uint32>(data + CountAt) == 0);
    Array<uint8> pack(scene.allocator);
    REQUIRE(scene.program->WritePack(pack));
    CHECK(LoadLittleEndian<uint64>(data + FirstRowAt) == pack.Size());
    REQUIRE(scene.bytes.Size() == FirstRowAt + 8 + pack.Size() + 4);
    CHECK(platform::MemoryCompare(data + FirstRowAt + 8, pack.Data(), pack.Size()) == 0);
}

// 쓰기의 거부: 이름 규칙, 목록에 없는 패키지, 다른 패키지와 섞인 순환 묶음.
TEST(ScriptModulePackage_WriteRefusals) {
    ModuleScene scene;
    const TestListModule modules[] = {Entry("A", "Game", 0, 0), Entry("B", "Mod", 0, 0)};
    REQUIRE(scene.Load(modules));
    for (StringView name : {StringView(), StringView("mod"), StringView("1Mod"),
                            StringView("Mod.A"), StringView("Mod A"), StringView("M\xC3\xA9")}) {
        scene.reason.Clear();
        auto written = ScriptModulePackage::Write(*scene.program, name, scene.bytes, scene.reason);
        CHECK(!written && written.Error() == ErrorCode::InvalidArgument);
        CHECK(scene.reason.View().Contains("not a Sparks package name"));
    }

    scene.reason.Clear();
    auto absent = ScriptModulePackage::Write(*scene.program, "Other", scene.bytes, scene.reason);
    CHECK(!absent && absent.Error() == ErrorCode::InvalidArgument);
    CHECK(scene.reason.View().Contains("no module of package 'Other'"));
    scene.reason.Clear();
    auto mixed = ScriptModulePackage::Write(*scene.program, "Mod", scene.bytes, scene.reason);
    CHECK(!mixed && mixed.Error() == ErrorCode::InvalidArgument);

    char longest[ScriptModuleNameMaxBytes + 1];
    for (char& letter : longest) {
        letter = 'M';
    }

    CHECK(IsScriptModuleName(StringView(longest, ScriptModuleNameMaxBytes)));
    CHECK(!IsScriptModuleName(StringView(longest, ScriptModuleNameMaxBytes + 1)));
    CHECK(IsScriptModuleName("Racing_2"));
}

// 어느 byte의 bit 하나만 바뀌어도, 어디서 잘려도, 뒤에 byte가 붙어도 읽지 않는다.
TEST(ScriptModulePackage_RefusesDamage) {
    ModuleScene scene;
    const TestListModule modules[] = {Entry("A", "Game", 1), Entry("M", "Mod")};
    REQUIRE(scene.Load(modules) && scene.Write("Mod"));
    uint32 accepted = 0;
    for (usize at = 0; at < scene.bytes.Size(); ++at) {
        for (uint32 bit = 0; bit < 8; ++bit) {
            scene.bytes[at] ^= static_cast<uint8>(1u << bit);
            scene.reason.Clear();
            accepted += ScriptModulePackage::Read(scene.bytes.View(), scene.reason) ? 1 : 0;
            scene.bytes[at] ^= static_cast<uint8>(1u << bit);
        }
    }

    for (usize size = 0; size < scene.bytes.Size(); ++size) {
        scene.reason.Clear();
        accepted +=
            ScriptModulePackage::Read(scene.bytes.View().Slice(0, size), scene.reason) ? 1 : 0;
    }

    CHECK(accepted == 0);
    REQUIRE(scene.bytes.TryPushBack(uint8(0)));
    CHECK(Refuses(scene, ErrorCode::CorruptData, "checksum"));
}

// crc가 맞는 파일의 칸 위반이다.
TEST(ScriptModulePackage_RefusesFields) {
    ModuleScene scene;
    const TestListModule modules[] = {Entry("A", "Game", 1), Entry("B", "Game", 2),
                                      Entry("M", "Mod")};
    REQUIRE(scene.Load(modules) && scene.Write("Mod"));
    const ErrorCode corrupt = ErrorCode::CorruptData;
    // 한 글자 경로의 행은 길이 4 + 경로 1 + hash 32다.
    const usize secondRow = FirstRowAt + 37;
    const usize packLength = secondRow + 37;
    CHECK(RefusesU32(scene, 0, 0, corrupt, "SPMD"));
    CHECK(RefusesU32(scene, FormatAt, 2, ErrorCode::Unsupported, "build the module again"));
    CHECK(RefusesU32(scene, NameBytesAt, 129, corrupt, "name length"));
    CHECK(RefusesU32(scene, NameBytesAt, 0, corrupt, "not a Sparks package name"));
    CHECK(RefusesU32(scene, CountAt, 0xFFFFFFFFu, corrupt, "game module count"));
    CHECK(RefusesU32(scene, FirstRowAt, 0, corrupt, "path length"));
    CHECK(RefusesU32(scene, FirstRowAt, 4097, corrupt, "path length"));
    CHECK(RefusesU32(scene, packLength, 0, corrupt, "program length"));
    const uint32 inner = packLength + 8;
    CHECK(RefusesU32(scene, inner + 8, sparks::BytecodeFormatVersion + 1, ErrorCode::Unsupported,
                     "engine version"));

    // 경로 순이 아닌 표, 같은 경로 둘, UTF-8이 아닌 경로, 묶음에도 있는 경로.
    scene.bytes[FirstRowAt + 4] = 'C';
    Seal(scene.bytes);
    CHECK(Refuses(scene, corrupt, "path order"));
    scene.bytes[FirstRowAt + 4] = 'B';
    Seal(scene.bytes);
    CHECK(Refuses(scene, corrupt, "path order"));
    scene.bytes[FirstRowAt + 4] = 'A';
    scene.bytes[secondRow + 4] = 0xFF;
    Seal(scene.bytes);
    CHECK(Refuses(scene, corrupt, "UTF-8"));
    scene.bytes[secondRow + 4] = 'M';
    Seal(scene.bytes);
    CHECK(Refuses(scene, corrupt, "also listed as a game module"));
    scene.bytes[secondRow + 4] = 'B';
    scene.bytes[NameAt] = 'm';
    Seal(scene.bytes);
    CHECK(Refuses(scene, corrupt, "not a Sparks package name"));
    scene.bytes[NameAt] = 'M';
    Seal(scene.bytes);
    scene.reason.Clear();
    CHECK(ScriptModulePackage::Read(scene.bytes.View(), scene.reason));
}

// 모듈이 없는 묶음은 외부 모듈이 아니다(손으로 만든 파일).
TEST(ScriptModulePackage_RefusesEmptyProgram) {
    ModuleScene empty;
    REQUIRE(empty.Load(Span<const TestListModule>()));
    Array<uint8> pack(empty.allocator);
    REQUIRE(empty.program->WritePack(pack));
    ModuleScene scene;
    const TestListModule modules[] = {Entry("M", "Mod")};
    REQUIRE(scene.Load(modules) && scene.Write("Mod"));
    REQUIRE(scene.bytes.TryResize(FirstRowAt + 8));
    StoreLittleEndian<uint64>(scene.bytes.Data() + FirstRowAt, pack.Size());
    REQUIRE(scene.bytes.TryAppend(pack.View()));
    REQUIRE(scene.bytes.TryResize(scene.bytes.Size() + 4));
    Seal(scene.bytes);
    CHECK(Refuses(scene, ErrorCode::CorruptData, "holds no module"));
}

} // namespace script_module_package_tests_file
