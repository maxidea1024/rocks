#pragma once

#include <Base/Compiler.h>
#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/AssetAliasTable.h>
#include <AssetDatabase/AssetClock.h>
#include <AssetDatabase/AssetImporter.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetReimportObserver.h>
#include <AssetDatabase/AssetTextResolver.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/ProjectLayout.h>
#include <ReflectionText/TextAssignments.h>
#include <ReflectionText/TextDiagnostics.h>

// 에셋 서비스 API다(Docs/Design/AssetSystem 13절·7.1절 15 A2c3). 명령행 asset-new·asset-set·
// asset-info·asset-list와 1:1 함수이고 에디터가 나중에 같은 함수를 쓴다. 프로젝트 하나의 색인과
// 에디터 패키지 집합을 소유한다(명령 하나가 서비스 하나를 만들고 끝나면 버린다).
//
// 사용 예(asset-set):
//   AssetServiceConfig config;
//   config.packages.types = &types;
//   config.packages.files = &platform::PhysicalFileSystem();
//   config.packages.hooks = &hooks;
//   config.packages.registryOptions.names = &names;
//   AssetService service(allocator, layout, config);
//   if (auto ready = service.Initialize(); !ready) { ... }
//   AssetDatabaseLock lock;
//   if (auto held = lock.Acquire(layout, waitMilliseconds); !held) { ... }
//   reflection_text::TextDiagnostics diagnostics(allocator);
//   Array<EditorWarning> warnings(allocator);
//   AssetDiagnostic failure;
//   auto set = service.Set(lock, "/Game/Hero", assignments, false, diagnostics, &warnings,
//                          &failure);
namespace rocks {

struct AssetImportFile;
struct AssetImportOptionPreview;
struct AssetSourceLocation;

struct AssetServiceConfig {
    // 에디터 패키지 집합 설정이다. layout·index는 서비스가 채운다(넘긴 값은 쓰지 않는다).
    // registryOptions.names는 Name 필드 대입·출력의 pool이다(없으면 Name 값 대입은 진단
    // Unsupported). read는 색인 Rebuild에도 쓴다.
    EditorPackageSetConfig packages;
    // 색인 캐시(Intermediate/AssetIndex.cache — 7.1절 16 A2d1)의 파일 시스템이다(null이면
    // packages.files). useCache가 거짓이면 캐시를 읽지 않는다(점검·재구축 명령).
    platform::FileSystem* cacheFiles = nullptr;
    bool useCache = true;
    // 색인 검색의 파일 읽기를 나눌 scheduler다(7.1절 16 A2d2 — null이면 직렬). 있으면
    // packages.files와 서비스 allocator가 동시 호출을 받아야 한다(AssetIndex 생성자 계약).
    WorkerScheduler* scheduler = nullptr;
    // 별칭의 만든 시각·prune 판정 시계(null이면 시스템 시계 — 시험은 수동 시계), 새 별칭의 만료
    // 일수, prune의 텍스트 검색 상한이다(7.1절 17 A2e1).
    AssetClock* clock = nullptr;
    uint32 aliasDays = AssetAliasDefaultDays;
    AssetAliasSearchLimits aliasSearch{};
    // 임포터 표다(7.1절 18 A2f — null이면 임포트는 UnsupportedSourceFormat / Unsupported). 표는
    // 서비스보다 오래 살아야 한다.
    AssetImporterTable* importers = nullptr;
    // 임포트가 출력 하나에 더할 수 있는 bulk raw의 합이다(패키지 파일 상한 — 넘으면 AddBulk가
    // CapacityExceeded다, 7.1절 28 A2m 5항). 시험만 줄인다.
    uint64 importBulkBytes = PackageMaxFileBytes;
};

// 임포트 원본 입력이다: 역할(원본 하나면 DefaultImportSourceRole)과 절대 OS 경로.
struct AssetImportSourceInput {
    StringView role{};
    StringView path{};
};

// 임포트 출력 하나다(주 출력 말고 — 임포터가 Output을 부른 순서).
struct AssetImportOutput {
    explicit AssetImportOutput(Allocator& allocator) noexcept : key(allocator), path(allocator) {
    }

    AssetImportOutput(AssetImportOutput&&) noexcept = default;
    AssetImportOutput& operator=(AssetImportOutput&&) noexcept = default;

    String key;
    String path;
    AssetId id{};
};

// asset-import 결과다(7.1절 18 A2f1b): 주 출력 id·경로와 다른 출력들, 임포터가 EditAsset으로
// 고쳐 함께 저장한 다른 에셋(7.1절 20 A2f4 — key는 비고 경로·id, 저장 순서), 임포트 기록 없이 함께
// 만든 독립 에셋(CreateCompanion — key는 suffix, 만든 순서).
struct AssetImportResult {
    explicit AssetImportResult(Allocator& allocator) noexcept
        : path(allocator), outputs(allocator), edited(allocator), companions(allocator) {
    }

    AssetId id{};
    String path;
    Array<AssetImportOutput> outputs;
    Array<AssetImportOutput> edited;
    Array<AssetImportOutput> companions;
};

// 열린 채 재임포트가 바꾼 임포트 상태 하나다(Docs/Design/MeshEditor 10.10절 4 — 실행 취소 단계가
// before로, 다시 하기가 after로 EditorPackageSet::SetImportState를 부른다).
struct AssetImportStateChange {
    explicit AssetImportStateChange(Allocator& allocator) noexcept
        : before(allocator), after(allocator) {
    }

    AssetImportStateChange(AssetImportStateChange&&) noexcept = default;
    AssetImportStateChange& operator=(AssetImportStateChange&&) noexcept = default;

    AssetId id{};
    EditorImportState before;
    EditorImportState after;
};

// 열린 채 재임포트의 결과다(ReimportOpen).
struct AssetReimportOpenResult {
    explicit AssetReimportOpenResult(Allocator& allocator) noexcept
        : imported(allocator), propagated(allocator), states(allocator), newOutputs(allocator) {
    }

    // 주 출력·다른 출력·임포터가 고친 다른 에셋이다(Reimport의 결과와 같다 — 저장하지는 않았다).
    AssetImportResult imported;
    // 재임포트가 퍼져 원본을 다시 만든 에셋이다(묶음 텍스처 등).
    Array<AssetId> propagated;
    // 전부터 있던 출력의 임포트 상태 변화다(이번에 만든 출력은 없다 — 실행 취소해도 남는다).
    Array<AssetImportStateChange> states;
    // 이번에 만든 출력과, 저장할 것에서 빠져 있다가(EditorPackageSet::WithdrawUnsaved) 이번에 다시
    // 쓴 출력이다. 되돌리는 쪽이 빼고 다시 하는 쪽이 넣는다(AssetSystem 7.1절 32의 3.2).
    Array<AssetId> newOutputs;
};

// 추가 출력 키 하나의 지정 id다(7.1절 22 A2g). key는 출력 키 규칙(1–MaxImportOutputKeyBytes
// byte의 `[A-Za-z0-9_]`)이고 id는 0이 아니다. 임포터는 이 키를 정확히 그 이름으로 만들어야 한다.
struct AssetImportOutputId {
    StringView key{};
    AssetId id{};
};

// id 지정 임포트의 id다(7.1절 22 A2g): 형식 판을 올린 뒤 옛 에셋을 원본에서 같은 id로 다시
// 만든다. main이 0이면 주 출력은 새 id, outputs에 없는 추가 출력 키도 새 id다. 새 임포트만 받는다
// (재임포트는 id를 이미 지킨다). 지정 id는 색인·열린 패키지·색인 진단(읽지 못하는 옛 파일)·같은
// 요청의 다른 지정 id와 겹치면 안 된다. 목록은 호출 동안 산다.
//
// 사용 예:
//   const AssetImportOutputId outputs[] = {{"normal", normalId}};
//   service.Import(lock, "/Game/Rock", sources, {}, {}, diagnostics, result, &warnings, &failure,
//                  AssetImportIds{rockId, outputs});
struct AssetImportIds {
    AssetId main{};
    Span<const AssetImportOutputId> outputs{};
};

// 묶음 임포트 구성원 하나다(7.1절 19 A2f3d UXR11 — AssetService::ImportGroup). 새 임포트면
// sources·importer가 Import와 같고(replaceSources는 거짓이어야 한다), 재임포트(reimport)면
// sources는 원본 바꾸기(Reimport overrides — replaceSources면 새 원본 전체)이고 importer는 비어야
// 한다(기록의 임포터). 어긋나면 InvalidArgument다. 문자열·목록은 호출 동안 산다.
struct AssetImportGroupMember {
    StringView path{};
    Span<const AssetImportSourceInput> sources{};
    StringView importer{};
    Span<const reflection_text::TextAssignment> assignments{};
    bool reimport = false;
    bool replaceSources = false;
    // 지정 id(7.1절 22 A2g — 새 구성원만, 재임포트 구성원이 주면 InvalidImportOption)다.
    AssetImportIds ids{};
    // 독립 에셋(AssetImportContext::CreateCompanion)이 피할 경로의 키(LogicalPath::Key)다. 이어서
    // 임포트할 다른 파일의 자리를 비워 둔다. 새 구성원만 쓴다.
    Span<const StringView> reservedKeys{};
};

// 묶음 하나의 구성원 수 상한이다(Unreal 교환의 Hard 순환 단위 — 7.1절 19 A2f3d).
inline constexpr usize MaxImportGroupMembers = 64;

namespace asset_database_detail {

// 묶음 구성원의 주 출력 하나다(서비스 내부 — 임포트 문맥의 OpenAsset·MemberAsset이 본다).
struct ImportGroupMember {
    AssetId id{};
    ObjectHandle asset{};
};

} // namespace asset_database_detail

// 임포트 원본 하나의 상태다(7.1절 18 A2f2b — ImportStatus).
struct AssetImportSourceStatus {
    explicit AssetImportSourceStatus(Allocator& allocator) noexcept
        : role(allocator), root(allocator), relative(allocator), path(allocator) {
    }

