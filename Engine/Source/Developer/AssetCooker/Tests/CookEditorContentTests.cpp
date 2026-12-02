#include "CookTestSupport.h"

#include <AssetCooker/CookKeys.h>
#include <ContentHashing/ContentHasher.h>

// 에디터 전용 엔진 콘텐츠 `/Engine/Editor/` 쿠킹 제외 시험이다(Docs/Design/AssetSystem 10.5절 EE1):
// 늘 빠짐(전체·부분·엔진 전용), 구성 요소 경계(형제 이름·패키지 `/Engine/Editor`·`/Game/Editor`),
// Hard·bundle 오류, Soft(설정 true는 제외 목록·false는 따라가지 않음), Build 원천 허용과 키 전파,
// alwaysCook·인자 명시 경고와 더 넓은 지정의 조용한 제외, 부분 쿠킹 인자의 역방향 Build,
// PrimaryAsset 규칙, 엔진 필수 에셋의 폐포와 직접 요청, 기존 매니페스트의 사라진 항목.
using namespace rocks;

namespace cook_editor_content_tests_file {

using namespace rocks::cook_test;

namespace {

// 장면(엔진 마운트 포함)이다. 게임: Map(Hard → EdA), SoftRef(Soft → EdA), Sib(Hard → 형제 이름·
// 패키지 Editor·게임 Editor 폴더), Tex(Build → EdSrc), Arr(Build → Tex), Bundle(bundle 태그 → EdA).
// 엔진: EdA·EdB(깊은 하위)·EdSrc(`/Engine/Editor/` 아래), Icon(`/Engine/EditorIcons/`),
// EdPkg(패키지
// `/Engine/Editor`), Mat(일반 엔진 머티리얼 — Hard → EdA), Plain(일반 엔진 에셋).
constexpr uint64 MapId = 510;
constexpr uint64 SoftRefId = 511;
constexpr uint64 SibId = 512;
constexpr uint64 TexId = 513;
constexpr uint64 ArrId = 514;
constexpr uint64 BundleId = 515;
constexpr uint64 GameEditorId = 516;
constexpr uint64 EdAId = 520;
constexpr uint64 EdBId = 521;
constexpr uint64 EdSrcId = 522;
constexpr uint64 IconId = 523;
constexpr uint64 EdPkgId = 524;
constexpr uint64 MatId = 525;
constexpr uint64 PlainId = 526;
const uint64 TextIds[] = {EdAId};
const Dep MapDeps[] = {{EdAId, K::Hard}};
const Dep SoftDeps[] = {{EdAId, K::Soft}};
const Dep SibDeps[] = {{IconId, K::Hard}, {EdPkgId, K::Hard}, {GameEditorId, K::Hard}};
const Dep TexDeps[] = {{EdSrcId, K::Build}};
const Dep ArrDeps[] = {{TexId, K::Build}};
const Dep MatDeps[] = {{EdAId, K::Hard}};

bool BuildScene(CookScene& scene, const IdTexts& ids) noexcept {
    const PackageTagInput bundle[] = {{"Bundle.Ui", ids(EdAId)}};
    const Node nodes[] = {
        {"Project/Content/Maps/Map.rasset", MapId, NodeType::Test, MapDeps},
        {"Project/Content/Refs/SoftRef.rasset", SoftRefId, NodeType::Test, SoftDeps},
        {"Project/Content/Refs/Sib.rasset", SibId, NodeType::Test, SibDeps},
        {"Project/Content/Tex/Tex.rasset", TexId, NodeType::Test, TexDeps},
        {"Project/Content/Arrays/Arr.rasset", ArrId, NodeType::Test, ArrDeps},
        {"Project/Content/Bundles/Bundle.rasset", BundleId, NodeType::Test, {}, bundle},
        {"Project/Content/Editor/D.rasset", GameEditorId},
        {"Engine/Content/Editor/A.rasset", EdAId},
        {"Engine/Content/Editor/Sub/B.rasset", EdBId},
        {"Engine/Content/Editor/Src.rasset", EdSrcId},
        {"Engine/Content/EditorIcons/C.rasset", IconId},
        {"Engine/Content/Editor.rasset", EdPkgId},
        {"Engine/Content/Materials/Mat.rasset", MatId, NodeType::Test, MatDeps},
        {"Engine/Content/Plain/P.rasset", PlainId}};
    return scene.Build(nodes);
}

// alwaysCook을 paths로 바꾼다.
bool Always(CookScene& scene, Span<const StringView> paths) noexcept {
    scene.ResetSettings();
    for (StringView path : paths) {
        if (!Push(scene.settings.alwaysCook, path)) {
            return false;
        }
    }

    return true;
}

// 엔진 필수 항목 하나를 engineContent에 더한다(id는 FixedId 텍스트).
bool AddRequired(CookScene& scene, StringView path, uint64 id) noexcept {
    EngineRequiredAsset entry(scene.env.allocator);
    auto text = TryFormat(scene.env.allocator, "{}", FixedId(id));
    return text && entry.path.TryAssign(path) && entry.id.TryAssign(text.Value().View()) &&
           entry.type.TryAssign("TestAsset") &&
           static_cast<bool>(scene.engineContent.requiredAssets.TryPushBack(Move(entry)));
}

} // namespace

// 쿠킹 대상 계산(10.5절 결정 1–3): `/Engine/Editor/` 아래는 어느 길로도 대상이 아니고, 구성 요소
// 경계 밖(형제 이름·패키지 `/Engine/Editor`·`/Game/Editor`)은 보통 에셋이다. 닿는 길마다 결과는
// NeverCook 규칙과 같고, 더 넓은 지정은 조용히 빼며 부분 쿠킹 인자는 역방향 Build를 넓힌다.
TEST(CookTargets_EngineEditorContentExcluded) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookScene scene(env, true);
    IdTexts ids(env.allocator, TextIds);
    REQUIRE(ids.ready);
    REQUIRE(BuildScene(scene, ids));
    CookTargetSet out(env.allocator);

