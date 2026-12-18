#include "../../../Runtime/AssetRuntime/Tests/AssetTestSupport.h"
#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"

#include <AssetDatabase/AssetIndexCache.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetTextSource/EditorPackageTextSource.h>
#include <AssetTextSource/EditorPackageTextSourceSession.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/TextMemory.h>
#include <Platform/File.h>
#include <Projects/EngineDirectory.h>
#include <TestSupport/Test.h>

// 편집 패키지 에셋 공급 세션 시험이다(Docs/Design/Localization 7.3절 "LZ5c3d2d3b 구현 규칙"): 임시
// 엔진 폴더(`--engine-dir` 재정의)의 엔진 전용 세션, 프로젝트 인자 풀기(기술자 없는 폴더·없는
// 경로·하위 폴더는 NotFound, 기술자 파일 경로는 그 폴더), 디스크 임시 프로젝트의 열거(빈 Content·
// 깨진 패키지)와 색인 캐시를 쓰지 않음을 본다. 디스크 패키지 모으기는
// EditorPackageTextSourceTests의 SessionDiskGather가 본다.
namespace editor_package_text_source_session_tests_file {

using namespace rocks;
using namespace rocks::asset_test;
using namespace rocks::asset_database_test;

namespace {

// 프로젝트 기술자 파일 이름과 내용이다.
constexpr StringView DescriptorFile = "Scene.rocksproject";
constexpr StringView DescriptorText = "{}\n";
constexpr StringView ContentFolder = "Content";
constexpr StringView MissingFolder = "NoSuchFolder";
constexpr StringView BrokenFile = "Broken.rasset";
// 임시 엔진 폴더다(FindEngineDirectory는 `Engine/Config`가 있는 폴더를 엔진으로 본다).
constexpr StringView EngineFolder = "Engine";
constexpr StringView EngineConfigFolder = "Engine/Config";
constexpr StringView EngineContentFolder = "Engine/Content";
// 읽지 못하는 패키지 파일의 byte다.
constexpr uint8 BrokenBytes[] = {0x52, 0x4f, 0x43, 0x4b, 0x00, 0x01};
constexpr usize TestPathBytes = 1024;

// 경로를 만드는 버퍼다(`<base>/<relative>`).
struct TestPath {
    TestPath(StringView base, StringView relative) noexcept {
        ready = static_cast<bool>(builder.TryAppendFormat("{}/{}", base, relative));
    }

    StringView View() const noexcept {
        return builder.View();
    }

    char bytes[TestPathBytes] = {};
    FixedStringBuilder builder{Span<char>(bytes)};
    bool ready = false;
};

bool WriteProjectFile(const TempProject& project, StringView relative, StringView text) noexcept {
    const TestPath path(project.Root(), relative);
    platform::File file;
    return path.ready &&
           static_cast<bool>(file.Open(platform::PhysicalFileSystem(), path.View().Data(),
                                       path.View().ByteCount(),
                                       platform::FileOpenMode::CreateAlways)) &&
           static_cast<bool>(file.WriteAll(text.Data(), text.ByteCount()).status) &&
           static_cast<bool>(file.Close());
}

bool MakeProjectDirectory(const TempProject& project, StringView relative) noexcept {
    const TestPath path(project.Root(), relative);
    return path.ready &&
           static_cast<bool>(platform::MakeDirectoryTree(
               platform::PhysicalFileSystem(), path.View().Data(), path.View().ByteCount()));
}

// 세션 레이아웃의 색인 캐시 파일(`Intermediate/AssetIndex.cache`)이 있는지다.
bool CacheExists(const ProjectLayout& layout) noexcept {
    const TestPath path(layout.IntermediateDirectory(), AssetIndexCacheFileName);
    bool exists = true;
    CHECK(path.ready);
    CHECK(platform::PhysicalFileSystem().FileExists(path.View().Data(), path.View().ByteCount(),
                                                    exists));
    return exists;
}

// 기술자와 Content 폴더를 가진 디스크 프로젝트다.
bool MakeDiskProject(const TempProject& project) noexcept {
    return project.made && WriteProjectFile(project, DescriptorFile, DescriptorText) &&
           MakeProjectDirectory(project, ContentFolder);
}

// 엔진 폴더 재정의를 두고 소멸 때 지운다(다른 시험은 실행 파일 기준 엔진 폴더를 본다).
struct EngineDirectoryOverride {
    explicit EngineDirectoryOverride(StringView directory) noexcept
        : ready(SetEngineDirectoryOverride(directory).IsOk()) {
    }

    ~EngineDirectoryOverride() {
        CHECK(SetEngineDirectoryOverride(StringView()));
    }

    EngineDirectoryOverride(const EngineDirectoryOverride&) = delete;
    EngineDirectoryOverride& operator=(const EngineDirectoryOverride&) = delete;

