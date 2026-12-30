#include "CookTestSupport.h"

#include <AssetCooker/CookLocalizedVariants.h>
#include <AssetCooker/CookProcessor.h>
#include <TestSupport/NFailAllocator.h>

// 쿠커의 언어별 에셋 판 시험이다(Docs/Design/Localization 6.5절 "LZ5d2b 구현 규칙"): 지정 언어
// 판이 원본과 함께 대상이 되고 판의 의존도 따라간다, 상위 언어 폴더(`ko-KR` 지정 → `ko` 폴더)와
// 확장형 폴더(`ko` 지정 → `ko-KR` 폴더),
// 지정 밖 언어 판(디렉터리는 조용히·에셋 경로 지정 경고·Hard 오류), 원본이 대상이 아니면 판 없음,
// 판을 직접 지정하면 판만, 빈 언어 목록, 경로·언어 폴더 오류 InvalidPath, 원본 없음 InvalidPath,
// 같은 경로 원본 DuplicatePath, 타입 다름 TypeMismatch, neverCook 판, 원본이 neverCook·
// `/Engine/Editor/`로 빠지는 판, 같은 id 판 DuplicateAssetId, 판을 둘 수 없는 형식(LZ5d2c)
// LocalizedVariantTypeNotSupported, `/Engine` 판은 `/Engine` 원본, 에디터
// 원천 모드는 판을 넣지 않음. 짝 테이블(FillCookedLocalizedVariants): 행·순서·경로 키 대소문자·
// 원본 없는 판·원본 경로 키 둘·판 경로 키 둘·판이 아닌 항목·논리 경로가 아닌 힌트·타입이 다른
// 짝도 행·할당 실패.
using namespace rocks;

namespace cook_targets_localized_tests_file {

using namespace rocks::cook_test;

namespace {

constexpr uint64 LevelId = 10;
constexpr uint64 JaRefId = 11;
constexpr uint64 IntroId = 20;
constexpr uint64 IntroKoId = 21;
constexpr uint64 KoExtraId = 22;
constexpr uint64 IntroJaId = 23;
constexpr uint64 IntroPtId = 24;
constexpr uint64 IntroPtBrId = 25;
constexpr uint64 OtherId = 26;
constexpr uint64 OtherKoId = 27;
constexpr uint64 IntroKoKrId = 28;

const Dep LevelDeps[] = {{IntroId, K::Hard}};
const Dep JaRefDeps[] = {{IntroJaId, K::Hard}};
const Dep IntroKoDeps[] = {{KoExtraId, K::Hard}};

// 판 장면이다: Level → Intro(Hard), Intro의 판 ko(→ KoExtra Hard)·ko-KR·ja·pt·pt-BR, 아무도 걸지
// 않는 Other와 그 판 ko, ja 판을 Hard로 거는 JaRef.
bool BuildVariantScene(CookScene& scene) noexcept {
    const Node nodes[] = {
        {"Maps/Level.rasset", LevelId, NodeType::Test, LevelDeps},
        {"Maps/JaRef.rasset", JaRefId, NodeType::Test, JaRefDeps},
        {"Audio/Intro.rasset", IntroId},
        {"Localized/ko/Audio/Intro.rasset", IntroKoId, NodeType::Test, IntroKoDeps},
        {"Audio/KoExtra.rasset", KoExtraId},
        {"Localized/ko-KR/Audio/Intro.rasset", IntroKoKrId},
        {"Localized/ja/Audio/Intro.rasset", IntroJaId},
        {"Localized/pt/Audio/Intro.rasset", IntroPtId},
        {"Localized/pt-BR/Audio/Intro.rasset", IntroPtBrId},
        {"Other/Other.rasset", OtherId},
        {"Localized/ko/Other/Other.rasset", OtherKoId}};
    return scene.Build(nodes);
}

bool SetCultures(CookSettings& settings, Span<const StringView> cultures) noexcept {
    settings.cultures.Clear();
    for (StringView culture : cultures) {
        if (!Push(settings.cultures, culture)) {
            return false;
        }
    }

    return true;
}

} // namespace

// 지정 언어 판: 원본(Intro)이 폐포로 대상이 되면 `ko-KR`이 고르는 `ko-KR`·`ko` 폴더 판(과 그 Hard
// 의존 KoExtra), `pt-BR`이 고르는 `pt-BR`·`pt` 폴더 판이 대상이다. ja 판은 아니다. 대상이 아닌
// 원본(Other)의 판도 아니다. 진단은 없다.
TEST(CookTargetsLocalized_StagedVariants) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookScene scene(env);
    REQUIRE(BuildVariantScene(scene));
    REQUIRE(Push(scene.settings.alwaysCook, "/Game/Maps/Level"));
    const StringView cultures[] = {"ko-KR", "pt-BR"};
    REQUIRE(SetCultures(scene.settings, cultures));
    CookTargetSet out(env.allocator);
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 expected[] = {LevelId,   IntroId,     IntroKoId,  KoExtraId,
                               IntroPtId, IntroPtBrId, IntroKoKrId};
    CHECK(SameTargets(out, expected));
    CHECK(out.diagnostics.IsEmpty() && out.excluded.IsEmpty());

