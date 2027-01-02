#pragma once

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetReimportObserver.h>
#include <AssetDatabase/DerivedAssetGeneratorTable.h>
#include <AssetDatabase/EditorCopyFields.h>
#include <AssetDatabase/EditorDuplicateOptions.h>
#include <AssetDatabase/EditorPackageCloseGuard.h>
#include <AssetDatabase/EditorPackageUndoRetention.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetRuntime/AssetDuplicateGroup.h>
#include <AssetRuntime/FilePackageBulkStore.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/PackageLoad.h>
#include <AssetRuntime/PackageWriter.h>
#include <Core/Assert.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Delegate.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/OverrideSet.h>
#include <Object/ReferenceObserver.h>
#include <Platform/File.h>

// 에디터가 연 패키지 집합이다(Docs/Design/AssetSystem 7.1절 3·15 — A2c2a 열기, A2c2b 저장).
// 패키지 정책 에셋 Registry 하나와 그 관찰자, bulk 파일 핸들 캐시를 소유하고, 색인(AssetIndex)으로
// 찾은 에디터 패키지를 Hard·EditorOnly 의존 닫힘째 한 트랜잭션으로 연다. bulk는 지연 읽기(파일
// 저장소)다. UE 에디터의 패키지 로드(LoadPackage + FLinkerLoad의 누락 import 경고)에 대응한다.
//
// 누락 의존은 열기를 막지 않는다: 의존 패키지가 색인에 없거나 읽을 수 없으면 그 패키지를 빼고,
// 그것을 가리키는 참조는 null로 이은 뒤 경고를 남긴다. 그런 패키지는 미해결 import를 기록하고
// 저장(A2c2b)은 명시 선택 없이는 거부한다(대상 id를 잃지 않게).
//
// 저장(5.5절)은 임시 파일에 쓰고 다시 읽어 검증한 뒤 대상과 교체한다. 편집은 MarkDirty로 알리고
// 저장은 시작한 세대가 그대로일 때만 dirty를 지운다. 새 패키지는 Create로 만든다(첫 저장이 파일을
// 만든다).
//
// 사용 예:
//   EditorPackageSetConfig config;
//   config.types = &types;
//   config.files = &platform::PhysicalFileSystem();
//   config.layout = &layout;
//   config.index = &index;            // Rebuild를 마친 색인
//   EditorPackageSet set(allocator, config);
//   if (auto ready = set.Initialize(); !ready) { ... }
//   Array<EditorWarning> warnings(allocator);
//   AssetDiagnostic failure;
//   auto hero = set.Open(heroId, &warnings, &failure);
//   const EditorPackageInfo* info = set.Find(heroId);   // 파일 이름·지문·읽기 전용·미해결 import
//   ... 객체를 고친다 ...
//   set.MarkDirty(heroId);
//   AssetDatabaseLock lock;
//   lock.Acquire(layout, 0);
//   set.Save(heroId, lock, EditorSaveOptions{}, &warnings, &failure);
namespace rocks {

struct PackageWriteOptions;
struct PackageWriteResult;
struct PackageIndexView;

struct EditorPackageSetConfig {
    TypeRegistry* types = nullptr;
    platform::FileSystem* files = nullptr;
    // 프로젝트 배치와 색인이다(빌림 — 집합보다 오래 산다). 색인은 Open이 id·경로 → 파일 이름에
    // 쓴다.
    const ProjectLayout* layout = nullptr;
    // 저장이 그 파일 하나를 다시 읽어 갱신한다(Refresh).
    AssetIndex* index = nullptr;
    // 저장의 Tags·Build 의존을 만드는 타입 hook 테이블이다(빌림 — 저장에는 필수: null이면 Save가
    // InvalidArgument. 태그가 필요 없는 host도 빈 테이블을 넘긴다).
    const AssetTypeHookTable* hooks = nullptr;
    // 저장 Summary의 savedBy다(빈 값이면 build::CurrentEngineVersion() — 시험은 고정 값).
    EngineVersion writeEngineVersion{};
    // 읽기 옵션이다(customVersions·engineVersion — expectedKind는 Editor, types는 위 것으로
    // 채운다).
    PackageReadOptions read;
    // 에셋 Registry의 문맥 id와 설정이다(policy·referenceObserver는 집합이 정한다).
    ContextId registryContext{};
    RegistryOptions registryOptions;
    usize observerMaxKeys = ReferenceObserver::DefaultMaxKeys;
    // bulk 파일 핸들 캐시 용량이다(0이면 InvalidArgument).
    usize fileCacheCapacity = DefaultPackageFileCacheCapacity;
    // 저장하지 않은 bulk(StageBulk·임포트 출력)를 메모리에 두는 합 상한이다. 넘는 것은
    // `Intermediate/UnsavedBulk`의 임시 파일에 둔다(7.1절 28 — UnsavedBulkSpill).
    uint64 unsavedBulkResidentBytes = UnsavedBulkResidentBytes;
    // 엔진 쓰기 잠금 대기다(BeginEngineWrite — 시험은 0으로 줄여 Busy를 바로 본다).
    uint32 engineWriteWaitMilliseconds = EngineWriteLockWaitMilliseconds;
    // 참이면 `/Engine` 패키지를 열거나 만들 때 바로 쓰기 보호한다(EditorPackageInfo::writeProtected
    // — Docs/Design/MaterialEditor 5.7절 ME1b4 세부 1). 편집기 세션이 켠다: 에셋 창·레벨 밖 길(의존
    // 닫힘·자동 저장 사본 복원·다시 열기)로 열린 엔진 패키지도 저장되지 않는다. 엔진 콘텐츠를 쓰는
    // 도구(CLI 임포트·명령 모드)는 끈다.
    bool protectEngineContent = false;
};

// 열기·저장 경고 종류다.
enum class EditorWarningKind : uint8 {
    // 열기: 의존 패키지를 묶음에서 뺐다(진단 asset = 뺀 패키지, related = 처음 가리킨 패키지).
    ExcludedDependency,
    // 열기: import를 null로 이었다(진단 asset = 가리킨 패키지, related = 대상, section·detail =
    // import 위치 — PackageUnresolvedImport).
    UnresolvedImport,
    // 저장(dropUnresolved): 미해결 import를 null로 저장했다(진단 asset = 패키지, related = 대상,
    // detail = import 위치).
    DroppedUnresolvedImport,
    // 저장: 교체는 보이지만 디렉터리 동기화를 확인하지 못했다(진단 NotDurable — 저장은 성공).
    NotDurable,
    // 저장: 그 디렉터리의 고아 임시 파일을 지우지 못했다(진단 None과 그 오류 — 저장은 성공).
    OrphanNotDeleted,
    // 해석: 색인에 없는 논리 경로를 별칭으로 풀었다(진단 AliasResolved, asset = 대상, text = 옛
    // 경로 — 7.1절 17 A2e1).
    AliasResolved,
    // 해석: 별칭 테이블을 읽지 못해 색인에 없는 경로를 풀지 못했다(진단 = 별칭 테이블 진단 — 대입은
    // 따로 Unresolved로 실패한다).
    AliasTableUnreadable,
    // 이동: OS 이동이 실패해 먼저 쓴 별칭 테이블을 되돌리려 했지만 되돌리지 못했다(진단 None과 그
    // 오류 — 별칭 테이블에 옮기지 못한 옛 경로가 남는다, 해석은 색인을 먼저 보므로 해롭지 않다 —
    // 7.1절 17 A2e2).
    AliasNotRestored,
    // 삭제: 지운 에셋을 가리키던 별칭을 지웠다(진단 None, asset = 지운 에셋, text = 별칭 경로 —
    // 7.1절 17 A2e3).
    AliasRemoved,
    // 복제: 원본의 ImportRecord가 다른 임포트의 출력을 가리키는 참조 기록이라 사본에서 버렸다(진단
    // None, asset = 사본 id, related = 그 소유자 — 7.1절 17 A2e3b).
    ImportRecordDropped,
    // 임포트: 원본·임포터 경고다(진단 = 그 코드 — AbsoluteSourcePath(detail = 원본 번호)·임포터가
    // Warn으로 남긴 코드, asset = 주 출력 — 7.1절 18 A2f).
    ImportWarning,
    // ID 수정: 새 id로 바꾼 패키지나 그 형제 출력이 고아가 됐다(진단 OrphanedOutput, asset = 고아,
    // related = 그 owner — 7.1절 17 A2e4b).
    OrphanedOutput,
    // 열기: 저장 당시와 지금의 클래스 기본값이 다른 export 클래스다(A5c — 진단 None, asset =
    // 패키지, related = 그 TypeId, text = 그 클래스의 export 수). 열기는 계속되고, 파일에 없던 값은
    // 새 기본값이 된다(RuntimeClassMetadata 'A5c 지문 연결').
    ClassDefaultsChanged,
    // 열기: 지금 클래스 기본값 레코드를 만들 수 없는 export 클래스다(A5c — 진단 None, asset =
    // 패키지, related = 그 TypeId, text = 이유 이름). 그 클래스를 고치기 전까지 이 패키지는 저장할
    // 수 없다(차이 저장이 레코드를 요구한다).
    ClassDefaultsUnavailable,
    // 원본 재구성: 원본 묶음 hook의 경고다(진단 = 그 코드 — SourceCleared, asset = 그 에셋,
    // detail — Docs/Design/AssetSystem 12.14절 A5j2).
    SourceRebuildWarning,
    // 열기: 이벤트 바인딩을 다시 만들지 못해 버렸다(진단 asset = 패키지, detail = 버린 수 — 대상이
    // 그 사이 사라짐·보존 실패 등, Docs/Design/EventReflection.ko.md ED22). 다시 저장하면 그
    // 바인딩이 사라진다.
    DroppedEventBindings,
    // 열기: 풀리지 않은 이벤트 바인딩(함수 없음·서명 다름)을 미해결 레코드로 보존했다(진단 asset =
    // 패키지, detail = 보존한 수 — ED24). 다시 저장하면 그대로 쓰이지만 호출되지 않고, 함수를
    // 고치거나 바인딩을 지우기 전에는 쿠킹이 거부한다.
    UnresolvedEventBindings,
    // 복제: 복제 hook의 경고다(진단 = 그 코드 — UnresolvedEntityReference, asset = 사본 id,
    // detail — Docs/Design/LevelPackage/04-CookDuplicateReferences.ko.md 4.2절 LP7).
    DuplicateWarning
};

// 경고의 경로 텍스트 칸 크기다(논리 경로 상한 + NUL — 할당 없이 복사되는 경고).
inline constexpr usize EditorWarningTextBytes = 257;

struct EditorWarning {
    EditorWarningKind kind = EditorWarningKind::ExcludedDependency;
    AssetDiagnostic diagnostic;
    // 경고 종류가 정한 경로 텍스트다(AliasResolved — 옛 경로, NUL로 끝남).
    char text[EditorWarningTextBytes] = {};

    StringView Text() const noexcept {
        return StringView(text);
    }
};

// 저장이 버려도 되는 끊긴 참조의 대상 하나다.
struct EditorApprovedDrop {
    AssetId package{};
    AssetId target{};
};

// 열 때 null로 이은 참조의 자리와 사용자가 버린 것이다(EditorPackageInfo::openUnresolvedSites).
struct EditorUnresolvedSite {
    PackageUnresolvedSite site;
    // 버리고 저장했을 때 그 컨테이너에 남아 있던 null의 수다. 이보다 많아지면 다시 남은 것으로
    // 본다.
    uint32 droppedNulls = 0;
};

// 열 때 끊겼고 아직 고치지 않은 참조 하나다(EditorPackageSet::ListUnresolved).
struct EditorUnresolvedReference {
    explicit EditorUnresolvedReference(Allocator& allocator) noexcept : location(allocator) {
    }

    PackageUnresolvedImport record;
    // 참조를 담은 객체다. 자리를 알 수 없는 기록이면 null이다.
    ObjectHandle object{};
    // 그 객체 안의 지금 자리다(`slots[2].material`). 읽을 수 없으면 빈다.
    String location;
    // 비운 채로는 저장할 수 없는 칸(Required)이다.
    bool isRequired = false;
};

// 저장 옵션이다.
struct EditorSaveOptions {
    // 남은 끊긴 참조가 있어도 모두 null로 저장한다(명령 --force — 경고 DroppedUnresolvedImport).
    bool dropUnresolved = false;
    // 남은 끊긴 참조의 대상이 모두 여기 있으면 null로 저장한다. 하나라도 없으면 거부한다(Docs/
    // Design/AssetSystem 7.1절 33 — 사용자에게 보인 것만 버린다). 저장하는 동안 유효해야 한다.
    Span<const EditorApprovedDrop> approvedDrops{};
    // 외부 변경 판정(대상이 열 때·마지막 저장 때와 다름·사라짐)을 건너뛰고 쓴다(Docs/Design/
    // RocksStrata/19-EditDocuments.ko.md 19.6절 "내 것 덮어쓰기"). 대상 열기·읽기의 IO 실패는
    // 판정 전이라 그대로 그 오류다(사용 중인 파일을 덮지 않는다).
    bool overwriteExternal = false;
};

// 열린 패키지 파일의 디스크 대조 결과다(EditorPackageSet::CheckFile — 19.6절).
enum class EditorFileCheck : uint8 {
    // 지문이 열 때(마지막 저장 때)와 같다.
    Same,
    // 지문이 다르거나 헤더·섹션 테이블이 깨졌다(저장은 ExternalModification). missing 마커가 있는데
    // 파일이 다시 생긴 것도 여기다.
    Modified,
    // 파일이 없다.
    Missing,
    // 아직 파일이 없는 새 패키지다(디스크를 보지 않는다).
    NotSaved
};

// 열린 패키지 하나의 임포트 상태다(Docs/Design/MeshEditor 10.10절 4): 임포트 기록과 저장 순서로,
// 열린 채 재임포트가 바꾸고 실행 취소가 되돌린다. 칸의 뜻은 EditorPackageInfo의 같은 이름이다.
struct EditorImportState {
    explicit EditorImportState(Allocator& allocator) noexcept
        : record(allocator), importOwner(allocator), saveFirst(allocator) {
    }

