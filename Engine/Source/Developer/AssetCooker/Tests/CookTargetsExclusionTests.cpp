#include "CookTestSupport.h"

#include <AssetCooker/CookProcessor.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>

// 처리기의 의존 판정 시험이다(Docs/Design/AssetSystem 10.2절 "IG1c1 개정"): Skip한 Hard·Soft
// 간선은 진단·excluded 없이 빠지고(그 너머도 닿지 않음) 다른 대상이 Hard로 걸면 대상, Follow한
// Soft는 cookSoftReferences 없이 대상·없으면 경고·NeverCook이면 excluded, bundle 구성원은 판정하지
// 않음, 기본 처리기 타입은 판정하지 않음, 디렉터리·PrimaryAsset 뿌리는 ImportOwner 소유자 판정으로
// 빠지고(부분 쿠킹 디렉터리 인자면 역방향 Build는 넓힘, 소유자가 색인에 없으면 판정 없음) 에셋
// 경로 뿌리는 남음, 처리기 표·프로파일 둘 다 null이면 판정 없음·하나만 주면
// InvalidArgument, 에디터 원천 모드도 같음, 판정 helper 둘.
using namespace rocks;

namespace cook_targets_exclusion_tests_file {

using namespace rocks::cook_test;

namespace {

constexpr StringView StripTagKey = "Strip.Hq";
constexpr StringView FollowTagKey = "Follow.Soft";
constexpr StringView ThroughTagKey = "Through.Soft";

// entry의 key 태그 중 값(AssetId 표준 문자열)이 asset을 가리키는 것이 있는지다.
bool ExclusionTagPoints(const AssetIndexEntry& entry, StringView key, AssetId asset) noexcept {
    for (const PackageTag& tag : entry.tags) {
        if (tag.key.View() != key) {
            continue;
        }

        auto id = AssetId::TryParse(tag.value.View());
        if (id && id.Value() == asset) {
            return true;
        }
    }

    return false;
}

// 시험 처리기다(라이트맵 처리기 IG1c2와 같은 모양): 프로파일이 HQ 라이트맵을 쓰지 않으면 대상 태그
// `Strip.Hq`(값 = 의존 AssetId 표준 문자열)의 의존을 Skip하고, 태그 `Follow.Soft`의 Soft 의존은
// Follow한다.
class StripProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return NuggetProcessorId{Guid{0x5354524950505243ull, 1}, Guid{0x5354524950505256ull, 1}};
    }

    CookDependencyRule
    ClassifyCookDependency(const AssetIndexEntry& entry, const TargetProfile& profile,
                           const PackageDependencyEntry& dependency) const noexcept override {
        if (!profile.highQualityLightmaps &&
            ExclusionTagPoints(entry, StripTagKey, dependency.asset)) {
            return CookDependencyRule::Skip;
        }

        if (ExclusionTagPoints(entry, ThroughTagKey, dependency.asset)) {
            return CookDependencyRule::Through;
        }

        if (dependency.kind == PackageDependencyKind::Soft &&
            ExclusionTagPoints(entry, FollowTagKey, dependency.asset)) {
            return CookDependencyRule::Follow;
        }

        return CookDependencyRule::Default;
    }

    // Build 의존은 entry의 태그 `Through.Soft`·`Follow.Soft`로 답한다.
    CookDependencyRule
    ClassifyBuildDependency(const AssetIndexEntry& entry, const TargetProfile&,
                            const AssetIndexEntry& target) const noexcept override {
        if (ExclusionTagPoints(entry, ThroughTagKey, target.id)) {
            return CookDependencyRule::Through;
        }

        return ExclusionTagPoints(entry, FollowTagKey, target.id) ? CookDependencyRule::Follow
                                                                  : CookDependencyRule::Default;
    }
};

// 장면(Content 상대):
// - L(Maps/Level, TestAsset — 시험 처리기): Hard → H·Q·H2·T, Soft → S·F·FM·FN, 태그 Strip.Hq =
//   H·H2·S·U·T, Follow.Soft = F·FM·FN, bundle Ui = U.
// - O(Other/O, BaseGameAsset — 기본 처리기): Hard → H2, 태그 Strip.Hq = H2(기본 처리기는 보지
//   않는다).
// - H(Lit/H, TestAsset)는 Hard → H3(빠지면 그 너머도 닿지 않는다).
// - T(Maps/LevelTex, TestAsset — PrimaryAsset 규칙 디렉터리 안)는 ImportOwner → L(자료 옆 라이트맵
//   텍스처).
// - F는 있고, FM은 색인에 없고, FN(Never/N)은 neverCook 아래다.
// - R(Lit/R, BaseGameAsset)은 Build → T(부분 쿠킹이 T를 고쳤다고 보면 다시 쿠킹할 에셋).
// - Z(Maps/Orphan, BaseGameAsset)는 ImportOwner → 색인에 없는 id(소유자 판정을 하지 않는다).
constexpr uint64 LevelId = 700;
constexpr uint64 OtherId = 701;
constexpr uint64 HqId = 702;
constexpr uint64 KeepId = 703;
constexpr uint64 SharedId = 704;
constexpr uint64 SoftId = 705;
constexpr uint64 MemberId = 706;
constexpr uint64 BeyondId = 707;
constexpr uint64 FollowId = 708;
constexpr uint64 FollowMissingId = 709;
constexpr uint64 FollowNeverId = 710;
constexpr uint64 TextureId = 711;
constexpr uint64 ReverseId = 712;
constexpr uint64 OrphanId = 713;
constexpr uint64 MissingOwnerId = 714;
const uint64 TextIds[] = {HqId,     SharedId,        SoftId,        MemberId,
                          FollowId, FollowMissingId, FollowNeverId, TextureId};
