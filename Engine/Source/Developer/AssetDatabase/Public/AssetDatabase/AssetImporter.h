#pragma once

#include <AssetDatabase/AssetSourceRoots.h>
#include <AssetDatabase/ImportRecord.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/BulkData.h>
#include <AssetRuntime/PackageWriter.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Guid.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>

// 임포터 인터페이스와 표다(Docs/Design/AssetSystem 7.1절 18 — A2f1a; UE UFactory·
// FReimportHandler 대응). 임포터는 원본 byte와 옵션 값에서 출력 에셋 객체를 채운다. 패키지 만들기·
// 기록·저장은 서비스가 한다(AssetService::Import — A2f1b). 모듈이 표에 등록하고 등록 해제 토큰을
// 쥔다.
namespace rocks {

class TypeRegistry;

// 원본이 하나뿐인 임포터의 역할 이름이다(ImportRecord sources[].role — AS 5.4절).
inline constexpr StringView DefaultImportSourceRole = "source";
// 기본 확장자 하나의 byte 상한과 임포터 하나의 확장자 수 상한이다.
inline constexpr usize MaxImporterExtensionBytes = 16;
inline constexpr usize MaxImporterExtensions = 32;
// 임포터 하나의 고정 역할·접두 역할 개수 상한이다.
inline constexpr usize MaxImporterRoles = 256;
// 임포터가 따로 정하지 않은 원본 수 상한이다(AssetImporterInfo::maxSources).
inline constexpr usize DefaultImporterSources = 256;
// 하나씩 읽는 임포터(readsSourcesOnDemand)가 정할 수 있는 파일 하나의 byte 상한이다.
inline constexpr uint64 MaxImportOnDemandSourceBytes = uint64{16} << 30;
// 번호를 찾지 않는 임포터의 원본 번호(AssetImportSource::number)다.
inline constexpr int32 NoImportSourceNumber = -1;
// 파일 이름 끝 번호의 자릿수 상한(앞의 0 제외)이고, 번호로 만든 역할의 자릿수다.
inline constexpr usize ImportNumberDigits = 9;
// 임포트 실행 하나(구성원 하나, 그리고 묶음 전체의 서로 다른 대상 합)가 EditAsset으로 고칠 수
// 있는 다른 에셋 수 상한이다(7.1절 20 A2f4).
inline constexpr usize MaxImportEditedAssets = 64;
// 임포트 하나가 만들 수 있는 독립 에셋(AssetImportContext::CreateCompanion) 수 상한이다.
inline constexpr usize MaxImporterCompanions = 8;

// 명령 예약 이름이다(13절 — 옵션 필드 이름이 될 수 없다, 대소문자 무시). asset-id·output-asset-id는
// id 지정 임포트(7.1절 22 A2g)다.
inline constexpr StringView ImportReservedNames[] = {
    "source",      "importer",    "project",  "wait",           "unset",      "erase",
    "force",       "help",        "cube",     "array",          "cube-array", "volume",
    "cube-layout", "volume-tile", "asset-id", "output-asset-id"};

// 임포터의 고정 정보다(Info()가 돌려주는 값은 등록부터 해제까지 바뀌지 않는다).
struct AssetImporterInfo {
    // 기록·재임포트가 임포터를 찾는 id(ImportRecord importerId)다. null이 아니다.
    Guid id{};
    // `--importer=<이름>`과 기록 importerName이다: 1–MaxImporterNameBytes byte의 `[A-Za-z0-9_]`.
    StringView name{};
    // 기록 importerVersion이다(재임포트가 기록보다 낮으면 거부, 높으면 ImporterOutdated 상태).
    uint32 version = 0;
    // 주 출력 타입(추상 아닌 등록 에셋 클래스)이다. 설정 대입의 대상이다.
    TypeId outputType{};
    // 이 임포터가 기본이 되는 원본 확장자(점 없음, 1–MaxImporterExtensionBytes byte의
    // `[a-z0-9]`)다. 비면 `--importer=`나 다른 임포터의 미리 보기 답
    // (AssetImportInspection::importer)으로만 고른다.
    Span<const StringView> extensions{};
    // 기본 임포터는 아니지만 읽을 수 있는 원본 확장자다(Docs/Design/AssetSystem 7.1절 32 A2q).
    // 규칙과 수의 상한은 extensions와 같고 extensions와 겹치지 않는다(아니면 등록 InvalidArgument).
    // 다른 임포터의 확장자와는 겹쳐도 된다. outputType 에셋에 넣을 파일을 고르는 대화상자만 쓴다.
    Span<const StringView> readableExtensions{};
    // 빈 채로 만든(임포트 기록이 없는) outputType 에셋을 이 임포터가 채울 수 있는지다(7.1절 32 —
    // AssetService::Reimport·ReimportOpen이 새 원본으로 처음 임포트한다). 그때도
    // AssetImportContext::IsReimport()가 참이므로 사용자가 고친 설정을 남긴다. 고정 역할이 정확히
    // 하나여야 하고(아니면 등록 InvalidArgument) outputType마다 임포터 하나다(둘째는
    // AlreadyExists).
    bool fillsExistingAsset = false;
    // 원본 역할 목록(ImportRecord 역할 규칙, 유일)이다. 비면 원본 하나 DefaultImportSourceRole.
    // 고정 역할은 임포트마다 정확히 한 번씩이다.
    Span<const StringView> roles{};
    // 가변 원본 역할 접두(예 `blob:` — Docs/Design/AssetSystem 7.1절 19 A2f3b UXR9)다. 고정 역할
    // 밖의 역할은 이 중 하나로 시작하고 접두 뒤가 비지 않아야 한다(여럿 가능 — 원본 수·합 상한 안).
    // 접두는 역할 문자 1–MaxImportRoleBytes byte이고, 고정 역할이 접두로 시작하거나 한 접두가 다른
    // 접두의 앞부분이면 등록 InvalidArgument다. 비면 가변 원본 없음.
    Span<const StringView> rolePrefixes{};
    // 가변 원본만 받는지다(Docs/Design/AssetSystem 7.1절 18 — A5h 보강, 텍스처 slice처럼 모든
    // 원본이 같은 종류인 임포터). 참이면 고정 역할이 없다(기본 DefaultImportSourceRole도 없음):
    // roles가 비고 rolePrefixes가 하나 이상이어야 하고(아니면 등록 InvalidArgument), 임포트 원본은
    // 접두 역할 하나 이상이다(0개는 InvalidImportOption). 재임포트의 역할 없는 원본 하나
    // (`--source=`)는 받지 않는다(InvalidImportOption).
    bool variableSourcesOnly = false;
    // 태그 키 접두다(Docs/Design/AssetSystem 7.1절 21 A2f5 — AddTag 키는 `<tagPrefix>.`로
    // 시작한다). 비면 name이다. 여러 임포터가 같은 접두를 쓸 수 있다(한 기능 묶음 — Unreal 교환
    // 임포터들이 `UnrealExchange`). 규칙은 name과 같다(1–MaxImporterNameBytes byte의
    // `[A-Za-z0-9_]`, `Bundle` 금지 — 어기면 등록 InvalidArgument).
    StringView tagPrefix{};
    // 옵션 struct(등록 ROCKS_STRUCT)다. 0이면 옵션 없음. 필드 이름은 outputType의 노출 속성
    // 이름·ImportReservedNames와 겹칠 수 없다(대소문자 무시 — 옵션과 설정을 첫 이름으로 나눈다).
    TypeId optionsType{};
    // 서비스가 임포트를 판정할 때 Inspect를 부르는지다(Docs/Design/MeshEditor 10.12절 3). 고정
    // 역할이 정확히 하나여야 한다(아니면 등록 InvalidArgument).
    bool inspectsSource = false;
    // 주 원본과 이름이 같고 끝 번호만 다른 파일을 서비스가 찾아 Inspect에 주는지다
    // (AssetImportInspection::numberedFiles — Docs/Design/AssetSystem 7.1절 28 A2m 1항).
    // inspectsSource가 참이어야 한다(아니면 등록 InvalidArgument).
    bool findsNumberedFiles = false;
    // 원본을 하나씩 읽는지다(7.1절 28 A2m 3항). 참이면 AssetImportSource::bytes가 비고 임포터가
    // AssetImportContext::ReadSource로 읽는다. 원본의 합 상한(MaxImportTotalSourceBytes)이 없고,
    // 모든 원본을 한 번은 읽어야 한다. Inspect도 주 원본의 byte를 받지 않는다.
    bool readsSourcesOnDemand = false;
    // 이어지는 번호의 파일들을 에셋 하나로 묶는 짝 임포터의 이름이다(Docs/Design/AssetSystem 7.1절
    // 29). 임포트 창이 "Import Sequence" 확인란으로 둘을 오간다. optionsType이 같아야 짝이 된다.
    // 비면 짝이 없다. findsNumberedFiles가 참이어야 한다(아니면 등록 InvalidArgument).
    StringView sequenceImporter{};
    // 가져오기 전에 고를 것을 답하는지다(PreviewOptions — 참이면 에디터가 임포트 창을 띄운다).
    // optionsType이 있어야 한다(아니면 등록 InvalidArgument).
    bool previewsOptions = false;
    // Import가 AssetImportContext::ReportProgress로 진행을 알리고 취소를 받는지다. 에디터는 파일이
    // 하나여도 취소 단추를 보인다(UE UFactory::CanImportBeCanceled).
    bool reportsProgress = false;
    // 원본 수 상한이다(1–MaxImportSources, 고정 역할 수 이상 — 아니면 등록 InvalidArgument).
    usize maxSources = DefaultImporterSources;
    // 원본 하나의 byte 상한이다(1 이상). MaxImportSourceBytes보다 크게(MaxImportOnDemandSourceBytes
    // 까지) 정하려면 readsSourcesOnDemand가 참이어야 한다(아니면 등록 InvalidArgument).
    uint64 maxSourceBytes = MaxImportSourceBytes;
};

// 임포트 원본 하나다(문맥이 준다 — 수명은 Import 호출 동안). path는 표시용 OS 경로다.
struct AssetImportSource {
    StringView role{};
    StringView path{};
    // 원본의 byte다. 하나씩 읽는 임포터(readsSourcesOnDemand)에는 비어 있다.
    Span<const uint8> bytes{};
    // 번호를 찾는 임포터(findsNumberedFiles)의 주 원본과 AddNumberedFile로 더한 원본의 파일 번호다.
    // 그 밖은 NoImportSourceNumber다. 임포터는 파일 이름을 다시 해석하지 않는다.
    int32 number = NoImportSourceNumber;
};

// 주 원본과 이름이 같고 끝 번호만 다른 파일 하나다(주 원본도 하나다).
struct AssetImportNumberedFile {
    explicit AssetImportNumberedFile(Allocator& allocator) noexcept : path(allocator) {
    }

