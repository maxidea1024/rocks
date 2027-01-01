#pragma once

#include <AssetRuntime/BulkStore.h>
#include <AssetRuntime/Package.h>
#include <AssetRuntime/PackageReader.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ClassDefaults.h>
#include <Object/TypeLease.h>
#include <ObjectSerialization/ObjectGraph.h>

namespace rocks {

class PackageImportResolver;
struct PackageInstantiateOptions;

namespace detail {

// 패키지 로드의 그래프 hook이다(Soft 참조·BulkDataRef 관찰·진단 수집). Prepare의 스레드에서 쓰이고
// RequiredMissing만 소유 스레드(CheckRequired)에서 온다 — 한 번에 한 스레드만 쓴다.
class ROCKS_ASSETRUNTIME_API PackageLoadHooks final : public FieldCodecHooks {
public:
    PackageLoadHooks(Allocator& allocator, bool cooked, bool collectPresent = false) noexcept;

    Result<void> Report(const FieldDiagnostic& diagnostic) noexcept override;
    // 파일에 있는 필드·멤버 경로를 모은다(collectPresent일 때 — 차이 형식 로드의 override 집합,
    // Docs/Design/RuntimeClassMetadata.ko.md 'A5b'. TrackPresent 뒤에도 — 로드 대조가 레코드 Soft
    // 참조의 덮임을 본다).
    Result<void> NotePresent(const PresentInfo& info) noexcept override;

    bool WantsPresent() const noexcept override {
        return collectPresent_ || trackPresent_;
    }

    // 로드 대조용 present 수집을 켠다(그래프 1단계 전 — Docs/Design/ScriptRuntime/
    // 25-EI4-Plan.ko.md 29.27절 c-D3).
    void TrackPresent() noexcept {
        trackPresent_ = true;
    }
    Result<void> CollectSoftReference(const SoftReferenceInfo& info) noexcept override;
    Span<const TypeId> ObservedStructs() noexcept override;
    Result<void> ObserveStruct(const FieldCodecFrame& frame, TypeId type, const void* nativeKey,
                               const void* value) noexcept override;

    // 수집한 Soft 참조 쓰임(에셋·EditorOnly·Required)이다.
    struct SoftUse {
        AssetId asset{};
        bool editorOnly = false;
        bool required = false;
    };

    // 관찰한 bulk ref(빈 값 제외)다.
    struct BulkUse {
        uint32 bulkId = 0;
        uint64 rawBytes = 0;
        ContentHash hash{};
    };

    Array<SoftUse> softUses;
    Array<BulkUse> bulkUses;
    // 읽기 전용으로 열어야 하는 진단(모르는 필드·더 새 버전)을 받았는지다.
    bool sawNewer = false;
    // Required 실효 값 누락 수다.
    uint32 missingRequired = 0;
    // Commit 뒤 다시 만들지 못해 버린 이벤트 바인딩 수다(EventBindingDropped — Docs/Design/
    // EventReflection.ko.md ED22).
    uint32 droppedEventBindings = 0;
    // 에디터 패키지가 미해결 레코드로 보존한 이벤트 바인딩 수다(EventBindingUnresolved — ED24).
    uint32 unresolvedEventBindings = 0;
    // null import를 가리켜 비운 참조다(collectDropped일 때 — AS 7.1절 33). 경로는
    // droppedSteps[start .. + length)다.
    struct DroppedUse {
        uint32 objectIndex = 0;
        // 0부터의 import 위치다.
        uint32 import = 0;
        uint32 start = 0;
        uint32 length = 0;
    };

    // ObjectGraphLoadOptions::droppedReference다. user는 이 hook이다.
    static Result<void> NoteDropped(const GraphDroppedReference& dropped, void* user) noexcept;

