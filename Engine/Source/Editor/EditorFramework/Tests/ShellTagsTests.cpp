#include "../../../Developer/AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../Private/Shell/ShellSparksDictionary.h"
#include "../Private/Shell/ShellTags.h"

#include <AssetDatabase/ProjectLayout.h>
#include <Core/AtomicFileWrite.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <Projects/ProjectPluginSet.h>
#include <Tags/NativeTag.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagDictionaryBuilder.h>
#include <TestSupport/Test.h>

// 셸 태그 사전 시험이다(Docs/Design/RocksStrata 40.12절 SN1b): 엔진·프로젝트 `Config/Tags`와 C++
// 선언으로 빌드·결합하고, Sparks 사전 내보내기와 같은 원천 함수라 같은 사전(같은 번호)이며, 원천
// 오류·결합 실패면 원인 Error 뒤 사전 없이 실패를 돌려준다.
namespace rocks::editor {

namespace {

// 셸 사전이 C++ 선언을 담고 번호를 결합하는지 보는 시험 선언이다.
ROCKS_DEFINE_TAG(ShellTagsTestNative, "Test.ShellTags.Native");

constexpr StringView ShellTagsProjectSource = R"json5({
  tags: [
    { name: "Damage.Fire" },
    { name: "Status.Frozen" },
  ],
})json5";

constexpr StringView ShellTagsEngineSource = R"json5({
  tags: [
    { name: "Engine.Base" },
  ],
})json5";

// 닫히지 않은 배열 — 원천 오류다.
constexpr StringView ShellTagsBrokenSource = R"json5({
  tags: [
    { name: "Damage.Fire" },
})json5";

// 이름 순으로 C++ 선언보다 앞서 번호를 밀어내는 태그다(결합 실패 시험 — 먼저 결합한 사전과 C++
// 선언 번호가 달라진다).
constexpr StringView ShellTagsShiftingSource = R"json5({
  tags: [
    { name: "AAA.Shift" },
  ],
})json5";

// root/Config/Tags/Game.json5에 text를 쓴다.
bool WriteShellTagSource(Allocator& allocator, const asset_database_test::TempProject& root,
                         StringView text) noexcept {
    auto config = Path::Combine(allocator, root.Root(), "Config");
    if (!config) {
        return false;
    }

    auto directory = Path::Combine(allocator, config.Value().View(), SparksTagSourceDirectoryName);
    if (!directory || !platform::MakeDirectoryTree(platform::PhysicalFileSystem(),
                                                   directory.Value().View().Data(),
                                                   directory.Value().View().ByteCount())) {
        return false;
    }

    const Span<const uint8> bytes(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
    return WriteFileAtomically(platform::PhysicalFileSystem(), allocator, directory.Value().View(),
                               "Game.json5", bytes)
        .IsOk();
}

// EditorFramework 범주 Error를 센다(조용한 대체 금지 — 원인 로그 확인).
class ShellTagsErrorSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Error && event.category == "EditorFramework") {
            ++errors;
        }

        return Result<void>::Success();
    }

    uint32 errors = 0;
};

// 켜진 플러그인이 없는 목록이다(읽지 않은 목록은 비어 있다).
const ProjectPluginSet ShellTagsNoPlugins;

// 시험 동안 Manual 로그 체계에 sink를 붙인다.
struct ShellTagsLogs {
    explicit ShellTagsLogs(Allocator& allocator) noexcept : logs(allocator, MakeConfig()) {
        ready = logs.AddSink(sink) && logs.Start();
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Trace;
        return config;
    }

    uint32 Errors() noexcept {
        (void)logs.Pump();
        return sink.errors;
    }

    ShellTagsErrorSink sink;
    LogSystem logs;
    bool ready = false;
};

// 시험 사전의 결합을 범위 끝에서 푼다(REQUIRE로 일찍 끝나도 전역 결합 목록에 남지 않게).
struct ShellTagsBindGuard {
    ~ShellTagsBindGuard() noexcept {
        tags::UnbindNativeTags(dictionary);
    }

    const tags::TagDictionary& dictionary;
};

} // namespace

