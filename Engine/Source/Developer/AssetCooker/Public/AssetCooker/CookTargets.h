#pragma once

#include <AssetCooker/CookConfig.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetRuntime/CookedManifest.h>

// 쿠킹 대상 계산이다(Docs/Design/AssetSystem 10.2절 결정 4, "A4b 구현 세부"). 색인만 쓰고
// 패키지를 열지 않는다(UE가 AssetRegistry로 쿠킹 대상을 세는 것과 같다). 규칙 위반은 진단으로
// 모으고 함수 오류는 색인 조회 오류·할당 실패뿐이다(쿠킹은 오류 진단이 하나라도 있으면 게시하지
// 않는다).
//
// 사용 예:
//   CookTargetRequest request;
//   request.index = &index;
//   request.types = &types;
//   request.settings = &settings;
//   CookTargetSet targets(allocator);
//   if (auto computed = ComputeCookTargets(allocator, request, targets); !computed) { ... }
//   if (targets.HasErrors()) { /* 진단 보고 — 게시하지 않음 */ }
namespace rocks {

class CookProcessor;
class CookProcessorTable;

// 쿠킹 진단이다. 같은 코드가 경고·오류로 쓰이므로(NeverCookReferenced·MissingDependency·
// InvalidPath) 수준을 따로 둔다.
struct CookDiagnostic {
    AssetDiagnosticCode code{};
    bool warning = false;
    // 대상 에셋(참조자)과 원인 에셋(의존)이다. 모르면 null이다.
    AssetId asset{};
    AssetId related{};
    // 설정·인자 항목의 순번(InvalidPath·NeverCookReferenced의 alwaysCook·인자 경로) 또는 처리기
    // 실패 detail(u32 최대로 포화 — 예: MaterialTranslationFailed의 첫 오류 코드)이다. 그 밖은
    // 0이다.
    uint32 setting = 0;
    // 원인 오류다(콘텐츠 해시의 파일 오류 등 — 없으면 None, A4c).
    ErrorCode error = ErrorCode::None;
    // 원인을 이미 Error 로그로 남겼다(AssetDiagnostic::reported와 같다 — AssetSystem 22.11절). 순서
    // 비교에는 넣지 않는다.
    bool reported = false;
};

// 진단 순서다((asset, code, related, setting, 오류 먼저, 원인 오류) — 보고서·시험이 결정적으로
// 읽는다).
constexpr bool CookDiagnosticBefore(const CookDiagnostic& left,
                                    const CookDiagnostic& right) noexcept {
    if (!(left.asset == right.asset)) {
        return GuidLess(left.asset.value, right.asset.value);
    }

    if (left.code != right.code) {
        return left.code < right.code;
    }

    if (!(left.related == right.related)) {
        return GuidLess(left.related.value, right.related.value);
    }

    if (left.setting != right.setting) {
        return left.setting < right.setting;
    }

    // 같은 칸에 수준만 다른 진단(같은 의존의 Hard·Soft 누락)은 오류가 먼저다.
    if (left.warning != right.warning) {
        return !left.warning;
    }

    return static_cast<uint32>(left.error) < static_cast<uint32>(right.error);
}

struct CookTargetBundle {
    explicit CookTargetBundle(Allocator& allocator) noexcept : name(allocator), members(allocator) {
    }

    String name;
    // 구성원(AssetId 순)이다.
    Array<AssetId> members;
};

struct CookTarget {
    explicit CookTarget(Allocator& allocator) noexcept : bundles(allocator), added(allocator) {
    }