    // 기록의 역할·루트(빈 문자열 = 절대 경로)·상대 경로다.
    String role;
    String root;
    String relative;
    // 지금 루트로 푼 절대 경로다(모르는 루트처럼 풀지 못했으면 빈 문자열).
    String path;
    // None(current — 크기·SHA-256이 기록과 같다), SourceChanged, MissingSource(파일 없음·모르는
    // 루트), InvalidSource(위치 규칙 위반·읽기 IO 오류 — error에 그 오류)다.
    AssetDiagnosticCode state{};
    ErrorCode error = ErrorCode::None;
};

// ImportStatus의 원본 검사 깊이다. Content는 크기·SHA-256을 기록과 비교하고(SourceChanged까지),
// Presence는 파일이 있는지만 본다(바뀜을 보지 않는다 — 에디터 재임포트가 닫기 전에 원본이 있는지만
// 확인할 때, Docs/Design/RocksStrata/23-AssetImport.ko.md STD51 개정 5).
enum class AssetImportSourceCheck : uint8 {
    Content,
    Presence,
};

// asset-info --import 결과다(7.1절 18 A2f2b). 참조 기록(출력 패키지)이면 owner·ownerPath만 채운다.
struct AssetImportStatus {
    explicit AssetImportStatus(Allocator& allocator) noexcept
        : ownerPath(allocator), importerName(allocator), sources(allocator) {
    }

    // 대상 패키지 id와 기록 owner다(owner == id면 소유 기록). ownerPath는 owner의 색인 논리 경로다
    // (색인에 없거나 같은 id 둘이면 빈 문자열).
    AssetId id{};
    AssetId owner{};
    String ownerPath;
    // 기록의 임포터 id·이름·버전과 상태다: None(current), ImporterOutdated(등록 버전이 더 새),
    // NewerVersion(기록 버전이 더 새 — 재임포트가 거부한다), UnsupportedSourceFormat(등록 없음).
    Guid importerId{};
    String importerName;
    uint32 importerVersion = 0;
    AssetDiagnosticCode importer{};
    // 기록된 옵션 struct의 타입 번호다(옵션이 없는 임포터면 null). 임포터가 등록돼 있지 않아도
    // 안다. 어느 플러그인의 임포터였는지 PluginTypeOwners로 찾을 때 쓴다(Docs/Design/BuildTargets
    // 3.15절 BD69).
    TypeId optionsType{};
    // 기록 원본마다다(기록 순서). 도구가 만든 에셋이면 비고 importer는 None이다.
    Array<AssetImportSourceStatus> sources;

    // 소유 기록인지다.
    bool Owned() const noexcept {
        return owner == id;
    }
};

// asset-info 출력 선택이다(13절).
struct AssetInfoOptions {
    // JSON 출력(ExportJson)이다(기본은 `<경로>=<값>` 줄 — ExportLines).
    bool json = false;
    // 보고용 전체 출력(Report 용도 — Transient만 뺀다)이다(기본은 Edit 용도 — asset-set에 그대로
    // 넣을 수 있다).
    bool all = false;
};

// 마운트를 넘는 이동이 만들 금지된 참조 하나다(Docs/Design/AssetSystem 4.8절 5·7). referencer가
// target을 참조하는데, 옮긴 뒤에는 그 방향이 금지된다. 경로는 지금(옮기기 전) 경로다.
struct AssetMoveConflict {
    explicit AssetMoveConflict(Allocator& allocator) noexcept
        : referencerPath(allocator), targetPath(allocator) {
    }

    AssetMoveConflict(AssetMoveConflict&&) noexcept = default;
    AssetMoveConflict& operator=(AssetMoveConflict&&) noexcept = default;

    AssetId referencer{};
    AssetId target{};
    String referencerPath;
    String targetPath;
};

// 같은 동작에서 함께 옮기는 다른 에셋과 그 도착 마운트다(4.8절 7). 여러 에셋을 하나씩 Move하는
// 호출자가 넘긴다. 이동 전의 참조 검사가 이 에셋을 이미 도착한 것으로 본다.
struct AssetMovePeer {
    AssetId id{};
    AssetMount arrival = AssetMount::None;
};

// asset-move 결과다(7.1절 17 A2e2).
struct AssetMoveResult {
    explicit AssetMoveResult(Allocator& allocator) noexcept : conflicts(allocator) {
    }

    // 옮긴 패키지 수(파일이 있는 것과 저장하지 않은 새 패키지)와 더한 별칭 수다.
    usize packages = 0;
    usize aliases = 0;
    // CrossMountReference로 거부했을 때 어긴 참조 모두다(그 밖에는 빈다).
    Array<AssetMoveConflict> conflicts;
};

// asset-delete 결과다(7.1절 17 A2e3).
struct AssetDeleteResult {
    explicit AssetDeleteResult(Allocator& allocator) noexcept
        : path(allocator), referencerPaths(allocator), referencerIds(allocator),
          trashFile(allocator) {
    }

    // 지운(거부면 고른) 패키지 id와 논리 경로, 지운 별칭 수다.
    AssetId id{};
    String path;
    usize aliases = 0;
    // 디스크 참조자(색인 — 경로 키 순, 자신 제외)의 경로·id 사본이다(거부·force 모두 — 색인이
    // 바뀌어도 유효).
    Array<String> referencerPaths;
    Array<AssetId> referencerIds;
    // DeleteToTrash가 파일을 옮긴 휴지통 파일의 절대 경로다(Delete·저장하지 않은 새 패키지·이미
    // 디스크에 없던 파일이면 빈 값 — 되살릴 것이 없다).
    String trashFile;
};

// Restore 결과다(Docs/Design/RocksStrata 22.6절): 되살린 패키지 id와 정규화한 논리 경로.
struct AssetRestoreResult {
    explicit AssetRestoreResult(Allocator& allocator) noexcept : path(allocator) {
    }

    AssetId id{};
    String path;
};

// asset-fix-duplicate-id 결과다(7.1절 17 A2e4b): 고친 경로·옛 id·새 id, 옛 id를 쓰는 남은 항목의
// 경로들(다른 패키지의 옛 id 참조는 그쪽을 가리킨다 — 실패해도 고른 대상은 채운다).
struct AssetFixIdResult {
    explicit AssetFixIdResult(Allocator& allocator) noexcept
        : path(allocator), remaining(allocator) {
    }

    String path;
    AssetId oldId{};
    AssetId newId{};
    Array<String> remaining;
};

// asset-duplicate 결과다(7.1절 17 A2e3b): 사본 id와 정규화한 논리 경로.
struct AssetDuplicateResult {
    explicit AssetDuplicateResult(Allocator& allocator) noexcept : path(allocator) {
    }

    AssetId id{};
    String path;
};

// 참조를 고쳐 쓰는 복제 요청이다(7.1절 26 A2k — Advanced Copy). source는 `<path|AssetId>`(열기와
// 같다 — 별칭을 따른다), target은 새 논리 경로다. id가 null이면 새로 발급하고, 아니면 그 id로 쓴다
// (부르는 쪽이 여러 사본의 id를 미리 정해 서로의 참조를 remap으로 잇는다). remap은
// PackageWriteOptions::referenceRemap 규칙이다. group은 묶음 복제 문맥이다(Docs/Design/Prefab/
// 31-GroupDuplicate.ko.md 16.39.2절 G4 — null이면 묶음 없음, 있으면 remap이 그 표와 같고 id가 그
// 표의 source 사본 id여야 한다 — 다르면 InvalidArgument). 문자열·표·묶음은 부르는 동안만 쓴다.
struct AssetDuplicateRequest {
    StringView source{};
    StringView target{};
    AssetId id{};
    Span<const PackageAssetRemap> remap{};
    AssetDuplicateGroup* group = nullptr;
};

class ROCKS_ASSETDATABASE_API AssetService {
public:
    // layout은 초기화한 프로젝트 배치다(빌림 — 서비스보다 오래 산다).
    AssetService(Allocator& allocator, const ProjectLayout& layout,
                 const AssetServiceConfig& config) noexcept;
    AssetService(const AssetService&) = delete;
    AssetService& operator=(const AssetService&) = delete;

    // Content를 훑어 색인을 만들고(useCache면 캐시를 읽어 지문이 같은 파일은 다시 읽지 않는다 —
    // 없거나 맞지 않는 캐시는 없는 것과 같다) 에디터 패키지 집합을 연다. 다시 부르면
    // InvalidArgument다.
    // 오류: 설정 오류(타입·파일 시스템 없음 등) InvalidArgument, 색인 Rebuild의 오류(디렉터리
    // 열거 실패), 집합 Initialize의 오류, 할당 실패.
    Result<void> Initialize() noexcept;

    // 색인과 집합이다(Initialize 뒤).
    AssetIndex& Index() noexcept {
        return index_;
    }

    EditorPackageSet& Packages() noexcept {
        return set_;
    }

