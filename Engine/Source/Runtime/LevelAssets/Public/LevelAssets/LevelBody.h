#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Result.h>
#include <LevelAssets/LevelAsset.h>
#include <Object/ClassDefaults.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <World/LevelSaveConfig.h>

// 레벨 본문(graph v2 byte)의 표 만들기와
// 해석이다(Docs/Design/LevelPackage/03-SaveLoad.ko.md 3.1절). 편집기 저장·열기, 쿠커, 게임 로더가
// 같은 함수를 쓴다.
//
// 해석은 세 단계다(graph Stage 스레드 규칙 — ObjectGraph.h ObjectGraphStage):
//   1. BeginLevelBody(소유 스레드): 표 정렬·지문 판정(2.5절), Stage 생성.
//   2. ValidateLevelBody(어느 스레드): graph Validate와 노드·표 대조.
//   3. CommitLevelBody(소유 스레드): 생성·적용·Required·prepare·Commit·이벤트 바인딩.
//
// 사용 예(게임 로더 — 3.3절):
//   LevelBodyTables tables{asset.bodyTypes.View(), asset.bodySubobjects.View()};
//   auto stage = BeginLevelBody(allocator, world.Objects(), types, access, bytes, tables, {});
//   if (!stage) { return stage.Error(); }
//   if (auto valid = ValidateLevelBody(*stage.Value()); !valid) { return valid; }   // worker
//   auto level = CommitLevelBody(*stage.Value(), transaction, {});                  // Game
namespace rocks {

// 레벨 본문 graph 한도다(2.6절 LevelGraphLimits — 패키지 export 상한 4096을 받지 않는다. LP2
// 측정으로 확정한다).
inline constexpr uint32 MaxLevelObjects = 1u << 20;
inline constexpr uint32 MaxLevelTotalFields = 1u << 24;
inline constexpr uint32 MaxLevelTotalElements = 1u << 26;
inline constexpr usize MaxLevelBodyBytes = usize{1} << 30;
inline constexpr usize MaxLevelValueBytes = usize{64} * 1024 * 1024;

// 레벨 본문의 graph 한도다. 외부 참조는 0이다(본문은 에셋 객체를 강한 참조로 가리키지 않는다 —
// 2.3절). 작업량은 graph 기본 식 8 × (필드 + 원소 + byte)다.
ROCKS_LEVELASSETS_API ObjectGraphLimits MakeLevelGraphLimits() noexcept;

// LevelAsset의 지문 표 view다(정렬·중복 없음이어야 한다 — 아니면 CorruptData).
struct LevelBodyTables {
    Span<const LevelBodyType> types;
    Span<const LevelBodySubobject> subobjects;
};

// 본문 byte에서 만든 표다(저장이 LevelAsset 필드에 쓴다).
struct LevelBodyDescription {
    explicit LevelBodyDescription(Allocator& allocator) noexcept
        : types(allocator), subobjects(allocator) {
    }