    AssetId id{};
    bool primary = false;
    // PrimaryAsset의 bundle(이름 순)이다.
    Array<CookTargetBundle> bundles;
    // 처리기가 더한 Hard 의존(AssetId 순, 중복 없음 — CookProcessor::AppendCookDependencies·
    // AppendIndexedCookDependencies)이다.
    // 저장한 Hard 의존은 없다. 키와 쿠킹 순서가 저장한 Hard 간선과 함께 쓴다.
    Array<AssetId> added;
};

// 대상 계산의 쓰임이다(Docs/Design/AssetSystem 22.4절 3 — SP-AS5 EPS7).
enum class CookTargetMode : uint8 {
    // 게임 쿠킹(10절 — 지금 규칙).
    Game,
    // 에디터 소스(에디터 프로세스 안 cook-on-the-fly): 뿌리는 인자뿐(requiredAssets·alwaysCook·
    // PrimaryAsset 규칙은 뿌리가 아니다), Hard·bundle만 따라가고 Soft·역방향 Build는 없다.
    // neverCook·`/Engine/Editor`는 빼지 않고 진단도 없다. EditorOnly 클래스만 뺀다(인자 뿌리여도
    // 오류). 인자는 에셋 경로뿐이다(디렉터리는 InvalidArgument). removed·excluded는 늘 빈다.
    EditorSource
};

struct CookTargetRequest {
    // 쓰임이다. EditorSource는 paths(에셋 경로 목록)와 assets 가운데 하나는 비지 않고 existing이
    // null이어야 한다(아니면 InvalidArgument).
    CookTargetMode mode = CookTargetMode::Game;
    const AssetIndex* index = nullptr;
    TypeRegistry* types = nullptr;
    const CookSettings* settings = nullptr;
    // 엔진 콘텐츠 설정이다(필수 — null이면 EditorSource도 InvalidArgument, Docs/Design/AssetSystem
    // 10.4절 결정 2·3). 게임 쿠킹에서 requiredAssets는 전체·부분 쿠킹 모두 alwaysCook·인자 경로보다
    // 먼저 뿌리가 되고, 검사 실패(없음·id 다름·타입 다름·같은 경로·같은 id·NeverCook·에디터
    // 콘텐츠)는 오류 진단(setting = 항목 순번)이다. EditorSource는 뿌리로 쓰지 않는다.
    const EngineContentSettings* engineContent = nullptr;
    // 부분 쿠킹의 인자 경로(에셋·디렉터리 — ClassifyCookPath 형식)다. Game에서 비면 전체 쿠킹이다.
    // EditorSource는 에셋 경로만 받는다.
    Span<const StringView> paths{};
    // 함께 게시할 Sparks 프로그램이 가리키는 에셋이다(Docs/Design/SparksRelease.ko.md 4.1절).
    // 게임 쿠킹에서 전체·부분 모두 뿌리다. 색인에 없음 MissingDependency, 같은 id 둘
    // DuplicateAssetId, 쿠킹에서 뺀 에셋 NeverCookReferenced(모두 오류 진단, asset = 그 에셋)다.
    // EditorSource는 비어 있어야 한다(아니면 InvalidArgument).
    Span<const AssetId> programAssets{};
    // 부분 쿠킹이 existing의 Sparks 프로그램을 이어받는지다(새 프로그램을 주지 않았다). 참인데
    // 사라진 에셋이 있으면 IncompatibleCook 오류 진단이다(asset = 처음 사라진 에셋): 그 프로그램이
    // 그 에셋을 쓰는지 알 수 없고, 쓴다면 게임이 시작하지 못한다. 대상 가운데 Sparks 클래스를 고른
    // 에셋(색인 태그 Asset.ScriptClass)이 있어도 같은 오류다(asset = id가 가장 작은 것): 키와 값이
    // 그 클래스를 알아야 한다.
    bool keepsScriptPrograms = false;
    // EditorSource의 뿌리 에셋 id다. 색인의 가상 항목(파생 에셋 — Docs/Design/AssetSystem 24.5절)은
    // 경로로 찾을 수 없어 id로 준다. 색인에 없으면 오류 MissingDependency(asset = 그 id)다.
    // Game에서 비지 않으면 InvalidArgument다.
    Span<const AssetId> assets{};
    // 부분 쿠킹의 기존 매니페스트다(없으면 null).
    const CookedManifest* existing = nullptr;
    // 처리기의 의존 판정과, 규칙 없이도 PrimaryAsset이고 뿌리인
    // 타입(CookProcessor::AlwaysPrimary)을 묻는 곳이다(Docs/Design/AssetSystem 10.2절 "IG1c1
    // 개정"). 둘 다 주거나 둘 다 null이다(하나만 주면 InvalidArgument). 주면 대상마다 판정 처리기
    // (FindCookDependencyClassifier)를 찾아 Hard·Soft 의존을 CookDependencyFollowed로 따라간다 —
    // Skip은 진단·excluded 없이 빠지고, Follow인 Soft는 cookSoftReferences 없이도 따라간다(bundle
    // 구성원은 판정하지 않는다). Through면 그 에셋의 의존만 대상이 된다. 디렉터리·PrimaryAsset
    // 규칙으로 닿은 뿌리는 ImportOwner 소유자의 그 에셋 간선이 Skip이면 넣지 않는다. null이면
    // 판정하지 않고(모두 Default) 늘 PrimaryAsset인 타입도 없다 — 대상 규칙만 보는 시험이 쓰고,
    // 쿠킹 흐름(CookProject)과 에디터 소스 준비는 늘 준다.
    const CookProcessorTable* processors = nullptr;
    const TargetProfile* profile = nullptr;
    // 쿠킹 대상에서 꺼지는 플러그인의 마운트다(ProjectCookPluginMounts —
    // Docs/Design/AssetSystem 4.8절 8). 그 아래 에셋은 쿠킹하지 않고, 쿠킹하는 에셋이 참조하면 오류
    // CrossMountReference다. 에디터 원천은 쓰지 않는다(에디터가 켠 플러그인을 그대로 본다).
    Span<const AssetMount> disabledMounts{};
};

struct CookTargetSet {
    explicit CookTargetSet(Allocator& allocator) noexcept
        : targets(allocator), excluded(allocator), removed(allocator), diagnostics(allocator) {
    }