    // asset-new <Type> <path> [<속성>=<값>…]: path에 type(타입 도구 이름 — 에셋 클래스)의 새
    // 패키지를 만들고, 대입을 공개 전 대표 에셋에 모두 검증·게시한 뒤 함께 공개해 저장한다. 반환은
    // 새 AssetId다. lock은 이 프로젝트의 잡은 쓰기 잠금이다. 새 패키지의 객체는 공개 전이라 Weak
    // 참조와 새 패키지 자신을 가리키는 참조는 풀 수 없다(진단 Unresolved — 만든 뒤 Set으로 넣는다).
    //
    // 오류(failure 진단): Initialize 전 InvalidArgument, path 규칙 위반 InvalidPath /
    // InvalidArgument, 모르는 타입 이름 NotFound(진단 None), 에셋 클래스가 아니거나 추상 클래스
    // TypeMismatch / InvalidArgument, EditorPackageSet::Create의 오류(같은 경로 DuplicatePath 등),
    // 대입 오류 InvalidArgument(진단 None — diagnostics에 모두 모인다, 아무것도 만들지 않는다),
    // EditorPackageSet::Save의 오류(만든 패키지는 저장하지 않은 채 집합에 남는다), 할당 실패.
    Result<AssetId> New(const AssetDatabaseLock& lock, StringView type, StringView path,
                        Span<const reflection_text::TextAssignment> assignments,
                        reflection_text::TextDiagnostics& diagnostics,
                        Array<EditorWarning>* warnings = nullptr,
                        AssetDiagnostic* failure = nullptr) noexcept;

    // asset-new … --asset-id=<AssetId>(7.1절 27 A2l): id가 0이 아니면 그 값을 새 패키지 id로 쓴다
    // (0이면 위 New와 같다 — 새 id). 형식 판을 올린 뒤 원본 없는 엔진 콘텐츠를 같은 id로 다시
    // 만든다. 판정은 지정 id 임포트의 주 id와 같다(22 A2g — RequestedIdTaken).
    //
    // 오류(failure 진단): 위 New의 오류에 더해, 경로·별칭 판정 뒤 id가 색인 항목(중복 id 포함)·열린
    // 패키지·색인 진단의 asset(읽지 못하는 옛 판 파일)과 같으면 DuplicateAssetId / AlreadyExists
    // (related = 그 id — 아무것도 만들지 않는다).
    //
    // 사용 예:
    //   auto made = service.New(lock, "TerrainLayerInfo", "/Engine/Terrain/HoleLayer",
    //                           EngineTerrainHoleLayerId, assignments, diagnostics, &warnings,
    //                           &failure);
    Result<AssetId> New(const AssetDatabaseLock& lock, StringView type, StringView path, AssetId id,
                        Span<const reflection_text::TextAssignment> assignments,
                        reflection_text::TextDiagnostics& diagnostics,
                        Array<EditorWarning>* warnings, AssetDiagnostic* failure) noexcept;

    // asset-set <path|AssetId> <속성>=<값>…: 대상을 열고(Hard·EditorOnly 닫힘째) 대입을 모두
    // 검증한 뒤 한꺼번에 게시하고 저장한다. Weak 참조는 대상 패키지 안의 객체만 받는다(5.1절 —
    // 밖은 진단 Unresolved). force는 미해결 import를 null로 저장한다(--force —
    // 경고 DroppedUnresolvedImport). 빈 대입 목록도 저장한다. 대입 종류 Reset(`--reset=` — A5b2)은
    // 그 경로를 클래스 기본값으로 되돌리고(PlanRevert·ApplyRevert — binary 재생) override 집합에서
    // 그 경로로 시작하는 단위를 지운다. Reset은 다른 대입보다 먼저 적용하고, 같은 단위(한쪽이 다른
    // 쪽 접두)에 Reset과 다른 대입을 섞으면
    // InvalidArgument다(Docs/Design/RuntimeClassMetadata.ko.md 'A5b2 decode 명세' 묶음 순서).
    //
    // 오류(failure 진단): Initialize 전 InvalidArgument, 대상 텍스트 형식(논리 경로 규칙·36자
    // 소문자 AssetId) InvalidPath / InvalidArgument, 열기의 오류(EditorPackageSet::Open), 대입 오류
    // InvalidArgument(진단 None — diagnostics에 모두 모인다, 아무것도 바꾸지 않는다), Reset 경로
    // 해석·PlanRevert의 오류(레코드 없는 타입·컨테이너 경로·ReadOnly Unsupported 등 — 아무것도
    // 바꾸지 않는다), Reset과 대입의 단위 겹침 InvalidArgument, 되돌리기 적용 중 자원 오류(일부만
    // 되돌아간 채 저장하지 않는다), 게시의 오류, EditorPackageSet::Save의 오류(바뀐 값은 집합에
    // 남는다), 할당 실패.
    //
    // 편집 통지(Docs/Design/ChangeNotification.ko.md CN-D29): 사전 단계(해석·계획·검증·override
    // 예약)가 끝난 뒤 대입은 EditObjects 편집 하나다(origin Tool, 항목은 대입마다 — Reset
    // Committed | ResetToDefault·Set·Unset Committed·Erase ElementRemoved). 쓰기 콜백이 되돌리기·
    // 게시·override·원본 재구성·설정 정규화까지 하고 저장은 편집 뒤다. 편집의 CanEdit 거부
    // Unsupported·BeforeEdit 오류·Busy(같은 Registry의 진행 중 Interactive 포함)는 아무것도 바꾸지
    // 않는다. 대입이 없는 명령은 편집 없이 재구성·정규화·저장이다. 에셋 편집이라 에디터 데이터
    // 빌드만 있다.
#if ROCKS_WITH_EDITOR_DATA
    Result<void> Set(const AssetDatabaseLock& lock, StringView target,
                     Span<const reflection_text::TextAssignment> assignments, bool force,
                     reflection_text::TextDiagnostics& diagnostics,
                     Array<EditorWarning>* warnings = nullptr,
                     AssetDiagnostic* failure = nullptr) noexcept;
#endif

    // asset-info <path|AssetId>: 대상을 열어 대표 에셋의 값을 out 뒤에 쓴다(options — 줄·JSON,
    // Edit·Report). 참조는 논리 경로로 쓴다. 잠금을 잡지 않는다.
    //
    // 오류(failure 진단): Initialize 전 InvalidArgument, 대상 텍스트 형식 InvalidPath /
    // InvalidArgument, 열기의 오류, 출력의 오류(진단 None — 줄로 쓸 수 없는 값은 Unsupported,
    // 그때는 json을 쓴다), 할당 실패.
    Result<void> Info(StringView target, const AssetInfoOptions& options, String& out,
                      Array<EditorWarning>* warnings = nullptr,
                      AssetDiagnostic* failure = nullptr) noexcept;

    // asset-list [--type=<Type>] [--under=<path>]: 색인 항목을 경로 키 순으로 out에 붙인다. type이
    // 있으면 그 클래스와 파생의 대표 에셋만(등록되지 않은 타입의 항목은 맞지 않는다), under가
    // 있으면 그 논리 디렉터리 아래만(없으면 /Game 전체)이다. 항목 포인터는 색인이 바뀌기 전까지
    // 유효하다.
    //
    // 오류(failure 진단): Initialize 전 InvalidArgument, 모르는 타입 이름 NotFound(진단 None),
    // 클래스가 아닌 타입 TypeMismatch / InvalidArgument, under가 논리 디렉터리가 아님 InvalidPath /
    // InvalidArgument, 파생 판정의 그 밖 오류(TypeRegistry 종료 뒤 ShuttingDown 등 — 진단 None),
    // 할당 실패. 실패하면 out은 호출 전과 같다.
    Result<void> List(StringView type, StringView under, Array<const AssetIndexEntry*>& out,
                      AssetDiagnostic* failure = nullptr) noexcept;

    // 지금 색인을 캐시로 쓴다(7.1절 16 — 쓰기 명령이 끝날 때 부른다, 저장마다 쓰지 않는다). lock은
    // 이 프로젝트의 잡은 쓰기 잠금이다. 실패는 캐시만의 일이다(호출자는 경고 CacheNotWritten으로
    // 보고 한다). 오류: Initialize 전 InvalidArgument, WriteAssetIndexCache의 오류.
    Result<void> FlushCache(const AssetDatabaseLock& lock) noexcept;

    // asset-move <path|디렉터리> <새 path>: 패키지 하나·저장하지 않은 새 패키지·논리 디렉터리를 새
    // 경로로 옮긴다(7.1절 17 A2e2 — ID·참조는 그대로, 옮긴 패키지마다 옛 경로 별칭,
    // 대소문자·정규화만 바꾸는 이름 변경은 별칭 없음). 순서: 검사 → 집합 경로 표·색인 갱신 준비 →
    // 열린 패키지 Detach → 별칭 쓰기 → 대상 부모 디렉터리 → OS 이동 한 번(디렉터리도 — 디스크에
    // 없으면 건너뜀) → 확정. OS 이동이 실패하면 별칭 표를 되돌린다(되돌리지 못하면 경고
    // AliasNotRestored). 별칭 쓰기의 NotDurable은 경고 NotDurable이다. 프로젝트 소유 마운트끼리는
    // 마운트를 넘어 옮길 수 있다(4.8절 7 — 옛 경로 별칭은 원래 마운트의 표에 남는다). peers는 같은
    // 동작에서 함께 옮기는 에셋이다: 그 에셋과의 참조는 둘 다 옮긴 뒤의 위치로 본다(호출자가 모두
    // 옮기거나 되돌려야 한다).
    //
    // 오류(failure 진단): Initialize 전·잠금 아님 InvalidArgument, 마운트를 넘는데 한쪽이 엔진 소유
    // InvalidArgument, 옮긴 뒤의 참조 방향이 금지됨 CrossMountReference / InvalidArgument(asset =
    // 참조하는 쪽, related = 대상 — result.conflicts에 모두), 마운트를 넘는데 같은 id 파일이 둘
    // DuplicateAssetId / AlreadyExists, 경로 규칙 InvalidPath /
    // InvalidArgument, 원본이 없음 NotFound(진단 None), 원본 경로 키 둘 DuplicatePath /
    // AlreadyExists, 대상이 원본 아래 InvalidArgument, 대상이 차 있음(색인·파일·디렉터리·새 패키지·
    // missing 패키지·다른 에셋의 별칭) DuplicatePath / AlreadyExists, 새 경로 규칙 위반(길이)
    // InvalidPath, 별칭 표의 오류(Aliases·Write), Detach·디렉터리 만들기·OS 이동의 IO(진단 None과
    // 그 오류), 할당 실패 — 모두 패키지 파일·색인·집합 그대로(Detach는 되돌리지 않는다 — 메모리
    // bulk는 동작이 같다).
    Result<void> Move(const AssetDatabaseLock& lock, StringView source, StringView target,
                      AssetMoveResult& result, Array<EditorWarning>* warnings = nullptr,
                      AssetDiagnostic* failure = nullptr,
                      Span<const AssetMovePeer> peers = {}) noexcept;