    AssetImportNumberedFile(AssetImportNumberedFile&&) noexcept = default;
    AssetImportNumberedFile& operator=(AssetImportNumberedFile&&) noexcept = default;

    int32 number = 0;
    // 주 원본은 받은 경로 그대로, 그 밖은 주 원본 폴더 아래의 경로다.
    String path;
};

// 주 원본이 가리키는 다른 원본 하나다(AssetImportInspection::AddSource).
struct AssetImportFoundSource {
    explicit AssetImportFoundSource(Allocator& allocator) noexcept
        : role(allocator), path(allocator) {
    }

    AssetImportFoundSource(AssetImportFoundSource&&) noexcept = default;
    AssetImportFoundSource& operator=(AssetImportFoundSource&&) noexcept = default;

    // rolePrefixes로 시작하는 역할이다.
    String role;
    // 주 원본 폴더 기준 상대 경로 또는 절대 OS 경로다.
    String path;
    // 거짓이면 파일이 없어도 그 역할 없이 임포트한다(MissingSourceIgnored 경고).
    bool required = true;
    // AddNumberedFile로 더한 원본의 파일 번호다(그 밖은 NoImportSourceNumber).
    int32 number = NoImportSourceNumber;
};

// 원본 미리 보기의 답이다(AssetImporter::Inspect — Docs/Design/MeshEditor 10.12절 3). 서비스가
// numberedFiles·canChooseImporter를 채우고 나머지는 비운 채로 준다.
struct ROCKS_ASSETDATABASE_API AssetImportInspection {
    explicit AssetImportInspection(Allocator& allocator) noexcept
        : numberedFiles(allocator), sources(allocator) {
    }