    bool HasErrors() const noexcept {
        for (const CookDiagnostic& diagnostic : diagnostics) {
            if (!diagnostic.warning) {
                return true;
            }
        }

        return false;
    }

    // 대상(AssetId 순)이다.
    Array<CookTarget> targets;
    // Soft로만 닿은 NeverCook 에셋(AssetId 순)이다. 대상에서 빠질 뿐 쿠킹 패키지·매니페스트의 의존
    // 목록에는 남는다(로드가 NotFound) — cookKey 판정 입력으로만 쓴다(A4c1).
    Array<AssetId> excluded;
    // 기존 매니페스트에 있고 색인에 없는 항목(AssetId 순)이다.
    Array<AssetId> removed;
    // 진단(CookDiagnosticBefore 순)이다.
    Array<CookDiagnostic> diagnostics;
};

// 대상을 계산한다(out을 비우고 채운다). 아래는 게임 쿠킹 규칙이다(EditorSource는 CookTargetMode
// 주석). 제외 대상은 프로젝트 neverCook 경로, EditorOnly 클래스,
// 에디터 전용 엔진 콘텐츠(`/Engine/Editor/` 아래 — 10.5절 EE1, 늘 적용)다. Hard·bundle로 닿으면
// 오류 NeverCookReferenced, Soft(cookSoftReferences)는 excluded, Build 소스는 허용(대상 아님)이다.
// alwaysCook·인자로 명시하면 경고지만, 항목 자신이 에디터 콘텐츠가 아닌 더 넓은 지정(`/Engine/`)이
// 품은 에디터 콘텐츠는 진단 없이 뺀다. 부분 쿠킹 인자의 제외 대상은 자신은 넣지 않고 역방향
// Build만 넓힌다.
// 게임 기능(Docs/Design/ModularGameplay 6.3절): 게임 기능 마운트의 데이터 에셋 `/<기능>/<기능>`은
// 늘 PrimaryAsset이라 전체 쿠킹의 뿌리다. 전체 쿠킹에서 없으면 오류 MissingDependency(asset은 null,
// setting = 마운트 번호), 제외 대상이면 오류 NeverCookReferenced다(둘 다 Log Error 한 줄). 부분
// 쿠킹과 EditorSource는 표시만 하고, disabledMounts는 보지 않는다.
// 참조 방향(AssetSystem 4.8절 5): 쿠킹하는 에셋의 Hard·Soft 의존과 bundle 구성원이
// ProjectLayout::CanReference를 어기거나 disabledMounts를 가리키면 오류 CrossMountReference(asset =
// 참조하는 에셋, related = 대상)와 영어 Log Error 한 줄이고 그 의존은 따라가지 않는다(판정 처리기가
// Skip한 의존은 보지 않는다). disabledMounts 아래 에셋은 디렉터리·PrimaryAsset 규칙이 품으면 진단
// 없이 빠지고, 경로로 명시하면 NeverCookReferenced 경고다. 언어별 에셋
// 판(`/<마운트>/Localized/<언어>/…` — Docs/Design/Localization 6.5절 "LZ5d2b 구현 규칙"): 원본이
// 대상이 되면 settings->cultures 언어 하나라도 고를 수 있는 언어 폴더의 판도 대상이고 그 의존을
// 따라간다. 지정 밖 언어의 판과 원본이 neverCook·`/Engine/Editor/`로 빠지는 판은 제외
// 대상이다(디렉터리가 품으면 진단 없음). 경로·언어 폴더 오류와 원본 없음은 오류 InvalidPath, 같은
// 경로 원본 DuplicatePath, 원본과 대표 타입이 다르면 TypeMismatch, 판 자신이 같은 id면
// DuplicateAssetId(asset = 판)이고 그 판은 쿠킹하지 않는다. 에디터 소스 모드는 판을 넣지 않는다.
// 파생 에셋(Docs/Design/AssetSystem 24.5절): 대상이 저장 태그로 선언한 가상 항목은 Hard처럼
// 따라간다. 부분 쿠킹의 기존 매니페스트에 있는 가상 항목은 뿌리가 아니고, 선언으로 닿지 않으면
// removed다. 대상의 선언이 풀리지 않으면 오류 진단이다(asset = 선언한 에셋): 태그 형식·값 거부
// CorruptPackage, 모르는 생성기 UnsupportedVersion(related = 파생 id), 디스크 에셋과 같은 id
// DuplicateAssetId(related = 파생 id).
// 오류: 요청 인자(engineContent 포함) null·모르는 mode·EditorSource의 빈
// 뿌리(paths·assets)·디렉터리 인자·Game의 assets· existing·processors와 profile 중 하나만 줌
// InvalidArgument, 색인·TypeRegistry 조회 오류 (ListByType·처리기 Find의 ShuttingDown 등), 언어
// 폴더 고르기 오류, 할당 실패. 설정 경로·언어는 ReadCookSettings가 검증했다고 본다(형식이 틀린
// 항목은 InvalidArgument).
ROCKS_ASSETCOOKER_API Result<void> ComputeCookTargets(Allocator& allocator,
                                                      const CookTargetRequest& request,
                                                      CookTargetSet& out) noexcept;

// entry의 의존 판정 처리기다(Docs/Design/AssetSystem 10.2절 "IG1c1 개정" — 대상 계산과 에디터
// 소스의 준비 폐포가 같이 쓴다). processors가 null이거나 대표 타입이 0이면 null이다. 이 프로세스에
// 없는 타입(NotFound)·클래스가 아닌 타입(TypeMismatch)도 null이다(키 단계가 그 에셋을 진단한다).
// 예:
//   auto classifier = FindCookDependencyClassifier(&processors, entry);
//   if (!classifier) { return Result<void>::Failure(classifier.Error()); }
// 오류: processors->Find의 그 밖의 오류(종료 뒤 ShuttingDown 등).
ROCKS_ASSETCOOKER_API Result<const CookProcessor*>
FindCookDependencyClassifier(const CookProcessorTable* processors,
                             const AssetIndexEntry& entry) noexcept;

// entry가 저장하지 않은 Hard 의존이다: 처리기가 더하는 것(CookProcessor::AppendCookDependencies,
// 색인에서 유도한 것 AppendIndexedCookDependencies — Docs/Design/AssetSystem 10.7절)과 entry가 고른
// Sparks 클래스가 쓰는 에셋(CookProcessorTable::AppendScriptClassAssets)에서 저장한 Hard와
// null·entry 자신·중복을 뺀 것을 AssetId 순으로 out에 담는다(들어올 때 비운다). processor는
// processors에서 찾은 entry의 처리기이고 index는 entry가 든 쿠킹 색인이다. 예:
//   Array<AssetId> added(allocator);
//   if (auto collected = CollectAddedCookDependencies(processors, processor, entry, index, added);
//       !collected) {
//       return collected;
//   }
// 오류: 두 처리기 함수의 오류, 할당 실패.
ROCKS_ASSETCOOKER_API Result<void>
CollectAddedCookDependencies(const CookProcessorTable& processors, const CookProcessor& processor,
                             const AssetIndexEntry& entry, const AssetIndex& index,
                             Array<AssetId>& out) noexcept;

// 의존 간선 하나를 어디까지 따라가는지다.
enum class CookDependencyReach : uint8 {
    // 따라가지 않는다.
    None,
    // 거쳐 간다: 그 에셋의 의존만 따라가고 자신은 대상이 아니다.
    Through,
    // 그 에셋이 대상이다.
    Target,
};

// entry의 dependency 간선을 어디까지 따라가는지다. 판정이 Skip이면 None, Through면 Through다. 그
// 밖의 Hard는 Target이고, Soft는 판정이 Follow이거나 followSoft(cookSoftReferences — 소스는 거짓)일
// 때 Target이다. Build는 index에서 찾은 의존 에셋을 처리기의 ClassifyBuildDependency에 묻는다
// (Follow면 Target, Through면 Through, 그 밖은 None). 색인에 없거나 index가 null이면 None이다. 그
// 밖의 간선(EditorOnly·ImportOwner)은 묻지 않고 None이다. classifier나 profile이 null이면 판정은
// Default다. 예:
//   if (CookDependencyFollowed(classifier, &profile, entry, dependency, followSoft, &index) ==
//       CookDependencyReach::Target) {
//       Follow(dependency.asset);
//   }
ROCKS_ASSETCOOKER_API CookDependencyReach
CookDependencyFollowed(const CookProcessor* classifier, const TargetProfile* profile,
                       const AssetIndexEntry& entry, const PackageDependencyEntry& dependency,
                       bool followSoft, const AssetIndex* index = nullptr) noexcept;

// type이 EditorOnly 클래스인지다(대상 계산의 EditorOnly 판정 — 에디터 소스 준비자 Begin도 쓴다,
// Docs/Design/AssetSystem 22.4절 5 "AS5d 세부"). 타입 0·이 프로세스에 없는 타입(로드되지 않은
// 모듈)은 거짓이다. 예:
//   auto editorOnly = IsCookEditorOnlyType(types, entry->type);
//   if (editorOnly && editorOnly.Value()) { /* 런타임 꼴이 없다 */ }
// 오류: TypeRegistry 조회의 그 밖의 오류(종료 뒤 ShuttingDown 등).
ROCKS_ASSETCOOKER_API Result<bool> IsCookEditorOnlyType(TypeRegistry& types, TypeId type) noexcept;

// PrimaryAsset 판정기다(Docs/Design/AssetSystem 22.4절 5 "AS5d2 세부"). Initialize가 settings의
// 모든 규칙 타입과 디렉터리 판정, 게임 기능의 데이터 에셋 키(`/<기능>/<기능>` —
// Docs/Design/ModularGameplay 6.3절), 처리기가 늘 PrimaryAsset이라고 답한 타입을 미리 만들고,
// Judge는 할당 없이 판정한다 — 에디터 소스이 Initialize 때 한 번 만들어 준비마다 쓴다(설정은 원천
// 수명 동안 고정). 판정은 IsCookPrimaryAsset·대상 계산의 PrimaryAsset 표시와 같다. 한 스레드에서
// 쓴다. 예:
//   CookPrimaryAssetJudge judge(allocator);
//   if (auto ready = judge.Initialize(layout, types, settings); !ready) { ... }
//   auto primary = judge.Judge(*entry);
class ROCKS_ASSETCOOKER_API CookPrimaryAssetJudge final {
public:
    explicit CookPrimaryAssetJudge(Allocator& allocator) noexcept;
    CookPrimaryAssetJudge(const CookPrimaryAssetJudge&) = delete;
    CookPrimaryAssetJudge& operator=(const CookPrimaryAssetJudge&) = delete;

