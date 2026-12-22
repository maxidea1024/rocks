#include "../../AssetRuntime/Tests/ManifestTestSupport.h"
#include "EngineAssetsTestSupport.h"

#include <Base/Compiler.h>
#include <EngineAssets/HostCookedTexts.h>
#include <TestSupport/Test.h>
#include <TextCatalog/HostTextService.h>

// 호스트의 쿠킹한 문구 목록 시험이다(Docs/Design/Localization 7.6절 "LZ5b2c3 구현 규칙").
using namespace rocks;

namespace host_cooked_texts_tests_file {

using namespace rocks::asset_test;
using namespace rocks::engine_assets_test;

namespace {

constexpr const char* OpenFailedLog =
    "The cooked manifest of '{Root}' could not be opened at {Stage}: {Error}; cooked texts are not "
    "available";

} // namespace

// 서명한 매니페스트의 문구 행이 언어, 경로, 크기, 해시로 나온다. 신뢰 정보가 없으면 목록을 비우고
// 실패한다(이전 목록을 남기지 않는다). 다시 등록하면 다시 열린다.
TEST(HostCookedTexts_ListsTheSignedTexts) {
    ManualEngineAssetsLogs logs;
    LogInstallScope installed(logs.logs);
    DiskScene disk("host-texts");
    REQUIRE(disk.Write(false));
    REQUIRE(AddText(disk.scene.manifest, "en", 100, 1) &&
            AddText(disk.scene.manifest, "ko", 200, 2));
    Array<uint8> bytes(disk.env.allocator);
    REQUIRE(WriteCookedManifest(disk.env.allocator, disk.scene.manifest, bytes));
    REQUIRE(disk.WriteManifestBytes(bytes.View()));
    logs.Pump();
    CapturedLogs.Reset();

    HostCookedTexts texts;
    CHECK(texts.Files().IsEmpty());
    REQUIRE(texts.Open(disk.Root()));
    const Span<const CookedTextFile> files = texts.Files();
    REQUIRE(files.Size() == 2);
    for (usize index = 0; index < files.Size(); ++index) {
        const CookedManifestText& row = disk.scene.manifest.texts[index];
        StringBuilder<256> path(disk.env.allocator);
        REQUIRE(path.TryAppend(disk.Root()) && path.TryAppend("/") &&
                AppendCookedTextPath(path, row));
        CHECK(files[index].culture == row.culture.View() && files[index].path == path.View());
        CHECK(files[index].bytes == row.bytes && files[index].hash == row.hash);
    }

    EngineAssetsSubsystem::SetContentTrust(nullptr);
    CHECK(texts.Open(disk.Root()).Error() == ErrorCode::InvalidArgument);
    CHECK(texts.Files().IsEmpty());
    logs.Pump();
    CHECK(CapturedLogs.Count(IsReleaseBuild ? LogLevel::Error : LogLevel::Warning, OpenFailedLog) ==
          1);

    EngineAssetsSubsystem::SetContentTrust(&TestContentTrust());
    REQUIRE(texts.Open(disk.Root()));
    CHECK(texts.Files().Size() == 2);
}

// 문구 행이 없는 매니페스트는 빈 목록으로 성공한다. 서명하지 않은 쿠킹은 개발 빌드만 연다. 쿠킹한
// 것이 없으면 NotFound이고 개발 빌드는 기록하지 않는다. 깨진 매니페스트는 기록한다.
TEST(HostCookedTexts_MissingAndUnsignedCooks) {
    ManualEngineAssetsLogs logs;
    LogInstallScope installed(logs.logs);
    DiskScene disk("host-texts-missing");
    REQUIRE(disk.Write(false));
    logs.Pump();
    CapturedLogs.Reset();
    HostCookedTexts texts;
    CHECK(texts.Open(disk.Root()).Error() == ErrorCode::NotFound);
    logs.Pump();
    CHECK(CapturedLogs.Count(LogLevel::Warning, OpenFailedLog) == 0);
    CHECK(CapturedLogs.Count(LogLevel::Error, OpenFailedLog) == (IsReleaseBuild ? 1u : 0u));

    disk.signEnvelope = false;
    Array<uint8> bytes(disk.env.allocator);
    REQUIRE(WriteCookedManifest(disk.env.allocator, disk.scene.manifest, bytes));
    REQUIRE(disk.WriteManifestBytes(bytes.View()));
    const auto unsignedOpen = texts.Open(disk.Root());
    CHECK((unsignedOpen ? ErrorCode::None : unsignedOpen.Error()) ==
          (IsReleaseBuild ? ErrorCode::NotFound : ErrorCode::None));
    CHECK(texts.Files().IsEmpty());

    bytes[bytes.Size() - 1] ^= 1;
    disk.signEnvelope = true;
    REQUIRE(disk.WriteManifestBytes(bytes.View()));
    logs.Pump();
    CapturedLogs.Reset();
    CHECK(texts.Open(disk.Root()).Error() == ErrorCode::CorruptData);
    logs.Pump();
    CHECK(CapturedLogs.Count(IsReleaseBuild ? LogLevel::Error : LogLevel::Warning, OpenFailedLog) ==
          1);

    // 매니페스트를 열지 못한 출시 시작이다: 목록이 비었으므로 코드의 원문으로 뜬다.
    HostTextServiceDesc desc;
    desc.release = true;
    desc.cookedTexts = texts.Files();
    desc.useOsLanguages = false;
    desc.fillsCodeTextRegistry = false;
    auto started = StartHostTextService(desc);
    REQUIRE(started);
    CHECK(started.Value()->Culture() == "en");
    CHECK(started.Value()->SetCulture("ko").Error() == ErrorCode::NotFound);
}

} // namespace host_cooked_texts_tests_file