const Dep LevelDeps[] = {
    {HqId, K::Hard},   {KeepId, K::Hard},   {SharedId, K::Hard},        {TextureId, K::Hard},
    {SoftId, K::Soft}, {FollowId, K::Soft}, {FollowMissingId, K::Soft}, {FollowNeverId, K::Soft}};
const Dep OtherDeps[] = {{SharedId, K::Hard}};
const Dep HqDeps[] = {{BeyondId, K::Hard}};
const Dep TextureDeps[] = {{LevelId, K::ImportOwner}};
const Dep ReverseDeps[] = {{TextureId, K::Build}};
const Dep OrphanDeps[] = {{MissingOwnerId, K::ImportOwner}};
constexpr usize ExclusionFileCount = 13;

bool BuildScene(CookScene& scene, const IdTexts& ids, StringView prefix) noexcept {
    const PackageTagInput levelTags[] = {
        {"Bundle.Ui", ids(MemberId)},      {StripTagKey, ids(HqId)},
        {StripTagKey, ids(SharedId)},      {StripTagKey, ids(SoftId)},
        {StripTagKey, ids(MemberId)},      {StripTagKey, ids(TextureId)},
        {FollowTagKey, ids(FollowId)},     {FollowTagKey, ids(FollowMissingId)},
        {FollowTagKey, ids(FollowNeverId)}};
    const PackageTagInput otherTags[] = {{StripTagKey, ids(SharedId)}};
    Array<String> files(scene.env.allocator);
    const StringView names[ExclusionFileCount] = {
        "Maps/Level.rasset", "Other/O.rasset", "Lit/H.rasset",         "Lit/Q.rasset",
        "Lit/H2.rasset",     "Lit/S.rasset",   "UI/U.rasset",          "Lit/H3.rasset",
        "Lit/F.rasset",      "Never/N.rasset", "Maps/LevelTex.rasset", "Lit/R.rasset",
        "Maps/Orphan.rasset"};
    if (!files.TryReserve(ExclusionFileCount)) {
        return false;
    }

    for (const StringView name : names) {
        String file(scene.env.allocator);
        if (!file.TryAppend(prefix) || !file.TryAppend(name) || !files.TryPushBack(Move(file))) {
            return false;
        }
    }

    const Node nodes[] = {{files[0].View(), LevelId, NodeType::Test, LevelDeps, levelTags},
                          {files[1].View(), OtherId, NodeType::Base, OtherDeps, otherTags},
                          {files[2].View(), HqId, NodeType::Test, HqDeps},
                          {files[3].View(), KeepId},
                          {files[4].View(), SharedId},
                          {files[5].View(), SoftId},
                          {files[6].View(), MemberId},
                          {files[7].View(), BeyondId},
                          {files[8].View(), FollowId},
                          {files[9].View(), FollowNeverId},
                          {files[10].View(), TextureId, NodeType::Test, TextureDeps},
                          {files[11].View(), ReverseId, NodeType::Base, ReverseDeps},
                          {files[12].View(), OrphanId, NodeType::Base, OrphanDeps}};
    return scene.Build(nodes);
}

struct ExclusionScene {
    explicit ExclusionScene(AssetEnv& sceneEnv, bool withEngine = false) noexcept
        : scene(sceneEnv, withEngine), ids(sceneEnv.allocator, TextIds),
          table(sceneEnv.allocator, sceneEnv.types, fallback), profile(sceneEnv.allocator) {
        ready =
            ids.ready &&
            BuildScene(scene, ids, withEngine ? StringView("Project/Content/") : StringView()) &&
            table.Register(IdOf<TestAsset>(), strip) && profile.id.TryAssign("Android") &&
            ApplySettings(true);
    }

    // alwaysCook O, PrimaryAsset 규칙 TestAsset(/Game/Maps/), neverCook /Game/Never/다.
    // withPrimary가 거짓이면 PrimaryAsset 규칙을 두지 않는다.
    bool ApplySettings(bool withPrimary) noexcept {
        scene.ResetSettings();
        const StringView maps[] = {"/Game/Maps/"};
        return Push(scene.settings.alwaysCook, "/Game/Other/O") &&
               Push(scene.settings.neverCook, "/Game/Never/") &&
               (!withPrimary || AddRule(scene.settings, "TestAsset", maps));
    }

    CookTargetRequest Request(Span<const StringView> paths = {}) noexcept {
        CookTargetRequest request = scene.Request(paths);
        request.processors = &table;
        request.profile = &profile;
        return request;
    }

    CookScene scene;
    IdTexts ids;
    DefaultCookProcessor fallback;
    StripProcessor strip;
    CookProcessorTable table;
    TargetProfile profile;
    bool ready = false;
};

