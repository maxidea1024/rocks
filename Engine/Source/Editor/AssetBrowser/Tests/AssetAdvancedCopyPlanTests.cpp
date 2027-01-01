#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Actions/AssetAdvancedCopyPlan.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <World/World.h>
#include <TestSupport/Test.h>

// Advanced Copy 계획 시험이다(Docs/Design/RocksStrata 36장 36.3절 23 PA1f2): 디스크 임시 프로젝트
// (Props/Hero → Props/Tex/Base·Mats/Derived, Villain → Hero, Hub →
// Base·Derived·Leaf·CycleA·Villain, Cycle/CycleA ↔ Cycle/CycleB, Leaf는 `/Engine`, Maps/Arena는
// 레벨)에서 행 트리(맨 위 행·처음 찾은 부모 아래 의존·자식 원본 경로 순·순환 한 번), 상대 대상(에셋
// 입력은 에셋 경로, 폴더 입력은 그 부모가 뿌리 — 구성 요소 비교), 거름(`/Engine`·레벨·missing·같은
// id 둘), 입력 오류, 고름(자손까지), Find/Replace(ASCII 대소문자 무시·겹치지 않게), Relative
// Destination 열 글, 세션 입력 풀기(빈 이름· 앞 행 대상 예약·경로 규칙 위반·켠 행 없음)와 그
// 입력으로 세션 AdvancedCopy를 본다.
#if ROCKS_WITH_EDITOR_DATA

namespace asset_advanced_copy_plan_tests_file {

using namespace rocks;
using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using namespace rocks::editor_session_test;
using editor::AssetAdvancedCopyNoParent;
using editor::AssetAdvancedCopyPlan;
using editor::AssetAdvancedCopyRow;
using editor::AssetCopyRequest;
using editor::AssetOperationReport;
using editor::EditorAssetSession;

namespace {

constexpr StringView PlanTarget = "/Game/Target";
constexpr StringView PlanLevelPath = "/Game/Maps/Arena";
constexpr uint64 OccupantId = 0x5b01;

// 계획 시험 장면이다: 시험 원본을 폴더에 나눠 쓰고(Leaf는 엔진 Content), 레벨 하나를 만든다.
struct PlanScene {
    PlanScene(AssetEnv& env, const char* projectTag, const char* engineTag,
              bool twinBase = false) noexcept
        : sources(env.allocator), scene(env, projectTag, engineTag) {
        ready = RegisterWorldTypes(env.modules) && RegisterLevelAssetsTypes(env.modules) &&
                MakeSources(env, sources) && scene.Prepare(env, nullptr) &&
                Write(env, "Props/Hero.rasset", sources.hero) &&
                Write(env, "Props/Tex/Base.rasset", sources.base) &&
                Write(env, "Mats/Derived.rasset", sources.derived) &&
                Write(env, "Villain.rasset", sources.villain) &&
                Write(env, "Hub.rasset", sources.hub) &&
                Write(env, "Cycle/CycleA.rasset", sources.cycleA) &&
                Write(env, "Cycle/CycleB.rasset", sources.cycleB) &&
                WriteContentFile(env.allocator, scene.engine, "Leaf.rasset", sources.leaf.View()) &&
                (!twinBase || Write(env, "Twin/Base.rasset", sources.base)) &&
                RegisterLevelAssetHooks(scene.hooks) && scene.Open(env);
        if (ready) {
            AssetOperationReport report(env.allocator);
            ready = static_cast<bool>(scene.session.CreateLevel(PlanLevelPath, report));
        }
    }

    bool Write(AssetEnv& env, StringView relative, const Array<uint8>& bytes) noexcept {
        return WriteContentFile(env.allocator, scene.project, relative, bytes.View());
    }