    bool collectDropped = false;
    Array<DroppedUse> droppedUses;
    Array<PathStep> droppedSteps;
    // 모은 present 경로다: i번째는 노드 위치 presentObjects[i]와 필드 ID
    // presentIds[presentStarts[i] .. + presentLengths[i]).
    Array<uint32> presentObjects;
    Array<uint32> presentStarts;
    Array<uint32> presentLengths;
    Array<Guid> presentIds;

private:
    bool cooked_ = true;
    bool collectPresent_ = false;
    bool trackPresent_ = false;
    TypeId observed_[1] = {};
};

} // namespace detail

// 로드한 패키지의 bulk 처리다(AS 7.1절 15): Decode는 Prepare가 모두 풀어 Package가 갖는다(런타임),
// Defer는 풀지 않고 호출자가 SetBulkStore로 건 저장소가 지연 읽기를 한다(에디터 — Bulk 섹션 내용은
// 읽지 않으므로 그 손상은 지연 읽기가 entry마다 발견한다).
enum class PackageBulkMode : uint8 {
    Decode,
    Defer
};

// 패키지 로드 옵션이다.
struct PackageLoadOptions {
    PackageBulkMode bulk = PackageBulkMode::Decode;
    // 기대 종류·커스텀 버전·엔진 버전이다(types는 PackageLoadState의 TypeRegistry로 채운다).
    PackageReadOptions read;
    // 압축을 푼 bulk raw byte 합의 상한이다(넘으면 CapacityExceeded — 자원 한도라 손상이 아니다).
    uint64 maxBulkRawBytes = uint64{16} * 1024 * 1024 * 1024;
    // 그래프 한도다(기본은 AS 5.1절 상한과 같다).
    ObjectGraphLimits limits;
    // 파일에 있는 필드·멤버 경로를 모을지다(편집기 패키지 집합 — override 집합,
    // RuntimeClassMetadata 'A5b'). 모은 것은 PackageLoadState::PresentCount·PresentAt.
    bool collectPresent = false;
};

// 패키지 하나의 로드 상태다(Docs/Design/AssetSystem 11.2절 단계): 소유 스레드에서 만들고 →
// Prepare(어느 스레드 — 검증·압축 해제·graph 1단계·Dependencies·Bulk 대조) →
// InstantiatePackages(소유 스레드, 한 트랜잭션 — 객체 생성·import 연결·적용·Required·id 설정) →
// 호출자 Commit.
//
// Prepare가 하는 대조(실패는 CorruptPackage / CorruptData):
// - Objects 노드의 저장 버전 = Summary 타입 표의 버전.
// - 모든 BulkDataRef(관찰)가 BulkIndex 항목과 같은 rawBytes·SHA-256을 가진다.
// - 모든 BulkIndex entry가 어떤 BulkDataRef에 쓰인다(읽기 전용 열기는 보지 않는다), 빈
//   BulkDataRef(bulkId 0)는 rawBytes·SHA-256도 0이다(AS 5.7절 14 — 이것은 Objects 손상).
// - Dependencies의 Hard·Soft·EditorOnly 항목 = 디코딩 결과(외부 참조 쓰임 + Soft 참조)를
//   writer와 같은 규칙(MergeDependencyUses)으로 합친 것. 에디터 패키지의 읽기 전용 열기는 "디코딩
//   결과 ⊆ Dependencies"만 본다(AS 5.3절). 저장 뒤에 기본값이 바뀐 타입이 있는 에디터 패키지는
//   옛 기본값의 Soft 참조가 남아 있을 수 있어, Hard는 같은지 보고 나머지는 디코딩한 대상이 모두
//   있는지만 본다. 모든 import의 에셋(outer import만 있는 에셋 포함)은
//   Hard 또는 EditorOnly 의존이어야 하고, Hard 의존 에셋의 대표 에셋 import 타입은 그 의존의
//   expectedType과 같다.
// - 모든 import는 Objects가 가리키거나 뒤 import의 outer다(AS 5.7절 15 — 읽기 전용 열기는 보지
//   않는다).
//
// 사용 예(동기 로드 — 시험·도구):
//   PackageLoadState state(allocator, registry, types, access, options);   // 소유 스레드
//   if (auto prepared = state.Prepare(Move(bytes), &failure); !prepared) { ... }
//   ConstructionContext transaction(registry, access);
//   PackageLoadState* states[] = {&state};
//   ObjectHandle packages[1];
//   if (auto made = InstantiatePackages(transaction, states, nullptr, packages, &failure); !made) {
//       ...
//   }
//   RootRef<Object> roots[1];
//   auto committed = transaction.Commit(packages, roots);
//   // 성공하면 패키지마다 state.BindEvents()로 이벤트 바인딩을 다시 만든다(ED21).
//
// 수명: allocator는 스레드 사이 할당·해제를 지원해야 한다(Prepare가 worker에서 할당한 것을 소유
// 스레드가 쓰고 해제한다). Prepare는 이 allocator만 쓰고 Registry allocator는 쓰지 않는다(그것은
// 소유 스레드 전용이다 — InstantiatePackages만 쓴다). 압축을 푼 bulk 저장소는 복사 없이 Package가
// 이어받으므로 allocator는 이 상태로 만든 Package(Registry)보다 오래 살아야 한다(AS 5.7절 16).
// registry·types는 이 상태보다 오래 살아야 한다. Prepare에 준 file byte는
// 이 상태가 소유한다(그래프 1단계가 이름·필드 view를 빌린다). 이동·복사 금지다.
class ROCKS_ASSETRUNTIME_API PackageLoadState {
public:
    // 소유 스레드에서 만든다(그래프 Stage가 소유 스레드·접근 문맥을 기억한다).
    PackageLoadState(Allocator& allocator, ObjectRegistry& registry, TypeRegistry& types,
                     const ObjectAccessContext& access, const PackageLoadOptions& options) noexcept;
    ~PackageLoadState();
    PackageLoadState(const PackageLoadState&) = delete;
    PackageLoadState& operator=(const PackageLoadState&) = delete;