    EditorImportState(EditorImportState&&) noexcept = default;
    EditorImportState& operator=(EditorImportState&&) noexcept = default;

    // other를 복사한다. 오류: 할당 실패(바꾸지 않는다).
    ROCKS_ASSETDATABASE_API Result<void> TryAssign(const EditorImportState& other) noexcept;

    Array<uint8> record;
    Array<PackageDependencyEntry> importOwner;
    Array<AssetId> saveFirst;
};

// 새 대표 에셋의 공개 전 초기화다(EditorPackageSet::Create — asset-new의 대입 묶음, 7.1절 15
// A2c3). Create가 패키지·대표 에셋을 만든 트랜잭션에서 공개 전에 한 번 부른다.
//
// 계약: transaction을 끝내지 않는다(Commit·Rollback은 Create가 한다). 같은 트랜잭션에 하위 객체를
// 만들 수 있고 같은 집합의 다른 패키지를 열 수 있다(Open — 참조 해석). 그 안의 Create·Save는
// Busy다(경로·id 판정과 테이블 자리가 바깥 만들기와 엇갈린다). 실패를 돌려주면 Create가 트랜잭션을
// 되돌리고 그 오류로 실패한다(자세한 진단은 구현이 따로 남긴다).
//
// 사용 예:
//   class AssignNew final : public EditorAssetInitializer {
//   public:
//       Result<void> Initialize(ConstructionContext& transaction, ObjectHandle asset) noexcept
//           override {
//           auto prepared = reflection_text::PrepareAssignments(
//               reflection_text::AssignmentTarget::Staged(transaction, asset), inputs, options,
//               diagnostics);
//           ...
//       }
//   };
class EditorAssetInitializer {
public:
    virtual Result<void> Initialize(ConstructionContext& transaction,
                                    ObjectHandle asset) noexcept = 0;

    // Initialize가 쓴 경로의 override 집합이다(없으면 null — RuntimeClassMetadata 'A5b'). Create가
    // 공개 전에 새 대표 에셋의 집합으로 설치한다.
    virtual const OverrideSet* InitialOverrides() const noexcept {
        return nullptr;
    }

protected:
    ~EditorAssetInitializer() = default;
};

// 저장 검증 scratch 크기다(VerifyPackageFile이 건너뛴 섹션을 이 크기 조각으로 훑는다).
inline constexpr usize EditorSaveVerifyScratchBytes = 64 * 1024;

// 에디터 패키지 bulk의 저장 codec이다(Docs/Design/AssetSystem 5절·12.12절 — UE FEditorBulkData처럼
// 원본을 압축한다). 바뀌지 않은 entry는 다시 압축하지 않고 저장 byte를 복사한다
// (PackageBulkSource::ReadStoredBulk).
inline constexpr BulkCodec EditorPackageBulkCodec = BulkCodec::Zstd;

// 열린 패키지 하나의 정보다.
struct EditorPackageInfo {
    explicit EditorPackageInfo(Allocator& allocator) noexcept
        : fileName(allocator), logicalPath(allocator), openUnresolved(allocator),
          openUnresolvedSites(allocator), importRecord(allocator), importOwner(allocator),
          saveFirst(allocator), overrides(allocator) {
    }

    EditorPackageInfo(EditorPackageInfo&&) noexcept = default;
    EditorPackageInfo& operator=(EditorPackageInfo&&) noexcept = default;

    AssetId id{};
    ObjectHandle package{};
    // Content 아래 OS 상대 이름(색인 항목의 fileName)이다. 아직 저장하지 않은 새 패키지는 비고
    // logicalPath가 첫 저장의 경로다.
    String fileName;
    String logicalPath;
    // fileName·logicalPath의 마운트다(Docs/Design/AssetSystem 4.7절 — 저장한 패키지는 logicalPath가
    // 비므로 따로 둔다. 열 때 색인 항목, 만들 때 경로, 저장 때 대상의 마운트).
    AssetMount mount = AssetMount::Game;
    // 열 때 읽은 헤더 + 섹션 테이블 지문이다(저장의 외부 변경 판정 — 5.5절 1).
    PackageFingerprint fingerprint{};
    // 더 새 타입·커스텀 버전·섹션, 다른 스키마·더 새 버전 ImportRecord로 읽기 전용이다.
    bool readOnly = false;
    // 위의 까닭으로 처음부터 읽기 전용으로 열렸다. MarkReadOnly가 켠 것은 들지 않는다
    // (ClearReadOnly가 가른다).
    bool openedReadOnly = false;
    // 편집 정책으로 저장하지 않는 패키지다(MarkWriteProtected — 쓸 수 없는 콘텐츠 `/Engine`,
    // Docs/Design/MaterialEditor 5.7절 ME1b4). readOnly와 달리 내용은 파일과 같아 복제·굽기·
    // reimport·참조는 그대로 되고 저장만 거부된다(자동 저장 사본도 건너뛴다).
    bool writeProtected = false;
    // 열 때 null로 이은 import와 그것을 가리키던 자리다(Docs/Design/AssetSystem 7.1절 33). 편집이
    // 고쳐도 남는다. 지금 남은 것은 EditorPackageSet::FirstUnresolved로 본다. 저장이 버린 칸의
    // 것만 지운다.
    Array<PackageUnresolvedImport> openUnresolved;
    Array<EditorUnresolvedSite> openUnresolvedSites;
    // 열 때 읽은 ImportRecord byte와 ImportOwner 의존이다(저장이 그대로 쓴다 — 임포트 A2f가 새로
    // 만든다).
    Array<uint8> importRecord;
    Array<PackageDependencyEntry> importOwner;
    // 이 패키지보다 먼저 저장해야 하는 패키지다(Docs/Design/MeshEditor 10.10절 5 — 열린 채
    // 재임포트가 주 출력에 넣는다, 저장이 성공하면 비운다). 지금 실제로 먼저 저장할 것은
    // PendingSaves가 준다.
    Array<AssetId> saveFirst;
    // 편집 세대(MarkDirty·SetDirty마다 오른다)와 dirty, 아직 파일이 없는 새 패키지인지다.
    uint64 generation = 0;
    // 열기가 끝났을 때의 세대다. dirty여도 세대가 이 값이면 여는 동안의 원본 재구성만 있었다(다시
    // 열면 같은 값이 된다 — CloseTemporary가 버려도 된다).
    uint64 openGeneration = 0;
    bool dirty = false;
    bool unsaved = false;
    // 되돌린 재임포트의 출력이다(Docs/Design/AssetSystem 7.1절 32의 3.2 — WithdrawUnsaved가 켠다).
    // 아무도 쓰지 않으면 저장할 것이 아니다. 이때 dirty는 SyncReferences가 정한다: 고쳤거나,
    // 저장된 파일이 가리키거나, 저장될 수 있는 다른 열린 패키지가 강하게 가리키면 참이다. 파일이
    // 없는 패키지에만 있다.
    bool withdrawn = false;
    // 빠진 뒤 고쳤다. MarkDirty와 SetDirty가 정한다.
    bool withdrawnEdited = false;
    // 아직 파일이 없는 이 패키지를 가리키는 다른 패키지가 저장됐다. 이 패키지의 파일이 생길 때까지
    // 켜져 있다.
    bool usedByFile = false;
    // 파일이 사라졌다고 표시했다(MarkMissing — 19.6절): 늘 dirty이고 다음 저장이 같은 파일 이름으로
    // 새로 쓴다(대상이 다시 생겼으면 ExternalModification). 저장이 성공하면 꺼진다.
    bool missing = false;
    // 색인의 가상 항목에서 만든 패키지다(파일이 없다 — Docs/Design/AssetSystem 24.6절). dirty가
    // 되지 않고, 저장·복제·사본 쓰기는 PermissionDenied다. fileName과 logicalPath는 비어 있다.
    bool derived = false;
    // 참조만 하려고 연 파생 에셋이다(OpenForReference). 대표 에셋은 아직 채우지 않았다. Open이
    // 채우고 끈다.
    bool unfilled = false;
    // 저장 수다: Save가 성공할 때마다 1 오른다(사본 쓰기는 올리지 않는다). 편집 기록부의 dirty
    // fence다(Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.3절 — 기록 뒤 저장했으면 undo한
    // 상태는 디스크와 다르다. UE FTransactionPackageDirtyFenceCounter).
    uint64 saves = 0;

    // 내용이 파일과 다른지다: 새로 만들었거나, 파일이 사라졌거나, 연 뒤에 고쳤다. dirty만 보면 여는
    // 동안 원본을 다시 지은 패키지도 고친 것으로 보인다. 그 패키지는 다시 열어도 같은 값이다.
    bool HasUnsavedContent() const noexcept {
        return unsaved || missing || (dirty && generation != openGeneration);
    }

    // 이 패키지의 파일 bulk 저장소다(Package가 소유 — 저장의 bulk source·Rebind).
    FilePackageBulkStore* store = nullptr;
    // 이 패키지 객체들의 override 집합이다(Docs/Design/RuntimeClassMetadata.ko.md 'A5b' — 차이
    // 형식 저장이 기준과 같아도 쓰는 값 경로). 열 때 파일에 있던 값 경로로 채우고, 경로 쓰기
    // (RecordOverride)가 더한다. 패키지를 닫으면 함께 사라진다.
    HashMap<ObjectHandle, OverrideSet> overrides;
};

// 열린 패키지 경로 바꾸기 준비다(EditorPackageSet::PrepareRelocate가 채우고 CommitRelocate가 쓴다 —
// 7.1절 17 A2e2). 새 이름을 모두 할당해 두고 확정은 옮기기만 한다(실패 없음). 준비와 확정 사이에
// 집합을 바꾸면(열기·만들기·저장) 안 된다.
class EditorRelocation {
public:
    explicit EditorRelocation(Allocator& allocator) noexcept : changes_(allocator) {
    }

    EditorRelocation(const EditorRelocation&) = delete;
    EditorRelocation& operator=(const EditorRelocation&) = delete;

    // 바뀌는 열린 패키지 수다.
    usize Count() const noexcept {
        return changes_.Size();
    }

private:
    friend class EditorPackageSet;

    struct Change {
        explicit Change(Allocator& allocator) noexcept
            : fileName(allocator), logicalPath(allocator) {
        }

        Change(Change&&) noexcept = default;
        Change& operator=(Change&&) noexcept = default;

        AssetId id{};
        // 옮긴 뒤의 마운트다.
        AssetMount mount = AssetMount::Game;
        String fileName;
        String logicalPath;
    };

    Array<Change> changes_;
    usize openCount_ = 0;
    bool ready_ = false;
};

// 열린 패키지 사이 강한 간선 테이블의 키다(소유 패키지 → 대상 패키지 — 7.1절 17 A2e3).
struct EditorEdgeKey {
    ObjectHandle owner{};
    ObjectHandle target{};

    bool operator==(const EditorEdgeKey&) const noexcept = default;
};

template <>
struct Hash<EditorEdgeKey> {
    uint64 operator()(const EditorEdgeKey& key) const noexcept {
        return HashCombine(Hash<ObjectHandle>{}(key.owner), Hash<ObjectHandle>{}(key.target));
    }
};

class ROCKS_ASSETDATABASE_API EditorPackageSet final : public PackageImportResolver {
public:
    // allocator는 집합보다 오래 산다(Registry·테이블·bulk raw byte가 쓴다).
    EditorPackageSet(Allocator& allocator, const EditorPackageSetConfig& config) noexcept;
    // 열린 패키지를 모두 놓고 Registry를 파괴한다(소유 스레드에서).
    ~EditorPackageSet();
    EditorPackageSet(const EditorPackageSet&) = delete;
    EditorPackageSet& operator=(const EditorPackageSet&) = delete;

    // 관찰자·Registry·핸들 캐시를 만든다. 오류: 설정의 null 포인터·캐시 용량 0·두 번째 호출은
    // InvalidArgument, 할당 실패.
    Result<void> Initialize() noexcept;