    // `ko`만 지정해도 `ko-KR` 폴더를 고른다(실행 중 해석과 같다 — `ko`의 확장형이 `ko-Kore-KR`).
    // `ja`만 지정하면 `ja` 폴더다.
    const StringView koOnly[] = {"ko"};
    REQUIRE(SetCultures(scene.settings, koOnly));
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 withKo[] = {LevelId, IntroId, IntroKoId, KoExtraId, IntroKoKrId};
    CHECK(SameTargets(out, withKo) && out.diagnostics.IsEmpty());
    const StringView jaOnly[] = {"ja"};
    REQUIRE(SetCultures(scene.settings, jaOnly));
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 withJa[] = {LevelId, IntroId, IntroJaId};
    CHECK(SameTargets(out, withJa) && out.diagnostics.IsEmpty());

    // 빈 언어 목록은 판을 쿠킹하지 않는다.
    scene.settings.cultures.Clear();
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 sourcesOnly[] = {LevelId, IntroId};
    CHECK(SameTargets(out, sourcesOnly) && out.diagnostics.IsEmpty());

    // 판을 직접 지정하면 원본이 대상이 아니어도 그 판만 쿠킹한다(짝은 게시 때 원본이 없어 없다).
    REQUIRE(SetCultures(scene.settings, koOnly));
    scene.settings.alwaysCook.Clear();
    REQUIRE(Push(scene.settings.alwaysCook, "/Game/Localized/ko/Other/Other"));
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 variantOnly[] = {OtherKoId};
    CHECK(SameTargets(out, variantOnly) && out.diagnostics.IsEmpty());
}