    // 규칙마다 타입(AcquireByToolName)과 디렉터리 판정을 만든다. layout은 부르는 동안만 쓰고
    // types는 판정기보다 오래 산다. processors와 profile은 대상 계산에 준 것과 같은 것이고 부르는
    // 동안만 쓴다. 둘 다 null이면 늘 PrimaryAsset인 타입을 보지 않는다. 실패하면 판정기는 비고 다시
    // 부를 수 있다. 오류: 두 번째 호출(성공 뒤)·processors와 profile 가운데 하나만 줌
    // InvalidArgument, 규칙 타입 이름이 등록되지 않음·디렉터리 형식 위반 InvalidArgument,
    // TypeRegistry 조회의 그 밖의 오류, 할당 실패.
    Result<void> Initialize(const ProjectLayout& layout, TypeRegistry& types,
                            const CookSettings& settings,
                            const CookProcessorTable* processors = nullptr,
                            const TargetProfile* profile = nullptr) noexcept;

    // entry가 게임 기능의 데이터 에셋이거나 늘 PrimaryAsset인 타입이거나 어느 규칙(타입 또는 등록된
    // 파생, 디렉터리 아래)에 맞는지다(규칙 순으로 보고 처음 맞으면 참). 오류: Initialize 전
    // InvalidArgument, IsA의 NotFound·TypeMismatch 밖 오류(종료 뒤 ShuttingDown 등).
    Result<bool> Judge(const AssetIndexEntry& entry) const noexcept;

private:
    // AssetIndex::ListByType와 같은 판정이다(같은 타입, 또는 등록된 타입의 파생).
    Result<bool> IsOfType(const AssetIndexEntry& entry, TypeId type) const noexcept;

