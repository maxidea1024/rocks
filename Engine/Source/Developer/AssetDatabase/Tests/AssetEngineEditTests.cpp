#include "../../../Runtime/AssetRuntime/Tests/AssetFixtureValues.h"
#include "AssetDatabaseTestSupport.h"
#include "AssetIndexCompare.h"
#include "EditorPackageSetTestSupport.h"

#include <AssetDatabase/AssetAliasTable.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/AssetSourceRoots.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetDatabase/TemporaryFiles.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/PackageReader.h>
#include <Core/Time/DateTime.h>
#include <string.h>

// `/Engine` 편집 규칙 시험이다(Docs/Design/AssetSystem 4.7절 5·6 "EC1b 구현 세부"):
// CrossMountReference(엔진 패키지가 `/Game`을 참조하면 저장 실패, 반대 방향은 정상), 엔진 패키지
// 삭제의 force, ID 수정 거부, 엔진 쓰기 잠금(다른 쪽이 쥐면 엔진 저장 Busy·`/Game` 저장은 됨), 엔진
// 임시 파일 정리(엔진 잠금을 못 잡으면 남김), 엔진 별칭 표(이동·풀기·prune 마운트·표 마운트 검증),
// `Engine` 원본 루트(내장·예약).
using namespace rocks;
namespace asset_engine_edit_tests_file {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using reflection_text::TextAssignment;
using reflection_text::TextDiagnostics;

namespace {

PackageReadOptions ReadOptions() noexcept {
    PackageReadOptions options;
    options.expectedKind = PackageKind::Editor;
    options.engineVersion = TestEngineVersion;
    return options;
}

Span<const uint8> BytesOf(StringView text) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
}

int64 StartTicks() noexcept {
    auto parsed = TryParseIso8601("2026-12-01T00:00:00Z");
    CHECK(parsed);
    return parsed ? parsed.Value().Ticks() : 0;
}

// 두 루트 편집 장면이다: 루트는 디스크 임시 디렉터리(잠금), 엔진 디렉터리는 그 아래 `Engine`,
// 파일은 루트에 놓인 메모리 파일 시스템. 프로젝트 Content에 Hero(Hard → Base, EditorOnly →
// Derived)·Derived, 엔진 Content에 Base·Leaf와 Villain(Hard → Hero — `/Game` 참조).
struct EngineEditScene {
    EngineEditScene(AssetEnv& env, Sources& sources, const char* tag) noexcept
        : root(tag), engineRoot(env.allocator), layout(env.allocator),
          files(env.allocator, Initialized(layout, root, engineRoot)),
          hooks(env.allocator, env.types), clock(StartTicks()) {
        ready = root.made && !layout.Root().IsEmpty() && files.Ready() &&
                files.AddDirectory("Content") && files.AddDirectory("Config") &&
                files.AddDirectory("Engine") && files.AddDirectory("Engine/Content") &&
                files.AddDirectory("Engine/Config") &&
                files.AddFile("Content/Hero.rasset", sources.hero.View()) &&
                files.AddFile("Content/Derived.rasset", sources.derived.View()) &&
                files.AddFile("Engine/Content/Base.rasset", sources.base.View()) &&
                files.AddFile("Engine/Content/Leaf.rasset", sources.leaf.View()) &&
                files.AddFile("Engine/Content/Villain.rasset", sources.villain.View()) &&
                static_cast<bool>(lock.Acquire(layout, 0));
    }

    static StringView Initialized(ProjectLayout& layout, const TempProject& project,
                                  String& engine) noexcept {
        if (!engine.TryAssign(project.Root()) || !engine.TryAppend("/Engine") ||
            !layout.Initialize(project.Root(), engine.View())) {
            return project.Root();
        }

        return layout.Root();
    }