    // 함께 읽을 원본 하나를 더한다. 같은 역할을 두 번 더하면 Inspect가 끝난 뒤 서비스가
    // InvalidSource / InvalidArgument로 실패한다. 오류: 할당 실패.
    Result<void> AddSource(StringView role, StringView path, bool required) noexcept;

    // numberedFiles의 파일 하나를 꼭 있어야 하는 원본으로 더한다. 역할은 rolePrefix 뒤에 번호를
    // 0으로 채운 아홉 자리로 적는다(`frame:000000012`) — 접두 역할은 byte 순이므로 임포터가 받는
    // 순서가 번호 순이고, 파일 이름의 자릿수가 바뀌어도 재임포트가 같은 역할로 맞춘다. 오류: 할당
    // 실패.
    //
    // 사용 예(주 원본 말고 모두):
    //   for (const AssetImportNumberedFile& file : out.numberedFiles) {
    //       if (file.number != source.number) { out.AddNumberedFile("frame:", file); }
    //   }
    Result<void> AddNumberedFile(StringView rolePrefix,
                                 const AssetImportNumberedFile& file) noexcept;

    // 주 원본의 번호를 품는 빈틈없는 구간의 파일들이다(번호 순, 주 원본 포함). findsNumberedFiles인
    // 임포터에만 채운다. 이름에 번호가 없으면 주 원본 하나(번호 0)다.
    Array<AssetImportNumberedFile> numberedFiles;
    // importer로 다른 임포터를 고를 수 있는지다(확장자로 고른 새 임포트만). 거짓이면 다른 임포터
    // 몫의 원본을 더하지 않는다.
    bool canChooseImporter = false;

