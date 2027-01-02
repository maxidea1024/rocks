#pragma once

#include <AssetDatabase/AssetCopyUse.h>
#include <AssetDatabase/AssetIndexTables.h>
#include <AssetDatabase/DerivedAssetEdge.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/DerivedAssetRecipe.h>
#include <AssetRuntime/PackageReader.h>
#include <AssetRuntime/PackageTags.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Platform/File.h>

// 에디터 패키지 색인이다(Docs/Design/AssetSystem 7절, 7.1절 11·13 — A2b, UE AssetRegistry
// 대응). 패키지 파일이 유일한 진실이고 색인은 `Content/` 아래 `.rasset`의 헤더·섹션 테이블·Summary·
// Exports·Dependencies·ImportRecord·Tags만 부분 읽기로 읽은 요약이다. 전체 검색(Rebuild — 캐시
// 재사용 A2d1)과 부분 갱신(Refresh·RefreshPaths — 저장·감시 A2d3)이 바꾼다.
//
// 사용 예:
//   AssetIndex index(allocator, layout);
//   if (auto built = index.Rebuild(platform::PhysicalFileSystem(), readOptions); !built) { ... }
//   for (const AssetIndexDiagnostic& d : index.Diagnostics()) { /* 진단 줄 */ }
//   auto hero = index.FindByPath(ParseLogicalPath(allocator, "/Game/Hero").Value());
//
// 스레드: 한 스레드에서 쓴다(색인 갱신과 조회를 동시에 하지 않는다).
namespace rocks {

class StringBuilderBase;
class TypeRegistry;
class WorkerScheduler;

namespace asset_index_detail {

struct IndexPublishPlan;

} // namespace asset_index_detail

// 의존 종류 묶음이다(PackageDependencyKind 값 v의 bit 1 << v).
inline constexpr uint32 DependencyKindBit(PackageDependencyKind kind) noexcept {
    return uint32{1} << static_cast<uint32>(kind);
}

inline constexpr uint32 AllDependencyKinds = DependencyKindBit(PackageDependencyKind::Hard) |
                                             DependencyKindBit(PackageDependencyKind::Soft) |
                                             DependencyKindBit(PackageDependencyKind::EditorOnly) |
                                             DependencyKindBit(PackageDependencyKind::Build) |
                                             DependencyKindBit(PackageDependencyKind::ImportOwner);

// 색인 항목의 ImportRecord 요약이다(7.1절 15 — A2c2a). present는 ImportRecord를 읽었는지다(섹션이
// 없거나 다른 스키마·더 새 버전·형식 위반이면 거짓). 기록이 있는데 읽지 못했으면 unreadable이고
// 진단이 남는다. 그런 파일은 색인 캐시에 넣지 않으므로 캐시에는 이 칸이 없다. 참조 기록은 owner만
// 의미가 있다(owner ≠ 항목 id). outputs는 소유 기록의 출력 AssetId 목록이다(기록의 outputKey
// byte 순 — 고아 판정, 7.1절 17 A2e4).
struct AssetIndexImportSummary {
    explicit AssetIndexImportSummary(Allocator& allocator) noexcept
        : importerName(allocator), outputs(allocator) {
    }

    AssetIndexImportSummary(AssetIndexImportSummary&&) noexcept = default;
    AssetIndexImportSummary& operator=(AssetIndexImportSummary&&) noexcept = default;

    bool present = false;
    bool unreadable = false;
    AssetId owner{};
    Guid importerId{};
    String importerName;
    uint32 importerVersion = 0;
    // 도구가 원본 파일 없이 만든 에셋이다(ImportRecord::IsGenerated). 다시 임포트할 수 없다.
    bool generated = false;
    Array<AssetId> outputs;

    // 원본에서 다시 임포트할 수 있는 패키지 id의 소유 기록인지다. 임포터가 등록돼 있는지는 보지
    // 않는다.
    bool CanReimport(AssetId id) const noexcept {
        return present && owner == id && !generated;
    }

    // 기록이 아예 없는 에셋인지다. 원본을 처음 넣을 수 있다(7.1절 32). 읽지 못한 기록은 다른 에셋의
    // 출력일 수 있어 거짓이다.
    bool IsAbsent() const noexcept {
        return !present && !unreadable;
    }
};

// 고아 출력의 사유다(AssetIndexDiagnostic::detail — 7.1절 17 A2e4). 고아 = 참조 기록(owner ≠
// 자신)인데 owner 쪽이 이 출력을 소유하지 않는 항목.
enum class AssetOrphanReason : uint32 {
    None,
    // owner가 색인에 없다.
    OwnerMissing,
    // owner 항목에 기록이 없거나 소유 기록이 아니다.
    OwnerNotImporter,
    // owner 소유 기록의 outputs에 이 항목이 없다.
    NotListed,
    // 판정할 수 없다(고아가 아니다 — 목록·경고·지우기 대상이 아니다): owner의 ImportRecord를 읽지
    // 못했거나(더 새 스키마·형식 위반 — 그 진단이 있다), owner가 색인에 없는데 그 id의 진단(읽지
    // 못한 패키지)이나 id를 모르는 진단(손상·이름 규칙·열거 실패·사라진 파일)이 있다.
    Undetermined
};

// 색인 항목 하나다(패키지 하나).
struct AssetIndexEntry {
    explicit AssetIndexEntry(Allocator& allocator) noexcept
        : path(allocator), key(allocator), fileName(allocator), dependencies(allocator),
          exportTypes(allocator), tags(allocator), importRecord(allocator) {
    }

    AssetIndexEntry(AssetIndexEntry&&) noexcept = default;
    AssetIndexEntry& operator=(AssetIndexEntry&&) noexcept = default;