    // 구성 요소 경계 밖은 Hard로 닿으면 대상이다.
    const StringView sib[] = {"/Game/Refs/Sib"};
    REQUIRE(Always(scene, sib));
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 boundary[] = {SibId, GameEditorId, IconId, EdPkgId};
    CHECK(SameTargets(out, boundary) && out.diagnostics.IsEmpty());

    // Hard 의존은 오류(asset = 참조자, related = 에디터 콘텐츠). 대소문자를 바꾼 경로도 같다.
    const StringView map[] = {"/game/MAPS/map"};
    REQUIRE(Always(scene, map));
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 mapOnly[] = {MapId};
    const ExpectedDiagnostic hard[] = {{C::NeverCookReferenced, false, MapId, EdAId, 0}};
    CHECK(SameTargets(out, mapOnly) && SameDiagnostics(out.diagnostics, hard) && out.HasErrors());

    // bundle 구성원도 오류다(PrimaryAsset 규칙이 bundle을 따른다).
    scene.ResetSettings();
    const StringView bundles[] = {"/Game/Bundles/"};
    REQUIRE(AddRule(scene.settings, "TestAsset", bundles));
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const ExpectedDiagnostic bundle[] = {{C::NeverCookReferenced, false, BundleId, EdAId, 0}};
    CHECK(SameDiagnostics(out.diagnostics, bundle) && out.HasErrors());

    // Soft: 설정 false(기본)는 따라가지 않고, true는 제외 목록에 든다(둘 다 진단 없음).
    const StringView soft[] = {"/Game/Refs/SoftRef"};
    REQUIRE(Always(scene, soft));
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 softOnly[] = {SoftRefId};
    CHECK(SameTargets(out, softOnly) && out.diagnostics.IsEmpty() && out.excluded.IsEmpty());
    scene.settings.cookSoftReferences = true;
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 excluded[] = {EdAId};
    CHECK(SameTargets(out, softOnly) && out.diagnostics.IsEmpty() &&
          SameIds(out.excluded, excluded));