// 지정 밖 언어 판은 제외 대상이다: 마운트 디렉터리가 품으면 진단 없이 빠지고, 에셋 경로로 직접
// 지정하면 경고, Hard로 걸면 오류 NeverCookReferenced다.
TEST(CookTargetsLocalized_UnstagedVariants) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookScene scene(env);
    REQUIRE(BuildVariantScene(scene));
    const StringView koOnly[] = {"ko"};
    REQUIRE(SetCultures(scene.settings, koOnly));
    REQUIRE(Push(scene.settings.alwaysCook, "/Game/"));
    CookTargetSet out(env.allocator);
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    // JaRef는 ja 판을 Hard로 건다 — 오류다.
    const uint64 all[] = {LevelId,   JaRefId, IntroId,   IntroKoId,
                          KoExtraId, OtherId, OtherKoId, IntroKoKrId};
    CHECK(SameTargets(out, all));
    const ExpectedDiagnostic hard[] = {{C::NeverCookReferenced, false, JaRefId, IntroJaId, 0}};
    CHECK(SameDiagnostics(out.diagnostics, hard));

    // 직접 지정은 경고(setting = 순번)다.
    scene.settings.alwaysCook.Clear();
    REQUIRE(Push(scene.settings.alwaysCook, "/Game/Maps/Level"));
    REQUIRE(Push(scene.settings.alwaysCook, "/Game/Localized/ja/Audio/Intro"));
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 level[] = {LevelId, IntroId, IntroKoId, KoExtraId, IntroKoKrId};
    CHECK(SameTargets(out, level));
    const ExpectedDiagnostic named[] = {{C::NeverCookReferenced, true, IntroJaId, 0, 1}};
    CHECK(SameDiagnostics(out.diagnostics, named));

    // 판 폴더 디렉터리 지정도 지정 밖 언어 판은 조용히 뺀다.
    scene.settings.alwaysCook.Clear();
    REQUIRE(Push(scene.settings.alwaysCook, "/Game/Localized/"));
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 folder[] = {IntroKoId, KoExtraId, OtherKoId, IntroKoKrId};
    CHECK(SameTargets(out, folder) && out.diagnostics.IsEmpty());
}

// 판 오류: 언어 폴더 밖(`/Game/Localized/Loose`)·판의 판·정규화 안 됨·원문 언어·모르는 언어·원본
// 없음은 오류 InvalidPath, 같은 경로 원본 둘은 DuplicatePath, 원본과 타입이 다르면 TypeMismatch
// (asset = 판, related = 원본)이고 그 판은 쿠킹하지 않는다. neverCook이 거른 판은 진단도 없다.
TEST(CookTargetsLocalized_VariantErrors) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookScene scene(env);
    constexpr uint64 SourceId = 40;
    constexpr uint64 LooseId = 41;
    constexpr uint64 NestedId = 42;
    constexpr uint64 UnnormalizedId = 43;
    constexpr uint64 EnglishId = 44;
    constexpr uint64 UnknownId = 45;
    constexpr uint64 OrphanId = 46;
    constexpr uint64 TypedId = 47;
    constexpr uint64 TypedKoId = 48;
    constexpr uint64 TwinId = 49;
    constexpr uint64 TwinCaseId = 149;
    constexpr uint64 TwinKoId = 50;
    constexpr uint64 ToolId = 51;
    constexpr uint64 ToolKoId = 52;
    const Node nodes[] = {
        {"Audio/Intro.rasset", SourceId},
        {"Localized/Loose.rasset", LooseId},
        {"Localized/ko/Localized/ja/Audio/Intro.rasset", NestedId},
        {"Localized/ko_kr/Audio/Intro.rasset", UnnormalizedId},
        {"Localized/en/Audio/Intro.rasset", EnglishId},
        {"Localized/qaa/Audio/Intro.rasset", UnknownId},
        {"Localized/ko/Audio/Missing.rasset", OrphanId},
        {"Audio/Typed.rasset", TypedId},
        {"Localized/ko/Audio/Typed.rasset", TypedKoId, NodeType::Base},
        {"Twin/T.rasset", TwinId},
        {"Twin/t.RASSET", TwinCaseId},
        {"Localized/ko/Twin/T.rasset", TwinKoId},
        {"Dev/Tool.rasset", ToolId},
        {"Localized/ko/Dev/Tool.rasset", ToolKoId, NodeType::Base},
    };
    REQUIRE(scene.Build(nodes));
    const StringView koOnly[] = {"ko"};
    REQUIRE(SetCultures(scene.settings, koOnly));
    REQUIRE(Push(scene.settings.alwaysCook, "/Game/Audio/"));
    REQUIRE(Push(scene.settings.alwaysCook, "/Game/Dev/"));
    REQUIRE(Push(scene.settings.neverCook, "/Game/Localized/ko/Dev/"));
    CookTargetSet out(env.allocator);
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 expected[] = {SourceId, TypedId, ToolId};
    CHECK(SameTargets(out, expected));
    const ExpectedDiagnostic diagnostics[] = {
        {C::InvalidPath, false, LooseId, 0, 0},          {C::InvalidPath, false, NestedId, 0, 0},
        {C::InvalidPath, false, UnnormalizedId, 0, 0},   {C::InvalidPath, false, EnglishId, 0, 0},
        {C::InvalidPath, false, UnknownId, 0, 0},        {C::InvalidPath, false, OrphanId, 0, 0},
        {C::TypeMismatch, false, TypedKoId, TypedId, 0}, {C::DuplicatePath, false, TwinKoId, 0, 0},
    };
    CHECK(SameDiagnostics(out.diagnostics, diagnostics) && out.HasErrors());

    // 오류 판정은 언어 목록과 무관하다(지정 밖 언어 판의 원본·타입은 보지 않는다).
    scene.settings.cultures.Clear();
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const ExpectedDiagnostic pathOnly[] = {
        {C::InvalidPath, false, LooseId, 0, 0},        {C::InvalidPath, false, NestedId, 0, 0},
        {C::InvalidPath, false, UnnormalizedId, 0, 0}, {C::InvalidPath, false, EnglishId, 0, 0},
        {C::InvalidPath, false, UnknownId, 0, 0},
    };
    CHECK(SameTargets(out, expected) && SameDiagnostics(out.diagnostics, pathOnly));
}

