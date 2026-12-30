#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/ReferenceViewer/ReferenceViewerModel.h"

#include <Base/Compiler.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <TestSupport/Test.h>

// Reference Viewer 모델 시험이다(Docs/Design/RocksStrata 33.14절 5): 시험 원본(Hero가 Base를
// Hard로, Derived를 EditorOnly로, 색인에 없는 SoftOnly를 Soft로 참조하고 Villain이 Hero를 참조)으로
// 깊이 1 읽기, 펼치기, 폭과 More, 종류 거르기, 다시 만들기의 펼침·폭 유지, 여러 뿌리를 본다.
using namespace rocks;

#if ROCKS_WITH_EDITOR_DATA

namespace reference_viewer_model_tests_file {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using namespace rocks::editor_session_test;
using editor::ReferenceViewerModel;
using editor::ReferenceViewerNodeKind;
using editor::ReferenceViewerRow;
using editor::ReferenceViewerSide;

namespace {

constexpr uint64 NewAssetId = 3500;

// 시험 원본 다섯으로 연 장면이다.
struct ModelScene {
    explicit ModelScene(AssetEnv& env, const char* projectTag, const char* engineTag) noexcept
        : sources(env.allocator), scene(env, projectTag, engineTag) {
        ready = MakeSources(env, sources) && scene.Prepare(env, &sources) && scene.Open(env);
    }

    const AssetIndex& Index() noexcept {
        return scene.session.Service().Index();
    }

    Sources sources;
    SessionScene scene;
    bool ready = false;
};

// key의 자식 가운데 asset 행 키다(없으면 0).
uint64 ChildOf(const ReferenceViewerModel& model, uint64 key, uint64 asset) noexcept {
    for (uint32 index = 0; index < model.ChildCount(key); ++index) {
        const uint64 child = model.ChildKey(key, index);
        if (model.Row(child).asset == FixedId(asset)) {
            return child;
        }
    }

    return 0;
}

uint64 DependenciesRoot(const ReferenceViewerModel& model, uint32 index = 0) noexcept {
    return model.RootKey(ReferenceViewerSide::Dependencies, index);
}

uint64 ReferencersRoot(const ReferenceViewerModel& model, uint32 index = 0) noexcept {
    return model.RootKey(ReferenceViewerSide::Referencers, index);
}

bool HasKind(const ReferenceViewerRow& row, PackageDependencyKind kind) noexcept {
    return (row.edgeKinds & DependencyKindBit(kind)) != 0;
}

} // namespace

TEST(ReferenceViewerModel_ReadsOneLevel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModelScene fixture(env, "refview-level", "refview-level-engine");
    REQUIRE(fixture.ready);

    ReferenceViewerModel model(env.allocator, fixture.Index());
    const AssetId roots[] = {FixedId(HeroId)};
    REQUIRE(model.SetRoots(roots));
    REQUIRE(model.RootCount(ReferenceViewerSide::Dependencies) == 1);
    REQUIRE(model.RootCount(ReferenceViewerSide::Referencers) == 1);

    // 뿌리는 펼친 채이고(깊이 1) 이음 종류가 없다.
    const uint64 dependencies = DependenciesRoot(model);
    const ReferenceViewerRow root = model.Row(dependencies);
    CHECK(root.kind == ReferenceViewerNodeKind::Root && root.edgeKinds == 0 &&
          root.entry != nullptr && root.asset == FixedId(HeroId));
    CHECK(model.IsExpanded(dependencies));

    // 의존 셋: Base(Hard)·Derived(EditorOnly)·색인에 없는 SoftOnly(Soft — Missing).
    CHECK(model.ChildCount(dependencies) == 3);
    const ReferenceViewerRow base = model.Row(ChildOf(model, dependencies, BaseId));
    CHECK(base.kind == ReferenceViewerNodeKind::Asset && base.entry != nullptr &&
          HasKind(base, PackageDependencyKind::Hard));
    const ReferenceViewerRow derived = model.Row(ChildOf(model, dependencies, DerivedId));
    CHECK(derived.kind == ReferenceViewerNodeKind::Asset &&
          HasKind(derived, PackageDependencyKind::EditorOnly));
    const uint64 softKey = ChildOf(model, dependencies, SoftOnlyId);
    const ReferenceViewerRow soft = model.Row(softKey);
    CHECK(soft.kind == ReferenceViewerNodeKind::Missing && soft.entry == nullptr &&
          HasKind(soft, PackageDependencyKind::Soft));
    CHECK(model.ParentKey(softKey) == dependencies && model.ChildCount(softKey) == 0);

    // 참조자 하나: Villain(Hard — hard·typed 둘이 한 줄로 합쳐진다).
    const uint64 referencers = ReferencersRoot(model);
    REQUIRE(model.ChildCount(referencers) == 1);
    const ReferenceViewerRow villain = model.Row(model.ChildKey(referencers, 0));
    CHECK(villain.asset == FixedId(VillainId) && villain.side == ReferenceViewerSide::Referencers &&
          HasKind(villain, PackageDependencyKind::Hard));

    // 자식은 펼치기 전이다 — 화살표용 수만 안다(Villain을 참조하는 것은 없다).
    CHECK(!model.IsExpanded(model.ChildKey(referencers, 0)));
    CHECK(model.ChildCount(model.ChildKey(referencers, 0)) == 0);
}

TEST(ReferenceViewerModel_ExpandsChildren) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModelScene fixture(env, "refview-expand", "refview-expand-engine");
    REQUIRE(fixture.ready);