    Sources sources;
    SessionScene scene;
    bool ready = false;
};

// source 경로의 행 번호다(없으면 AssetAdvancedCopyNoParent).
uint32 FindPlanRow(const AssetAdvancedCopyPlan& plan, StringView source) noexcept {
    for (usize at = 0; at < plan.RowCount(); ++at) {
        if (plan.Row(at).source.View() == source) {
            return static_cast<uint32>(at);
        }
    }

    return AssetAdvancedCopyNoParent;
}

// source 행이 있고 상대 대상·부모 원본·고름이 기대와 같은지다(parent가 비면 맨 위 행).
bool PlanRowIs(const AssetAdvancedCopyPlan& plan, StringView source, StringView relative,
               StringView parent, bool checked) noexcept {
    const uint32 at = FindPlanRow(plan, source);
    if (at == AssetAdvancedCopyNoParent) {
        return false;
    }

    const AssetAdvancedCopyRow& row = plan.Row(at);
    const bool parentMatches = parent.IsEmpty() ? row.parent == AssetAdvancedCopyNoParent
                                                : row.parent != AssetAdvancedCopyNoParent &&
                                                      plan.Row(row.parent).source.View() == parent;
    return row.relative.View() == relative && parentMatches && row.checked == checked;
}

// row 자식의 원본 경로가 expected 순서와 같은지다.
bool PlanChildrenAre(const AssetAdvancedCopyPlan& plan, StringView source,
                     std::initializer_list<StringView> expected) noexcept {
    const uint32 at = FindPlanRow(plan, source);
    if (at == AssetAdvancedCopyNoParent || plan.Row(at).children.Size() != expected.size()) {
        return false;
    }

    usize index = 0;
    for (StringView child : expected) {
        if (plan.Row(plan.Row(at).children[index++]).source.View() != child) {
            return false;
        }
    }

    return true;
}

bool PlanReplaceIs(Allocator& allocator, StringView relative, StringView find, StringView replace,
                   StringView expected) noexcept {
    String out(allocator);
    return AssetAdvancedCopyPlan::ApplyReplace(relative, find, replace, out) &&
           out.View() == expected;
}

bool PlanShownIs(Allocator& allocator, StringView relative, StringView expected) noexcept {
    String out(allocator);
    return AssetAdvancedCopyPlan::DirectoryShown(relative, out) && out.View() == expected;
}

} // namespace

// 에셋 입력 하나: 뿌리는 에셋 경로 자체라 Hero는 "Hero", 의존은 공통 앞 구성 요소를 뗀 나머지다
// (Tex/Base, Mats/Derived — 앞만 같은 이름이 아니라 구성 요소로 비교). 의존 행은 고르지 않은
// 채이고 자식은 원본 경로 순, missing Soft(SoftOnly)는 행이 없다. 의존을 끄면 맨 위 행만이다.
TEST(AssetAdvancedCopyPlan_AssetInputTree) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PlanScene plan(env, "advanced-copy-plan-asset", "advanced-copy-plan-asset-engine");
    REQUIRE(plan.ready);
    const AssetIndex& index = plan.scene.session.Service().Index();

    AssetAdvancedCopyPlan built(env.allocator);
    const StringView hero[] = {"/Game/Props/Hero"};
    REQUIRE(built.Build(index, hero, PlanTarget, true));
    CHECK(built.TargetFolder() == PlanTarget && built.GeneratesDependencies());
    REQUIRE(built.RowCount() == 3 && built.Roots().Size() == 1);
    CHECK(built.Row(built.Roots()[0]).source.View() == "/Game/Props/Hero");
    CHECK(built.Row(built.Roots()[0]).id == FixedId(HeroId));
    CHECK(PlanRowIs(built, "/Game/Props/Hero", "Hero", "", true));
    CHECK(PlanRowIs(built, "/Game/Props/Tex/Base", "Tex/Base", "/Game/Props/Hero", false));
    CHECK(PlanRowIs(built, "/Game/Mats/Derived", "Mats/Derived", "/Game/Props/Hero", false));
    CHECK(
        PlanChildrenAre(built, "/Game/Props/Hero", {"/Game/Mats/Derived", "/Game/Props/Tex/Base"}));
    CHECK(built.HasChecked());

    REQUIRE(built.Build(index, hero, PlanTarget, false));
    CHECK(!built.GeneratesDependencies() && built.RowCount() == 1 && built.Roots().Size() == 1);
    CHECK(PlanRowIs(built, "/Game/Props/Hero", "Hero", "", true));
    CHECK(built.Row(0).children.IsEmpty());