    // Build 원천은 허용된다(원천은 대상이 아니고 진단도 없다).
    const StringView tex[] = {"/Game/Tex/Tex"};
    REQUIRE(Always(scene, tex));
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 texOnly[] = {TexId};
    CHECK(SameTargets(out, texOnly) && out.diagnostics.IsEmpty());

    // 항목 자신이 에디터 콘텐츠인 alwaysCook(에셋·`/Engine/Editor/` 디렉터리·그 아래 디렉터리)은
    // 경고하고 뺀다.
    const StringView direct[] = {"/Engine/Editor/A", "/Engine/Editor/", "/Engine/editor/sub/"};
    REQUIRE(Always(scene, direct));
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const ExpectedDiagnostic warned[] = {{C::NeverCookReferenced, true, EdAId, 0, 0},
                                         {C::NeverCookReferenced, true, EdAId, 0, 1},
                                         {C::NeverCookReferenced, true, EdBId, 0, 1},
                                         {C::NeverCookReferenced, true, EdSrcId, 0, 1},
                                         {C::NeverCookReferenced, true, EdBId, 0, 2}};
    CHECK(out.targets.IsEmpty() && SameDiagnostics(out.diagnostics, warned) && !out.HasErrors());

    // 더 넓은 지정(`/Engine/`)은 에디터 콘텐츠를 진단 없이 빼고 나머지 엔진 에셋은 대상이다(Mat의
    // Hard 의존은 여전히 오류). 프로젝트 neverCook이 거는 엔진 에셋은 지금처럼 경고다.
    const StringView engine[] = {"/Engine/"};
    REQUIRE(Always(scene, engine));
    REQUIRE(Push(scene.settings.neverCook, "/Engine/Plain/"));
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 engineTargets[] = {IconId, EdPkgId, MatId};
    const ExpectedDiagnostic engineDiagnostics[] = {
        {C::NeverCookReferenced, false, MatId, EdAId, 0},
        {C::NeverCookReferenced, true, PlainId, 0, 0}};
    CHECK(SameTargets(out, engineTargets) && SameDiagnostics(out.diagnostics, engineDiagnostics));

    // PrimaryAsset 규칙 디렉터리 `/Engine/Editor/`는 진단 없이 대상이 없다.
    scene.ResetSettings();
    const StringView editorRule[] = {"/Engine/Editor/"};
    REQUIRE(AddRule(scene.settings, "TestAsset", editorRule));
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    CHECK(out.targets.IsEmpty() && out.diagnostics.IsEmpty());

