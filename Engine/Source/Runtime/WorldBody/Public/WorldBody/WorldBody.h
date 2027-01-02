#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/PackageAssetRemap.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Guid.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ClassDefaults.h>
#include <Object/SoftObjectRef.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <WorldBody/WorldBodyTypes.h>

// World 데이터를 값으로 담는 본문(graph v2 byte)의 표 만들기·인코딩·해석이다
// (Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md 11.2절, Docs/Design/LevelPackage 2·3장). 레벨
// 패키지(LevelAssets)와 프리팹(Prefab)이 같은 함수를 쓴다. World에 기대지 않는다 — 본문 종류마다
// 다른 것(graph 한도, root, Level·Actor 규칙)은 호출자가 인자와 hook으로 준다.
//
// 해석은 세 단계다(graph Stage 스레드 규칙 — ObjectGraph.h ObjectGraphStage):
//   1. BeginWorldBody(소유 스레드): 표 판정(CheckWorldBodyTables), Stage 생성.
//   2. ValidateWorldBody(어느 스레드): graph Validate와 노드·표 대조.
//   3. CommitWorldBody(소유 스레드): 생성·적용·Required·prepare·Commit(root 목록)·이벤트 바인딩.
//      여러 본문을 한 transaction에 올리려면 3을 StageWorldBodyObjects(본문마다)·호출자의
//      prepare·transaction.Commit·FinishWorldBodyCommit(본문마다)으로 나눠 부른다(프리팹 일괄
//      spawn — Docs/Design/Prefab 12.3절).
//
// 사용 예(레벨 로더는 LevelAssets의 BeginLevelBody·CommitLevelBody가 한도와 root를 채운다):
//   WorldBodyTables tables{asset.bodyTypes.View(), asset.bodySubobjects.View()};
//   WorldBodyLoadOptions options;
//   options.limits = limits;
//   auto stage = BeginWorldBody(allocator, registry, types, access, bytes, tables, options);
//   if (!stage) { return stage.Error(); }
//   if (auto valid = ValidateWorldBody(*stage.Value()); !valid) { return valid; }   // worker
//   const uint32 roots[] = {0};
//   RootRef<Object> held[1];
//   auto committed = CommitWorldBody(*stage.Value(), transaction, roots, held, {});  // Game
namespace rocks {

// 본문의 지문 표 view다(정렬·중복 없음이어야 한다 — 아니면 CorruptData).
struct WorldBodyTables {
    Span<const WorldBodyType> types;
    Span<const WorldBodySubobject> subobjects;
};

// 본문 byte에서 만든 표다(저장이 대표 에셋 필드에 쓴다).
struct WorldBodyDescription {
    explicit WorldBodyDescription(Allocator& allocator) noexcept
        : types(allocator), subobjects(allocator) {
    }

    Array<WorldBodyType> types;
    Array<WorldBodySubobject> subobjects;
    uint32 objectCount = 0;
};

// bytes(NodeTable 있는 graph v2 — 저장 인코딩 결과)를 registry 정책과 limits로 검증하고 타입 표를
// 만든다(노드마다 타입·스키마 버전, configuration 구성의 클래스 기본값 지문, 선언 subobject 노드의
// (소유 타입, SubobjectGuid)와 subobject 기본값 지문). 객체를 만들지 않는다. 소유 스레드 전용이다.
//
// importTypes는 외부 참조 i의 선언 타입이다(i − 1 위치 — graph ObjectGraphInput::importTypes, 외부
// 참조 없는 본문은 빈다). 외부 참조는 표에 넣지 않는다(대상은 표의 노드가 아니다).
//
// 오류: graph Validate의 오류(같은 타입 노드의 버전이 다르면 CorruptData, importTypes 수가 외부
// 참조 수와 다름 InvalidArgument), 클래스·subobject 기본값 레코드 실패(타입 계약 위반 — 그 진단
// 오류), 할당 실패 OutOfMemory.
ROCKS_WORLDBODY_API Result<void>
DescribeWorldBody(Allocator& allocator, ObjectRegistry& registry, TypeRegistry& types,
                  const ObjectAccessContext& access, Span<const uint8> bytes,
                  ClassDefaultsConfiguration configuration, const ObjectGraphLimits& limits,
                  WorldBodyDescription& out, Span<const TypeId> importTypes = {}) noexcept;

// 저장된 본문 byte(stored — body bulk의 byte)를 graph v2 byte로 푼다(본문 codec). None이면 stored를
// 그대로(rawBytes는 0이어야 한다), Zstd면 scratch에 풀어 그 view를 돌려준다(scratch는 비운 뒤
// 쓴다 — 반환 view는 scratch가 바뀌기 전까지 유효하다). 오류(손상 — CorruptData): None인데
// rawBytes가 0이 아님, Zstd인데 rawBytes가 0이거나 maxRawBytes 초과, frame 손상·잘림, 푼 크기가
// rawBytes와 다름, 모르는 codec 값. 할당 실패 OutOfMemory.
//
// 사용 예(레벨 로더):
//   Array<uint8> scratch(allocator);
//   auto bytes = DecodeWorldBodyBytes(asset->bodyCodec, asset->bodyRawBytes, MaxLevelBodyBytes,
//                                     stored, scratch);
ROCKS_WORLDBODY_API Result<Span<const uint8>>
DecodeWorldBodyBytes(WorldBodyCodec codec, uint64 rawBytes, usize maxRawBytes,
                     Span<const uint8> stored, Array<uint8>& scratch) noexcept;

// raw(graph v2 본문)를 기본 Zstd frame 하나로 out에 압축한다(out은 비운 뒤 쓴다 — 쿠커, 결정적
// byte). 오류: raw가 비었거나 maxRawBytes 초과 InvalidArgument, 압축 오류, 할당 실패.
ROCKS_WORLDBODY_API Result<void> CompressWorldBodyBytes(Span<const uint8> raw, usize maxRawBytes,
                                                        Array<uint8>& out) noexcept;

// 타입 하나의 현재 등록 지문이다(WorldTypeFingerprints 결과 — 쿠커 키·프리팹 resolvedRevision
// 입력).
struct WorldTypeFingerprint {
    explicit WorldTypeFingerprint(Allocator& allocator) noexcept : subobjects(allocator) {
    }