    // `/Game` 자체도 대상 폴더다.
    REQUIRE(built.Build(index, hero, "/Game", false));
    CHECK(built.TargetFolder() == "/Game" && built.RowCount() == 1);
}

// 여러 입력: 같은 에셋은 한 행(맨 위 행을 모두 만든 뒤 의존을 단다 — Villain이 Hero를 참조해도
// Hero는 맨 위 행), 의존의 상대 대상은 그 행을 만든 입력의 뿌리다. Hub는 깊이 우선으로 처음 찾은
// 부모 아래 단다(Hero는 Villain 아래), 순환(CycleA ↔ CycleB)은 한 번, `/Engine` Leaf는 행이 없다.
TEST(AssetAdvancedCopyPlan_DependencyTree) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PlanScene plan(env, "advanced-copy-plan-deps", "advanced-copy-plan-deps-engine");
    REQUIRE(plan.ready);
    const AssetIndex& index = plan.scene.session.Service().Index();

    AssetAdvancedCopyPlan built(env.allocator);
    const StringView pair[] = {"/Game/Villain", "/Game/Props/Hero"};
    REQUIRE(built.Build(index, pair, PlanTarget, true));
    REQUIRE(built.RowCount() == 4 && built.Roots().Size() == 2);
    CHECK(built.Row(built.Roots()[0]).source.View() == "/Game/Villain" &&
          built.Row(built.Roots()[1]).source.View() == "/Game/Props/Hero");
    CHECK(PlanRowIs(built, "/Game/Villain", "Villain", "", true));
    CHECK(PlanRowIs(built, "/Game/Props/Hero", "Hero", "", true));
    CHECK(PlanRowIs(built, "/Game/Props/Tex/Base", "Tex/Base", "/Game/Props/Hero", false));
    CHECK(PlanRowIs(built, "/Game/Mats/Derived", "Mats/Derived", "/Game/Props/Hero", false));
    CHECK(PlanChildrenAre(built, "/Game/Villain", {}));

    const StringView hub[] = {"/Game/Hub"};
    REQUIRE(built.Build(index, hub, PlanTarget, true));
    CHECK(built.RowCount() == 7 && built.Roots().Size() == 1);
    CHECK(PlanRowIs(built, "/Game/Hub", "Hub", "", true));
    CHECK(PlanRowIs(built, "/Game/Props/Tex/Base", "Props/Tex/Base", "/Game/Hub", false));
    CHECK(PlanRowIs(built, "/Game/Mats/Derived", "Mats/Derived", "/Game/Hub", false));
    CHECK(PlanRowIs(built, "/Game/Cycle/CycleA", "Cycle/CycleA", "/Game/Hub", false));
    CHECK(PlanRowIs(built, "/Game/Cycle/CycleB", "Cycle/CycleB", "/Game/Cycle/CycleA", false));
    CHECK(PlanRowIs(built, "/Game/Villain", "Villain", "/Game/Hub", false));
    CHECK(PlanRowIs(built, "/Game/Props/Hero", "Props/Hero", "/Game/Villain", false));
    CHECK(PlanChildrenAre(
        built, "/Game/Hub",
        {"/Game/Cycle/CycleA", "/Game/Mats/Derived", "/Game/Props/Tex/Base", "/Game/Villain"}));
    CHECK(PlanChildrenAre(built, "/Game/Cycle/CycleB", {}));
    CHECK(PlanChildrenAre(built, "/Game/Props/Hero", {}));
    CHECK(FindPlanRow(built, "/Engine/Leaf") == AssetAdvancedCopyNoParent);

    // 같은 입력을 두 번 주어도 한 행이다.
    const StringView twice[] = {"/Game/Hub", "/Game/Hub"};
    REQUIRE(built.Build(index, twice, PlanTarget, false));
    CHECK(built.RowCount() == 1 && built.Roots().Size() == 1);
}