    // 확장자로 고른 임포터 대신 이 원본을 맡을 임포터 이름이다(비면 그대로). 등록 동안 바뀌지 않는
    // 문자열이어야 한다. 이름으로 고른 임포터와 재임포트는 이 값을 쓰지 않는다.
    StringView importer{};
    Array<AssetImportFoundSource> sources;
};

// 임포트 창의 내용이다(AssetDatabase/AssetImportPreview.h).
struct AssetImportOptionPreview;

// 독립 에셋의 이름이 이미 찼을 때다(AssetImportContext::CreateCompanion).
enum class AssetImportCompanionName : uint8 {
    // 다음 빈 이름으로 만든다(`_Font`, `_Font1`, …).
    Unique,
    // 만들지 않는다.
    SkipExisting,
};

// 임포터가 받는 문맥이다(서비스가 구현한다 — AssetService::Import·Reimport). 소유 스레드에서
// Import 호출 동안만 쓴다.
class AssetImportContext {
public:
    // 원본들이다(고정 역할 roles 순 → 접두 역할 byte 순 — 원본 하나면 역할
    // DefaultImportSourceRole).
    virtual Span<const AssetImportSource> Sources() const noexcept = 0;
    // Sources()[index]의 byte다. 하나씩 읽는 임포터(Info().readsSourcesOnDemand)는 이것으로만
    // 읽는다: 부를 때마다 파일을 읽고 다음 ReadSource나 Import 끝까지 하나만 쥔다. 그 밖의
    // 임포터에는 Sources()[index].bytes를 준다. 오류(진단은 서비스가 실패에 쓴다): 범위 밖
    // InvalidArgument, 파일 없음 NotFound(MissingSource), 상한 초과 CapacityExceeded, 읽기
    // 오류(InvalidSource), 앞서 읽은 것과 내용이 다름 Busy(InvalidSource), 할당 실패.
    //
    // 사용 예:
    //   for (usize index = 0; index < context.Sources().Size(); ++index) {
    //       auto bytes = context.ReadSource(index);
    //       if (!bytes) { return Result<void>::Failure(bytes.Error()); }
    //       ...
    //   }
    virtual Result<Span<const uint8>> ReadSource(usize index) noexcept {
        const Span<const AssetImportSource> sources = Sources();
        return index < sources.Size()
                   ? Result<Span<const uint8>>::Success(sources[index].bytes)
                   : Result<Span<const uint8>>::Failure(ErrorCode::InvalidArgument);
    }
    // 오래 걸리는 임포터의 진행(total 가운데 done)을 알리고 취소를 확인한다. 지금 스레드에 진행
    // 작업이 바인딩되어 있을 때만 하는 일이 있다(Docs/Design/ProgressReporting — ProgressBinding).
    // total은 한 임포트 동안 같고 done은 줄지 않으며 total 이하다. Import를 부른 스레드에서만
    // 부른다. 오류: 규칙 위반 InvalidArgument,
    // 사용자가 취소했으면 Cancelled(그대로 돌려주고 끝낸다 — 서비스가 출력을 버린다).
    virtual Result<void> ReportProgress(uint64 done, uint64 total) noexcept {
        return done <= total ? Result<void>::Success()
                             : Result<void>::Failure(ErrorCode::InvalidArgument);
    }
    // 옵션 struct 값(optionsType의 C++ 값 — 읽기 전용)이다. 옵션이 없으면 null.
    virtual const void* Options() const noexcept = 0;
    // 재임포트인지다(출력이 기존 에셋 — 제자리 갱신).
    virtual bool IsReimport() const noexcept = 0;
    // 출력 객체의 Registry와 접근 문맥이다(필드 대입 — Pointer·SetReference).
    virtual ObjectRegistry& Registry() noexcept = 0;
    virtual const ObjectAccessContext& Access() const noexcept = 0;

