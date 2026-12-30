#pragma once

#include <AssetRuntime/BulkData.h>
#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Core/Hash/ContentHash.h>
#include <Object/ObjectRefArray.h>
#include <Object/SoftObjectRef.h>
#include <Prefab/PrefabOverride.h>
#include <Prefab/PrefabPlacement.h>
#include <World/LevelExpandedReference.h>
#include <WorldBody/WorldBodyTypes.h>

// 프리팹 패키지의 대표 에셋이다(Docs/Design/Prefab 3.6절·11.4절 — UE packed level actor·블루프린트
// 컴포넌트 템플릿 대응). 원형의 Actor·Component는 패키지 export가 아니라 body(graph v2 byte —
// 패키지 안 bulk)의 값이다. 모든 필드는 ReadOnly다(저장 단계만 쓴다). variant는 기준 prefab과
// 차이(base·overrides), 중첩은 본문 밖 배치 기록(nested)과 본문에서 중첩 노드로 가는 참조
// 행(crossReferences)이다(Docs/Design/Prefab/12-Pf6NestingVariant.ko.md 15.3절 — 모양 규칙은
// ValidatePrefabComposition).
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
namespace rocks {

// 원형 노드의 종류다(body NodeTable의 노드 종류와 짝).
ROCKS_ENUM()
enum class PrefabNodeKind : uint8 {
    // 원형이 만든 노드(Actor·Actor가 더한 Component)다.
    Object = 0,
    // 선언 subobject(graph 노드 종류 1과 같다)다.
    ClassSubobject = 1
};

// 원형 노드 하나의 정보다(body 노드 순서와 같은 순서 — ValidatePrefabNodeInfo가 대조한다).
ROCKS_STRUCT()
struct PrefabNodeInfo {
    ROCKS_GENERATED_BODY()

    // NodeGuid다(3.4절 — Actor는 entityGuid, 선언 subobject는 소유 노드 NodeGuid에서 파생, 나머지는
    // 편집 세션이 기억한 값).
    ROCKS_PROPERTY() Guid node;
    ROCKS_PROPERTY() PrefabNodeKind kind = PrefabNodeKind::Object;
    // ClassSubobject면 SubobjectGuid, 아니면 0이다.
    ROCKS_PROPERTY() Guid subobject;
};

// 본문 노드에서 중첩 노드로 가는 객체 참조 행 하나다(15.3절 P6-D7 — UE에는 없는 자리: 중첩 노드는
// 본문에 없어 인코더가 그 자리를 null로 쓴다). 해석이 펼친 뒤 그 자리에 대상 노드를 넣는다.
//
// 필드:
// - referrer: 참조 주체의 본문 노드 번호(0부터 — objectCount 미만)다.
// - path: referrer 안 강한·weak 참조 자리의 경로다(1..MaxPropertyPathSteps(17) 단계 — 리플렉션
//   속성은 리터럴만 받는다).
// - target: 대상 노드다(instancePath 첫 원소가 nested의 NodeGuid, 길이 1..MaxPrefabNestingDepth).
ROCKS_STRUCT()
struct PrefabCrossReference {
    ROCKS_GENERATED_BODY()

    explicit PrefabCrossReference(Allocator& allocator) noexcept
        : path(allocator), target(allocator) {
    }