    ReferenceViewerModel model(env.allocator, fixture.Index());
    const AssetId roots[] = {FixedId(BaseId)};
    REQUIRE(model.SetRoots(roots));

    // Base의 참조자 Hero는 펼치기 전에도 자식 수(Villain 하나)를 안다.
    const uint64 hero = ChildOf(model, ReferencersRoot(model), HeroId);
    REQUIRE(hero != 0);
    CHECK(model.ChildCount(hero) == 1 && model.ChildKey(hero, 0) == 0);
    REQUIRE(model.Expand(hero));
    CHECK(model.IsExpanded(hero));
    const uint64 villain = model.ChildKey(hero, 0);
    CHECK(model.Row(villain).asset == FixedId(VillainId) && model.ParentKey(villain) == hero);

    // 접어도 만든 자식은 남는다. 다시 펼치면 같은 키다.
    model.Collapse(hero);
    CHECK(!model.IsExpanded(hero));
    REQUIRE(model.Expand(hero));
    CHECK(model.ChildKey(hero, 0) == villain);

    // Missing·More·모르는 키 펼치기는 아무것도 하지 않는다.
    const AssetId heroRoot[] = {FixedId(HeroId)};
    REQUIRE(model.SetRoots(heroRoot));
    const uint64 soft = ChildOf(model, DependenciesRoot(model), SoftOnlyId);
    REQUIRE(model.Expand(soft));
    CHECK(!model.IsExpanded(soft));
    REQUIRE(model.Expand(999999));

    Array<uint64> expanded(env.allocator);
    REQUIRE(model.ExpandedKeys(expanded));
    CHECK(expanded.Size() == 2 && expanded[0] == ReferencersRoot(model) &&
          expanded[1] == DependenciesRoot(model));
}

TEST(ReferenceViewerModel_BreadthAndMore) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModelScene fixture(env, "refview-more", "refview-more-engine");
    REQUIRE(fixture.ready);

    ReferenceViewerModel model(env.allocator, fixture.Index());
    model.SetBreadthStep(1);
    const AssetId roots[] = {FixedId(HeroId)};
    REQUIRE(model.SetRoots(roots));

    // 폭 1이면 첫 이음과 More("2 more")다.
    const uint64 root = DependenciesRoot(model);
    REQUIRE(model.ChildCount(root) == 2);
    const uint64 more = model.ChildKey(root, 1);
    ReferenceViewerRow row = model.Row(more);
    CHECK(row.kind == ReferenceViewerNodeKind::More && row.moreCount == 2);

    // More는 한 걸음씩 늘리고 남으면 같은 키로 끝에 남는다.
    REQUIRE(model.ShowMore(more));
    REQUIRE(model.ChildCount(root) == 3);
    CHECK(model.ChildKey(root, 2) == more && model.Row(more).moreCount == 1);
    REQUIRE(model.ShowMore(more));
    CHECK(model.ChildCount(root) == 3);
    for (uint32 index = 0; index < 3; ++index) {
        CHECK(model.Row(model.ChildKey(root, index)).kind != ReferenceViewerNodeKind::More);
    }

    // More가 아닌 키는 InvalidArgument다.
    auto wrong = model.ShowMore(root);
    CHECK(!wrong && wrong.Error() == ErrorCode::InvalidArgument);

    // 펼치기 전 자식 수도 폭을 따른다(Villain 뿌리의 참조자 쪽 — Hero 마디는 의존 셋이 보일 수 1 +
    // More).
    const AssetId villain[] = {FixedId(VillainId)};
    REQUIRE(model.SetRoots(villain));
    const uint64 hero = ChildOf(model, DependenciesRoot(model), HeroId);
    CHECK(model.ChildCount(hero) == 2);
}

TEST(ReferenceViewerModel_FiltersKinds) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModelScene fixture(env, "refview-kinds", "refview-kinds-engine");
    REQUIRE(fixture.ready);

    ReferenceViewerModel model(env.allocator, fixture.Index());
    CHECK(model.Kinds() == editor::ReferenceViewerDefaultKinds);
    const AssetId roots[] = {FixedId(HeroId)};
    REQUIRE(model.SetRoots(roots));

    // Hard를 끄면 Base가 빠진다.
    REQUIRE(model.SetKinds(DependencyKindBit(PackageDependencyKind::Soft) |
                           DependencyKindBit(PackageDependencyKind::EditorOnly)));
    const uint64 root = DependenciesRoot(model);
    CHECK(model.ChildCount(root) == 2 && ChildOf(model, root, BaseId) == 0 &&
          ChildOf(model, root, DerivedId) != 0 && ChildOf(model, root, SoftOnlyId) != 0);

    // EditorOnly만이면 Derived 하나다.
    REQUIRE(model.SetKinds(DependencyKindBit(PackageDependencyKind::EditorOnly)));
    CHECK(model.ChildCount(DependenciesRoot(model)) == 1 &&
          ChildOf(model, DependenciesRoot(model), DerivedId) != 0);

    // 아무 종류도 없으면 두 쪽이 빈다(뿌리는 남는다).
    REQUIRE(model.SetKinds(0));
    CHECK(model.RootCount(ReferenceViewerSide::Dependencies) == 1 &&
          model.ChildCount(DependenciesRoot(model)) == 0 &&
          model.ChildCount(ReferencersRoot(model)) == 0);
}