    // key 출력의 대표 에셋이다(빈 key = 주 출력, 그 밖은 `<path>_<key>`). 새 임포트는 새 패키지
    // (저장하지 않은 — 끝에 서비스가 저장한다), 재임포트는 기록의 같은 key 출력을 연 것이다. 같은
    // key를 두 번 부르면 InvalidArgument다. 오류(진단은 서비스가 실패에 쓴다): key 규칙
    // (ImportRecord outputKey — 1–MaxImportOutputKeyBytes byte의 `[A-Za-z0-9_]`, 주 출력은 빈 key)·
    // 개수 MaxImporterOutputs·type(추상 아닌 에셋 클래스, 주 출력은 Info().outputType) 위반
    // InvalidArgument, 경로 규칙 InvalidPath / InvalidArgument, 점유(색인·디스크·저장하지 않은 새
    // 패키지·별칭) DuplicatePath / AlreadyExists, 패키지 만들기·열기의 오류, 할당 실패.
    virtual Result<ObjectHandle> Output(StringView key, TypeId type) noexcept = 0;
    // 새 임포트와 함께 처음 한 번 만드는 독립 에셋이다(Docs/Design/Font 14.3절 — 글꼴 파일의 Font).
    // 경로는 `<주 출력 경로><suffix>`이고, 이름이 길면 주 출력 이름 쪽을 줄인다. Output과 달리
    // 임포트 기록에 묶이지 않는다: 새로 만들기로 만든 에셋과 같아서 재임포트가 건드리지 않고, 주
    // 출력과 따로 지우고 고친다. 주 출력 뒤에 저장하므로 주 출력을 Hard로 가리켜도 된다. bulk는
    // 더할 수 없다(AddBulk는 Output이 준 것만 받는다).
    //
    // 돌려주는 것은 대표 에셋이다. naming이 SkipExisting이고 이름이 찼으면 null이다(만들지 않고
    // 성공). 오류: 재임포트·주 출력을 받기 전·suffix 규칙(Output의 key와 같다)·개수
    // MaxImporterCompanions·type(추상 아닌 에셋 클래스) 위반 InvalidArgument, 모르는 type NotFound,
    // 경로에 붙일 자리가 없음 InvalidPath / InvalidArgument, 빈 이름을 찾지 못함 DuplicatePath /
    // AlreadyExists, 할당 실패, 지원하지 않는 문맥(기본 구현) Unsupported.
    //
    // 사용 예:
    //   if (!context.IsReimport()) {
    //       auto font = context.CreateCompanion("_Font", GeneratedType<Font>::Id(),
    //                                           AssetImportCompanionName::Unique);
    //       if (!font) { return Result<void>::Failure(font.Error()); }
    //       …font.Value()가 주 출력을 가리키게 채운다…
    //   }
    virtual Result<ObjectHandle> CreateCompanion(StringView suffix, TypeId type,
                                                 AssetImportCompanionName naming) noexcept {
        (void)suffix;
        (void)type;
        (void)naming;
        return Result<ObjectHandle>::Failure(ErrorCode::Unsupported);
    }
    // output(Output이 준 대표 에셋)의 패키지에 저장하지 않은 bulk를 더한다(BulkDataRef 필드에
    // 넣는다). 오류: Output이 주지 않은 객체 InvalidArgument, 그 출력에 더한 합이 패키지 파일 상한
    // (AssetServiceConfig::importBulkBytes)을 넘음 CapacityExceeded, 저장하지 않은 bulk의 임시 파일
    // 쓰기 오류, 할당 실패.
    virtual Result<BulkDataRef> AddBulk(ObjectHandle output, Array<uint8>&& raw) noexcept = 0;
    // output이 이번 임포트 전부터 있던 에셋인지다(보존 규칙의 기준 — Docs/Design/MeshEditor 10장
    // MXD19). 재임포트에서도 이번에 처음 생긴 출력은 거짓이라 새 임포트 기본값을 받는다. 기본
    // 구현은 출력마다 구분하지 않는 문맥의 답(IsReimport)이다.
    //
    // 사용 예:
    //   if (context.IsExistingOutput(output)) { /* 사용자가 바꾼 설정을 둔다 */ }
    virtual bool IsExistingOutput(ObjectHandle output) const noexcept {
        (void)output;
        return IsReimport();
    }
    // output 패키지의 지금 bulk를 읽는 곳이다(남길 원본을 고쳐 다시 쓸 때 — 필드의 BulkDataRef로
    // 읽는다). 수명은 Import 호출 동안이다. 오류: Output이 주지 않은 객체 InvalidArgument, 읽기를
    // 지원하지 않는 문맥(기본 구현) Unsupported.
    virtual Result<PackageBulkSource*> OutputBulk(ObjectHandle output) noexcept {
        (void)output;
        return Result<PackageBulkSource*>::Failure(ErrorCode::Unsupported);
    }
    // 경고 하나를 남긴다(AssetDiagnosticIsWarning인 코드만 — 아니면 InvalidArgument). asset은 주
    // 출력, detail은 임포터가 정한다. 오류: 할당 실패.
    virtual Result<void> Warn(AssetDiagnosticCode code, uint64 detail = 0) noexcept = 0;
    // 실패 진단을 남기고 Failure(error)를 돌려준다(임포터가 `return context.Fail(…)`로 쓴다 —
    // 서비스 실패의 진단이 된다).
    virtual Result<void> Fail(AssetDiagnosticCode code, ErrorCode error,
                              uint64 detail = 0) noexcept = 0;
    // 주 출력 기록에 임포터 태그 한 쌍을 더한다(Docs/Design/AssetSystem 7.1절 19 A2f3a UXR8 —
    // 저장이 패키지 Tags로 낸다, 색인 항목 태그에 나온다). key는 `<Info().tagPrefix>.`(비면
    // `<Info().name>.`)으로 시작한다(IsValidImportTag — 7.1절 21 A2f5). 같은 쌍은 한 번만 남는다.
    // 이번 기록에는 이번에 더한 것만 남는다(재임포트도 — 옛 값은 PreviousTags로 읽어 다시 더한다).
    // 오류: 규칙 위반·MaxImportTags 초과 InvalidArgument, 할당 실패.
    virtual Result<void> AddTag(StringView key, StringView value) noexcept = 0;
    // 재임포트면 옛 소유 기록의 태그((key, value) byte 순), 새 임포트는 빈 목록이다. 수명은 Import
    // 호출 동안이다.
    virtual Span<const ImportTag> PreviousTags() const noexcept = 0;
    // 다른 에셋 id의 대표 객체를 연다(Docs/Design/AssetSystem 7.1절 19 A2f3c UXR10 — 출력에서 Hard
    // 참조로 건다: SetReference, 저장이 import·Hard 의존을 쓴다). 찾는 순서는 이번 실행의 묶음
    // 구성원 주 출력(A2f3d — 색인에 없어도 된다) → 색인에 고유하게 있는 에셋이다(이번 실행의
    // 출력은 아직 저장 전이라 색인에 없다). 읽기 전용 패키지도 연다. 연 패키지는 임포트가
    // 끝나면(성공·실패 모두) 닫힌다(이미 열려 있던 것은 그대로). 대상 타입은 임포터가 확인한다.
    // 오류: 이 임포트의 자기 출력(Output으로 받는다) InvalidArgument, 색인에 없음 NotFound(진단
    // MissingDependency, related = id), 같은 id 둘 AlreadyExists(진단 DuplicateAssetId), 열기 오류,
    // 할당 실패. 열린 채 재임포트(AssetService::ReimportOpen)는 열린 패키지를 색인보다 먼저
    // 보고(아직 저장하지 않은 것도 준다), 연 패키지를 닫지 않는다.
    virtual Result<ObjectHandle> OpenAsset(AssetId asset) noexcept = 0;
    // 이번 실행의 출력·묶음 구성원이 아닌 기존 에셋을 고칠 대상으로 열어 대표 객체를 준다
    // (Docs/Design/AssetSystem 7.1절 20 A2f4 — 스킨 메시 임포트가 스켈레톤에 본을 더할 때, UE
    // MergeAllBonesToBoneTree). 임포터는 Registry().ResolveForWrite로 고치고, 임포트가 성공하면
    // 그 패키지를 출력과 같은 저장 단계에서 저장한다(새 파일 뒤·기존 출력 앞). 참조는 걸지 않는다
    // (필요하면 같은 id로 OpenAsset — 같은 객체). 같은 id를 다시 부르면 같은 객체다. 고친 에셋의
    // ImportRecord는 바뀌지 않는다. 임포트가 실패하면 고친 값은 저장되지 않는다(이번 실행이 연
    // 패키지는 버리고, 전부터 열려 있던 패키지는 dirty로 남는다).
    //
    // 열린 채 재임포트(AssetService::ReimportOpen)에서는 저장하지 않고 열린 채 dirty로 둔다. 아직
    // 저장하지 않은 새 패키지와 저장하지 않은 편집이 있는 패키지도 준다(Busy가 없다). 대신 지금
    // 저장할 수 없는 패키지(EditorPackageSet::CheckWritable)와 옛 값을 기록하지 못한 패키지를
    // 거부한다. 이 거부를 무시해도 재임포트는 실패한다.
    //
    // 사용 예(스켈레톤에 모자란 본 더하기):
    //   auto skeleton = context.EditAsset(skeletonId);
    //   if (!skeleton) { return Result<void>::Failure(skeleton.Error()); }
    //   auto writable = context.Registry().ResolveForWrite<Skeleton>(context.Access(),
    //                                                              skeleton.Value());
    //
    // 오류: 자기 출력·묶음 구성원의 출력(주 출력·재임포트 기록 출력) InvalidArgument, 색인에 없음
    // NotFound(진단 MissingDependency, related = id), 같은 id 둘 AlreadyExists(DuplicateAssetId),
    // 이번 실행 전부터 열려 있고 저장하지 않은 편집이 있음 Busy, 읽기 전용 패키지
    // Unsupported(NewerVersion), 미해결 import가 있음 InvalidArgument(MissingDependency, related =
    // 첫 대상), 대상 수가 MaxImportEditedAssets를 넘음 CapacityExceeded, 열기 오류, 할당 실패.
    virtual Result<ObjectHandle> EditAsset(AssetId asset) noexcept = 0;
    // 묶음 임포트(Docs/Design/AssetSystem 7.1절 19 A2f3d UXR11 — AssetService::ImportGroup)의
    // 구성원 수(단일 Import·Reimport는 1)·이 구성원 번호·index번 구성원 주 출력 id(범위 밖은
    // null)다. 모든 구성원의 주 출력은 임포터 호출 전에 있으므로 다른 구성원은
    // OpenAsset(MemberAsset(i))로 열어 Hard로 건다(순환 가능 — 자기 번호는 OpenAsset이
    // InvalidArgument).
    virtual usize GroupSize() const noexcept = 0;
    virtual usize GroupIndex() const noexcept = 0;
    virtual AssetId MemberAsset(usize index) const noexcept = 0;

protected:
    ~AssetImportContext() = default;
};

// 임포터다. IO를 하지 않고(원본 byte는 문맥이 준다) 결정적이어야 한다(같은 원본·옵션 → 같은 출력).
// 임포트가 정하는 필드는 매번 모두 쓴다(재임포트는 제자리 갱신이라 쓰지 않은 옛 값이 남는다).
// 실패는 그 오류를 돌려주고 출력은 버려진다(기존 에셋 보존).
class AssetImporter {
public:
    virtual ~AssetImporter() = default;