    // id 패키지를 연다(이미 열렸으면 그 handle — 경고 없음). 닫히지 않은 Hard·EditorOnly 의존을
    // 읽은 파일의 Dependencies로 넓혀 한 트랜잭션으로 열고, 이미 열린 패키지는 그대로 잇는다.
    // warnings가 있으면 경고를 붙인다(빼낸 의존 패키지·null로 이은 import, 위 종류).
    //
    // 게시한 뒤 이번에 새로 연 패키지마다(id 순, 읽기 전용·미해결 import 패키지 제외) 대표 에셋의
    // 원본 재구성 hook을 까닭 Open으로 부른다(Docs/Design/AssetSystem 12.14절 A5j2c — UE PostLoad).
    // hook이 원본을 다시 썼으면 그 패키지를 dirty로 표시하고(저장하지 않는다), 경고는
    // SourceRebuildWarning으로 붙는다. protectEngineContent 집합은 이번에 연 `/Engine` 패키지(루트·
    // 의존 모두)를 쓰기 보호로 연다(writeProtected).
    //
    // 오류(failure 진단): Initialize 전 InvalidArgument, 색인에 없음 NotFound(진단 None), 같은 id
    // 파일 둘 DuplicateAssetId / AlreadyExists, 파일 열기 실패(없음 MissingFile / NotFound, 그 밖의
    // IO 진단 None과 그 오류), 패키지 판정(Prepare)의 진단, 헤더 id가 요청과 다름(색인 뒤 파일이
    // 바뀜) ExternalModification / StaleHandle, ImportRecord 형식 위반 CorruptPackage /
    // InvalidArgument(칸 ImportRecord), ImportOwner 대조 위반 CorruptPackage / InvalidArgument(칸
    // Dependencies), 묶음 인스턴스의 오류(InstantiatePackages — 트랜잭션 전체 실패, 아무것도 열리지
    // 않는다), 열 때 원본 재구성 hook의 오류(hook 진단 — 이번에 연 패키지를 모두 닫고 이번 호출의
    // 경고를 되돌린다), 할당 실패(진단 None). 의존 패키지의 같은 실패는 경고다.
    //
    // id가 색인의 가상 항목(파생 에셋)이면 파일을 읽는 대신 생성기가 만든다(Docs/Design/AssetSystem
    // 24.6절). 의존을 먼저 열고, 어디서 실패하든 이번에 연 패키지를 모두 닫고 이번 호출의 경고를
    // 되돌린다. 오류: 생성기 테이블이 없음(SetDerivedGenerators) PermissionDenied, 테이블에 그
    // 생성기가 없음 UnsupportedVersion / NotFound, 색인에 없는 의존 MissingDependency / NotFound,
    // 그 밖의 의존 열기 실패는 그 진단, 생성기의 오류(진단 None).
    Result<ObjectHandle> Open(AssetId id, Array<EditorWarning>* warnings = nullptr,
                              AssetDiagnostic* failure = nullptr) noexcept;
    // 쿠킹 패키지에 객체 참조를 적을 때처럼 id와 타입만 필요할 때 연다(Docs/Design/AssetSystem
    // 24.6절). 가상 항목이면 의존과 원본을 열지 않고 빈 대표 에셋만 만든다
    // (EditorPackageInfo::unfilled). 뒤에 같은 id를 Open하면 그 패키지를 채운다. 그 채우기가
    // 실패해도 앞의 참조가 남아 있을 수 있어 이 패키지는 닫지 않고 unfilled로 둔다. 디스크 에셋과
    // 이미 열린 패키지는 Open과 같다. 만들지 못하는 파생 에셋은 여기서 드러나지 않는다.
    //
    // 오류: 생성기 테이블이나 그 생성기가 없음은 Open과 같다. 그 밖은 할당 실패, 디스크 에셋이면
    // Open의 오류.
    //
    // 사용 예:
    //   auto package = packages.OpenForReference(derived, nullptr, &failure);
    //   auto asset = registry.FindChild(access, package.Value(), "");   // 참조 필드에 넣는다
    Result<ObjectHandle> OpenForReference(AssetId id, Array<EditorWarning>* warnings = nullptr,
                                          AssetDiagnostic* failure = nullptr) noexcept;
    // 논리 경로로 연다(색인 FindByPath — 같은 경로 키 둘은 DuplicatePath / AlreadyExists, 없음은
    // NotFound). 그 밖은 Open(id)와 같다.
    Result<ObjectHandle> Open(const LogicalPath& path, Array<EditorWarning>* warnings = nullptr,
                              AssetDiagnostic* failure = nullptr) noexcept;

    // path에 새 에셋을 만들면 안 되는지다: 색인의 에셋, 저장하지 않은 새 에셋, 색인이 읽지 못한
    // 파일이 그 이름을 쓰고 있다. 비어 있는 이름을 차례로 찾을 때 쓴다(Create는 읽지 못한 파일을
    // 보지 않는다). 오류: 파일 경로를 만들 수 없음, 할당 실패.
    //
    // 사용 예:
    //   auto taken = packages.IsPathOccupied(path);
    //   if (taken && !taken.Value()) { auto made = packages.Create(path, type); }
    Result<bool> IsPathOccupied(const LogicalPath& path) const noexcept;

    // path에 새 패키지와 대표 에셋(type)을 만든다(파일은 첫 Save가 만든다). id가 null이면 새로
    // 발급한다. 패키지·대표 에셋(Id()는 패키지 id)을 한 트랜잭션으로 만들고, initializer가 있으면
    // 공개 전에 Initialize(transaction, 대표 에셋)를 부른 뒤 함께 공개한다(asset-new의 대입 —
    // 7.1절 15 A2c3). initializer나 공개가 실패하면 트랜잭션을 되돌려 아무것도 남지 않는다. 새
    // 패키지는 dirty다. 반환은 Package handle이다.
    //
    // 오류(failure 진단): Initialize 전·type 0 InvalidArgument, 같은 경로 키가 색인에 있거나 집합의
    // 저장하지 않은 새 패키지와 겹치면 DuplicatePath / AlreadyExists, 파일 절대 경로(임시 접미사
    // 포함)가 OS 상한을 넘으면 InvalidPath / CapacityExceeded, 같은 id가 열려 있거나 색인에 있으면
    // DuplicateAssetId / AlreadyExists, id 발급 실패(진단 None과 그 오류), type이 에셋 클래스가
    // 아니면 Registry의 오류(진단 None), initializer의 오류(진단 None — 자세한 내용은 initializer가
    // 남긴다), initializer 안에서 부르면 Busy, protectEngineContent 집합에서 `/Engine` 경로면
    // PermissionDenied(진단 None), 할당 실패.
    Result<ObjectHandle> Create(const LogicalPath& path, TypeId type, AssetId id = {},
                                AssetDiagnostic* failure = nullptr,
                                EditorAssetInitializer* initializer = nullptr) noexcept;

    // 색인의 가상 항목(파생 에셋)을 만드는 생성기를 정하고 앞의 것을 돌려준다(빌림 —
    // Docs/Design/AssetSystem 24.6절). null이면 가상 항목의 Open은 PermissionDenied이고, 처음 값이
    // null이다. 쿠킹은 DerivedGeneratorScope로 처리기 테이블의 생성기를 걸고 끝나면 되돌린다.
    const DerivedAssetGeneratorTable*
    SetDerivedGenerators(const DerivedAssetGeneratorTable* generators) noexcept {
        const DerivedAssetGeneratorTable* previous = derivedGenerators_;
        derivedGenerators_ = generators;
        return previous;
    }

    // 열린 패키지가 바뀌었음을 알린다(세대를 올리고 dirty를 켠다). 오류: 열리지 않음 NotFound.
    Result<void> MarkDirty(AssetId id) noexcept;

    // dirty를 직접 둔다(세대를 올린다 — 편집 기록부가 undo·redo 뒤 디스크와 같은지 정할 때,
    // Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.3절, UE UPackage::SetDirtyFlag). 아직
    // 파일이 없는 새 패키지(unsaved)와 파일이 사라진 패키지(missing)는 늘 dirty라 거짓을 무시한다.
    // 오류: 열리지 않음 NotFound.
    //
    // 사용 예(undo 뒤 — 기록 때 깨끗했고 그 뒤 저장하지 않았다):
    //   (void)set.SetDirty(heroId, false);
    Result<void> SetDirty(AssetId id, bool dirty) noexcept;

    // 파일이 아직 없는 새 패키지를 "빠짐"으로 둔다(Docs/Design/AssetSystem 7.1절 32의 3.2 — 만든
    // 재임포트를 되돌린 출력). 열린 채 두고, 쓰이지 않으면 저장 물음과 자동 저장이 건너뛴다. 쓰이는
    // 지는 다음 SyncReferences가 정하고 그때까지 dirty는 참이다. edited는 이미 사용자가 고친
    // 것인지다(참이면 쓰이지 않아도 저장할 것이다). 세대를 올린다. 오류: 열리지 않음 NotFound,
    // 파일이 있는 패키지 InvalidArgument(그대로 둔다).
    //
    // 사용 예(되돌릴 때와 다시 할 때):
    //   (void)set.WithdrawUnsaved(pageId);
    //   (void)set.SyncReferences(); // 아무도 쓰지 않으면 dirty가 꺼진다
    //   ...
    //   (void)set.RestoreUnsaved(pageId);
    Result<void> WithdrawUnsaved(AssetId id, bool edited = false) noexcept;

    // 빠진 패키지를 보통의 새 패키지로 되돌린다(늘 dirty). 빠지지 않은 새 패키지에 불러도 된다.
    // 세대를 올린다. 오류: WithdrawUnsaved와 같다.
    Result<void> RestoreUnsaved(AssetId id) noexcept;

    // 열린 패키지 파일을 디스크와 대조한다(Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.6절 —
    // 셸이 창 활성화·저장 앞에 부른다). 헤더 + 섹션 테이블 지문만 읽고 저장의 외부 변경 판정과 같은
    // 비교를 쓴다. 새 패키지는 NotSaved(디스크를 보지 않는다), 파일이 없으면 Missing, 지문이 같으면
    // Same, 다르거나 헤더가 깨졌으면 Modified, missing 마커가 있는데 파일이 있으면 Modified다.
    // 집합과 파일을 바꾸지 않는다. 오류: 열리지 않음 NotFound, 대상 열기·읽기의 IO 실패는 그
    // 오류(판정하지 않는다), 할당 실패 OutOfMemory.
    //
    // 사용 예(창 활성화):
    //   auto checked = set.CheckFile(heroId);
    //   if (checked && checked.Value() == EditorFileCheck::Missing) {
    //   (void)set.MarkMissing(heroId); }
    Result<EditorFileCheck> CheckFile(AssetId id) const noexcept;

    // 파일이 사라진 패키지를 표시한다(19.6절): missing 마커를 켜고 dirty로 둔다(세대를 올린다).
    // unsaved로 바꾸지 않는다 — 다음 저장이 같은 파일 이름으로 새로 써서 색인·참조 테이블이
    // 이어진다. 파일이 실제로 없는지는 보지 않는다(저장이 대상을 다시 본다). 오류: 열리지 않음
    // NotFound, 새 패키지(파일이 원래 없다) InvalidArgument.
    //
    // 사용 예: 위 CheckFile.
    Result<void> MarkMissing(AssetId id) noexcept;

    // 열린 패키지를 읽기 전용으로 둔다(저장이 거부한다 — 되돌리는 길은 다시 열기). 소비자가 열린
    // 내용이 파일과 같지 않다고 판정할 때 쓴다(Docs/Design/LevelPackage 2.5절 — 모르는 타입을
    // 건너뛰고 연 레벨, 6.6절 LP-W9 — 편입이 원소를 정리한 레벨). 오류: 열리지 않음 NotFound.
    Result<void> MarkReadOnly(AssetId id) noexcept;
    // MarkReadOnly가 켠 읽기 전용을 푼다. 사용자가 파일과 다른 지금 내용을 저장하기로 분명히 골랐을
    // 때만 부른다(Docs/Design/BuildTargets 3.15절 BD65). dirty는 바꾸지 않는다. 읽기 전용이
    // 아니면 할 일이 없다. 오류: 열리지 않음 NotFound, 파일이 더 새 형식이라 처음부터 읽기 전용인
    // 패키지 Unsupported(풀 수 없다).
    //
    // 사용 예:
    //   if (accepted && set.ClearReadOnly(levelId)) {
    //       (void)set.MarkDirty(levelId);
    //   }
    Result<void> ClearReadOnly(AssetId id) noexcept;
    // 열린 패키지를 쓰기 보호한다(저장이 PermissionDenied로 거부한다 — 진단 코드 None, 자동 저장
    // 사본도 건너뛴다). 편집기가 고쳐 저장하면 안 되는 콘텐츠(`/Engine`)를 열 때 쓴다(Docs/Design/
    // MaterialEditor 5.7절 ME1b4 — 셸 에셋 창·레벨). MarkReadOnly와 달리 복제·굽기·참조는 막지
    // 않는다(내용은 파일과 같다). 임포트·재임포트는 그 출력·전파 대상이 쓰기 보호면
    // PermissionDenied로 거부한다(출력을 저장하기 전에). 열린 동안 유지되고, 닫았다 다시 열면 집합
    // 설정(protectEngineContent)으로 새로 정한다. 오류: 열리지 않음 NotFound.
    //
    // 사용 예:
    //   if (!IsEditableContentMount(set.Layout(), info->mount)) {
    //       (void)set.MarkWriteProtected(info->id);
    //   }
    Result<void> MarkWriteProtected(AssetId id) noexcept;
    // 이 집합이 mount의 패키지를 쓰기 보호로 열고 그 마운트에 만들기를 거부하는지다
    // (protectEngineContent와 엔진 소유 마운트). 아직 열지 않은 대상의 저장 가능 여부를 미리 판정할
    // 때 쓴다(재임포트 주 출력).
    bool ProtectsMount(AssetMount mount) const noexcept;

    // 집합의 배치에서 mount가 엔진 소유인지다(ProjectLayout::IsEngineOwned).
    bool IsEngineOwned(AssetMount mount) const noexcept;

    // 열린 패키지 id에 다음 저장이 쓸 bulk를 더하고 그 ref를 준다(raw는 소비된다 — 저장 단계가 만든
    // 값, Docs/Design/LevelPackage/03-SaveLoad.ko.md 3.2절 6: 레벨 본문). 원본 재구성 sink의
    // AddBulk와 같은 저장소다. dirty는 켜지 않는다(필드에 ref를 쓰는 WriteSaveFields가 켠다).
    // 오류: 열리지 않음 NotFound, 저장소의 오류(할당 실패 등).
    //
    // 사용 예(레벨 저장):
    //   auto body = set.StageBulk(levelId, Move(encoded.bytes));
    Result<BulkDataRef> StageBulk(AssetId id, Array<uint8>&& raw) noexcept;