    // asset-delete <path|AssetId> [--force]: 패키지 하나를 지운다(7.1절 17 A2e3). 대상은 지금
    // 이름이다(별칭으로 풀지 않는다). 색인 항목이면 파일을 지우고, 저장하지 않은 새 패키지면
    // 집합에서 닫기만 한다. 순서: 검사 → 색인 갱신 준비(removed) → 대상을 가리키는 별칭 지우기
    // 쓰기 → 집합에서 닫기(Discard — 저장하지 않은 편집을 버린다) → 파일 지우기 → 색인 확정.
    // 닫기·지우기가 실패하면 별칭 표를 되돌린다(되돌리지 못하면 경고 AliasNotRestored — 지우기
    // 실패면 패키지는 이미 닫혔고 파일·색인은 그대로다). 지운 별칭마다 경고 AliasRemoved, 별칭
    // 쓰기의 NotDurable은 경고 NotDurable이다. result는 실패해도 고른 대상과 디스크 참조자를
    // 담는다.
    //
    // 오류(failure 진단): Initialize 전·잠금 아님 InvalidArgument, 대상 텍스트 형식 InvalidPath /
    // InvalidArgument, 없음 NotFound(진단 None), 파일이 없는 파생 에셋의 id PermissionDenied(진단
    // None), 같은 경로 키 둘 DuplicatePath / AlreadyExists,
    // 같은 id 파일 둘 DuplicateAssetId / AlreadyExists, 디스크 참조자가 있고 force가 아님
    // ReferencedBy / InvalidArgument(related = 첫 참조자), 다른 열린 패키지가 메모리에서 참조함
    // ReferencedBy / Busy(force여도), 별칭 표의 오류(Aliases·Write), 색인 준비·닫기·파일 지우기의
    // 오류(진단 None과 그 오류), 할당 실패.
    Result<void> Delete(const AssetDatabaseLock& lock, StringView target, bool force,
                        AssetDeleteResult& result, Array<EditorWarning>* warnings = nullptr,
                        AssetDiagnostic* failure = nullptr) noexcept;

    // Delete와 같되 파일을 지우지 않고 trashDirectory(절대 경로 — 대상 마운트와 같은 볼륨, 없으면
    // 만든다)의 `<id>.rasset`으로 옮긴다(Docs/Design/RocksStrata 22.6절 — 에디터 되돌리기의
    // 휴지통). 옮긴 경로는 result.trashFile이다. 저장하지 않은 새 패키지는 닫기만 하고, 디스크에
    // 이미 없던 파일은 옮길 것이 없다(둘 다 trashFile이 빈 성공 — 되살릴 것이 없다). 휴지통
    // 디렉터리 만들기·대상 점유 검사는 바꾸기 전에 한다. 휴지통 이름이 id라 같은 id를 다시 지우려면
    // 앞의 휴지통 파일이 비어 있어야 한다(되살리기가 옮겨 가거나 호출자가 지운다).
    //
    // 오류: Delete의 오류(빈 trashDirectory InvalidArgument), 휴지통 디렉터리를 만들지 못함(진단
    // None과 그 파일 오류), 휴지통 파일이 이미 있음 AlreadyExists(진단 None), 옮기기의 파일
    // 오류(다른 볼륨 Unsupported — 진단 None). 옮기기가 실패하면 디스크·색인·별칭은 그대로이지만
    // 열려 있던 대상 패키지는 이미 닫혔다(Delete와 같다 — 저장하지 않은 편집은 버려졌다).
    Result<void> DeleteToTrash(const AssetDatabaseLock& lock, StringView target, bool force,
                               StringView trashDirectory, AssetDeleteResult& result,
                               Array<EditorWarning>* warnings = nullptr,
                               AssetDiagnostic* failure = nullptr) noexcept;

    // DeleteToTrash가 옮긴 휴지통 파일 trashFile(절대 경로)을 논리 경로 target의 Content 파일로
    // 되돌리고 색인을 갱신한다(Docs/Design/RocksStrata 22.6절). 별칭은 되살리지 않는다. 경로·id가
    // 색인·별칭 표·집합(열린 패키지·저장하지 않은 새 패키지·missing 패키지 파일 이름)·디스크
    // 어디에도 없어야 한다. `/Engine`은 엔진 쓰기 잠금 아래에서 한다. result는 성공 때만 쓴다
    // (실패하면 내용이 정해지지 않는다).
    //
    // 오류(failure 진단): Initialize 전·잠금 아님·마운트 없음 InvalidArgument, 경로 규칙
    // InvalidPath / InvalidArgument, 휴지통 파일 없음 NotFound(진단 None), 휴지통 파일 판정
    // 실패(그 진단과 오류 — 에디터 패키지가 아님 등), 경로 점유(색인·별칭·새 패키지·missing
    // 패키지·디스크) DuplicatePath / AlreadyExists, id 점유(색인·집합) DuplicateAssetId /
    // AlreadyExists, 별칭 표의 오류, 엔진 잠금 Busy, 부모 디렉터리·옮기기의 파일 오류(진단 None),
    // 할당 실패 — 모두 색인·휴지통 파일 그대로다(옮기기가 실패하면 만든 부모 디렉터리는 남는다).
    Result<void> Restore(const AssetDatabaseLock& lock, StringView trashFile, StringView target,
                         AssetRestoreResult& result, AssetDiagnostic* failure = nullptr) noexcept;

    // asset-orphans-delete <path>: 고아 출력(7.1절 17 A2e4 — AssetIndex::OrphanReason)만 지운다.
    // 경로는 지금 이름이다(별칭으로 풀지 않는다). 고아면 Delete(lock, path, force = false)와 같다
    // (참조자가 있으면 거부 — 강제는 asset-delete --force).
    //
    // 오류(failure 진단): Initialize 전·잠금 아님 InvalidArgument, 경로 규칙 InvalidPath /
    // InvalidArgument, 없음 NotFound(진단 None), 같은 경로 키 둘 DuplicatePath / AlreadyExists,
    // 고아가 아님 InvalidArgument(진단 None), Delete의 오류.
    Result<void> DeleteOrphan(const AssetDatabaseLock& lock, StringView path,
                              AssetDeleteResult& result, Array<EditorWarning>* warnings = nullptr,
                              AssetDiagnostic* failure = nullptr) noexcept;

    // asset-import <path> <source>… [--importer=<이름>] [설정…](7.1절 18 A2f1b): sources를 읽어
    // 임포터(importer 이름 — 비면 첫 원본 확장자의 기본, 원본이 여럿이면 모든 원본 확장자의 기본이
    // 같아야 한다)로 출력을 만들고 ImportRecord와 함께 저장한다. assignments는 첫 이름이 옵션
    // struct 필드면 옵션(ImportRecord options), 아니면 주 출력의 설정(임포트 뒤 대입)이다. 저장은
    // 다른 출력(참조 기록·ImportOwner) 먼저, 주 출력(소유 기록) 마지막이다. 저장 전 실패면 아무것도
    // 쓰지 않고, 중간 저장 실패면 이번에 쓴 출력 파일을 지운다(못 지우면 경고 OrphanNotDeleted).
    // 경고: ImportWarning(AbsoluteSourcePath·임포터 경고)·NotDurable·OrphanNotDeleted. 이번에 연
    // 패키지(출력·그 의존·OpenAsset 대상)는 성공·실패 모두 닫는다. 구성원 하나짜리 ImportGroup과
    // 같은 본문이다(진단 detail은 원본 번호 등 원래 뜻 — 7.1절 19 A2f3d). ids는 지정 id다(7.1절
    // 22 A2g — AssetImportIds, 기본은 모두 새 id). reservedKeys는 독립 에셋이 피할 경로다
    // (AssetImportGroupMember::reservedKeys).
    //
    // 오류(failure 진단): Initialize 전·잠금 아님·원본 없음 InvalidArgument, 경로 규칙 InvalidPath,
    // 집합이 쓰기 보호하는 마운트(EditorPackageSet::ProtectsMount — 편집기의 `/Engine`)
    // PermissionDenied(진단 None — 원본을 읽기 전), OpenAsset 대상·전파 대상이 쓰기 보호
    // PermissionDenied(진단 None, asset = 그 대상), 별칭·점유(색인 밖 디스크 파일 포함 — 원본을
    // 읽기 전) DuplicatePath / AlreadyExists, 지정 출력 항목 규칙(키·0 id·같은 키·상한
    // MaxImporterOutputs - 1) InvalidImportOption / InvalidArgument(detail = 항목 번호), 지정 id
    // 점유 DuplicateAssetId / AlreadyExists(related = 그 id), 지정 출력 키를 임포터가 만들지 않음
    // InvalidImportOption / InvalidArgument(detail = 항목 번호), 임포터 없음(이름·확장자·표
    // 없음)·원본 확장자의 기본이 다름(미리 보는 임포터는 고정 역할 원본의 확장자만 본다)
    // UnsupportedSourceFormat / NotFound·Unsupported, 역할이 임포터 roles와 다름·미리 보는 임포터의
    // 문서가 그 역할을 가리키지 않음·옵션 대입 오류 InvalidImportOption / InvalidArgument, 원본
    // 루트 표·원본 위치(상대 경로 등)·읽기 오류 InvalidSource / 그 오류, 원본 없음 MissingSource /
    // NotFound, 원본 합 상한 InvalidSource / CapacityExceeded, 옵션도 설정도 아닌 이름
    // UnknownProperty / InvalidArgument(detail = 대입 번호), 임포터 실패(Fail로 남긴 진단 또는
    // None), 주 출력을 만들지 않음 InvalidArgument, 설정 대입 오류 InvalidArgument(진단 None —
    // diagnostics), 기록 쓰기·저장의 오류, 할당 실패.
    //
    // 사용 예:
    //   const AssetImportSourceInput sources[] = {{DefaultImportSourceRole, "C:/Art/Rock.png"}};
    //   AssetImportResult result(allocator);
    //   auto imported = service.Import(lock, "/Game/Rock", sources, {}, assignments, diagnostics,
    //                                  result, &warnings, &failure);
    Result<void> Import(const AssetDatabaseLock& lock, StringView path,
                        Span<const AssetImportSourceInput> sources, StringView importer,
                        Span<const reflection_text::TextAssignment> assignments,
                        reflection_text::TextDiagnostics& diagnostics, AssetImportResult& result,
                        Array<EditorWarning>* warnings = nullptr,
                        AssetDiagnostic* failure = nullptr, const AssetImportIds& ids = {},
                        Span<const StringView> reservedKeys = {}) noexcept;

