#include "../../../Runtime/AssetRuntime/Tests/AssetFixtureValues.h"
#include "AssetDatabaseTestSupport.h"
#include "AssetIndexCompare.h"
#include "EditorPackageSetTestSupport.h"

#include <AssetDatabase/AssetIndexCache.h>
#include <AssetDatabase/AssetIndexWatch.h>
#include <AssetDatabase/AssetService.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/FilePackageBulkStore.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <string.h>

// 마운트 시험이다(Docs/Design/AssetSystem 4.7절 EC1a): `/Engine` 논리 경로(정규 철자·키·접근자·
// 마운트 판정, 에디터 콘텐츠 판정 — 10.5절 EE1), 두 루트 배치(엔진 전용·파일 경로 왕복·없는
// 마운트), 두 루트 색인(마운트마다 검색· 조회·목록·마운트를 넘는 같은 id·진단 줄·한 파일 갱신),
// 엔진 루트 감시와 마운트 하나의 RootLost, 캐시 키의 루트 칸(엔진 루트가 바뀌면 캐시 없음 — 다시
// 검색)과 마운트별 캐시 항목, `/Engine` 패키지 편집(열기·저장·첫 저장 대상이 엔진 Content, `/Game`
// 디렉터리 이동이 열린 엔진 패키지를 건드리지 않음, 마운트를 넘는 이동 거부).
using namespace rocks;
namespace asset_mount_tests_file {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using platform::DirectoryChangeKind;
using platform::DirectoryEntryKind;

namespace {

// 두 루트의 공통 조상(메모리 파일 시스템의 루트 — 디스크는 보지 않는다)과 그 아래 프로젝트·엔진
// 디렉터리다.
constexpr const char* MemoryRoots = IsWindows ? "C:/MemoryRoots" : "/MemoryRoots";
constexpr const char* ProjectRoot = IsWindows ? "C:/MemoryRoots/Project" : "/MemoryRoots/Project";
constexpr const char* EngineRoot = IsWindows ? "C:/MemoryRoots/Engine" : "/MemoryRoots/Engine";
constexpr const char* OtherEngineRoot =
    IsWindows ? "C:/MemoryRoots/OtherEngine" : "/MemoryRoots/OtherEngine";
constexpr int64 StartTicks = 1000 * AssetClockTicksPerSecond;

PackageReadOptions ReadOptions() noexcept {
    PackageReadOptions options;
    options.expectedKind = PackageKind::Editor;
    options.engineVersion = TestEngineVersion;
    return options;
}

// 두 루트 장면이다: 프로젝트 Content에 Hero(Hard → Base), 엔진 Content에 Materials/Base·Leaf와
// 원시 파일 Splash/Logo.png(패키지가 아니다 — 무시).
struct MountScene {
    MountScene(AssetEnv& env, Sources& sources) noexcept
        : layout(env.allocator), files(env.allocator, MemoryRoots) {
        ready = layout.Initialize(ProjectRoot, EngineRoot) && files.Ready() &&
                files.AddDirectory("Project") && files.AddDirectory("Project/Content") &&
                files.AddDirectory("Engine") && files.AddDirectory("Engine/Content") &&
                files.AddDirectory("Engine/Content/Materials") &&
                files.AddDirectory("Engine/Content/Splash") &&
                files.AddFile("Engine/Content/Splash/Logo.png", sources.leaf.View()) &&
                files.AddFile("Project/Content/Hero.rasset", sources.hero.View()) &&
                files.AddFile("Engine/Content/Materials/Base.rasset", sources.base.View()) &&
                files.AddFile("Engine/Content/Leaf.rasset", sources.leaf.View());
    }

    ProjectLayout layout;
    MemoryFileSystem files;
    bool ready = false;
};

const AssetIndexEntry* EntryOf(const AssetIndex& index, StringView text) noexcept {
    for (usize at = 0; at < index.Count(); ++at) {
        if (index.At(at).path.View() == text) {
            return &index.At(at);
        }
    }

    return nullptr;
}

bool MatchesRebuild(AssetEnv& env, MountScene& scene, const AssetIndex& index) noexcept {
    AssetIndex fresh(env.allocator, scene.layout);
    return fresh.Rebuild(scene.files, ReadOptions()) && SameIndex(fresh, index);
}

// 시험 원천이다(Open한 경로를 기록하고 Push한 이벤트를 Poll이 넘긴다).
class MountChangeSource final : public AssetChangeSource {
public:
    explicit MountChangeSource(Allocator& allocator) noexcept
        : root(allocator), allocator_(&allocator), events_(allocator) {
    }