    ROCKS_PROPERTY() uint32 referrer = 0;
    ROCKS_PROPERTY(MaxElements = 17) Array<LevelExpandedReferenceStep> path;
    ROCKS_PROPERTY() PrefabNodeAddress target;
};

// 주소 별칭 하나다(Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.6절 U14 — 편집 세션이 중첩
// 인스턴스를 풀어 본문으로 만든 노드의 옛 주소). 원형 찾기(PrefabArchetype::FindNode)는 정상 주소가
// 없을 때 from을 이 prefab 본문 노드 to로 잇는다 — 다른 곳에 저장된 옛 주소가 고아가 되지 않는다.
//
// 필드:
// - from: 옛 주소다(경로가 비지 않는다 — 풀린 중첩 NodeGuid로 시작, MaxPrefabNestingDepth 이하).
// - to: 대상 노드의 NodeGuid다.
// - toPath: 대상 노드의 경로다(Docs/Design/Prefab/25-Pf7e3c2Session.ko.md 16.33.16절 S12). 비면
//   이 prefab 본문 노드이고, 아니면 이 prefab 중첩 배치(toPath[0])로 시작하는 경로다(한 층 풀기가
//   남긴 중첩 J로 간 빈 경로 노드 — ([N], G) → ([J], G)). 원소에 빈 Guid가 없고 길이는
//   MaxPrefabNestingDepth − 1 이하다.
ROCKS_STRUCT()
struct PrefabNodeAlias {
    ROCKS_GENERATED_BODY()

    explicit PrefabNodeAlias(Allocator& allocator) noexcept : from(allocator), toPath(allocator) {
    }

    ROCKS_PROPERTY() PrefabNodeAddress from;
    ROCKS_PROPERTY() Guid to;
    ROCKS_PROPERTY(MaxElements = 15) Array<Guid> toPath;
};

// 접두 별칭 하나다(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.12절 — 편집 세션이 중첩
// 인스턴스 N을 한 층 풀어 그 직속 층 M이 이 prefab의 새 중첩 배치 M'이 됐다). 원형 찾기
// (PrefabArchetype::FindNode)는 정상 주소·노드 별칭으로 찾지 못한 주소의 경로 앞부분이 from이면
// 그 부분을 [to]로 바꿔 다시 찾는다 — 다른 곳에 저장된 옛 주소 ([N, M] ++ p, X)가 ([M'] ++ p, X)로
// 이어진다.
//
// 필드:
// - from: 옛 경로 접두다(길이 2..MaxPrefabNestingDepth, 원소에 빈 Guid 없음).
// - to: 이 prefab 중첩 배치(nested)의 instanceGuid다.
ROCKS_STRUCT()
struct PrefabPathAlias {
    ROCKS_GENERATED_BODY()

    explicit PrefabPathAlias(Allocator& allocator) noexcept : from(allocator) {
    }

    ROCKS_PROPERTY(MaxElements = 16) Array<Guid> from;
    ROCKS_PROPERTY() Guid to;
};

// 쿠킹 원형의 경로 행 하나다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C1 — 펼친 원형 경로
// 행 PrefabArchetypePath와 같은 뜻). 0번 행은 빈 경로다.
//
// 필드:
// - path: 중첩 인스턴스 NodeGuid 사슬(바깥부터, MaxPrefabNestingDepth 이하)이다.
// - entityPath: Entity 경로다(비면 path와 같다, MaxPrefabEntityPathDepth 이하).
// - transforms: path 원소마다 그 중첩 노드의 transform이다(path와 같은 길이).
// - prefab: 경로 끝 중첩 배치의 prefab이다(빈 경로는 빈 id). AssetId 값(표지)이라 의존이 아니다 —
//   쿠킹 패키지는 기준·중첩 prefab을 import하지 않는다.
ROCKS_STRUCT()
struct PrefabCookedPath {
    ROCKS_GENERATED_BODY()

    explicit PrefabCookedPath(Allocator& allocator) noexcept
        : path(allocator), entityPath(allocator), transforms(allocator) {
    }

    ROCKS_PROPERTY(MaxElements = 16) Array<Guid> path;
    ROCKS_PROPERTY(MaxElements = 64) Array<Guid> entityPath;
    ROCKS_PROPERTY(MaxElements = 16) Array<Transform> transforms;
    ROCKS_PROPERTY() AssetId prefab;
};

// 쿠킹 원형의 주소 별칭 하나다(16.37.2절 C1): 옛 주소 from → 정규 주소 to. 펼친 원형의 별칭을
// 쿠커가 그대로 쓴다(대상이 있는 것만).
ROCKS_STRUCT()
struct PrefabCookedAlias {
    ROCKS_GENERATED_BODY()