    AssetServiceConfig Config(AssetEnv& env) noexcept {
        AssetServiceConfig config;
        config.packages.types = &env.types;
        config.packages.files = &files;
        config.packages.hooks = &hooks;
        config.packages.read.engineVersion = TestEngineVersion;
        config.packages.registryContext = ContextId{0x454e47454449ull, 1};
        config.packages.registryOptions.names = &env.names;
        config.packages.engineWriteWaitMilliseconds = 0;
        config.clock = &clock;
        return config;
    }

    bool Matches(AssetEnv& env, const AssetIndex& index) noexcept {
        AssetIndex fresh(env.allocator, layout);
        return fresh.Rebuild(files, ReadOptions()) && SameIndex(fresh, index);
    }

    TempProject root;
    String engineRoot;
    ProjectLayout layout;
    MemoryFileSystem files;
    AssetTypeHookTable hooks;
    ManualAssetClock clock;
    AssetDatabaseLock lock;
    bool ready = false;
};

bool SetValue(AssetEnv& env, AssetService& service, const AssetDatabaseLock& lock,
              StringView target, StringView text, AssetDiagnostic* failure) noexcept {
    Array<TextAssignment> assignments(env.allocator);
    TextAssignment assignment;
    TextDiagnostics diagnostics(env.allocator);
    return reflection_text::MakeTextAssignment(text, 0, assignment) &&
           assignments.TryPushBack(assignment) &&
           static_cast<bool>(
               service.Set(lock, target, assignments.View(), false, diagnostics, nullptr, failure));
}

// 임시 파일 이름("<이름>.rasset.<36자 소문자 guid>.tmp")이다.
constexpr StringView OrphanName = "Leaf.rasset.0123abcd-0000-4000-8000-0000000000aa.tmp";

} // namespace

// 편집 규칙(4.7절 5): `/Engine` 패키지가 `/Game` 객체를 참조하면 저장이 CrossMountReference(related
// = 대상 — 파일 그대로, 임시 파일 없음)이고, `/Game` 패키지가 `/Engine`을 참조하는 것은 정상이다.
// `/Engine` 삭제는 force가 없으면 ReferencedBy(InvalidArgument — related null)이고 force면 지운다.
// ID 수정은
// `/Engine` 경로를 거부한다(InvalidArgument). 색인은 새 검색과 같다.
TEST(AssetEdit_EngineMountRules) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    EngineEditScene scene(env, sources, "engine-edit-rules");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());

    AssetDiagnostic failure;
    CHECK(!SetValue(env, service, scene.lock, "/Engine/Villain", "value=3", &failure));
    CHECK(failure.code == AssetDiagnosticCode::CrossMountReference &&
          failure.error == ErrorCode::InvalidArgument && failure.related == FixedId(HeroId));
    // 교체 전에 실패했으므로 임시 파일이 남지 않는다.
    for (usize index = 0; index < scene.files.NodeCount(); ++index) {
        CHECK(!scene.files.NodeName(index).EndsWith(".tmp", StringComparison::CaseSensitive));
    }

    const Span<const uint8> villain = scene.files.Bytes("Engine/Content/Villain.rasset");
    CHECK(villain.Size() == sources.villain.Size() &&
          memcmp(villain.Data(), sources.villain.Data(), villain.Size()) == 0);
    CHECK(StringView(AssetDiagnosticName(AssetDiagnosticCode::CrossMountReference)) ==
          "CrossMountReference");

    // 반대 방향(Hero → Base)은 정상이다.
    CHECK(SetValue(env, service, scene.lock, "/Game/Hero", "value=4", nullptr));
    CHECK(scene.Matches(env, service.Index()));

    // 삭제는 force가 필요하다.
    AssetDeleteResult deleted(env.allocator);
    failure = AssetDiagnostic{};
    auto refused = service.Delete(scene.lock, "/Engine/Leaf", false, deleted, nullptr, &failure);
    CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument &&
          failure.code == AssetDiagnosticCode::ReferencedBy && failure.related.IsNull() &&
          scene.files.Has("Engine/Content/Leaf.rasset"));
    REQUIRE(service.Delete(scene.lock, "/Engine/Leaf", true, deleted));
    CHECK(!scene.files.Has("Engine/Content/Leaf.rasset") && scene.Matches(env, service.Index()));

    // ID 수정은 엔진 패키지를 바꾸지 않는다.
    AssetFixIdResult fixed(env.allocator);
    auto fix = service.FixDuplicateId(scene.lock, "/Engine/Base", fixed);
    CHECK(!fix && fix.Error() == ErrorCode::InvalidArgument);
}