    bool Push(DirectoryChangeKind kind, DirectoryEntryKind entry, StringView path) noexcept {
        Event event(*allocator_);
        event.kind = kind;
        event.entry = entry;
        return event.path.TryAppend(Span<const char>(path.Data(), path.ByteCount())) &&
               event.path.TryPushBack('\0') && events_.TryPushBack(Move(event));
    }

    Result<void> Open(StringView where) noexcept override {
        isOpen = true;
        return root.TryAssign(where);
    }

    Result<void> Poll(platform::DirectoryChangeVisitor visitor, void* context) noexcept override {
        usize consumed = 0;
        for (; consumed < events_.Size(); ++consumed) {
            platform::DirectoryChange change;
            change.kind = events_[consumed].kind;
            change.entry = events_[consumed].entry;
            change.path = events_[consumed].path.Data();
            change.pathBytes = events_[consumed].path.Size() - 1;
            change.oldPath = "";
            change.oldPathBytes = 0;
            if (!visitor(change, context)) {
                break;
            }
        }

        for (usize at = 0; at < consumed; ++at) {
            (void)events_.TryRemoveAt(0);
        }

        return Result<void>::Success();
    }

    void Close() noexcept override {
        isOpen = false;
        events_.Clear();
    }

    bool isOpen = false;
    String root;

private:
    struct Event {
        explicit Event(Allocator& allocator) noexcept : path(allocator) {
        }

        DirectoryChangeKind kind = DirectoryChangeKind::Modified;
        DirectoryEntryKind entry = DirectoryEntryKind::Unknown;
        Array<char> path;
    };