    explicit PrefabCookedAlias(Allocator& allocator) noexcept : from(allocator), to(allocator) {
    }

    ROCKS_PROPERTY() PrefabNodeAddress from;
    ROCKS_PROPERTY() PrefabNodeAddress to;
};

// 쿠킹 원형의 접두 별칭 하나다(16.37.2절 C1): 옛 경로 접두 from(2..MaxPrefabNestingDepth) → 경로
// to(from보다 짧다).
ROCKS_STRUCT()
struct PrefabCookedPathAlias {
    ROCKS_GENERATED_BODY()

    explicit PrefabCookedPathAlias(Allocator& allocator) noexcept : from(allocator), to(allocator) {
    }

    ROCKS_PROPERTY(MaxElements = 16) Array<Guid> from;
    ROCKS_PROPERTY(MaxElements = 16) Array<Guid> to;
};

// 쿠킹 원형 본문의 부분 그래프 하나다(Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E6 —
// 펼친 원형 그래프 PrefabArchetypeGraph와 같은 뜻). 그래프 byte는 PrefabAsset::body bulk 안에
// 그래프 순서로 이어 있다.
//
// 필드:
// - byteCount: 이 그래프 byte 수다(1..MaxPrefabBodyBytes — 합 = body 크기).
// - nodeCount: 이 그래프 노드 수다(1..MaxPrefabNodes — 합 = objectCount). 그래프 구간은 앞
//   그래프 끝에서 이어진다.
// - types·subobjects: 이 그래프 본문의 타입·subobject 지문 표다(정렬 — 모든 그래프 표의 합집합이
//   PrefabAsset::bodyTypes·bodySubobjects다).
// - imports: 이 그래프 외부 참조 slot마다 가리키는 원형 노드 번호다(slot 순 — 다른 그래프 노드
//   이거나 PrefabGraphImportNone). 수는 그래프 byte의 외부 참조 수와 같다. MaxElements는
//   MaxPrefabGraphImports와 같다.
ROCKS_STRUCT()
struct PrefabCookedGraph {
    ROCKS_GENERATED_BODY()

    explicit PrefabCookedGraph(Allocator& allocator) noexcept
        : types(allocator), subobjects(allocator), imports(allocator) {
    }

    ROCKS_PROPERTY() uint32 byteCount = 0;
    ROCKS_PROPERTY() uint32 nodeCount = 0;
    ROCKS_PROPERTY() Array<WorldBodyType> types;
    ROCKS_PROPERTY() Array<WorldBodySubobject> subobjects;
    ROCKS_PROPERTY(MaxElements = 65536) Array<uint32> imports;
};

// 저장한 값에서 모은 색인 태그 하나다(Docs/Design/Prefab 16.44절).
ROCKS_STRUCT()
struct PrefabRecordTag {
    ROCKS_GENERATED_BODY()

    explicit PrefabRecordTag(Allocator& allocator) noexcept : key(allocator), value(allocator) {
    }

    ROCKS_PROPERTY() String key;
    ROCKS_PROPERTY() String value;
};

// 프리팹 패키지의 대표 에셋이다. Sparks에 타입으로 보인다(필드는 노출하지 않는다 —
// Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md 29.21절 b3-D4: `World.Spawn(prefab: PrefabAsset,
// at)`). 사용 예(해석 — PF2d):
//   auto input = CopyPrefabArchetypeInput(package, asset, id, &diagnostic);
//   // body byte와 nodeInfo·bodyTypes·bodySubobjects로 해석된 원형을 만든다
ROCKS_CLASS(ScriptType)
class ROCKS_PREFAB_API PrefabAsset final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit PrefabAsset(Allocator& allocator) noexcept
        : nodeInfo(allocator), bodyTypes(allocator), bodySubobjects(allocator),
          assetReferences(allocator),
#if ROCKS_WITH_EDITOR_DATA
          editorAssetReferences(allocator), classTypes(allocator), recordTags(allocator),
#endif
          softReferences(allocator), base(allocator), overrides(allocator), nested(allocator),
          crossReferences(allocator), aliases(allocator), pathAliases(allocator),
          cookedPaths(allocator), cookedNodePaths(allocator), cookedAliases(allocator),
          cookedPathAliases(allocator), cookedGraphs(allocator) {
    }

