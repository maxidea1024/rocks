#include "../../EngineAssets/Tests/EngineAssetsTestSupport.h"

#include <AssetRuntime/CookedManifest.h>
#include <Base/InitializerList.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Engine/Engine.h>
#include <ScriptGame/CookedScriptProgram.h>
#include <ScriptGame/ScriptGameSubsystem.h>
#include <ScriptGame/Tests/ScriptProgramTestFiles.h>
#include <ScriptGame/Tests/ScriptProgramTestList.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <TestSupport/Test.h>

// 게임이 Sparks 프로그램을 읽을 곳의 시험이다(Docs/Design/SparksRelease.ko.md 5절·EI9a3): 구성 ×
// 타깃 × 묶음 × 목록 전 조합, 쿠킹한 묶음 읽기의 거부, 실제 Engine이 묶음으로 시작하는 것과 변조한
// 묶음의 시작 실패.
using namespace rocks;
using namespace rocks::test::script_game;
namespace cooked_script_program_tests_file {

namespace {

using sparks::CodeStrip;

constexpr StringView DefaultList = "Game/Sparks/Program.sparkprogram.json";
constexpr CodeStrip Strips[] = {CodeStrip::None, CodeStrip::Client, CodeStrip::Server};

// strip 구분의 프로그램 묶음 byte를 out에 만든다.
bool MakePack(Allocator& allocator, CodeStrip strip, Array<uint8>& out) noexcept {
    ProgramTestFiles files(allocator);
    StringBuilder<128> reason(allocator);
    const TestListModule modules[] = {{"Main"}, {"Extra"}};
    if (!PutTestProgram(files, allocator, "Cook", modules, sparks::CodeStripName(strip))) {
        return false;
    }

    auto loaded = ScriptProgram::Load(files, "Cook/Program.sparkprogram.json", reason);
    return loaded && loaded.Value()->WritePack(out);
}

// 매니페스트에 bytes의 행을 더한다.
bool AddRow(CookedManifest& manifest, CodeStrip strip, Span<const uint8> bytes) noexcept {
    CookedManifestArtifact row(manifest.artifacts.GetAllocator());
    row.kind = CookArtifactKind::ScriptProgram;
    row.bytes = bytes.Size();
    row.hash = ContentHasher::Hash(bytes);
    row.cookKey = row.hash;
    return row.name.TryAssign(CookedArtifactProjectName) &&
           row.formatId.TryAssign(CookedScriptProgramFormat(strip)) &&
           manifest.artifacts.TryPushBack(Move(row));
}

struct PackFileScene {
    PackFileScene() noexcept
        : files(allocator), manifest(allocator), pack(allocator), reason(allocator) {
        ready = MakePack(allocator, CodeStrip::None, pack) &&
                AddRow(manifest, CodeStrip::None, pack.View()) && Put(pack.View());
    }

    bool Put(Span<const uint8> bytes) noexcept {
        StringBuilder<128> path(allocator);
        path.Append("Cooked/");
        return AppendCookedArtifactPath(path, manifest.artifacts[0]) &&
               files.Put(path.View(), bytes);
    }

    // 지금 파일을 읽은 오류다(None은 성공). expected는 행의 구분이다.
    ErrorCode Read() noexcept {
        ScriptProgramChoice choice;
        choice.place = ScriptProgramPlace::Pack;
        choice.pack = &manifest.artifacts[0];
        choice.strip = CodeStrip::None;
        reason.Clear();
        auto read = ReadCookedScriptProgram(files, "Cooked", choice, reason);
        if (!read) {
            return read.Error();
        }

        return read.Value()->ModuleCount() == 2 && read.Value()->ModuleFile(0) == "Project-ALL:Main"
                   ? ErrorCode::None
                   : ErrorCode::InvalidArgument;
    }