    AssetId id{};
    // 논리 경로("/Game/Dir/Name")와 비교 키("game/dir/name").
    String path;
    String key;
    // 마운트다(4.7절 — fileName의 기준 Content).
    AssetMount mount = AssetMount::Game;
    // 그 마운트 Content 아래 실제 OS 상대 이름(열거한 byte 그대로, 구분자 '/', 확장자 포함 —
    // 7.1절 10).
    String fileName;
    // 대표 에셋의 타입(export 1)이다.
    TypeId type{};
    PackageFingerprint fingerprint{};
    uint64 fileBytes = 0;
    int64 modifiedTicks = 0;
    Array<PackageDependencyEntry> dependencies;
    // export 객체의 서로 다른 클래스다(TypeId 오름차순 — Summary 타입 테이블 = export 타입 집합).
    // 쿠커의 cookKey가 클래스 기본값 지문을 넣는 데 쓴다(A5c — RuntimeClassMetadata 'A5c 지문
    // 연결').
    Array<TypeId> exportTypes;
    Array<PackageTag> tags;
    AssetIndexImportSummary importRecord;
    bool readOnly = false;
    // 파일이 없는 파생 에셋의 가상 항목이다(Docs/Design/AssetSystem 24.4절). 파일 이름과 크기,
    // 시각은 비어 있고 내용 해시는 레시피에서 정해져 있다.
    bool derived = false;
    // 파일 전체 SHA-256과 그것을 계산할 때의 크기·수정 시각이다(ContentHash가 지연 계산 —
    // 10.2절 A4b, 색인 캐시가 보존한다).
    ContentHash contentHash{};
    uint64 contentHashBytes = 0;
    int64 contentHashTicks = 0;
    bool hasContentHash = false;
    // 같은 AssetId·같은 경로 키가 다른 파일에도 있다(조회에서 AlreadyExists — 7.1절 13).
    bool duplicateId = false;
    bool duplicatePath = false;
    // 이 항목이 다른 에셋의 미리보기 사본이면 그 원본이다(MarkCopy — 22.10절 EPS20). 파일에서 읽은
    // 항목은 null이다.
    AssetId copyOf{};
    // 그 사본을 어떻게 보이는가다(사본이 아니면 기본값).
    AssetCopyUse copyUse{};
};

// 색인 진단 하나다(4.6절 코드). fileName은 mount Content 상대 이름(경로 진단)이다.
struct AssetIndexDiagnostic {
    explicit AssetIndexDiagnostic(Allocator& allocator) noexcept
        : fileName(allocator), related(allocator) {
    }

    AssetIndexDiagnostic(AssetIndexDiagnostic&&) noexcept = default;
    AssetIndexDiagnostic& operator=(AssetIndexDiagnostic&&) noexcept = default;

    AssetDiagnosticCode code{};
    // 원본 오류(패키지 판정·IO의 ErrorCode)다.
    ErrorCode error = ErrorCode::None;
    // Content 상대 OS 이름의 표시 이름이다(related도 같다): 한 줄·유효한 UTF-8이고 서로 다른 OS
    // 이름이 겹치지 않게 역슬래시·제어 문자(0x00–0x1f·0x7f)와, 이름이 유효한 UTF-8이 아니면(POSIX)
    // 0x80 이상 byte를 역슬래시 x 16진 두 자리로 적는다. Windows 이름은 대개 그대로다.
    String fileName;
    // fileName·related의 마운트다(4.7절 — 같은 id 진단의 상대는 다른 마운트일 수 있다).
    AssetMount mount = AssetMount::Game;
    AssetMount relatedMount = AssetMount::Game;
    AssetId asset{};
    // InvalidPath의 사유다.
    LogicalPathError pathError = LogicalPathError::None;
    // 패키지 판정 진단의 칸·위치(AssetDiagnostic::section·detail)다.
    uint32 section = 0;
    uint64 detail = 0;
    // 겹친 상대(DuplicateAssetId·DuplicatePath의 다른 파일, MissingDependency·TypeMismatch의 의존
    // 대상 문자열 없음 — asset·related로 본다)다.
    String related;
    AssetId relatedAsset{};
};

class AssetIndex;
class AssetIndexCache;

// 색인 폴더 하나다(7.1절 25 A2j — UE AssetRegistry 경로 캐시). Content 아래 디렉터리(패키지 없는
// 것 포함, 마운트 뿌리 제외)다. path는 논리 경로("/Game/Dir/Sub"), key는 비교 키("game/dir/sub"),
// relative는 Content 상대 이름(열거 byte 그대로 — 감시 갱신 대조)이다.
struct AssetIndexFolder {
    explicit AssetIndexFolder(Allocator& allocator) noexcept
        : path(allocator), key(allocator), relative(allocator) {
    }

    AssetMount mount = AssetMount::Game;
    String path;
    String key;
    String relative;
};

// 이름 바꾸기 하나다(RefreshPaths — 7.1절 17 A2e2). from(Content 상대 — 패키지 파일 또는
// 디렉터리)의 지금 내용을 to 이름으로 색인한다(OS 이동 전에 준비하고 이동 뒤에 확정한다).
struct AssetIndexMove {
    StringView from;
    StringView to;
};

// 여러 파일·하위 트리를 한 번에 다시 읽는 입력이다(AssetIndex::RefreshPaths — 7.1절 16 A2d3).
// 이름은 모두 Content 상대 이름 규칙(유효한 UTF-8, 구분자 '/', 앞뒤 '/'·빈 구성 요소·"."·".."
// 없음)을 따른다. 같은 이름이 여러 번 나와도 되고 하위 트리 안의 파일·하위 트리는 그 트리가 덮는다.
//
// 사용 예(감시가 모은 이름):
//   const StringView changed[] = {"Hero.rasset"};
//   const StringView moved[] = {"Characters"};
//   AssetIndexRefreshPaths paths;
//   paths.files = changed;
//   paths.subtrees = moved;
//   if (auto refreshed = index.RefreshPaths(files, paths, readOptions); !refreshed) { ... }
struct AssetIndexRefreshPaths {
    // 다시 읽을 패키지 파일(`.rasset`)이다. 없어졌으면 빼고 새 파일이면 더한다(Refresh와 같다).
    Span<const StringView> files;
    // 다시 검색할 하위 트리다(빈 문자열은 Content 전체). 그 이름 자신과 그 아래의 항목·진단을 지금
    // 파일 상태로 바꾼다(없어진 것은 뺀다). 이름이 디렉터리가 아니면 그 아래는 비어 있고, 이름이
    // 패키지 파일이면 그 파일을 읽는다.
    Span<const StringView> subtrees;
    // 비어 있지 않으면 files와 같은 길이다. 참인 파일은 쓰는 중으로 보이면(패키지를 읽지 못해 항목
    // 없이 CorruptPackage이거나 열기·읽기가 Busy) 그 파일의 항목·진단을 바꾸지 않고 deferred에 그
    // 위치(files 첨자 — 같은 이름이 여럿이면 모두)를 붙인다. 같은 이름 중 하나라도 거짓이면 미루지
    // 않는다. 하위 트리가 덮는 파일은 미루지 않는다.
    Span<const bool> mayDefer;
    Array<usize>* deferred = nullptr;
    // 이름 바꾸기다: from과 to 이름 자신과 그 아래의 항목·진단을 빼고, 지금 from에 있는 것(파일이면
    // 그 파일, 디렉터리면 그 아래 — 하위 트리 검색과 같은 규칙)을 to 아래 이름으로 읽어 더한다.
    // 이름 규칙은 같고, from과 to가 같은 키가 아니면 서로의 아래일 수 없다(InvalidArgument).
    // 대소문자만 다른 이름(같은 키)도 받는다.
    Span<const AssetIndexMove> moves;
    // moves의 to가 있는 마운트다. None이면 mount와 같다. 다르면 마운트를 넘는 이동이고(4.8절 7)
    // from과 to는 서로 다른 Content라 겹치지 않는다.
    AssetMount moveMount = AssetMount::None;
    // 뺄 이름이다: 그 이름 자신과 그 아래의 항목·진단을 읽지 않고 뺀다(삭제 — 지우기 전에 준비하고
    // 지운 뒤 확정한다, 7.1절 17 A2e3). 이름 규칙은 moves와 같다.
    Span<const StringView> removed;
    // 이름 정규화 파일 시스템인지다(참이면 이름 대조를 NFC로 한다 — macOS 이벤트 이름이 열거
    // 이름과 다른 정규형이어도 같은 파일로 본다).
    bool normalizesNames = FileSystemNormalizesNames;
    // 위 이름들의 마운트다(4.7절 — 감시는 마운트 루트마다 연다. 다른 마운트의 항목·진단은 그대로
    // 둔다).
    AssetMount mount = AssetMount::Game;
};

// 색인 게시 준비다(AssetIndex::PrepareRefresh가 채우고 CommitRefresh가 쓴다 — 7.1절 34). 새 항목과
// 진단, 고칠 자리를 모두 할당해 두고 지금 색인의 내용은 바꾸지 않는다. 준비와 확정 사이에 그 색인을
// 바꾸면 안 된다(확정이 색인 변경 세대로 단언한다). 복사·이동하지 않는다(가리키는 자리를 지킨다).
class AssetIndexRefresh {
public:
    ROCKS_ASSETDATABASE_API explicit AssetIndexRefresh(Allocator& allocator) noexcept;
    ROCKS_ASSETDATABASE_API ~AssetIndexRefresh();