    // 원형 본문 — graph v2 byte(NodeTable 있음, BaseOuter 없음, 외부 참조 0). 패키지 안 bulk다
    // (11.4절 P2-D2). 쿠킹 원형은 cookedGraphs 순서로 그래프 byte를 이은 것이다(30장 16.38.1절 E6).
    ROCKS_PROPERTY(ReadOnly) BulkDataRef body;
    // 본문 노드마다 한 행이다(노드 순서). MaxElements는 MaxPrefabCookedNodes와 같은 값이다(쿠킹
    // 원형은 부분 그래프 합 — 편집기 본문은 코드 검사 MaxPrefabNodes. 리플렉션 속성은 리터럴만
    // 받는다 — PrefabAsset_NodeInfoMaxElementsMatchesLimit가 대조한다).
    ROCKS_PROPERTY(ReadOnly, MaxElements = 65536) Array<PrefabNodeInfo> nodeInfo;
    // 본문 노드 타입 지문 표(TypeId 정렬)다(쿠킹 원형은 그래프 표의 합집합).
    ROCKS_PROPERTY(ReadOnly) Array<WorldBodyType> bodyTypes;
    // 본문 선언 subobject 노드의 subobject 기본값 지문 표((owner, subobject) 정렬)다(쿠킹 원형은
    // 그래프 표의 합집합).
    ROCKS_PROPERTY(ReadOnly) Array<WorldBodySubobject> bodySubobjects;
    // 본문 Soft 값 가운데 함께 읽을 대상(Hard 의존 — 패키지 import)이다.
    ROCKS_PROPERTY(ReadOnly) ObjectRefArray<Object> assetReferences;
#if ROCKS_WITH_EDITOR_DATA
    // EditorOnly 쓰임만 있는 대상(EditorOnly 의존)이다.
    ROCKS_PROPERTY(ReadOnly, EditorOnly) ObjectRefArray<Object> editorAssetReferences;
    // 본문·override 값이 고른 클래스다(TypeId 순·중복 없음 — 저장이 채운다). 실행 중에 만들 수
    // 있는 타입이라 색인 태그 Prefab.BodyType으로 함께 낸다 — 쿠킹이 그 클래스의 기본값과 Sparks
    // 코드, 하드 에셋을 본다(Docs/Design/ScriptRuntime/54-EI11.ko.md 54.4절). 비어 있어도 본문
    // 해석에는 영향이 없다.
    ROCKS_PROPERTY(ReadOnly, EditorOnly) Array<Guid> classTypes;
    // 본문과 override에 저장한 값의 색인 태그다((키, 값) 순·중복 없음 — 저장이 채운다). 본문은 bulk
    // 안에 있어 태그 hook이 읽지 못하므로 여기에 둔다(Docs/Design/Prefab 16.44절).
    ROCKS_PROPERTY(ReadOnly, EditorOnly) Array<PrefabRecordTag> recordTags;
#endif
#if ROCKS_WITH_EDITOR_DATA
    // 레벨 메시 묶음 prefab이면 묶은 원본 레벨이다(Docs/Design/Prefab/35-Pf9cMeshBatch.ko.md
    // 16.43.4절 — 아니면 0). 저장이 본문의 LevelMeshBatchActor에서 얻어 쓴다. 의존이 아니라 색인
    // 태그의 재료다: 원본 레벨이 바뀌면 어느 묶음을 다시 만들지 찾는다.
    ROCKS_PROPERTY(ReadOnly, EditorOnly) AssetId meshBatchSource {};
#endif
    // 함께 읽지 않는 대상(LazyLoad 필드 값 — Soft 의존)이다.
    ROCKS_PROPERTY(ReadOnly) Array<SoftObjectRef<>> softReferences;
    // 본문 노드 수다(NodeTable과 다르면 해석이 CorruptData).
    ROCKS_PROPERTY(ReadOnly) uint32 objectCount = 0;
    // 본문·노드 정보·variant·중첩의 해시다(ComputePrefabContentRevision — 15.3절 형식 v2).
    ROCKS_PROPERTY(ReadOnly) ContentHash contentRevision;
    // 기준 prefab이다(variant면 대상, 아니면 null). Hard 의존이다.
    ROCKS_PROPERTY(ReadOnly) SoftObjectRef<PrefabAsset> base;
    // variant의 기준 대비 차이다(기준이 없으면 빈 집합). 추가 노드·추가 중첩 인스턴스는 여기에만
    // 있다.
    ROCKS_PROPERTY(ReadOnly) PrefabOverrideSet overrides;
    // 본문에 둔 중첩 인스턴스다(instanceGuid = 중첩 NodeGuid — NodeGuid 순). variant는 비어 있다.
    // MaxElements는 MaxPrefabNestedInstances와 같다(PrefabAsset_NestedMaxElementsMatchesLimit).
    ROCKS_PROPERTY(ReadOnly, MaxElements = 4096) Array<PrefabPlacement> nested;
    // 본문 노드에서 중첩 노드로 가는 객체 참조 행이다((referrer, path) 순 — MaxElements는
    // MaxPrefabCrossReferences와 같다).
    ROCKS_PROPERTY(ReadOnly, MaxElements = 65536) Array<PrefabCrossReference> crossReferences;
    // 주소 별칭이다((from 경로 사전 순, from 노드) 정렬·같은 from 하나 — 23-Pf7eUnpack 16.32.6절).
    // 구성 칸이 아니다(본문 노드를 가리킨다 — variant·본문 없는 prefab은 빈다). MaxElements는
    // MaxPrefabNodeAliases와 같다.
    ROCKS_PROPERTY(ReadOnly, MaxElements = 65536) Array<PrefabNodeAlias> aliases;
    // 접두 별칭이다(from 경로 사전 순 정렬·같은 from 하나 — 24-Pf7e3OneLevel 16.33.12·16.33.13절).
    // to는 nested의 instanceGuid이거나, 그 중첩을 뒤에 풀어 남은 노드 별칭·다른 접두 별칭 from의
    // 머리다(variant는 빈다). MaxElements는 MaxPrefabPathAliases와 같다.
    ROCKS_PROPERTY(ReadOnly, MaxElements = 4096) Array<PrefabPathAlias> pathAliases;