// Follow한 FM이 색인에 없다는 경고다(L이 참조자).
const ExpectedDiagnostic FollowMissing[] = {
    {AssetDiagnosticCode::MissingDependency, true, LevelId, FollowMissingId, 0}};

} // namespace

// HQ를 쓰는 프로파일은 Strip 태그를 판정하지 않는다 — Follow한 F는 cookSoftReferences 없이 대상,
// FM은 경고, FN은 excluded이고 Soft S는 대상이 아니다. HQ를 쓰지 않으면 L이 표시한 H(와 그 너머
// H3)·T는 대상이 아니고 진단·excluded도 늘지 않는다(T는 PrimaryAsset 규칙 뿌리지만 소유자 L이
// Skip한다). H2는 O(기본 처리기)가 Hard로 걸어 대상이다. 표시하지 않은 Q와 bundle 구성원 U는
// 남는다. 처리기 표·프로파일이 둘 다 null이면 판정하지 않는다(Follow도 없다).
TEST(CookTargets_ProfileExclusion) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ExclusionScene scene(env);
    REQUIRE(scene.ready);
    CookTargetSet out(env.allocator);
    const uint64 never[] = {FollowNeverId};

    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 everything[] = {LevelId,  OtherId,  HqId,     KeepId,   SharedId,
                                 MemberId, BeyondId, FollowId, TextureId};
    CHECK(SameTargets(out, everything));
    CHECK(SameDiagnostics(out.diagnostics, FollowMissing) && SameIds(out.excluded, never));
    const CookTarget* texture = TargetOf(out, TextureId);
    CHECK(texture != nullptr && texture->primary);

    scene.profile.highQualityLightmaps = false;
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 stripped[] = {LevelId, OtherId, KeepId, SharedId, MemberId, FollowId};
    CHECK(SameTargets(out, stripped));
    CHECK(SameDiagnostics(out.diagnostics, FollowMissing) && SameIds(out.excluded, never));
    const CookTarget* level = TargetOf(out, LevelId);
    REQUIRE(level != nullptr && level->primary && level->bundles.Size() == 1);
    const uint64 ui[] = {MemberId};
    CHECK(SameIds(level->bundles[0].members, ui));

    // O가 없으면 H2도 빠진다(L의 간선만 남는다).
    scene.scene.settings.alwaysCook.Clear();
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 levelOnly[] = {LevelId, KeepId, MemberId, FollowId};
    CHECK(SameTargets(out, levelOnly) && SameDiagnostics(out.diagnostics, FollowMissing));

    // 둘 다 null이면 판정하지 않는다(대상 규칙만 본다 — Soft는 cookSoftReferences가 없어 F도
    // 따라가지 않는다).
    CookTargetRequest plain = scene.scene.Request();
    REQUIRE(ComputeCookTargets(env.allocator, plain, out));
    const uint64 unfiltered[] = {LevelId, HqId, KeepId, SharedId, MemberId, BeyondId, TextureId};
    CHECK(SameTargets(out, unfiltered) && out.diagnostics.IsEmpty() && out.excluded.IsEmpty());
}

// cookSoftReferences의 Soft 간선도 Skip이면 뺀다. HQ를 쓰면 Soft 대상 S가 들어온다. Follow한
// 간선의 진단은 cookSoftReferences와 같다(한 번만).
TEST(CookTargets_ProfileExclusionSoft) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ExclusionScene scene(env);
    REQUIRE(scene.ready);
    scene.scene.settings.cookSoftReferences = true;
    CookTargetSet out(env.allocator);
    const uint64 never[] = {FollowNeverId};

    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 withSoft[] = {LevelId, OtherId,  HqId,     KeepId,   SharedId,
                               SoftId,  MemberId, BeyondId, FollowId, TextureId};
    CHECK(SameTargets(out, withSoft));
    CHECK(SameDiagnostics(out.diagnostics, FollowMissing) && SameIds(out.excluded, never));

    scene.profile.highQualityLightmaps = false;
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 stripped[] = {LevelId, OtherId, KeepId, SharedId, MemberId, FollowId};
    CHECK(SameTargets(out, stripped));
    CHECK(SameDiagnostics(out.diagnostics, FollowMissing) && SameIds(out.excluded, never));
}