    AssetIndexRefresh(const AssetIndexRefresh&) = delete;
    AssetIndexRefresh& operator=(const AssetIndexRefresh&) = delete;

    // 준비를 마쳐 확정할 수 있는지다.
    bool IsReady() const noexcept {
        return ready_;
    }

private:
    friend class AssetIndex;

    // 준비 전 상태로 비운다.
    void Reset() noexcept;

    // 다시 읽은 파일의 항목과 그 파일의 진단이다.
    Array<AssetIndexEntry> added_;
    Array<AssetIndexDiagnostic> fileDiagnostics_;
    UniquePtr<asset_index_detail::IndexPublishPlan> publish_;
    // 검색이 찾은 폴더와 확정할 폴더 테이블(비교 키 순)다. hasFolders_가 거짓이면 확정이 폴더
    // 테이블을 그대로 둔다(한 파일 Refresh).
    Array<AssetIndexFolder> foundFolders_;
    Array<AssetIndexFolder> folders_;
    bool hasFolders_ = false;
    // 준비한 색인과 그때의 변경 세대다. 확정은 둘 다 단언한다(CopyTo 복사본은 Revision이 같으므로
    // 세대만으로는 다른 색인을 가려내지 못한다).
    const AssetIndex* index_ = nullptr;
    uint64 revision_ = 0;
    bool ready_ = false;
};

class ROCKS_ASSETDATABASE_API AssetIndex {
public:
    // scheduler가 있으면 검색(Rebuild·RefreshPaths의 하위 트리)의 파일 읽기를 그 worker와 나눠
    // 한다(7.1절 16 A2d2 — 결과는 직렬과 같다). 그때 allocator·검색에 넘기는 FileSystem·layout의
    // allocator는 여러 스레드의 동시 호출을 받아야 한다(SystemAllocator·PhysicalFileSystem은
    // 받는다). scheduler는 색인보다 오래 살고, 색인을 그 scheduler의 worker 안에서 갱신하면 읽기는
    // 호출 스레드 혼자 한다(ParallelFor 규칙).
    AssetIndex(Allocator& allocator, const ProjectLayout& layout,
               WorkerScheduler* scheduler = nullptr) noexcept;

    AssetIndex(const AssetIndex&) = delete;
    AssetIndex& operator=(const AssetIndex&) = delete;

    // 레이아웃의 마운트마다 Content 아래를 처음부터 다시 검색한다(4.7절 4 — 링크는 따라가지
    // 않는다). `.rasset`(대소문자 무시)만 읽고 `*.tmp`와 그 밖의 파일(장치 등 일반 파일이 아닌 것
    // 포함)은 무시한다. 파일 하나의 실패는 진단으로 남기고 그 파일을 빼고 계속한다: 이름 규칙 위반
    // InvalidPath, 패키지 판정은 그 코드, 열거 뒤 사라진 파일 MissingFile, 그 밖의 열기·읽기 IO
    // 실패는 코드 None과 그 오류다. 없는 디렉터리(Content가 없거나 검색 중 지워진 하위 디렉터리)는
    // 비어 있는 것으로 본다. 오류(색인은 비운다): 디렉터리 열거 실패(Content가 파일이면 WrongType
    // 대응 오류)는 그 파일 오류, 할당 실패.
    //
    // 색인 읽기는 TypeRegistry를 쓰지 않는다(options.types를 비운다 — 색인은 형식 판정만 하고
    // 타입 축은 열기가 판정한다, 7.1절 16). cache가 있으면 파일마다 범위 읽기 지문
    // (ReadPackageFingerprint)이 캐시의 같은 이름·같은 지문 항목과 같을 때 그 항목을 쓴다(크기·
    // 시각은 지금 값). 지문 읽기가 실패하면 부분 읽기가 진단을 만든다. 캐시 재사용의 민감도는 섹션
    // CRC32 수준이다 — 점검(Verify 명령)은 캐시 없이 부른다.
    Result<void> Rebuild(platform::FileSystem& files, const PackageReadOptions& options,
                         const AssetIndexCache* cache = nullptr) noexcept;

    // mount 하나만 Rebuild처럼 다시 검색하고 다른 마운트의 항목·진단은 그대로 둔다(4.7절 4 —
    // 마운트별 감시의 시작). 같은 id·경로 진단은 바뀐 무리에서 다시 정한다. 오류: mount가
    // 레이아웃에 없으면 InvalidArgument, 그 Content의 열거 실패, 할당 실패 — 모두 색인 그대로다.
    Result<void> RebuildMount(platform::FileSystem& files, const PackageReadOptions& options,
                              AssetMount mount, const AssetIndexCache* cache = nullptr) noexcept;

    // absolutePath의 패키지 파일을 mount의 fileName에 있는 것처럼 읽어 항목 하나를 out에 만든다.
    // 색인은 바꾸지 않고, 같은 id·경로도 보지 않는다. Content 밖의 사본(편집기의 저장하지 않은
    // 편집본)이 어떤 타입이고 무엇에 기대는지 알 때 쓴다.
    //
    // 사용 예:
    //   AssetIndexEntry entry(allocator);
    //   if (index.ReadFileEntry(files, AssetMount::Game, "Hero.rasset", copyPath, options, entry))
    //   {
    //       ... entry.dependencies ...
    //   }
    //
    // 오류: fileName이나 mount가 Refresh의 규칙에 맞지 않거나 absolutePath가 비었으면
    // InvalidArgument, 파일이 없거나 일반 파일이 아니면 NotFound, 읽을 수 없는 패키지면 그 오류,
    // 할당 실패. 실패하면 out은 그대로다.
    Result<void> ReadFileEntry(platform::FileSystem& files, AssetMount mount, StringView fileName,
                               StringView absolutePath, const PackageReadOptions& options,
                               AssetIndexEntry& out) const noexcept;