    // 패키지 byte를 받아 검증·해석한다. 한 번만 부른다(두 번째는 InvalidArgument). 어느
    // 스레드에서나 부를 수 있지만 같은 상태의 다른 호출과 겹치면 안 된다.
    //
    // 오류: ReadPackage·DecodePackageBulk의 오류, 현재 클래스가 없는 export 타입(미등록·클래스가
    // 아닌 타입 id — reader 판정)은 UnsupportedVersion / Unsupported(Summary), 그래프 1단계 오류는
    // 분류해 돌려준다(할당 실패는 그대로, 미등록 타입 NotFound·버전 Unsupported는
    // UnsupportedVersion, 그 밖은 CorruptPackage — 원래 오류는 AssetDiagnostic::error에 남는다),
    // 타입 저장소 조회 실패(Prepare 도중 Shutdown의 ShuttingDown 등)는 진단 None과 그 오류, 위 대조
    // 위반은 CorruptPackage다.
    Result<void> Prepare(Array<uint8>&& file, AssetDiagnostic* failure = nullptr) noexcept;

    // 범위 읽기로 Prepare한다(Defer 전용 — Bulk 섹션 내용을 읽지 않는다, ReadPackageForEdit). 읽은
    // 섹션 byte는 이 상태가 소유한다. 오류: Decode 옵션 InvalidArgument, 그 밖은 Prepare(file)와
    // 같다(범위 읽기 IO 오류는 진단 None과 그 오류).
    Result<void> Prepare(PackageRangeReader& reader, AssetDiagnostic* failure = nullptr) noexcept;

    // Defer로 Prepare한 상태에 bulk 저장소를 건다(InstantiatePackages가 Package로 옮긴다). 오류:
    // Decode 옵션·Prepare 전·InstantiatePackages에 넘긴 뒤·null 저장소 InvalidArgument(저장소는
    // 호출자에게 남는다).
    Result<void> SetBulkStore(UniquePtr<PackageBulkStore>& store) noexcept;