    Allocator* allocator_;
    Array<Event> events_;
};

} // namespace

// `/Engine` 논리 경로(4.7절 1): 마운트 철자는 정규("/Engine")가 되고 키는 "engine/…"다. 접근자는
// 마운트 뒤를 준다. 같은 상대 경로라도 `/Game`과 다른 경로다. 마운트 이름만·모르는 마운트는
// 거부한다(모르는 마운트는 배치가 — ParsePath). 배치의 ParseMount·MountName·MountKey가 같은 표를
// 쓴다.
TEST(LogicalPath_EngineMount) {
    SystemAllocator allocator;
    ProjectLayout layout(allocator);
    REQUIRE(layout.Initialize(ProjectRoot, EngineRoot));
    auto material = ParseLogicalPath(allocator, "/ENGINE/Materials/DefaultSurface");
    REQUIRE(material);
    CHECK(material.Value().Text() == "/Engine/Materials/DefaultSurface");
    CHECK(material.Value().Key() == "engine/materials/defaultsurface");
    CHECK(material.Value().Mount() == "/Engine");
    CHECK(material.Value().MountKey() == EngineMountKey &&
          layout.MountOf(material.Value()) == AssetMount::Engine);
    CHECK(material.Value().Relative() == "Materials/DefaultSurface");
    CHECK(material.Value().Name() == "DefaultSurface");
    CHECK(material.Value().Directory() == "/Engine/Materials");
    auto top = ParseLogicalPath(allocator, "/engine/Leaf");
    REQUIRE(top);
    CHECK(top.Value().Directory() == "/Engine" && top.Value().Relative() == "Leaf");
    auto clone = material.Value().TryClone();
    REQUIRE(clone);
    CHECK(clone.Value().MountKey() == EngineMountKey && clone.Value() == material.Value());

    auto game = ParseLogicalPath(allocator, "/Game/Materials/DefaultSurface");
    REQUIRE(game);
    CHECK(layout.MountOf(game.Value()) == AssetMount::Game);
    CHECK(!(game.Value() == material.Value()));

    struct Rejected {
        const char* text;
        LogicalPathError error;
    };
    const Rejected rejected[] = {{"/Engine", LogicalPathError::MissingName},
                                 {"/Engine/", LogicalPathError::EmptyComponent},
                                 {"/Engines/A", LogicalPathError::UnknownMount},
                                 {"/Plugin/A", LogicalPathError::UnknownMount}};
    for (const Rejected& item : rejected) {
        LogicalPathFailure failure;
        auto parsed = layout.ParsePath(item.text, &failure);
        CHECK(!parsed && parsed.Error() == ErrorCode::InvalidArgument &&
              failure.error == item.error);
    }

    CHECK(layout.MountKey(AssetMount::Engine) == "engine" &&
          layout.MountKey(AssetMount::Game) == "game");
    CHECK(material.Value().Key().StartsWith(layout.MountKey(AssetMount::Engine)));
    CHECK(layout.MountName(AssetMount::Engine) == EngineMount &&
          layout.MountName(AssetMount::Game) == GameMount);

    struct MountText {
        const char* text;
        AssetMount mount;
    };
    const MountText mounts[] = {{"/Engine", AssetMount::Engine}, {"/eNGINE", AssetMount::Engine},
                                {"/Game", AssetMount::Game},     {"/game", AssetMount::Game},
                                {"Engine", AssetMount::None},    {"/Engine/", AssetMount::None},
                                {"/Other", AssetMount::None},    {"/", AssetMount::None},
                                {"", AssetMount::None}};
    for (const MountText& item : mounts) {
        auto parsed = layout.ParseMount(item.text);
        REQUIRE(parsed);
        CHECK(parsed.Value() == item.mount);
    }
}

// 에디터 전용 엔진 콘텐츠 판정(10.5절 EE1 결정 1): 키가 `engine/editor/`로 시작하고 그보다 길 때만
// 참이다(구성 요소 경계 — 패키지 `/Engine/Editor`·형제 이름·`/Game/Editor`·텍스트 꼴은 거짓).
// LogicalPath overload는 그 키의 판정과 같고, 대소문자를 바꾼 경로도 같은 키라 같다.
TEST(LogicalPath_EngineEditorContent) {
    struct KeyCase {
        StringView key;
        bool editor;
    };
    const KeyCase keys[] = {{"engine/editor/x", true},       {"engine/editor/sub/x", true},
                            {"engine/editor", false},        {"engine/editor/", false},
                            {"engine/editoricons/x", false}, {"game/editor/x", false},
                            {"/Engine/Editor/X", false},     {"", false}};
    for (const KeyCase& item : keys) {
        CHECK(IsEngineEditorContentKey(item.key) == item.editor);
    }

    SystemAllocator allocator;
    const KeyCase paths[] = {{"/Engine/Editor/Icons/Add", true},
                             {"/engine/EDITOR/a", true},
                             {"/Engine/Editor", false},
                             {"/Engine/EditorIcons/A", false},
                             {"/Game/Editor/A", false}};
    for (const KeyCase& item : paths) {
        auto parsed = ParseLogicalPath(allocator, item.key);
        REQUIRE(parsed);
        CHECK(IsEngineEditorContent(parsed.Value()) == item.editor);
        CHECK(IsEngineEditorContentKey(parsed.Value().Key()) == item.editor);
    }
}

// 두 루트 배치(4.7절 1): 마운트마다 Content 디렉터리, 엔진 디렉터리, 파일 경로 ↔ 논리 경로 왕복은
// 그 마운트의 Content다. 엔진 전용(빈 프로젝트)은 Root·Config·Intermediate·Saved가 엔진 디렉터리의
// 것이고 `/Game`이 없다. 엔진 없는 배치는 `/Engine` 파일 경로가 InvalidArgument다. 둘 다 비면
// InvalidArgument(이전 값 그대로).
TEST(ProjectLayout_EngineContentPaths) {
    SystemAllocator allocator;
    ProjectLayout layout(allocator);
    REQUIRE(layout.Initialize(ProjectRoot, EngineRoot));
    String expected(allocator);
    REQUIRE(expected.TryAppend(EngineRoot));
    REQUIRE(expected.TryAppend("/Content"));
    CHECK(layout.Root() == ProjectRoot && layout.EngineDirectory() == EngineRoot);
    CHECK(layout.ContentDirectory(AssetMount::Engine) == expected.View());
    CHECK(layout.HasMount(AssetMount::Game) && layout.HasMount(AssetMount::Engine));
    CHECK(layout.ContentDirectory(AssetMount::Game).StartsWith(ProjectRoot));

    auto material = ParseLogicalPath(allocator, "/Engine/Materials/DefaultSurface");
    REQUIRE(material);
    String file(allocator);
    REQUIRE(layout.TryMakeFilePath(material.Value(), file));
    String expectedFile(allocator);
    REQUIRE(expectedFile.TryAppend(expected.View()));
    REQUIRE(expectedFile.TryAppend("/Materials/DefaultSurface.rasset"));
    CHECK(file.View() == expectedFile.View());
    auto back = layout.TryMakeLogicalPath(AssetMount::Engine, "Materials/DefaultSurface.rasset");
    REQUIRE(back);
    CHECK(back.Value().Text() == "/Engine/Materials/DefaultSurface");
    auto gameBack = layout.TryMakeLogicalPath(AssetMount::Game, "Materials/DefaultSurface.rasset");
    REQUIRE(gameBack);
    CHECK(gameBack.Value().Text() == "/Game/Materials/DefaultSurface");

    // 엔진 전용.
    REQUIRE(layout.Initialize(StringView(), EngineRoot));
    CHECK(layout.Root() == EngineRoot && layout.EngineDirectory() == EngineRoot);
    CHECK(!layout.HasMount(AssetMount::Game) && layout.HasMount(AssetMount::Engine));
    CHECK(layout.ConfigDirectory().StartsWith(EngineRoot) &&
          layout.IntermediateDirectory().StartsWith(EngineRoot) &&
          layout.SavedDirectory().StartsWith(EngineRoot));
    auto hero = ParseLogicalPath(allocator, "/Game/Hero");
    REQUIRE(hero);
    CHECK(layout.TryMakeFilePath(hero.Value(), file).Error() == ErrorCode::InvalidArgument);
    REQUIRE(layout.TryMakeFilePath(material.Value(), file));

    // 엔진 없는 배치.
    REQUIRE(layout.Initialize(ProjectRoot, StringView()));
    CHECK(!layout.HasMount(AssetMount::Engine) && layout.EngineDirectory().IsEmpty() &&
          layout.ContentDirectory(AssetMount::Engine).IsEmpty());
    CHECK(layout.TryMakeFilePath(material.Value(), file).Error() == ErrorCode::InvalidArgument);

    // 둘 다 빔.
    CHECK(layout.Initialize(StringView(), StringView()).Error() == ErrorCode::InvalidArgument);
    CHECK(layout.Root() == ProjectRoot);
}

// 두 루트 색인(4.7절 4): Rebuild는 있는 마운트마다 검색하고 항목은 마운트·파일 이름·경로를
// 가진다(경로 키 순 — "engine/…"가 "game/…" 앞). 경로 조회는 마운트를 가른다, 목록은 빈
// 디렉터리면 모든 마운트·마운트 이름이면 그 마운트다. 의존은 마운트를 넘어 id로 잇는다. 마운트를
// 넘는 같은 id는 두 파일 모두 진단(상대 마운트 칸)이고 진단 줄은 엔진 쪽을 `Engine/Content/`로
// 적는다. Refresh·RebuildMount는 그 마운트만 바꾼다. 엔진 전용 배치는 `/Engine`만 검색한다.
TEST(AssetIndex_ScansEngineMount) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    MountScene scene(env, sources);
    REQUIRE(scene.ready);
    AssetIndex index(env.allocator, scene.layout);
    REQUIRE(index.Rebuild(scene.files, ReadOptions()));
    REQUIRE(index.Count() == 3);
    CHECK(index.Diagnostics().IsEmpty());
    CHECK(index.At(0).path.View() == "/Engine/Leaf" && index.At(0).mount == AssetMount::Engine);
    const AssetIndexEntry& base = index.At(1);
    CHECK(base.path.View() == "/Engine/Materials/Base" &&
          base.key.View() == "engine/materials/base");
    CHECK(base.fileName.View() == "Materials/Base.rasset" && base.mount == AssetMount::Engine);
    CHECK(index.At(2).path.View() == "/Game/Hero" && index.At(2).mount == AssetMount::Game);

