#include "PluginMountTestSupport.h"

#include <AssetDatabase/AssetAliasTable.h>
#include <AssetDatabase/AssetSourceRoots.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>

// 플러그인 콘텐츠의 편집 시험이다(Docs/Design/AssetSystem 4.8절 4·5·7): 저장의 참조 방향, 프로젝트
// 마운트 사이의 이동, 마운트마다의 별칭 표, 소유자마다의 쓰기 규칙, 플러그인 원본 루트.
using namespace rocks;
namespace plugin_mount_edit_tests_file {

using namespace rocks::plugin_mount_test;

namespace {

// 별칭 하나가 만료될 만큼의 시간이다.
constexpr int64 AliasLifetimeTicks =
    static_cast<int64>(AssetAliasDefaultDays + 1) * AssetClockTicksPerSecond * 60 * 60 * 24;

// 충돌 목록에 (referencer, target) 짝이 있는지다.
bool HasConflict(const AssetMoveResult& result, StringView referencer, StringView target) noexcept {
    for (const AssetMoveConflict& conflict : result.conflicts) {
        if (conflict.referencerPath.View() == referencer && conflict.targetPath.View() == target) {
            return true;
        }
    }

    return false;
}

} // namespace

// 저장의 참조 방향(4.8절 5)은 모든 칸에서 ProjectLayout::CanReference와 같다: Hero(Hard → Base)를
// from에, Base를 to에 두고 Hero를 저장한다. 금지면 CrossMountReference(related = Base)이고 파일은
// 그대로다. EditorOnly 의존(Derived)은 같은 마운트에 둔다.
TEST(AssetReference_MountRules) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    for (usize from = 0; from < SceneMountCount; ++from) {
        for (usize to = 0; to < SceneMountCount; ++to) {
            PluginEditScene scene(env, "plugin-reference");
            REQUIRE(scene.ready);
            const StringView fromName = scene.layout.MountName(AssetMountAt(from));
            const StringView toName = scene.layout.MountName(AssetMountAt(to));
            auto hero = TryFormat(env.allocator, "{}/Hero", fromName);
            auto derived = TryFormat(env.allocator, "{}/Derived", fromName);
            auto base = TryFormat(env.allocator, "{}/Base", toName);
            REQUIRE(hero && derived && base);
            REQUIRE(scene.Put(hero.Value().View(), sources.hero));
            REQUIRE(scene.Put(derived.Value().View(), sources.derived));
            REQUIRE(scene.Put(base.Value().View(), sources.base));
            AssetService service(env.allocator, scene.layout, scene.Config(env));
            REQUIRE(service.Initialize());
            AssetDiagnostic failure;
            const bool saved =
                SetValue(env, service, scene.lock, hero.Value().View(), "value=4", &failure);
            const bool allowed = scene.layout.CanReference(AssetMountAt(from), AssetMountAt(to));
            if (saved != allowed) {
                printf("  %s -> %s: saved %d\n", hero.Value().CStr(), base.Value().CStr(), saved);
            }

            CHECK(saved == allowed);
            CHECK(allowed || (failure.code == AssetDiagnosticCode::CrossMountReference &&
                              failure.error == ErrorCode::InvalidArgument &&
                              failure.related == FixedId(BaseId)));
            CHECK(!HasTemporary(scene.files) && scene.Matches(env, service.Index()));
        }
    }

    // EditorOnly 의존도 본다(UE와 다르다): `/Game`의 Hero가 게임 기능의 Derived를 에디터 전용으로
    // 참조한다.
    PluginEditScene scene(env, "plugin-reference-editor");
    REQUIRE(scene.ready);
    REQUIRE(scene.Put("/Game/Hero", sources.hero));
    REQUIRE(scene.Put("/Game/Base", sources.base));
    REQUIRE(scene.Put("/Fishing/Derived", sources.derived));
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    AssetDiagnostic failure;
    CHECK(!SetValue(env, service, scene.lock, "/Game/Hero", "value=4", &failure));
    CHECK(failure.code == AssetDiagnosticCode::CrossMountReference &&
          failure.related == FixedId(DerivedId));
}