    virtual const AssetImporterInfo& Info() const noexcept = 0;
    virtual Result<void> Import(AssetImportContext& context) noexcept = 0;
    // 임포트 전에 주 원본(고정 역할)을 보고 맡을 임포터와 함께 읽을 원본을 답한다(Info()의
    // inspectsSource가 참일 때만 불린다). 기본 구현은 아무것도 답하지 않는다. 지원하지 않는 형식은
    // Unsupported, 읽지 못하는 원본은 CorruptData다. source.bytes는 하나씩 읽는 임포터에는 비어
    // 있다(파일 이름과 numberedFiles로 답한다).
    //
    // 사용 예(메시 파일이 텍스처를 가리킨다):
    //   Result<void> Inspect(const AssetImportSource& source,
    //                        AssetImportInspection& out) noexcept override {
    //       if (HasSkin(source.bytes)) { out.importer = "my_skeletal_mesh"; }
    //       return out.AddSource("image:0", "Textures/Wood.png", false);
    //   }
    virtual Result<void> Inspect(const AssetImportSource& source,
                                 AssetImportInspection& out) noexcept {
        (void)source;
        (void)out;
        return Result<void>::Success();
    }

    // 임포트 창의 내용을 원본 하나(byte 포함)로 채운다(Info()의 previewsOptions가 참일 때만 불린다
    // — Docs/Design/AssetSystem 7.1절 29). 처음 값은 옵션 없이 가져올 때와 같은 결과를 내야 한다.
    // 오류: 이 파일에 고를 것이 없음 NotFound(이어지는 번호의 다음 파일로 다시 부른다), 지원하지
    // 않는 형식 Unsupported, 손상 CorruptData, 할당 실패. 까닭은 임포터가 로그에 적는다.
    //
    // 사용 예(칸 하나):
    //   AssetImportChoiceList layers(allocator);  // 후보를 채운다
    //   out.choiceLists.TryPushBack(Move(layers));
    //   out.groups.TryPushBack(AssetImportOptionGroup{Loc("My.Source", "Source"), 0, 1});
    //   return out.AddRow("layer", Loc("My.Layer", "Layer"), 0, 0, true);
    virtual Result<void> PreviewOptions(const AssetImportSource& source,
                                        AssetImportOptionPreview& out) noexcept {
        (void)source;
        (void)out;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 임포트 창의 머리 줄이다(무엇을 가져오는지 — "Import OpenVDB animation"). 확인란으로 짝
    // 임포터를 고르면 창은 그 임포터의 것을 보인다. 기본은 빈 글이다.
    virtual Text OptionsHeading() const noexcept {
        return {};
    }
};

// 파일 하나를 무엇으로 가져올지다(AssetService::PreviewImport — Docs/Design/AssetSystem 7.1절 29).
struct AssetImportPreview {
    explicit AssetImportPreview(Allocator& allocator) noexcept : numberedFiles(allocator) {
    }