// 엔진 콘텐츠 보호 집합(EditorPackageSetConfig::protectEngineContent — MaterialEditor 5.7절 ME1b4
// 세부 1): `/Engine`만 보호 마운트이고 `/Engine`에 만들기는 PermissionDenied(진단 None)다.
// `/Game` 패키지는 보호 없이 열리고 저장·복제된다(꺼진 집합은 다른 시험들 — 기본값).
TEST(AssetEdit_ProtectedSetRefusesEngineCreate) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    EngineEditScene scene(env, sources, "engine-edit-protect");
    REQUIRE(scene.ready);
    AssetServiceConfig config = scene.Config(env);
    config.packages.protectEngineContent = true;
    AssetService service(env.allocator, scene.layout, config);
    REQUIRE(service.Initialize());
    EditorPackageSet& set = service.Packages();
    CHECK(set.ProtectsMount(AssetMount::Engine));
    CHECK(!set.ProtectsMount(AssetMount::Game));

    auto enginePath = scene.layout.ParsePath("/Engine/Created");
    REQUIRE(enginePath);
    AssetDiagnostic failure;
    auto created = set.Create(enginePath.Value(), IdOf<TestAsset>(), AssetId{}, &failure);
    CHECK(!created && created.Error() == ErrorCode::PermissionDenied &&
          failure.code == AssetDiagnosticCode::None);
    CHECK(set.Count() == 0);

    String out(env.allocator);
    REQUIRE(service.Info("/Game/Hero", AssetInfoOptions{}, out));
    const EditorPackageInfo* hero = set.Find(FixedId(HeroId));
    REQUIRE(hero != nullptr);
    CHECK(!hero->writeProtected && !hero->readOnly);
    REQUIRE(set.MarkDirty(FixedId(HeroId)));
    REQUIRE(set.Save(FixedId(HeroId), scene.lock, EditorSaveOptions{}));
    AssetDuplicateResult result(env.allocator);
    REQUIRE(service.Duplicate(scene.lock, "/Game/Hero", "/Game/copies/Hero2", result));
}