    // 쿠킹 원형 칸이다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C1 — 쿠커만 쓴다, 편집기
    // 패키지에서는 모두 빈다). cookedRevision이 0이 아니면 쿠킹 원형이다: 본문(body·nodeInfo·
    // bodyTypes·bodySubobjects·objectCount)은 펼친 Cooked 본문이고 구성 칸(base·overrides·nested·
    // crossReferences)과 aliases·pathAliases는 빈다. 게임 해석은 사슬을 걷지 않고 이 칸으로 원형을
    // 만든다(해석 키 = cookedRevision).
    ROCKS_PROPERTY(ReadOnly) ContentHash cookedRevision;
    // 경로 행이다(0번은 빈 경로 — 비면 빈 경로 하나). MaxElements는 MaxPrefabCookedPaths와 같다.
    ROCKS_PROPERTY(ReadOnly, MaxElements = 65536) Array<PrefabCookedPath> cookedPaths;
    // 노드마다 경로 번호다(비면 모두 0 — 있으면 nodeInfo와 같은 길이). MaxElements는
    // MaxPrefabCookedNodes와 같다.
    ROCKS_PROPERTY(ReadOnly, MaxElements = 65536) Array<uint32> cookedNodePaths;
    // 주소 별칭이다(from 순 정렬·같은 from 하나 — MaxElements는 MaxPrefabNodeAliases와 같다).
    ROCKS_PROPERTY(ReadOnly, MaxElements = 65536) Array<PrefabCookedAlias> cookedAliases;
    // 접두 별칭이다(from 순 정렬·같은 from 하나 — MaxElements는 MaxPrefabCookedPathAliases와
    // 같다. 층마다 올린 별칭이라 MaxPrefabPathAliases보다 많을 수 있다).
    ROCKS_PROPERTY(ReadOnly, MaxElements = 65536) Array<PrefabCookedPathAlias> cookedPathAliases;
    // 본문 부분 그래프 목록이다(30장 16.38.1절 E6 — 노드가 있는 쿠킹 원형은 그래프 하나여도
    // 목록이고, 노드 0 원형과 편집기 asset은 빈다). MaxElements는 MaxPrefabGraphs와 같다.
    ROCKS_PROPERTY(ReadOnly, MaxElements = 64) Array<PrefabCookedGraph> cookedGraphs;
};