    auto enginePath = ParseLogicalPath(env.allocator, "/engine/MATERIALS/base");
    auto gamePath = ParseLogicalPath(env.allocator, "/Game/Materials/Base");
    REQUIRE(enginePath && gamePath);
    auto found = index.FindByPath(enginePath.Value());
    CHECK(found && found.Value() == &base);
    CHECK(index.FindByPath(gamePath.Value()).Error() == ErrorCode::NotFound);
    auto byId = index.FindById(FixedId(BaseId));
    CHECK(byId && byId.Value() == &base);

    struct Listing {
        const char* directory;
        bool recursive;
        usize count;
    };
    const Listing listings[] = {{"", true, 3},
                                {"/Engine", true, 2},
                                {"/engine", false, 1},
                                {"/Game", true, 1},
                                {"/Engine/Materials", false, 1},
                                {"/Game/Materials", true, 0}};
    for (const Listing& listing : listings) {
        Array<const AssetIndexEntry*> out(env.allocator);
        REQUIRE(index.ListUnder(listing.directory, listing.recursive, out));
        CHECK(out.Size() == listing.count);
    }

    // 의존은 마운트를 넘어 잇는다(Hero → Base).
    Array<const AssetIndexEntry*> referencers(env.allocator);
    REQUIRE(index.Referencers(FixedId(BaseId), AllDependencyKinds, referencers));
    CHECK(referencers.Size() == 1 && referencers[0]->path.View() == "/Game/Hero");