    AssetImportPreview(AssetImportPreview&&) noexcept = default;
    AssetImportPreview& operator=(AssetImportPreview&&) noexcept = default;

    // 이름 없이 임포트하면 맡을 임포터다.
    AssetImporter* importer = nullptr;
    // 하나로 가져오는 임포터와 이어지는 번호의 파일들을 묶는 임포터다. 짝이 없으면 둘 다 null이다.
    AssetImporter* single = nullptr;
    AssetImporter* sequence = nullptr;
    // 이어지는 번호의 파일들이다(번호 순, 원본 포함). 번호를 찾지 않는 임포터면 비어 있다.
    Array<AssetImportNumberedFile> numberedFiles;
    // 파일 이름에서 확장자와 끝 번호를 뗀 줄기다. 물은 경로를 가리킨다.
    StringView numberedStem{};
};

class AssetImporterTable;

// 등록 해제 토큰이다(소멸하면 해제 — 이동만 된다). 표보다 먼저 사라져야 한다.
class ROCKS_ASSETDATABASE_API AssetImporterRegistration {
public:
    AssetImporterRegistration() noexcept = default;
    AssetImporterRegistration(AssetImporterRegistration&& other) noexcept;
    AssetImporterRegistration& operator=(AssetImporterRegistration&& other) noexcept;
    AssetImporterRegistration(const AssetImporterRegistration&) = delete;
    AssetImporterRegistration& operator=(const AssetImporterRegistration&) = delete;
    ~AssetImporterRegistration();