    Array<LevelBodyType> types;
    Array<LevelBodySubobject> subobjects;
    uint32 objectCount = 0;
};

// bytes(NodeTable 있는 graph v2 — 저장 인코딩 결과)를 registry 정책으로 검증하고 타입 표를 만든다
// (2.5절 — 노드마다 타입·스키마 버전, configuration 구성의 클래스 기본값 지문, 선언 subobject
// 노드의 (소유 타입, SubobjectGuid)와 subobject 기본값 지문). 객체를 만들지 않는다. 소유 스레드
// 전용이다.
//
// 오류: graph Validate의 오류(같은 타입 노드의 버전이 다르면 CorruptData), 클래스·subobject 기본값
// 레코드 실패(타입 계약 위반 — 그 진단 오류), 할당 실패 OutOfMemory.
ROCKS_LEVELASSETS_API Result<void>
DescribeLevelBody(Allocator& allocator, ObjectRegistry& registry, TypeRegistry& types,
                  const ObjectAccessContext& access, Span<const uint8> bytes,
                  ClassDefaultsConfiguration configuration, LevelBodyDescription& out) noexcept;

// 저장된 본문 byte(stored — body bulk의 byte)를 graph v2 byte로 푼다(2.6절 본문 codec). None이면
// stored를 그대로(rawBytes는 0이어야 한다), Zstd면 scratch에 풀어 그 view를 돌려준다(scratch는
// 비운 뒤 쓴다 — 반환 view는 scratch가 바뀌기 전까지 유효하다). 오류(손상 — CorruptData): None인데
// rawBytes가 0이 아님, Zstd인데 rawBytes가 0이거나 MaxLevelBodyBytes 초과, frame 손상·잘림, 푼
// 크기가 rawBytes와 다름, 모르는 codec 값. 할당 실패 OutOfMemory.
//
// 사용 예(로더):
//   Array<uint8> scratch(allocator);
//   auto bytes = DecodeLevelBodyBytes(asset->bodyCodec, asset->bodyRawBytes, stored, scratch);
//   auto stage = BeginLevelBody(allocator, registry, types, access, bytes.Value(), tables, {});
ROCKS_LEVELASSETS_API Result<Span<const uint8>>
DecodeLevelBodyBytes(LevelBodyCodec codec, uint64 rawBytes, Span<const uint8> stored,
                     Array<uint8>& scratch) noexcept;

// raw(graph v2 본문)를 기본 Zstd frame 하나로 out에 압축한다(out은 비운 뒤 쓴다 — 쿠커, 결정적
// byte). 오류: raw가 비었거나 MaxLevelBodyBytes 초과 InvalidArgument, 압축 오류, 할당 실패.
ROCKS_LEVELASSETS_API Result<void> CompressLevelBodyBytes(Span<const uint8> raw,
                                                          Array<uint8>& out) noexcept;

// 타입 하나의 현재 등록 지문이다(LevelTypeFingerprints 결과 — 4.1절 cookKey 입력).
struct LevelTypeFingerprint {
    explicit LevelTypeFingerprint(Allocator& allocator) noexcept : subobjects(allocator) {
    }

    uint32 schemaVersion = 0;
    // configuration 구성의 클래스 기본값 지문이다(레코드 없는 타입은 0 — 2.5절).
    ContentHash classDefaults{};
    // 선언 subobject 기본값 지문이다(소유 타입 subobject 표 순). 기본값 레코드를 만들 수 없는 소유
    // 타입(추상·불완전 배치 등 — 그 노드는 전부 저장한다)은 비어 있다.
    Array<ContentHash> subobjects;
};

// type의 현재 등록 스키마 버전·클래스 기본값 지문·선언 subobject 기본값 지문을 out에 둔다(본문 표의
// 지문과 같은 계산 — 쿠커 키가 본문을 열지 않고 기본값 변화에 반응한다, 4.1절). 오류: 미등록
// NotFound 등 TypeRegistry Acquire의 오류, 클래스·subobject 기본값 레코드 실패(그 진단 오류), 할당
// 실패.
ROCKS_LEVELASSETS_API Result<void> LevelTypeFingerprints(Allocator& allocator, TypeRegistry& types,
                                                         TypeId type,
                                                         ClassDefaultsConfiguration configuration,
                                                         LevelTypeFingerprint& out) noexcept;

// 본문 Soft 값 하나의 쓰임 표지다(2.4절 분류의 입력 — 같은 (asset, 경로)의 쓰임을 합친다).
struct LevelBodySoftUse {
    explicit LevelBodySoftUse(Allocator& allocator) noexcept : value(allocator) {
    }

    SoftObjectRef<> value;
    // EditorOnly도 LazyLoad도 아닌 쓰임이 있다(Hard 후보).
    bool plain = false;
    // EditorOnly가 아닌 LazyLoad 쓰임이 있다(Soft 후보).
    bool lazy = false;
    // EditorOnly 쓰임이 있다.
    bool editorOnly = false;
    // Required 위치의 쓰임이 있다.
    bool required = false;
};

// EncodeLevelBody의 결과다.
struct LevelBodyEncodeResult {
    explicit LevelBodyEncodeResult(Allocator& allocator) noexcept
        : bytes(allocator), description(allocator), softUses(allocator),
          crossLevelEntities(allocator) {
    }

