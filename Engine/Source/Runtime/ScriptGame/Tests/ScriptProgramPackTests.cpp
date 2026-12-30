#include <Base/Endian.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Error.h>
#include <Core/Hash/Crc32.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <ScriptGame/ScriptProgram.h>
#include <ScriptGame/Tests/ScriptProgramTestFiles.h>
#include <ScriptGame/Tests/ScriptProgramTestList.h>
#include <SparksVm/BytecodeFile.h>
#include <SparksVm/Opcode.h>
#include <TestSupport/Test.h>

// 쿠킹한 프로그램 묶음(`.sparkpack`)의 시험이다(Docs/Design/SparksRelease.ko.md 3절·EI9a1): 낱개
// 읽기와 같은 모듈·묶음·뺀 코드, 같은 프로그램이면 같은 byte, 배치, 버전, 모든 byte의 1 bit 변조와
// 자르기, 칸마다의 거부(crc를 다시 맞춘 파일).
using namespace rocks;
using namespace rocks::test::script_game;
namespace script_program_pack_tests_file {

namespace {

constexpr StringView ListPath = "Game/Sparks/Program.sparkprogram.json";

// 배치에서 고정된 자리다(SparksRelease 3절).
constexpr usize FormatAt = 4;
constexpr usize BytecodeAt = 8;
constexpr usize StripAt = 12;
constexpr usize CountAt = 16;
constexpr usize FirstRowAt = 20;

struct PackScene {
    PackScene() noexcept : files(allocator), reason(allocator), pack(allocator) {
    }

    // specs의 프로그램을 낱개 파일로 두고 읽어 program에 둔다.
    bool Load(Span<const TestListModule> specs, StringView strip = {},
              StringView declarations = {}) noexcept {
        if (!PutTestProgram(files, allocator, "Game/Sparks", specs, strip, declarations)) {
            return false;
        }

        auto loaded = ScriptProgram::Load(files, ListPath, reason);
        if (!loaded) {
            return false;
        }

        program = rocks::Move(loaded.Value());
        return program->WritePack(pack).IsOk();
    }

    // pack의 꼬리 crc를 지금 내용에 맞춘다(칸 판정까지 가게).
    void Seal() noexcept {
        const usize body = pack.Size() - 4;
        StoreLittleEndian<uint32>(pack.Data() + body, Crc32(pack.View().Slice(0, body)));
    }

    // 지금 pack이 error와 reason 조각으로 거부되는지다.
    bool Refuses(ErrorCode error, StringView fragment) noexcept {
        reason.Clear();
        auto loaded = ScriptProgram::LoadPack(pack.View(), "Test", reason);
        if (!loaded && loaded.Error() == error && reason.View().Contains(fragment)) {
            return true;
        }

        ::rocks::test::RecordFailure(reason.CString(), loaded ? "loaded" : "refused", 0);
        return false;
    }

    // 자리 at의 u32를 value로 바꾼 파일(crc는 맞다)이 거부되는지 보고 되돌린다.
    bool RefusesU32(usize at, uint32 value, ErrorCode error, StringView fragment) noexcept {
        const uint32 before = LoadLittleEndian<uint32>(pack.Data() + at);
        StoreLittleEndian<uint32>(pack.Data() + at, value);
        Seal();
        const bool refused = Refuses(error, fragment);
        StoreLittleEndian<uint32>(pack.Data() + at, before);
        Seal();
        return refused;
    }