// 엔진 쓰기 잠금(4.7절 5 "EC1b 구현 세부" 1·2): 다른 쪽이 엔진 잠금을 쥐면 `/Engine` 저장은
// Busy이고
// `/Game` 저장은 된다. 고아 임시 파일 정리는 엔진 잠금을 못 잡으면 엔진 임시 파일을 남기고(`/Game`
// 것은 지운다), 잡을 수 있으면 지운다. 엔진 전용 배치는 주 잠금이 엔진 잠금이다(IsHeldForEngine).
TEST(AssetLock_EngineWriteLockAndTempCleanup) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    EngineEditScene scene(env, sources, "engine-edit-lock");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    AssetDatabaseLock other;
    REQUIRE(other.AcquireEngine(scene.layout, 0));
    CHECK(other.IsHeldForEngine(scene.layout) && !other.IsHeldFor(scene.layout));
    AssetDiagnostic failure;
    CHECK(!SetValue(env, service, scene.lock, "/Engine/Leaf", "value=5", &failure));
    CHECK(failure.error == ErrorCode::Busy);
    CHECK(SetValue(env, service, scene.lock, "/Game/Hero", "value=6", nullptr));
    AssetMoveResult moved(env.allocator);
    auto busyMove = service.Move(scene.lock, "/Engine/Base", "/Engine/Moved/Base", moved);
    CHECK(!busyMove && busyMove.Error() == ErrorCode::Busy &&
          scene.files.Has("Engine/Content/Base.rasset"));
    AssetDeleteResult deleted(env.allocator);
    auto busyDelete = service.Delete(scene.lock, "/Engine/Base", true, deleted);
    CHECK(!busyDelete && busyDelete.Error() == ErrorCode::Busy &&
          scene.files.Has("Engine/Content/Base.rasset"));

    REQUIRE(scene.files.AddFile("Content/Hero.rasset.0123abcd-0000-4000-8000-0000000000bb.tmp",
                                sources.leaf.View()));
    String engineOrphan(env.allocator);
    REQUIRE(engineOrphan.TryAssign("Engine/Content/") && engineOrphan.TryAppend(OrphanName));
    REQUIRE(scene.files.AddFile(engineOrphan.View(), sources.leaf.View()));
    usize removed = 0;
    Array<TemporaryFileFailure> failures(env.allocator);
    REQUIRE(DeleteTemporaryOrphans(scene.files, scene.layout, scene.lock, removed, failures));
    CHECK(removed == 1 && scene.files.Has(engineOrphan.View()) && failures.IsEmpty());
    other.Release();
    REQUIRE(DeleteTemporaryOrphans(scene.files, scene.layout, scene.lock, removed, failures));
    CHECK(removed == 2 && !scene.files.Has(engineOrphan.View()));
    CHECK(SetValue(env, service, scene.lock, "/Engine/Leaf", "value=7", nullptr));
    CHECK(scene.Matches(env, service.Index()));

    // 엔진 전용 배치: 주 잠금이 엔진 잠금이고 정리가 엔진 Content를 본다.
    scene.lock.Release();
    ProjectLayout engineOnly(env.allocator);
    REQUIRE(engineOnly.Initialize(StringView(), scene.engineRoot.View()));
    AssetDatabaseLock engineLock;
    REQUIRE(engineLock.Acquire(engineOnly, 0));
    CHECK(engineLock.IsHeldFor(engineOnly) && engineLock.IsHeldForEngine(engineOnly));
    REQUIRE(scene.files.AddFile(engineOrphan.View(), sources.leaf.View()));
    REQUIRE(DeleteTemporaryOrphans(scene.files, engineOnly, engineLock, removed, failures));
    CHECK(removed == 3 && !scene.files.Has(engineOrphan.View()));

    // 엔진 전용 배치의 서비스는 주 잠금으로 `/Engine`을 쓴다(같은 잠금 파일을 두 번 잡지 않는다).
    AssetServiceConfig config = scene.Config(env);
    AssetService engineService(env.allocator, engineOnly, config);
    REQUIRE(engineService.Initialize());
    CHECK(SetValue(env, engineService, engineLock, "/Engine/Leaf", "value=8", nullptr));
    AssetMoveResult engineMoved(env.allocator);
    REQUIRE(engineService.Move(engineLock, "/Engine/Leaf", "/Engine/Moved/Leaf", engineMoved));
    CHECK(engineMoved.aliases == 1 && scene.files.Has("Engine/Config/AssetAliases.json"));
}