    // id 패키지 저장소에서 저장하지 않은 bulk ref를 뗀다(Docs/Design/RocksStrata/
    // 19-EditDocuments.ko.md 19.9절 8 — 레벨 사본 모드가 StageBulk로 둔 본문을 사본에만 쓰고 뗀다,
    // 자동 저장마다 메모리가 쌓이지 않게). dirty·세대는 그대로다. 오류: 열리지 않음·저장소 없음
    // NotFound, FilePackageBulkStore::RemoveUnsaved의 오류(파일 entry·없는 ref NotFound).
    //
    // 사용 예:
    //   auto body = set.StageBulk(levelId, Move(encoded.bytes));
    //   ... set.WriteCopy(levelId, path, &fields) ...
    //   (void)set.UnstageBulk(levelId, body.Value());
    Result<void> UnstageBulk(AssetId id, const BulkDataRef& ref) noexcept;

    // 열린 패키지 id의 대표 에셋에 저장 산출물 필드(ReadOnly — 레벨 본문 ref·지문 테이블·의존
    // 테이블)를 쓴다(3.2절 6). write는 Registry·소유 문맥·대표 에셋 handle을 받아 값은
    // ResolveForWrite로, 참조 필드는 Registry 참조 API(AssignReferences 등)로 쓴다. 편집 기록·변경
    // 통지를 만들지 않는다 (저장 산출물이다 — 레벨 편집 undo는 World 쪽 Transaction이다). 성공하면
    // dirty를 켠다. 오류: 열리지 않음 NotFound, 대표 에셋 조회 오류, write의 오류(그때 dirty를 켜지
    // 않는다 — write가 일부를 썼으면 호출자가 되돌린다).
    //
    // 사용 예:
    //   auto written = set.WriteSaveFields(levelId, &WriteLevelFields, &fields);
    Result<void> WriteSaveFields(AssetId id,
                                 Result<void> (*write)(ObjectRegistry&, const ObjectAccessContext&,
                                                       ObjectHandle asset, void* user) noexcept,
                                 void* user) noexcept;

    // 열린 패키지를 저장한다(5.5절 1–8, 7.1절 15 A2c2b). lock은 이 프로젝트의 잡은 쓰기 잠금이다.
    // warnings가 있으면 경고를 붙인다(DroppedUnresolvedImport·NotDurable·OrphanNotDeleted).
    //
    // 오류(failure 진단 — 앞에서 걸리면 아무것도 쓰지 않는다): Initialize 전·hook 테이블 없음·이
    // 프로젝트의 잡은 잠금이 아님 InvalidArgument, 열리지 않음 NotFound, 읽기 전용 NewerVersion /
    // Unsupported, 고치지 않은 끊긴 참조가 있는데 버리기로 하지 않음 MissingDependency /
    // InvalidArgument(related = 첫 대상), 새 패키지의 대상이 이미 있거나 색인에 같은 경로 키
    // DuplicatePath / AlreadyExists, 외부 변경(대상의 지문이 열 때와 다름·대상 없음·대상 헤더 손상)
    // ExternalModification / StaleHandle, 대표 에셋 찾기·타입 조회·hook 오류(진단 None),
    // Create의 초기화 안에서 부르면 Busy(related 없음), 먼저 저장해야 하는 패키지가 남음 Busy(진단
    // None, related = 그 패키지 — PendingSaves), 파생 에셋 패키지 PermissionDenied, 파생 에셋을
    // 의존으로 갖게 됨 InvalidArgument(related = 그 id, Error 로그), WritePackage의 진단, 파일
    // 만들기·쓰기·Flush·Close·Replace·디렉터리 만들기의 IO(진단 None과 그 오류 — 임시 파일을
    // 지운다), 재검증 실패(그 진단 — writer·sink 결함), 할당 실패. 교체 뒤의 일(저장소 다시
    // 잇기·색인 갱신)은 교체 전에 준비하므로 교체가 끝나면 실패하지 않는다(7.1절 15).
    Result<void> Save(AssetId id, const AssetDatabaseLock& lock, const EditorSaveOptions& options,
                      Array<EditorWarning>* warnings = nullptr,
                      AssetDiagnostic* failure = nullptr) noexcept;

    // 열린 패키지 id의 같은 id 사본을 absolutePath(Content 밖 — 자동 저장의
    // `<Saved>/Autosaves/...`)에 쓴다(Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.9절 6).
    // 쓰기는 저장과 같은 길(임시 파일 → WritePackage → 재검증 → 교체, 부모 디렉터리 만들기, 고아
    // 임시 파일 정리)이고 집합은 바꾸지 않는다: 세대·dirty·saves·지문·파일 이름·저장소 연결·색인이
    // 그대로다. 잠금은 받지 않는다. fields가 있으면 hook·직렬화 전에 대표 에셋에 저장 필드를 쓰고
    // 뒤에 되돌린다(EditorCopyFields). warnings가 있으면 NotDurable·OrphanNotDeleted 경고를 붙인다.
    //
    // 오류(failure 진단 — 앞에서 걸리면 아무것도 쓰지 않는다): Initialize 전·hook 테이블 없음
    // InvalidArgument, 빈 경로·'/' 없는 경로·어느 마운트든 Content 아래 경로(byte 비교) InvalidPath
    // / InvalidArgument, Create 초기화 안 Busy, 열리지 않음 NotFound, 읽기 전용 NewerVersion /
    // Unsupported, 미해결 import MissingDependency / InvalidArgument(related = 첫 대상), 원래
    // 파일이 열 때와 다른데(사라짐·바뀜·missing) 읽지 않은 bulk가 있음 LostBulk /
    // StaleHandle(section Bulk, detail = 읽지 않은 수 — 19.6절), 원래 파일 대조의 IO 실패,
    // fields·hook·WritePackage·IO·재검증의 오류(저장과 같다 — 임시 파일을 지운다), 할당 실패.
    //
    // 사용 예(자동 저장):
    //   auto copied = set.WriteCopy(heroId, autosavePath.View(), nullptr, &warnings, &failure);
    Result<void> WriteCopy(AssetId id, StringView absolutePath, EditorCopyFields* fields = nullptr,
                           Array<EditorWarning>* warnings = nullptr,
                           AssetDiagnostic* failure = nullptr) noexcept;

    // 열린 패키지 id의 지금 내용을 다른 에셋 id alias로 쓴다(AssetSystem 22.10절 EPS19 — 편집기
    // 미리 보기). 쓰기는 WriteCopy와 같고, 내용은 에셋 복제와 같다(writer duplicateId — 자기를
    // 가리키는 Soft 참조가 alias가 되고 문구 id를 alias에서 만든다). 임포트 기록은 쓰지 않는다.
    // 내용이 같으면 사본도 같은 byte다. alias가 색인에 있는지는 보지 않는다. 오류: alias가
    // null이거나 id와 같음 InvalidArgument, 나머지는 WriteCopy와 같다.
    //
    // 사용 예:
    //   (void)set.WriteAliasCopy(material, preview, previewPath.View());
    //   (void)source.SetPreviewCopy(preview, material, previewPath.View());
    Result<void> WriteAliasCopy(AssetId id, AssetId alias, StringView absolutePath,
                                Array<EditorWarning>* warnings = nullptr,
                                AssetDiagnostic* failure = nullptr) noexcept;

    // 열린 패키지 id에서 만든 다른 에셋을 alias의 패키지로 absolutePath에 쓴다(편집기 미리 보기 —
    // Docs/Design/MaterialEditor 15.6절: 머티리얼 함수를 보이는 임시 머티리얼). 비운 type 객체
    // 하나를 가진 패키지를 만들어 fill로 채우고 쓴 다음 버린다. 열린 패키지 목록에는 들지 않는다.
    // fill은 다른 패키지를 열 수 있지만 만들거나 저장할 수는 없다. 태그와 의존은 채운 객체에서
    // 모으고 쓰기는 WriteCopy와 같다. id 패키지는 열려 있고 사본을 쓸 수 있는 상태여야 할 뿐 내용은
    // 보지 않는다.
    //
    // 오류: fill이 null이거나 type이 비었거나 alias가 null·id와 같음·이미 열림 InvalidArgument,
    // fill의 오류, 나머지는 WriteCopy와 같다.
    //
    // 사용 예:
    //   auto fill = [](ObjectRegistry& registry, const ObjectAccessContext& access,
    //                  ObjectHandle made, void* user) noexcept -> Result<void> { ... };
    //   (void)set.WriteDerivedCopy(function, preview, TypeIdOf<Material>(), fill, &source,
    //                              path.View());
    Result<void> WriteDerivedCopy(AssetId id, AssetId alias, TypeId type,
                                  Result<void> (*fill)(ObjectRegistry& registry,
                                                       const ObjectAccessContext& access,
                                                       ObjectHandle made, void* user) noexcept,
                                  void* user, StringView absolutePath,
                                  Array<EditorWarning>* warnings = nullptr,
                                  AssetDiagnostic* failure = nullptr) noexcept;

    // 사본 파일 copyPath(WriteCopy가 쓴 것)의 내용으로 id 패키지를 연다(19.9절 7 — 자동 저장 복구).
    // original은 자동 저장 때의 원래 파일 지문이다(null = 그때 새 패키지). 색인에 id가 있고 그 파일
    // 지문이 *original과 같으면 그 파일에 이어 연다(파일 이름·마운트·지문은 원래 파일). original이
    // null이고 색인에 id가 없으면 path에 새 패키지로 연다(unsaved — 첫 저장이 파일을 만든다). 그
    // 밖은 StaleAutosave다. 열기는 Open과 같은 길(의존 닫힘·경고·원본 재구성 hook)이고 루트만
    // copyPath를 읽는다. 공개 전에 루트 bulk를 모두 메모리로 읽어 사본에서 떼므로 연 뒤 사본을
    // 지워도 된다. 연 패키지는 dirty다(원래 파일은 바꾸지 않는다 — 저장하면 원래 파일에 쓰고 버리면
    // 그대로다).
    //
    // 오류(failure 진단 — 실패하면 아무것도 열리지 않는다): Initialize 전·빈 copyPath
    // InvalidArgument, Create 초기화 안 Busy, 이미 열림 AlreadyExists(진단 None — 먼저 닫는다),
    // 색인에 같은 id 둘 DuplicateAssetId / AlreadyExists, 원래 파일 상태가 다름 StaleAutosave /
    // StaleHandle, 새 패키지 경로를 색인·열린 패키지가 점유 DuplicatePath / AlreadyExists, 원래
    // 파일 열기·지문 읽기의 IO 실패(진단 None), 사본 열기 실패(없음 MissingFile / NotFound), 사본
    // 헤더 id가 다름 ExternalModification / StaleHandle, 열기·Prepare·인스턴스·hook의 오류(Open과
    // 같다), bulk 떼기의 오류, 할당 실패.
    //
    // 사용 예(복구 항목 하나):
    //   auto restored = set.OpenFromCopy(heroId, copyPath.View(), logicalPath, &original,
    //   &warnings,
    //                                    &failure);
    Result<ObjectHandle> OpenFromCopy(AssetId id, StringView copyPath, const LogicalPath& path,
                                      const PackageFingerprint* original,
                                      Array<EditorWarning>* warnings = nullptr,
                                      AssetDiagnostic* failure = nullptr) noexcept;

    // 열린 패키지 source의 메모리 상태(저장하지 않은 편집 포함 — UE DuplicateAsset)를 newId로
    // target에 새 파일로 쓴다(7.1절 17 A2e3b). 사본은 집합에 열지 않고 원본 정보(파일·지문·dirty·
    // 저장소)는 바꾸지 않는다. writer 복제 옵션(PackageWriteOptions::duplicateId —
    // DuplicateTransient 필드는 기본값, 원본 id를 가리키는 Soft 참조는 newId)으로 쓰고,
    // ImportRecord는 소유 기록이면 owner와 원본 자신의 출력만 newId로 남겨 쓰고(형제 출력은 원본
    // 임포트의 것) 참조 기록이면 기록과 ImportOwner 의존을 버린다(경고 ImportRecordDropped).
    // hook에는 저장할 id로 newId를 준다. 쓰기는 저장과 같은 길(임시 → 재검증 → Replace → 색인
    // Refresh)이다. 별칭 점유는 보지 않는다(서비스가 본다).
    //
    // 오류(failure 진단 — 앞에서 걸리면 아무것도 쓰지 않는다): Initialize 전·hook 테이블 없음·잠금
    // 아님·newId null InvalidArgument, Create 초기화 안 Busy, 원본이 열리지 않음 NotFound, newId가
    // 열려 있거나 색인에 있음 DuplicateAssetId / AlreadyExists, 읽기 전용 NewerVersion /
    // Unsupported, 미해결 import MissingDependency / InvalidArgument(related = 첫 대상), 대상
    // 점유(파일·색인 같은 경로 키·저장하지 않은 새 패키지 경로) DuplicatePath / AlreadyExists, OS
    // 경로 상한 InvalidPath / CapacityExceeded, 대표 에셋·hook·WritePackage·IO·재검증의 오류(저장과
    // 같다), 할당 실패.
    Result<void> Duplicate(AssetId source, const LogicalPath& target, AssetId newId,
                           const AssetDatabaseLock& lock, Array<EditorWarning>* warnings = nullptr,
                           AssetDiagnostic* failure = nullptr) noexcept {
        return Duplicate(source, target, newId, EditorDuplicateOptions{}, lock, warnings, failure);
    }