    // mount Content 상대 이름 fileName(구분자 '/', `.rasset` 확장자 — 색인 항목의 fileName과 같은
    // 철자) 한 파일만 다시 읽는다(저장 뒤 — 7.1절 15 A2c2b). 그 파일의 항목·진단을
    // 바꾸고(없어졌으면 빼고, 새 파일이면 더한다) 같은 id·경로 진단과 표시는 바뀐 무리에서 다시
    // 정한다. 파일 IO·판정 실패는 Rebuild처럼 진단이다(링크·일반 파일이 아닌 것은 색인하지 않는다).
    // 오류: fileName이 `.rasset`이 아니거나 비었거나 mount가 레이아웃에 없으면 InvalidArgument,
    // 할당 실패 — 둘 다 색인 그대로다(PrepareRefresh + CommitRefresh).
    Result<void> Refresh(platform::FileSystem& files, AssetMount mount, StringView fileName,
                         const PackageReadOptions& options) noexcept;

    // Refresh를 두 단계로 한다: PrepareRefresh는 fileName 한 파일을 다시 읽어(readPath가 비지
    // 않으면 그 경로의 내용을 fileName 이름으로 — 저장이 교체 전에 임시 파일을 대상 이름으로
    // 색인한다) 새 색인을 모두 준비하고 지금 색인을 바꾸지 않는다. 오류는 Refresh와 같고(할당
    // 실패도 색인 그대로), 실패한 plan은 준비되지 않는다. CommitRefresh는 할당 없이
    // 확정한다(실패하지 않는다). 준비와 확정 사이에 이 색인을 바꾸면(Rebuild·다른 확정) 안 되고,
    // 준비되지 않은 plan의 확정은 계약 위반이다(단언).
    Result<void> PrepareRefresh(platform::FileSystem& files, AssetMount mount, StringView fileName,
                                StringView readPath, const PackageReadOptions& options,
                                AssetIndexRefresh& plan) noexcept;
    void CommitRefresh(AssetIndexRefresh& plan) noexcept;

    // paths의 파일·하위 트리를 다시 읽어 그 이름들의 항목·진단을 지금 상태로 바꾸고 같은 id·경로
    // 진단과 표시는 바뀐 무리에서 다시 정한다(7.1절 16 A2d3 — 감시 갱신이 쓴다). 다시 읽기는
    // Rebuild와 같은 규칙이고(캐시는 쓰지 않는다) 하위 트리의 열거 실패는 진단이다 — 단 빈 하위
    // 트리(Content 전체)의 열거 실패는 Rebuild처럼 오류다. 오류: 이름 규칙 위반·mayDefer 길이
    // 불일치·mayDefer가 있는데 deferred가 없으면 InvalidArgument, Content 열거 실패, 할당 실패 —
    // 모두 색인 그대로다(deferred는 붙인 것이 남을 수 있다). 두 단계(PrepareRefreshPaths +
    // CommitRefresh)로도 할 수 있다(규칙은 PrepareRefresh와 같다).
    Result<void> RefreshPaths(platform::FileSystem& files, const AssetIndexRefreshPaths& paths,
                              const PackageReadOptions& options) noexcept;
    Result<void> PrepareRefreshPaths(platform::FileSystem& files,
                                     const AssetIndexRefreshPaths& paths,
                                     const PackageReadOptions& options,
                                     AssetIndexRefresh& plan) noexcept;

    // mount의 감시 루트(Content)가 사라졌다: 그 마운트 항목·진단을 모두 빼고 RootLost 진단(이름은
    // 빈 문자열 — Content 자신, 원본 오류 NotFound, 그 마운트) 하나를 더한다(7.1절 16 A2d3·4.7절 4
    // — 파일이 진실이다, 열린 패키지는 그대로, 다른 마운트는 그대로). 오류: 할당 실패(색인 그대로).
    Result<void> MarkRootLost(AssetMount mount) noexcept;

    // 색인의 모든 것을 할당하는 allocator다.
    Allocator& GetAllocator() const noexcept {
        return *allocator_;
    }

    // 색인이 쓰는 배치다.
    const ProjectLayout& Layout() const noexcept {
        return *layout_;
    }

    // 게시 세대다(Docs/Design/RocksStrata 22장 STD45 — 화면이 "바뀌었으면 다시 모으기"에 쓴다).
    // 0은 아직 게시가 없음이고, 항목·진단·폴더를 바꾸는 확정(Rebuild·RebuildMount·Refresh·
    // RefreshPaths·CommitRefresh·MarkRootLost)마다, AddFolder·RemoveFolder마다, 그리고 Rebuild가
    // 색인을 비울 때(실패해 빈 채 남아도) 오른다. 파일을 다시 읽으면 내용이 같아도 바꾼 것이다.
    // 아무것도 더하거나 빼지 않은 확정과 실패한 준비는 올리지 않는다. 같은지 비교에만 쓴다.
    //
    // 사용 예:
    //   if (index.Revision() != seen) { seen = index.Revision(); Rebuild list; }
    uint64 Revision() const noexcept {
        return revision_;
    }

    // 항목 수와 index번째 항목(경로 키 → 파일 이름 순)이다.
    usize Count() const noexcept {
        return tables_.ByPath().Size();
    }

    const AssetIndexEntry& At(usize index) const noexcept {
        return *tables_.ByPath()[index];
    }

    // 모든 마운트의 폴더 수와 index번째 폴더다(마운트 → 비교 키 순 — 7.1절 25).
    usize FolderCount() const noexcept {
        return folders_.Size();
    }

    const AssetIndexFolder& FolderAt(usize index) const noexcept {
        return folders_[index];
    }

    // 마지막 Rebuild의 진단(파일 이름 → 코드 순)이다.
    Span<const AssetIndexDiagnostic> Diagnostics() const noexcept {
        return diagnostics_.View();
    }

    // diagnostic(Diagnostics의 것)이 색인에 들지 못한 파일의 것인지다. id나 경로가 겹친 파일은
    // 저마다 항목이 있어 거짓이다. 읽지 못한 파일의 id를 다른 파일이 쓰고 있을 수 있어 파일
    // 이름까지 본다. 모든 파일을 읽었는지 알아야 할 때 쓴다(없는 에셋이 정말 없는지).
    //
    // 사용 예:
    //   for (const AssetIndexDiagnostic& diagnostic : index.Diagnostics()) {
    //       if (index.IsOfUnreadFile(diagnostic)) { ... 없다고 단정하지 않는다 ... }
    //   }
    bool IsOfUnreadFile(const AssetIndexDiagnostic& diagnostic) const noexcept;