// 디렉터리 뿌리(alwaysCook·부분 쿠킹 인자)가 품은 T는 소유자 L이 Skip하면 넣지 않는다(진단 없음).
// 부분 쿠킹 디렉터리 인자면 T를 Build로 쓰는 R은 역방향으로 넓힌다(alwaysCook 디렉터리는 넓히지
// 않는다). 소유자가 색인에 없는 Z는 판정하지 않고 디렉터리 뿌리다. 에셋 경로로 명시한 뿌리는
// 판정하지 않는다(명시한 쪽이 이긴다). PrimaryAsset 규칙이 없어 L의 bundle 구성원 U는 따라오지
// 않는다.
TEST(CookTargets_ProfileExclusionOwnerRoots) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ExclusionScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(scene.ApplySettings(false));
    REQUIRE(Push(scene.scene.settings.alwaysCook, "/Game/Maps/"));
    scene.profile.highQualityLightmaps = false;
    CookTargetSet out(env.allocator);

    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 stripped[] = {LevelId, OtherId, KeepId, SharedId, FollowId, OrphanId};
    CHECK(SameTargets(out, stripped) && SameDiagnostics(out.diagnostics, FollowMissing));

    // HQ를 쓰면 디렉터리가 T를 넣는다.
    scene.profile.highQualityLightmaps = true;
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 everything[] = {LevelId,  OtherId,  HqId,      KeepId,  SharedId,
                                 BeyondId, FollowId, TextureId, OrphanId};
    CHECK(SameTargets(out, everything));

    // 에셋 경로 뿌리는 남는다.
    scene.profile.highQualityLightmaps = false;
    REQUIRE(Push(scene.scene.settings.alwaysCook, "/Game/Maps/LevelTex"));
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 explicitRoot[] = {LevelId,  OtherId,   KeepId,  SharedId,
                                   FollowId, TextureId, OrphanId};
    CHECK(SameTargets(out, explicitRoot) && SameDiagnostics(out.diagnostics, FollowMissing));

    // 부분 쿠킹의 디렉터리 인자도 같고 T의 역방향 Build R은 넓힌다(에셋 경로 인자는 남는다).
    REQUIRE(scene.ApplySettings(false));
    const StringView directory[] = {"/Game/Maps/"};
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(directory), out));
    const uint64 partial[] = {LevelId, KeepId, FollowId, ReverseId, OrphanId};
    CHECK(SameTargets(out, partial) && SameDiagnostics(out.diagnostics, FollowMissing));

    const StringView asset[] = {"/Game/Maps/LevelTex"};
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(asset), out));
    const uint64 textureOnly[] = {TextureId, ReverseId};
    CHECK(SameTargets(out, textureOnly) && out.diagnostics.IsEmpty());

    // 처리기 표가 없으면 판정하지 않는다.
    REQUIRE(ComputeCookTargets(env.allocator, scene.scene.Request(directory), out));
    const uint64 unjudged[] = {LevelId,  HqId,      KeepId,    SharedId,
                               BeyondId, TextureId, ReverseId, OrphanId};
    CHECK(SameTargets(out, unjudged) && out.diagnostics.IsEmpty());
}

// 에디터 원천 모드도 같은 판정이다(원천은 호스트 프로파일로 쿠킹한다). 원천은 neverCook을 보지 않고
// Soft를 따라가지 않지만 Follow한 Soft는 따라간다.
TEST(CookTargets_ProfileExclusionEditorSource) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ExclusionScene scene(env, true);
    REQUIRE(scene.ready);
    scene.profile.highQualityLightmaps = false;
    const StringView paths[] = {"/Game/Maps/Level"};
    CookTargetRequest request = scene.Request(paths);
    request.mode = CookTargetMode::EditorSource;
    CookTargetSet out(env.allocator);
    REQUIRE(ComputeCookTargets(env.allocator, request, out));
    const uint64 stripped[] = {LevelId, KeepId, MemberId, FollowId, FollowNeverId};
    CHECK(SameTargets(out, stripped) && SameDiagnostics(out.diagnostics, FollowMissing));

    scene.profile.highQualityLightmaps = true;
    REQUIRE(ComputeCookTargets(env.allocator, request, out));
    const uint64 everything[] = {LevelId,  HqId,     KeepId,        SharedId, MemberId,
                                 BeyondId, FollowId, FollowNeverId, TextureId};
    CHECK(SameTargets(out, everything) && SameDiagnostics(out.diagnostics, FollowMissing));
}

// 처리기 표와 프로파일 중 하나만 주면 InvalidArgument이고 out은 빈다.
TEST(CookTargets_ProfileExclusionRejects) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ExclusionScene scene(env);
    REQUIRE(scene.ready);
    CookTargetSet out(env.allocator);
    REQUIRE(out.diagnostics.TryPushBack(CookDiagnostic{}));

    CookTargetRequest tableOnly = scene.Request();
    tableOnly.profile = nullptr;
    auto rejected = ComputeCookTargets(env.allocator, tableOnly, out);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
    CHECK(out.targets.IsEmpty() && out.diagnostics.IsEmpty());

    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    REQUIRE(!out.targets.IsEmpty() && !out.diagnostics.IsEmpty());
    CookTargetRequest profileOnly = scene.Request();
    profileOnly.processors = nullptr;
    rejected = ComputeCookTargets(env.allocator, profileOnly, out);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
    CHECK(out.targets.IsEmpty() && out.diagnostics.IsEmpty());
}