    // asset-reimport <path> [--source=<파일> | --source.<역할>=<파일>…] [설정…](7.1절 18 A2f2a):
    // path(지금 이름 — 별칭으로 풀지 않는다)의 소유 기록대로 원본을 다시 읽어 기록의 임포터로
    // 출력을 제자리 갱신한다. overrides는 원본 바꾸기다(역할이 빈 하나 = `--source=` — 기록 원본이
    // 하나일 때만, 아니면 기록에 있는 역할). 옵션은 기록 Record에 명시 대입만 더한다. 기록 출력은
    // AssetId로 찾는다(이동해도 따라간다 — 색인에 없으면 그 key는 새 출력). 임포터가 청하지 않은
    // 기존 출력은 경고 OrphanedOutput. 저장·되돌리기·경고는 Import와 같다(이미 저장한 기존 출력은
    // 실패해도 새 내용으로 남는다 — 같은 재임포트를 다시 하면 수렴한다).
    //
    // 오류(failure 진단): Initialize 전·잠금 아님 InvalidArgument, 경로 규칙 InvalidPath, 없음
    // NotFound(진단 None), 같은 경로 키 둘 DuplicatePath, 같은 id 둘 DuplicateAssetId(주 출력·출력
    // — asset), 읽기 전용 NewerVersion / Unsupported, 집합이 쓰기 보호하는 마운트
    // PermissionDenied(진단 None, asset = 주 출력), 기록 없음·참조 기록(related = owner)·출력의
    // 기록이 이 owner의 참조 기록이 아님(asset·related) InvalidArgument, 주 출력·출력이 열려 있음
    // Busy(asset), 임포터 없음 UnsupportedSourceFormat / Unsupported, 기록 임포터 버전이 더 새
    // NewerVersion / Unsupported, 기록 역할이 임포터 roles와 다름·모르는 바꾸기 역할·`--source=`의
    // 원본 수·옵션 기록 형식 InvalidImportOption, 모르는 원본 루트 MissingSource(detail = 원본
    // 번호), Import의 원본·대입·임포터·출력(타입이 다른 기존 출력 TypeMismatch / InvalidArgument)·
    // 저장 오류, 할당 실패.
    //
    // replaceSources(7.1절 19 A2f3b — 가변 원본)면 overrides가 새 원본 전체다(새 임포트와 같은 역할
    // 규칙: 고정 역할 정확히 한 번씩 + 접두 역할, 역할 없는 원본 하나는 유일한 고정 역할), 기록
    // 원본은 버린다. 비거나 규칙 위반이면 InvalidImportOption이다.
    //
    // 첫 임포트(7.1절 32 A2q): path에 임포트 기록이 없어도 overrides를 줬고 그 타입을 채우는
    // 임포터(AssetImporterInfo::fillsExistingAsset)가 있으면 그 임포터로 넣는다. overrides가 새
    // 원본 전체다(replaceSources와 같다). 판정한 뒤 파일에 기록이 생겼으면 ExternalModification /
    // StaleHandle이다.
    Result<void> Reimport(const AssetDatabaseLock& lock, StringView path,
                          Span<const AssetImportSourceInput> overrides,
                          Span<const reflection_text::TextAssignment> assignments,
                          reflection_text::TextDiagnostics& diagnostics, AssetImportResult& result,
                          Array<EditorWarning>* warnings = nullptr,
                          AssetDiagnostic* failure = nullptr, bool replaceSources = false) noexcept;

    // 열린 채 재임포트(Docs/Design/MeshEditor 10.10절): Reimport와 같은 일을 열린 객체에 하고
    // 저장하지 않는다. 고친 패키지는 열린 채 dirty로 남고 저장은 사용자가 한다. 이번에 열었지만
    // 고치지 않은 패키지(의존, OpenAsset 대상, 다시 쓰지 않은 참조자, 고아 출력)도 열린 채 남는다 —
    // 실행 취소 기록이 그 객체를 가리킬 수 있어 닫지 않는다. 저장하지 않은 앞선
    // 재임포트 위에 다시 할 수 있다(기록·출력을 디스크 색인보다 열린 패키지에서 먼저 찾는다).
    // assignments는 임포트 옵션만이다. 이미 있던 객체마다 쓰기 직전에 observer를 부른다.
    //
    // 실패하면 이미 쓴 객체와 이번에 연·만든 패키지를 그대로 두고 돌아온다(임포트 상태는 바뀌지
    // 않는다). 부르는 쪽이 observer에서 기록한 옛 값으로 되돌린 뒤, 부르기 전에 CollectOpen으로
    // 적어 둔 before로 EditorPackageSet::CloseTemporary를 부른다. result는 비운다.
    //
    // 오류(failure 진단): Reimport와 같되 열려 있음·저장하지 않은 편집의 Busy가 없고, 출력 설정
    // 대입은 UnknownProperty / InvalidArgument, 고칠 패키지가 EditorPackageSet::CheckWritable을
    // 통과하지 못함(그 진단 — 출력은 임포터를 부르기 전에 모두 본다), observer의 오류(진단 None).
    //
    // importer가 비지 않으면 그 이름의 임포터로만 넣는다(AssetSystem 7.1절 32의 3.1). 기록이 없으면
    // 첫 임포트이고 fillsExistingAsset은 보지 않는다. 더해지는 오류: 모르는 이름
    // UnsupportedSourceFormat / NotFound, 다른 임포터의 기록 Unsupported(진단 None), 출력 타입이
    // 에셋과 다름 TypeMismatch / InvalidArgument.
    //
    // 사용 예:
    //   Array<AssetId> before(allocator);
    //   if (auto open = set.CollectOpen(before); !open) { return open; }
    //   AssetReimportOpenResult result(allocator);
    //   if (auto done = service.ReimportOpen(lock, "/Game/Rock", {}, {}, recorder, diagnostics,
    //                                        result, &warnings, &failure); !done) {
    //       recorder.Restore();
    //       (void)set.CloseTemporary(before.View());
    //       return done;
    //   }
    Result<void> ReimportOpen(const AssetDatabaseLock& lock, StringView path,
                              Span<const AssetImportSourceInput> overrides,
                              Span<const reflection_text::TextAssignment> assignments,
                              AssetReimportObserver& observer,
                              reflection_text::TextDiagnostics& diagnostics,
                              AssetReimportOpenResult& result,
                              Array<EditorWarning>* warnings = nullptr,
                              AssetDiagnostic* failure = nullptr, bool replaceSources = false,
                              StringView importer = {}) noexcept;