    // 마운트를 넘는 같은 id.
    REQUIRE(scene.files.AddFile("Engine/Content/HeroCopy.rasset", sources.hero.View()));
    REQUIRE(index.Rebuild(scene.files, ReadOptions()));
    usize duplicates = 0;
    for (const AssetIndexDiagnostic& diagnostic : index.Diagnostics()) {
        if (diagnostic.code != AssetDiagnosticCode::DuplicateAssetId) {
            continue;
        }

        ++duplicates;
        const bool engineSide = diagnostic.mount == AssetMount::Engine;
        CHECK(diagnostic.fileName.View() == (engineSide ? "HeroCopy.rasset" : "Hero.rasset"));
        CHECK(diagnostic.relatedMount == (engineSide ? AssetMount::Game : AssetMount::Engine));
        StringBuilder<256> line(env.allocator);
        REQUIRE(AppendAssetIndexDiagnosticLine(line, scene.layout, diagnostic));
        CHECK(line.View().StartsWith(engineSide ? "DuplicateAssetId: Engine/Content/HeroCopy.rasset"
                                                : "DuplicateAssetId: Content/Hero.rasset"));
        CHECK(line.View().Contains(engineSide ? "'Content/Hero.rasset'"
                                              : "'Engine/Content/HeroCopy.rasset'"));
    }

    CHECK(duplicates == 2);

    // 엔진 쪽 파일이 사라지면 그 마운트의 갱신이 같은 id 진단을 함께 푼다.
    scene.files.Remove("Engine/Content/HeroCopy.rasset");
    REQUIRE(index.Refresh(scene.files, AssetMount::Engine, "HeroCopy.rasset", ReadOptions()));
    CHECK(index.Count() == 3 && index.Diagnostics().IsEmpty());

    // Refresh는 그 마운트의 이름이다(같은 이름의 Game 파일과 섞이지 않는다).
    REQUIRE(scene.files.AddFile("Project/Content/Leaf.rasset", sources.villain.View()));
    REQUIRE(index.Refresh(scene.files, AssetMount::Engine, "Leaf.rasset", ReadOptions()));
    CHECK(EntryOf(index, "/Game/Leaf") == nullptr && EntryOf(index, "/Engine/Leaf") != nullptr);
    REQUIRE(index.Refresh(scene.files, AssetMount::Game, "Leaf.rasset", ReadOptions()));
    REQUIRE(EntryOf(index, "/Game/Leaf") != nullptr);
    CHECK(EntryOf(index, "/Game/Leaf")->id == FixedId(VillainId));
    CHECK(MatchesRebuild(env, scene, index));

    // 한 마운트의 여러 이름 갱신은 다른 마운트의 파일 진단을 그대로 둔다.
    const uint8 junk[] = {1, 2, 3, 4};
    REQUIRE(
        scene.files.AddFile("Engine/Content/Junk.rasset", Span<const uint8>(junk, sizeof(junk))));
    REQUIRE(index.Refresh(scene.files, AssetMount::Engine, "Junk.rasset", ReadOptions()));
    REQUIRE(index.Diagnostics().Size() == 1);
    CHECK(index.Diagnostics()[0].mount == AssetMount::Engine);
    const StringView gameNames[] = {"Hero.rasset", "Junk.rasset"};
    AssetIndexRefreshPaths gamePaths;
    gamePaths.files = gameNames;
    gamePaths.mount = AssetMount::Game;
    REQUIRE(index.RefreshPaths(scene.files, gamePaths, ReadOptions()));
    CHECK(index.Diagnostics().Size() == 1 && index.Diagnostics()[0].mount == AssetMount::Engine);
    CHECK(MatchesRebuild(env, scene, index));
    scene.files.Remove("Engine/Content/Junk.rasset");
    REQUIRE(index.Refresh(scene.files, AssetMount::Engine, "Junk.rasset", ReadOptions()));
    CHECK(index.Diagnostics().IsEmpty());

    // RebuildMount는 그 마운트만 다시 검색한다.
    scene.files.Remove("Engine/Content/Leaf.rasset");
    scene.files.Remove("Project/Content/Leaf.rasset");
    REQUIRE(index.RebuildMount(scene.files, ReadOptions(), AssetMount::Engine));
    CHECK(EntryOf(index, "/Engine/Leaf") == nullptr && EntryOf(index, "/Game/Leaf") != nullptr);
    REQUIRE(index.RebuildMount(scene.files, ReadOptions(), AssetMount::Game));
    CHECK(MatchesRebuild(env, scene, index) && index.Count() == 2);