// 판정 helper 둘이다: 처리기 찾기(표 없음·타입 0은 null, 등록 타입은 그 처리기, 그 밖은 기본
// 처리기)와 간선 판정(Hard는 Skip이 아니면, Soft는 Follow이거나 followSoft이고 Skip이 아니면,
// 그 밖의 간선은 늘 None, 처리기나 프로파일이 없으면 Default).
TEST(CookTargets_DependencyClassifierHelpers) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ExclusionScene scene(env);
    REQUIRE(scene.ready);
    auto levelFound = scene.scene.index.FindById(FixedId(LevelId));
    auto otherFound = scene.scene.index.FindById(FixedId(OtherId));
    REQUIRE(levelFound && otherFound);
    const AssetIndexEntry& level = *levelFound.Value();

    auto none = FindCookDependencyClassifier(nullptr, level);
    CHECK(none && none.Value() == nullptr);
    AssetIndexEntry untyped(env.allocator);
    auto zero = FindCookDependencyClassifier(&scene.table, untyped);
    CHECK(zero && zero.Value() == nullptr);
    auto strip = FindCookDependencyClassifier(&scene.table, level);
    CHECK(strip && strip.Value() == &scene.strip);
    auto fallback = FindCookDependencyClassifier(&scene.table, *otherFound.Value());
    CHECK(fallback && fallback.Value() == &scene.fallback);

    const CookProcessor* classifier = &scene.strip;
    const TargetProfile* profile = &scene.profile;
    const PackageDependencyEntry hq{FixedId(HqId), K::Hard};
    const PackageDependencyEntry soft{FixedId(SoftId), K::Soft};
    const PackageDependencyEntry follow{FixedId(FollowId), K::Soft};
    CHECK(CookDependencyFollowed(classifier, profile, level, hq, false) ==
          CookDependencyReach::Target);
    CHECK(CookDependencyFollowed(classifier, profile, level, soft, false) ==
          CookDependencyReach::None);
    CHECK(CookDependencyFollowed(classifier, profile, level, soft, true) ==
          CookDependencyReach::Target);
    CHECK(CookDependencyFollowed(classifier, profile, level, follow, false) ==
          CookDependencyReach::Target);

    scene.profile.highQualityLightmaps = false;
    CHECK(CookDependencyFollowed(classifier, profile, level, hq, false) ==
          CookDependencyReach::None);
    CHECK(CookDependencyFollowed(classifier, profile, level, soft, true) ==
          CookDependencyReach::None);
    CHECK(CookDependencyFollowed(nullptr, profile, level, hq, false) ==
          CookDependencyReach::Target);
    CHECK(CookDependencyFollowed(classifier, nullptr, level, hq, false) ==
          CookDependencyReach::Target);
    CHECK(CookDependencyFollowed(nullptr, profile, level, follow, false) ==
          CookDependencyReach::None);

    // 그 밖의 간선은 묻지 않는다(Follow로 표시돼도 거짓).
    const K others[] = {K::EditorOnly, K::Build, K::ImportOwner};
    for (const K kind : others) {
        const PackageDependencyEntry edge{FixedId(FollowId), kind};
        CHECK(CookDependencyFollowed(classifier, profile, level, edge, true) ==
              CookDependencyReach::None);
    }
}

namespace {

// 거쳐 가는 간선(CookDependencyRule::Through)의 장면이다:
// - L(Maps/L, TestAsset): Soft → D(태그 Through.Soft = D). O(Other/O, BaseGameAsset): Hard → D.
// - D(Data/D, TestAsset): Hard → T·색인에 없는 X.
constexpr uint64 PassLevelId = 720;
constexpr uint64 PassOtherId = 721;
constexpr uint64 PassDataId = 722;
constexpr uint64 PassTextureId = 723;
constexpr uint64 PassMissingId = 724;
const uint64 PassTextIds[] = {PassDataId};
const Dep PassLevelDeps[] = {{PassDataId, K::Soft}};
const Dep PassOtherDeps[] = {{PassDataId, K::Hard}};
const Dep PassDataDeps[] = {{PassTextureId, K::Hard}, {PassMissingId, K::Hard}};

struct PassScene {
    explicit PassScene(AssetEnv& sceneEnv, bool withData = true) noexcept
        : scene(sceneEnv, false), ids(sceneEnv.allocator, PassTextIds),
          table(sceneEnv.allocator, sceneEnv.types, fallback), profile(sceneEnv.allocator) {
        const PackageTagInput tags[] = {{ThroughTagKey, ids(PassDataId)}};
        const Node nodes[] = {{"Maps/L.rasset", PassLevelId, NodeType::Test, PassLevelDeps, tags},
                              {"Other/O.rasset", PassOtherId, NodeType::Base, PassOtherDeps},
                              {"Data/T.rasset", PassTextureId},
                              {"Data/D.rasset", PassDataId, NodeType::Test, PassDataDeps}};
        const Span<const Node> all(nodes);
        ready = ids.ready && scene.Build(withData ? all : all.Left(all.Size() - 1)) &&
                table.Register(IdOf<TestAsset>(), strip) && profile.id.TryAssign("Windows");
    }

    // roots를 차례로 늘 쿠킹한다.
    bool Compute(Span<const StringView> roots, CookTargetSet& out) noexcept {
        scene.settings.alwaysCook.Clear();
        for (const StringView root : roots) {
            if (!Push(scene.settings.alwaysCook, root)) {
                return false;
            }
        }

        return ComputeCookTargets(scene.env.allocator, Request(), out).IsOk();
    }

    CookTargetRequest Request(Span<const StringView> paths = {}) noexcept {
        CookTargetRequest request = scene.Request(paths);
        request.processors = &table;
        request.profile = &profile;
        return request;
    }

    CookScene scene;
    IdTexts ids;
    DefaultCookProcessor fallback;
    StripProcessor strip;
    CookProcessorTable table;
    TargetProfile profile;
    bool ready = false;
};

} // namespace