    // 묶음 임포트(7.1절 19 A2f3d UXR11): 서로 Hard로 참조하는 주 출력들(Unreal 교환의 Hard 순환
    // 단위 등)을 한 번에 임포트·재임포트하고 저장한다. 순서: 구성원마다 Import·Reimport와 같은
    // 판정(하나라도 실패하면 아무것도 쓰지 않는다) → 새 구성원의 주 출력을 먼저 만든다(임포터가
    // 문맥 MemberAsset·OpenAsset으로 다른 구성원을 건다) → 구성원 순서대로 임포터 호출 → 저장. 저장
    // 순서는 새 비주 출력 → 새 주 출력 → 기존 비주 출력 → 기존 주 출력(무리 안에서는 구성원·Output
    // 순서)이다. 새 파일 무리에서 실패하면 이번에 쓴 새 파일을 지우고(못 지우면 OrphanNotDeleted),
    // 기존 파일을 하나라도 교체한 뒤의 실패는 새 파일을 지우지 않는다(교체한 기존 파일이 가리킬 수
    // 있다 — 재임포트 구성원은 다시 실행하면 고아 입양·기록 출력 재사용으로 수렴한다). 다중 파일
    // 원자 교체는 없다(한계).
    // results는 구성원마다 하나(members와 같은 수 — 호출자가 만든다)이고 실패하면 비운다. 단 기존
    // 파일을 교체한 뒤의 실패는 주 출력까지 저장한 구성원의 결과를 남긴다 — 새 구성원이 그렇게
    // 남았으면 다음 실행에서 그 구성원을 재임포트로 넘긴다(새 임포트로 다시 하면 DuplicatePath).
    // 재임포트의 고아 출력 입양(AssetIndex::FindByOwner)은 기록 출력과 합쳐
    // MaxImporterOutputs까지다 (넘으면 CapacityExceeded).
    //
    // 오류(failure 진단 — detail = 실패한 구성원 번호, asset이 비면 그 구성원의 주 출력):
    // Initialize 전·잠금 아님·구성원 0개 또는 MaxImportGroupMembers 초과·results 수가 다름·구성원
    // 입력 규칙(AssetImportGroupMember)·같은 경로 둘 InvalidArgument, 재임포트 구성원의 지정 id
    // InvalidImportOption / InvalidArgument, 구성원 사이 지정 id·주 id 겹침 DuplicateAssetId /
    // AlreadyExists(related = 그 id — 7.1절 22 A2g), 구성원의 Import·Reimport 오류(다른 구성원의
    // 주 경로를 추가 출력이 청함 DuplicatePath / AlreadyExists 포함 — 지정 출력 경로도 그 단계에서
    // 본다), 할당 실패.
    //
    // 사용 예(Hard 순환 둘 — 임포터는 OpenAsset(MemberAsset(1 - GroupIndex()))로 상대를 건다):
    //   const AssetImportGroupMember members[] = {{"/Game/A", sourcesA}, {"/Game/B", sourcesB}};
    //   AssetImportResult results[] = {AssetImportResult(allocator), AssetImportResult(allocator)};
    //   auto imported = service.ImportGroup(lock, members, diagnostics, results, &warnings,
    //                                       &failure);
    Result<void> ImportGroup(const AssetDatabaseLock& lock,
                             Span<const AssetImportGroupMember> members,
                             reflection_text::TextDiagnostics& diagnostics,
                             Span<AssetImportResult> results,
                             Array<EditorWarning>* warnings = nullptr,
                             AssetDiagnostic* failure = nullptr) noexcept;

    // 원본 파일 하나(절대 OS 경로)를 이름 없이 임포트하면 맡을 임포터다(Docs/Design/MeshEditor
    // 10.12절 7 — 확장자 기본 임포터가 파일 내용을 보고 다른 임포터를 고를 수 있다). 임포터 표나
    // 맞는 확장자가 없으면 null이다. 파일을 읽지 못하거나 미리 보기가 실패하면 확장자 기본 임포터를
    // 준다 (원인은 Import가 알린다). 파일 전체를 읽을 수 있으므로 프레임마다 부르지 않는다.
    //
    // 사용 예:
    //   const AssetImporter* importer = service.FindImporter("C:/Art/Hero.glb");
    //   if (importer != nullptr && importer->Info().outputType == TypeIdOf<SkeletalMesh>()) { ... }
    AssetImporter* FindImporter(StringView sourceFile) noexcept;

    // sourceFile(절대 OS 경로)을 무엇으로 가져올지 답한다(Docs/Design/AssetSystem 7.1절 29): 새
    // 임포트가 고를 임포터, 하나로·시퀀스로 가져오는 짝, 이어지는 번호의 파일들. 하나씩 읽는
    // 임포터는 파일을 읽지 않고 폴더만 본다. 그 밖의 미리 보는 임포터는 파일을 읽는다. 읽기나 미리
    // 보기가 실패하면 확장자의 임포터만 채우고 성공한다(까닭은 Import가 알린다). 오류: 맞는
    // 임포터가 없음 NotFound, 할당 실패.
    //
    // 사용 예:
    //   AssetImportPreview preview(allocator);
    //   if (service.PreviewImport("D:/Vfx/Smoke_0001.vdb", preview) &&
    //       preview.importer == preview.sequence) { /* 여러 파일이 에셋 하나가 된다 */ }
    Result<void> PreviewImport(StringView sourceFile, AssetImportPreview& out) noexcept;

    // importer(previewsOptions인 임포터)가 sourceFile에서 고를 수 있는 것을 out에 채운다.
    // sourceFile에 고를 것이 없으면 numberedFiles(PreviewImport의 답 — 파일 하나만 볼 때는
    // 비운다)를 번호 순으로 이어서 본다. 파일을 통째로 읽는다. 실패하면 out은 그대로다. 오류(진단은
    // failure): 답하지 않는 임포터·맞지 않는 답 InvalidArgument, 파일 없음 NotFound(MissingSource),
    // 상한 초과·읽기 오류· 손상·모든 파일이 빔 NotFound(InvalidSource), 지원하지 않는
    // 형식(UnsupportedSourceFormat), 할당 실패.
    //
    // 사용 예:
    //   AssetImportOptionPreview options(allocator);
    //   auto read = service.PreviewImportOptions(file, *preview.importer,
    //                                            preview.numberedFiles.View(), options, &failure);
    Result<void> PreviewImportOptions(StringView sourceFile, AssetImporter& importer,
                                      Span<const AssetImportNumberedFile> numberedFiles,
                                      AssetImportOptionPreview& out,
                                      AssetDiagnostic* failure = nullptr) noexcept;

    // 임포트할 수 있는 파일 path(절대 OS 경로)와 그 파일이 꼭 필요로 하는 옆 파일들을 임포트와 같은
    // 규칙으로 읽는다(Docs/Design/MeshEditor 10.14절 1 — 메시 편집기의 LOD 임포트). 에셋을 만들지
    // 않고 잠금도 필요 없다. 없어도 되는 파일(그림)은 읽지 않는다. 실패하면 out은 그대로다.
    //
    // 사용 예:
    //   AssetImportFile file(allocator);
    //   if (auto read = service.ReadImportFile("D:/Art/Rock_LOD1.gltf", file, &failure); read) {
    //       auto parsed = reader.read(file.sources.View(), mesh);
    //   }
    //
    // 오류(failure 진단 — detail = 읽은 차례): 맞는 확장자 없음 UnsupportedSourceFormat /
    // Unsupported, 원본 루트 표의 오류, 파일 없음 MissingSource / NotFound, 상한 초과 InvalidSource
    // / CapacityExceeded, 미리 보기 실패 InvalidSource, 할당 실패.
    Result<void> ReadImportFile(StringView path, AssetImportFile& out,
                                AssetDiagnostic* failure = nullptr) noexcept;

    // 원본 파일 path(절대 OS 경로)의 기록 위치를 out에 쓴다(AssetSourceRoots::Locate — 루트 표는
    // 부를 때마다 읽는다). 파일은 보지 않는다. 오류: 열지 않은 서비스 NotReady, 루트 표의 오류,
    // Locate의 오류. 실패하면 out은 쓸 수 없다.
    Result<void> LocateImportFile(StringView path, AssetSourceLocation& out) noexcept;

    // 기록 위치(root·relative)를 지금 루트로 풀어 out에 절대 경로를 쓴다(Docs/Design/MeshEditor
    // 10.14절 5). exists를 주면 그 파일이 있는지도 본다. 확인할 수 없는 파일(끊긴 서버 등)은 없는
    // 것이고, 그 확인은 오래 걸릴 수 있다. 화면을 지을 때는 exists를 주지 않는다.
    //
    // 사용 예:
    //   String path(allocator);
    //   bool exists = false;
    //   auto found = service.ResolveImportFile(lod.importFile.root.View(),
    //                                          lod.importFile.path.View(), path, &exists);
    //
    // 오류: 열지 않은 서비스 NotReady, 루트 표의 오류, 모르는 root NotFound, 기록 규칙 위반
    // InvalidArgument, 할당 실패. 실패하면 out은 빈 글이고 exists는 거짓이다.
    Result<void> ResolveImportFile(StringView root, StringView relative, String& out,
                                   bool* exists = nullptr) noexcept;

    // asset-info <path|AssetId> --import(7.1절 18 A2f2b): 대상의 ImportRecord를 디스크에서 읽어
    // 임포트 상태를 out에 쓴다. 패키지를 열지 않는다(파일의 ImportRecord 칸만 부분 읽기 — 상태는
    // 디스크 기준이고 열린 패키지를 남기지 않는다). 잠금을 잡지 않는다. 대상 경로는 별칭으로도
    // 푼다(경고 AliasResolved). 원본마다 크기를 먼저 보고 같으면 고정 버퍼로 흘려 읽어 SHA-256을
    // 비교한다(check가 Presence면 있는지만 본다 — 상태는 None·MissingSource·InvalidSource뿐).
    // 원본의 상태(없음·바뀜·읽기 오류)는 실패가 아니라 out의 상태다.
    //
    // 오류(failure 진단): Initialize 전 InvalidArgument, 대상 텍스트 형식 InvalidPath /
    // InvalidArgument, 없음 NotFound(진단 None), 파일이 없는 파생 에셋의 id PermissionDenied(진단
    // None), 같은 경로 키 둘 DuplicatePath / AlreadyExists,
    // 같은 id 둘 DuplicateAssetId / AlreadyExists, 파일 읽기 실패(열기 — 사라졌으면 MissingFile /
    // NotFound, 부분 읽기의 진단), 헤더 id가 색인과 다름 ExternalModification / StaleHandle, 기록
    // 없음 InvalidArgument(진단 None), 읽지 못하는 기록(다른 스키마·더 새 버전) NewerVersion /
    // Unsupported, 기록 형식 위반 CorruptPackage(칸 ImportRecord), 원본 루트 표 Load의 오류, 할당
    // 실패(진단 None). 실패하면 out은 정해지지 않는다.
    //
    // 사용 예:
    //   AssetImportStatus status(allocator);
    //   if (service.ImportStatus("/Game/Rock", status)) {
    //       for (const AssetImportSourceStatus& source : status.sources) {
    //           if (source.state == AssetDiagnosticCode::SourceChanged) { /* 재임포트 권장 */ }
    //       }
    //   }
    Result<void>
    ImportStatus(StringView target, AssetImportStatus& out,
                 Array<EditorWarning>* warnings = nullptr, AssetDiagnostic* failure = nullptr,
                 AssetImportSourceCheck check = AssetImportSourceCheck::Content) noexcept;