// 프로젝트 소유 마운트 사이의 이동(4.8절 7): 옮긴 뒤의 참조 방향이 모두 되면 옮기고 별칭은 옛
// 마운트의 표에 남는다. 하나라도 어기면 아무것도 옮기지 않고 그 짝을 모두 알린다(옮길 것이 참조하는
// 쪽·옮길 것을 참조하는 쪽). 함께 옮기는 에셋끼리의 참조는 된다. 엔진 소유 마운트가 끼면 거부한다.
TEST(AssetEdit_MoveAcrossProjectMounts) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    PluginEditScene scene(env, "plugin-move");
    REQUIRE(scene.ready);
    // Hero → Base(Hard)·Derived(EditorOnly), Villain → Hero.
    REQUIRE(scene.Put("/Game/Set/Hero", sources.hero));
    REQUIRE(scene.Put("/Game/Set/Base", sources.base));
    REQUIRE(scene.Put("/Game/Set/Derived", sources.derived));
    REQUIRE(scene.Put("/Game/Villain", sources.villain));
    REQUIRE(scene.Put("/Game/Leaf", sources.leaf));
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    AssetMoveResult moved(env.allocator);
    AssetDiagnostic failure;

    // 아무도 참조하지 않는 에셋은 게임 기능으로 옮긴다.
    REQUIRE(service.Move(scene.lock, "/Game/Leaf", "/Fishing/Rods/Leaf", moved));
    CHECK(moved.packages == 1 && moved.aliases == 1 && moved.conflicts.IsEmpty());
    CHECK(scene.Has("/Fishing/Rods/Leaf") && !scene.Has("/Game/Leaf") &&
          scene.files.Has("Config/AssetAliases.json") &&
          !scene.files.Has("Plugins/Fishing/Config/AssetAliases.json"));
    CHECK(scene.Matches(env, service.Index()));
    // 옛 경로는 별칭으로 풀린다.
    String info(env.allocator);
    Array<EditorWarning> warnings(env.allocator);
    REQUIRE(service.Info("/Game/Leaf", AssetInfoOptions{}, info, &warnings));
    CHECK(warnings.Size() == 1 && warnings[0].kind == EditorWarningKind::AliasResolved);

    // 되돌아오면 별칭을 지운다(새 경로의 표는 `/Game`, 옛 경로의 표는 Fishing이다).
    REQUIRE(service.Move(scene.lock, "/Fishing/Rods/Leaf", "/Game/Leaf", moved));
    CHECK(moved.aliases == 1 && scene.files.Has("Plugins/Fishing/Config/AssetAliases.json"));
    auto game = service.Aliases(AssetMount::Game);
    auto fishing = service.Aliases(FishingMount);
    REQUIRE(game && fishing);
    CHECK(game.Value()->Count() == 0 && fishing.Value()->Count() == 1);
    CHECK(scene.Matches(env, service.Index()));

    // `/Game`의 Villain이 참조하는 Hero는 게임 기능으로 못 간다. Hero가 참조하는 것은 되므로 짝은
    // 하나다.
    auto held =
        service.Move(scene.lock, "/Game/Set/Hero", "/Fishing/Hero", moved, nullptr, &failure);
    CHECK(!held && held.Error() == ErrorCode::InvalidArgument &&
          failure.code == AssetDiagnosticCode::CrossMountReference);
    CHECK(moved.conflicts.Size() == 1 && HasConflict(moved, "/Game/Villain", "/Game/Set/Hero"));
    CHECK(scene.Has("/Game/Set/Hero") && !scene.Has("/Fishing/Hero") &&
          scene.Matches(env, service.Index()));

    // 폴더 이동은 함께 옮기는 것끼리의 참조를 어긴 것으로 보지 않는다 — 남는 것은 밖의
    // Villain뿐이다.
    CHECK(!service.Move(scene.lock, "/Game/Set", "/Fishing/Set", moved, nullptr, &failure));
    CHECK(moved.conflicts.Size() == 1 && HasConflict(moved, "/Game/Villain", "/Game/Set/Hero") &&
          scene.Has("/Game/Set/Base"));
    // 게임 기능이 아닌 플러그인으로는 옮긴다.
    REQUIRE(service.Move(scene.lock, "/Game/Set", "/Racing/Set", moved));
    CHECK(moved.packages == 3 && moved.aliases == 3 && scene.Has("/Racing/Set/Hero") &&
          scene.Has("/Racing/Set/Base") && scene.Has("/Racing/Set/Derived"));
    CHECK(scene.Matches(env, service.Index()));

    // 플러그인 사이: Racing은 Fishing을 볼 수 없으므로(기술자에 없다) Hero만 두고 Base를 옮기지
    // 못한다. Villain은 Base를 참조하지 않아 짝은 하나다.
    CHECK(!service.Move(scene.lock, "/Racing/Set/Base", "/Fishing/Base", moved, nullptr, &failure));
    CHECK(moved.conflicts.Size() == 1 &&
          HasConflict(moved, "/Racing/Set/Hero", "/Racing/Set/Base"));
    // 옮길 것이 참조하는 쪽도 본다: Villain을 먼저 Fishing으로 옮기면(Fishing은 Racing을 본다)
    // 된다. 그 Villain을 `/Game`으로 되옮기는 것도 되지만, Hero를 Fishing으로 옮긴 뒤에는 안 된다.
    REQUIRE(service.Move(scene.lock, "/Game/Villain", "/Fishing/Villain", moved));
    REQUIRE(service.Move(scene.lock, "/Racing/Set/Hero", "/Fishing/Hero", moved));
    CHECK(scene.Matches(env, service.Index()));
    CHECK(!service.Move(scene.lock, "/Fishing/Villain", "/Game/Villain", moved, nullptr, &failure));
    CHECK(moved.conflicts.Size() == 1 && HasConflict(moved, "/Fishing/Villain", "/Fishing/Hero"));

    // 엔진 소유 마운트가 끼면 참조와 관계없이 거부한다(짝은 없다).
    const StringView crossings[][2] = {{"/Game/Leaf", "/Water/Leaf"},
                                       {"/Game/Leaf", "/Engine/Leaf"},
                                       {"/Fishing/Hero", "/Water/Hero"}};
    for (const auto& crossing : crossings) {
        auto refused = service.Move(scene.lock, crossing[0], crossing[1], moved, nullptr, &failure);
        CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument &&
              moved.conflicts.IsEmpty() && scene.Has(crossing[0]));
    }

    CHECK(scene.Matches(env, service.Index()));
}