// 거쳐 간 에셋 D는 대상이 아니고 그 의존 T는 대상이다. 다른 간선이 D를 걸면 어느 쪽이 먼저
// 닿아도 대상이고, D의 의존 진단은 한 번이다.
TEST(CookTargets_ThroughDependency) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PassScene pass(env);
    REQUIRE(pass.ready);
    CookTargetSet out(env.allocator);
    const ExpectedDiagnostic missing[] = {
        {AssetDiagnosticCode::MissingDependency, false, PassDataId, PassMissingId, 0}};
    const uint64 passed[] = {PassLevelId, PassTextureId};
    const uint64 all[] = {PassLevelId, PassOtherId, PassDataId, PassTextureId};
    const StringView level[] = {"/Game/Maps/L"};
    const StringView levelFirst[] = {"/Game/Maps/L", "/Game/Other/O"};
    const StringView otherFirst[] = {"/Game/Other/O", "/Game/Maps/L"};
    const StringView withFolder[] = {"/Game/Maps/L", "/Game/Data/"};
    for (const bool followSoft : {false, true}) {
        pass.scene.settings.cookSoftReferences = followSoft;
        REQUIRE(pass.Compute(level, out));
        CHECK(SameTargets(out, passed) && SameDiagnostics(out.diagnostics, missing));
        REQUIRE(pass.Compute(levelFirst, out));
        CHECK(SameTargets(out, all) && SameDiagnostics(out.diagnostics, missing));
        REQUIRE(pass.Compute(otherFirst, out));
        CHECK(SameTargets(out, all) && SameDiagnostics(out.diagnostics, missing));
    }

    // 폴더로 정하면 대상이다.
    REQUIRE(pass.Compute(withFolder, out));
    const uint64 folder[] = {PassLevelId, PassDataId, PassTextureId};
    CHECK(SameTargets(out, folder) && SameDiagnostics(out.diagnostics, missing));

    // 에디터 원천도 같다.
    CookTargetRequest source = pass.Request(level);
    source.mode = CookTargetMode::EditorSource;
    REQUIRE(ComputeCookTargets(env.allocator, source, out));
    CHECK(SameTargets(out, passed) && SameDiagnostics(out.diagnostics, missing));

    // NeverCook이면 거쳐 가지도 않는다.
    REQUIRE(Push(pass.scene.settings.neverCook, "/Game/Data/D"));
    REQUIRE(pass.Compute(level, out));
    const uint64 levelOnly[] = {PassLevelId};
    const uint64 never[] = {PassDataId};
    CHECK(SameTargets(out, levelOnly) && out.diagnostics.IsEmpty() && SameIds(out.excluded, never));
}

// 거쳐 간 에셋이 들어 있던 옛 매니페스트로 부분 쿠킹한다. 그 항목은 색인에 있으므로 대상으로
// 남고, 전체 쿠킹이 뺀다.
TEST(CookTargets_ThroughPartialCook) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PassScene pass(env);
    REQUIRE(pass.ready);
    CookedManifest existing(env.allocator);
    for (const uint64 id : {PassLevelId, PassDataId, PassTextureId}) {
        CookedManifestEntry entry(env.allocator);
        entry.asset = FixedId(id);
        REQUIRE(existing.entries.TryPushBack(Move(entry)));
    }

    const StringView level[] = {"/Game/Maps/L"};
    CookTargetRequest request = pass.Request(level);
    request.existing = &existing;
    CookTargetSet out(env.allocator);
    REQUIRE(ComputeCookTargets(env.allocator, request, out));
    const uint64 kept[] = {PassLevelId, PassDataId, PassTextureId};
    CHECK((SameTargets(out, kept) && out.removed.IsEmpty()));
    REQUIRE(pass.Compute(level, out));
    const uint64 passed[] = {PassLevelId, PassTextureId};
    CHECK(SameTargets(out, passed));
}

namespace {

// 굽기 결과가 든 폴더의 장면이다(모두 Maps 아래):
// - Data(TestAsset, 도구가 만듦): Soft → Level(태그 Through.Soft)·Mesh(태그 Strip.Hq).
// - Level: Hard → Mesh. Level·Mesh·Old의 소유자는 Data이고 Data는 Old를 가리키지 않는다.
// - Model(TestAsset, 임포트한 것)과 그 출력 Skin. Model은 Skin을 가리키지 않는다.
// - Tool(DerivedGameAsset — 규칙으로는 뿌리가 되지 않는 타입).
constexpr uint64 BakeDataId = 740;
constexpr uint64 BakeLevelId = 741;
constexpr uint64 BakeMeshId = 742;
constexpr uint64 BakeOldId = 743;
constexpr uint64 BakeModelId = 744;
constexpr uint64 BakeSkinId = 745;
constexpr uint64 BakeToolId = 746;
const uint64 BakeTextIds[] = {BakeLevelId, BakeMeshId};
const Dep BakeDataDeps[] = {{BakeLevelId, K::Soft}, {BakeMeshId, K::Soft}};
const Dep BakeLevelDeps[] = {{BakeMeshId, K::Hard}, {BakeDataId, K::ImportOwner}};
const Dep BakeOwnedDeps[] = {{BakeDataId, K::ImportOwner}};
const Dep BakeSkinDeps[] = {{BakeModelId, K::ImportOwner}};

} // namespace