// 원본이 neverCook으로 빠지면 그 판도 진단 없이 빠진다(판 경로는 원본의 neverCook에 걸리지 않는다
// — 고아 판을 쿠킹하지 않는다). 판 자신이 다른 파일과 같은 id면 오류 DuplicateAssetId(asset = 판,
// related = 원본)이고 짝을 짓지 않는다(마운트 지정이 품은 같은 id 파일 진단 둘은 따로 난다).
TEST(CookTargetsLocalized_ExcludedSourceAndDuplicateId) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookScene scene(env);
    constexpr uint64 SecretId = 91;
    constexpr uint64 SecretKoId = 92;
    constexpr uint64 SoundId = 93;
    constexpr uint64 SharedId = 94;
    const Node nodes[] = {{"Secret/S.rasset", SecretId},
                          {"Localized/ko/Secret/S.rasset", SecretKoId},
                          {"Audio/Sound.rasset", SoundId},
                          {"Localized/ko/Audio/Sound.rasset", SharedId},
                          {"Misc/Clash.rasset", SharedId}};
    REQUIRE(scene.Build(nodes));
    const StringView koOnly[] = {"ko"};
    REQUIRE(SetCultures(scene.settings, koOnly));
    REQUIRE(Push(scene.settings.alwaysCook, "/Game/"));
    REQUIRE(Push(scene.settings.neverCook, "/Game/Secret/"));
    CookTargetSet out(env.allocator);
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 expected[] = {SoundId};
    CHECK(SameTargets(out, expected));
    const ExpectedDiagnostic diagnostics[] = {
        {C::NeverCookReferenced, true, SecretId, 0, 0},
        {C::DuplicateAssetId, false, SharedId, 0, 0},
        {C::DuplicateAssetId, false, SharedId, 0, 0},
        {C::DuplicateAssetId, false, SharedId, SoundId, 0},
    };
    CHECK(SameDiagnostics(out.diagnostics, diagnostics) && out.HasErrors());

    // 원본만 지정해도 같은 id 판은 진단된다(조용히 원문으로 남지 않는다).
    scene.settings.alwaysCook.Clear();
    REQUIRE(Push(scene.settings.alwaysCook, "/Game/Audio/Sound"));
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    CHECK(SameTargets(out, expected));
    const ExpectedDiagnostic duplicateOnly[] = {{C::DuplicateAssetId, false, SharedId, SoundId, 0}};
    CHECK(SameDiagnostics(out.diagnostics, duplicateOnly));
}