// asset의 variant·중첩 모양 규칙을 본다(15.3절 — 로드 뒤 해석과 저장 전). 본문 byte·nodeInfo 대조
// (ValidatePrefabNodeInfo)와 참조 행 경로가 참조 자리에서 끝나는지(타입 스키마 — 펼치기)는 보지
// 않는다. 어느 스레드에서나 부른다(asset만 읽는다 — 호출자가 asset 수명을 보장한다). allocator는
// 정렬 임시 버퍼다. failure는 들어올 때 비운다.
//
// 규칙(검사 순서): 한도(nested 수 MaxPrefabNestedInstances 이하, 본문 노드 수 — objectCount·
// nodeInfo 수 — MaxPrefabNodes 이하, crossReferences 수 MaxPrefabCrossReferences 이하) → base가
// 있으면 본문이 빔(objectCount 0, body 빈 참조, nodeInfo·
// bodyTypes·bodySubobjects·nested·crossReferences 빔)이고 overrides가 ValidatePrefabOverrideSet을
// 지남 → base가 없으면 overrides가 빈 집합이고 objectCount나 nested가 0이 아님(objectCount 0이면
// 본문 칸 전부 빔 — body 빈 참조, nodeInfo·bodyTypes·bodySubobjects 빔) → nested(instanceGuid 0
// 아님·NodeGuid 순·중복 없음·nodeInfo NodeGuid와 겹치지 않음, prefab 비지 않음, transform 유효,
// overrides가 ValidatePrefabOverrideSet을 지남) → crossReferences(referrer < objectCount,
// 경로 1..MaxPropertyPathSteps·필드 ID 0 없음·indexed 아닌 단계 index 0, 대상
// instancePath 1..MaxPrefabNestingDepth·원소 0 없음·첫 원소가 nested NodeGuid, 대상 NodeGuid 0
// 아님, (referrer, path) 순·중복 없음).
//
// 쿠킹 칸(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C1): cookedRevision이 0이 아니면(쿠킹 원형)
// 구성 칸(base·overrides·nested·crossReferences·aliases·pathAliases)이 모두 비고, cookedNodePaths는
// 비었거나 nodeInfo 수와 같고, cookedPaths가 있으면 0번이 빈 경로(path·entityPath·transforms
// 빔)이고, objectCount 0이면 본문 칸과 cookedGraphs가 모두 빈다(EditorOnly만 담은 prefab의 빈
// 원형) — 위 구성 규칙은 보지 않는다. 그래프 목록 대조는 해석(ResolvePrefabArchetype)이 본다.
// cookedRevision이 0이면 다른 쿠킹 칸도 모두 비어야 한다. 위반은 그 밖의 모양 위반과 같다.
//
// 오류(failure 진단): nested 수·본문 노드 수 CapacityExceeded·PrefabNodeLimit, 참조 행 수
// CapacityExceeded· PrefabCrossReferenceLimit, nested NodeGuid 0·중복·nodeInfo와 겹침은 Caller
// InvalidArgument· Loaded CorruptData와 PrefabDuplicateNodeGuid, override 집합 오류는
// ValidatePrefabOverrideSet 그대로, 그 밖의 모양 위반은 Caller
// InvalidArgument·PrefabUnsaveableNode, Loaded CorruptData· CorruptPackage, 할당 실패
// OutOfMemory(진단 None).
//
// 사용 예(해석 입력 복사 뒤):
//   AssetDiagnostic failure;
//   if (auto valid = ValidatePrefabComposition(allocator, asset, PrefabOverrideSource::Loaded,
//                                              &failure);
//       !valid) {
//       return valid;
//   }
ROCKS_PREFAB_API Result<void>
ValidatePrefabComposition(Allocator& allocator, const PrefabAsset& asset,
                          PrefabOverrideSource source, AssetDiagnostic* failure = nullptr) noexcept;