    bool ready = false;
};

} // namespace

// 빈 projectRoot는 엔진 전용 세션이다: 엔진 폴더는 재정의한 임시 폴더이고, Engine 마운트만 있어
// 빈 Content의 열거가 0개이며, Game 마운트는 WrongContext다.
TEST(EditorPackageTextSourceSession_EngineOnly) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TempProject installed("text-source-session-engine");
    REQUIRE(installed.made);
    REQUIRE(MakeProjectDirectory(installed, EngineConfigFolder));
    REQUIRE(MakeProjectDirectory(installed, EngineContentFolder));
    const TestPath engineFolder(installed.Root(), EngineFolder);
    REQUIRE(engineFolder.ready);
    EngineDirectoryOverride engineOverride(engineFolder.View());
    REQUIRE(engineOverride.ready);

    auto session = EditorPackageTextSourceSession::Create(env.types, StringView());
    REQUIRE(session);
    const ProjectLayout& layout = session.Value()->Layout();
    CHECK(layout.HasMount(AssetMount::Engine));
    CHECK(!layout.HasMount(AssetMount::Game));
    CHECK(layout.EngineDirectory().EndsWith(engineFolder.View()));

    const StringView engine = layout.ContentDirectory(AssetMount::Engine);
    Array<TextSyncAssetEntry> entries(TextAllocator());
    CHECK(session.Value()->Source().ListAssets(TextSyncAssetMount::Engine, engine, entries));
    CHECK(entries.IsEmpty());
    auto game = session.Value()->Source().ListAssets(TextSyncAssetMount::Game, engine, entries);
    CHECK(!game && game.Error() == ErrorCode::WrongContext);
    CHECK(entries.IsEmpty());
}

// projectRoot 그 자체에 기술자가 없으면 NotFound다(오타로 빈 열거를 만들어 번역을 지우지 않게):
// 기술자 없는 폴더, 없는 경로, 기술자 있는 프로젝트의 하위 폴더(위로 올라가 찾지 않는다).
TEST(EditorPackageTextSourceSession_MissingDescriptor) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TempProject bare("text-source-session-bare");
    REQUIRE(bare.made);
    auto session = EditorPackageTextSourceSession::Create(env.types, bare.Root());
    CHECK(!session && session.Error() == ErrorCode::NotFound);

    const TestPath missing(bare.Root(), MissingFolder);
    REQUIRE(missing.ready);
    auto absent = EditorPackageTextSourceSession::Create(env.types, missing.View());
    CHECK(!absent && absent.Error() == ErrorCode::NotFound);

    TempProject project("text-source-session-nested");
    REQUIRE(MakeDiskProject(project));
    const TestPath content(project.Root(), ContentFolder);
    REQUIRE(content.ready);
    auto nested = EditorPackageTextSourceSession::Create(env.types, content.View());
    CHECK(!nested && nested.Error() == ErrorCode::NotFound);
}

// 기술자 있는 디스크 프로젝트: 빈 Content는 Game 열거 0개, 기술자 파일 경로도 같은 프로젝트다.
// 깨진 패키지 파일을 두면 새 세션의 Game 열거가 CorruptData다(물리 파일 시스템을 읽는다). 세션은
// 색인 캐시를 쓰지 않는다.
TEST(EditorPackageTextSourceSession_DiskProject) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TempProject project("text-source-session-disk");
    REQUIRE(MakeDiskProject(project));

    Array<TextSyncAssetEntry> entries(TextAllocator());
    {
        auto session = EditorPackageTextSourceSession::Create(env.types, project.Root());
        REQUIRE(session);
        const ProjectLayout& layout = session.Value()->Layout();
        REQUIRE(layout.HasMount(AssetMount::Game));
        CHECK(session.Value()->Source().ListAssets(
            TextSyncAssetMount::Game, layout.ContentDirectory(AssetMount::Game), entries));
        CHECK(entries.IsEmpty());

        const TestPath descriptor(project.Root(), DescriptorFile);
        REQUIRE(descriptor.ready);
        auto byFile = EditorPackageTextSourceSession::Create(env.types, descriptor.View());
        REQUIRE(byFile);
        CHECK(byFile.Value()->Layout().Root() == layout.Root());
        CHECK(!CacheExists(layout));
    }

    REQUIRE(WriteContentFile(env.allocator, project, BrokenFile, Span<const uint8>(BrokenBytes)));
    auto session = EditorPackageTextSourceSession::Create(env.types, project.Root());
    REQUIRE(session);
    const ProjectLayout& layout = session.Value()->Layout();
    auto listed = session.Value()->Source().ListAssets(
        TextSyncAssetMount::Game, layout.ContentDirectory(AssetMount::Game), entries);
    CHECK(!listed && listed.Error() == ErrorCode::CorruptData);
    CHECK(!CacheExists(layout));
}

} // namespace editor_package_text_source_session_tests_file