    // graph v2 본문(2.3절 — NodeTable, 노드 1 = Level).
    Array<uint8> bytes;
    // 본문 byte에서 만든 타입 표·노드 수(DescribeLevelBody와 같다).
    LevelBodyDescription description;
    // 본문 Soft 값과 쓰임 표지((asset, 경로) byte 순 정렬, 같은 값은 하나 — 2.4절).
    Array<LevelBodySoftUse> softUses;
    // 다른 Level을 가리키는 SoftEntityId 값의 entity다(이 본문 Actor의 entityGuid가 아닌 null 아닌
    // 값 — 정렬, 중복 없음 — 4.4절 entityLevels의 입력).
    Array<Guid> crossLevelEntities;
    // Level actors의 Actor 수다.
    uint32 actorCount = 0;
};

// level(World registry 또는 쿠커 임시 Registry의 Level)을 config 구성으로 인코딩한다(3.1절). 노드는
// level 하나에서 graph Include 발견이다(6.2절 — 너비 우선·필드 순·Outer 조상 먼저, Transient 필드는
// 따라가지 않는다). 호출자가 먼저 레벨 저장 검증(6.4절)을 하고, Cooked는 Strip한 임시 Registry의
// Level만 넘긴다(EditorOnly 클래스 객체가 남아 있으면 graph Exclude가 그 객체를 빼고 참조를 null로
// 쓴다). 소유 스레드 전용이다. 같은 값이면 같은 byte다.
//
// 오류: graph 저장의 오류(외부 참조 — 본문 밖 강한 참조 InvalidArgument, 한도 CapacityExceeded,
// Required InvalidArgument), DescribeLevelBody의 오류, level이 Level이 아님 TypeMismatch, 할당
// 실패.
// 인코딩이 쓰는 Soft 값의 AssetId 바꾸기다(복제 — 원본 레벨 자신을 가리키는 값을 사본 id로, 4.2절).
// from이 비면 바꾸지 않는다. 쓰임 표(softUses)는 바꾸기 전 값이다.
struct LevelBodySoftRewrite {
    AssetId from{};
    AssetId to{};
};

ROCKS_LEVELASSETS_API Result<void>
EncodeLevelBody(Allocator& allocator, ObjectRegistry& objects, TypeRegistry& types,
                const ObjectAccessContext& access, ObjectHandle level, LevelSaveConfig config,
                LevelBodyEncodeResult& out, LevelBodySoftRewrite rewrite = {}) noexcept;

// 해석 옵션이다.
struct LevelBodyLoadOptions {
    // 지문 판정 구성이다(2.5절): Editor는 기본값 지문이 다르면 진단하고 열고, 스키마가 더 새면 읽기
    // 전용(hooks 필요)이다. Cooked는 정확히 일치해야 한다(다르면 UnsupportedVersion — 다시 쿠킹).
    ClassDefaultsConfiguration configuration = ClassDefaultsConfiguration::Cooked;
    // 함수 없는 이벤트 바인딩을 보존할지다(편집기 true, 게임 false — ObjectGraph.h).
    bool keepUnresolvedEventBindings = false;
    // graph 진단·Soft 수집을 받는다. Editor 읽기 전용(새 스키마) 해석에는 있어야 한다.
    FieldCodecHooks* hooks = nullptr;
    // 참이면 등록되지 않은 노드 타입의 객체(와 그 Outer 자손·그것을 Required 단일 참조로 가리키는
    // 객체)를 건너뛰고 연다(2.5절 LP9 — graph skipUnknownNodeTypes). 미등록 타입 표 행은 판정하지
    // 않고 Warning을 남긴다. 남은 null 원소는 World AdoptLevel이 정리한다. 게임 로더·편집기 열기가
    // 켜고 쿠커는 끈다(거짓이면 미등록 타입은 NotFound).
    bool skipUnknownTypes = false;
    // null이 아니면 단계 실패의 에셋 진단 코드를 받는다(CorruptPackage·UnsupportedVersion·
    // NewerVersion — 그 밖의 실패는 None). 로더·편집기가 패키지 진단으로 옮긴다.
    AssetDiagnosticCode* diagnostic = nullptr;
};

// CommitLevelBody가 Commit 전에 부르는 콜백이다(6.9절 — 클러스터 가입). null이면 부르지 않는다.
// nodes의 건너뛴 노드(skipUnknownTypes) 자리는 null handle이다.
struct LevelBodyPrepare {
    Result<void> (*prepare)(ConstructionContext&, Span<const ObjectHandle> nodes,
                            void* user) noexcept = nullptr;
    void* user = nullptr;
};

// 해석 중인 본문 하나다. BeginLevelBody가 만들고 단계 함수가 쓴다. 입력 byte와 registry·types는
// Stage보다 오래 살아야 한다.
class ROCKS_LEVELASSETS_API LevelBodyStage {
public:
    // skipUnknownTypes면 graph 옵션의 hooks 자리에 건너뛰기 hook을 두고(호출자 hook은 그 안으로
    // 넘긴다) skipUnknownNodeTypes를 켠다.
    LevelBodyStage(Allocator& allocator, ObjectRegistry& registry, TypeRegistry& types,
                   const ObjectAccessContext& access, Span<const uint8> bytes,
                   const ObjectGraphLoadOptions& options, bool skipUnknownTypes) noexcept;
    LevelBodyStage(const LevelBodyStage&) = delete;
    LevelBodyStage& operator=(const LevelBodyStage&) = delete;