    // 오류: 없으면 NotFound, 같은 id·경로가 둘 이상이면 AlreadyExists(어느 쪽인지 정할 수 없다).
    // FindById는 디스크 항목이 없으면 파생 에셋의 가상 항목도 준다. 그 포인터는 DerivedRevision이
    // 바뀌면 무효다. 경로·목록·태그·참조자 조회에는 가상 항목이 나오지 않는다.
    Result<const AssetIndexEntry*> FindById(AssetId id) const noexcept;
    Result<const AssetIndexEntry*> FindByPath(const LogicalPath& path) const noexcept;
    // 참조 기록(ImportRecord owner ≠ 자신)의 owner가 owner인 항목을 경로 순으로 out에 붙인다
    // (Docs/Design/AssetSystem 7.1절 19 A2f3d — 재임포트의 고아 출력 입양). owner 순 테이블의 이진
    // 검색이라 O(log N + 찾은 수)다. 같은 id 둘인 항목도 그대로 준다(호출자가 거른다). 오류: 할당
    // 실패(out은 그대로).
    Result<void> FindByOwner(AssetId owner, Array<const AssetIndexEntry*>& out) const noexcept;

    // declarer 패키지가 저장 태그로 선언한 파생 에셋이다(Docs/Design/AssetSystem 24.4절 —
    // ResolveDerivedAssets가 만든다). 없으면 비어 있다. 다음 SetDerivedAssets까지 유효하다.
    Span<const DerivedAssetEdge> DerivedAssetsOf(AssetId declarer) const noexcept;

    // 가상 항목의 레시피다. id가 가상 항목이 아니면 nullptr이다. 다음 SetDerivedAssets까지
    // 유효하다.
    const DerivedAssetRecipe* FindDerivedRecipe(AssetId id) const noexcept;

    // 가상 항목의 수다(Count에 들지 않는다).
    usize DerivedCount() const noexcept {
        return derivedEntries_.Size();
    }

    // 가상 항목과 선언 간선의 세대다. 바뀔 때만 오르고 Revision과 따로 센다. 같은지 비교에만 쓴다.
    uint64 DerivedRevision() const noexcept {
        return derivedRevision_;
    }

    // 가상 항목(id 순), 그 레시피(같은 순서), 선언 간선(declarer 순)을 바꾼다. 지금과 같으면
    // 아무것도 하지 않는다. 배열은 GetAllocator()로 만든 것이다. ResolveDerivedAssets만 부른다.
    void SetDerivedAssets(Array<AssetIndexEntry>&& entries, Array<DerivedAssetRecipe>&& recipes,
                          Array<DerivedAssetEdge>&& edges) noexcept;

    // 가상 항목 하나를 넣는다. 그 id의 가상 항목이 없어야 한다. AddDerivedAsset만 부른다. 오류:
    // 할당 실패(색인은 그대로다).
    Result<void> InsertDerivedAsset(AssetIndexEntry&& entry, DerivedAssetRecipe&& recipe) noexcept;

    // 저장하지 않은 레시피의 가상 항목을 뺀다. 패키지가 선언한 것과 없는 것은 그대로 둔다. 할당하지
    // 않는다.
    void RemoveUnsavedDerivedAsset(AssetId id) noexcept;

    // 가상 항목과 선언 간선, 그 세대만 out에 복사한다. CopyTo로 만든 복사본에서 Revision은 같고
    // DerivedRevision만 다를 때 쓴다. 오류: 할당 실패(out은 그대로다).
    Result<void> CopyDerivedTo(AssetIndex& out) const noexcept;

    // id 패키지 파일 전체의 SHA-256이다(쿠킹 cookKey의 콘텐츠 해시 — 10.2절 결정 5, A4b). 파일을
    // Stat해 크기·수정 시각이 저장된 값과 같으면 저장된 해시, 아니면 64 KiB씩 흘려 읽어 계산하고
    // 그 Stat 값과 함께 둔다(바뀐 파일만 다시 해시). 읽기 전후 Stat이 다르면 Busy(해시하는 동안
    // 바뀜). 오류: 없음 NotFound, 같은 id 둘 이상 AlreadyExists, 파일 IO 오류(FileErrorCode),
    // 할당 실패. 색인 소유 스레드 전용이다.
    //
    // 사용 예:
    //   auto hash = index.ContentDigest(files, asset);
    //   if (hash) { writer.WriteDigest(hash.Value()); }
    Result<ContentHash> ContentDigest(platform::FileSystem& files, AssetId id) noexcept;

    // 이 색인 전체를 out에 깊게 복사한다(Docs/Design/AssetSystem 22.4.2절 4 AS5f1 — 에디터 소스
    // 준비 스레드의 색인 스냅숏). 항목(내용 해시 캐시 포함)·조회 테이블·진단·폴더·Revision이 같아져
    // 복사본의 모든 조회가 원본과 같은 답을 낸다. 복사본은 out의 allocator를 쓰고, 복사 뒤 원본을
    // 바꿔도 복사본은 그대로다. out은 같은 ProjectLayout 객체로 만든 색인이다(scheduler는 out
    // 것을 그대로 둔다). 새 배열에 모두 만든 뒤 바꿔 끼우므로 실패하면 out은 그대로다.
    // out이 이 색인이면 아무것도 하지 않는다. 성공하면 out에서 얻은 항목·폴더·진단 포인터(조회
    // 결과)는 모두 무효이고, out에서 준비한 게시 plan(PrepareRefresh 등)도 확정할 수 없다(단언).
    // out의 Revision은 이 색인의 값이 되므로 out을 Revision 비교로 관찰하던 쪽은 값이 우연히 같으면
    // 바뀜을 놓친다(스냅숏 전용으로 쓴다). 오류: out의 layout이 다르면 InvalidArgument, 할당
    // 실패. 이 색인과 out의 소유 스레드에서 부른다(두 색인 모두 그 동안 다른 스레드가 쓰지 않는다).
    //
    // 사용 예:
    //   AssetIndex snapshot(allocator, index.Layout());
    //   if (index.Revision() != snapshot.Revision()) {
    //       if (auto copied = index.CopyTo(snapshot); !copied) { ... }   // snapshot은 옛 판 그대로
    //   }
    Result<void> CopyTo(AssetIndex& out) const noexcept;

    // from(보통 이 색인의 CopyTo 복사본)이 ContentDigest로 계산한 내용 해시를 ids의 항목에 옮긴다
    // (22.4.2절 4 — 스냅숏이 계산한 해시를 셸 색인에 돌려준다). id마다 두 색인 모두 하나뿐인 항목이
    // 있고, from 항목에 해시가 있고, 두 항목의 마운트·파일 이름·크기·수정 시각이 같을 때만 옮긴다
    // (해시는 그것을 계산할 때의 크기·수정 시각과 함께 옮기므로 ContentDigest의 다시 해시 판정이
    // 그대로 맞다). 받는 항목에 이미 해시가 있어도 덮어쓴다(다른 시각의 해시였다면 다음
    // ContentDigest가 한 번 더 해시할 뿐 값은 맞다). 조건이 맞지 않는 id는 건너뛴다. 할당하지 않고
    // Revision을 바꾸지 않는다. 이
    // 색인의 소유 스레드에서 부르고, 그 동안 from을 다른 스레드가 쓰지 않는다.
    //
    // 사용 예:
    //   index.AdoptContentHashes(snapshot, cookedIds.View());
    void AdoptContentHashes(const AssetIndex& from, Span<const AssetId> ids) noexcept;