// 판을 둘 수 없는 형식(LZ5d2c): 처리기가 AcceptsLocalizedVariants 거짓이라고 답하는 타입(여기서는
// BaseGameAsset — Prefab·레벨 처리기의 자리)의 판은 오류 LocalizedVariantTypeNotSupported(asset =
// 판, related = 원본)이고 제외 대상이다(마운트 지정은 조용히 빼고, Hard로 거는 에셋은
// NeverCookReferenced 오류). 원본과 다른 형식의 판은 그대로다. 처리기 표가 없는 대상 계산은
// 판정하지 않는다.
TEST(CookTargetsLocalized_TypeNotSupported) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookScene scene(env);
    constexpr uint64 PropId = 95;
    constexpr uint64 PropKoId = 96;
    constexpr uint64 SoundId = 97;
    constexpr uint64 SoundKoId = 98;
    constexpr uint64 HolderId = 99;
    const Dep holderDeps[] = {{PropKoId, K::Hard}};
    const Node nodes[] = {{"Props/Prop.rasset", PropId, NodeType::Base},
                          {"Localized/ko/Props/Prop.rasset", PropKoId, NodeType::Base},
                          {"Audio/Sound.rasset", SoundId},
                          {"Localized/ko/Audio/Sound.rasset", SoundKoId},
                          {"Maps/Holder.rasset", HolderId, NodeType::Test, holderDeps}};
    REQUIRE(scene.Build(nodes));
    const StringView koOnly[] = {"ko"};
    REQUIRE(SetCultures(scene.settings, koOnly));
    REQUIRE(Push(scene.settings.alwaysCook, "/Game/"));

    // BaseGameAsset 처리기만 판을 거부한다(TestAsset은 기본 처리기 — 참).
    class NoVariantProcessor final : public CookProcessor {
    public:
        NuggetProcessorId Identity() const noexcept override {
            return NuggetProcessorId{Guid{0x4e4f564152494e54ull, 1},
                                     Guid{0x4e4f564152494e56ull, 1}};
        }

        bool AcceptsLocalizedVariants() const noexcept override {
            return false;
        }
    };

    DefaultCookProcessor fallback;
    NoVariantProcessor noVariant;
    CookProcessorTable table(env.allocator, env.types, fallback);
    REQUIRE(table.Register(IdOf<BaseGameAsset>(), noVariant));
    TargetProfile profile(env.allocator);
    REQUIRE(profile.id.TryAssign("Windows"));
    CookTargetRequest request = scene.Request();
    request.processors = &table;
    request.profile = &profile;
    CHECK(DefaultCookProcessor().AcceptsLocalizedVariants());

    CookTargetSet out(env.allocator);
    REQUIRE(ComputeCookTargets(env.allocator, request, out));
    const uint64 expected[] = {PropId, SoundId, SoundKoId, HolderId};
    CHECK(SameTargets(out, expected));
    const ExpectedDiagnostic diagnostics[] = {
        {C::LocalizedVariantTypeNotSupported, false, PropKoId, PropId, 0},
        {C::NeverCookReferenced, false, HolderId, PropKoId, 0},
    };
    CHECK(SameDiagnostics(out.diagnostics, diagnostics) && out.HasErrors());

    // 처리기 표가 없으면 판정하지 않는다(대상 규칙만 보는 계산).
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 unjudged[] = {PropId, PropKoId, SoundId, SoundKoId, HolderId};
    CHECK(SameTargets(out, unjudged));
    CHECK(out.diagnostics.IsEmpty());
}