// 엔진 별칭 표(4.7절 5 "EC1b 구현 세부" 3): `/Engine` 이동의 별칭은 엔진 Config 표에
// 들어가고(프로젝트 표는 그대로) 옛 경로로 풀린다. 기본 prune은 프로젝트 표만 보고 `/Engine` 만료
// 항목을 남긴다. 엔진 prune은 만료 항목을 지운다. 표는 자기 마운트 경로만 받는다(엔진 표의 `/Game`
// 경로는 CorruptAliasTable, 쓰기는 InvalidPath).
TEST(AssetAlias_EngineTableAndPrune) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    EngineEditScene scene(env, sources, "engine-edit-alias");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    AssetMoveResult moved(env.allocator);
    REQUIRE(service.Move(scene.lock, "/Engine/Leaf", "/Engine/Moved/Leaf", moved));
    CHECK(moved.aliases == 1 && scene.files.Has("Engine/Config/AssetAliases.json") &&
          !scene.files.Has("Config/AssetAliases.json"));
    auto engineTable = service.Aliases(AssetMount::Engine);
    auto gameTable = service.Aliases(AssetMount::Game);
    REQUIRE(engineTable && gameTable);
    CHECK(engineTable.Value()->Count() == 1 && gameTable.Value()->Count() == 0 &&
          engineTable.Value()->Mount() == AssetMount::Engine);
    String out(env.allocator);
    Array<EditorWarning> warnings(env.allocator);
    REQUIRE(service.Info("/Engine/Leaf", AssetInfoOptions{}, out, &warnings));
    CHECK(warnings.Size() == 1 && warnings[0].kind == EditorWarningKind::AliasResolved);

    // 만료 뒤: 기본 prune은 엔진 표를 건드리지 않는다.
    scene.clock.Advance(static_cast<int64>(AssetAliasDefaultDays + 1) * AssetClockTicksPerSecond *
                        60 * 60 * 24);
    AssetAliasPruneReport report(env.allocator);
    REQUIRE(service.AliasPrune(scene.lock, report));
    CHECK(report.removed == 0 && engineTable.Value()->Count() == 1);
    // 엔진 Config 텍스트가 옛 `/Engine` 경로를 쓰면(대소문자 무시) 남는다(4.7절 "EC1b 구현 세부"
    // 8).
    REQUIRE(scene.files.AddFile("Engine/Config/Engine.ini",
                                BytesOf("[Startup]\nMap=\"/ENGINE/leaf\"\n")));
    AssetAliasPruneReport inUse(env.allocator);
    REQUIRE(service.AliasPrune(scene.lock, inUse, nullptr, AssetMount::Engine));
    CHECK(inUse.removed == 0 && inUse.inUse == 1 && inUse.uses.Size() == 1 &&
          inUse.uses[0].file.View() == "Engine/Config/Engine.ini" && inUse.uses[0].line == 2 &&
          engineTable.Value()->Count() == 1);
    scene.files.Remove("Engine/Config/Engine.ini");
    AssetAliasPruneReport engineReport(env.allocator);
    REQUIRE(service.AliasPrune(scene.lock, engineReport, nullptr, AssetMount::Engine));
    CHECK(engineReport.removed == 1 && engineTable.Value()->Count() == 0);

    // 표 마운트 검증.
    scene.files.Remove("Engine/Config/AssetAliases.json");
    REQUIRE(scene.files.AddFile(
        "Engine/Config/AssetAliases.json",
        BytesOf("{\"version\": 1, \"aliases\": [{\"path\": \"/Game/Old\", \"asset\": "
                "\"00000000-0000-0000-0000-000000000b01\", \"created\": "
                "\"2026-12-01T00:00:00Z\", \"days\": 90}]}")));
    AssetAliasTable table(env.allocator, scene.layout, MaxAssetAliases, AssetMount::Engine);
    AssetDiagnostic corrupt;
    CHECK(!table.Load(scene.files, &corrupt) &&
          corrupt.code == AssetDiagnosticCode::CorruptAliasTable &&
          corrupt.section == static_cast<uint32>(AssetAliasField::Path));
    scene.files.Remove("Engine/Config/AssetAliases.json");
    REQUIRE(table.Load(scene.files));
    const AssetAliasInput wrongMount{"/Game/Old", FixedId(LeafId)};
    bool notDurable = false;
    AssetDiagnostic rejected;
    // 엔진 표 쓰기는 엔진 잠금이 있어야 한다(프로젝트 잠금만이면 InvalidArgument).
    const AssetAliasInput valid{"/Engine/Old", FixedId(LeafId)};
    auto unlocked = table.Write(scene.files, scene.lock, {}, Span<const AssetAliasInput>(&valid, 1),
                                notDurable, &rejected);
    CHECK(!unlocked && unlocked.Error() == ErrorCode::InvalidArgument);
    AssetDatabaseLock engineLock;
    REQUIRE(engineLock.AcquireEngine(scene.layout, 0));
    table.SetEngineLock(&engineLock);
    auto written = table.Write(scene.files, scene.lock, {},
                               Span<const AssetAliasInput>(&wrongMount, 1), notDurable, &rejected);
    CHECK(!written && rejected.code == AssetDiagnosticCode::InvalidPath);
    engineLock.Release();

    // `/Game`이 없는 배치(엔진 전용)의 프로젝트 표는 빈 표이고 쓰지 못한다.
    ProjectLayout engineOnly(env.allocator);
    REQUIRE(engineOnly.Initialize(StringView(), scene.engineRoot.View()));
    AssetAliasTable gameOnly(env.allocator, engineOnly);
    REQUIRE(gameOnly.Load(scene.files));
    CHECK(gameOnly.Count() == 0);
}