    // Editor 해석에서 본문 스키마가 지금 등록보다 새면 참이다(열기만 — 저장은 NewerVersion 거부).
    bool ReadOnly() const noexcept {
        return readOnly_;
    }

    // Editor 해석에서 기본값 지문이 저장 때와 다른 타입이다(클래스 기본값은 그 타입, subobject
    // 기본값은 소유 타입 — 진단용, TypeId 정렬).
    Span<const TypeId> ChangedDefaultTypes() const noexcept {
        return changedDefaults_.View();
    }

    // 본문 노드 수다(Validate 전 0).
    usize NodeCount() const noexcept {
        return graph_.NodeCount();
    }

    // Commit 뒤의 노드 handle이다(local ID − 1 위치 — 건너뛴 노드 자리는 null, Stage가 살아 있는
    // 동안 유효하다). 복제 hook이 본문 객체 전체를 다시 매길 때 쓴다(4.2절).
    Span<const ObjectHandle> Nodes() const noexcept {
        return graph_.Nodes();
    }

    // Validate가 건너뛴 노드 수다(skipUnknownTypes — 2.5절 LP9).
    uint32 SkippedNodes() const noexcept {
        return skipHooks_.skipped;
    }

private:
    friend struct LevelBodyAccess;

    // 건너뛰기 때 graph에 주는 hook이다: UnknownNodeSkipped를 세고 모든 호출을 호출자 hook(없으면
    // 기본 동작)으로 넘긴다. Validate 스레드 하나가 쓴다.
    class SkipHooks final : public FieldCodecHooks {
    public:
        Result<void> Report(const FieldDiagnostic& diagnostic) noexcept override {
            if (diagnostic.kind == FieldDiagnosticKind::UnknownNodeSkipped) {
                ++skipped;
            }

            return user != nullptr ? user->Report(diagnostic) : Result<void>::Success();
        }

        Result<void> NotePresent(const PresentInfo& info) noexcept override {
            return user != nullptr ? user->NotePresent(info) : Result<void>::Success();
        }

        bool WantsPresent() const noexcept override {
            return user != nullptr && user->WantsPresent();
        }

        Result<void> CollectSoftReference(const SoftReferenceInfo& info) noexcept override {
            return user != nullptr ? user->CollectSoftReference(info) : Result<void>::Success();
        }

        Result<AssetId> SubstituteSoftReference(const SoftReferenceInfo& info) noexcept override {
            return user != nullptr ? user->SubstituteSoftReference(info)
                                   : Result<AssetId>::Success(info.asset);
        }

        Span<const TypeId> ObservedStructs() noexcept override {
            return user != nullptr ? user->ObservedStructs() : Span<const TypeId>();
        }