// `/Engine` 판은 `/Engine` 원본과만 짝이다(같은 상대 경로의 `/Game` 원본이 대상이어도 넣지
// 않는다). 원본이 `/Engine/Editor/` 에디터 콘텐츠면 판도 빠진다(마운트 지정은 둘 다 진단 없음).
// 에디터 원천 모드는 판을 넣지 않는다(LZ5d5).
TEST(CookTargetsLocalized_EngineAndEditorSource) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookScene scene(env, true);
    constexpr uint64 GameIntroId = 60;
    constexpr uint64 GameIntroKoId = 61;
    constexpr uint64 EngineIntroId = 70;
    constexpr uint64 EngineIntroKoId = 71;
    constexpr uint64 EditorIconId = 72;
    constexpr uint64 EditorIconKoId = 73;
    const Node nodes[] = {{"Project/Content/Audio/Intro.rasset", GameIntroId},
                          {"Project/Content/Localized/ko/Audio/Intro.rasset", GameIntroKoId},
                          {"Engine/Content/Audio/Intro.rasset", EngineIntroId},
                          {"Engine/Content/Localized/ko/Audio/Intro.rasset", EngineIntroKoId},
                          {"Engine/Content/Editor/Icon.rasset", EditorIconId},
                          {"Engine/Content/Localized/ko/Editor/Icon.rasset", EditorIconKoId}};
    REQUIRE(scene.Build(nodes));
    const StringView koOnly[] = {"ko"};
    REQUIRE(SetCultures(scene.settings, koOnly));
    REQUIRE(Push(scene.settings.alwaysCook, "/Game/Audio/"));
    CookTargetSet out(env.allocator);
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 game[] = {GameIntroId, GameIntroKoId};
    CHECK(SameTargets(out, game) && out.diagnostics.IsEmpty());
    REQUIRE(Push(scene.settings.alwaysCook, "/Engine/Audio/"));
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 both[] = {GameIntroId, GameIntroKoId, EngineIntroId, EngineIntroKoId};
    CHECK(SameTargets(out, both) && out.diagnostics.IsEmpty());
    scene.settings.alwaysCook.Clear();
    REQUIRE(Push(scene.settings.alwaysCook, "/Engine/"));
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 engineOnly[] = {EngineIntroId, EngineIntroKoId};
    CHECK(SameTargets(out, engineOnly) && out.diagnostics.IsEmpty());

    const StringView paths[] = {"/Game/Audio/Intro"};
    CookTargetRequest request = scene.Request(paths);
    request.mode = CookTargetMode::EditorSource;
    REQUIRE(ComputeCookTargets(env.allocator, request, out));
    const uint64 sourceOnly[] = {GameIntroId};
    CHECK(SameTargets(out, sourceOnly) && out.diagnostics.IsEmpty());
}

namespace {

// 경로 힌트와 타입을 가진 매니페스트 항목을 더한다.
bool AddHinted(CookedManifest& manifest, uint64 low, StringView hint) noexcept {
    auto added = manifest.entries.TryEmplaceBack(manifest.entries.GetAllocator());
    if (!added) {
        return false;
    }

    CookedManifestEntry& entry = *added.Value();
    entry.asset = FixedId(low);
    entry.type = TestAssetType();
    return static_cast<bool>(entry.pathHint.TryAssign(hint));
}

struct ExpectedRow {
    uint64 source;
    StringView culture;
    uint64 variant;
};

bool SameRows(const CookedManifest& manifest, Span<const ExpectedRow> rows) noexcept {
    if (manifest.localizedVariants.Size() != rows.Size()) {
        return false;
    }

    for (usize index = 0; index < rows.Size(); ++index) {
        const CookedManifestLocalizedVariant& row = manifest.localizedVariants[index];
        if (!(row.source == FixedId(rows[index].source)) ||
            !(row.variant == FixedId(rows[index].variant)) ||
            !(row.culture.View() == rows[index].culture)) {
            return false;
        }
    }

    return true;
}

bool BuildHintedManifest(CookedManifest& manifest) noexcept {
    struct Hint {
        uint64 low;
        StringView text;
    };

    // 항목 순서는 일부러 섞었다(테이블은 원본·언어 순이다).
    const Hint hints[] = {
        {9, "/Game/Localized/pt-BR/Audio/Intro"},
        {1, "/Game/Audio/Intro"},
        {8, "/Game/LOCALIZED/ko/audio/intro"},
        {2, "/Game/Audio/Outro"},
        {7, "/Game/Localized/ja/Audio/Outro"},
        {3, "/Game/Localized/ko/Audio/Missing"},
        {4, "/Game/Localized/ko_kr/Audio/Intro"},
        {5, "/Game/Localized/ko/Localized/ja/Audio/Intro"},
        {6, "/Engine/Localized/ko/Audio/Intro"},
        {10, "/Engine/Audio/Other"},
        {11, "not a path"},
        {12, "/Game/Twin/T"},
        {13, "/Game/Twin/t"},
        {14, "/Game/Localized/ko/Twin/T"},
        {15, "/Game/Audio/Dual"},
        {16, "/Game/Localized/ja/Audio/Dual"},
        {17, "/Game/LOCALIZED/ja/audio/DUAL"},
    };
    for (const Hint& hint : hints) {
        if (!AddHinted(manifest, hint.low, hint.text)) {
            return false;
        }
    }

    return true;
}

} // namespace