// 폴더 입력: 뿌리는 그 부모라 상대 대상에 폴더 이름이 남는다(Props/Hero, Props/Tex/Base), 그 아래
// 에셋 전부가 맨 위 행이다(경로 순). 앞 입력의 에셋이 폴더에 있으면 앞 행 그대로다. 의존은 그 행을
// 만든 입력의 뿌리를 따른다(Mats/Derived).
TEST(AssetAdvancedCopyPlan_FolderInput) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PlanScene plan(env, "advanced-copy-plan-folder", "advanced-copy-plan-folder-engine");
    REQUIRE(plan.ready);
    const AssetIndex& index = plan.scene.session.Service().Index();

    AssetAdvancedCopyPlan built(env.allocator);
    const StringView props[] = {"/Game/Props"};
    REQUIRE(built.Build(index, props, PlanTarget, false));
    REQUIRE(built.RowCount() == 2 && built.Roots().Size() == 2);
    CHECK(built.Row(built.Roots()[0]).source.View() == "/Game/Props/Hero" &&
          built.Row(built.Roots()[1]).source.View() == "/Game/Props/Tex/Base");
    CHECK(PlanRowIs(built, "/Game/Props/Hero", "Props/Hero", "", true));
    CHECK(PlanRowIs(built, "/Game/Props/Tex/Base", "Props/Tex/Base", "", true));

    REQUIRE(built.Build(index, props, PlanTarget, true));
    CHECK(built.RowCount() == 3 && built.Roots().Size() == 2);
    CHECK(PlanRowIs(built, "/Game/Mats/Derived", "Mats/Derived", "/Game/Props/Hero", false));

    // 아래 폴더: 뿌리 Props라 Tex/Base다.
    const StringView tex[] = {"/Game/Props/Tex"};
    REQUIRE(built.Build(index, tex, PlanTarget, false));
    CHECK(built.RowCount() == 1 && PlanRowIs(built, "/Game/Props/Tex/Base", "Tex/Base", "", true));

    // 에셋 입력 뒤 폴더 입력: Hero는 앞 행(뿌리 = 에셋 경로) 그대로, Base는 폴더 뿌리다.
    const StringView mixed[] = {"/Game/Props/Hero", "/Game/Props"};
    REQUIRE(built.Build(index, mixed, PlanTarget, false));
    CHECK(built.RowCount() == 2 && built.Roots().Size() == 2);
    CHECK(PlanRowIs(built, "/Game/Props/Hero", "Hero", "", true));
    CHECK(PlanRowIs(built, "/Game/Props/Tex/Base", "Props/Tex/Base", "", true));
}

// 거름과 입력 오류: `/Engine` 에셋·레벨·없는 폴더는 행이 없고 성공이다(OK는 꺼진다). 같은 id가
// 둘인 에셋은 입력이어도 의존이어도 행이 없다. 입력 경로 규칙 위반·`/Game` 밖 대상은 오류이고 앞
// 행을 버린다.
TEST(AssetAdvancedCopyPlan_FiltersAndErrors) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PlanScene plan(env, "advanced-copy-plan-filter", "advanced-copy-plan-filter-engine");
    REQUIRE(plan.ready);
    const AssetIndex& index = plan.scene.session.Service().Index();
    REQUIRE(plan.scene.Entry(PlanLevelPath) != nullptr &&
            plan.scene.Entry("/Engine/Leaf") != nullptr);

    AssetAdvancedCopyPlan built(env.allocator);
    const StringView filtered[] = {"/Engine/Leaf", PlanLevelPath, "/Game/Maps", "/Game/Missing"};
    REQUIRE(built.Build(index, filtered, PlanTarget, true));
    CHECK(built.RowCount() == 0 && built.Roots().IsEmpty() && !built.HasChecked());

    const StringView hero[] = {"/Game/Props/Hero"};
    REQUIRE(built.Build(index, hero, PlanTarget, true));
    REQUIRE(built.RowCount() == 3);
    const StringView bad[] = {"/Game/Props/Hero", "Leaf"};
    CHECK(!built.Build(index, bad, PlanTarget, true));
    CHECK(built.RowCount() == 0 && built.Roots().IsEmpty());

    const char* const targets[] = {"/Engine/Target", "/GameOther", "Target", ""};
    for (const char* target : targets) {
        auto result = built.Build(index, hero, target, true);
        CHECK(!result && result.Error() == ErrorCode::InvalidArgument && built.RowCount() == 0);
    }

    PlanScene twin(env, "advanced-copy-plan-twin", "advanced-copy-plan-twin-engine", true);
    REQUIRE(twin.ready);
    const AssetIndex& twinIndex = twin.scene.session.Service().Index();
    const StringView twinInputs[] = {"/Game/Twin/Base", "/Game/Props/Hero"};
    REQUIRE(built.Build(twinIndex, twinInputs, PlanTarget, true));
    CHECK(built.RowCount() == 2 && built.Roots().Size() == 1);
    CHECK(PlanRowIs(built, "/Game/Props/Hero", "Hero", "", true));
    CHECK(PlanRowIs(built, "/Game/Mats/Derived", "Mats/Derived", "/Game/Props/Hero", false));
    CHECK(FindPlanRow(built, "/Game/Props/Tex/Base") == AssetAdvancedCopyNoParent);
}