// 모양 규칙의 입력 view다(PrefabAsset 칸과 같은 뜻 — 저장이 패키지 객체를 바꾸기 전 새 칸을
// 본다, Docs/Design/Prefab 15.29.3절). 가리키는 값이 살아 있는 동안 쓴다. overrides가 null이면 빈
// 집합이다.
struct PrefabCompositionShape {
    // 기준 prefab이다(base.asset).
    AssetId base{};
    // base Soft 값이 비지 않았는지다(asset 없이 경로만 있으면 참 — 모양 위반).
    bool baseSet = false;
    const PrefabOverrideSet* overrides = nullptr;
    Span<const PrefabPlacement> nested;
    Span<const PrefabCrossReference> crossReferences;
    uint32 objectCount = 0;
    // body가 빈 참조인지다.
    bool bodyEmpty = true;
    Span<const PrefabNodeInfo> nodeInfo;
    usize bodyTypes = 0;
    usize bodySubobjects = 0;
};

// shape의 모양 규칙을 본다(위 PrefabAsset 판과 같은 규칙·오류 — 그 판이 이 판을 부른다).
//
// 사용 예(저장 — 새 칸):
//   PrefabCompositionShape shape;
//   shape.nested = placements.View();
//   shape.objectCount = encoded.description.objectCount;
//   ...
//   auto valid = ValidatePrefabComposition(allocator, shape, PrefabOverrideSource::Caller,
//   failure);
ROCKS_PREFAB_API Result<void>
ValidatePrefabComposition(Allocator& allocator, const PrefabCompositionShape& shape,
                          PrefabOverrideSource source, AssetDiagnostic* failure = nullptr) noexcept;

// asset이 구성 칸(base·nested·crossReferences·비지 않은 overrides)을 가지는지다 — 가지면 원형은
// 펼쳐서 구한다(GetPrefabArchetypeById — Docs/Design/Prefab 15.26절), 없으면 본문만 해석한다.
//
// 사용 예:
//   if (HasPrefabComposition(asset)) { /* 걷기·펼치기 */ }
ROCKS_PREFAB_API bool HasPrefabComposition(const PrefabAsset& asset) noexcept;

// crossReferences 정렬 순서다((referrer, path) 순 — 경로 단계는 (field, indexed, index) 순, 짧은
// 경로가 앞, 15.12절). 행의 referrer를 바꾼 호출자(복제 — 노드 순서가 바뀐다, Docs/Design/Prefab/
// 26-Pf7fDuplicate.ko.md 16.34.2절 D5)가 다시 정렬할 때 쓴다. 할당하지 않는다.
//
// 사용 예:
//   algo::Sort(rows.View(), &PrefabCrossReferenceLess);
ROCKS_PREFAB_API bool PrefabCrossReferenceLess(const PrefabCrossReference& left,
                                               const PrefabCrossReference& right) noexcept;

} // namespace rocks