    // 부분 쿠킹 인자 EdSrc: 경고하고 자신은 넣지 않지만 역방향 Build(Tex → Arr)는 넓힌다.
    scene.ResetSettings();
    const StringView source[] = {"/Engine/Editor/Src"};
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(source), out));
    const uint64 reverse[] = {TexId, ArrId};
    const ExpectedDiagnostic sourceWarned[] = {{C::NeverCookReferenced, true, EdSrcId, 0, 0}};
    CHECK(SameTargets(out, reverse) && SameDiagnostics(out.diagnostics, sourceWarned));

    // 더 넓은 인자 디렉터리(`/Engine/`)가 품은 원천도 진단 없이 빠지고 역방향은 넓힌다.
    const StringView engineArgument[] = {"/Engine/"};
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(engineArgument), out));
    const uint64 engineReverse[] = {TexId, ArrId, IconId, EdPkgId, MatId, PlainId};
    const ExpectedDiagnostic engineArgumentDiagnostics[] = {
        {C::NeverCookReferenced, false, MatId, EdAId, 0}};
    CHECK(SameTargets(out, engineReverse) &&
          SameDiagnostics(out.diagnostics, engineArgumentDiagnostics));

    // 일반 neverCook 원천도 같다(인자로 준 제외 대상의 역방향 Build).
    CookScene never(env);
    const Dep useNever[] = {{701, K::Build}};
    const Node neverNodes[] = {{"Never/Src.rasset", 701},
                               {"Uses/U.rasset", 702, NodeType::Test, useNever}};
    REQUIRE(never.Build(neverNodes));
    REQUIRE(Push(never.settings.neverCook, "/Game/Never/"));
    const StringView neverSource[] = {"/Game/Never/Src"};
    REQUIRE(ComputeCookTargets(env.allocator, never.Request(neverSource), out));
    const uint64 uses[] = {702};
    const ExpectedDiagnostic neverWarned[] = {{C::NeverCookReferenced, true, 701, 0, 0}};
    CHECK(SameTargets(out, uses) && SameDiagnostics(out.diagnostics, neverWarned));

    // 역방향 사슬은 제외 대상 중간 단계를 지나 이어진다: X → EdMid → EdSrc(모두 Build)에서 인자
    // EdSrc는 X를 넓힌다(EdMid는 대상이 아니다). 소문자 폴더 `editor/`의 항목도 에디터 콘텐츠다.
    CookScene chain(env, true);
    const Dep xDeps[] = {{801, K::Build}};
    const Dep midDeps[] = {{802, K::Build}};
    const Node chainNodes[] = {{"Project/Content/Uses/X.rasset", 800, NodeType::Test, xDeps},
                               {"Engine/Content/Editor/Mid.rasset", 801, NodeType::Test, midDeps},
                               {"Engine/Content/Editor/Src.rasset", 802},
                               {"Engine/Content/editor/Low.rasset", 803}};
    REQUIRE(chain.Build(chainNodes));
    const StringView chainSource[] = {"/Engine/Editor/Src"};
    REQUIRE(ComputeCookTargets(env.allocator, chain.Request(chainSource), out));
    const uint64 chainTargets[] = {800};
    const ExpectedDiagnostic chainWarned[] = {{C::NeverCookReferenced, true, 802, 0, 0}};
    CHECK(SameTargets(out, chainTargets) && SameDiagnostics(out.diagnostics, chainWarned));
    REQUIRE(Push(chain.settings.alwaysCook, "/Engine/"));
    REQUIRE(ComputeCookTargets(env.allocator, chain.Request(), out));
    CHECK(out.targets.IsEmpty() && out.diagnostics.IsEmpty());

    // 엔진 필수 에셋(경로 정상)의 Hard 폐포가 에디터 콘텐츠에 닿으면 오류다.
    scene.ResetSettings();
    REQUIRE(AddRequired(scene, "/Engine/Materials/Mat", MatId));
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 matOnly[] = {MatId};
    const ExpectedDiagnostic requiredHard[] = {{C::NeverCookReferenced, false, MatId, EdAId, 0}};
    CHECK(SameTargets(out, matOnly) && SameDiagnostics(out.diagnostics, requiredHard));

    // 설정 읽기를 거치지 않은 직접 요청의 필수 에셋 자신이 에디터 콘텐츠면 AddRequired 길의 오류다.
    scene.engineContent.requiredAssets.Clear();
    REQUIRE(AddRequired(scene, "/Engine/Editor/A", EdAId));
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const ExpectedDiagnostic requiredEditor[] = {{C::NeverCookReferenced, false, EdAId, 0, 0}};
    CHECK(out.targets.IsEmpty() && SameDiagnostics(out.diagnostics, requiredEditor) &&
          out.HasErrors());
    scene.engineContent.requiredAssets.Clear();

    // 부분 쿠킹: 기존 매니페스트의 에디터 콘텐츠 항목은 사라진 항목이다(Plain은 다시 계산).
    CookedManifest existing(env.allocator);
    const uint64 existingIds[] = {EdAId, PlainId};
    for (uint64 asset : existingIds) {
        CookedManifestEntry entry(env.allocator);
        entry.asset = FixedId(asset);
        REQUIRE(existing.entries.TryPushBack(Move(entry)));
    }

    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(sib, &existing), out));
    const uint64 partial[] = {SibId, GameEditorId, IconId, EdPkgId, PlainId};
    const uint64 removed[] = {EdAId};
    CHECK(SameTargets(out, partial) && out.diagnostics.IsEmpty() && SameIds(out.removed, removed));

    // 엔진 에셋만 있는 장면의 `/Engine/` 전체 지정도 같다(실제 엔진 전용 레이아웃은 명령 시험 —
    // AssetCookCommand_EngineEditorContent).
    CookScene engineOnly(env, true);
    const Node engineNodes[] = {{"Engine/Content/Editor/A.rasset", EdAId},
                                {"Engine/Content/Plain/P.rasset", PlainId}};
    REQUIRE(engineOnly.Build(engineNodes));
    REQUIRE(Push(engineOnly.settings.alwaysCook, "/Engine/"));
    REQUIRE(ComputeCookTargets(env.allocator, engineOnly.Request(), out));
    const uint64 plainOnly[] = {PlainId};
    CHECK(SameTargets(out, plainOnly) && out.diagnostics.IsEmpty());
}