    // 위 Duplicate에 참조 바꾸기 테이블 remap(7.1절 26 A2k — PackageWriteOptions::referenceRemap
    // 규칙, 함께 복사한 에셋을 가리키는 import·Soft 값을 사본 id로)을 더한 것이다. remap 규칙
    // 위반은 writer의 InvalidArgument다(진단 None). 다른 검사·오류는 같다.
    //
    // group은 묶음 복제 문맥이다(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 G4 — null이면
    // 묶음 없음). 복제 hook 문맥에 넘기고(값 그래프 본문·override payload의 Soft 값이 묶음 테이블을
    // 따른다), remap은 group 테이블과 같고 newId는 그 테이블의 source 사본 id여야 한다(다르면
    // InvalidArgument와 Error 로그, 진단 None). 묶음이 없으면 값 그래프 사본이 함께 복사한 에셋을
    // 가리킬 때 Unsupported(진단 related = 그 사본 id)다. 묶음이 있으면 집합은 거부하지 않고
    // 복사하는 대표의 복제 hook이 판정한다(prefab 중첩·레벨 배치·다른 레벨 값은 묶음 기록으로
    // 바꾼다 — hook 오류의 진단은 None).
    //
    // 사용 예:
    //   const PackageAssetRemap remap[] = {{texture, textureCopy}};
    //   (void)set.Duplicate(material, target, materialCopy, remap, lock, &warnings, &failure);
    Result<void> Duplicate(AssetId source, const LogicalPath& target, AssetId newId,
                           Span<const PackageAssetRemap> remap, const AssetDatabaseLock& lock,
                           Array<EditorWarning>* warnings = nullptr,
                           AssetDiagnostic* failure = nullptr,
                           AssetDuplicateGroup* group = nullptr) noexcept {
        EditorDuplicateOptions options;
        options.remap = remap;
        options.group = group;
        return Duplicate(source, target, newId, options, lock, warnings, failure);
    }

    // 위 둘에 있는 파일을 교체하는 것(options.overwrites)과 임포트 기록을 버리는
    // 것(options.dropsImportRecord)을 더한 것이다(7.1절 31 A2p). overwrites이면 newId와 대상의
    // 점유를 거꾸로 본다: newId의 파일이 target에 하나 있어야 한다. AssetId가 그대로라 그것을
    // 가리키던 에셋은 다음에 열 때 새 내용을 본다. 임포트한 파일인지는 부르는 쪽이 본다.
    //
    // 색인한 뒤에 그 파일이 밖에서 바뀌었는지는 보지 않는다. 내용을 읽지 않았으므로 견줄 것이 없다.
    // 알아야 하면 바로 앞에서 열어 CheckReplaceable로 보고 닫는다.
    //
    // overwrites의 오류(파일은 그대로다): newId가 원본과 같음 InvalidArgument, 열려 있음 Busy,
    // 색인에 없음 NotFound, 색인에 둘 DuplicateAssetId / AlreadyExists, 다른 경로에 있음
    // DuplicatePath / AlreadyExists, 읽기 전용 NewerVersion / Unsupported, 대표 에셋의 타입이
    // 원본과 다름 TypeMismatch. 나머지는 같다.
    //
    //   EditorDuplicateOptions options;
    //   options.overwrites = true;
    //   (void)set.Duplicate(attack, target, existingCopy, options, lock, &warnings, &failure);
    Result<void> Duplicate(AssetId source, const LogicalPath& target, AssetId newId,
                           const EditorDuplicateOptions& options, const AssetDatabaseLock& lock,
                           Array<EditorWarning>* warnings = nullptr,
                           AssetDiagnostic* failure = nullptr) noexcept;

    // mount의 fileName(Content 상대 이름 — 색인 항목이 같은 id 둘 이상인 DuplicateAssetId 파일)
    // 패키지를 newId로 다시 쓴다(7.1절 17 A2e4b — asset-fix-duplicate-id). 그 파일을 이름으로
    // 열고(의존 닫힘째), 복제 모드 쓰기(writer duplicateId)로 같은 경로에 교체한다. 교체 직전에 그
    // 패키지를 이번 열기가 연 패키지째 닫는다(의존·Hard 순환 상대도 — 전에 열려 있던 것은
    // 그대로다). ImportRecord: 소유 기록은 owner와 자기 출력을 newId로 쓰고 형제 출력은 뺀다(형제는
    // 남는 같은 id 파일의 임포트다), 참조 기록은 그대로다. 쓰기 뒤 색인
    // 판정(AssetIndex::OrphanReason)으로 고친 항목과 형제 항목 가운데 고아가 된 것마다 경고
    // OrphanedOutput(related = 그 owner, detail = 사유)이다.
    //
    // 사용 예(서비스 — 색인 항목의 파일 이름과 새 id):
    //   auto made = AssetId::TryNew();
    //   if (made) { auto fixed = set.FixDuplicateId(AssetMount::Game, "Copies/Hero2.rasset",
    //                                             made.Value(), lock); }
    //
    // 오류(failure 진단 — 앞에서 걸리면 아무것도 바꾸지 않는다): Initialize 전·hook 테이블
    // 없음·잠금 아님·newId null·엔진 소유 mount InvalidArgument, Create 초기화 안 Busy, 색인에 그
    // 파일 항목이 없음 NotFound, 같은 id 둘이 아님 InvalidArgument, 그 id가 열려 있음 Busy, 읽기
    // 전용 NewerVersion / Unsupported, newId가 열려 있거나 색인에 있음 DuplicateAssetId /
    // AlreadyExists, 열기의 오류, 미해결 import MissingDependency / InvalidArgument,
    // hook·쓰기·IO·재검증의 오류(저장과 같다), 닫기의 Discard 오류(임시 파일을 지운다), 할당 실패.
    // 열기 뒤 실패면 이번에 연 패키지를 닫는다. 닫은 뒤 교체가 실패하면 패키지는 닫힌 채 파일·색인
    // 그대로다.
    Result<void> FixDuplicateId(AssetMount mount, StringView fileName, AssetId newId,
                                const AssetDatabaseLock& lock,
                                Array<EditorWarning>* warnings = nullptr,
                                AssetDiagnostic* failure = nullptr) noexcept;

    // id 패키지의 에셋 문구 가운데 id가 chosen에 든 것만 DeriveDuplicatedTextId(id, 옛 id)로 바꿔
    // 같은 경로에 다시 쓴다(Docs/Design/Localization 7.3절 "LZ5c3e2b1 구현 규칙" e2b1c —
    // text-fix-ids `--apply`). 그 패키지를 열고(의존 닫힘째) 저장과 같은 판정·쓰기 길(임시 파일 →
    // WritePackage → 재검증 → 교체 → 색인 갱신)로 쓴다. 리플렉션 그래프의 문구는 writer가
    // (PackageWriteOptions::reissueTextIds), 값 그래프 본문 대표(레벨·prefab)의 본문 bulk와 칸 값은
    // type hook(AssetTypeHookTable::PrepareTextReissue)이 바꾼다. AssetId·다른 문구·
    // DuplicateTransient 필드·ImportRecord는 그대로다. 다만 열기가 낡은 저장 원본을 다시 구운
    // 것(AssetSourceRebuildCause::Open — UE에서 열고 저장하는 것과 같다)은 함께 쓴다. 교체 직전에
    // 이번에 연 패키지(대상과 의존 닫힘 — 호출 전에 열려 있던 것은 그대로)를 닫는다(열린 정보를
    // 새 파일에 다시 잇지 않는다 — 다음 열기가 새 파일을 읽는다). `/Engine` 패키지도 받는다
    // (AssetId가 그대로라 FixDuplicateId와 달리 거부할 까닭이 없다 — 엔진 쓰기 잠금 아래에서
    // 판정하고 쓴다).
    //
    // 사용 예(서비스 — 색인 항목의 id와 고른 옛 id):
    //   const Guid chosen[] = {oldTextId};   // GuidLess 정렬
    //   auto reissued = set.ReissueTextIds(entry->id, chosen, lock, &warnings, &failure);
    //
    // 인자: chosen은 비지 않은 GuidLess 엄격 오름차순·null 없는 목록(IsChosenTextIdList)이고 호출
    // 동안만 쓴다. warnings·failure는 null일 수 있다(warnings가 있으면 저장과 hook의 경고를
    // 붙인다).
    //
    // 오류(failure 진단 — 앞에서 걸리면 아무것도 쓰지 않는다): Initialize 전·hook 테이블 없음·잠금
    // 아님·null id·빈·꼴이 아닌 chosen InvalidArgument, Create 초기화 안 Busy, 그 id가 열려 있음
    // Busy(메모리 값이 옛 id로 남아 다음 저장이 되돌린다 — 호스트가 먼저 닫는다), 열기의 오류(같은
    // id 파일이 둘이면 DuplicateAssetId / AlreadyExists), `/Engine` 엔진 쓰기 잠금을 못 잡음(Busy
    // 등 잠금 오류), 저장 판정의 오류(읽기 전용 NewerVersion / Unsupported, 미해결 import
    // MissingDependency / InvalidArgument, 외부 변경 ExternalModification / StaleHandle), hook의
    // 오류(진단 None), 고른 id가 패키지 어디에도 없음 NotFound(진단 None — 파일 그대로, 일부만 없는
    // 것은 가리지 않는다), WritePackage·IO·재검증의 오류, 참조 방향을 어김(4.8절 5)
    // CrossMountReference / InvalidArgument, 교체 직전 닫기의 Discard 오류, 할당 실패. 모든 오류는
    // 파일·색인을 그대로 두고 이번에 연 패키지를 닫는다(닫기마저 실패하면 원래 오류를 돌려준다).
    Result<void> ReissueTextIds(AssetId id, Span<const Guid> chosen, const AssetDatabaseLock& lock,
                                Array<EditorWarning>* warnings, AssetDiagnostic* failure) noexcept;

    // 열린 패키지 정보다(없으면 null). 다음 Open까지 유효하다.
    const EditorPackageInfo* Find(AssetId id) const noexcept;

    // Package 객체 handle의 열린 패키지 정보다(없으면 null — 다른 객체·닫힌 패키지). 편집마다
    // 부르므로 handle 테이블로 찾는다(19장 19.3절 PackageOf). 다음 Open까지 유효하다.
    //
    // 사용 예(객체의 패키지 id):
    //   auto outermost = set.Registry().GetOutermost(set.Access(), object);
    //   const EditorPackageInfo* info = outermost ? set.FindByPackage(outermost.Value()) : nullptr;
    const EditorPackageInfo* FindByPackage(ObjectHandle package) const noexcept;

    // info(열린 패키지)가 열 때 잃은 참조 가운데 아직 고치지 않은 첫 기록이다. 없으면 null이다.
    // 지금 값을 읽어 판정하므로 undo로 다시 비면 다시 나온다. 지워진 객체의 참조는 저장되지
    // 않으므로 세지 않고, undo가 객체를 되살리면 다시 나온다. 읽을 수 없는 자리와 할당 실패는 남은
    // 것으로 본다. 결과는 info와 같은 동안 유효하다.
    //
    // 사용 예(쓰기 전 거부):
    //   if (const PackageUnresolvedImport* lost = set.FirstUnresolved(*set.Find(id))) {
    //       return Refuse(lost->target);
    //   }
    //
    // approved에 있는 대상은 건너뛴다. 그 승인으로 저장하면 끊긴 참조 때문에 거부될지를 미리 볼 때
    // 쓴다.
    const PackageUnresolvedImport*
    FirstUnresolved(const EditorPackageInfo& info,
                    Span<const EditorApprovedDrop> approved = {}) const noexcept;
    // 아직 고치지 않은 참조를 모두 out에 적는다(물음의 목록). 오류는 할당 실패이고 out은 그대로다.
    Result<void> ListUnresolved(const EditorPackageInfo& info,
                                Array<EditorUnresolvedReference>& out) const noexcept;

    // object(열린 패키지 안 객체)의 경로 쓰기를 override 집합에 기록한다(RuntimeClassMetadata 'A5b'
    // — asset-set·asset-new·임포트 설정 대입). path는 그 객체 타입 스키마의 경로이고 단위로
    // 정규화한다 (AddOverrideUnits — 원소·key는 필드, Atomic은 struct, 비Atomic struct 끝은 잎
    // 멤버로 펼침). 오류: 열린 패키지 객체가 아님 NotFound, 타입 조회·정규화의 오류, 할당 실패.
    Result<void> RecordOverride(ObjectHandle object, Span<const PathStep> path) noexcept;
    // 값 게시 전에 pending(단위 집합)을 object 집합에 합칠 자리를 잡는다(집합 항목을 만들고 용량을
    // 예약 — RuntimeClassMetadata 'A5b'). 그 뒤 MergeOverrides는 실패하지 않는다. 오류: 열린 패키지
    // 객체가 아님 NotFound, 할당 실패.
    Result<void> ReserveOverrides(ObjectHandle object, const OverrideSet& pending) noexcept;
    // ReserveOverrides 뒤 pending을 object 집합에 합친다(할당 없음).
    void MergeOverrides(ObjectHandle object, const OverrideSet& pending) noexcept;
    // object 집합에서 prefixes의 각 경로로 시작하는 단위를 모두 지운다(그 경로 자체 포함 — 기본값
    // 되돌리기 A5b2, 비Atomic struct 통째면 그 아래 잎과 옛 스키마의 잎까지). 할당하지 않는다(열린
    // 패키지 객체가 아니거나 집합이 없으면 아무것도 하지 않는다).
    void RemoveOverridesUnder(ObjectHandle object, const OverrideSet& prefixes) noexcept;
    // object의 override 집합이다(없으면 null — 객체의 패키지가 닫히면 무효).
    const OverrideSet* FindOverrides(ObjectHandle object) const noexcept;
    // object(열린 패키지 asset의 대표 에셋)의 설정을 정규화한다(타입 hook 테이블의 정규화 hook —
    // Docs/Design/AssetSystem 12.12절, UE ValidateSettingsAfterImportOrEdit). assignedFields는 이번
    // 명령이 대입·되돌린 최상위 필드 이름이다. hook 테이블이 없거나 그 타입에 hook이 없으면
    // 아무것도 하지 않는다. 오류: 타입 조회 오류, hook의 오류.
    Result<void> NormalizeSettings(ObjectHandle object, AssetId asset,
                                   Span<const StringView> assignedFields) noexcept;
    // object(열린 패키지 asset의 대표 에셋)의 원본을 묶음 필드에서 다시 만든다(타입 hook 테이블의
    // 원본 재구성 hook — 12.14절 A5j2, UE UpdateSourceFromSourceTextures). 묶음 원소의 bulk는 그
    // 원소가 속한 열린 패키지에서 읽고 새 원본은 asset 패키지의 저장 전 bulk로 더한다. 정규화보다
    // 먼저 부른다. hook 테이블이 없거나 hook이 없으면 아무것도 하지 않는다. 경고는
    // warnings(있으면)에 SourceRebuildWarning으로 붙는다. cause·changed는 sink의
    // Cause·ChangedSource다(changed는 Propagate일 때 재임포트한 원소). rebuilt가 있으면 hook이
    // 원본을 실제로 다시 썼는지를 둔다 (sink MarkRebuilt). observer가 있으면 hook이 object를 쓰기
    // 직전(sink BeforeWrite)에 한 번 알린다. 오류: asset이 열려 있지 않음 NotFound, 타입 조회 오류,
    // hook·observer의 오류(진단은 failure), observer가 있는데 hook이 알리지 않고 씀
    // InvalidArgument(Error 로그 — hook 버그).
    Result<void> RebuildSource(ObjectHandle object, AssetId asset,
                               Span<const StringView> assignedFields, AssetSourceRebuildCause cause,
                               ObjectHandle changed, Array<EditorWarning>* warnings,
                               AssetDiagnostic* failure, bool* rebuilt = nullptr,
                               AssetReimportObserver* observer = nullptr) noexcept;