    SystemAllocator allocator;
    ProgramTestFiles files;
    CookedManifest manifest;
    Array<uint8> pack;
    StringBuilder<512> reason;
    bool ready = false;
};

} // namespace

// 구성 둘 × 타깃 셋 × 매니페스트의 묶음 여덟 벌 × 기본 목록 유무다. 기대는 규칙에서 따로 센다.
TEST(ScriptGame_ChoosesTheProgramInEveryCase) {
    SystemAllocator allocator;
    ProgramTestFiles with(allocator);
    ProgramTestFiles without(allocator);
    REQUIRE(with.PutText(DefaultList, "{}"));
    struct Target {
        bool server;
        bool client;
        CodeStrip first; // 먼저 고르는 묶음
    };
    const Target targets[] = {{true, true, CodeStrip::None},
                              {true, false, CodeStrip::Client},
                              {false, true, CodeStrip::Server}};
    for (uint32 rows = 0; rows < 8; ++rows) {
        CookedManifest manifest(allocator);
        const uint8 byte[] = {1};
        for (uint32 at = 0; at < 3; ++at) {
            REQUIRE((rows & (1u << at)) == 0 || AddRow(manifest, Strips[at], byte));
        }

        const auto has = [rows](CodeStrip strip) noexcept {
            for (uint32 at = 0; at < 3; ++at) {
                if (Strips[at] == strip) {
                    return (rows & (1u << at)) != 0;
                }
            }

            return false;
        };
        for (const Target& target : targets) {
            for (const bool release : {false, true}) {
                for (const bool listed : {false, true}) {
                    ScriptProgramQuery query;
                    query.list = DefaultList;
                    query.release = release;
                    query.runsServer = target.server;
                    query.runsClient = target.client;
                    query.manifest = &manifest;
                    StringBuilder<256> reason(allocator);
                    const auto choice = ChooseScriptProgram(listed ? with : without, query, reason);
                    const bool runs = has(target.first) || has(CodeStrip::None);
                    if (!release && (listed || rows == 0)) {
                        CHECK(choice && choice.Value().place == ScriptProgramPlace::List);
                    } else if (runs) {
                        const CodeStrip strip = has(target.first) ? target.first : CodeStrip::None;
                        REQUIRE(choice && choice.Value().place == ScriptProgramPlace::Pack);
                        CHECK(choice.Value().strip == strip);
                        CHECK(choice.Value().pack->formatId.View() ==
                              CookedScriptProgramFormat(strip));
                    } else if (rows != 0) {
                        CHECK(choice.Error() == ErrorCode::Unsupported);
                        CHECK(reason.View().Contains("but this executable needs"));
                    } else if (listed) {
                        CHECK(choice.Error() == ErrorCode::NotFound);
                        CHECK(reason.View().Contains("cook again with --sparks-program"));
                    } else {
                        CHECK(choice && choice.Value().place == ScriptProgramPlace::None);
                    }
                }
            }
        }
    }
}

// 설정한 목록은 개발 구성에서 있는지 보지 않고 고르고(없으면 여는 쪽이 실패한다), 출시 구성에서는
// 거부한다. 매니페스트가 없어도 규칙은 같다. 기본 경로를 모르면 그것이 필요할 때만 실패한다.
TEST(ScriptGame_ChoosesConfiguredAndUnknownLists) {
    SystemAllocator allocator;
    ProgramTestFiles files(allocator);
    CookedManifest manifest(allocator);
    const uint8 byte[] = {1};
    REQUIRE(AddRow(manifest, CodeStrip::None, byte));
    StringBuilder<256> reason(allocator);
    ScriptProgramQuery query;
    query.list = "Missing.json";
    query.configured = true;
    query.runsServer = true;
    query.runsClient = true;
    query.manifest = &manifest;
    auto choice = ChooseScriptProgram(files, query, reason);
    CHECK(choice && choice.Value().place == ScriptProgramPlace::List);
    query.release = true;
    CHECK(ChooseScriptProgram(files, query, reason).Error() == ErrorCode::InvalidArgument);
    CHECK(reason.View().Contains("script.program_file is set"));

    query.list = {};
    query.configured = false;
    choice = ChooseScriptProgram(files, query, reason);
    CHECK(choice && choice.Value().place == ScriptProgramPlace::Pack);
    query.manifest = nullptr;
    CHECK(ChooseScriptProgram(files, query, reason).Error() == ErrorCode::InvalidArgument);
    query.release = false;
    query.manifest = &manifest;
    CHECK(ChooseScriptProgram(files, query, reason).Error() == ErrorCode::InvalidArgument);
    query.list = DefaultList;
    query.release = true;
    query.manifest = nullptr;
    choice = ChooseScriptProgram(files, query, reason);
    CHECK(choice && choice.Value().place == ScriptProgramPlace::None);
}

// 매니페스트와 대조한 byte만 읽는다: 없음, 한 bit 변조, 짧고 긴 파일, 구분이 다른 묶음.
TEST(ScriptGame_ReadsOnlyTheCookedProgramOfTheManifest) {
    PackFileScene scene;
    REQUIRE(scene.ready);
    CHECK(scene.Read() == ErrorCode::None);

    scene.pack[scene.pack.Size() / 2] ^= 1;
    REQUIRE(scene.Put(scene.pack.View()));
    CHECK(scene.Read() == ErrorCode::CorruptData);
    CHECK(scene.reason.View().Contains("does not match the cooked manifest"));
    scene.pack[scene.pack.Size() / 2] ^= 1;
    REQUIRE(scene.Put(scene.pack.View().Slice(0, scene.pack.Size() - 1)));
    CHECK(scene.Read() == ErrorCode::CorruptData);
    REQUIRE(scene.pack.TryPushBack(uint8(0)) && scene.Put(scene.pack.View()));
    CHECK(scene.Read() == ErrorCode::CorruptData);
    CHECK(scene.reason.View().Contains("does not match the cooked manifest"));

    // 행과 파일은 맞지만 묶음이 서버 코드를 뺀 것이다.
    Array<uint8> other(scene.allocator);
    REQUIRE(MakePack(scene.allocator, CodeStrip::Server, other));
    scene.manifest.artifacts[0].bytes = other.Size();
    scene.manifest.artifacts[0].hash = ContentHasher::Hash(other.View());
    CHECK(scene.Read() == ErrorCode::CorruptData);
    CHECK(scene.reason.View().Contains("is missing"));
    REQUIRE(scene.Put(other.View()));
    CHECK(scene.Read() == ErrorCode::CorruptData);
    CHECK(scene.reason.View().Contains("was built as NO_SERVER"));

    StringBuilder<64> reason(scene.allocator);
    CHECK(ReadCookedScriptProgram(scene.files, "Cooked", {}, reason).Error() ==
          ErrorCode::InvalidArgument);
}

// 실제 Engine: 서명한 쿠킹 결과의 묶음으로 시작하고, 다시 읽기는 거부한다. 묶음 파일이 바뀌었거나
// 이 실행 파일이 돌릴 수 없는 묶음뿐이면 시작하지 않는다.
TEST(ScriptGame_StartsFromTheCookedProgram) {
    const EngineSubsystemType subsystems[] = {EngineAssetsSubsystemType(),
                                              ScriptGameSubsystem::Type()};
    enum class Change : uint8 {
        None,
        Damaged,
        OtherTarget
    };
    for (const Change change : {Change::None, Change::Damaged, Change::OtherTarget}) {
        test::script_world::Logs logs;
        engine_assets_test::DiskScene disk("sparks-program");
        REQUIRE(disk.Write(false));
        Allocator& allocator = disk.env.allocator;
        const CodeStrip strip = change == Change::OtherTarget ? CodeStrip::Server : CodeStrip::None;
        Array<uint8> pack(allocator);
        REQUIRE(MakePack(allocator, strip, pack));
        REQUIRE(AddRow(disk.scene.manifest, strip, pack.View()));
        StringBuilder<192> path(allocator);
        path.AppendFormat("{}/", disk.Root());
        REQUIRE(AppendCookedArtifactPath(path, disk.scene.manifest.artifacts[0]));
        if (change == Change::Damaged) {
            pack[pack.Size() - 1] ^= 1;
        }

        REQUIRE(asset_test::MakeParent(path.View()) &&
                asset_test::WriteWholeFile(path.View(), pack.View()));
        Array<uint8> manifest(allocator);
        REQUIRE(WriteCookedManifest(allocator, disk.scene.manifest, manifest) &&
                disk.WriteManifestBytes(manifest.View()));
        engine_assets_test::AssetConfigFixture fixture(test::config::DevelopmentRules());
        REQUIRE(RegisterScriptGameSettings(fixture.Context()) &&
                engine_assets_test::PrepareSettings(fixture.Context(), disk.Root()));
        Engine engine(allocator);
        const auto initialized = engine.Initialize(
            engine_assets_test::MakeEngineConfig(&fixture.Context(), subsystems, nullptr));
        if (change != Change::None) {
            CHECK(!initialized);
            CHECK(logs.Contains(change == Change::Damaged ? "does not match the cooked manifest"
                                                          : "but this executable needs ALL"));
            continue;
        }

        REQUIRE(initialized);
        ScriptGameSubsystem& script = *engine.GetSubsystem<ScriptGameSubsystem>();
        CHECK(script.CurrentProgram()->ModuleCount() == 2);
        CHECK(script.ProgramFile() == "Project-ALL");
        CHECK(script.ReloadProgram().Error() == ErrorCode::Unsupported);
        CHECK(logs.Contains("was not read from a program list"));
        CHECK(engine.Shutdown());
    }
}

} // namespace cooked_script_program_tests_file