namespace {

// 설정 키를 쓰지 않는 처리기다.
class PlainProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return NuggetProcessorId{Guid{0xEE1, 1}, Guid{0xEE1, 2}};
    }
};

// scene의 지금 대상으로 키를 계산한다.
bool ComputeKeys(CookScene& scene, CookProcessorTable& table, CookTargetSet& targets,
                 CookKeySet& out) noexcept {
    if (!ComputeCookTargets(scene.env.allocator, scene.Request(), targets) || targets.HasErrors()) {
        return false;
    }

    CookKeyRequest request;
    request.index = &scene.index;
    request.files = &scene.files;
    request.types = &scene.env.types;
    request.processors = &table;
    request.targets = &targets;
    request.profileSettings = ContentHasher::Hash(Span<const uint8>());
    return ComputeCookKeys(scene.env.allocator, request, out) && out.diagnostics.IsEmpty();
}

const CookKey* KeyOf(const CookKeySet& set, uint64 id) noexcept {
    for (const CookKey& key : set.keys) {
        if (key.asset == FixedId(id)) {
            return &key;
        }
    }

    return nullptr;
}

} // namespace

// Build 원천이 에디터 콘텐츠여도 키 계산은 원천을 읽는다(10.5절 결정 3 — Build 영역은 제외 판정
// 없이 넓어진다): 원천 내용이 바뀌면 그것을 Build로 쓰는 게임 텍스처의 cookKey가 바뀐다.
TEST(CookKeys_EngineEditorBuildSource) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookScene scene(env, true);
    const Node nodes[] = {{"Project/Content/Tex/Tex.rasset", TexId, NodeType::Test, TexDeps},
                          {"Engine/Content/Editor/Src.rasset", EdSrcId}};
    REQUIRE(scene.Build(nodes));
    REQUIRE(Push(scene.settings.alwaysCook, "/Game/Tex/Tex"));
    PlainProcessor fallback;
    CookProcessorTable table(env.allocator, env.types, fallback);
    CookTargetSet targets(env.allocator);
    CookKeySet before(env.allocator);
    REQUIRE(ComputeKeys(scene, table, targets, before));
    const CookKey* first = KeyOf(before, TexId);
    REQUIRE(first != nullptr && first->hasKey && before.keys.Size() == 1);

    const PackageTagInput revision[] = {{"Rev", "2"}};
    const Node changed{"Engine/Content/Editor/Src.rasset", EdSrcId, NodeType::Test, {}, revision};
    REQUIRE(scene.Replace(changed));
    CookKeySet after(env.allocator);
    REQUIRE(ComputeKeys(scene, table, targets, after));
    const CookKey* second = KeyOf(after, TexId);
    REQUIRE(second != nullptr && second->hasKey);
    CHECK(!(first->cookKey == second->cookKey) && !(first->buildKey == second->buildKey));
}

} // namespace cook_editor_content_tests_file