// 짝 테이블: 판 경로 힌트마다 같은 마운트 원본(비교 키 — 대소문자 무시)이 하나면 행이다. 행은 원본·
// 언어 byte 순이다. 원본 없는 판(Missing, `/Engine` 판의 `/Engine` 원본 없음), 언어 폴더 오류·판의
// 판, 논리 경로가 아닌 힌트, 원본 경로 키가 둘인 판, 판 자신의 경로 키가 둘인 판(Dual)은 행이 없다.
// 다시 부르면 테이블을 새로 짓는다. 대표 타입이 다른 짝도 행이다(writer 검증이 거부한다). 할당
// 실패는 오류이고 테이블이 빈다.
TEST(CookLocalizedVariants_Fill) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookedManifest manifest(env.allocator);
    REQUIRE(BuildHintedManifest(manifest));
    REQUIRE(FillCookedLocalizedVariants(env.allocator, manifest));
    const ExpectedRow rows[] = {{1, "ko", 8}, {1, "pt-BR", 9}, {2, "ja", 7}};
    CHECK(SameRows(manifest, rows));
    REQUIRE(FillCookedLocalizedVariants(env.allocator, manifest));
    CHECK(SameRows(manifest, rows));

    // 판(8)의 타입을 바꿔도 행은 그대로다.
    for (CookedManifestEntry& entry : manifest.entries) {
        if (entry.asset == FixedId(8)) {
            entry.type = TestPartType();
        }
    }

    REQUIRE(FillCookedLocalizedVariants(env.allocator, manifest));
    CHECK(SameRows(manifest, rows));

    // 항목이 없으면 테이블이 빈다(이전 행이 남지 않는다).
    CookedManifest empty(env.allocator);
    auto stale = empty.localizedVariants.TryEmplaceBack(env.allocator);
    REQUIRE(stale);
    stale.Value()->source = FixedId(1);
    stale.Value()->variant = FixedId(2);
    REQUIRE(stale.Value()->culture.TryAssign("ko"));
    REQUIRE(FillCookedLocalizedVariants(env.allocator, empty));
    CHECK(empty.localizedVariants.IsEmpty());

    // 할당 실패 sweep: 매니페스트도 같은 allocator로 만들어 행 배열·언어 문자열 할당까지 거른다.
    test::NFailAllocator failing(env.allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        failing.DisableFailure();
        CookedManifest swept(failing);
        REQUIRE(BuildHintedManifest(swept));
        failing.FailOnAttempt(attempt);
        auto filled = FillCookedLocalizedVariants(failing, swept);
        const bool failed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!failed) {
            CHECK(filled && SameRows(swept, rows));
            break;
        }

        CHECK(!filled && filled.Error() == ErrorCode::OutOfMemory &&
              swept.localizedVariants.IsEmpty());
        ++failures;
    }

    CHECK(failures > 0);
}

} // namespace cook_targets_localized_tests_file