    SystemAllocator allocator;
    ProgramTestFiles files;
    StringBuilder<512> reason;
    Array<uint8> pack;
    UniquePtr<ScriptProgram> program;
};

bool PackPathIs(const ScriptProgram& program, usize index, StringView path) noexcept {
    const sparks::BytecodeModule& module = program.Module(index);
    return module.path != sparks::NoBytecodeIndex && module.String(module.path) == path;
}

// 경로가 한 글자인 모듈 둘("A"·"B")의 둘째 행 자리다: 행 하나는 경로 길이 4 + 경로 1 + 묶음 4 +
// offset 8 + 크기 8 + hash 32다.
constexpr usize ShortRowBytes = 57;
constexpr usize SecondRowAt = FirstRowAt + ShortRowBytes;
constexpr usize RowPathAt = 4;
constexpr usize RowJoinsAt = 5;
constexpr usize RowOffsetAt = 9;
constexpr usize RowSizeAt = 17;
constexpr usize RowHashAt = 25;

} // namespace

// 낱개 읽기와 같은 모듈·묶음·뺀 코드이고, 다시 쓰면 같은 byte다.
TEST(ScriptProgramPack_RoundTrip) {
    PackScene scene;
    const TestListModule specs[] = {{"Ping", 0}, {"Pong", 0},  {"Zed"},
                                    {"Left", 1}, {"Right", 1}, {"Main"}};
    REQUIRE(scene.Load(specs, "server"));
    auto loaded = ScriptProgram::LoadPack(scene.pack.View(), "Project-NO_SERVER", scene.reason);
    REQUIRE(loaded);
    const ScriptProgram& program = *loaded.Value();
    CHECK(program.Strip() == sparks::CodeStrip::Server);
    REQUIRE(program.ModuleCount() == 6);
    for (usize at = 0; at < 6; ++at) {
        CHECK(PackPathIs(program, at, specs[at].path));
    }

    CHECK(program.ModuleFile(2) == "Project-NO_SERVER:Zed");
    REQUIRE(program.GroupCount() == scene.program->GroupCount());
    for (usize group = 0; group < program.GroupCount(); ++group) {
        CHECK(program.Group(group).Size() == scene.program->Group(group).Size());
    }

    Array<uint8> again(scene.allocator);
    REQUIRE(program.WritePack(again));
    REQUIRE(again.Size() == scene.pack.Size());
    CHECK(platform::MemoryCompare(again.Data(), scene.pack.Data(), again.Size()) == 0);
}

// 선언 묶음은 받은 byte 그대로 data 뒤에 놓인다. 하나만 합친 사본은 그것을 옮기고, 둘을
// 합치거나 패키지를 고른 프로그램에는 없다.
TEST(ScriptProgramPack_KeepsDeclarations) {
    PackScene scene;
    const TestListModule specs[] = {{"A"}, {"B"}};
    constexpr StringView Content = "SPDL and more";
    REQUIRE(scene.Load(specs, {}, Content));
    const auto same = [&](Span<const uint8> bytes) noexcept {
        return bytes.Size() == Content.ByteCount() &&
               platform::MemoryCompare(bytes.Data(), Content.Data(), bytes.Size()) == 0;
    };
    CHECK(same(scene.program->Declarations()));
    const usize body = scene.pack.Size() - 4;
    const usize at = body - Content.ByteCount();
    CHECK(same(scene.pack.View().Slice(at, Content.ByteCount())));
    CHECK(LoadLittleEndian<uint64>(scene.pack.Data() + at - 8) == Content.ByteCount());
    auto loaded = ScriptProgram::LoadPack(scene.pack.View(), "Test", scene.reason);
    REQUIRE(loaded);
    CHECK(same(loaded.Value()->Declarations()));
    CHECK(scene.RefusesU32(at - 8, 1, ErrorCode::CorruptData, "declaration length"));
    CHECK(scene.RefusesU32(at - 4, 1, ErrorCode::CorruptData, "declaration length"));

    const ScriptProgram* const parts[] = {loaded.Value().Get()};
    auto copied = ScriptProgram::Merge(parts, scene.reason);
    auto none = ScriptProgram::Merge(Span<const ScriptProgram* const>(), scene.reason);
    auto selected = scene.program->SelectPackage("Game");
    REQUIRE(copied && none && selected);
    CHECK(copied.Value()->ModuleCount() == 2 && same(copied.Value()->Declarations()));
    const ScriptProgram* const both[] = {loaded.Value().Get(), none.Value().Get()};
    auto merged = ScriptProgram::Merge(both, scene.reason);
    REQUIRE(merged);
    CHECK(merged.Value()->ModuleCount() == 2 && merged.Value()->Declarations().IsEmpty());
    CHECK(selected.Value()->ModuleCount() == 2 && selected.Value()->Declarations().IsEmpty());
}

// 빈 프로그램도 묶음이다. 배치는 헤더 20 byte, data 길이 8 byte, 선언 길이 8 byte, crc 4 byte다.
TEST(ScriptProgramPack_EmptyProgramLayout) {
    PackScene scene;
    REQUIRE(scene.Load(Span<const TestListModule>()));
    REQUIRE(scene.pack.Size() == 40);
    CHECK(platform::MemoryCompare(scene.pack.Data(), "SPPK", 4) == 0);
    CHECK(LoadLittleEndian<uint32>(scene.pack.Data() + FormatAt) == 1);
    CHECK(LoadLittleEndian<uint32>(scene.pack.Data() + BytecodeAt) ==
          sparks::BytecodeFormatVersion);
    CHECK(LoadLittleEndian<uint32>(scene.pack.Data() + StripAt) == 0);
    CHECK(LoadLittleEndian<uint32>(scene.pack.Data() + CountAt) == 0);
    CHECK(LoadLittleEndian<uint64>(scene.pack.Data() + 20) == 0);
    CHECK(LoadLittleEndian<uint64>(scene.pack.Data() + 28) == 0);
    CHECK(LoadLittleEndian<uint32>(scene.pack.Data() + 36) ==
          Crc32(scene.pack.View().Slice(0, 36)));
    auto loaded = ScriptProgram::LoadPack(scene.pack.View(), "Test", scene.reason);
    REQUIRE(loaded);
    CHECK(loaded.Value()->ModuleCount() == 0);
    CHECK(loaded.Value()->GroupCount() == 0);
}

// 모듈 byte는 `.sparkc` 그대로이고 8 byte로 정렬된다.
TEST(ScriptProgramPack_ModuleLayout) {
    PackScene scene;
    const TestListModule specs[] = {{"A"}, {"B"}};
    REQUIRE(scene.Load(specs));
    const uint8* first = scene.pack.Data() + FirstRowAt;
    const uint8* second = scene.pack.Data() + SecondRowAt;
    const uint64 firstBytes = LoadLittleEndian<uint64>(first + RowSizeAt);
    const uint64 secondAt = LoadLittleEndian<uint64>(second + RowOffsetAt);
    CHECK(LoadLittleEndian<uint64>(first + RowOffsetAt) == 0);
    CHECK(secondAt == (firstBytes + 7) / 8 * 8);
    CHECK(LoadLittleEndian<uint32>(second + RowJoinsAt) == 0);
    Array<uint8> module(scene.allocator);
    REQUIRE(WriteBytecodeFile(scene.program->Module(1), module));
    CHECK(LoadLittleEndian<uint64>(second + RowSizeAt) == module.Size());
    const usize dataAt = SecondRowAt + ShortRowBytes + 8;
    REQUIRE(scene.pack.Size() == dataAt + secondAt + module.Size() + 8 + 4);
    CHECK(platform::MemoryCompare(scene.pack.Data() + dataAt + secondAt, module.Data(),
                                  module.Size()) == 0);
}

// 어느 byte의 bit 하나만 바뀌어도, 어디서 잘려도 읽지 않는다.
TEST(ScriptProgramPack_RefusesDamage) {
    PackScene scene;
    const TestListModule specs[] = {{"A", 0}, {"B", 0}};
    REQUIRE(scene.Load(specs, {}, "declarations"));
    for (usize at = 0; at < scene.pack.Size(); ++at) {
        scene.pack[at] ^= static_cast<uint8>(1u << (at % 8));
        scene.reason.Clear();
        CHECK(!ScriptProgram::LoadPack(scene.pack.View(), "Test", scene.reason));
        scene.pack[at] ^= static_cast<uint8>(1u << (at % 8));
    }

    for (usize size = 0; size < scene.pack.Size(); ++size) {
        scene.reason.Clear();
        CHECK(!ScriptProgram::LoadPack(scene.pack.View().Slice(0, size), "Test", scene.reason));
    }

    REQUIRE(scene.pack.TryPushBack(uint8(0)));
    CHECK(scene.Refuses(ErrorCode::CorruptData, "checksum"));
}

// 버전이 다르면 손상이 아니라 다시 쿠킹할 파일이다(crc를 보기 전에 판정한다).
TEST(ScriptProgramPack_OtherVersions) {
    PackScene scene;
    const TestListModule specs[] = {{"A"}};
    REQUIRE(scene.Load(specs));
    CHECK(scene.RefusesU32(FormatAt, 2, ErrorCode::Unsupported, "cook the content again"));
    CHECK(scene.RefusesU32(BytecodeAt, sparks::BytecodeFormatVersion + 1, ErrorCode::Unsupported,
                           "cook the content again"));
}

// crc가 맞는 파일의 칸 위반이다.
TEST(ScriptProgramPack_RefusesFields) {
    PackScene scene;
    const TestListModule specs[] = {{"A"}, {"B"}};
    REQUIRE(scene.Load(specs));
    const ErrorCode corrupt = ErrorCode::CorruptData;
    CHECK(scene.RefusesU32(0, 0x4B505053u + 1, corrupt, "SPPK"));
    CHECK(scene.RefusesU32(StripAt, 3, corrupt, "stripped code"));
    CHECK(scene.RefusesU32(CountAt, 0xFFFFFFFFu, corrupt, "module count"));
    CHECK(scene.RefusesU32(CountAt, 1, corrupt, "module data length"));
    CHECK(scene.RefusesU32(FirstRowAt, 0, corrupt, "path length"));
    CHECK(scene.RefusesU32(FirstRowAt, 4097, corrupt, "path length"));
    CHECK(scene.RefusesU32(FirstRowAt + RowJoinsAt, 1, corrupt, "group mark"));
    CHECK(scene.RefusesU32(SecondRowAt + RowJoinsAt, 2, corrupt, "group mark"));
    CHECK(scene.RefusesU32(FirstRowAt + RowOffsetAt, 8, corrupt, "outside its place"));
    CHECK(scene.RefusesU32(FirstRowAt + RowSizeAt, 64 * 1024 * 1024 + 1, corrupt,
                           "outside its place"));
    CHECK(scene.RefusesU32(SecondRowAt + RowHashAt,
                           ~LoadLittleEndian<uint32>(scene.pack.Data() + SecondRowAt + RowHashAt),
                           corrupt, "module 'B' does not match its hash"));

    // 같은 경로 둘, 그리고 행의 경로와 다른 모듈.
    scene.pack[SecondRowAt + RowPathAt] = 'A';
    scene.Seal();
    CHECK(scene.Refuses(corrupt, "listed twice"));
    scene.pack[SecondRowAt + RowPathAt] = 'C';
    scene.Seal();
    CHECK(scene.Refuses(corrupt, "the entry 'C' holds another module"));
}

// 모듈 사이의 빈틈은 0이고, hash가 맞아도 bytecode 거부는 거부다.
TEST(ScriptProgramPack_RefusesGapsAndBytecode) {
    PackScene scene;
    // 경로 길이가 다른 모듈 여덟 가운데 빈틈이 생기는 것이 있다(모듈 크기가 1 byte씩 는다).
    const TestListModule specs[] = {{"A"},     {"AB"},     {"ABC"},     {"ABCD"},
                                    {"ABCDE"}, {"ABCDEF"}, {"ABCDEFG"}, {"ABCDEFGH"}};
    REQUIRE(scene.Load(specs));
    usize row = FirstRowAt;
    usize table = FirstRowAt;
    for (const TestListModule& spec : specs) {
        table += ShortRowBytes - 1 + spec.path.ByteCount();
    }

    const usize dataAt = table + 8;
    bool sawGap = false;
    for (usize at = 0; at + 1 < 8 && !sawGap; ++at) {
        const usize fields = row + 4 + specs[at].path.ByteCount() + 4;
        const uint64 end = LoadLittleEndian<uint64>(scene.pack.Data() + fields) +
                           LoadLittleEndian<uint64>(scene.pack.Data() + fields + 8);
        if (end % 8 != 0) {
            sawGap = true;
            scene.pack[dataAt + static_cast<usize>(end)] = 1;
            scene.Seal();
            CHECK(scene.Refuses(ErrorCode::CorruptData, "not zero"));
            scene.pack[dataAt + static_cast<usize>(end)] = 0;
        }

        row = fields + 8 + 8 + ContentHash::Bytes;
    }

    CHECK(sawGap);

    // 첫 모듈의 magic을 바꾸고 hash와 crc를 다시 맞춘다.
    const usize fields = FirstRowAt + RowOffsetAt;
    const uint64 size = LoadLittleEndian<uint64>(scene.pack.Data() + fields + 8);
    scene.pack[dataAt] ^= 1;
    const ContentHash hash =
        ContentHasher::Hash(scene.pack.View().Slice(dataAt, static_cast<usize>(size)));
    platform::MemoryCopy(scene.pack.Data() + fields + 16, hash.bytes, ContentHash::Bytes);
    scene.Seal();
    CHECK(scene.Refuses(ErrorCode::CorruptData, "module 'A' could not be read"));
}

} // namespace script_program_pack_tests_file