// 여러 에셋을 하나씩 옮길 때(4.8절 7) 함께 옮기는 에셋은 도착한 마운트로 본다 — 순서와 관계없다.
// 도착 마운트가 다르면 그 방향을 본다. 같은 id 파일이 둘이면 넘기지 못한다.
TEST(AssetEdit_MoveTogetherAcrossMounts) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    PluginEditScene scene(env, "plugin-move-together");
    REQUIRE(scene.ready);
    REQUIRE(scene.Put("/Game/Hero", sources.hero));
    REQUIRE(scene.Put("/Game/Base", sources.base));
    REQUIRE(scene.Put("/Game/Derived", sources.derived));
    REQUIRE(scene.Put("/Game/Villain", sources.villain));
    // 원래 마운트에 도착할 상대 경로와 같은 이름이 있다. 옮긴 항목이 그것과 섞이지 않아야 한다.
    REQUIRE(scene.Put("/Game/Set/Hero", sources.leaf));
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    AssetMoveResult moved(env.allocator);
    AssetDiagnostic failure;

    // Villain이 Hero를 참조한다. Villain이 `/Game`에 남거나 `/Game`으로 가면 Hero만 못 간다.
    const AssetMovePeer stays[] = {{FixedId(VillainId), AssetMount::Game}};
    CHECK(!service.Move(scene.lock, "/Game/Hero", "/Fishing/Set/Hero", moved, nullptr, &failure,
                        stays));
    CHECK(failure.code == AssetDiagnosticCode::CrossMountReference && moved.conflicts.Size() == 1);
    const AssetMovePeer together[] = {{FixedId(VillainId), FishingMount},
                                      {FixedId(HeroId), FishingMount}};
    REQUIRE(service.Move(scene.lock, "/Game/Hero", "/Fishing/Set/Hero", moved, nullptr, &failure,
                         together));
    CHECK(scene.Matches(env, service.Index()));
    REQUIRE(service.Move(scene.lock, "/Game/Villain", "/Fishing/Set/Villain", moved, nullptr,
                         &failure, together));
    CHECK(scene.Has("/Fishing/Set/Hero") && scene.Has("/Fishing/Set/Villain") &&
          scene.Has("/Game/Set/Hero") && service.Index().Diagnostics().IsEmpty() &&
          scene.Matches(env, service.Index()));

    // 같은 id 파일이 둘이면 어느 쪽의 참조를 볼지 정할 수 없다.
    REQUIRE(scene.Put("/Racing/Copy", sources.leaf));
    AssetService duplicated(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(duplicated.Initialize());
    auto refused =
        duplicated.Move(scene.lock, "/Racing/Copy", "/Fishing/Copy", moved, nullptr, &failure);
    CHECK(!refused && refused.Error() == ErrorCode::AlreadyExists &&
          failure.code == AssetDiagnosticCode::DuplicateAssetId &&
          failure.asset == FixedId(LeafId) && scene.Has("/Racing/Copy"));
    // 한 마운트 안에서는 옮긴다.
    REQUIRE(duplicated.Move(scene.lock, "/Racing/Copy", "/Racing/Copy2", moved));
}