    bool IsPrepared() const noexcept {
        return prepared_;
    }

    // 로더가 잰 선택 sidecar 가용 상태를 적는다(AS 21.1 5 — Available·Absent·Corrupt). 패키지에
    // 선택 payload가 없으면 InstantiatePackages가 None으로 둔다. 적지 않으면 Unchecked다.
    void SetOptionalPayload(OptionalPayloadState state) noexcept {
        optionalPayload_ = state;
    }

    // Prepare가 성공한 뒤에만 유효하다.
    AssetId Id() const noexcept {
        return contents_.header.assetId;
    }

    const PackageContents& Contents() const noexcept {
        return contents_;
    }

    // 에디터 패키지를 읽기 전용으로 열었는지다(reader 판정 + 그래프 1단계의 모르는 필드·더 새
    // 버전).
    bool IsReadOnly() const noexcept {
        return readOnly_;
    }

    // Commit 뒤 이 패키지 그래프의 이벤트 바인딩을 다시 만든다(ObjectGraphStage::BindEvents —
    // Docs/Design/EventReflection.ko.md ED21). InstantiatePackages 뒤 transaction.Commit()이
    // 성공하면 패키지마다 한 번 부른다. 버린 바인딩 수는 DroppedEventBindings, 미해결 레코드로
    // 보존한 수(에디터 패키지 — ED24)는 UnresolvedEventBindings다. 반환: 만든 바인딩 수.
    //
    // 사용 예:
    //   if (auto committed = transaction.Commit(handles, roots); committed) {
    //       for (PackageLoadState* state : states) {
    //           (void)state->BindEvents();
    //       }
    //   }
    Result<usize> BindEvents() noexcept {
        return stage_.BindEvents();
    }

    // BindEvents가 버린 이벤트 바인딩 수다(함수 없음·서명 다름 등 — 경고로 알린다).
    uint32 DroppedEventBindings() const noexcept {
        return hooks_.droppedEventBindings;
    }

    // BindEvents가 미해결 레코드로 보존한 이벤트 바인딩 수다(에디터 패키지 — 다시 저장하면 그대로
    // 쓰이고 쿠킹은 거부한다, 경고로 알린다).
    uint32 UnresolvedEventBindings() const noexcept {
        return hooks_.unresolvedEventBindings;
    }

    // 그래프 Stage다(InstantiatePackages가 쓴다).
    ObjectGraphStage& Stage() noexcept {
        return stage_;
    }

    // 모은 present 경로 수와 index번째(노드 위치·필드 ID 사슬 — Prepare가 성공한 뒤, collectPresent
    // 일 때만 — 로드 대조용으로 모은 것은 내주지 않는다)다. 노드 handle은 InstantiatePackages 뒤
    // Stage().Nodes()[objectIndex]다.
    usize PresentCount() const noexcept {
        return options_.collectPresent ? hooks_.presentObjects.Size() : 0;
    }

    uint32 PresentObject(usize index) const noexcept {
        return hooks_.presentObjects[index];
    }

    Span<const Guid> PresentPath(usize index) const noexcept {
        return Span<const Guid>(hooks_.presentIds.Data() + hooks_.presentStarts[index],
                                hooks_.presentLengths[index]);
    }

private:
    friend ROCKS_ASSETRUNTIME_API Result<void>
    InstantiatePackages(ConstructionContext&, Span<PackageLoadState* const>, PackageImportResolver*,
                        Span<ObjectHandle>, AssetDiagnostic*) noexcept;
    friend ROCKS_ASSETRUNTIME_API Result<void> InstantiatePackages(ConstructionContext&,
                                                                   Span<PackageLoadState* const>,
                                                                   const PackageInstantiateOptions&,
                                                                   Span<ObjectHandle>,
                                                                   AssetDiagnostic*) noexcept;