    // copy 항목이 original의 미리보기 사본임을 적는다(22.10절 EPS20 — 원천의 스냅숏에만 쓴다).
    // 아무도 가리키지 않는 사본의 용도를 원본의 참조자에서 얻게 한다. use는 그 사본을 어떻게
    // 보이는가다(use.shownOn은 색인에 없어도 된다). 그 항목을 다시 읽으면 둘 다 지워진다. 할당하지
    // 않고 Revision을 바꾸지 않는다.
    //
    // 사용 예:
    //   (void)snapshot.Refresh(files, mount, fileName, options);
    //   if (auto marked = snapshot.MarkCopy(preview, material, use); !marked) { ... }
    //
    // 오류: original이 null이거나 copy와 같음 InvalidArgument, copy 항목이 없거나 둘 이상이면
    // FindById의 오류.
    Result<void> MarkCopy(AssetId copy, AssetId original, const AssetCopyUse& use = {}) noexcept;

    // directory(마운트 "/Game"·"/Engine" 또는 논리 경로) 아래 항목을 out에 붙인다(경로 키 순).
    // 빈 directory는 모든 마운트다(4.7절 4). recursive가 거짓이면 바로 아래만이다(빈 directory는
    // 늘 재귀다). 오류: directory가 마운트도 논리 경로도 아니면 InvalidArgument, 할당 실패.
    Result<void> ListUnder(StringView directory, bool recursive,
                           Array<const AssetIndexEntry*>& out) const noexcept;

    // mount의 폴더를 비교 키 순으로 out에 붙인다(7.1절 25 A2j — 빈 폴더 포함, 마운트 뿌리 제외).
    // 포인터는 다음 게시·AddFolder·RemoveFolder까지만 쓴다(RemoveFolder는 원소를 당긴다 — 여럿을
    // 차례로 지우려면 경로를 먼저 복사해 둔다). 오류: 할당 실패.
    //
    // 사용 예:
    //   Array<const AssetIndexFolder*> folders(allocator);
    //   if (index.Folders(AssetMount::Game, folders)) { for (auto* f : folders) { f->path; } }
    Result<void> Folders(AssetMount mount, Array<const AssetIndexFolder*>& out) const noexcept;

    // 논리 경로 폴더 path("/Game/Props/New")를 디스크에 만들고(없는 부모 포함) 그것과 조상을
    // 기록한다(7.1절 25 — UE AddPath). Revision이 오른다. 오류: 경로 규칙 위반·마운트뿐·배치에
    // 없는 마운트 InvalidArgument, 그 이름(같은 비교 키)의 폴더 기록이나 디스크 디렉터리·파일이
    // 이미 있음 AlreadyExists, 디렉터리 만들기 실패는 그 파일 오류(이미 만든 부모는 남고 기록하지
    // 않는다 — 감시 갱신이 맞춘다), 할당 실패. 준비한 게시(PrepareRefresh*)와 그 확정 사이에
    // 부르지 않는다.
    Result<void> AddFolder(platform::FileSystem& files, StringView path) noexcept;

    // 빈 폴더 path("/Game/Props/Old") 하나를 디스크와 기록에서 지운다(RocksStrata 36장 36.3절 11 —
    // UE DeleteFolders의 빈 폴더 지우기). 디스크에 이미 없으면 기록만 뺀다. Revision이 오른다.
    // 오류: 경로 규칙 위반·마운트뿐·배치에 없는 마운트 InvalidArgument, 그 폴더 기록이 없음
    // NotFound, 그 아래 항목·폴더 기록이나 에셋이 아닌 파일이 있음 AlreadyExists(기록은 남는다),
    // 그 밖의 디렉터리 지우기 실패는 그 파일 오류, 할당 실패. 하위 폴더는 부르는 쪽이 깊은 것부터
    // 먼저 지운다. 준비한 게시와 그 확정 사이에 부르지 않는다. removedPath가 있으면 지운 기록의
    // 논리 경로(디스크 이름 그대로 — path가 대소문자만 달라도)를 받는다(되돌리기가 그 이름으로
    // 다시 만든다). 디스크 이름도 기록의 이름을 쓴다.
    //
    // 사용 예:
    //   if (auto removed = index.RemoveFolder(files, "/Game/Props/Old"); !removed) { /* 알림 */ }
    Result<void> RemoveFolder(platform::FileSystem& files, StringView path,
                              String* removedPath = nullptr) noexcept;

    // 대표 타입이 type인 항목을 붙인다. types가 있으면 등록된 타입의 파생도 포함한다(등록되지 않은
    // 타입은 정확 일치만 — 7.1절 11). 오류: type이 0이면 InvalidArgument, 할당 실패, TypeRegistry
    // 판정의 그 밖의 오류(종료 뒤 ShuttingDown 등).
    Result<void> ListByType(TypeId type, TypeRegistry* types,
                            Array<const AssetIndexEntry*>& out) const noexcept;

    // 태그 (key, value)를 가진 항목을 붙인다(목록 값은 원소마다 — 같은 키 항목 하나라도 맞으면).
    Result<void> FindByTag(StringView key, StringView value,
                           Array<const AssetIndexEntry*>& out) const noexcept;

    // id 패키지가 의존하는 항목(종류 묶음 kinds)을 붙인다(저장 순서). 오류: FindById와 같다, 할당
    // 실패.
    Result<void> Dependencies(AssetId id, uint32 kinds,
                              Array<const PackageDependencyEntry*>& out) const noexcept;

    // from 마운트의 패키지가 에셋 target을 참조해도 되는지다(ProjectLayout::CanReference — 참조
    // 방향, Docs/Design/AssetSystem 4.8절 5). 색인에 없는 target은 참이다(빠진 의존은
    // MissingDependency가 맡는다). 같은 id 파일이 여럿이면 모두 볼 수 있을 때만 참이다.
    bool CanReference(AssetMount from, AssetId target) const noexcept;
    // id를 kinds 종류로 참조하는 항목을 붙인다(경로 키 순). id가 색인에 없어도 된다(누락 대상의
    // 참조자 찾기). 오류: 할당 실패.
    Result<void> Referencers(AssetId id, uint32 kinds,
                             Array<const AssetIndexEntry*>& out) const noexcept;