// 고름: 하나만 또는 자손까지(맨 위 행을 끄면 자손 고름은 그대로), 범위 밖은 아무것도 하지 않는다.
// 모두 끄면 HasChecked 거짓이다.
TEST(AssetAdvancedCopyPlan_SetChecked) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PlanScene plan(env, "advanced-copy-plan-check", "advanced-copy-plan-check-engine");
    REQUIRE(plan.ready);

    AssetAdvancedCopyPlan built(env.allocator);
    const StringView hub[] = {"/Game/Hub"};
    REQUIRE(built.Build(plan.scene.session.Service().Index(), hub, PlanTarget, true));
    const uint32 villain = FindPlanRow(built, "/Game/Villain");
    const uint32 cycleA = FindPlanRow(built, "/Game/Cycle/CycleA");
    REQUIRE(villain != AssetAdvancedCopyNoParent && cycleA != AssetAdvancedCopyNoParent);

    built.SetChecked(villain, true, true);
    CHECK(PlanRowIs(built, "/Game/Villain", "Villain", "/Game/Hub", true));
    CHECK(PlanRowIs(built, "/Game/Props/Hero", "Props/Hero", "/Game/Villain", true));
    CHECK(PlanRowIs(built, "/Game/Cycle/CycleA", "Cycle/CycleA", "/Game/Hub", false));

    built.SetChecked(cycleA, true, false);
    CHECK(built.Row(cycleA).checked &&
          !built.Row(FindPlanRow(built, "/Game/Cycle/CycleB")).checked);

    const uint32 hubRow = built.Roots()[0];
    built.SetChecked(hubRow, false, false);
    CHECK(!built.Row(hubRow).checked && built.Row(villain).checked && built.HasChecked());

    built.SetChecked(static_cast<uint32>(built.RowCount()), false, true);
    CHECK(built.Row(villain).checked);

    built.SetChecked(hubRow, false, true);
    CHECK(!built.HasChecked());
    built.SetChecked(hubRow, true, true);
    for (usize at = 0; at < built.RowCount(); ++at) {
        CHECK(built.Row(at).checked);
    }
}

// Find/Replace(UE FString::Replace 기본 — ASCII 대소문자 무시, 왼쪽부터 겹치지 않게, 이름 포함)와
// Relative Destination 열 글.
TEST(AssetAdvancedCopyPlan_ReplaceAndShown) {
    SystemAllocator allocator;
    CHECK(PlanReplaceIs(allocator, "Tex/Base", "", "X", "Tex/Base"));
    CHECK(PlanReplaceIs(allocator, "Tex/Base", "tex", "Img", "Img/Base"));
    CHECK(PlanReplaceIs(allocator, "Tex/Base", "BASE", "Rock", "Tex/Rock"));
    CHECK(PlanReplaceIs(allocator, "aaa", "aa", "b", "ba"));
    CHECK(PlanReplaceIs(allocator, "Cycle/CycleA", "cycle", "Loop", "Loop/LoopA"));
    CHECK(PlanReplaceIs(allocator, "Props/Hero", "Props/", "", "Hero"));
    CHECK(PlanReplaceIs(allocator, "Hero", "Heroes", "X", "Hero"));
    CHECK(PlanReplaceIs(allocator, "", "a", "b", ""));

    CHECK(PlanShownIs(allocator, "Hero", "."));
    CHECK(PlanShownIs(allocator, "Tex/Base", "./Tex"));
    CHECK(PlanShownIs(allocator, "Props/Tex/Base", "./Props/Tex"));
    CHECK(PlanShownIs(allocator, "", "."));
}