    Result<void> CrossCheck(AssetDiagnostic* failure, const TypeLease& representativeType) noexcept;
    // export i의 기준이 가진 Soft 참조를 exportSoft_에 둔다(그 패키지 종류 구성). 기준은 타입의
    // 기본값 레코드이고, 선언 subobject면 소유 클래스가 정한 레코드다. 레코드가 없거나 만들 수
    // 없거나 저장 뒤에 바뀌었으면 빈 목록이다. 하나라도 있으면 present 수집을 켠다. leases는
    // CrossCheck까지 레코드를 붙잡는다.
    Result<void> NoteRecordSoftReferences(Array<TypeLease>& leases,
                                          AssetDiagnostic* failure) noexcept;
    // type의 기본값 레코드다. 없거나 만들 수 없으면 null이다.
    Result<const ClassDefaults*> RecordDefaults(const TypeLease& type) const noexcept;
    // entry(선언 subobject)에 소유 클래스 owner가 정한 기본값 레코드다. 없으면 null이다.
    Result<const ClassDefaults*> DeclaredDefaults(const TypeLease& owner,
                                                  const PackageExportEntry& entry) const noexcept;
    // node의 present 경로 가운데 fieldIds의 앞부분(같음 포함)이 있는지다.
    bool PresentCovers(uint32 node, Span<const Guid> fieldIds) const noexcept;
    // Exports의 선언 subobject를 지금 클래스의 표와 견준다(AS 5.8절 4 —
    // PackageDeclaredSubobjects.cpp). 표에서 사라졌거나 지금 이름이 같은 Outer의 보통 객체와 겹치면
    // UnsupportedVersion이고 진단의 detail은 그 export 번호다. 소유 타입과 이름은 로그에 적는다.
    // graph에 넘기면 파일이 깨진 것과 가릴 수 없어 먼저 본다.
    Result<void> CheckDeclaredSubobjects(AssetDiagnostic* failure) noexcept;
    // contents_를 채운 뒤의 Prepare 공통 단계다.
    Result<void> PrepareContents(AssetDiagnostic* failure) noexcept;

    Allocator& allocator_;
    ObjectRegistry& registry_;
    TypeRegistry& types_;
    PackageLoadOptions options_;
    detail::PackageLoadHooks hooks_;
    ObjectGraphStage stage_;
    Array<uint8> file_;
    // 범위 읽기 Prepare가 읽은 섹션 byte다(contents_가 가리킨다).
    Array<Array<uint8>> buffers_;
    PackageContents contents_;
    Array<GraphNodeDesc> nodes_;
    Array<TypeId> importTypes_;
    // import i가 그 에셋의 첫 항목이고 그 에셋이 Hard 의존이면 expectedType, 아니면 0이다
    // (CrossCheck가 채운다 — InstantiatePackages가 대상 대표 에셋 타입과 대조한다).
    Array<TypeId> hardTypes_;
    // export i의 기준 레코드가 가진 non-null Soft 참조다(로드 대조의 기준 값 의존 — PrepareContents
    // 안에서만 쓴다, 레코드는 그동안 leases가 붙잡는다).
    Array<Span<const ClassDefaultsSoftReference>> exportSoft_;
    // 압축을 푼 bulk(상태 allocator로 할당 — Package가 복사 없이 이어받는다).
    Array<uint8> bulkBytes_;
    Array<PackageBulkSlot> bulkSlots_;
    UniquePtr<PackageBulkStore> bulkStore_;
    // Sidecar 섹션 값의 사본이다(Prepare가 만들고 Package가 이어받는다 — AS 20.6 2).
    UniquePtr<PackageSidecarState> sidecar_;
    // OptionalSidecar 섹션 값의 사본과 로더가 적은 가용 상태다(AS 21.1 5).
    UniquePtr<PackageSidecarState> optionalSidecar_;
    OptionalPayloadState optionalPayload_ = OptionalPayloadState::Unchecked;
    bool prepared_ = false;
    bool attempted_ = false;
    bool readOnly_ = false;
    // InstantiatePackages에 한 번 넘겼는지다(성공·실패 모두 — 다시 넘기면 InvalidArgument).
    bool instantiated_ = false;
};

// import 해석 정책이다(AS 7.1절 15): Strict는 누락·형식이 맞지 않는 import를 실패로 끝낸다(로더·
// 쿠킹), NullMissing은 그 import를 null로 잇고 미해결 목록에 적는다(에디터 — UE LinkerLoad
// ImportFailure 대응, 미해결 import가 있는 패키지의 저장은 에디터가 막는다).
enum class PackageImportPolicy : uint8 {
    Strict,
    NullMissing
};

// 미해결 import 하나다(NullMissing). import는 패키지 ObjectImports의 0부터 위치다. 에셋 전체가
// 풀리지 않으면 그 에셋의 첫 import에 한 번 적는다(그 에셋의 다른 import도 null이다).
struct PackageUnresolvedImport {
    AssetId package{};
    AssetId target{};
    uint32 import = 0;
    // import 테이블이 선언한 타입이다. null이 된 참조가 어느 필드의 것인지 가린다.
    TypeId type{};
    // MissingDependency(대상 패키지·대표 에셋·객체 없음, outer import 미해결) 또는
    // TypeMismatch(대표 에셋이 Hard 의존 expectedType의 파생이 아님·객체가 import 선언 타입의
    // 파생이 아님).
    AssetDiagnosticCode code{};
    ErrorCode error = ErrorCode::None;
};

// null import를 가리켜 비운 참조 하나다(NullMissing — AS 7.1절 33).
struct PackageUnresolvedSite {
    explicit PackageUnresolvedSite(Allocator& allocator) noexcept : path(allocator) {
    }