    // 이동하는 열린 패키지의 경로를 바꿀 준비를 한다(7.1절 17 A2e2). 저장된 패키지는 from과 같은
    // 마운트이고 fileName이 fromFile(그 마운트 Content 상대 OS 이름 — 파일 또는 디렉터리, 이동하는
    // 실제 이름)과 같거나 그 아래면 그 앞부분을 toFile로 바꾼다(OS 이동과 같은 규칙 — 디스크의 실제
    // 이름, 빈 fromFile은 없음).
    // 저장하지 않은 새 패키지는 logicalPath(첫 저장의 경로)가 from(논리 경로 — 패키지 또는 논리
    // 디렉터리)과 같거나 그 아래면 to 뒤에 나머지 구성 요소를 붙인다. 오류(failure 진단): 새 논리
    // 경로 규칙 위반(길이 등) InvalidPath / InvalidArgument, 할당 실패 — 둘 다 집합 그대로.
    Result<void> PrepareRelocate(const LogicalPath& from, const LogicalPath& to,
                                 StringView fromFile, StringView toFile, EditorRelocation& plan,
                                 AssetDiagnostic* failure = nullptr) noexcept;
    // 준비한 경로 바꾸기를 할당 없이 확정한다(준비하지 않은 plan·그 사이 집합 변경은 계약 위반 —
    // 단언).
    void CommitRelocate(EditorRelocation& plan) noexcept;

    // mount의 패키지 중 fileName이 fromFile(그 마운트 Content 상대 OS 이름 — 파일 또는 디렉터리)과
    // 같거나 그 아래인 저장된 열린 패키지의 bulk 저장소를 파일에서 떼어
    // 낸다(FilePackageBulkStore::Detach — 읽지 않은 bulk를 메모리로 읽고 캐시 핸들을 닫는다, UE
    // ResetLoaders, 7.1절 6). 이동·삭제 전에 부른다. 오류: Detach의 오류(그때까지 뗀 것은 그대로 —
    // 메모리 bulk는 동작이 같다).
    Result<void> DetachUnder(AssetMount mount, StringView fromFile,
                             AssetDiagnostic* failure = nullptr) noexcept;

    // 집합 밖에서 패키지 파일을 읽는 쪽(ReadPackageBulkFile을 부르는 스레드)을 멈출 함수를 건다.
    // DetachUnder가 먼저 건 차례대로 부른다. Windows는 안의 파일이 하나라도 열려 있으면 폴더의
    // 이름을 바꾸지 못하기 때문이다. 받는 쪽은 돌아가기 전에 연 파일을 모두 닫는다. 거는 쪽이 자기
    // 수명이 끝나기 전에 뗀다. 오류: 바인딩 없는 stop InvalidArgument, 할당 실패.
    //
    // 사용 예:
    //   auto added = set.AddOutsideReadStop(
    //       Delegate<void()>::CreateLambda([this]() noexcept { StopWork(); }));
    //   ...
    //   set.RemoveOutsideReadStop(added.Value());
    Result<DelegateHandle> AddOutsideReadStop(Delegate<void()>&& stop) noexcept {
        return outsideReadStops_.TryAdd(Move(stop));
    }

    // 빈 handle이나 이미 뗀 것이면 아무것도 하지 않는다.
    void RemoveOutsideReadStop(DelegateHandle handle) noexcept {
        (void)outsideReadStops_.Remove(handle);
    }

    // `/Engine` 쓰기 구간을 연다·닫는다(4.7절 5 "EC1b 구현 세부" 1). 바깥 구간이 엔진 쓰기 잠금을
    // 잡고(config.engineWriteWaitMilliseconds 대기 — 못 잡으면 Busy) 안쪽은 깊이만 센다. 엔진 전용
    // 배치(주 잠금이 엔진 잠금)·엔진 디렉터리 없는 배치는 잡지 않는다. 오류: AcquireEngine의 오류.
    // EditorEngineWrite가 짝을 맞춘다.
    Result<void> BeginEngineWrite() noexcept;
    void EndEngineWrite() noexcept;

    // 엔진 쓰기 구간의 잠금이다(구간 밖이면 쥐지 않은 잠금 — 엔진 별칭 테이블 쓰기의 확인에 쓴다).
    const AssetDatabaseLock& EngineWriteLock() const noexcept {
        return engineLock_;
    }

    // 관찰자에 쌓인 패키지 사이 강한 간선 변화를 간선 테이블에 적용한다(7.1절 17 A2e3). 묶음을
    // 쌍별로 합친 뒤 테이블 용량을 먼저 잡고 무할당으로 적용한다. Open(새
    // 패키지)·Create·Save·Close가 시작할 때 부르므로(실패하면 그 호출이 아무것도 바꾸지 않고 그
    // 오류) 관찰자는 그 호출 사이의 편집만 쌓는다(키 상한 observerMaxKeys) — 편집만 오래 하는
    // host는 직접 불러도 된다. 오류: Initialize 전 InvalidArgument, TakeChanges의 오류, 할당
    // 실패(꺼낸 묶음을 쥔 채 다음 호출이 다시 적용한다 — 잃지 않는다).
    //
    // 끝에 빠진 패키지(EditorPackageInfo::withdrawn)의 dirty를 다시 정한다. 저장할 것을 모으는
    // 쪽은 dirty를 읽기 전에 부른다. 실패하면 빠진 패키지는 모두 dirty다(확인하지 못한 것을 버리지
    // 않는다).
    Result<void> SyncReferences() noexcept;

    // 다른 열린 패키지에서 id 패키지의 객체로 들어오는 강한 참조 다중도 합이다(SyncReferences
    // 뒤 — 저장하지 않은 편집 포함). referencer가 있으면 첫 참조 패키지(id 순 — 없으면 null id)를
    // 둔다. 열리지 않은 id는 0이다. 오류: SyncReferences의 오류.
    //
    // 사용 예:
    //   AssetId first;
    //   auto incoming = set.IncomingReferences(heroId, &first);
    //   if (incoming && incoming.Value() != 0) { /* first가 Hero를 참조한다 */ }
    Result<usize> IncomingReferences(AssetId id, AssetId* referencer = nullptr) noexcept;

    // id 패키지의 객체로 강한 참조를 가진 다른 열린 패키지를 out에 둔다(직접 참조자 — id 순, 중복
    // 없음, SyncReferences 뒤라 저장하지 않은 편집 포함 — Docs/Design/RocksStrata/
    // 19-EditDocuments.ko.md 19.9절 요청 9, 편집 기반 Reload의 닫을 집합). 열리지 않은 id는 빈
    // 목록이다. 오류: SyncReferences의 오류, 할당 실패(out은 비운다).
    //
    // 사용 예:
    //   Array<AssetId> referencers(allocator);
    //   if (auto listed = set.Referencers(heroId, referencers); !listed) { return listed; }
    Result<void> Referencers(AssetId id, Array<AssetId>& out) noexcept;

    // id 패키지의 객체가 강한 참조로 가리키는 다른 열린 패키지를 out에 둔다(Referencers의 반대
    // 방향 — 직접 참조만, id 순, 중복 없음, 저장하지 않은 편집 포함). 열리지 않은 id는 빈
    // 목록이다. 오류: Referencers와 같다.
    //
    // 사용 예(닿는 패키지를 모두 모은다):
    //   for (usize next = 0; next < reached.Size(); ++next) {
    //       (void)set.References(reached[next], direct);
    //       // direct에서 처음 보는 id를 reached에 더한다
    //   }
    Result<void> References(AssetId id, Array<AssetId>& out) noexcept;

    // 열린 패키지를 닫는다(7.1절 17 A2e3 — 삭제): 그 패키지를 Discard하고(되돌릴 수 없다 —
    // 저장하지 않은 편집도 버린다) 파일 캐시 핸들을 닫고 테이블에서 뺀다. 오류(failure 진단):
    // Initialize 전 InvalidArgument, Create의 초기화 안 Busy, 열리지 않음 NotFound(진단 None), 다른
    // 열린 패키지가 참조함 ReferencedBy / Busy(related = 첫 참조자 — 끊긴 참조가 남지 않게, 그
    // 패키지를 먼저 닫거나 참조를 고친다), SyncReferences·Discard의 오류(진단 None — 아무것도
    // 바뀌지 않는다), 할당 실패.
    Result<void> Close(AssetId id, AssetDiagnostic* failure = nullptr) noexcept;

    // before(id 순 — 어떤 일 전에 열려 있던 id)에 없는 열린 패키지를 모두 닫는다(7.1절 17 A2e4b —
    // ID 수정·임포트가 연 패키지: 고칠 패키지와 그 의존 닫힘, Hard 순환 상대 포함). 원래 열려 있던
    // 패키지는 새로 연 패키지를 참조할 수 없으므로(열기는 기존 패키지의 미해결 import를 다시 묶지
    // 않는다) 끊긴 참조가 남지 않는다. Discard는 id 역순이다. 오류: 할당 실패(아무것도 닫지
    // 않는다), Discard 실패(그 오류 — 앞서 닫은 것은 닫힌 채, 남은 것은 열린 채이고 닫힌 패키지로의
    // 참조는 Discard된 객체를 가리킨다(Resolve는 Destroyed) — 같은 before로 다시 부르면 남은 것을
    // 닫는다). 닫을 것이 없으면 성공이다.
    Result<void> CloseOpened(Span<const AssetId> before) noexcept;

    // CloseOpened와 같지만 닫기 guard에 묻지도 알리지도 않는다. 읽기만 하려고 잠깐 연 패키지를 연
    // 바로 그 호출이 되돌려 닫을 때 쓴다: guard의 알림은 에셋 undo 기록을 지우고, 끌기 중에는
    // 닫기를 거부한다(Docs/Design/Ignis 14.9.10절, AudioSystem 3.60.5절). 호출 사이에 열려 있던
    // 패키지, 곧 사용자나 다른 코드가 볼 수 있었던 패키지에는 쓰지 않는다. 오류: 닫을 패키지 가운데
    // 연 뒤에 바뀌어 dirty인 것이 있으면 Busy(아무것도 닫지 않는다 — 그 편집은 저장하거나
    // CloseOpened로 버린다. 여는 동안의 원본 재구성만으로 dirty인 패키지와, 늘 dirty인 아직 파일이
    // 없는 새 패키지는 막지 않는다), 그 밖은 CloseOpened와 같다(guard 오류는 없다).
    //
    // 사용 예:
    //   Array<AssetId> before(allocator);   // 열기 전에 set.At(i).id를 차례로
    //   auto opened = set.Open(id);         // 읽는다
    //   auto closed = set.CloseTemporary(before.View());
    Result<void> CloseTemporary(Span<const AssetId> before) noexcept;

    // CloseTemporary와 같지만, 연 뒤에 바뀐 패키지도 편집을 버리고 닫는다. 고치려고 패키지를 열거나
    // 만든 바로 그 호출이, 저장을 마쳤거나 실패한 뒤 뒷정리할 때 쓴다(임포트, 복제, 새 에셋
    // 만들기). 닫기 guard에 묻지도 알리지도 않으므로 다른 창의 실행 취소 기록이 남는다. 호출 사이에
    // 열려 있던 패키지에는 쓰지 않는다 — 그 편집과 기록은 사용자의 것이다. 오류는 CloseOpened와
    // 같다(guard 오류는 없다).
    //
    // 사용 예:
    //   Array<AssetId> before(allocator);
    //   if (auto listed = set.CollectOpen(before); !listed) { return listed; }
    //   auto filled = FillNewPackage(set, id);   // 열고 고치고 저장한다
    //   auto closed = set.DiscardOpened(before.View());
    Result<void> DiscardOpened(Span<const AssetId> before) noexcept;