        Result<void> ObserveStruct(const FieldCodecFrame& frame, TypeId type, const void* nativeKey,
                                   const void* value) noexcept override {
            return user != nullptr ? user->ObserveStruct(frame, type, nativeKey, value)
                                   : Result<void>::Success();
        }

        Result<const void*> SubstituteStruct(const FieldCodecFrame& frame, TypeId type,
                                             const void* nativeKey,
                                             const void* in) noexcept override {
            return user != nullptr ? user->SubstituteStruct(frame, type, nativeKey, in)
                                   : Result<const void*>::Success(in);
        }

        Result<ExternalAdmission>
        AdmitExternalReference(const ExternalReferenceInfo& info) noexcept override {
            return user != nullptr ? user->AdmitExternalReference(info)
                                   : Result<ExternalAdmission>::Success(ExternalAdmission::Reject);
        }

        FieldCodecHooks* user = nullptr;
        uint32 skipped = 0;
    };

    Allocator& allocator_;
    Span<const uint8> bytes_;
    // graph_보다 먼저 만든다(graph 옵션이 가리킨다).
    SkipHooks skipHooks_;
    ObjectGraphStage graph_;
    Array<LevelBodyType> types_;
    Array<LevelBodySubobject> subobjects_;
    Array<TypeId> changedDefaults_;
    AssetDiagnosticCode* diagnostic_ = nullptr;
    bool readOnly_ = false;
    bool validated_ = false;
};

// 1단계(소유 스레드): 표를 대조하고 Stage를 만든다. 오류(진단 코드는 options.diagnostic):
// - 표 정렬·중복 위반: CorruptData(CorruptPackage).
// - 표의 타입이 등록되지 않음: NotFound(모르는 노드 타입 — 그 TypeId를 Log Error로 남긴다, LP-D16).
// - 저장 스키마가 지금보다 낮음: Unsupported(UnsupportedVersion — 클래스 마이그레이션 자리가 없다,
//   2.5절).
// - 저장 스키마가 지금보다 높음: Cooked는 Unsupported(UnsupportedVersion), Editor는 읽기 전용으로
//   계속(hooks가 없으면 Unsupported·NewerVersion).
// - 기본값 지문이 다름: Cooked는 Unsupported(UnsupportedVersion), Editor는
// 계속(ChangedDefaultTypes와
//   Log Warning).
// - 기본값 레코드 실패(타입 계약 위반): 그 진단 오류. 할당 실패 OutOfMemory.
ROCKS_LEVELASSETS_API Result<UniquePtr<LevelBodyStage>>
BeginLevelBody(Allocator& allocator, ObjectRegistry& registry, TypeRegistry& types,
               const ObjectAccessContext& access, Span<const uint8> bytes,
               const LevelBodyTables& tables, const LevelBodyLoadOptions& options) noexcept;

// 2단계(어느 스레드): graph Validate 뒤 노드 타입 집합·버전·선언 subobject (소유 타입, Guid) 집합이
// 표와 같은지 본다(다르면 CorruptData·CorruptPackage). 두 번 부르면 InvalidArgument. 오류: graph
// Validate의 오류(byte 손상 InvalidArgument·Overflow는 CorruptData·CorruptPackage로 바꾼다).
ROCKS_LEVELASSETS_API Result<void> ValidateLevelBody(LevelBodyStage& stage) noexcept;

// 3단계(소유 스레드): transaction에 본문 객체를 만들고(노드 1 = Level을 root로) 공개한다 — 생성·
// 적용·Required 검사·prepare·Commit·이벤트 바인딩. WorldOnly 생성 키는 transaction의 것이다(World
// 생성 허가가 만든 문맥 — 3.5절). Validate 전이면 InvalidArgument. 실패하면 transaction은 그
// 오류로 고정되고 호출자가 Rollback한다(공개하지 않는다). 오류: graph 단계·prepare·Commit의 오류.
ROCKS_LEVELASSETS_API Result<RootRef<Object>>
CommitLevelBody(LevelBodyStage& stage, ConstructionContext& transaction,
                const LevelBodyPrepare& prepare) noexcept;

} // namespace rocks