    AssetId package{};
    // 그 import가 가리키던 에셋이다(PackageUnresolvedImport::target과 같은 값).
    AssetId target{};
    // 참조를 담은 객체와 그 안의 경로다. Map 항목은 삽입 순번 Index다(GraphDroppedReference와
    // 같다).
    ObjectHandle object{};
    Array<PathStep> path;
};

// 이미 공개된 패키지를 AssetId로 찾는다(로더·AssetManager가 구현한다). InstantiatePackages가 같은
// 묶음에 없는 import 대상 패키지를 이것으로 찾는다.
class PackageImportResolver {
public:
    // 생존(공개된) 패키지 handle이다. 없으면 NotFound다.
    virtual Result<ObjectHandle> FindPackage(AssetId asset) noexcept = 0;

    // import가 가리키는 에셋을 실제로 찾을 에셋으로 바꾼다(Localization 6.5절 LZ5d3b — 로더가
    // 언어별 판을 고른다). InstantiatePackages가 같은 묶음 비교·FindPackage·받은 Package의 id
    // 검사·미해결 기록 전에 부른다. 기본은 그대로다(에디터 패키지 집합은 바꾸지 않는다).
    //
    // 예: 원본 /Game/Ui/Logo를 import하는 패키지가 ko 판 /Game/Localized/ko/Ui/Logo를 잇는다.
    // 인자: asset(import 대상). 오류 없음. 바꾼 에셋은 import한 하위 객체 이름을 원본과 같이
    // 가져야 한다(아니면 MissingDependency).
    virtual AssetId RedirectImport(AssetId asset) noexcept {
        return asset;
    }

protected:
    ~PackageImportResolver() = default;
};

// Prepare를 마친 패키지 묶음(하드 참조 SCC — AS 11.3절)을 transaction 하나에 만든다: 모든 Package
// 생성 → 모든 그래프 CreateObjects → import 해석(같은 묶음은 트랜잭션 안 객체, 밖은 resolver —
// 에셋마다 패키지를 한 번 찾고 outer import 아래 이름 하나씩 푼다, import 수에 비례) → 모든
// ApplyFields → 모든 CheckRequired → id·bulk 설정. 공개(Commit)는 호출자가 한다 — 관찰자 Commit
// 기록의 transaction id를 Commit 전에 읽어 둘 수 있게. Commit이 성공하면 호출자가 패키지마다
// PackageLoadState::BindEvents를 부른다(이벤트 바인딩 — Docs/Design/EventReflection.ko.md ED21).
//
// 인자: packages(Prepare 완료, 아직 InstantiatePackages에 넘긴 적 없음, 서로 다른 AssetId, Defer
// 상태에 bulk entry가 있으면 SetBulkStore를 마침),
// resolver(null이면 묶음 밖 import는 MissingDependency — 있으면 import 대상을 RedirectImport로 바꾼
// id로 찾고 진단한다), outPackages(크기 = packages, i번째
// Package handle — 공개 전 객체).
//
// 오류: 인자 위반 InvalidArgument(이미 넘긴 상태를 다시 넘긴 경우, 패키지 정책(packageNativeType =
// Package)이 없는 Registry의 트랜잭션 포함 — 상태는 성공했든 실패했든 한 번만 쓴다), resolver가
// 준 handle이 그 에셋의 공개된 Package가 아니면(null·회수됨·Package가 아닌 객체·다른 AssetId) 진단
// None + InvalidArgument, 묶음 밖 import 대상 패키지·객체·Hard 의존
// 대표 에셋이 없으면 MissingDependency / NotFound(related = 그 에셋), 대상 타입이 import 선언
// 타입의 파생이 아니거나 Hard 의존 대표 에셋 타입이 expectedType의 파생이 아니면 TypeMismatch /
// TypeMismatch, import 대상의 타입 조회 실패와
// 트랜잭션·그래프 단계의 오류(할당·스레드·접근 문맥·종료·재진입)는 진단 None과 그 오류, Required
// 실효 값 누락(쿠킹)은 CorruptPackage / CorruptData다. 객체를 만든 뒤의 실패는 트랜잭션을
// 그 오류로 고정한다(호출자가 Rollback하거나 소멸자가 되돌린다 — 부분 공개 없음).
ROCKS_ASSETRUNTIME_API Result<void>
InstantiatePackages(ConstructionContext& transaction, Span<PackageLoadState* const> packages,
                    PackageImportResolver* resolver, Span<ObjectHandle> outPackages,
                    AssetDiagnostic* failure = nullptr) noexcept;

// InstantiatePackages의 선택이다.
struct PackageInstantiateOptions {
    PackageImportResolver* resolver = nullptr;
    PackageImportPolicy imports = PackageImportPolicy::Strict;
    // NullMissing이면 미해결 import를 붙인다(null이면 InvalidArgument).
    Array<PackageUnresolvedImport>* unresolved = nullptr;
    // null이 아니면 NullMissing에서 비운 참조의 자리를 붙인다. weak 참조와 이벤트 바인딩의 대상도
    // 든다. 저장된 값이 처음부터 null인 칸과 객체의 Outer로만 쓰인 import는 들지 않는다.
    Array<PackageUnresolvedSite>* unresolvedSites = nullptr;
};

// 위와 같되 import 정책을 고른다. NullMissing에서는 Strict가 MissingDependency·TypeMismatch로
// 실패하던 import 해석(대상 패키지 없음 — resolver NotFound, 대표 에셋 없음, Hard 의존 대표 타입이
// expectedType의 파생이 아님, 객체 없음, 객체 타입이 선언 타입의 파생이 아님)이 실패 대신 null
// import와 미해결 기록이 된다. 그 밖의 오류(resolver의 다른 오류·잘못된 handle·타입 조회)는
// Strict와 같다. 오류: NullMissing인데 unresolved가 null이면 InvalidArgument, 미해결 기록의 할당
// 실패.
ROCKS_ASSETRUNTIME_API Result<void>
InstantiatePackages(ConstructionContext& transaction, Span<PackageLoadState* const> packages,
                    const PackageInstantiateOptions& options, Span<ObjectHandle> outPackages,
                    AssetDiagnostic* failure = nullptr) noexcept;

} // namespace rocks