    uint32 schemaVersion = 0;
    // configuration 구성의 클래스 기본값 지문이다(레코드 없는 타입은 0).
    ContentHash classDefaults{};
    // 선언 subobject마다 (SubobjectGuid, 기본값 지문)의 해시다(소유 타입 subobject 표 순). Guid가
    // 있어야 같은 타입으로 지우고 새로 더한 선언이 다른 지문이 된다(Docs/Design/Prefab/
    // 39-VanishedSubobjects.ko.md 16.46.4절). 기본값 레코드를 만들 수 없는 소유 타입(추상·불완전
    // 배치 등 — 그 노드는 전부 저장한다)은 기본값 지문 자리가 0이다.
    Array<ContentHash> subobjects;
    // 클래스가 EditorOnly(ROCKS_CLASS(EditorOnly))인지다. 쿠킹이 빼는 객체가 달라지므로 스키마
    // 버전·기본값 지문이 같아도 쿠킹 키가 갈라야 한다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절
    // C5 6).
    bool editorOnly = false;
};

// type의 현재 등록 스키마 버전·클래스 기본값 지문·선언 subobject 기본값 지문·EditorOnly 표지를
// out에 둔다(본문 표의 지문과 같은 계산 — 본문을 열지 않고 기본값 변화에 반응한다). 오류: 미등록
// NotFound 등 TypeRegistry Acquire의 오류, 클래스·subobject 기본값 레코드 실패(그 진단 오류), 할당
// 실패.
ROCKS_WORLDBODY_API Result<void> WorldTypeFingerprints(Allocator& allocator, TypeRegistry& types,
                                                       TypeId type,
                                                       ClassDefaultsConfiguration configuration,
                                                       WorldTypeFingerprint& out) noexcept;

// 본문 Soft 값 하나의 쓰임 표지다(의존 분류의 입력 — 같은 (asset, 경로)의 쓰임을 합친다).
struct WorldBodySoftUse {
    explicit WorldBodySoftUse(Allocator& allocator) noexcept : value(allocator) {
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

// 인코딩이 쓰는 값 바꾸기다(복제 — 객체 값은 그대로 두고 쓰는 byte만 바꾼다).
//
// table: Soft 값의 AssetId 바꾸기 표다(원본 자신·함께 복사한 원본을 가리키는 값을 사본 id로,
// Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 G3). from 오름차순·중복 없음이고
// (PackageAssetRemap 표 계약) 인코딩이 끝날 때까지 살아 있어야 한다. 비면 바꾸지 않는다. 객체
// 경로는 그대로다. 쓰임 표(softUses)는 바꾸기 전 값이다.
//
// textCopy: null이 아니면 에셋 문구(Localized Text) id를 DeriveDuplicatedTextId(textCopy, 옛
// id)로 쓴다(복제 사본 id — Docs/Design/LevelPackage/04-CookDuplicateReferences.ko.md 4.2절
// LZ5c2a2). 클래스 소유 문구(차이 쓰기 기준의 같은 자리 같은 id)는 그대로다(Core 그래프 저장
// 문맥이 판정한다). null이면 바꾸지 않는다(호출자 hook의 SubstituteTextId가 받는다).
//
// textIds: textCopy와 함께 쓰는 고른 id 목록이다(Docs/Design/Localization 7.3절 "LZ5c3e2b1 구현
// 규칙" — text-fix-ids 제자리 재발급, textCopy는 자기 id). 비면 모든 id를 바꾸고(복제), 아니면
// 그 목록에 든 id만 바꾼다(DeriveChosenTextId). GuidLess 엄격 오름차순·null 없음이어야 하고
// textCopy가 null이면 비어야 한다(어기면 InvalidArgument). 인코딩이 끝날 때까지 살아 있어야 한다.
//
// 사용 예(복제 hook — 원소 하나인 표와 사본 id):
//   const PackageAssetRemap self[] = {{original, copy}};
//   options.rewrite = WorldBodyRewrite{self, copy};
// 사용 예(제자리 재발급 — 테이블 없이 자기 id와 고른 id):
//   options.rewrite = WorldBodyRewrite{{}, self, chosen};
struct WorldBodyRewrite {
    Span<const PackageAssetRemap> table{};
    AssetId textCopy{};
    Span<const Guid> textIds{};
};

// 인코딩의 노드 집합 정책이다.
enum class WorldBodyNodePolicy : uint8 {
    // roots에서 graph Include 발견(너비 우선·필드 순·Outer 조상 먼저 — 레벨, LP 6.2절).
    Include,
    // roots가 곧 노드 집합이다(graph externals = Admit — 집합 밖 참조는 hooks의
    // AdmitExternalReference가 판정한다, 프리팹 11.4절).
    Fixed
};

// 인코딩 옵션이다.
struct WorldBodyEncodeOptions {
    // 차이 쓰기 기준 구성이다. Cooked면 EditorOnly 필드를 쓰지 않는다.
    ClassDefaultsConfiguration configuration = ClassDefaultsConfiguration::Editor;
    // 본문 graph 한도다(본문 종류마다 다르다 — 호출자가 준다).
    ObjectGraphLimits limits;
    WorldBodyNodePolicy nodes = WorldBodyNodePolicy::Include;
    // 저장 불가 객체 정책과 더할 저장 불가 타입 플래그다(graph 기본값에 OR — 쿠킹은 EditorOnly).
    UnsaveablePolicy unsaveable = UnsaveablePolicy::Exclude;
    uint32 unsaveableTypeFlags = 0;
    WorldBodyRewrite rewrite;
    // 호출자 hook이다. 공통 hook(Soft 쓰임 수집·바꾸기)이 먼저 받고 나머지 호출을 이 hook으로
    // 넘긴다. Soft 바꾸기(SubstituteSoftReference)는 rewrite만 하고 넘기지 않는다. Text id
    // 바꾸기(SubstituteTextId)는 rewrite.textCopy가 있으면 그것만 하고 넘기지 않으며, 없으면 이
    // hook으로 넘긴다. null이면 graph 기본 동작이다(Fixed의 집합 밖 참조는 Reject).
    FieldCodecHooks* hooks = nullptr;
    // 집합 밖 weak 값의 정책이다(graph weakExternals — Import면 hook에 묻지 않고 import로 쓴다,
    // 프리팹 부분 그래프 Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 W2). Include와
    // Import를 함께 주면 graph가 InvalidArgument다.
    GraphWeakExternalPolicy weakExternals = GraphWeakExternalPolicy::Default;
    // 쿠킹 대상 프로파일 id다. 있으면 플랫폼별 값(PerPlatformFloat 등)을 그 프로파일의 값으로
    // 쓴다(PerPlatformResolver — hooks의 SubstituteStruct가 돌려준 값에 한다, Docs/Design/
    // VirtualTexture 5.4절). 비면 기본값을 그대로 쓴다(덮어쓴 값은 EditorOnly라 Editor 구성에만
    // 남는다). Cooked 구성에만 준다(Editor면 덮어쓴 값을 잃으므로 InvalidArgument). 인코딩이 끝날
    // 때까지 살아 있어야 한다.
    StringView profileId{};
    // Packed 필드(숫자 struct 배열)를 묶음으로 저장하는지다(ObjectGraphSaveOptions::
    // packStructArrays). 묶음이 생기기 전에 저장한 본문의 해시와 견주거나 그 본문을 제자리에서
    // 고치려고 다시 인코딩할 때만 끈다(Docs/Design/PackedStructArray.ko.md 6.2절).
    bool packStructArrays = true;
    // 빈 필수 필드를 거부하는지다. 파일에 저장하지 않는 본문(사라진 선언 부분을 정리한 prefab 원형,
    // Docs/Design/Prefab/39-VanishedSubobjects.ko.md 16.46.6절)만 끈다.
    bool rejectMissingRequired = true;
};

// EncodeWorldBody의 결과다.
struct WorldBodyEncodeResult {
    explicit WorldBodyEncodeResult(Allocator& allocator) noexcept
        : bytes(allocator), description(allocator), softUses(allocator), classUses(allocator),
          externals(allocator), nodes(allocator) {
    }

    // graph v2 본문(NodeTable 있음, BaseOuter 없음).
    Array<uint8> bytes;
    // 본문 byte에서 만든 타입 표·노드 수(DescribeWorldBody와 같다).
    WorldBodyDescription description;
    // 본문 Soft 값과 쓰임 표지((asset, 경로) byte 순 정렬, 같은 값은 하나).
    Array<WorldBodySoftUse> softUses;
    // 본문 ClassRef 값이 고른 클래스다(TypeId 순·중복 없음, EditorOnly 위치 제외). 실행 중에 만들
    // 수 있는 클래스라 쿠킹이 그 클래스의 스크립트 에셋을 함께 상주시킨다(Docs/Design/
    // SparksRelease.ko.md 4.1.1절).
    Array<TypeId> classUses;
    // 외부 참조 대상이다(slot − 1 위치 — graph 저장 결과 Externals(), Fixed만 비지 않을 수 있다).
    // 해석은 type을 importTypes로, target이 가리키는 객체를 imports로 준다(16.38.1절 W2).
    Array<GraphExternal> externals;
    // 본문에 쓴 노드의 handle이다(local ID − 1 위치 — graph 저장 노드, 첫 노드가 roots[0]). 본문에
    // 실린 객체가 무엇인지 볼 때 쓴다(Tryout native 편집 데이터 노드 — Docs/Design/RocksStrata/
    // 40-PeerRequests.ko.md 40.8절 4). 인코딩한 Registry의 handle이다.
    Array<ObjectHandle> nodes;
};

// roots를 options대로 인코딩한다(Required null 거부, NodeTable 있음). 소유 스레드 전용이다. 같은
// 값이면 같은 byte다.
//
// 사용 예(레벨 — Level 하나에서 Include 발견):
//   WorldBodyEncodeOptions options;
//   options.limits = MakeLevelGraphLimits();
//   options.nodes = WorldBodyNodePolicy::Include;
//   const ObjectHandle roots[] = {level};
//   WorldBodyEncodeResult encoded(allocator);
//   auto done = EncodeWorldBody(allocator, objects, types, access, roots, options, encoded);
//
// 오류: rewrite.textIds가 목록 꼴이 아니거나 textCopy 없이 주어짐 InvalidArgument, graph 저장의
// 오류(외부 참조 — Include의 본문 밖 강한 참조는 graph 정책대로, Fixed의 Admit 거부, 한도
// CapacityExceeded, Required InvalidArgument), DescribeWorldBody의 오류, 할당 실패.
ROCKS_WORLDBODY_API Result<void>
EncodeWorldBody(Allocator& allocator, ObjectRegistry& objects, TypeRegistry& types,
                const ObjectAccessContext& access, Span<const ObjectHandle> roots,
                const WorldBodyEncodeOptions& options, WorldBodyEncodeResult& out) noexcept;

// values를 plain 쓰임(Hard 후보)으로 uses에 합친다. 본문에 적히지 않지만 게임이 읽는 에셋(레벨
// 노드 태그가 가리키는 에셋 — Docs/Design/Terrain 3.10.4절 TN4d)을 의존에 더할 때 쓴다. 값에 다른
// 표지가 필요하면 MergeWorldBodySoftUses를 쓴다. uses는 WorldBodyEncodeResult::softUses처럼
// (asset, 경로) byte 순 정렬·같은 값 하나여야 하고 결과도 그렇다. 같은 값이 이미 있으면 plain만
// 켠다. null 값은 넘긴다. values는 순서·중복이 자유다.
//
// 사용 예:
//   auto merged = AddWorldBodyPlainSoftUses(tagAssets.View(), encoded.softUses);
//
// 오류: 할당 실패 OutOfMemory(uses는 그대로).
ROCKS_WORLDBODY_API Result<void> AddWorldBodyPlainSoftUses(Span<const SoftObjectRef<>> values,
                                                           Array<WorldBodySoftUse>& uses) noexcept;

// added의 쓰임을 uses에 합친다(같은 값은 plain·lazy·editorOnly·required를 OR). 둘 다
// WorldBodyEncodeResult::softUses처럼 (asset, 경로) byte 순 정렬·같은 값 하나여야 하고 결과도
// 그렇다. 본문을 여러 번 인코딩한 결과(프리팹 부분 그래프 — Docs/Design/Prefab/
// 30-Pf8cPartialGraphs.ko.md 16.38.1절 E7)의 쓰임을 하나로 모을 때와, 본문 인코딩이 보지 못한
// payload byte 안 Soft 쓰임(28-Pf7gOverrideMigration.ko.md 16.36.3절 N4·N5)을 더할 때 쓴다.
//
// 사용 예:
//   for (const WorldBodyEncodeResult& graph : graphs) {
//       if (auto merged = MergeWorldBodySoftUses(graph.softUses.View(), uses); !merged) { ... }
//   }
//
// 오류: 할당 실패 OutOfMemory(uses는 그대로).
ROCKS_WORLDBODY_API Result<void> MergeWorldBodySoftUses(Span<const WorldBodySoftUse> added,
                                                        Array<WorldBodySoftUse>& uses) noexcept;

// 표 판정 옵션이다.
struct WorldBodyTableOptions {
    // Editor는 기본값 지문이 다르면 진단하고 계속하고, Cooked는 정확히 일치해야 한다.
    ClassDefaultsConfiguration configuration = ClassDefaultsConfiguration::Cooked;
    // 참이면 미등록 타입 행을 판정하지 않고 Warning을 남긴다(LP9 — 건너뛰기 해석).
    bool skipUnknownTypes = false;
    // Editor에서 스키마가 지금보다 새면 읽기 전용으로 계속할지다(거짓이면
    // Unsupported·NewerVersion).
    bool allowNewerReadOnly = false;
    // 로그에 쓰는 본문 종류 이름이다(예: "Level body", "Prefab body").
    StringView label = "World body";
    // null이 아니면 실패의 에셋 진단 코드를 받는다(CorruptPackage·UnsupportedVersion·
    // NewerVersion — 그 밖의 실패는 None).
    AssetDiagnosticCode* diagnostic = nullptr;
};

// 표 판정 결과다.
struct WorldBodyTableCheck {
    explicit WorldBodyTableCheck(Allocator& allocator) noexcept
        : changedDefaults(allocator), skippedTypes(allocator), vanished(allocator),
          unregisteredTypes(allocator) {
    }

    // 판정한 구성이다(WorldBodyLoadOptions::judged가 해석 구성과 대조한다).
    ClassDefaultsConfiguration configuration = ClassDefaultsConfiguration::Cooked;
    // Editor에서 스키마가 지금보다 새다(allowNewerReadOnly일 때만 참).
    bool readOnly = false;
    // Editor에서 기본값 지문이 저장 때와 다른 타입이다(클래스 기본값은 그 타입, subobject 기본값은
    // 소유 타입 — TypeId 정렬).
    Array<TypeId> changedDefaults;
    // 등록되지 않아 건너뛸 타입이다(skipUnknownTypes일 때만, TypeId 정렬). vanished가 있으면 사라진
    // 선언 subobject만 쓰는 타입도 들어 있다(ValidateWorldBody가 노드를 보고 뺀다).
    Array<TypeId> skippedTypes;
    // Editor에서 소유 타입이 더는 선언하지 않는 선언 subobject 행이다(Docs/Design/Prefab/
    // 39-VanishedSubobjects.ko.md 16.46절 — 본문은 그 노드 없이 열린다). 표 순서다.
    Array<WorldBodySubobject> vanished;
    // vanished가 있어 판정을 미룬 미등록 타입이다(skipUnknownTypes가 거짓일 때만, TypeId 정렬).
    // 사라진 선언 subobject의 타입일 수 있다. 만들 노드가 쓰면 ValidateWorldBody가 NotFound다.
    Array<TypeId> unregisteredTypes;
};

// tables를 지금 등록과 대조한다(registry 없이 TypeRegistry만 — 어느 스레드나). 오류(진단 코드는
// options.diagnostic):
// - 표 정렬·중복 위반: CorruptData(CorruptPackage).
// - subobject 행의 소유 타입이 그 subobject를 선언하지 않음(클래스에서 선언을 지웠다): Cooked는
//   Unsupported(UnsupportedVersion — 다시 쿠킹, Log Error), Editor는 계속(vanished).
// - 표의 타입이 등록되지 않음: NotFound(그 TypeId를 Log Error로 남긴다). Editor에서 vanished가
//   있으면 미룬다(unregisteredTypes).
// - 저장 스키마가 지금보다 낮음: Cooked는 Unsupported(UnsupportedVersion — 다시 쿠킹), Editor는
//   그 타입 등록 migrate(RuntimeTypeOps::migrate)가 있으면 계속(graph 로드가 노드마다 올린다),
//   없으면 Unsupported(UnsupportedVersion). 둘 다 원인을 Log Error로 남긴다.
// - 저장 스키마가 지금보다 높음: Cooked는 Unsupported(UnsupportedVersion), Editor는
//   allowNewerReadOnly면 읽기 전용으로 계속, 아니면 Unsupported(NewerVersion).
// - 기본값 지문이 다름: Cooked는 Unsupported(UnsupportedVersion), Editor는 계속(changedDefaults와
//   Log Warning).
// - 기본값 레코드 실패(타입 계약 위반): 그 진단 오류. 할당 실패 OutOfMemory.
//
// 사용 예(본문을 읽지 않고 표만 판정 — 프리팹 해석 키):
//   WorldBodyTableOptions options;
//   options.configuration = ClassDefaultsConfiguration::Cooked;
//   options.label = "Prefab body";
//   WorldBodyTableCheck check(allocator);
//   if (auto done = CheckWorldBodyTables(allocator, types, tables, options, check); !done) {
//       return done;
//   }
ROCKS_WORLDBODY_API Result<void> CheckWorldBodyTables(Allocator& allocator, TypeRegistry& types,
                                                      const WorldBodyTables& tables,
                                                      const WorldBodyTableOptions& options,
                                                      WorldBodyTableCheck& out) noexcept;

// 해석 옵션이다.
struct WorldBodyLoadOptions {
    // 본문 graph 한도다(본문 종류마다 다르다).
    ObjectGraphLimits limits;
    // 지문 판정 구성이다: Editor는 기본값 지문이 다르면 진단하고 열고, 스키마가 더 새면 읽기
    // 전용(hooks 필요)이다. Cooked는 정확히 일치해야 한다(다르면 UnsupportedVersion — 다시 쿠킹).
    ClassDefaultsConfiguration configuration = ClassDefaultsConfiguration::Cooked;
    // 함수 없는 이벤트 바인딩을 보존할지다(편집기 true, 게임 false — ObjectGraph.h).
    bool keepUnresolvedEventBindings = false;
    // graph 진단·Soft 수집을 받는다. Editor 읽기 전용(새 스키마) 해석에는 있어야 한다.
    FieldCodecHooks* hooks = nullptr;
    // 참이면 등록되지 않은 노드 타입의 객체(와 그 Outer 자손·그것을 Required 단일 참조로 가리키는
    // 객체)를 건너뛰고 연다(LP9 — graph skipUnknownNodeTypes). 미등록 타입 표 행은 판정하지 않고
    // Warning을 남긴다(거짓이면 미등록 타입은 NotFound).
    bool skipUnknownTypes = false;
    // 형이 바뀐 저장 필드 정책이다(graph decode 정책 retypedField — Docs/Design/ScriptRuntime/
    // 39-EI6f3c.ko.md 32.131절 c2-D4). SkipAndReport면 hooks가 있어야 한다(없으면 InvalidArgument).
    // 레벨 편집 열기만 SkipAndReport를 주고 hooks로 센다. 쿠킹·게임 본문은 Reject다.
    RetypedFieldPolicy retypedField = RetypedFieldPolicy::Reject;
    // 등록되지 않은 형식을 쓰는 InstancedStruct·PropertyBag 값의 정책이다(graph decode 정책
    // unknownStructType). ReportAndClear면 그 값만 비우고 Warning을 남긴다(ClearedStructs가 수다).
    // 본문을 다시 쓰는 쿠킹과 도구는 값을 조용히 잃지 않게 Reject를 쓴다(LevelPackage 2.5절).
    UnknownStructTypePolicy unknownStructType = UnknownStructTypePolicy::Reject;
    // 로그에 쓰는 본문 종류 이름이다.
    StringView label = "World body";
    // null이 아니면 단계 실패의 에셋 진단 코드를 받는다(CorruptPackage·UnsupportedVersion·
    // NewerVersion — 그 밖의 실패는 None).
    AssetDiagnosticCode* diagnostic = nullptr;
    // 검증만 하고 적용하지 않는 필드 플래그다(graph decode 정책 skippedFlags — 프리팹 spawn은
    // DuplicateTransient | NonTryoutDuplicateTransient, Docs/Design/Prefab 11.3절). 그 필드는
    // 생성자 값을 지킨다. EditorOnly 제외(Cooked)와 겹치면 Begin이 진단 없이 InvalidArgument다.
    uint32 skippedFlags = 0;
    // null이 아니면 Begin이 CheckWorldBodyTables를 부르지 않고 이 판정(같은 tables·configuration의
    // 앞선 결과 — 프리팹 원형의 해석 때 판정)을 쓴다(Docs/Design/Prefab 12.3절). 판정이 tables와
    // 같은 표의 것인지는 호출자 계약이다(타입 등록이 그 사이 바뀌지 않게 TypeLease를 쥔다).
    // readOnly인 판정, configuration이 다른 판정, skipUnknownTypes와 함께 주면 InvalidArgument다.
    // Begin이 끝나면 더 쓰지 않는다.
    const WorldBodyTableCheck* judged = nullptr;
    // 외부 참조 i의 선언 타입이다(i − 1 위치 — graph ObjectGraphInput::importTypes로 넘긴다, 프리팹
    // 부분 그래프 Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 W4). 외부 참조 없는
    // 본문은 빈다. 수가 외부 참조 수와 다르면 graph Validate의 InvalidArgument라 본문 손상
    // CorruptData·CorruptPackage다(import 표와 본문이 어긋남 — 쿠킹 데이터 손상). Stage가 사는
    // 동안 유효해야 한다.
    Span<const TypeId> importTypes{};
    // 건너뛸 노드 표지다(graph ObjectGraphLoadOptions::skipNodes에 그대로 넘긴다 — 프리팹 노드
    // 삭제, Docs/Design/Prefab 13.5절). 비면 끈다. 길이가 노드 수와 다르거나 선언 subobject 노드를
    // 직접 표지하면 Validate가 InvalidArgument다(본문 손상 CorruptData가 아니다 — 길이는 graph
    // Validate 전에 NodeTable로 대조한다). Stage가 사는 동안 유효해야 한다.
    Span<const uint8> skipNodes{};
    // null이 아니면 StageWorldBodyObjects(CommitWorldBody 포함)가 필드 적용 뒤·Required 검사 전에
    // 부른다(Docs/Design/Prefab 13.5절 — 프리팹 override를 staged 객체에 쓰는 자리). nodes는 노드
    // handle이다(건너뛴 노드 자리는 null). 실패하면 그 오류로 transaction을 고정하고 Stage가 그
    // 오류로 실패한다. afterApplyUser는 그대로 넘긴다.
    Result<void> (*afterApply)(ConstructionContext&, Span<const ObjectHandle> nodes,
                               void* user) noexcept = nullptr;
    void* afterApplyUser = nullptr;
    // 만들지 않은 노드나 null import를 가리켜 비운 참조마다 부른다(graph
    // ObjectGraphLoadOptions::droppedReference에 그대로 넘긴다).
    Result<void> (*droppedReference)(const GraphDroppedReference& dropped,
                                     void* user) noexcept = nullptr;
    void* droppedReferenceUser = nullptr;
};

// CommitWorldBody가 Commit 전에 부르는 콜백이다(LP 6.9절 — 클러스터 가입). null이면 부르지 않는다.
// nodes의 건너뛴 노드(skipUnknownTypes) 자리는 null handle이다.
struct WorldBodyPrepare {
    Result<void> (*prepare)(ConstructionContext&, Span<const ObjectHandle> nodes,
                            void* user) noexcept = nullptr;
    void* user = nullptr;
};

// 해석 중인 본문 하나다. BeginWorldBody가 만들고 단계 함수가 쓴다. 입력 byte와 registry·types는
// Stage보다 오래 살아야 한다.
class ROCKS_WORLDBODY_API WorldBodyStage {
public:
    // skipUnknownTypes거나 모르는 형식의 값을 비우면 graph 옵션의 hooks 자리에 건너뛰기 hook을
    // 둔다(호출자 hook은 그 안으로 넘긴다). skipUnknownTypes면 skipUnknownNodeTypes도 켠다.
    WorldBodyStage(Allocator& allocator, ObjectRegistry& registry, TypeRegistry& types,
                   const ObjectAccessContext& access, Span<const uint8> bytes,
                   const ObjectGraphLoadOptions& options, bool skipUnknownTypes,
                   StringView label) noexcept;
    WorldBodyStage(const WorldBodyStage&) = delete;
    WorldBodyStage& operator=(const WorldBodyStage&) = delete;

    // Editor 해석에서 본문 스키마가 지금 등록보다 새면 참이다(열기만 — 저장은 NewerVersion 거부).
    bool ReadOnly() const noexcept {
        return readOnly_;
    }

    // Editor 해석에서 기본값 지문이 저장 때와 다른 타입이다(진단용, TypeId 정렬).
    Span<const TypeId> ChangedDefaultTypes() const noexcept {
        return changedDefaults_.View();
    }

    // 등록되지 않아 건너뛴 노드의 타입이다(skipUnknownTypes, TypeId 정렬). 어느 플러그인의 타입인지
    // 알릴 때 쓴다(Docs/Design/BuildTargets 3.15절 BD64). 사라진 선언 subobject만 쓰는 타입은 들지
    // 않는다(Validate 뒤).
    Span<const TypeId> SkippedTypes() const noexcept {
        return skippedTypes_.View();
    }

    // 해석이 쓰는 allocator다.
    Allocator& GetAllocator() const noexcept {
        return allocator_;
    }

    // 해석하는 본문 byte다(BeginWorldBody가 받은 것 — 호출자 소유).
    Span<const uint8> Bytes() const noexcept {
        return bytes_;
    }

    // 본문 노드 수다(Validate 전 0).
    usize NodeCount() const noexcept {
        return graph_.NodeCount();
    }

    // Commit 뒤의 노드 handle이다(local ID − 1 위치 — 건너뛴 노드 자리는 null, Stage가 살아 있는
    // 동안 유효하다).
    Span<const ObjectHandle> Nodes() const noexcept {
        return graph_.Nodes();
    }

    // node 위치(local ID − 1)의 graph 노드 요약이다(ObjectGraphStage::NodeSummary — Validate 성공
    // 전이나 범위 밖은 InvalidArgument). 프리팹 spawn이 삭제 노드 참조 수(removedReferences)를
    // 읽는다.
    Result<GraphNodeSummary> NodeSummary(usize node) const noexcept {
        return graph_.NodeSummary(node);
    }

    // Validate가 타입이 등록되지 않아 건너뛴 노드 수다(skipUnknownTypes — LP9). 사라진 선언
    // subobject는 세지 않는다(VanishedNodes).
    uint32 SkippedNodes() const noexcept {
        return skipHooks_.skipped;
    }

    // Validate가 형식이 등록되지 않아 비운 값의 수다(WorldBodyLoadOptions::unknownStructType).
    uint32 ClearedStructs() const noexcept {
        return skipHooks_.cleared;
    }

    // 소유 클래스가 더는 선언하지 않아 만들지 않은 선언 subobject 노드의 번호다(local ID − 1,
    // 오름차순 — 그 Outer 자손은 들지 않는다). Editor 해석에서만 생긴다. 파일은 그대로이므로 선언을
    // 되돌리고 다시 열면 값이 돌아오고, 저장하면
    // 사라진다(Docs/Design/Prefab/39-VanishedSubobjects.ko.md 16.46.2절). Validate 성공 전에는 비어
    // 있다.
    Span<const uint32> VanishedNodes() const noexcept {
        return vanishedNodes_.View();
    }

private:
    friend struct WorldBodyAccess;

    // 소유 클래스 하나에서 사라진 선언 subobject의 알림 내용이다. object는 첫 번째 것을 가진 객체의
    // 이름이고(본문 byte 안) component는 그 Record 머리의 타입이다.
    struct VanishedNotice {
        TypeId owner{};
        uint32 count = 0;
        StringView object{};
        TypeId component{};
        Guid subobject{};
    };

    // 사라진 부분을 가리키다 비게 된 필수 필드 하나다.
    struct EmptiedField {
        uint32 node = 0;
        TypeId type{};
        Guid field{};
    };

    // 건너뛰기 때 graph에 주는 hook이다: 타입이 없어 건너뛴 UnknownNodeSkipped를 세고 모든 호출을
    // 호출자 hook(없으면 기본 동작)으로 넘긴다. Validate 스레드 하나가 쓴다.
    class SkipHooks final : public FieldCodecHooks {
    public:
        Result<void> Report(const FieldDiagnostic& diagnostic) noexcept override {
            if (diagnostic.kind == FieldDiagnosticKind::UnknownNodeSkipped &&
                diagnostic.value != UnknownNodeSkippedSubobject) {
                ++skipped;
            }

            if (diagnostic.kind == FieldDiagnosticKind::UnknownStructType) {
                if (cleared++ == 0) {
                    clearedOwner = diagnostic.objectType;
                    clearedField = diagnostic.path.IsEmpty() ? Guid{} : diagnostic.path[0].fieldId;
                }
            }

            // 사라진 노드를 가리키던 필수 필드다(Docs/Design/Prefab/39-VanishedSubobjects.ko.md
            // 16.46.2절 V9). 원래 비어 있던 필드는 알리지 않는다.
            if (diagnostic.kind == FieldDiagnosticKind::RequiredMissing && stage != nullptr &&
                !stage->vanishedNodes_.IsEmpty() && !diagnostic.path.IsEmpty()) {
                auto summary = stage->NodeSummary(diagnostic.objectIndex);
                if (summary && summary.Value().removedReferences != 0) {
                    const EmptiedField field{diagnostic.objectIndex, diagnostic.objectType,
                                             diagnostic.path[0].fieldId};
                    if (auto noted = stage->emptiedFields_.TryPushBack(field); !noted) {
                        return noted;
                    }
                }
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

        Result<Guid> SubstituteTextId(Guid id) noexcept override {
            return user != nullptr ? user->SubstituteTextId(id) : Result<Guid>::Success(id);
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
        WorldBodyStage* stage = nullptr;
        uint32 skipped = 0;
        // 비운 값의 수와 첫 번째 것의 객체 타입, 필드다.
        uint32 cleared = 0;
        TypeId clearedOwner{};
        Guid clearedField{};
    };

    Allocator& allocator_;
    TypeRegistry& typeRegistry_;
    Span<const uint8> bytes_;
    StringView label_;
    // graph_보다 먼저 만든다(graph 옵션이 가리킨다).
    SkipHooks skipHooks_;
    // Reject가 거부한 첫 형이 바뀐 필드다(graph 정책 rejectedRetype — Validate 실패의 원인 로그,
    // Docs/Design/ScriptRuntime/39-EI6f3c.ko.md 32.131절 c2-D9).
    RetypedFieldNote retypedNote_;
    ObjectGraphStage graph_;
    Array<WorldBodyType> types_;
    Array<WorldBodySubobject> subobjects_;
    Array<TypeId> changedDefaults_;
    Array<TypeId> skippedTypes_;
    // 표 판정이 미룬 미등록 타입이다(WorldBodyTableCheck::unregisteredTypes — 실패 원인 로그).
    Array<TypeId> unregisteredTypes_;
    Array<uint32> vanishedNodes_;
    Array<VanishedNotice> vanishedNotices_;
    Array<EmptiedField> emptiedFields_;
    AssetDiagnosticCode* diagnostic_ = nullptr;
    // 필드 적용 뒤·Required 검사 전 콜백이다(WorldBodyLoadOptions::afterApply).
    Result<void> (*afterApply_)(ConstructionContext&, Span<const ObjectHandle>,
                                void*) noexcept = nullptr;
    void* afterApplyUser_ = nullptr;
    // 노드 삭제 표지와 graph 한도다(Validate가 표지 길이를 노드 수와 먼저 대조한다).
    Span<const uint8> skipNodes_;
    Span<const TypeId> importTypes_;
    ObjectGraphLimits limits_;
    bool readOnly_ = false;
    // 표 판정에 사라진 선언 subobject 행이 있어 skippedTypes_의 알림을 Validate로 미뤘는지다.
    bool deferredTypeNotice_ = false;
    bool validated_ = false;
    // 3단계 나누기를 어디까지 지났는지다(Create → Apply → Required — 순서 어김·두 번 부르기 거부).
    // staged_는 Required까지 지났는지다(FinishWorldBodyCommit의 조건). failed_는 단계 하나가
    // 실패했는지다(그 뒤 단계·Finish 거부).
    bool created_ = false;
    bool applied_ = false;
    bool staged_ = false;
    bool finished_ = false;
    bool failed_ = false;
};

// 1단계(소유 스레드): CheckWorldBodyTables로 표를 판정하고(allowNewerReadOnly = hooks 있음 —
// options.judged가 있으면 그 판정을 쓴다) Stage를 만든다. 오류는 CheckWorldBodyTables와 같다.
// readOnly인 judged는 InvalidArgument다.
ROCKS_WORLDBODY_API Result<UniquePtr<WorldBodyStage>>
BeginWorldBody(Allocator& allocator, ObjectRegistry& registry, TypeRegistry& types,
               const ObjectAccessContext& access, Span<const uint8> bytes,
               const WorldBodyTables& tables, const WorldBodyLoadOptions& options) noexcept;

// 2단계(어느 스레드): graph Validate 뒤 노드 타입 집합·버전·선언 subobject (소유 타입, Guid) 집합이
// 표와 같은지 본다(다르면 CorruptData·CorruptPackage). Editor 해석은 소유 클래스가 더는 선언하지
// 않는 선언 subobject 노드와 그 Outer 자손을 건너뛴다(VanishedNodes — 그 노드를 가리키던 참조는
// null이 되고 FinishWorldBodyCommit이 소유 클래스마다 Warning을 남긴다). 두 번 부르면
// InvalidArgument. 오류: graph Validate의 오류(byte 손상 InvalidArgument·Overflow는
// CorruptData·CorruptPackage로 바꾼다), 삭제 표지(skipNodes) 길이가 노드 수와 다름·선언 subobject
// 노드 직접 표지 InvalidArgument(graph Validate 전에 NodeTable로 본다 — 진단 코드 None).
ROCKS_WORLDBODY_API Result<void> ValidateWorldBody(WorldBodyStage& stage) noexcept;

// 3단계(소유 스레드): transaction에 본문 객체를 만들고 rootNodes(노드 번호 — 0부터)를 root로
// 공개한다 — 생성·적용·Required 검사·prepare·Commit(roots, out)·이벤트 바인딩. WorldOnly 생성 키는
// transaction의 것이다. 실패하면 transaction은 그 오류로 고정되고 호출자가 Rollback한다(공개하지
// 않는다). 오류: Validate 전, out 길이가 rootNodes와 다름, root 번호가 비었거나 범위 밖·중복·Outer
// 있는 노드·건너뛴 노드 InvalidArgument, graph 단계·prepare·Commit의 오류.
ROCKS_WORLDBODY_API Result<void> CommitWorldBody(WorldBodyStage& stage,
                                                 ConstructionContext& transaction,
                                                 Span<const uint32> rootNodes,
                                                 Span<RootRef<Object>> out,
                                                 const WorldBodyPrepare& prepare) noexcept;

// 사라진 선언 subobject 가지에서 건너뛴 노드 하나다(CollectVanishedWorldBodyNodes).
struct WorldBodyVanishedNode {
    // 노드 Record의 타입이다. 지금 등록되어 있지 않을 수 있다.
    TypeId type{};
    // 그 가지를 가졌던 살아 있는 객체다(가장 가까운 Outer — Actor나 Component).
    ObjectHandle owner{};
};

// 사라진 선언 subobject 노드(WorldBodyStage::VanishedNodes)와 그 Outer 자손을 모두 out에 담는다
// (out의 이전 내용은 지운다). 본문 밖에 따로 저장한 데이터가 사라진 노드의 것인지 가를 때 쓴다
// (Docs/Design/Prefab/39-VanishedSubobjects.ko.md 16.46.5절). 노드를 만든 뒤(Commit·Create 뒤)에
// 부른다. 오류: 노드를 만들기 전 InvalidArgument, 할당 실패.
//
// 사용 예:
//   Array<WorldBodyVanishedNode> nodes(allocator);
//   if (auto read = CollectVanishedWorldBodyNodes(*stage, nodes); !read) { ... }
ROCKS_WORLDBODY_API Result<void>
CollectVanishedWorldBodyNodes(const WorldBodyStage& stage,
                              Array<WorldBodyVanishedNode>& out) noexcept;

// 3단계 나누기 1(소유 스레드): transaction에 본문 객체를 만들고 필드를 적용하고(afterApply가 있으면
// 그 뒤에 부른다) Required를 본다 (root 검사·Commit 없이). 반환 view는 노드 handle(Stage의
// Nodes()와 같다 — 건너뛴 노드 자리는 null)이며 호출자가 prepare와 root 고르기에 쓴다. 한
// transaction에 Stage 여럿을 올릴 수 있다. 실패하면 transaction은 그 오류로 고정되고(다른 본문도
// 공개되지 않는다) 호출자가 Rollback한다. 실패한 Stage는 다시 쓰지 않는다(새 Stage를 만든다).
//
// 사용 예(인스턴스 둘을 한 번에 공개):
//   auto first = StageWorldBodyObjects(*a, transaction);    // a·b는 Validate한 Stage
//   auto second = StageWorldBodyObjects(*b, transaction);
//   const ObjectHandle roots[] = {first.Value()[0], second.Value()[0]};
//   RootRef<Object> held[2];
//   if (auto committed = transaction.Commit(roots, held); !committed) { ... }
//   (void)FinishWorldBodyCommit(*a);
//   (void)FinishWorldBodyCommit(*b);
//
// 오류: Validate 전·두 번째 호출 InvalidArgument(transaction 고정), graph 생성·적용·Required의
// 오류.
ROCKS_WORLDBODY_API Result<Span<const ObjectHandle>>
StageWorldBodyObjects(WorldBodyStage& stage, ConstructionContext& transaction) noexcept;

// StageWorldBodyObjects를 셋으로 나눈
// 것이다(Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 W1 — 한 transaction에 올린
// 본문들이 서로를 import로 가리킬 때: 모든 본문의 객체를 먼저 만들고 필드를 적용한다). 차례로
// Create → Apply → Required를 부르며, 셋을 imports 없이 부른 것이 StageWorldBodyObjects와 같다.
// 실패는 모두 transaction을 그 오류로 고정하고 Stage는 다시 쓰지 않는다(실패 뒤의 단계와
// FinishWorldBodyCommit은 InvalidArgument). 순서를 어기거나 두 번 부르면
// InvalidArgument(transaction 고정)다.
//
// 사용 예(본문 a·b가 서로를 가리킴 — import 표는 상대 노드 handle):
//   auto nodesA = CreateWorldBodyObjects(*a, transaction);
//   auto nodesB = CreateWorldBodyObjects(*b, transaction);
//   (void)ApplyWorldBodyFields(*a, transaction, importsOfA);   // nodesB의 handle들
//   (void)ApplyWorldBodyFields(*b, transaction, importsOfB);
//   (void)CheckWorldBodyRequired(*a, transaction);
//   (void)CheckWorldBodyRequired(*b, transaction);
//
// Create(소유 스레드): 객체를 만든다. 반환 view는 노드 handle이다(Stage의 Nodes() — 건너뛴 노드
// 자리는 null). 오류: Validate 전·두 번째 호출 InvalidArgument, graph 생성의 오류.
ROCKS_WORLDBODY_API Result<Span<const ObjectHandle>>
CreateWorldBodyObjects(WorldBodyStage& stage, ConstructionContext& transaction) noexcept;

// Apply(소유 스레드): 필드를 적용한다(외부 참조 i는 imports[i − 1] — 생존 객체·같은 transaction
// 객체·null(미해결 — 그 값은 null), graph ApplyFields 규칙). options.afterApply가 있으면 그 뒤에
// 부른다. 오류: Create 전·두 번째 호출 InvalidArgument, graph ApplyFields의 오류(imports 수가 외부
// 참조 수와 다름 InvalidArgument 등), afterApply의 오류.
ROCKS_WORLDBODY_API Result<void> ApplyWorldBodyFields(WorldBodyStage& stage,
                                                      ConstructionContext& transaction,
                                                      Span<const ObjectHandle> imports) noexcept;

// Required(소유 스레드): Required 실효 값을 본다. 지나면 FinishWorldBodyCommit을 부를 수 있다.
// 오류: Apply 전·두 번째 호출 InvalidArgument, graph CheckRequired의 오류.
ROCKS_WORLDBODY_API Result<void> CheckWorldBodyRequired(WorldBodyStage& stage,
                                                        ConstructionContext& transaction) noexcept;

// node 위치 노드 값 가운데 importMask[i − 1]가 0이 아닌 외부 참조 i를 가리키는 참조 값 수다(graph
// ObjectGraphStage::CountImportReferences — 16.38.1절 W3). 프리팹 spawn이 삭제된 import 대상을
// 가리키는 참조 수를 경고에 쓴다. 건너뛴 노드는 0이다. Stage는 Validate 뒤 어느 단계든 된다.
//
// 사용 예(외부 참조 2가 삭제된 노드를 가리킴):
//   const uint8 mask[] = {0, 1, 0};   // 외부 참조 수만큼
//   auto removed = CountWorldBodyImportReferences(*stage, node, mask);
//   if (removed && removed.Value() != 0) { /* 경고 */ }
//
// 오류: Validate 전·범위 밖·mask 길이가 외부 참조 수와 다름 InvalidArgument.
ROCKS_WORLDBODY_API Result<uint32>
CountWorldBodyImportReferences(const WorldBodyStage& stage, usize node,
                               Span<const uint8> importMask) noexcept;

// 3단계 나누기 2(소유 스레드, transaction.Commit 성공 뒤): 이벤트 바인딩을 연결하고 건너뛴 노드
// Warning을 남긴다. 오류: Stage 전·단계 실패 뒤·성공한 뒤 다시 부름 InvalidArgument, 이벤트
// 바인딩의 오류(Commit 전이면 InvalidArgument — 객체가 공개됐으면 정리는 호출자 몫,
// World::DiscardUnadopted).
ROCKS_WORLDBODY_API Result<void> FinishWorldBodyCommit(WorldBodyStage& stage) noexcept;

} // namespace rocks