    // 닫거나 버린 패키지의 객체가 아직 메모리에 남았는가다(7.1절 30 — 닫기는 객체를 조회에서 빼기만
    // 하고 메모리는 Reclaim이 돌려준다).
    bool NeedsReclaim() const noexcept;
    // 시작한 회수가 끝나지 않았는가다.
    bool IsReclaiming() const noexcept;
    // 닫은 패키지의 객체를 budget만큼 회수한다. 끝날 때까지 여러 번 부른다. 열린 패키지는 그대로다.
    // 할 일이 없거나 Initialize 전이면 아무것도 하지 않는다. 회수한 객체의 handle은 StaleHandle이
    // 된다. 도중에 닫은 패키지는 다음 회수의 몫이다. 오류: 다른 스레드 WrongThread, 객체를 빌렸거나
    // 만드는 중이면 Busy(나중에 다시 부른다), 할당·추적 실패(NeedsReclaim이
    // 참으로 남는다. 다시 부르면 이어 하거나 처음부터 한다).
    //
    // 사용 예(프레임마다):
    //   if (set.NeedsReclaim()) { auto stepped = set.Reclaim(); }
    Result<void> Reclaim(GcBudget budget = {}) noexcept;
    // 닫은 패키지의 객체를 한 번에 모두 회수한다(열린 화면이 없는 작업 — 준비 스레드의 쿠킹).
    // 오류는 Reclaim과 같고, 그때까지 회수한 것은 그대로다.
    Result<void> ReclaimAll() noexcept;

    // 이 집합의 Registry에 직접 만든 임시 패키지(집합이 열지 않은 것)를 버린다. 객체는 다음
    // Reclaim이 회수한다. 오류: 이 집합이 연 패키지면 InvalidArgument, ObjectRegistry::Discard의
    // 오류(그때는 그대로 살아 있으므로 루트를 놓지 않는다).
    //
    // 사용 예:
    //   ConstructionContext transaction(set.Registry(), set.Access());
    //   auto package = NewPackage(transaction, id, PackageKind::Editor);
    //   auto root = transaction.Commit();
    //   ...
    //   auto dropped = set.DiscardTemporary(package.Value());
    Result<void> DiscardTemporary(ObjectHandle package) noexcept;

    // 공개 닫기(Close·CloseOpened)가 닫기 전에 묻고 닫은 뒤 알릴 guard를 건다(null이면 뗀다 —
    // Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.5절, AssetEditing이 건다). guard가 실패를
    // 돌려주면 그 닫기는 아무것도 닫지 않고 그 오류다(진단 None). 한 호출 안에서 연 패키지의
    // 되돌리기 닫기와 CloseTemporary·DiscardOpened는 묻지 않는다. 하나만 건다(덮어쓴다 — 거는 쪽이
    // 지금 값을 확인한다).
    //
    // 사용 예:
    //   if (set.CloseGuard() != nullptr) { return Result<void>::Failure(ErrorCode::Busy); }
    //   set.SetCloseGuard(&editing);
    void SetCloseGuard(EditorPackageCloseGuard* guard) noexcept {
        closeGuard_ = guard;
    }

    EditorPackageCloseGuard* CloseGuard() const noexcept {
        return closeGuard_;
    }

    // 저장이 bulk를 빼기 전에 실행 취소 기록이 있는지 물을 곳을 건다(null이면 뗀다 — Docs/Design/
    // AssetSystem 23.4절, AssetEditing이 건다). 하나만 건다(덮어쓴다).
    //
    // 사용 예:
    //   set.SetUndoRetention(&editing);
    void SetUndoRetention(const EditorPackageUndoRetention* retention) noexcept {
        undoRetention_ = retention;
    }

    const EditorPackageUndoRetention* UndoRetention() const noexcept {
        return undoRetention_;
    }

    // 열린 패키지들이 실행 취소용으로 쥔 bulk byte 합이다. 꼬리표가 oldest(가장 오래 남은 기록 id)
    // 이상인 것만 센다(FilePackageBulkStore::RetainedBytes).
    uint64 RetainedBulkBytes(uint64 oldest) const noexcept;
    // 사용 예(서비스 — 일 전에 열린 id를 적어 두고 실패하면 그 뒤에 연 것을 닫는다):
    //   Array<AssetId> before(allocator);   // set.At(i).id를 차례로
    //   if (!done) { (void)set.DiscardOpened(before.View()); }

    // 열린 패키지 id의 ImportRecord를 bytes로, ImportOwner 의존을 owner(null이면 없음 — 소유
    // 기록)로 바꾸고 dirty로 표시한다(저장이 쓴다 — 7.1절 18 A2f). bytes는 WriteImportRecord가 만든
    // 것이다 (검증하지 않는다 — 저장의 writer가 쓴다). 오류: Initialize 전 InvalidArgument, 열리지
    // 않음 NotFound, 할당 실패(바꾸지 않는다).
    Result<void> SetImportRecord(AssetId id, Span<const uint8> bytes, AssetId owner) noexcept;

    // 열린 패키지 id의 임포트 상태를 out에 복사한다(Docs/Design/MeshEditor 10.10절 4). 오류:
    // 열리지 않음 NotFound, 할당 실패(out 그대로).
    Result<void> CopyImportState(AssetId id, EditorImportState& out) const noexcept;
    // 열린 패키지 id의 임포트 상태를 state로 바꾼다. 할당하지 않고 dirty도 바꾸지 않는다(부르는
    // 쪽이 MarkDirty하거나, 실행 취소면 기록부가 dirty를 정한다). 오류: 열리지 않음 NotFound(state
    // 그대로).
    //
    // 사용 예(되돌리기):
    //   EditorImportState old(allocator);
    //   if (auto copied = set.CopyImportState(id, old); !copied) { return copied; }
    //   ... 바꾼다 ...
    //   (void)set.SetImportState(id, Move(old));
    Result<void> SetImportState(AssetId id, EditorImportState&& state) noexcept;

    // id를 저장하기 전에 저장해야 하는 패키지를 저장할 순서로 out에 둔다(Docs/Design/MeshEditor
    // 10.10절 5): saveFirst의 열려 있고 dirty인 패키지와, 그 패키지들이 다시 먼저 저장할 것이다. id
    // 자신은 넣지 않는다. 서로 가리키는 패키지끼리는 앞뒤가 없으므로 한 번씩만 넣고, 그 가운데 id와
    // 서로 가리키는 것은 out의 끝 mutual개다. 그 앞에 하나라도 있으면 Save(id)가 Busy다(서로
    // 가리키는 것은 막지 않는다 — 막으면 어느 것도 저장할 수 없다). 열리지 않은 id는 빈 목록이다.
    // 오류: 할당 실패(out은 비운다).
    //
    // 사용 예(함께 저장):
    //   Array<AssetId> first(allocator);
    //   if (auto listed = set.PendingSaves(id, first); !listed) { return listed; }
    //   for (AssetId each : first) { ... set.Save(each, lock, {}) ... }
    //   ... set.Save(id, lock, options) ...
    Result<void> PendingSaves(AssetId id, Array<AssetId>& out,
                              usize* mutual = nullptr) const noexcept;

    // 열린 패키지 id를 지금 저장할 수 있는지 디스크와 함께 본다(쓰지 않는다 — 열린 채 재임포트가
    // 객체를 고치기 전에 부른다). 오류(failure 진단, asset = id): 열리지 않음 NotFound, 더 새 형식
    // NewerVersion / Unsupported, 쓰기 보호·OS 읽기 전용 파일 PermissionDenied(진단 None), 미해결
    // 참조 MissingDependency / InvalidArgument(related), 파일이 밖에서 바뀌었거나 사라짐
    // ExternalModification / StaleHandle, 파일 읽기 오류, 할당 실패. 저장하지 않은 새 패키지는
    // 파일을 보지 않는다. approved에 있는 미해결 참조는 막지 않는다(FirstUnresolved와 같다).
    Result<void> CheckWritable(AssetId id, AssetDiagnostic* failure = nullptr,
                               Span<const EditorApprovedDrop> approved = {}) const noexcept;

    // 열린 패키지 id의 파일을 다른 내용으로 통째로 바꿀 수 있는지 본다(Duplicate의
    // EditorDuplicateOptions::overwrites — 그때는 id를 닫아 두어야 한다). 지금의 내용은 버려지므로
    // 미해결 참조가 있어도 된다. 나머지와 오류는 CheckWritable과 같다.
    //
    // 사용 예(덮어쓰기 전에 열어 보고 닫는다):
    //   if (auto checked = set.CheckReplaceable(copyId, &failure); !checked) { return checked; }
    Result<void> CheckReplaceable(AssetId id, AssetDiagnostic* failure = nullptr) const noexcept;

    // 지금 열린 패키지 id를 모두 out에 둔다(id 순 — CloseOpened·CloseTemporary의 before). 오류:
    // 할당 실패(out은 정해지지 않는다 — before로 쓰지 않는다).
    Result<void> CollectOpen(Array<AssetId>& out) const noexcept;

    // 열린 패키지 수와 id 순 i번째 정보다.
    usize Count() const noexcept {
        return open_.Size();
    }

    const EditorPackageInfo& At(usize index) const noexcept {
        return open_[index];
    }

    // 설정의 배치다(마운트 판정·경로 읽기 — Docs/Design/AssetSystem 4.8절). Initialize한 집합에서만
    // 부른다.
    const ProjectLayout& Layout() const noexcept {
        ROCKS_ASSERT(config_.layout != nullptr);
        return *config_.layout;
    }

    // 설정의 색인이다(없으면 null).
    const AssetIndex* Index() const noexcept {
        return config_.index;
    }

    // 설정의 타입 hook 테이블이다(없으면 null — 쿠킹 실행기가 쓰기 검사를 만든다, LevelPackage
    // 4.3절).
    const AssetTypeHookTable* Hooks() const noexcept {
        return config_.hooks;
    }

    // 패키지를 읽고 저장하는 파일 시스템이다. 열지 않은 패키지의 파일 속성을 볼 때 쓴다.
    platform::FileSystem& Files() const noexcept {
        return *config_.files;
    }

    // 에셋 객체 Registry와 소유 접근 문맥이다(Initialize 뒤).
    ObjectRegistry& Registry() noexcept {
        return *registry_;
    }

    ObjectAccessContext Access() const noexcept {
        return registry_->OwnerAccess();
    }

    // 열린 패키지 handle이다(PackageImportResolver — 없으면 NotFound).
    Result<ObjectHandle> FindPackage(AssetId asset) noexcept override;

    // path(같은 경로 키 — under면 그 아래 경로도)를 점유한 열린 패키지 id다: 저장하지 않은 새
    // 패키지의 논리 경로와 missing 패키지(파일이 사라진 채 열림 — MarkMissing) 파일 이름의 논리
    // 경로. 둘 다 색인에 없지만 다음 저장이 그 파일을 만들므로, 첫 저장·복제와 서비스의 이동·
    // 되살리기 대상 검사가 색인·디스크와 함께 본다. self는 보지 않는다. 없으면 null id.
    //
    // 사용 예: auto owner = set.FindPathOwner(path, AssetId{}, true);
    //          if (owner && !owner.Value().IsNull()) { 점유 }
    //
    // 오류: 경로 해석 실패(할당 실패 등).
    Result<AssetId> FindPathOwner(const LogicalPath& path, AssetId self,
                                  bool under = false) const noexcept;

private:
    struct Pending;

    // 사본으로 열기(OpenFromCopy)의 루트 소스다: 읽을 사본 경로와 정보에 둘 원래 파일
    // 이름·마운트· 지문(새 패키지는 unsaved와 논리 경로).
    struct CopySource {
        StringView path;
        StringView fileName;
        StringView logicalPath;
        AssetMount mount = AssetMount::Game;
        PackageFingerprint fingerprint{};
        bool unsaved = false;
    };