    void Release() noexcept;

    bool IsActive() const noexcept {
        return table_ != nullptr;
    }

private:
    friend class AssetImporterTable;

    AssetImporterTable* table_ = nullptr;
    AssetImporter* importer_ = nullptr;
};

// 등록 임포터 표다. 소유 스레드에서만 쓴다.
class ROCKS_ASSETDATABASE_API AssetImporterTable {
public:
    AssetImporterTable(Allocator& allocator, TypeRegistry& types) noexcept;
    // 이름만 찾는 테이블이다(끈 플러그인의 임포터 목록 — DisabledPluginImporters). Register가 주
    // 출력·옵션 타입을 보지 않으므로 그 타입이 등록돼 있지 않아도 되고, OutputType·OptionsType은
    // 늘 null이다. 가져오기에 쓰지 않는다.
    explicit AssetImporterTable(Allocator& allocator) noexcept;

    AssetImporterTable(const AssetImporterTable&) = delete;
    AssetImporterTable& operator=(const AssetImporterTable&) = delete;

    // importer를 등록한다(importer는 토큰보다 오래 살아야 한다). 확인: Info 규칙(위), 같은 id·같은
    // 이름(대소문자 무시)·같은 기본 확장자가 이미 있으면 AlreadyExists(확장자마다 기본 하나 —
    // 결정적, UE ImportPriority 경합 대신). 같은 outputType을 채우는 임포터(fillsExistingAsset)가
    // 이미 있어도 AlreadyExists다. 오류: 규칙 위반 InvalidArgument(옵션 필드 이름 충돌
    // 포함), outputType·optionsType 조회 오류(없으면 NotFound, 종류·추상이 맞지 않으면
    // InvalidArgument), AlreadyExists, 할당 실패.
    //
    // 사용 예(모듈 시작):
    //   auto registered = table.Register(textureImporter);
    //   if (!registered) { return registered.Error(); }
    //   registration_ = rocks::Move(registered.Value());
    Result<AssetImporterRegistration> Register(AssetImporter& importer) noexcept;

    // id·이름(대소문자 무시)·기본 확장자(점 없음, ASCII 대소문자 무시)로 찾는다. 없으면 null.
    AssetImporter* FindById(Guid id) const noexcept;
    AssetImporter* FindByName(StringView name) const noexcept;
    AssetImporter* FindByExtension(StringView extension) const noexcept;
    // 기록 없는 outputType 에셋을 채우는 임포터(fillsExistingAsset)다. 타입이 정확히 같아야
    // 한다(파생은 보지 않는다). 없으면 null.
    //
    // 사용 예:
    //   if (AssetImporter* filler = table.FindFiller(entry.type)) { /* Import... 를 켠다 */ }
    AssetImporter* FindFiller(TypeId outputType) const noexcept;

    // 등록 importer의 주 출력·옵션 타입 lease다(등록 동안 쥔다 — 그 타입 등록이 풀리지 않는다).
    // 옵션이 없거나 등록되지 않은 importer면 null이다. 이름만 찾는 테이블은 늘 null이다.
    const TypeLease* OutputType(const AssetImporter& importer) const noexcept;
    const TypeLease* OptionsType(const AssetImporter& importer) const noexcept;

    usize Count() const noexcept {
        return importers_.Size();
    }

    // index번째 등록 임포터다(등록 순서 — 해제하면 뒤가 한 칸씩 당겨진다, Docs/Design/RocksStrata
    // 23.3절 — 파일 열기 대화상자의 형식 필터). index는 Count()보다 작아야 한다.
    //
    // 사용 예:
    //   for (usize at = 0; at < table.Count(); ++at) {
    //       const AssetImporterInfo& info = table.ImporterAt(at).Info();
    //   }
    AssetImporter& ImporterAt(usize index) const noexcept {
        return *importers_[index].importer;
    }

private:
    friend class AssetImporterRegistration;

    // 등록 하나다(타입 lease는 등록 동안 쥔다).
    struct Entry {
        AssetImporter* importer = nullptr;
        TypeLease output;
        TypeLease options;
    };

    Result<void> Validate(const AssetImporterInfo& info, Entry& entry) noexcept;
    const Entry* EntryOf(const AssetImporter& importer) const noexcept;
    void Remove(AssetImporter* importer) noexcept;

    // 이름만 찾는 테이블이면 null이다.
    TypeRegistry* types_ = nullptr;
    Array<Entry> importers_;
};

} // namespace rocks