TEST(ReferenceViewerModel_RebuildKeepsExpansion) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModelScene fixture(env, "refview-rebuild", "refview-rebuild-engine");
    REQUIRE(fixture.ready);

    ReferenceViewerModel model(env.allocator, fixture.Index());
    model.SetBreadthStep(1);
    const AssetId roots[] = {FixedId(BaseId)};
    REQUIRE(model.SetRoots(roots));
    REQUIRE(model.Expand(ChildOf(model, ReferencersRoot(model), HeroId)));
    CHECK(!model.IsStale());

    // 색인이 바뀌면 낡았다고 알고, 다시 만들면 같은 사슬(Base ← Hero)이 펼친 채다.
    REQUIRE(fixture.scene.CreateSaved("/Game/Fresh", NewAssetId));
    CHECK(model.IsStale());
    REQUIRE(model.Rebuild());
    CHECK(!model.IsStale());
    const uint64 hero = ChildOf(model, ReferencersRoot(model), HeroId);
    REQUIRE(hero != 0);
    CHECK(model.IsExpanded(hero) && ChildOf(model, hero, VillainId) != 0);

    // 늘린 폭도 지킨다(Hero 뿌리의 의존 — 한 걸음 늘린 2와 More).
    const AssetId heroRoot[] = {FixedId(HeroId)};
    REQUIRE(model.SetRoots(heroRoot));
    REQUIRE(model.ShowMore(model.ChildKey(DependenciesRoot(model), 1)));
    REQUIRE(model.ChildCount(DependenciesRoot(model)) == 3);
    REQUIRE(model.Rebuild());
    CHECK(model.ChildCount(DependenciesRoot(model)) == 3);

    // 거르기를 바꿔도 펼침을 지킨다(뿌리 접힘은 지키지 않는다 — 뿌리는 늘 펼친 채 시작).
    REQUIRE(model.SetRoots(roots));
    REQUIRE(model.Expand(ChildOf(model, ReferencersRoot(model), HeroId)));
    REQUIRE(model.SetKinds(editor::ReferenceViewerDefaultKinds |
                           DependencyKindBit(PackageDependencyKind::Build)));
    CHECK(model.IsExpanded(ChildOf(model, ReferencersRoot(model), HeroId)));
}

TEST(ReferenceViewerModel_MultipleRoots) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ModelScene fixture(env, "refview-roots", "refview-roots-engine");
    REQUIRE(fixture.ready);

    ReferenceViewerModel model(env.allocator, fixture.Index());
    // 겹친 id·null은 한 번·뺀다(고른 순서).
    const AssetId roots[] = {FixedId(HeroId), FixedId(VillainId), FixedId(HeroId), AssetId{}};
    REQUIRE(model.SetRoots(roots));
    REQUIRE(model.Roots().Size() == 2);
    CHECK(model.RootCount(ReferenceViewerSide::Dependencies) == 2 &&
          model.RootCount(ReferenceViewerSide::Referencers) == 2);
    CHECK(model.Row(DependenciesRoot(model, 1)).asset == FixedId(VillainId));
    // 같은 에셋이 두 자리에 나와도 키가 다르다(Villain 뿌리 아래 Hero와 Hero 뿌리).
    const uint64 heroUnderVillain = ChildOf(model, DependenciesRoot(model, 1), HeroId);
    CHECK(heroUnderVillain != 0 && heroUnderVillain != DependenciesRoot(model, 0));

    // 색인에 없는 뿌리는 항목 없이 이음도 없다.
    const AssetId missing[] = {FixedId(SoftOnlyId)};
    REQUIRE(model.SetRoots(missing));
    const ReferenceViewerRow row = model.Row(DependenciesRoot(model));
    CHECK(row.kind == ReferenceViewerNodeKind::Root && row.entry == nullptr &&
          model.ChildCount(DependenciesRoot(model)) == 0);
    // Hero가 SoftOnly를 Soft로 참조한다(참조자 찾기는 색인에 없는 대상도 된다).
    CHECK(ChildOf(model, ReferencersRoot(model), HeroId) != 0);

    // 빈 목록이면 트리가 빈다.
    REQUIRE(model.SetRoots({}));
    CHECK(model.RootCount(ReferenceViewerSide::Dependencies) == 0 &&
          model.RootKey(ReferenceViewerSide::Dependencies, 0) == editor::ReferenceViewerNoKey);
}

} // namespace reference_viewer_model_tests_file

#endif