// `Engine` 원본 루트(4.7절 6): 엔진 디렉터리가 있는 배치는 내장 `Engine` 루트를 더하고 그 아래
// 원본은 `Engine` 기록 위치다. 표가 `Engine`(대소문자 무시)을 정의하면
// InvalidSource(InvalidArgument, detail = 항목 번호 + 1)다. 엔진 없는 배치에는 `Engine` 루트가
// 없다.
TEST(AssetSources_EngineRootReserved) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    EngineEditScene scene(env, sources, "engine-edit-sources");
    REQUIRE(scene.ready);
    AssetSourceRoots roots(env.allocator, scene.layout);
    REQUIRE(roots.Load(scene.files));
    REQUIRE(roots.Roots().Size() == 2);
    CHECK(roots.Roots()[0].name.View() == EngineSourceRootName &&
          roots.Roots()[1].name.View() == ProjectSourceRootName);
    String source(env.allocator);
    REQUIRE(source.TryAssign(scene.layout.EngineDirectory()) &&
            source.TryAppend("/SourceArt/Base.png"));
    AssetSourceLocation location(env.allocator);
    REQUIRE(roots.Locate(source.View(), location));
    CHECK(location.root.View() == EngineSourceRootName &&
          location.relative.View() == "SourceArt/Base.png");

    REQUIRE(scene.files.AddFile("Config/AssetSources.json5",
                                BytesOf("{\"roots\": {\"Art\": \"Art\", \"engine\": \"X\"}}")));
    AssetDiagnostic failure;
    auto reserved = roots.Load(scene.files, &failure);
    CHECK(!reserved && reserved.Error() == ErrorCode::InvalidArgument &&
          failure.code == AssetDiagnosticCode::InvalidSource && failure.detail == 2);

    // 겹침(4.7절 "EC1b 구현 세부" 8): 엔진 디렉터리와 같거나 그 아래인 항목은 거부한다(대소문자
    // 무시), 이름만 비슷한 형제 디렉터리는 받는다.
    const char* const overlapping[] = {
        "{\"roots\": {\"Art\": \"Art\", \"Core\": \"ENGINE\"}}",
        "{\"roots\": {\"Art\": \"Art\", \"Core\": \"Engine/SourceArt\"}}",
    };
    for (const char* text : overlapping) {
        scene.files.Remove("Config/AssetSources.json5");
        REQUIRE(scene.files.AddFile("Config/AssetSources.json5", BytesOf(text)));
        AssetDiagnostic overlap;
        auto rejected = roots.Load(scene.files, &overlap);
        CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument &&
              overlap.code == AssetDiagnosticCode::InvalidSource && overlap.detail == 2);
    }

    scene.files.Remove("Config/AssetSources.json5");
    REQUIRE(scene.files.AddFile("Config/AssetSources.json5",
                                BytesOf("// JSON5\n{ roots: { Sibling: 'EngineArt', }, }")));
    REQUIRE(roots.Load(scene.files)); // 사람이 고치는 파일이라 JSON5로 읽는다(Config 4.1절)
    CHECK(roots.Roots().Size() == 3);

    // 엔진 안 프로젝트의 기본 Project 루트: 그 아래 원본도 `Engine` 루트다.
    String inner(env.allocator);
    REQUIRE(inner.TryAssign(scene.layout.EngineDirectory()) && inner.TryAppend("/Inner"));
    ProjectLayout nested(env.allocator);
    REQUIRE(nested.Initialize(inner.View(), scene.layout.EngineDirectory()));
    AssetSourceRoots nestedRoots(env.allocator, nested);
    REQUIRE(nestedRoots.Load(scene.files));
    String nestedSource(env.allocator);
    REQUIRE(nestedSource.TryAssign(inner.View()) && nestedSource.TryAppend("/Art/Leaf.png"));
    AssetSourceLocation nestedLocation(env.allocator);
    REQUIRE(nestedRoots.Locate(nestedSource.View(), nestedLocation));
    CHECK(nestedLocation.root.View() == EngineSourceRootName &&
          nestedLocation.relative.View() == "Inner/Art/Leaf.png");

    ProjectLayout plain(env.allocator);
    REQUIRE(plain.Initialize(scene.root.Root(), StringView()));
    AssetSourceRoots plainRoots(env.allocator, plain);
    scene.files.Remove("Config/AssetSources.json5");
    REQUIRE(plainRoots.Load(scene.files));
    CHECK(plainRoots.Roots().Size() == 1 &&
          plainRoots.Roots()[0].name.View() == ProjectSourceRootName);
}