// 디렉터리로 닿은 굽기 결과다(Docs/Design/Hlod 5.5절): 거쳐 가는 간선의 에셋, 도구가 만든 소유자가
// 더는 가리키지 않는 에셋, 도구가 읽는 타입은 뿌리가 되지 않는다. 다른 간선이 닿거나 경로로 정하면
// 대상이고, 임포트한 소유자가 가리키지 않는 출력은 남는다.
TEST(CookTargets_BakedFolder) {
    AssetEnv env;
    REQUIRE(env.Ready());
    IdTexts ids(env.allocator, BakeTextIds);
    REQUIRE(ids.ready);
    const PackageTagInput tags[] = {{ThroughTagKey, ids(BakeLevelId)},
                                    {StripTagKey, ids(BakeMeshId)}};
    const Node nodes[] = {
        {"Maps/Data.rasset", BakeDataId, NodeType::Test, BakeDataDeps, tags, true},
        {"Maps/Level.rasset", BakeLevelId, NodeType::Base, BakeLevelDeps},
        {"Maps/Mesh.rasset", BakeMeshId, NodeType::Base, BakeOwnedDeps},
        {"Maps/Old.rasset", BakeOldId, NodeType::Base, BakeOwnedDeps},
        {"Maps/Model.rasset", BakeModelId},
        {"Maps/Skin.rasset", BakeSkinId, NodeType::Base, BakeSkinDeps},
        {"Maps/Tool.rasset", BakeToolId, NodeType::Derived}};
    CookScene scene(env);
    REQUIRE(scene.Build(nodes));
    DefaultCookProcessor fallback;
    StripProcessor strip;
    const ToolInputCookProcessor tool;
    CookProcessorTable table(env.allocator, env.types, fallback);
    REQUIRE(table.Register(IdOf<TestAsset>(), strip));
    REQUIRE(table.Register(IdOf<DerivedGameAsset>(), tool));
    TargetProfile profile(env.allocator);
    REQUIRE(profile.id.TryAssign("Windows"));
    profile.highQualityLightmaps = false;
    const auto compute = [&](Span<const StringView> paths, CookTargetSet& out) noexcept {
        CookTargetRequest request = scene.Request(paths);
        request.processors = &table;
        request.profile = &profile;
        return ComputeCookTargets(env.allocator, request, out).IsOk();
    };

    REQUIRE(Push(scene.settings.alwaysCook, "/Game/Maps/"));
    CookTargetSet out(env.allocator);
    // Mesh는 거쳐 간 Level의 Hard로 대상이다.
    const uint64 expected[] = {BakeDataId, BakeMeshId, BakeModelId, BakeSkinId};
    REQUIRE(compute({}, out));
    CHECK(SameTargets(out, expected) && out.diagnostics.IsEmpty() && out.excluded.IsEmpty());
    const StringView directory[] = {"/Game/Maps/"};
    REQUIRE(compute(directory, out));
    CHECK(SameTargets(out, expected) && out.diagnostics.IsEmpty());

    // PrimaryAsset 규칙으로 고른 것도 같다.
    scene.ResetSettings();
    REQUIRE(AddRule(scene.settings, "BaseGameAsset", directory));
    REQUIRE(compute({}, out));
    const uint64 byRule[] = {BakeSkinId};
    CHECK(SameTargets(out, byRule) && out.diagnostics.IsEmpty());

    // 경로로 정한 에셋은 그대로 대상이다.
    scene.ResetSettings();
    REQUIRE(Push(scene.settings.alwaysCook, "/Game/Maps/Old") &&
            Push(scene.settings.alwaysCook, "/Game/Maps/Tool"));
    REQUIRE(compute({}, out));
    const uint64 named[] = {BakeOldId, BakeToolId};
    CHECK(SameTargets(out, named) && out.diagnostics.IsEmpty());
}

// 없는 대상의 진단은 Soft와 같은 경고다.
TEST(CookTargets_ThroughMissingAsset) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PassScene pass(env, false);
    REQUIRE(pass.ready);
    CookTargetSet out(env.allocator);
    const StringView level[] = {"/Game/Maps/L"};
    const uint64 levelOnly[] = {PassLevelId};
    REQUIRE(pass.Compute(level, out));
    const ExpectedDiagnostic missing[] = {
        {AssetDiagnosticCode::MissingDependency, true, PassLevelId, PassDataId, 0}};
    CHECK(SameTargets(out, levelOnly) && SameDiagnostics(out.diagnostics, missing));
}

namespace {

// Build 간선의 장면이다(AssetSystem 10.2절 "Build 간선" — 머티리얼, 함수, 텍스처의 모양):
// - M(Maps/M): Build → F·P·Y. F(Data/F): Build → G·T·P. G(Data/G): Build → F·T2.
// - 태그: M은 F를 거쳐 가고, F는 G를 거쳐 가고 T를 따라가고, G는 F를 거쳐 가고 T2를 따라간다. P는
//   아무도 표시하지 않는다. Y는 색인에 없다.
constexpr uint64 BuildMaterialId = 740;
constexpr uint64 BuildOuterId = 741;
constexpr uint64 BuildInnerId = 742;
constexpr uint64 BuildTextureId = 743;
constexpr uint64 BuildInnerTextureId = 744;
constexpr uint64 BuildPlainId = 745;
constexpr uint64 BuildMissingId = 746;
const uint64 BuildTextIds[] = {BuildOuterId, BuildInnerId, BuildTextureId, BuildInnerTextureId};
const Dep BuildMaterialDeps[] = {
    {BuildOuterId, K::Build}, {BuildPlainId, K::Build}, {BuildMissingId, K::Build}};
const Dep BuildOuterDeps[] = {
    {BuildInnerId, K::Build}, {BuildTextureId, K::Build}, {BuildPlainId, K::Build}};
const Dep BuildInnerDeps[] = {{BuildOuterId, K::Build}, {BuildInnerTextureId, K::Build}};

} // namespace