    // 고아 출력 항목을 경로 키 순으로 out에 붙인다(7.1절 17 A2e4 — OrphanReason이 OwnerMissing·
    // OwnerNotImporter·NotListed인 것, Undetermined는 뺀다). 항목 포인터는 색인이 바뀌기 전까지
    // 유효하다. 오류: 할당 실패.
    Result<void> Orphans(Array<const AssetIndexEntry*>& out) const noexcept;
    // entry(이 색인의 항목)의 고아 사유다(참조 기록이 아니면 None). owner 항목(같은 id 둘 이상이면
    // 그 모두) 가운데 하나라도 entry를 적으면 None이다. 그 밖에 읽지 못한 기록·패키지가 있어
    // owner를 확정할 수 없으면 Undetermined, owner가 없으면 OwnerMissing, 소유 기록이 하나라도
    // 있으면 NotListed, 없으면 OwnerNotImporter다. 할당하지 않는다(진단을 한 번 훑는다 — 여러
    // 항목은 Orphans가 테이블을 한 번 만든다).
    AssetOrphanReason OrphanReason(const AssetIndexEntry& entry) const noexcept;

    // 의존 대조 진단을 out에 붙인다(7.1절 13·14): 색인에 없는 Hard·Soft 의존 MissingDependency.
    // types가 있으면 Hard 의존의 대상 대표 타입이 expectedType도 그 파생도 아닐 때 TypeMismatch다
    // (로드와 같은 판정 — 미등록 타입·클래스 아닌 id도 TypeMismatch). types가 없으면 파생 여부를 알
    // 수 없어 형식은 대조하지 않는다. 오류: 할당 실패, TypeRegistry 판정의 그 밖의 오류
    // (ShuttingDown 등). 고아 출력마다 OrphanedOutput(경고 — relatedAsset = owner, detail =
    // AssetOrphanReason)도 붙인다(7.1절 17 A2e4).
    Result<void> Verify(TypeRegistry* types, Array<AssetIndexDiagnostic>& out) const noexcept;

private:
    // 고아 판정의 진단 사실이다(Orphans·Verify가 한 번 만든다): 진단에 나온 id(정렬),
    // ImportRecord를 읽지 못한 id(정렬), id를 모르는 진단이 있는지, 소유 기록이 적은 (소유자,
    // 출력)의 짝(정렬 — 출력이 많은 소유자의 목록을 항목마다 훑지 않게 한다).
    struct OwnedOutput {
        AssetId owner{};
        AssetId output{};
    };
    struct OrphanFacts {
        explicit OrphanFacts(Allocator& allocator) noexcept
            : seen(allocator), unreadableRecords(allocator), owned(allocator) {
        }

        Array<AssetId> seen;
        Array<AssetId> unreadableRecords;
        Array<OwnedOutput> owned;
        bool unidentified = false;
    };
    static bool IsOwnedBefore(const OwnedOutput& left, const OwnedOutput& right) noexcept;
    Result<void> MakeOrphanFacts(OrphanFacts& facts) const noexcept;
    // facts가 null이면 진단을 직접 훑는다.
    AssetOrphanReason OrphanReasonWith(const AssetIndexEntry& entry,
                                       const OrphanFacts* facts) const noexcept;

    // 아래 다섯은 mount Content 기준이다(4.7절). ScanTree·RereadFile이 더한 항목·진단에 mount를
    // 찍는다(안쪽 함수는 경로만 만든다).
    Result<void> IndexFile(platform::FileSystem& files, const PackageReadOptions& editor,
                           AssetMount mount, String&& relative, StringView readPath,
                           int64 modifiedTicks, Array<AssetIndexEntry>& found,
                           Array<AssetIndexDiagnostic>& diagnostics) const noexcept;
    // cache의 같은 지문 항목으로 relative를 색인한다(found에 더하면 true, 캐시를 쓸 수 없으면
    // false — 호출자가 IndexFile로 읽는다).
    Result<bool> IndexCached(platform::FileSystem& files, const AssetIndexCache& cache,
                             AssetMount mount, const String& relative, int64 modifiedTicks,
                             Array<AssetIndexEntry>& found) const noexcept;
    // 걷기가 모은 패키지 후보다(Content 상대 이름과 열거한 수정 시각).
    struct ScanCandidate {
        explicit ScanCandidate(Allocator& allocator) noexcept
            : relative(allocator), readPath(allocator) {
        }

        String relative;
        // 이름 바꾸기면 내용을 읽을 경로(Content의 지금 이름)다 — 비면 Content/relative.
        String readPath;
        int64 modifiedTicks = 0;
    };

    // 후보 하나의 읽기 결과 칸이다(항목 0·1개와 그 파일 진단).
    struct ScanSlot {
        explicit ScanSlot(Allocator& allocator) noexcept
            : found(allocator), diagnostics(allocator) {
        }

        Array<AssetIndexEntry> found;
        Array<AssetIndexDiagnostic> diagnostics;
    };