    // 열린 패키지 id의 메모리에 있는 임포트 기록으로 상태를 본다(Docs/Design/MeshEditor 10.11절 3).
    // 저장하지 않은 재임포트(ReimportOpen)가 원본을 바꿨으면 디스크의 기록과 다르다. 결과와 원본
    // 검사는 ImportStatus와 같다.
    //
    // 오류(failure 진단): Initialize 전 InvalidArgument, 열리지 않음 NotFound(진단 None), 기록
    // 없음과 그 뒤는 ImportStatus와 같다. 실패하면 out은 정해지지 않는다.
    //
    // 사용 예:
    //   AssetImportStatus status(allocator);
    //   if (auto shown = service.OpenImportStatus(id, status, nullptr,
    //                                             AssetImportSourceCheck::Presence); !shown) { ...
    //                                             }
    Result<void>
    OpenImportStatus(AssetId id, AssetImportStatus& out, AssetDiagnostic* failure = nullptr,
                     AssetImportSourceCheck check = AssetImportSourceCheck::Content) noexcept;

    // asset-fix-duplicate-id <path>: 같은 id 파일 둘 이상 가운데 path의 파일을 새 id로 다시 쓴다
    // (7.1절 17 A2e4b — EditorPackageSet::FixDuplicateId). 경로는 지금 이름이다(별칭으로 풀지
    // 않는다). 고아가 생기면 경고 OrphanedOutput.
    //
    // 오류(failure 진단): Initialize 전·잠금 아님 InvalidArgument, 경로 규칙 InvalidPath /
    // InvalidArgument, 없음 NotFound(진단 None), 같은 경로 키 둘 DuplicatePath / AlreadyExists,
    // 같은 id가 아님 InvalidArgument(진단 None·asset), id 발급 실패, FixDuplicateId의 오류, 할당
    // 실패.
    Result<void> FixDuplicateId(const AssetDatabaseLock& lock, StringView path,
                                AssetFixIdResult& result, Array<EditorWarning>* warnings = nullptr,
                                AssetDiagnostic* failure = nullptr) noexcept;

    // text-fix-ids `--apply`의 에셋 하나다(Docs/Design/Localization 7.3절 "LZ5c3e2b1 구현 규칙"
    // e2b1c — Strata의 TextSyncAssetWriter가 부른다): path(지금 이름 — 별칭으로 풀지 않는다)의 색인
    // 항목을 찾아 그 AssetId가 expected인지 보고, 에셋 문구 가운데 id가 chosen에 든 것만
    // DeriveDuplicatedTextId(expected, 옛 id)로 바꿔 같은 경로에 쓴다(EditorPackageSet::
    // ReissueTextIds). 경로로 찾아 expected와 대조하는 것은 모은 뒤 그 경로가 여전히 같은 에셋인지
    // 보기 위해서다(다른 에셋에 쓰지 않는다). `/Engine` 경로도 받는다(AssetId가 그대로다 —
    // 엔진 쓰기 잠금이 필요하다).
    //
    // 사용 예(호스트 writer):
    //   auto reissued = service.ReissueTextIds(lock, entry.path.View(), entry.id, oldIds,
    //                                          &warnings, &failure);
    //
    // 인자: chosen은 비지 않은 GuidLess 엄격 오름차순·null 없는 목록이고 호출 동안만 쓴다.
    // warnings·failure는 null일 수 있다.
    //
    // 오류(failure 진단 — 앞에서 걸리면 아무것도 쓰지 않는다): Initialize 전·잠금 아님
    // InvalidArgument, 경로 규칙 InvalidPath / InvalidArgument, 없음 NotFound(진단 None), 같은 경로
    // 키 둘 DuplicatePath / AlreadyExists, 찾은 AssetId가 expected와 다름 WrongContext(진단 None,
    // asset = 찾은 id, related = expected), EditorPackageSet::ReissueTextIds의 오류(같은 id 파일이
    // 둘이면 열기의 DuplicateAssetId — 어느 파일인지 가리지 않고 쓰지 않는다), 할당 실패.
    Result<void> ReissueTextIds(const AssetDatabaseLock& lock, StringView path, AssetId expected,
                                Span<const Guid> chosen, Array<EditorWarning>* warnings,
                                AssetDiagnostic* failure) noexcept;

    // asset-duplicate <path|AssetId> <새 path>: 원본을 열고(열기와 같다 — 별칭을 따른다) 그 메모리
    // 상태를 새 id로 새 경로에 쓴다(7.1절 17 A2e3b — EditorPackageSet::Duplicate). 대상 경로가
    // 어느 에셋의 별칭이든 점유다(새 에셋에는 별칭이 없다). 사본은 열지 않는다.
    //
    // 오류(failure 진단): Initialize 전·잠금 아님 InvalidArgument, 대상 경로 규칙 InvalidPath /
    // InvalidArgument, 별칭 표의 오류, 대상이 별칭 DuplicatePath / AlreadyExists(related = 별칭
    // 대상), 원본 열기의 오류(OpenTarget), id 발급 실패(진단 None), EditorPackageSet::Duplicate의
    // 오류, 할당 실패.
    Result<void> Duplicate(const AssetDatabaseLock& lock, StringView source, StringView target,
                           AssetDuplicateResult& result, Array<EditorWarning>* warnings = nullptr,
                           AssetDiagnostic* failure = nullptr) noexcept {
        return Duplicate(lock, AssetDuplicateRequest{source, target, {}, {}}, result, warnings,
                         failure);
    }

    // 요청 복제다(7.1절 26 A2k). 위 Duplicate와 같되 request.id가 null이 아니면 그 id로 쓰고(열려
    // 있거나 색인에 있으면 DuplicateAssetId / AlreadyExists — 집합 검사, related = 그 id),
    // request.remap을 집합에 넘긴다(규칙 위반은 InvalidArgument). 다른 오류는 위와 같다.
    //
    // 사용 예:
    //   const PackageAssetRemap remap[] = {{texture, textureCopy}};
    //   AssetDuplicateRequest request{"/Game/M", "/Game/Copy/M", materialCopy, remap};
    //   AssetDuplicateResult result(allocator);
    //   if (service.Duplicate(lock, request, result, &warnings, &failure)) { /* result.id */ }
    Result<void> Duplicate(const AssetDatabaseLock& lock, const AssetDuplicateRequest& request,
                           AssetDuplicateResult& result, Array<EditorWarning>* warnings = nullptr,
                           AssetDiagnostic* failure = nullptr) noexcept;

    // path의 색인 항목이다. 그 경로에 에셋이 없으면 별칭으로 찾으므로, 옮기거나 이름을 바꾼 에셋의
    // 옛 경로도 된다. 설정이나 명령의 인수에 적힌 경로를 읽을 때 쓴다. 패키지를 열지 않는다. 항목
    // 포인터는 색인이 바뀌기 전까지 유효하다. warnings가 있으면 별칭으로 푼 경고 AliasResolved나
    // 별칭 표를 읽지 못한 경고 AliasTableUnreadable을 붙이고, failure가 있으면 그 표의 진단을 둔다
    // (다른 실패에서는 건드리지 않는다). 오류: 어느 쪽에도 없거나 별칭의 대상이 색인에 없으면
    // NotFound, 색인의 그 밖의 오류(AssetIndex::FindByPath), 별칭을 읽지 못한 오류(Aliases), 경고를
    // 붙이지 못한 할당 실패.
    //
    // 사용 예:
    //   auto path = ParseLogicalPath(allocator, settings.defaultLayerInfoObject.View());
    //   auto entry = path ? service.FindEntry(path.Value()) : ...;
    Result<const AssetIndexEntry*> FindEntry(const LogicalPath& path,
                                             Array<EditorWarning>* warnings = nullptr,
                                             AssetDiagnostic* failure = nullptr) noexcept;

    // mount의 별칭 표다(처음 부를 때 packages.files에서 읽는다 — 7.1절 17 A2e1, 실패하면 다음
    // 호출이 다시 읽는다). `/Game`은 프로젝트 Config, `/Engine`은 엔진 Config의
    // 표다(Docs/Design/AssetSystem 4.7절 5 "EC1b 구현 세부" 3). 오류(failure 진단): Initialize 전
    // InvalidArgument, AssetAliasTable::Load의 오류.
    Result<AssetAliasTable*> Aliases(AssetMount mount, AssetDiagnostic* failure = nullptr) noexcept;

    // asset-alias-remove <옛 path>: 그 경로 마운트의 표에서 그 경로 키의 별칭을 지워
    // 쓴다(`/Engine`은 엔진 쓰기 잠금 아래). notDurable은 교체 뒤 동기화를 확인하지 못했는지다.
    // 오류(failure 진단): Aliases의 오류, 경로 규칙 위반 InvalidPath / InvalidArgument, 별칭이
    // 없으면 NotFound(진단 None), AssetAliasTable::Write의 오류.
    Result<void> AliasRemove(const AssetDatabaseLock& lock, StringView path, bool& notDurable,
                             AssetDiagnostic* failure = nullptr) noexcept;