    // 엔진 전용 배치.
    ProjectLayout engineOnly(env.allocator);
    REQUIRE(engineOnly.Initialize(StringView(), EngineRoot));
    AssetIndex engineIndex(env.allocator, engineOnly);
    REQUIRE(engineIndex.Rebuild(scene.files, ReadOptions()));
    CHECK(engineIndex.Count() == 1 && engineIndex.At(0).mount == AssetMount::Engine);
    CHECK(engineIndex.Diagnostics().IsEmpty());
}

// 엔진 루트 감시와 RootLost(4.7절 4): `/Engine` 감시는 엔진 Content를 열고 이벤트 이름을 그
// 마운트로 읽는다. 엔진 루트 소실은 엔진 항목만 빼고 RootLost(마운트 Engine, 줄
// `Engine/Content/`) 하나를 두며 `/Game` 항목은 그대로다. MarkRootLost(Game)은 반대다.
TEST(AssetIndex_EngineRootWatchAndRootLost) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    MountScene scene(env, sources);
    REQUIRE(scene.ready);
    AssetIndex index(env.allocator, scene.layout);
    MountChangeSource source(env.allocator);
    ManualAssetClock clock(StartTicks);
    AssetIndexWatch watch(env.allocator, index, AssetMount::Engine, scene.files, ReadOptions(),
                          source, clock);
    REQUIRE(index.Rebuild(scene.files, ReadOptions()));
    REQUIRE(watch.Start());
    CHECK(source.isOpen && source.root.View() == scene.layout.ContentDirectory(AssetMount::Engine));
    CHECK(MatchesRebuild(env, scene, index));

    REQUIRE(scene.files.AddFile("Engine/Content/Villain.rasset", sources.villain.View()));
    REQUIRE(source.Push(DirectoryChangeKind::Added, DirectoryEntryKind::File, "Villain.rasset"));
    REQUIRE(watch.Pump());
    REQUIRE(EntryOf(index, "/Engine/Villain") != nullptr);
    CHECK(EntryOf(index, "/Game/Villain") == nullptr && MatchesRebuild(env, scene, index));

    REQUIRE(source.Push(DirectoryChangeKind::RootRemoved, DirectoryEntryKind::Directory, ""));
    REQUIRE(watch.Pump());
    CHECK(watch.IsRootLost() && index.Count() == 1 && EntryOf(index, "/Game/Hero") != nullptr);
    REQUIRE(index.Diagnostics().Size() == 1);
    const AssetIndexDiagnostic& lost = index.Diagnostics()[0];
    CHECK(lost.code == AssetDiagnosticCode::RootLost && lost.mount == AssetMount::Engine);
    StringBuilder<256> line(env.allocator);
    REQUIRE(AppendAssetIndexDiagnosticLine(line, scene.layout, lost));
    CHECK(line.View() == "RootLost: Engine/Content/: the content directory disappeared\n");

    // 프로젝트 루트 소실은 반대 마운트다.
    AssetIndex game(env.allocator, scene.layout);
    REQUIRE(game.Rebuild(scene.files, ReadOptions()));
    REQUIRE(game.MarkRootLost(AssetMount::Game));
    CHECK(game.Count() == 3 && EntryOf(game, "/Game/Hero") == nullptr);
    REQUIRE(game.Diagnostics().Size() == 1);
    CHECK(game.Diagnostics()[0].mount == AssetMount::Game);
}