    // start(Content 상대 — 빈 문자열은 Content)부터 깊이 우선으로 걸어 found·diagnostics에 더한다
    // (Rebuild·RefreshPaths 공용). Content 자신의 열거 실패만 오류다.
    // renameTo가 비지 않으면 start 아래 이름을 renameMount의 renameTo 아래 이름으로 색인한다(내용은
    // 지금 이름에서 읽는다 — 이동 전 준비, 캐시는 쓰지 않는다). 비면 renameMount는 mount다.
    // 걷는 디렉터리(start 자신이 디렉터리면 그것도, Content 자신은 빼고)를 folders에 더한다(7.1절
    // 25 — 이름 규칙을 어긴 것은 빼고, 이름 바꾸기면 바꾼 이름이다).
    Result<void> ScanTree(platform::FileSystem& files, const PackageReadOptions& editor,
                          const AssetIndexCache* cache, AssetMount mount, StringView start,
                          AssetMount renameMount, StringView renameTo,
                          Array<AssetIndexEntry>& found, Array<AssetIndexDiagnostic>& diagnostics,
                          Array<AssetIndexFolder>& folders) const noexcept;
    Result<void> ScanTreeIn(platform::FileSystem& files, const PackageReadOptions& editor,
                            const AssetIndexCache* cache, AssetMount mount, StringView start,
                            AssetMount renameMount, StringView renameTo,
                            Array<AssetIndexEntry>& found, Array<AssetIndexDiagnostic>& diagnostics,
                            Array<AssetIndexFolder>& folders) const noexcept;
    // Content 상대 디렉터리 이름 relative를 폴더로 folders에 더한다(이름 규칙 위반은 더하지
    // 않는다). 오류: 할당 실패.
    Result<void> RecordFolder(AssetMount mount, StringView relative,
                              Array<AssetIndexFolder>& folders) const noexcept;
    // 파일 이름 fileName("A/B/Name.rasset")의 조상 디렉터리("A", "A/B")를 폴더로 더한다.
    Result<void> RecordAncestorFolders(AssetMount mount, StringView fileName,
                                       Array<AssetIndexFolder>& folders) const noexcept;
    // 남길 폴더(kept)와 찾은 폴더(found)를 복사해 확정할 폴더 테이블을 준비한다(마운트 → 비교 키
    // 순, 같은 키는 앞의 것 하나). 오류: 할당 실패.
    Result<void> PlanFolders(Span<const AssetIndexFolder* const> kept,
                             Span<const AssetIndexFolder> found,
                             AssetIndexRefresh& plan) const noexcept;
    // 후보를 읽어(캐시 재사용 또는 부분 읽기 — scheduler가 있으면 병렬) 후보 순서대로 더한다.
    Result<void> ReadCandidates(platform::FileSystem& files, const PackageReadOptions& editor,
                                const AssetIndexCache* cache, AssetMount mount,
                                Array<ScanCandidate>& candidates, Array<AssetIndexEntry>& found,
                                Array<AssetIndexDiagnostic>& diagnostics) const noexcept;
    // fileName 한 파일을 Stat해 다시 읽는다(Refresh·RefreshPaths 공용 — 없어졌으면 아무것도 더하지
    // 않는다).
    Result<void> RereadFile(platform::FileSystem& files, const PackageReadOptions& editor,
                            AssetMount mount, StringView fileName, StringView readPath,
                            Array<AssetIndexEntry>& found,
                            Array<AssetIndexDiagnostic>& diagnostics) const noexcept;
    Result<void> RereadFileIn(platform::FileSystem& files, const PackageReadOptions& editor,
                              AssetMount mount, StringView fileName, StringView readPath,
                              Array<AssetIndexEntry>& found,
                              Array<AssetIndexDiagnostic>& diagnostics) const noexcept;
    // id의 가상 항목이다(없으면 nullptr).
    const AssetIndexEntry* FindDerived(AssetId id) const noexcept;
    // name(mount의 Content 상대 이름) 자신이거나 그 아래일 수 있는 항목을 out에 붙인다. 비교 키로
    // 찾으므로 대소문자만 다른 이름도 나온다. 부르는 쪽이 파일 이름으로 다시 거른다. 빈 이름은
    // 마운트 전체다. 오류: 할당 실패.
    Result<void> CollectNamed(AssetMount mount, StringView name,
                              Array<AssetIndexEntry*>& out) const noexcept;
    // 이 마운트와 비교 키의 폴더 기록이 있는지다.
    bool HasFolder(const AssetIndexFolder& folder) const noexcept;
    // 마운트 → 비교 키 순인 folders_에서 (mount, key)보다 앞이 아닌 첫 자리다.
    usize FolderLowerBound(AssetMount mount, StringView key) const noexcept;
    // CollectNamed의 폴더 쪽이다: name 자신과 그 아래의 폴더 기록을 out에 붙인다.
    Result<void> CollectNamedFolders(AssetMount mount, StringView name,
                                     Array<const AssetIndexFolder*>& out) const noexcept;
    // dropped(folders_의 것 — 정렬된다)를 빼고 plan.foundFolders_를 더한 것이 지금과 다를 때만
    // 폴더 테이블을 준비한다.
    Result<void> PlanFolderChanges(Array<const AssetIndexFolder*>& dropped,
                                   AssetIndexRefresh& plan) const noexcept;
    // 게시를 준비한다(할당은 모두 여기서). removed는 뺄 항목, added는 더할 항목, dropped는 뺄
    // 진단의 표시(diagnostics_와 같은 첨자), found는 더할 진단이다. 같은 id·경로 진단은 바뀐
    // 항목의 무리에서 다시 정하므로 부르는 쪽이 넣지 않는다. added와 found는 확정할 때까지 산다.
    Result<void> PlanPublish(Array<AssetIndexEntry*>& removed, Array<AssetIndexEntry>& added,
                             Array<uint8>& dropped, Array<AssetIndexDiagnostic>& found,
                             AssetIndexRefresh& plan) noexcept;
    // mount의 항목과 진단을 모두 빼고 added와 found로 바꾼다(RebuildMount·MarkRootLost).
    Result<void> ReplaceMount(AssetMount mount, Array<AssetIndexEntry>& added,
                              Array<AssetIndexDiagnostic>& found,
                              Span<const AssetIndexFolder> folders) noexcept;
    // 준비한 게시를 할당 없이 확정한다.
    void CommitPublish(AssetIndexRefresh& plan) noexcept;

    Allocator* allocator_;
    const ProjectLayout* layout_;
    WorkerScheduler* scheduler_;
    AssetIndexTables tables_;
    Array<AssetIndexDiagnostic> diagnostics_;
    // 폴더 테이블이다(마운트 → 비교 키 순 — 7.1절 25).
    Array<AssetIndexFolder> folders_;
    // 게시마다 오르는 세대다(AssetIndexRefresh 대조).
    uint64 revision_ = 0;
    // 파생 에셋의 가상 항목(id 순)과 그 레시피(같은 순서), 선언 간선(declarer 순)이다. 디스크의
    // 사실이 아니므로 tables_·의존·색인 캐시와 섞지 않는다.
    Array<AssetIndexEntry> derivedEntries_;
    Array<DerivedAssetRecipe> derivedRecipes_;
    Array<DerivedAssetEdge> derivedEdges_;
    uint64 derivedRevision_ = 0;
};

// 진단 한 줄 `<진단 코드>: <마운트 폴더>Content/<파일>: <설명>\n`을 line에 붙인다. 마운트 폴더는
// 색인의 배치 layout이 준다(ProjectLayout::MountLabel — `/Game`은 비어 있다). (13절 명령 출력 —
// asset-index-verify, 영어). 코드 None(파일 IO 실패)은 코드 자리에 원본 오류 이름(ErrorCodeName)을
// 쓴다. 설명: InvalidPath는 LogicalPathError 이름, 같은 id·경로는 상대 파일, 의존 진단은 대상
// AssetId, 패키지 판정은 칸·위치·원본 오류다(헤더 id가 있으면 끝에 ` asset <AssetId>` — 옛 판
// 파일도, 7.1절 22 A2g). 이름은 진단의 표시 이름 그대로 쓴다. 오류: line의
// 할당 실패(그때 line에 붙인 일부가 남을 수 있다).
//   StringBuilder<512> line(allocator);
//   if (auto appended = AppendAssetIndexDiagnosticLine(line, layout, diagnostic); !appended) { ...
//   }
ROCKS_ASSETDATABASE_API Result<void>
AppendAssetIndexDiagnosticLine(StringBuilderBase& line, const ProjectLayout& layout,
                               const AssetIndexDiagnostic& diagnostic) noexcept;

// 경고 진단인지다(OrphanedOutput — 명령의 종료 코드는 경고 아닌 진단만 본다, 13절).
ROCKS_ASSETDATABASE_API bool
AssetIndexDiagnosticIsWarning(const AssetIndexDiagnostic& diagnostic) noexcept;

} // namespace rocks