TEST(ShellTags_BuildsFromShellSourcesLikeSparks) {
    SystemAllocator allocator;
    asset_database_test::TempProject engine("shell-tags-engine");
    asset_database_test::TempProject project("shell-tags-project");
    REQUIRE(engine.made && project.made);
    REQUIRE(WriteShellTagSource(allocator, engine, ShellTagsEngineSource));
    REQUIRE(WriteShellTagSource(allocator, project, ShellTagsProjectSource));
    ProjectLayout layout(allocator);
    REQUIRE(layout.Initialize(project.Root(), engine.Root()));

    ShellTags shellTags(allocator);
    CHECK(shellTags.Dictionary() == nullptr);
    REQUIRE(shellTags.Start(layout, ShellTagsNoPlugins));
    CHECK(shellTags.Start(layout, ShellTagsNoPlugins).Error() == ErrorCode::AlreadyExists);
    const tags::TagDictionary* dictionary = shellTags.Dictionary();
    REQUIRE(dictionary != nullptr);
    CHECK(dictionary->Find("Engine.Base").IsValid());
    CHECK(dictionary->Find("Damage.Fire").IsValid());
    CHECK(dictionary->Find("Status.Frozen").IsValid());
    // C++ 선언을 담고 그 번호를 이 사전으로 결합했다.
    const tags::TagId native = dictionary->Find("Test.ShellTags.Native");
    CHECK(native.IsValid());
    CHECK(ShellTagsTestNative.Id() == native);
    CHECK(tags::IsNativeTagsBound(*dictionary));

    // Sparks 사전과 같은 원천 함수다: 같은 목록으로 따로 빌드한 사전이 같은 내용 해시(같은 이름·
    // 번호)이고, Sparks 사전 글자에도 원천 태그와 C++ 선언이 모두 있다.
    Array<String> configs(allocator);
    REQUIRE(CollectSparksConfigDirectories(allocator, layout.EngineDirectory(),
                                           layout.ConfigDirectory(), ShellTagsNoPlugins, configs));
    CHECK(configs.Size() == 2);
    tags::TagDictionary again(allocator);
    StringBuilder<256> report(allocator);
    REQUIRE(BuildSparksTagDictionary(allocator, configs.View(), again, report));
    CHECK(again.Hash() == dictionary->Hash());

    ShellSparksDictionary sparks(allocator, layout, ShellTagsNoPlugins, nullptr);
    REQUIRE(sparks.Start(SparksDictionaryOutput::Text));
    StringBuilder<1024> text(allocator);
    REQUIRE(sparks.WriteText(text));
    const StringView names[] = {"\"Engine.Base\"", "\"Damage.Fire\"", "\"Status.Frozen\"",
                                "\"Test.ShellTags.Native\""};
    for (const StringView name : names) {
        CHECK(text.View().Contains(name, StringComparison::CaseSensitive));
    }
}

TEST(ShellTags_SourceErrorsLeaveNoDictionary) {
    SystemAllocator allocator;
    asset_database_test::TempProject project("shell-tags-broken");
    REQUIRE(project.made);
    REQUIRE(WriteShellTagSource(allocator, project, ShellTagsBrokenSource));
    ProjectLayout layout(allocator);
    REQUIRE(layout.Initialize(project.Root(), StringView()));

    ShellTagsLogs logs(allocator);
    REQUIRE(logs.ready);
    LogInstallScope installed(logs.logs);
    ShellTags shellTags(allocator);
    CHECK(shellTags.Start(layout, ShellTagsNoPlugins).Error() == ErrorCode::InvalidArgument);
    CHECK(shellTags.Dictionary() == nullptr);
    CHECK(logs.Errors() == 1);
}

// 번호가 다른 사전이 먼저 결합돼 있으면(같은 프로세스의 다른 원천) 결합하지 않고 사전 없이
// 실패한다 — 번호가 빈 사전을 World에 주지 않는다.
TEST(ShellTags_BindFailureLeavesNoDictionary) {
    SystemAllocator allocator;
    tags::TagDictionaryBuilder shiftedBuilder(allocator);
    REQUIRE(shiftedBuilder.TryAddRegisteredNatives());
    REQUIRE(shiftedBuilder.TryAddText(ShellTagsShiftingSource, "Shift.json5"));
    tags::TagDictionary shifted(allocator);
    StringBuilder<256> report(allocator);
    REQUIRE(shiftedBuilder.TryBuild(shifted, report));
    ShellTagsBindGuard guard{shifted};
    REQUIRE(tags::BindNativeTags(shifted).bound);

    asset_database_test::TempProject project("shell-tags-unbound");
    REQUIRE(project.made);
    REQUIRE(WriteShellTagSource(allocator, project, ShellTagsProjectSource));
    ProjectLayout layout(allocator);
    REQUIRE(layout.Initialize(project.Root(), StringView()));

    ShellTagsLogs logs(allocator);
    REQUIRE(logs.ready);
    LogInstallScope installed(logs.logs);
    ShellTags shellTags(allocator);
    CHECK(shellTags.Start(layout, ShellTagsNoPlugins).Error() == ErrorCode::InvalidArgument);
    CHECK(shellTags.Dictionary() == nullptr);
    // 셸의 원인 Error 하나(태그마다 번호 불일치 Error는 Tags 범주다).
    CHECK(logs.Errors() == 1);
    CHECK(ShellTagsTestNative.Id() == shifted.Find("Test.ShellTags.Native"));
}

} // namespace rocks::editor