// 캐시 키의 루트 칸(4.7절 4): 엔진 루트·프로젝트 루트·마운트 구성이 다르면 다른 키다(엔진을 옮기면
// 캐시 없음 — 다시 검색). 같은 배치는 같은 키다. 캐시 항목은 마운트를 가진다(같은 이름의 다른
// 마운트 항목은 찾지 않는다).
TEST(AssetIndexCache_EngineRootChangeRescans) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    MountScene scene(env, sources);
    REQUIRE(scene.ready);
    ProjectLayout same(env.allocator);
    ProjectLayout moved(env.allocator);
    ProjectLayout noEngine(env.allocator);
    ProjectLayout engineOnly(env.allocator);
    REQUIRE(same.Initialize(ProjectRoot, EngineRoot) &&
            moved.Initialize(ProjectRoot, OtherEngineRoot) &&
            noEngine.Initialize(ProjectRoot, StringView()) &&
            engineOnly.Initialize(StringView(), EngineRoot));
    const AssetIndexCacheKey key = MakeAssetIndexCacheKey(ReadOptions(), scene.layout);
    CHECK(MakeAssetIndexCacheKey(ReadOptions(), same) == key);
    CHECK(!(MakeAssetIndexCacheKey(ReadOptions(), moved) == key));
    CHECK(!(MakeAssetIndexCacheKey(ReadOptions(), noEngine) == key));
    CHECK(!(MakeAssetIndexCacheKey(ReadOptions(), engineOnly) == key));
    CHECK(!(MakeAssetIndexCacheKey(ReadOptions(), noEngine) ==
            MakeAssetIndexCacheKey(ReadOptions(), engineOnly)));

    AssetIndex index(env.allocator, scene.layout);
    REQUIRE(index.Rebuild(scene.files, ReadOptions()));
    Array<uint8> bytes(env.allocator);
    REQUIRE(EncodeAssetIndexCache(index, key, bytes));
    AssetIndexCache cache(env.allocator);
    auto accepted = cache.Parse(bytes.View(), key);
    REQUIRE(accepted && accepted.Value());
    REQUIRE(cache.Count() == 3);
    const AssetIndexEntry* base = EntryOf(index, "/Engine/Materials/Base");
    REQUIRE(base != nullptr);
    CHECK(cache.Find(AssetMount::Engine, "Materials/Base.rasset", base->fingerprint) != nullptr);
    CHECK(cache.Find(AssetMount::Game, "Materials/Base.rasset", base->fingerprint) == nullptr);
    // 캐시 순서는 (마운트, 이름)이다(Game 먼저).
    CHECK(cache.At(0).mount == AssetMount::Game && cache.At(2).mount == AssetMount::Engine);

    // 엔진을 옮긴 배치의 키로는 읽히지 않는다(캐시 없음 — 다시 검색).
    auto rejected = cache.Parse(bytes.View(), MakeAssetIndexCacheKey(ReadOptions(), moved));
    CHECK(rejected && !rejected.Value() && cache.Count() == 0);

    // 캐시를 쓴 다시 검색은 캐시 없는 검색과 같다.
    REQUIRE(cache.Parse(bytes.View(), key));
    AssetIndex cached(env.allocator, scene.layout);
    REQUIRE(cached.Rebuild(scene.files, ReadOptions(), &cache));
    CHECK(SameIndex(cached, index));
}