// 세션 입력 풀기: 켠 행만(행 순), 대상 폴더 + 바꾼 상대 대상, 차 있으면 첫 빈 이름, 앞 행 대상과
// 겹치면 다음 이름이다. 그 입력으로 AdvancedCopy가 사본을 만든다. 바꾼 대상이 경로 규칙을 어기면
// 그 대상과 InvalidPath, 켠 행이 없으면 InvalidArgument다.
TEST(AssetAdvancedCopyPlan_ResolveRequests) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PlanScene plan(env, "advanced-copy-plan-resolve", "advanced-copy-plan-resolve-engine");
    REQUIRE(plan.ready);
    REQUIRE(plan.scene.CreateSaved("/Game/Target/Villain", OccupantId));
    EditorAssetSession& session = plan.scene.session;

    AssetAdvancedCopyPlan built(env.allocator);
    const StringView hub[] = {"/Game/Hub"};
    REQUIRE(built.Build(session.Service().Index(), hub, PlanTarget, true));
    built.SetChecked(built.Roots()[0], true, true);
    built.SetChecked(FindPlanRow(built, "/Game/Mats/Derived"), false, false);

    Array<String> sources(env.allocator);
    Array<String> targets(env.allocator);
    Array<AssetCopyRequest> requests(env.allocator);
    AssetOperationReport report(env.allocator);
    REQUIRE(built.ResolveRequests(session, "CycleB", "CycleA", sources, targets, requests, report));
    REQUIRE(requests.Size() == 6 && sources.Size() == 6 && targets.Size() == 6);
    usize at = 0;
    for (usize row = 0; row < built.RowCount(); ++row) {
        if (!built.Row(row).checked) {
            continue;
        }

        CHECK(sources[at].View() == built.Row(row).source.View());
        CHECK(requests[at].source == sources[at].View() &&
              requests[at].target == targets[at].View());
        ++at;
    }

    const auto targetOf = [&](StringView source) noexcept -> StringView {
        for (usize index = 0; index < sources.Size(); ++index) {
            if (sources[index].View() == source) {
                return targets[index].View();
            }
        }

        return {};
    };
    CHECK(targetOf("/Game/Hub") == "/Game/Target/Hub");
    CHECK(targetOf("/Game/Props/Tex/Base") == "/Game/Target/Props/Tex/Base");
    CHECK(targetOf("/Game/Mats/Derived").IsEmpty());
    CHECK(targetOf("/Game/Villain") == "/Game/Target/Villain1");
    CHECK(targetOf("/Game/Props/Hero") == "/Game/Target/Props/Hero");
    CHECK(targetOf("/Game/Cycle/CycleA") == "/Game/Target/Cycle/CycleA");
    CHECK(targetOf("/Game/Cycle/CycleB") == "/Game/Target/Cycle/CycleA1");

    // 그 입력으로 복사한다(Derived는 원본 그대로를 가리킨다).
    REQUIRE(session.AdvancedCopy(requests.View(), report));
    CHECK(report.copied.Size() == 6 && report.recorded);
    CHECK(plan.scene.Entry("/Game/Target/Villain1") != nullptr &&
          plan.scene.Entry("/Game/Target/Cycle/CycleA1") != nullptr &&
          plan.scene.Entry("/Game/Target/Mats/Derived") == nullptr);

    // 바꾼 대상이 경로 규칙을 어긴다(빈 이름).
    auto invalid = built.ResolveRequests(session, "Hub", "", sources, targets, requests, report);
    CHECK(!invalid && report.path.View() == "/Game/Target/" &&
          report.diagnostic.code == AssetDiagnosticCode::InvalidPath && requests.IsEmpty());

    built.SetChecked(built.Roots()[0], false, true);
    auto none = built.ResolveRequests(session, "", "", sources, targets, requests, report);
    CHECK(!none && none.Error() == ErrorCode::InvalidArgument && sources.IsEmpty() &&
          targets.IsEmpty() && requests.IsEmpty());
}

} // namespace asset_advanced_copy_plan_tests_file

#endif