    // rootFile이 있으면 루트 패키지(id)는 색인 id 조회 대신 rootMount의 그 파일을 연다(ID 수정 —
    // 같은 id 둘). copy가 있으면 루트는 사본 파일을 읽고 정보는 copy의 원래 파일로 둔다(공개 전에
    // bulk를 뗀다, dirty).
    Result<ObjectHandle> OpenEntry(AssetId id, Array<EditorWarning>* warnings,
                                   AssetDiagnostic* failure, StringView rootFile = {},
                                   const CopySource* copy = nullptr,
                                   AssetMount rootMount = AssetMount::Game) noexcept;
    // 색인의 가상 항목 entry를 만들어 연다(Open의 설명 — EditorPackageDerived.cpp). 이미 열린
    // unfilled 패키지면 그것을 채운다.
    Result<ObjectHandle> OpenDerived(const AssetIndexEntry& entry, Array<EditorWarning>* warnings,
                                     AssetDiagnostic* failure) noexcept;
    // 빈 대표 에셋만 있는 파생 패키지 id를 공개하고 테이블에 unfilled로 넣는다. mount는 색인 항목의
    // 마운트(원본의 마운트)다. 실패하면 아무것도 남지 않는다.
    Result<ObjectHandle> CreateDerivedShell(AssetId id, TypeId type, AssetMount mount) noexcept;
    // 파일에서 읽지 않은 새 패키지를 공개하고 테이블에 넣는다(Create·OpenDerived 공용). info.id를
    // 뺀 package·store 칸은 여기서 채운다. 실패하면 아무것도 공개하지 않는다(transaction은 부른
    // 쪽이 되돌린다).
    Result<void> PublishNew(ConstructionContext& transaction, ObjectHandle package,
                            EditorPackageInfo&& info) noexcept;
    // 열린 저장된 패키지의 캐시 핸들 경로(Content/fileName — 저장하지 않은 새 패키지는 빈
    // 문자열)다.
    Result<void> OpenCachePath(const EditorPackageInfo& info, String& out) const noexcept;
    // before에 없는 열린 패키지를 모두 닫는다(CloseOpened 본문). guarded면 닫기 guard에 묻고
    // 알린다(공개 경로) — 한 호출 안의 되돌리기 닫기는 묻지 않는다.
    Result<void> CloseNotIn(Span<const AssetId> before, bool guarded) noexcept;
    // 열린 패키지 at을 Discard하고 캐시 핸들(cachePath — 비면 없음)을 닫고 테이블에서 뺀다.
    Result<void> DiscardOpen(usize at, StringView cachePath) noexcept;
    // before(id 순)에 없는 열린 패키지마다 원본 재구성 hook을 까닭 Open으로 부른다(A5j2c — Open의
    // 설명). 오류: hook·RebuildSource의 오류(진단은 failure — hook이 진단을 남기지 않았으면 None과
    // 그 오류), MarkDirty의 오류. 실패해도 닫지 않는다(부른 쪽이 CloseOpened로 닫는다).
    Result<void> RebuildOpened(Span<const AssetId> before, Array<EditorWarning>* warnings,
                               AssetDiagnostic* failure) noexcept;
    // target을 가리키던 자리가 아직 비어 있는지다(자리가 없으면 참).
    bool IsUnresolvedTarget(const EditorPackageInfo& info, AssetId target) const noexcept;
    // 저장이 버릴 기록을 dropped에 모은다. 버리기로 하지 않은 대상이 남았으면 실패한다.
    Result<void> PlanUnresolved(const EditorPackageInfo& info, const EditorSaveOptions& options,
                                Array<PackageUnresolvedImport>& dropped,
                                AssetDiagnostic& diagnostic) const noexcept;
    // 저장한 뒤 버린 칸의 기록을 지운다. 같은 대상이라도 고친 자리는 undo 뒤 다시 묻도록 남긴다.
    void SettleUnresolved(EditorPackageInfo& info,
                          Span<const PackageUnresolvedImport> dropped) noexcept;
    // 저장의 판정(교체 전 — 실패하면 아무것도 쓰지 않는다)과 쓰기·교체·뒷정리다.
    struct SavePlan;
    // 복제 쓰기다(사본 id와 다시 쓴 ImportRecord byte).
    // closeSource면 교체 직전에 openedBefore에 없는 열린 패키지(같은 경로의 원본과 그 의존 — ID
    // 수정)를 닫는다(CloseOpened).
    struct DuplicateWrite {
        AssetId id{};
        Span<const uint8> importRecord{};
        bool closeSource = false;
        Span<const AssetId> openedBefore{};
        // 참조 바꾸기 테이블이다(A2k — 비면 바꾸지 않는다).
        Span<const PackageAssetRemap> remap{};
        // 묶음 복제 문맥이다(null이면 묶음 없음 — remap과 같은 테이블).
        AssetDuplicateGroup* group = nullptr;
    };
    Result<void> PlanSave(EditorPackageInfo& info, const EditorSaveOptions& options, SavePlan& plan,
                          AssetDiagnostic& diagnostic) noexcept;
    // 파일이 있는 열린 패키지(unsaved 아님)의 대상 경로를 target에 두고 디스크와
    // 대조한다(CheckFile과 저장의 외부 변경 판정 공용). 오류: 대상 열기·지문 읽기의 IO 실패·할당
    // 실패.
    Result<EditorFileCheck> ProbeFile(const EditorPackageInfo& info, String& target) const noexcept;
    // CheckWritable과 CheckReplaceable이다. writesReferences면 approved에 없는 미해결 참조가 있을
    // 때 실패한다.
    Result<void> CheckPackageFile(AssetId id, bool writesReferences,
                                  Span<const EditorApprovedDrop> approved,
                                  AssetDiagnostic* failure) const noexcept;
    // 절대 경로 path 패키지 파일의 헤더 + 섹션 테이블 지문을 out에 읽는다: 없으면 Missing,
    // 헤더·테이블이 깨졌으면 Modified(out 그대로), 읽었으면 Same. 오류: 열기·읽기의 IO 실패, 할당
    // 실패.
    Result<EditorFileCheck> ReadFileFingerprint(StringView path,
                                                PackageFingerprint& out) const noexcept;
    // 파일이 있는 패키지에 아직 읽지 않은 bulk가 있고 파일이 열 때와 다르면(사라짐·바뀜) LostBulk /
    // StaleHandle(칸 Bulk, detail = 읽지 않은 수)다 — 사본·복제가 옛 내용을 읽을 길이 없다(19.6절
    // 결정적 규칙, 읽지 않은 bulk가 없으면 대조하지 않는다). 실패는 diagnostic에 둔다(IO·할당
    // 실패는 code None).
    Result<void> CheckUnloadedBulk(const EditorPackageInfo& info,
                                   AssetDiagnostic& diagnostic) const noexcept;
    // 새 파일 대상(논리 경로의 NFC 이름 — 첫 저장·복제)을 plan에 정한다.
    Result<void> PlanNewTarget(const LogicalPath& path, AssetId id, SavePlan& plan,
                               AssetDiagnostic& diagnostic) noexcept;
    // 복제가 교체할 파일(대상 경로에 있는 id의 것)을 plan에 정한다. 오류는 Duplicate의 overwrites의
    // 것이다.
    Result<void> PlanOverwrite(const EditorPackageInfo& source, const LogicalPath& path, AssetId id,
                               SavePlan& plan, AssetDiagnostic& diagnostic) noexcept;
    // 대표 에셋 타입 hook의 Tags·Build 의존과 importOwner를 plan에 모은다(asset은 저장할 id — hook
    // 문맥에 준다). Tags에는 bundle 태그(A4e2b)와, importRecord(이번에 쓸 기록 byte — self =
    // asset)가 소유 기록이면 그 임포터 태그(A2f3a)도 더한다. 에셋 id 값 태그는 info.id를 asset으로,
    // remap(복제 쓰기의 참조 바꾸기 테이블 — 복제가 아니면 비운다)의 id를 사본 id로 바꾼다.
    Result<void> PlanHookOutputs(const EditorPackageInfo& info, AssetId asset,
                                 Span<const PackageDependencyEntry> importOwner,
                                 Span<const uint8> importRecord,
                                 Span<const PackageAssetRemap> remap, SavePlan& plan,
                                 AssetDiagnostic& diagnostic) noexcept;
    // 사본을 쓸 수 있는 상태인지 보고 열린 패키지의 자리를 준다(사본 쓰기 공용).
    Result<usize> FindCopySource(AssetId id, StringView absolutePath,
                                 AssetDiagnostic* failure) const noexcept;
    // 고치지 않은 끊긴 참조가 있으면 저장과 같은 진단으로 실패한다(사본 쓰기 공용).
    Result<void> CheckCopyReferences(const EditorPackageInfo& info,
                                     AssetDiagnostic* failure) const noexcept;
    // info의 패키지를 사본으로 쓴다(alias가 null이면 자기 id — 사본 쓰기 공용).
    Result<void> WriteCopyFile(const EditorPackageInfo& info, AssetId alias,
                               StringView absolutePath, Array<EditorWarning>* warnings,
                               AssetDiagnostic* failure) noexcept;
    // WriteCopy·WriteAliasCopy의 본문이다(alias가 null이면 같은 id 사본).
    Result<void> WriteCopyAs(AssetId id, AssetId alias, StringView absolutePath,
                             EditorCopyFields* fields, Array<EditorWarning>* warnings,
                             AssetDiagnostic* failure) noexcept;
    // 저장·사본 공용 쓰기 옵션(종류·codec·엔진 버전·bulk source·Tags·추가 의존·ImportRecord)을
    // 채운다.
    void FillWriteOptions(const EditorPackageInfo& info, const SavePlan& plan,
                          PackageWriteOptions& write) const noexcept;
    // 임시 파일 temp를 새로 만들어 write로 info 패키지를 쓰고 닫은 뒤 다시 읽어 검증한다(5.5절 2–5
    // — 저장·사본 공용). reread는 다시 읽은 색인이다(저장의 Rebind 입력). 실패하면 임시 파일을
    // 지운다(진단은 diagnostic).
    Result<void> WriteVerified(const EditorPackageInfo& info, const PackageWriteOptions& write,
                               StringView temp, PackageWriteResult& result,
                               PackageIndexView& reread, AssetDiagnostic& diagnostic) noexcept;
    // duplicate가 있으면 복제 모드다(원본 정보·저장소를 바꾸지 않는다).
    Result<void> WriteAndReplace(EditorPackageInfo& info, SavePlan& plan,
                                 Array<EditorWarning>* warnings, AssetDiagnostic& diagnostic,
                                 const DuplicateWrite* duplicate = nullptr) noexcept;
    // target의 폴더를 정리한 것으로 적는다. 참이면 이번에 처음이라 교체한 뒤 DeleteOrphans를
    // 부르고, 그 전에 실패하면 ForgetCleanedFolder를 부른다. 적는 할당이 교체 뒤에 실패하지 않도록
    // 교체 전에 부른다. 오류: 할당 실패(적지 않았다).
    Result<bool> BeginFolderCleanup(StringView target) noexcept;
    // path가 있는 폴더를 잊는다. 다음 저장이 다시 정리한다.
    void ForgetCleanedFolder(StringView path) noexcept;
    // target의 폴더에 남은 임시 파일을 지운다. 지우지 못하면 경고하고 그 폴더를 잊는다.
    void DeleteOrphans(AssetId id, StringView target, Array<EditorWarning>* warnings) noexcept;
    // 쓰다 만 임시 파일을 지운다. 지우지 못하면 다음 저장이 그 폴더를 다시 정리한다.
    void DiscardTemporary(StringView temp) noexcept;
    Result<void> PreparePending(Pending& pending, AssetDiagnostic& diagnostic) noexcept;
    usize LowerBound(AssetId id) const noexcept;

    Allocator* allocator_;
    EditorPackageSetConfig config_;
    // 파생 에셋 생성기다(SetDerivedGenerators — 없으면 null).
    const DerivedAssetGeneratorTable* derivedGenerators_ = nullptr;
    UniquePtr<ReferenceObserver> observer_;
    UniquePtr<PackageFileCache> cache_;
    // 모든 패키지 저장소가 함께 쓰는 저장하지 않은 bulk의 메모리 상한과 임시 파일이다(7.1절 28).
    UniquePtr<UnsavedBulkSpill> spill_;
    UniquePtr<ObjectRegistry> registry_;
    // 지난 회수를 시작한 뒤에 닫거나 버린 패키지가 있는가다(7.1절 30).
    bool closedSinceReclaim_ = false;
    // 열린 패키지 정보(id 순)와 그 RootRef(같은 순서)다.
    Array<EditorPackageInfo> open_;
    Array<RootRef<Object>> roots_;
    // Package handle → id 테이블이다(FindByPackage — open_과 함께 넣고 뺀다).
    HashMap<ObjectHandle, AssetId> packageIds_;
    // 관찰자의 참조 변화를 간선 테이블에 적용한다(SyncReferences의 앞부분).
    Result<void> ApplyReferenceChanges() noexcept;
    // 빠진 패키지의 dirty를 다시 정한다. known이 거짓이면(간선을 모른다) 모두 dirty다.
    void SettleWithdrawn(bool known) noexcept;
    // package가 가리키는, 아직 파일이 없는 패키지의 usedByFile을 켠다(저장이 부른다).
    void KeepReferencedUnsaved(ObjectHandle package) noexcept;

    // 엔진 쓰기 구간의 잠금과 깊이다(BeginEngineWrite).
    AssetDatabaseLock engineLock_;
    uint32 engineWriteDepth_ = 0;
    // 패키지 사이 강한 간선 다중도 테이블과 꺼냈지만 아직 적용하지 못한 관찰자 묶음이다.
    HashMap<EditorEdgeKey, int64> edges_;
    Array<ReferenceEdgeDelta> pendingEdges_;
    // Create의 초기화나 파생 에셋의 생성기를 부르는 동안이다(그 안의 Create·Save는 Busy).
    bool creating_ = false;
    // 남은 임시 파일을 정리한 폴더다(절대 경로). 저장마다 폴더를 열거하지 않게 한다(7.1절 34.6).
    HashSet<String> cleanedFolders_;
    // 공개 닫기의 guard다(SetCloseGuard — 없으면 null).
    EditorPackageCloseGuard* closeGuard_ = nullptr;
    // 파일을 옮기기 전에 집합 밖의 읽기를 멈춘다(AddOutsideReadStop).
    MulticastDelegate<void()> outsideReadStops_;
    // 저장이 실행 취소 기록을 물을 곳이다(SetUndoRetention — 없으면 null).
    const EditorPackageUndoRetention* undoRetention_ = nullptr;
};

// 엔진 소유 마운트의 쓰기 구간이다(EditorPackageSet::BeginEngineWrite·EndEngineWrite 짝 — 4.7절 5).
// Begin이 mount가 Engine일 때만 연다. 소멸자가 닫는다.
//
// 사용 예:
//   EditorEngineWrite engineWrite(set);
//   if (auto begun = engineWrite.Begin(layout.MountOf(path)); !begun) { return begun; }
class EditorEngineWrite final {
public:
    explicit EditorEngineWrite(EditorPackageSet& set) noexcept : set_(set) {
    }

    EditorEngineWrite(const EditorEngineWrite&) = delete;
    EditorEngineWrite& operator=(const EditorEngineWrite&) = delete;

    ~EditorEngineWrite() noexcept {
        if (begun_) {
            set_.EndEngineWrite();
        }
    }

    Result<void> Begin(AssetMount mount) noexcept {
        if (begun_ || !set_.IsEngineOwned(mount)) {
            return Result<void>::Success();
        }

        auto opened = set_.BeginEngineWrite();
        begun_ = opened.IsOk();
        return opened;
    }

private:
    EditorPackageSet& set_;
    bool begun_ = false;
};

} // namespace rocks