// `/Engine` 편집(4.7절 5 — EC1a가 경로 계산에 필요한 만큼): 연 엔진 패키지는 마운트 Engine이고
// 저장은 엔진 Content의 그 파일을 바꾼다(같은 상대 이름의 `/Game` 파일은 그대로). 새 `/Engine`
// 패키지의 첫 저장은 엔진 Content다. `/Game` 디렉터리 이동은 같은 상대 이름의 열린 엔진 패키지를
// 옮기거나 떼지 않는다. `/Game` ↔ `/Engine` 이동은 InvalidArgument다. 색인은 새 검색과 같다.
TEST(AssetService_EngineMountEditing) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    TempProject root("engine-mount-editing");
    REQUIRE(root.made);
    String engineRoot(env.allocator);
    REQUIRE(engineRoot.TryAppend(root.Root()));
    REQUIRE(engineRoot.TryAppend("/Engine"));
    ProjectLayout layout(env.allocator);
    REQUIRE(layout.Initialize(root.Root(), engineRoot.View()));
    MemoryFileSystem files(env.allocator, layout.Root());
    REQUIRE(files.Ready() && files.AddDirectory("Content") &&
            files.AddDirectory("Content/Materials") && files.AddDirectory("Engine") &&
            files.AddDirectory("Engine/Content") &&
            files.AddDirectory("Engine/Content/Materials") &&
            files.AddFile("Content/Materials/Hero.rasset", sources.hero.View()) &&
            files.AddFile("Content/Materials/Leaf.rasset", sources.villain.View()) &&
            files.AddFile("Content/Base.rasset", sources.base.View()) &&
            files.AddFile("Engine/Content/Materials/Leaf.rasset", sources.leaf.View()));
    AssetDatabaseLock lock;
    REQUIRE(lock.Acquire(layout, 0));
    AssetTypeHookTable hooks(env.allocator, env.types);
    AssetServiceConfig config;
    config.packages.types = &env.types;
    config.packages.files = &files;
    config.packages.hooks = &hooks;
    config.packages.read.engineVersion = TestEngineVersion;
    config.packages.registryContext = ContextId{0x454d4f554eull, 1};
    config.packages.registryOptions.names = &env.names;
    AssetService service(env.allocator, layout, config);
    REQUIRE(service.Initialize());
    const auto matches = [&]() noexcept {
        AssetIndex fresh(env.allocator, layout);
        return fresh.Rebuild(files, ReadOptions()) && SameIndex(fresh, service.Index());
    };

    // 열기·저장: 엔진 Content의 파일만 바뀐다.
    String out(env.allocator);
    REQUIRE(service.Info("/Engine/Materials/Leaf", AssetInfoOptions{}, out));
    const EditorPackageInfo* leaf = service.Packages().Find(FixedId(LeafId));
    REQUIRE(leaf != nullptr);
    CHECK(leaf->mount == AssetMount::Engine && leaf->fileName.View() == "Materials/Leaf.rasset");
    Array<reflection_text::TextAssignment> assignments(env.allocator);
    reflection_text::TextAssignment assignment;
    REQUIRE(reflection_text::MakeTextAssignment("value=17", 0, assignment));
    REQUIRE(assignments.TryPushBack(assignment));
    reflection_text::TextDiagnostics diagnostics(env.allocator);
    REQUIRE(service.Set(lock, "/Engine/Materials/Leaf", assignments.View(), false, diagnostics));
    const Span<const uint8> engineBytes = files.Bytes("Engine/Content/Materials/Leaf.rasset");
    CHECK(!(engineBytes.Size() == sources.leaf.Size() &&
            memcmp(engineBytes.Data(), sources.leaf.Data(), engineBytes.Size()) == 0));
    const Span<const uint8> gameBytes = files.Bytes("Content/Materials/Leaf.rasset");
    CHECK(gameBytes.Size() == sources.villain.Size() &&
          memcmp(gameBytes.Data(), sources.villain.Data(), gameBytes.Size()) == 0);
    CHECK(service.Packages().Find(FixedId(LeafId))->mount == AssetMount::Engine);
    CHECK(matches());

    // 새 `/Engine` 패키지의 첫 저장.
    auto fresh = ParseLogicalPath(env.allocator, "/Engine/Fresh");
    REQUIRE(fresh);
    REQUIRE(service.Packages().Create(fresh.Value(), IdOf<TestAsset>(), FixedId(0xe01)));
    CHECK(service.Packages().Find(FixedId(0xe01))->mount == AssetMount::Engine);
    EditorSaveOptions save;
    REQUIRE(service.Packages().Save(FixedId(0xe01), lock, save));
    CHECK(files.Has("Engine/Content/Fresh.rasset") && !files.Has("Content/Fresh.rasset"));
    const EditorPackageInfo* saved = service.Packages().Find(FixedId(0xe01));
    REQUIRE(saved != nullptr);
    CHECK(saved->mount == AssetMount::Engine && saved->fileName.View() == "Fresh.rasset" &&
          !saved->unsaved);
    CHECK(matches());

    // `/Game/Materials` 이동은 열린 `/Engine/Materials/Leaf`를 건드리지 않는다.
    AssetMoveResult result(env.allocator);
    Array<EditorWarning> warnings(env.allocator);
    REQUIRE(service.Info("/Game/Materials/Hero", AssetInfoOptions{}, out));
    REQUIRE(service.Move(lock, "/Game/Materials", "/Game/Mats", result, &warnings));
    CHECK(files.Has("Content/Mats/Hero.rasset") && files.Has("Content/Mats/Leaf.rasset") &&
          files.Has("Engine/Content/Materials/Leaf.rasset"));
    leaf = service.Packages().Find(FixedId(LeafId));
    REQUIRE(leaf != nullptr);
    CHECK(leaf->fileName.View() == "Materials/Leaf.rasset" && leaf->store->IsAttached());
    CHECK(service.Packages().Find(FixedId(HeroId))->fileName.View() == "Mats/Hero.rasset");
    CHECK(matches());

    // 마운트를 넘는 이동.
    AssetDiagnostic failure;
    auto crossed =
        service.Move(lock, "/Engine/Materials/Leaf", "/Game/Leaf2", result, &warnings, &failure);
    CHECK(!crossed && crossed.Error() == ErrorCode::InvalidArgument);
    auto back = service.Move(lock, "/Game/Base", "/Engine/Base", result, &warnings, &failure);
    CHECK(!back && back.Error() == ErrorCode::InvalidArgument);
    CHECK(files.Has("Content/Base.rasset") && !files.Has("Engine/Content/Base.rasset"));
    CHECK(matches());
}

} // namespace asset_mount_tests_file