    Allocator* allocator_;
    TypeRegistry* types_ = nullptr;
    // 처리기가 늘 PrimaryAsset이라고 답한 타입이다.
    Array<TypeId> alwaysTypes_;
    // 규칙마다 타입과 그 규칙 디렉터리의 끝 번호(keys_·kinds_ 기준, 누적)다.
    Array<TypeId> ruleTypes_;
    Array<usize> ruleEnds_;
    // 디렉터리 판정마다 비교 키와 종류다(에셋은 일치, 그 밖은 접두).
    Array<String> keys_;
    Array<CookPathKind> kinds_;
    // 게임 기능 마운트마다 데이터 에셋의 비교 키다.
    Array<String> featureKeys_;
    bool ready_ = false;
};

// entry가 settings의 PrimaryAsset 규칙(타입 또는 등록된 파생, 디렉터리 아래 — 마운트 디렉터리는
// 그 마운트 전체)에 맞는지다. 대상 계산의 PrimaryAsset 표시와 같은 판정이다(판정기를 만들어 한 번
// 쓴다 — 여러 번 판정하면 CookPrimaryAssetJudge를 쓴다). 대상 계산처럼 모든 규칙의 타입·디렉터리를
// 본다(앞 규칙이 맞아도 뒤 규칙의 설정 위반은 오류다). processors와 profile은
// CookPrimaryAssetJudge::Initialize와 같다. scratch는 판정기의 임시 저장소다. 예:
//   auto primary = IsCookPrimaryAsset(allocator, layout, types, settings, *entry);
// 오류: 규칙 타입 이름이 등록되지 않음·디렉터리 형식 위반 InvalidArgument, TypeRegistry 조회의 그
// 밖의 오류, 할당 실패.
ROCKS_ASSETCOOKER_API Result<bool>
IsCookPrimaryAsset(Allocator& scratch, const ProjectLayout& layout, TypeRegistry& types,
                   const CookSettings& settings, const AssetIndexEntry& entry,
                   const CookProcessorTable* processors = nullptr,
                   const TargetProfile* profile = nullptr) noexcept;

// entry의 `Bundle.<이름>` 태그가 모두 이름이 있고 값이 null이 아닌 AssetId인지다(대상 계산은
// 틀린 태그를 CorruptPackage 진단으로, 에디터 소스 PrimaryInfo는 CorruptData로 답한다 —
// Docs/Design/AssetSystem 22.4절 5 "AS5d2 세부"). 예:
//   if (!CookBundleTagsValid(*entry)) { return Result<void>::Failure(ErrorCode::CorruptData); }
ROCKS_ASSETCOOKER_API bool CookBundleTagsValid(const AssetIndexEntry& entry) noexcept;

// entry의 `Bundle.<이름>` 태그를 bundle(이름 순, 구성원 AssetId 순)로 모아 out 뒤에 더한다. 형식이
// 틀린 태그는 건너뛴다(CookBundleTagsValid가 따로 본다). out은 비어 있어야 한다(아니면
// InvalidArgument). 대상 계산과 에디터 소스(폐포·PrimaryInfo)이 같이 쓴다. 예:
//   Array<CookTargetBundle> bundles(allocator);
//   if (auto collected = CollectCookBundles(allocator, *entry, bundles); !collected) { ... }
// 오류: out이 비어 있지 않음 InvalidArgument, 할당 실패(out은 그때까지 모은 것 — 호출자가 비운다).
ROCKS_ASSETCOOKER_API Result<void> CollectCookBundles(Allocator& allocator,
                                                      const AssetIndexEntry& entry,
                                                      Array<CookTargetBundle>& out) noexcept;

} // namespace rocks