// id 지정 asset-new의 `/Engine`(Docs/Design/AssetSystem 7.1절 27 A2l — 엔진 콘텐츠를 같은 id로
// 다시 만드는 쓸모, Terrain TNR16): 하위 폴더까지 만들어 저장하고 파일 헤더·색인 경로가 지정 id다.
// 엔진 에셋의 id는 마운트가 달라도 점유이고, 지운 뒤에는 같은 id로 다시 만든다.
TEST(AssetEdit_EngineNewFixedId) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    EngineEditScene scene(env, sources, "engine-new-fixed-id");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    TextDiagnostics diagnostics(env.allocator);
    const AssetId hole = FixedId(0xA2F7);
    auto made = service.New(scene.lock, "TestAsset", "/Engine/Terrain/HoleLayer", hole, {},
                            diagnostics, nullptr, nullptr);
    REQUIRE(made);
    CHECK(made.Value() == hole);
    auto file = ReadPackage(
        env.allocator, scene.files.Bytes("Engine/Content/Terrain/HoleLayer.rasset"), ReadOptions());
    REQUIRE(file);
    CHECK(file.Value().header.assetId == hole);
    auto entry = service.Index().FindById(hole);
    REQUIRE(entry);
    CHECK(entry.Value()->path.View() == "/Engine/Terrain/HoleLayer" &&
          scene.Matches(env, service.Index()));

    // 다른 마운트에서도 점유다(`/Game` 경로에 엔진 Leaf의 id).
    const AssetId leaf = FixedId(LeafId);
    AssetDiagnostic failure;
    CHECK(!service.New(scene.lock, "TestAsset", "/Game/Other", leaf, {}, diagnostics, nullptr,
                       &failure) &&
          failure.code == AssetDiagnosticCode::DuplicateAssetId && failure.related == leaf &&
          !scene.files.Has("Content/Other.rasset"));

    // 지운 뒤 같은 경로·같은 id로 다시 만든다(패키지 형식 판을 올린 뒤의 흐름).
    REQUIRE(service.Packages().Close(hole));
    AssetDeleteResult deleted(env.allocator);
    REQUIRE(service.Delete(scene.lock, "/Engine/Terrain/HoleLayer", true, deleted));
    auto again = service.New(scene.lock, "TestAsset", "/Engine/Terrain/HoleLayer", hole, {},
                             diagnostics, nullptr, nullptr);
    REQUIRE(again);
    CHECK(again.Value() == hole && scene.Matches(env, service.Index()));
}

} // namespace asset_engine_edit_tests_file