// 별칭 표(4.8절 7): 플러그인의 표는 `<플러그인>/Config/AssetAliases.json`이고 왼쪽 경로는 그
// 마운트의 것이어야 한다. prune은 고른 마운트의 표만 보고, 쓰임 검색은 같은 소유자의 모든 Config를
// 본다(파일 이름은 마운트의 표시 폴더로 시작한다).
TEST(AssetAlias_PluginTables) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    PluginEditScene scene(env, "plugin-alias");
    REQUIRE(scene.ready);
    REQUIRE(scene.Put("/Fishing/Leaf", sources.leaf));
    REQUIRE(scene.Put("/Water/Base", sources.base));
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    AssetMoveResult moved(env.allocator);
    REQUIRE(service.Move(scene.lock, "/Fishing/Leaf", "/Fishing/Rods/Leaf", moved));
    REQUIRE(service.Move(scene.lock, "/Water/Base", "/Water/Waves/Base", moved));
    CHECK(scene.files.Has("Plugins/Fishing/Config/AssetAliases.json") &&
          scene.files.Has("Engine/Plugins/Water/Config/AssetAliases.json") &&
          !scene.files.Has("Config/AssetAliases.json") &&
          !scene.files.Has("Engine/Config/AssetAliases.json"));
    auto fishing = service.Aliases(FishingMount);
    auto water = service.Aliases(WaterMount);
    REQUIRE(fishing && water);
    CHECK(fishing.Value()->Count() == 1 && fishing.Value()->Mount() == FishingMount &&
          water.Value()->Count() == 1);
    CHECK(service.Aliases(AssetMount::None).Error() == ErrorCode::InvalidArgument);

    scene.clock.Advance(AliasLifetimeTicks);
    // 기본 prune은 `/Game` 표만 본다.
    AssetAliasPruneReport report(env.allocator);
    REQUIRE(service.AliasPrune(scene.lock, report));
    CHECK(report.removed == 0 && fishing.Value()->Count() == 1 && water.Value()->Count() == 1);
    // 프로젝트 Config와 다른 프로젝트 플러그인의 Config가 옛 경로를 쓴다. 엔진 Config의 것은
    // 소유자가 달라 보지 않는다.
    REQUIRE(scene.files.AddFile("Config/Game.ini", TextBytes("Rod=/fishing/leaf\n")));
    REQUIRE(scene.files.AddDirectory("Plugins/Racing/Config"));
    REQUIRE(scene.files.AddFile("Plugins/Racing/Config/Race.ini",
                                TextBytes("[Race]\nRod=\"/Fishing/Leaf\"\n")));
    REQUIRE(scene.files.AddFile("Engine/Config/Engine.ini", TextBytes("Rod=/Fishing/Leaf\n")));
    REQUIRE(service.AliasPrune(scene.lock, report, nullptr, FishingMount));
    CHECK(report.removed == 0 && report.inUse == 1 && report.uses.Size() == 2);
    bool gameUse = false;
    bool racingUse = false;
    for (const AssetAliasUse& use : report.uses) {
        CHECK(use.alias.View() == "/Fishing/Leaf");
        gameUse = gameUse || (use.file.View() == "Config/Game.ini" && use.line == 1);
        racingUse =
            racingUse || (use.file.View() == "Plugins/Racing/Config/Race.ini" && use.line == 2);
    }

    CHECK(gameUse && racingUse);
    scene.files.Remove("Config/Game.ini");
    scene.files.Remove("Plugins/Racing/Config/Race.ini");
    REQUIRE(service.AliasPrune(scene.lock, report, nullptr, FishingMount));
    CHECK(report.removed == 1 && fishing.Value()->Count() == 0 && water.Value()->Count() == 1);
    REQUIRE(service.AliasPrune(scene.lock, report, nullptr, WaterMount));
    CHECK(report.removed == 1 && water.Value()->Count() == 0);

    // 표의 경로는 그 마운트의 것이어야 한다.
    scene.files.Remove("Plugins/Fishing/Config/AssetAliases.json");
    REQUIRE(scene.files.AddFile(
        "Plugins/Fishing/Config/AssetAliases.json",
        TextBytes("{\"version\": 1, \"aliases\": [{\"path\": \"/Racing/Old\", \"asset\": "
                  "\"00000000-0000-0000-0000-000000000b01\", \"created\": "
                  "\"2026-12-01T00:00:00Z\", \"days\": 90}]}")));
    AssetAliasTable table(env.allocator, scene.layout, MaxAssetAliases, FishingMount);
    AssetDiagnostic corrupt;
    CHECK(!table.Load(scene.files, &corrupt) &&
          corrupt.code == AssetDiagnosticCode::CorruptAliasTable &&
          corrupt.section == static_cast<uint32>(AssetAliasField::Path));
}