    // asset-alias-prune: 지금 시각(config.clock)으로 mount 표의 만료 항목 가운데 그 표 Config
    // 텍스트에서 쓰이지 않은 것을 지운다(AssetAliasTable::Prune — 기본 `/Game`, `/Engine`은 엔진
    // 쓰기 잠금 아래, 4.7절 5). 오류: Aliases의 오류, 엔진 잠금 Busy, Prune의 오류.
    Result<void> AliasPrune(const AssetDatabaseLock& lock, AssetAliasPruneReport& report,
                            AssetDiagnostic* failure = nullptr,
                            AssetMount mount = AssetMount::Game) noexcept;

private:
    // path의 별칭 대상 id다(경고 AliasResolved — 별칭 표 읽기 실패는 failure 진단). 오류: 별칭이
    // 없으면 NotFound, Aliases의 오류, 할당 실패.
    Result<AssetId> ResolveAliasPath(const LogicalPath& path, Array<EditorWarning>* warnings,
                                     AssetDiagnostic* failure) noexcept;

    // 해석기에 주는 별칭 길이다(서비스의 지연 적재 별칭 표).
    class AliasLookup final : public AssetAliasResolver {
    public:
        explicit AliasLookup(AssetService& service) noexcept : service_(&service) {
        }

        Result<AssetId> ResolveAlias(const LogicalPath& path,
                                     Array<EditorWarning>* warnings) noexcept override;

    private:
        AssetService* service_;
    };

    // Delete·DeleteToTrash 본문이다(trashDirectory가 비면 파일을 지운다).
    Result<void> DeletePackage(const AssetDatabaseLock& lock, StringView target, bool force,
                               StringView trashDirectory, AssetDeleteResult& result,
                               Array<EditorWarning>* warnings, AssetDiagnostic* failure) noexcept;

    // `<path|AssetId>`의 패키지를 열고(열린 패키지면 그대로) 대표 에셋을 준다. id에 패키지 id를
    // 둔다.
    Result<ObjectHandle> OpenTarget(StringView target, AssetId& id, Array<EditorWarning>* warnings,
                                    AssetDiagnostic* failure) noexcept;
    // 묶음 임포트 본문이다(AssetServiceImport.cpp — 7.1절 19 A2f3d: 판정 → 새 주 출력 → 임포터 →
    // 저장·되돌리기). 단일 Import·Reimport는 구성원 하나(group 거짓 — 진단을 묶음 표기로 바꾸지
    // 않는다)다. ImportRun은 구성원 하나의 상태다(AssetImportRun.h).
    struct ImportRun;
    // 열린 채 재임포트의 입력과 결과다(null이면 보통 임포트 — 저장하고 닫는다).
    struct OpenReimport {
        AssetReimportObserver& observer;
        AssetReimportOpenResult& result;
    };
    Result<void> RunImportGroup(const AssetDatabaseLock& lock,
                                Span<const AssetImportGroupMember> members,
                                reflection_text::TextDiagnostics& diagnostics,
                                Span<AssetImportResult> results, Array<EditorWarning>* warnings,
                                AssetDiagnostic* failure, bool group,
                                const OpenReimport* open = nullptr) noexcept;
    // id의 임포트 기록 byte로 out을 채운다(ImportStatus·OpenImportStatus 공용 — 기록 읽기부터).
    Result<void> FillImportStatus(AssetId id, Span<const uint8> bytes, AssetImportStatus& out,
                                  AssetDiagnostic* failure, AssetImportSourceCheck check) noexcept;
    // 열린 채 재임포트의 끝이다(MeshEditor 10.10절 4·5): 출력의 임포트 상태와 저장 순서를 만들어
    // 한꺼번에 넣고 고친 패키지를 dirty로 둔다. 실패하면 아무것도 바꾸지 않는다.
    Result<void> CommitOpenReimport(ImportRun& run, Span<const AssetId> edited,
                                    Span<const AssetId> propagated, AssetReimportOpenResult& result,
                                    Array<EditorWarning>* warnings,
                                    AssetDiagnostic* failure) noexcept;
    // 열린 채 재임포트의 기록 출력·고아 입양이다(열린 패키지를 색인보다 먼저 본다).
    Result<void> CollectOpenOutputs(ImportRun& run, const AssetIndexEntry& main,
                                    Array<EditorWarning>* warnings,
                                    AssetDiagnostic* failure) noexcept;
    Result<void> AddOpenOutput(ImportRun& run, StringView key, AssetId id, TypeId type,
                               Array<EditorWarning>* warnings, AssetDiagnostic* failure) noexcept;
    Result<void> PrepareImport(ImportRun& run, AssetDiagnostic* failure) noexcept;
    // 새 임포트 경로의 디스크 파일 점유(색인 밖 — 7.1절 22 A2g)다. 있으면 DuplicatePath /
    // AlreadyExists(detail), Stat 오류는 그 오류다.
    Result<void> DiskPathFree(const LogicalPath& path, uint64 detail,
                              AssetDiagnostic* failure) noexcept;
    // 새 패키지 경로의 점유다(7.1절 22 A2g·27 A2l — 지정 id보다 먼저 본다): 별칭(related = 별칭
    // 대상), 색인 항목(중복 경로 포함), 저장하지 않은 열린 새 패키지, 색인 밖 디스크 파일이면
    // DuplicatePath / AlreadyExists다. 그 밖의 실패는 원인 오류다.
    Result<void> NewPathFree(const LogicalPath& path, const AssetAliasTable& aliases,
                             AssetDiagnostic* failure) noexcept;
    // 지정 id가 점유됐는지다(7.1절 22 A2g·27 A2l): 색인 항목(중복 id 항목 포함), 열린 패키지, 색인
    // 진단의 asset(읽지 못하는 옛 판 파일 등).
    bool RequestedIdTaken(AssetId id) noexcept;
    // 지정 id 판정(7.1절 22 A2g — 원본을 읽기 전)이다.
    Result<void> CheckRequestedIds(const ImportRun& run, const LogicalPath& path,
                                   const AssetAliasTable& aliases,
                                   AssetDiagnostic* failure) noexcept;
    // 기록의 임포터를 표에서 찾는다(없음 UnsupportedSourceFormat, 기록 버전이 더 새
    // NewerVersion).
    Result<void> FindRecordedImporter(Guid importerId, uint32 version, AssetId mainId,
                                      AssetImporter*& importer, AssetDiagnostic* failure) noexcept;
    // 색인 요약으로 하는 재임포트 판정이다(소유 기록·임포터·기록 출력의 상태와 열림).
    // hasSources는 새 원본을 받았는지다: 기록이 없으면 그 타입을 채우는 임포터를 고른다(7.1절 32).
    Result<void> JudgeIndexedReimport(const AssetIndexEntry& main, Span<const AssetId> before,
                                      bool hasSources, AssetImporter*& importer,
                                      AssetDiagnostic* failure) noexcept;
    // 기록 없는 에셋 mainId의 첫 임포트에 쓸 기록을 run.recorded에 만든다(출력은 자신 하나, 원본
    // 없음 — 7.1절 32).
    Result<void> MakeFirstRecord(ImportRun& run, TypeId type, const AssetImporter& importer,
                                 AssetDiagnostic* failure) noexcept;
    // run.recorded의 출력 가운데 파일을 잃은 것을 run.lostOutputs에 모으고, 주 출력에 그 밖의 끊긴
    // 참조가 있으면 막는다(MissingDependency / InvalidArgument — 저장할 수 없다).
    Result<void> CheckRecordedReferences(ImportRun& run, AssetDiagnostic* failure) noexcept;
    Result<void> PrepareReimport(ImportRun& run, Span<const AssetId> before, bool open,
                                 Array<EditorWarning>* warnings, AssetDiagnostic* failure) noexcept;
    // 임포터가 원하면 주 원본(run.ordered의 처음)을 읽어 보이고, 맡을 임포터와 외부 원본을 정해
    // run.ordered를 다시 만든다(Docs/Design/MeshEditor 10.12절 3·5). given은 부르는 쪽이 역할을 준
    // 원본이다. chooseImporter면 임포터를 바꿀 수 있다.
    Result<void> InspectSources(ImportRun& run, Span<const AssetImportSourceInput> given,
                                bool chooseImporter, AssetDiagnostic* failure) noexcept;
    Result<void> StageImport(ImportRun& run,
                             Span<const asset_database_detail::ImportGroupMember> members,
                             usize memberIndex, Span<const AssetId> before,
                             Span<const AssetId> groupOwned,
                             reflection_text::TextDiagnostics& diagnostics,
                             Array<EditorWarning>* warnings, AssetDiagnostic* failure) noexcept;

    // 타입 도구 이름의 클래스 lease다(에셋 클래스만이면 requireAsset).
    Result<TypeLease> FindClass(StringView name, bool requireAsset,
                                AssetDiagnostic* failure) noexcept;

    Allocator* allocator_;
    const ProjectLayout* layout_;
    AssetIndex index_;
    EditorPackageSet set_;
    PackageReadOptions read_;
    TypeRegistry* types_;
    platform::FileSystem* files_;
    platform::FileSystem* cacheFiles_;
    bool useCache_;
    // 마운트마다의 별칭 표다(번호 순서 — 처음 쓸 때 만든다).
    Array<UniquePtr<AssetAliasTable>> aliases_;
    AliasLookup aliasLookup_;
    SystemAssetClock systemClock_;
    AssetClock* clock_;
    uint32 aliasDays_;
    AssetAliasSearchLimits aliasSearch_;
    AssetImporterTable* importers_;
    uint64 importBulkBytes_;
    bool initialized_ = false;
};

} // namespace rocks