// Build 간선은 처리기가 답할 때만 따라간다. 거쳐 가는 에셋은 쿠킹에서 빠지는 에셋이어도 그 너머를
// 넣는다. 따라간 에셋이 NeverCook이면 Hard처럼 오류다. 에디터 원천도 같다.
TEST(CookTargets_BuildDependencies) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookScene scene(env, false);
    const IdTexts ids(env.allocator, BuildTextIds);
    REQUIRE(ids.ready);
    const PackageTagInput materialTags[] = {{ThroughTagKey, ids(BuildOuterId)}};
    const PackageTagInput outerTags[] = {{FollowTagKey, ids(BuildTextureId)},
                                         {ThroughTagKey, ids(BuildInnerId)}};
    const PackageTagInput innerTags[] = {{FollowTagKey, ids(BuildInnerTextureId)},
                                         {ThroughTagKey, ids(BuildOuterId)}};
    const Node nodes[] = {
        {"Maps/M.rasset", BuildMaterialId, NodeType::Test, BuildMaterialDeps, materialTags},
        {"Data/F.rasset", BuildOuterId, NodeType::Test, BuildOuterDeps, outerTags},
        {"Data/G.rasset", BuildInnerId, NodeType::Test, BuildInnerDeps, innerTags},
        {"Tex/T.rasset", BuildTextureId},
        {"Tex/T2.rasset", BuildInnerTextureId},
        {"Tex/P.rasset", BuildPlainId}};
    REQUIRE(scene.Build(nodes));
    REQUIRE(Push(scene.settings.alwaysCook, "/Game/Maps/M"));

    DefaultCookProcessor fallback;
    StripProcessor strip;
    CookProcessorTable table(env.allocator, env.types, fallback);
    TargetProfile profile(env.allocator);
    REQUIRE(table.Register(IdOf<TestAsset>(), strip) && profile.id.TryAssign("Windows"));
    CookTargetRequest request = scene.Request();
    CookTargetSet out(env.allocator);
    const uint64 alone[] = {BuildMaterialId};
    REQUIRE(ComputeCookTargets(env.allocator, request, out));
    CHECK(SameTargets(out, alone) && out.diagnostics.IsEmpty());

    request.processors = &table;
    request.profile = &profile;
    const uint64 reached[] = {BuildMaterialId, BuildTextureId, BuildInnerTextureId};
    REQUIRE(ComputeCookTargets(env.allocator, request, out));
    CHECK(SameTargets(out, reached) && out.diagnostics.IsEmpty());

    const StringView paths[] = {"/Game/Maps/M"};
    CookTargetRequest source = scene.Request(paths);
    source.processors = &table;
    source.profile = &profile;
    source.mode = CookTargetMode::EditorSource;
    REQUIRE(ComputeCookTargets(env.allocator, source, out));
    CHECK(SameTargets(out, reached) && out.diagnostics.IsEmpty());

    REQUIRE(Push(scene.settings.neverCook, "/Game/Data/"));
    REQUIRE(ComputeCookTargets(env.allocator, request, out));
    CHECK(SameTargets(out, reached) && out.diagnostics.IsEmpty() && out.excluded.IsEmpty());

    REQUIRE(Push(scene.settings.neverCook, "/Game/Tex/T2"));
    REQUIRE(ComputeCookTargets(env.allocator, request, out));
    const uint64 withoutInner[] = {BuildMaterialId, BuildTextureId};
    const ExpectedDiagnostic never[] = {
        {AssetDiagnosticCode::NeverCookReferenced, false, BuildInnerId, BuildInnerTextureId, 0}};
    CHECK(SameTargets(out, withoutInner) && SameDiagnostics(out.diagnostics, never));

    // 색인을 주지 않으면 따라가지 않는다.
    auto material = scene.index.FindById(FixedId(BuildMaterialId));
    REQUIRE(material);
    const PackageDependencyEntry edge{FixedId(BuildOuterId), K::Build};
    const PackageDependencyEntry missing{FixedId(BuildMissingId), K::Build};
    CHECK(CookDependencyFollowed(&strip, &profile, *material.Value(), edge, true) ==
          CookDependencyReach::None);
    CHECK(CookDependencyFollowed(&strip, &profile, *material.Value(), edge, true, &scene.index) ==
          CookDependencyReach::Through);
    CHECK(CookDependencyFollowed(&strip, &profile, *material.Value(), missing, true,
                                 &scene.index) == CookDependencyReach::None);
}

} // namespace cook_targets_exclusion_tests_file