// 소유자마다의 쓰기 규칙(4.8절 4): 다른 쪽이 엔진 쓰기 잠금을 쥐면 엔진 플러그인의 저장은 Busy이고
// 프로젝트 플러그인의 저장은 된다. 엔진 플러그인의 삭제에는 force가 있어야 하고 ID 수정은 거부한다.
TEST(AssetLock_EnginePluginWrites) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    PluginEditScene scene(env, "plugin-lock");
    REQUIRE(scene.ready);
    REQUIRE(scene.Put("/Fishing/Leaf", sources.leaf));
    REQUIRE(scene.Put("/Water/Hero", sources.hero));
    REQUIRE(scene.Put("/Water/Base", sources.base));
    REQUIRE(scene.Put("/Water/Derived", sources.derived));
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    AssetDatabaseLock other;
    REQUIRE(other.AcquireEngine(scene.layout, 0));
    AssetDiagnostic failure;
    CHECK(!SetValue(env, service, scene.lock, "/Water/Hero", "value=5", &failure) &&
          failure.error == ErrorCode::Busy);
    CHECK(SetValue(env, service, scene.lock, "/Fishing/Leaf", "value=6"));
    AssetMoveResult moved(env.allocator);
    auto busy = service.Move(scene.lock, "/Water/Hero", "/Water/Waves/Hero", moved);
    CHECK(!busy && busy.Error() == ErrorCode::Busy && scene.Has("/Water/Hero"));
    other.Release();
    CHECK(SetValue(env, service, scene.lock, "/Water/Hero", "value=7"));
    CHECK(scene.Matches(env, service.Index()));

    // 아무도 참조하지 않아도 엔진 콘텐츠는 force가 있어야 지운다.
    AssetDeleteResult deleted(env.allocator);
    failure = AssetDiagnostic{};
    auto refused = service.Delete(scene.lock, "/Water/Hero", false, deleted, nullptr, &failure);
    CHECK(!refused && failure.code == AssetDiagnosticCode::ReferencedBy &&
          failure.related.IsNull() && scene.Has("/Water/Hero"));
    REQUIRE(service.Delete(scene.lock, "/Water/Hero", true, deleted));
    REQUIRE(service.Delete(scene.lock, "/Fishing/Leaf", false, deleted));
    CHECK(!scene.Has("/Water/Hero") && !scene.Has("/Fishing/Leaf"));

    AssetFixIdResult fixed(env.allocator);
    auto fix = service.FixDuplicateId(scene.lock, "/Water/Base", fixed);
    CHECK(!fix && fix.Error() == ErrorCode::InvalidArgument);
}

// 원본 루트(4.8절 7): 프로젝트 플러그인마다 이름이 플러그인 이름인 내장 루트가 있고 그 아래 원본은
// 다른 루트보다 먼저 이 루트로 기록한다. 엔진 플러그인의 원본은 `Engine` 루트다. 표가 플러그인
// 이름을 정의하면(대소문자 무시) InvalidSource다.
TEST(AssetSources_PluginRoots) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PluginEditScene scene(env, "plugin-sources");
    REQUIRE(scene.ready);
    AssetSourceRoots roots(env.allocator, scene.layout);
    REQUIRE(roots.Load(scene.files));
    // Engine, Project와 프로젝트 플러그인 둘이다.
    CHECK(roots.Roots().Size() == 4);
    struct Source {
        const char* path;
        StringView root;
        const char* relative;
    };
    const Source files[] = {{"Plugins/Fishing/SourceArt/Rod.png", "Fishing", "SourceArt/Rod.png"},
                            {"Plugins/Racing/Car.png", "Racing", "Car.png"},
                            {"Plugins/Idle/Car.png", ProjectSourceRootName, "Plugins/Idle/Car.png"},
                            {"SourceArt/Hero.png", ProjectSourceRootName, "SourceArt/Hero.png"},
                            {"Engine/Plugins/Water/SourceArt/Wave.png", EngineSourceRootName,
                             "Plugins/Water/SourceArt/Wave.png"}};
    const auto located = [&](const Source& source) noexcept {
        auto full = TryFormat(env.allocator, "{}/{}", scene.layout.Root(), source.path);
        AssetSourceLocation location(env.allocator);
        return full && roots.Locate(full.Value().View(), location) &&
               location.root.View() == source.root && location.relative.View() == source.relative;
    };
    for (const Source& source : files) {
        CHECK(located(source));
    }

    // 표의 루트가 플러그인 폴더를 품어도 플러그인 루트가 먼저다.
    REQUIRE(scene.files.AddFile("Config/AssetSources.json5",
                                TextBytes("{ roots: { Everything: 'Plugins' } }")));
    REQUIRE(roots.Load(scene.files));
    CHECK(roots.Roots().Size() == 5 && located(files[0]) &&
          located({"Plugins/Idle/Car.png", "Everything", "Idle/Car.png"}));

    const char* const rejected[] = {// 플러그인 이름을 정의한다.
                                    "{ roots: { Art: 'Art', fishing: 'Rods' } }",
                                    // 플러그인 폴더와 같거나 그 아래다.
                                    "{ roots: { Art: 'Art', Rods: 'Plugins/Fishing/SourceArt' } }"};
    for (const char* text : rejected) {
        scene.files.Remove("Config/AssetSources.json5");
        REQUIRE(scene.files.AddFile("Config/AssetSources.json5", TextBytes(text)));
        AssetDiagnostic failure;
        auto loaded = roots.Load(scene.files, &failure);
        CHECK(!loaded && loaded.Error() == ErrorCode::InvalidArgument &&
              failure.code == AssetDiagnosticCode::InvalidSource && failure.detail == 2);
    }
}

} // namespace plugin_mount_edit_tests_file
