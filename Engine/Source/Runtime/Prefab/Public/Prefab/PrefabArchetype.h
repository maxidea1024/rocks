#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Package.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/ClassDefaults.h>
#include <Object/TypeRegistry.h>
#include <Prefab/PrefabAsset.h>
#include <Prefab/PrefabOverrideIssue.h>
#include <WorldBody/WorldBody.h>

// 해석된 프리팹 원형이다(Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md 11.5절 PF2d). spawn(PF3)이
// 쓰는 불변 공유 값으로, 에셋 lease를 쥐지 않는다(3.9절 — 패키지가 Discard돼도 쥔 쪽은 그대로
// 쓴다).
//
// 흐름(Game — GetPrefabArchetype이 묶는다):
//   1. ComputePrefabResolvedRevision(키 — 본문 byte 없이) → 캐시 조회.
//   2. 없으면 CopyPrefabArchetypeInput(Game — 패키지 bulk 복사).
//   3. ResolvePrefabArchetype(어느 스레드 — 입력 byte와 TypeRegistry만) → 캐시에 넣는다.
namespace rocks {

class PrefabArchetype;

// 원형 본문 노드 하나의 타입 자리다(Docs/Design/Prefab/28-Pf7gOverrideMigration.ko.md 16.36.2절
// M1a — override 마이그레이션이 주소의 노드 타입을 정한다). 본문 NodeTable은 선언 subobject 노드의
// 타입을 담지 않으므로 그 노드는 소유 노드 번호와 SubobjectGuid로 둔다(소유 타입 스키마의
// subobject 표로 푼다).
struct PrefabArchetypeNodeType {
    // 객체 노드의 TypeId다(선언 subobject 노드는 0).
    TypeId type{};
    // 선언 subobject 노드의 소유 노드 번호(0부터)와 SubobjectGuid다(객체 노드는 0·빈 Guid).
    uint32 owner = 0;
    Guid subobject{};
};

// 원형 그래프 import가 가리킬 원형 노드가 없다는
// 표지다(Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E4 — 회수된 weak 대상·원형 밖 weak
// 대상의 import. spawn은 null import로 넘겨 그 값이 null이다).
inline constexpr uint32 PrefabGraphImportNone = NumericLimits<uint32>::Max();

// 원형 부분 그래프 하나다(16.38.1절 E1): 원형 노드 순서의 이어진 구간 [firstNode, firstNode +
// nodeCount)를 담은 graph v2 본문과 그 표다. 앞 그래프 끝이 다음 그래프 처음이다. 평범한 원형은
// 그래프 하나, 노드 0개 원형은 그래프가 없다.
struct PrefabArchetypeGraph {
    explicit PrefabArchetypeGraph(Allocator& allocator) noexcept
        : body(allocator), types(allocator), subobjects(allocator), imports(allocator),
          importTypes(allocator), judged(allocator) {
    }

    // graph v2 본문 byte다(노드 i는 원형 노드 firstNode + i).
    Array<uint8> body;
    uint32 firstNode = 0;
    uint32 nodeCount = 0;
    // 이 그래프의 본문 타입·subobject 표다(WorldBodyTables — 원형 전체가 아니다).
    Array<WorldBodyType> types;
    Array<WorldBodySubobject> subobjects;
    // 외부 번호 slot(1부터)이 가리키는 원형 노드 번호다(imports[slot − 1] — 다른 그래프 노드,
    // 없으면 PrefabGraphImportNone). 그래프 하나면 빈다.
    Array<uint32> imports;
    // import마다 선언 타입이다(그 원형 노드의 타입 — 선언 subobject 노드는 소유 타입의 subobject
    // 표로 푼다, PrefabGraphImportNone은 빈 TypeId — weak 전용 import). 원형 마무리가 imports로
    // 채우고 spawn이 WorldBodyLoadOptions::importTypes로 넘긴다.
    Array<TypeId> importTypes;
    // 이 그래프 표의 판정이다(원형 Configuration() 구성 — spawn이 WorldBodyLoadOptions::judged로
    // 넘겨 spawn마다 기본값 지문을 다시 세지 않는다, Docs/Design/Prefab 12.3절).
    WorldBodyTableCheck judged;
};

// 편집기 층 원형의 추가 중첩 층 하나다(Docs/Design/Prefab 15.29.15절 — 층 원형을 만든 집합의
// NestedInstance 추가 노드 순서).
struct PrefabLayeredNested {
    // 그 추가 노드 NodeGuid G다(층 노드 경로의 첫 원소).
    Guid node;
    // 그 prefab이다.
    AssetId prefab{};
    // 그 추가 노드 transform이다(층 root 경로 행 transform과 같다).
    Transform transform;
    // 이 층을 만든 G의 펼친 원형이다(층 재료 — 15.29.20절: 세션이 층을 더하거나 뺄 때 같은 재료로
    // 다음 원형을 만들어 노드 대응이 정확하다). MatchPrefabLayeredNested는 보지 않는다.
    SharedPtr<const PrefabArchetype> archetype;
};

// 해석 입력이다(패키지에서 복사한 값 — 패키지 수명과 무관하다). variant·중첩 칸(base·overrides·
// nested·crossReferences)은 펼치기(Docs/Design/Prefab 15.6절)가 쓴다.

// 사라진 root 선언의 주소와 그 자리를 이어받은 새 root의 주소다(Docs/Design/Prefab/
// 39-VanishedSubobjects.ko.md 16.46.6절). 배치와 변형이 옛 root의 자리를 고쳐 두었으면 그 항목을 새
// root로 옮길 때 쓴다.
struct PrefabReplacedRoot {
    explicit PrefabReplacedRoot(Allocator& allocator) noexcept : from(allocator), to(allocator) {
    }

    PrefabNodeAddress from;
    PrefabNodeAddress to;
};

// 사라진 선언 부분을 본문에서 정리하며 남긴 내용이다(RefreshVanishedPrefabInput이 채운다 — 정리하지
// 않은 입력은 모두 기본값이다).
struct PrefabRefreshNotes {
    explicit PrefabRefreshNotes(Allocator& allocator) noexcept : replacedRoots(allocator) {
    }

    Array<PrefabReplacedRoot> replacedRoots;
    // 사라진 부분을 가리키다 빈 필수 필드가 있는지다(PrefabArchetype::EmptiedRequired).
    bool emptiedRequired = false;
    // 저장한 본문의 기본값 지문이 지금과 달랐는지다. 정리한 본문은 지금 기본값으로 다시 써서 그
    // 차이를 잃는다(PrefabArchetype::ChangedDefaults).
    bool changedDefaults = false;
};

struct PrefabArchetypeInput {
    explicit PrefabArchetypeInput(Allocator& allocator) noexcept
        : body(allocator), nodeInfo(allocator), bodyTypes(allocator), bodySubobjects(allocator),
          overrides(allocator), nested(allocator), crossReferences(allocator), aliases(allocator),
          pathAliases(allocator), layered(allocator), leases(allocator), cookedPaths(allocator),
          cookedNodePaths(allocator), cookedAliases(allocator), cookedPathAliases(allocator),
          cookedGraphs(allocator), refresh(allocator) {
    }

    AssetId asset{};
    ContentHash contentRevision{};
    // ComputePrefabResolvedRevision 결과(입력을 만든 쪽이 구한 키)다.
    ContentHash resolvedRevision{};
    Array<uint8> body;
    Array<PrefabNodeInfo> nodeInfo;
    Array<WorldBodyType> bodyTypes;
    Array<WorldBodySubobject> bodySubobjects;
    uint32 objectCount = 0;
    // 기준 prefab이다(없으면 null).
    AssetId base{};
    PrefabOverrideSet overrides;
    Array<PrefabPlacement> nested;
    Array<PrefabCrossReference> crossReferences;
    // 본문 주소 별칭이다(PrefabAsset::aliases — 구성 칸이 아니다: 본문만 있는 해석도 싣는다,
    // Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.6절).
    Array<PrefabNodeAlias> aliases;
    // 접두 별칭이다(PrefabAsset::pathAliases — 24-Pf7e3OneLevel 16.33.12·16.33.13절 — 구성 칸이
    // 아니다: 대상 중첩을 뒤에 완전히 풀었으면 본문 노드 별칭으로 이어진다).
    Array<PrefabPathAlias> pathAliases;
    // 층 원형 표다(MakePrefabLayeredArchetype만 채운다 — 펼치기가 원형 LayeredNested()로 옮긴다.
    // 패키지에서 복사한 입력은 늘 빈다).
    Array<PrefabLayeredNested> layered;
    // 층 원형의 기준 원형이다(layered와 함께 MakePrefabLayeredArchetype만 채운다 — 원형
    // LayeredBase()로 옮긴다).
    SharedPtr<const PrefabArchetype> layeredBase;
    // 층 원형이 쥘 상주 lease다(MakePrefabLayeredArchetype만 채운다 — 펼치기가 원형으로 옮긴다,
    // Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절 B9 3).
    Array<AssetLease> leases;
    // 쿠킹 원형 칸이다(PrefabAsset 쿠킹 칸 — Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C1·C3).
    // cookedRevision이 0이 아니면 쿠킹 입력이다: 구성 칸이 없고 ResolvePrefabArchetype이 Cooked
    // 구성에서만 이 칸으로 경로 행·별칭을 채운다.
    ContentHash cookedRevision{};
    Array<PrefabCookedPath> cookedPaths;
    Array<uint32> cookedNodePaths;
    Array<PrefabCookedAlias> cookedAliases;
    Array<PrefabCookedPathAlias> cookedPathAliases;
    // 쿠킹 본문의 부분 그래프 목록이다(PrefabAsset::cookedGraphs — body는 그래프 byte를 이은 것,
    // Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E6).
    Array<PrefabCookedGraph> cookedGraphs;
    PrefabRefreshNotes refresh;
};

// input이 쿠킹 입력(cookedRevision이 0이 아님)인지다.
inline bool IsCookedPrefabInput(const PrefabArchetypeInput& input) noexcept {
    return !(input.cookedRevision == ContentHash{});
}

// input이 구성 칸(base·nested·crossReferences·비지 않은 overrides)을 가지는지다 — 가지면
// ResolvePrefabResolveInput이 펼치고, ResolvePrefabArchetype은 받지 않는다.
//
// 사용 예:
//   if (!HasPrefabComposition(input)) { return ResolvePrefabArchetype(...); }
ROCKS_PREFAB_API bool HasPrefabComposition(const PrefabArchetypeInput& input) noexcept;

class PrefabArchetype;

namespace detail {
struct PrefabArchetypeAccess;
} // namespace detail

// 펼친 원형의 경로 표 원소다(Docs/Design/Prefab 15.4절): path는 중첩 인스턴스 NodeGuid
// 사슬(바깥부터), transforms는 원소마다 그 중첩 노드의 transform(같은 길이)이다. prefab은 경로
// 끝 중첩 배치의 prefab이다(빈 경로는 빈 id — 편집기 전파가 추가 중첩 흡수를 판정한다,
// 19-Pf7c2Apply.ko.md). 0번 원소는 빈 경로다.
struct PrefabArchetypePath {
    explicit PrefabArchetypePath(Allocator& allocator) noexcept
        : path(allocator), entityPath(allocator), transforms(allocator) {
    }

    Array<Guid> path;
    // Entity 경로다(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.2절 O3 — 중첩 배치 틀을 이은
    // 값, 길이 MaxPrefabEntityPathDepth 이하). 비면 path와 같다. 노드 Entity는
    // DerivePrefabAddressEntity(Entity 경로, NodeGuid)이고 주소 열쇠는 path로 계산한다.
    Array<Guid> entityPath;
    Array<Transform> transforms;
    AssetId prefab{};
};

// 펼친 원형의 주소 별칭 하나다(Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.6절 U14): 옛 주소
// from(층 접두를 붙인 펼친 주소)이 노드 node(원형 노드 번호)로 이어진다. 본문 층은 asset 별칭,
// 접두 S인 층은 층 원형 별칭을 S ++ from으로 올린 것이다.
struct PrefabArchetypeAlias {
    explicit PrefabArchetypeAlias(Allocator& allocator) noexcept : from(allocator) {
    }

    PrefabNodeAddress from;
    uint32 node = 0;
};

// 펼친 원형의 접두 별칭 하나다(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.12·16.33.13절):
// 요청 경로의 앞부분이 from이면 그 부분을 to(from보다 짧다)로 바꾼다. 본문 층은 asset 별칭((from,
// [to])), 접두 S인 층은 층 원형 별칭을 (S ++ from, S ++ to)로 올린 것이다. to는 원형 경로 행이거나
// 남은 노드 별칭·접두 별칭 from의 앞부분이다(대상 중첩을 뒤에 풀어도 사슬이 이어진다).
struct PrefabArchetypePathAlias {
    explicit PrefabArchetypePathAlias(Allocator& allocator) noexcept
        : from(allocator), to(allocator) {
    }

    Array<Guid> from;
    Array<Guid> to;
};

// input(구성 칸 없는 평범한 prefab — HasPrefabComposition 거짓)을 해석된 원형으로 만든다(11.5절):
// 1. 표 판정(CheckWorldBodyTables — label "Prefab body", 읽기 전용 열기 없음) 2. NodeTable과
// objectCount 대조, ValidatePrefabNodeInfo 3. 본문 타입 lease, NodeGuid 색인, root 목록. 입력
// byte와 types만 쓰므로 어느 스레드에서나 부른다. failure는 들어올 때 비우고, 진단 없는 실패도
// failure.error에 담는다. 빈 본문(body byte 없음·objectCount 0·노드 정보와 본문 표 없음 — 중첩만
// 담은 prefab의 본문 층)은 노드 0 원형이다(16.29.12절 — spawn은 놓기 override가 최상위 Actor를 더할
// 때만 받는다).
//
// 사용 예(캐시가 없을 때 — GetPrefabArchetype 안):
//   auto made = ResolvePrefabArchetype(allocator, types, configuration, Move(input), &diagnostic);
//
// 오류(failure 진단): 구성 칸 있는 입력은 계약 위반 InvalidArgument와 Error 로그(펼치기는
// ResolvePrefabResolveInput — 15.26절), 표 정렬·중복 CorruptData·CorruptPackage, 미등록 타입
// NotFound, 낮은 스키마 Unsupported·UnsupportedVersion, Cooked의 높은 스키마·지문 다름
// Unsupported·UnsupportedVersion, Editor의 높은 스키마 Unsupported·NewerVersion(Editor 지문 다름은
// Warning과 계속 — ChangedDefaults), NodeTable 읽기 오류(그 코드 — 형식 Unsupported·한도
// CapacityExceeded·손상 CorruptData)·PrefabNodeTableMismatch, 본문 byte가 없는데 objectCount·
// 노드 정보·본문 타입·subobject 표가 있음 CorruptData·PrefabNodeTableMismatch, 노드 수가
// objectCount와 다름 CorruptData· PrefabNodeTableMismatch, ValidatePrefabNodeInfo의 오류(그 진단),
// 종류 0 노드의 타입이 bodyTypes에 없음 CorruptData·PrefabNodeTableMismatch, 할당 실패.
//
// 쿠킹 입력(IsCookedPrefabInput — Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C3)은 Cooked
// 구성에서만 받는다: 경로 행·노드 경로 번호·주소 별칭·접두 별칭을 쿠킹 칸에서 채워 원형을 만든다
// (대상 없는 별칭·경로 행 없는 접두 별칭은 손상 — 쿠커는 사슬이 이어지는 것만 쓴다). 원형 키는
// cookedRevision이고 VariantBase()·ResolveIssues()·층 정보는 빈다. 쿠킹 입력의 추가 오류: Editor
// 구성 InvalidArgument와 Error 로그, aliases·pathAliases가 있음·쿠킹 별칭 형식 위반(빈 from·한도·
// 정렬·중복·빈 Guid) CorruptData·CorruptPackage와 Error 로그, 원형 마무리의 모양 위반(경로 행·
// 별칭 충돌·대상 없음 — 계약 위반 대신) CorruptData(진단 코드가 비면 CorruptPackage).
//
// 쿠킹 본문은 부분 그래프 목록(cookedGraphs — 30-Pf8cPartialGraphs 16.38.1절 E6)으로 나눠
// 그래프마다 1–2단계를 한다. 추가 오류(CorruptData와 Error 로그): 노드가 있는데 목록이 빔·그래프 수
// MaxPrefabGraphs 초과·그래프 노드 수 0 또는 MaxPrefabNodes 초과·byte 수 0 또는 MaxPrefabBodyBytes
// 초과·byte 합이 body 크기와 다름·그래프 표 정렬 위반이나 지문 충돌·표 합집합이 bodyTypes·
// bodySubobjects와 다름·import 수가 그래프 외부 참조 수와 다름(CorruptPackage), 노드 합이
// objectCount·노드 정보 수와 다름·종류 0 노드의 타입이 그 그래프 표에
// 없음(PrefabNodeTableMismatch), 그래프 외부 수·NodeTable 읽기 실패(PrefabNodeTableMismatch —
// 할당 실패만 OutOfMemory). import 범위 밖·자기 그래프는 원형 마무리의 모양 위반(CorruptData).
// 편집기 입력에 cookedGraphs가 있으면 CorruptData·CorruptPackage다.
ROCKS_PREFAB_API Result<SharedPtr<const PrefabArchetype>>
ResolvePrefabArchetype(Allocator& allocator, TypeRegistry& types,
                       ClassDefaultsConfiguration configuration, PrefabArchetypeInput&& input,
                       AssetDiagnostic* failure = nullptr) noexcept;

// 해석된 원형이다(불변 — SharedPtr<const PrefabArchetype>로 나눈다). 만든 뒤 바뀌지 않으므로
// 어느 스레드에서나 읽는다. 본문 타입 TypeLease를 쥐므로 그 타입 등록 해제 전에 놓는다.
//
// 사용 예(부분 그래프를 WorldBody로 해석한다 — spawn은 Prefab 내부 부품이 그래프를 한 transaction에
// 함께 올린다, Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E5):
//   for (const PrefabArchetypeGraph& graph : shared->Graphs()) {
//       load.judged = &graph.judged;
//       load.importTypes = graph.importTypes.View();
//       auto stage = BeginWorldBody(allocator, registry, types, access, graph.body.View(),
//                                   WorldBodyTables{graph.types.View(), graph.subobjects.View()},
//                                   load);
//   }
class ROCKS_PREFAB_API PrefabArchetype {
public:
    // 주소 별칭 사슬의 끝 표지다(같은 from 주소 Entity 열쇠의 별칭을 잇는 다음 번호 표 — 원형
    // 색인·펼치기 교차 행 표·세션 풀기가 같은 값을 쓴다, Docs/Design/Prefab/23-Pf7eUnpack.ko.md
    // 16.32.6절 합성 주소).
    static constexpr uint32 AliasChainEnd = NumericLimits<uint32>::Max();

    explicit PrefabArchetype(Allocator& allocator) noexcept;

    PrefabArchetype(const PrefabArchetype&) = delete;
    PrefabArchetype& operator=(const PrefabArchetype&) = delete;

    AssetId Asset() const noexcept {
        return asset_;
    }

    ContentHash ResolvedRevision() const noexcept {
        return resolvedRevision_;
    }

    ClassDefaultsConfiguration Configuration() const noexcept {
        return configuration_;
    }

    // variant면 기준 prefab, 아니면 빈 id다(Docs/Design/Prefab/20-Pf7c3Inner.ko.md 16.29.13절 —
    // Apply 안쪽 목표 표가 기준 사슬을 걷는다). 층 원형은 기준 원형의 값을 그대로 지닌다.
    //
    // 사용 예:
    //   if (!archetype.VariantBase().IsNull()) { /* 기준 원형을 resolve로 얻는다 */ }
    AssetId VariantBase() const noexcept {
        return variantBase_;
    }

    // 부분 그래프 목록이다(Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E1 — 원형 노드
    // 순서의 이어진 구간, 평범한 원형과 MaxPrefabNodes 이하 펼침은 하나, 노드 0개 원형은 빈다).
    // 노드 단위 표(NodeInfo·NodePaths·NodeEntity·NodeKey·NodeType·Roots)는 원형 전체 번호다.
    //
    // 사용 예:
    //   for (const PrefabArchetypeGraph& graph : archetype.Graphs()) {
    //       /* graph.body는 원형 노드 [graph.firstNode, graph.firstNode + graph.nodeCount) */
    //   }
    Span<const PrefabArchetypeGraph> Graphs() const noexcept {
        return graphs_.View();
    }

    // 원형 노드 순서의 노드 정보다.
    Span<const PrefabNodeInfo> NodeInfo() const noexcept {
        return nodeInfo_.View();
    }

    // Outer 없는 노드(원형 root)의 노드 번호다(본문 노드 순서 — 평범한 원형은 NodeGuid 정렬,
    // 펼친 원형은 펼친 노드 순서, Docs/Design/Prefab 15.6절).
    Span<const uint32> Roots() const noexcept {
        return roots_.View();
    }

    // 노드마다 경로 표 번호다(Paths() 번호 — 0 = 빈 경로, 평범한 원형은 모두 0, 15.4절).
    Span<const uint32> NodePaths() const noexcept {
        return nodePaths_.View();
    }

    // 경로 표다(0번은 빈 경로 — 늘 있다).
    Span<const PrefabArchetypePath> Paths() const noexcept {
        return paths_.View();
    }

    // 노드 k의 인스턴스 지역 Entity다: DerivePrefabAddressEntity(Entity
    // 경로(Paths()[NodePaths()[k]]의 entityPath — 비면 path), NodeInfo()[k].node) — Actor 노드면
    // 본문 entityGuid와 같다(빈 경로면 NodeGuid). spawn 다시 매기기·수집 Entity 표·Entity 대조가
    // 쓴다. k는 NodeCount() 미만이어야 한다(계약 위반은 fatal).
    Guid NodeEntity(uint32 node) const noexcept;

    // 노드 k의 주소 열쇠다: DerivePrefabAddressEntity(Paths()[NodePaths()[k]].path,
    // NodeInfo()[k].node) — 주소 색인·별칭 열쇠·명시 표지 열쇠·병합 칸이 쓴다(Docs/Design/Prefab/
    // 24-Pf7e3OneLevel.ko.md 16.33.2절 O3). 중첩 배치 틀이 없으면 NodeEntity와 같다. k는
    // NodeCount() 미만이어야 한다(계약 위반은 fatal).
    //
    // 사용 예:
    //   if (archetype.NodeKey(node) == DerivePrefabAddressEntity(path, guid)) { /* 같은 주소 */ }
    Guid NodeKey(uint32 node) const noexcept;

    // 노드 k의 타입 자리다(본문 NodeTable — 객체 노드는 TypeId, 선언 subobject 노드는 소유 노드와
    // SubobjectGuid). k는 NodeCount() 미만이어야 한다(계약 위반은 fatal).
    //
    // 사용 예:
    //   const PrefabArchetypeNodeType slot = archetype.NodeType(node);
    //   if (slot.type != TypeId{}) { /* 객체 노드 */ }
    PrefabArchetypeNodeType NodeType(uint32 node) const noexcept;

    // 주소 (path, node)의 인스턴스 지역 Entity다(원형에 없는 주소 — 고아 — 도 계산한다). 찾은
    // 노드(FindNode — 별칭 포함)면 NodeEntity, 아니면 path의 가장 긴 접두와 같은 경로 행의 Entity
    // 경로(비면 그 path)에 나머지 경로를 이어 계산한다(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md
    // 16.33.3절). 중첩 배치 틀이 없는 원형이면 DerivePrefabAddressEntity(path, node)와 같다.
    // 사라진 경로 행 아래 더 깊은 틀은 알 수 없어 주소로 잇는다.
    //
    // 사용 예:
    //   const Guid entity = archetype.AddressEntity(address.instancePath.View(), address.node);
    Guid AddressEntity(Span<const Guid> path, const Guid& node) const noexcept;

    // 노드 k가 속한 루트 Actor가 Roots()에서 몇 번째인지다. 루트 자신도 답한다. k는 NodeCount()
    // 미만이어야 한다(계약 위반은 fatal).
    uint32 NodeRoot(uint32 node) const noexcept;

    // Roots()[root]가 가진 component의 노드 번호다. 노드 순서이고, 자리에 1을 더한 것이 배치
    // 번호다(World::GetPlacedIndex). 클래스가 이제 선언하지 않는 subobject 노드는 들지 않는다.
    // root는 Roots() 수 미만이어야 한다(계약 위반은 fatal).
    //
    // 사용 예:
    //   const Span<const uint32> components = archetype.RootComponents(0);
    //   for (usize index = 0; index < components.Size(); ++index) {
    //       /* nodes[components[index]]의 배치 번호는 index + 1이다 */
    //   }
    Span<const uint32> RootComponents(uint32 root) const noexcept;

    // 원형 구조의 해시다: 노드마다의 타입과 소유 노드, 루트 Actor의 차례. 값과 NodeGuid는 들지
    // 않는다. 서버와 클라이언트의 prefab이 같은 모양인지 견준다(Docs/Design/GameNetworking 6.59절).
    // 편집기 구성과 쿠킹한 구성은 노드가 달라 값도 다를 수 있다.
    uint32 NetLayout() const noexcept {
        return netLayout_;
    }

    // Roots()[root]의 경로 번호다(앵커 합성이 쓴다 — P6-D5). root는 Roots() 수 미만이어야 한다.
    uint32 RootAnchorPath(uint32 root) const noexcept;

    // 가장 긴 경로의 길이다(평범한 원형은 0 — 걷기 메모가 쓴다, 15.5절).
    uint32 MaxNestingHeight() const noexcept {
        return maxNestingHeight_;
    }

    // 본문 노드 수다(NodeInfo() 수).
    uint32 NodeCount() const noexcept {
        return static_cast<uint32>(nodeInfo_.Size());
    }

    // 펼치기의 override 진단이다(층 묶음 표지 — 평범한 원형은 비었다, 15.16절). 해석이 (종류,
    // 코드)마다 Warning 한 줄을 이미 남겼다.
    Span<const PrefabArchetypeIssue> ResolveIssues() const noexcept {
        return issues_.View();
    }

    // 기본값 지문이 저장 때와 달랐던 타입이 있는지다(Editor만 — Warning과 계속): 그래프 표 판정
    // 하나라도 그랬거나 펼친 층 원형 하나라도 그랬으면 참이다(15.17절). 판정은 그래프마다
    // PrefabArchetypeGraph::judged다(readOnly는 늘 거짓 — 새 스키마는 해석이 거부한다).
    bool ChangedDefaults() const noexcept;

    // 클래스에서 사라진 선언 부분을 가리키다 빈 필수 필드가 본문에 있는지다(Editor만 — Docs/Design/
    // Prefab/39-VanishedSubobjects.ko.md 16.46.2절 V9). 참이면 편집 World의 spawn은 빈 필수 필드를
    // Warning으로 알리고 계속한다. 저장과 쿠킹은 그대로 거부한다.
    bool EmptiedRequired() const noexcept {
        return emptiedRequired_;
    }

    // 사라진 root와 그 자리를 이어받은 root의 주소 표다(중첩 층의 것도 이 원형의 주소로 올린다).
    Span<const PrefabReplacedRoot> ReplacedRoots() const noexcept {
        return replacedRoots_.View();
    }

    // 본문 타입 중 SoftEntityId 값을 가질 수 있는 타입이 있는지다(World MayHoldSoftEntityIds — 해석
    // 때 한 번). 거짓이면 spawn이 원형 안 SoftEntityId 다시 매기기를 건너뛴다(12.4절).
    bool HoldsSoftEntityIds() const noexcept {
        return holdsSoftEntityIds_;
    }

    // 편집기 층 원형의 추가 중첩 층 표다(Docs/Design/Prefab 15.29.15절 — 평범한 원형은 빈다).
    // 비지 않으면 이 원형은 기준 prefab의 (Asset, ResolvedRevision)을 지니지만 층 노드를 더 가진다:
    // 캐시에 넣지 않고 lease spawn에 넘기지 않으며, 추적 항목의 원형으로만 쓴다.
    Span<const PrefabLayeredNested> LayeredNested() const noexcept {
        return layered_.View();
    }

    // 층 원형을 만든 기준 원형이다(15.29.20절 층 재료 — 평범한 원형은 null).
    const SharedPtr<const PrefabArchetype>& LayeredBase() const noexcept {
        return layeredBase_;
    }

    // 이 원형이 쥔 상주 lease 수다(게임 형태 층 원형만 쥔다 — Docs/Design/Prefab/
    // 29-Pf8Cook.ko.md 16.37.3절 B9 3, 시험·진단용). 원형이 사라지면 lease를 반납한다.
    usize HeldLeaseCount() const noexcept {
        return leases_.Size();
    }

    // 사라진 선언 부분을 뺀 원형이 앞 원형을 붙잡아 그 lease를 잇는지다.
    bool HoldsLeaseSource() const noexcept {
        return leaseSource_.Get() != nullptr;
    }

    // 펼친 주소 별칭이다(from 순서는 정하지 않는다 — 평범한 원형은 asset 별칭 순). 대상이 지워진
    // 별칭과 정상 노드에 가려진 별칭(from과 같은 주소의 정상 노드가 있음)은 없다.
    Span<const PrefabArchetypeAlias> Aliases() const noexcept {
        return aliases_.View();
    }

    // 펼친 접두 별칭이다(from 순서는 정하지 않는다). 사슬이 끊긴 별칭(to가 경로 행도, 남은 노드
    // 별칭·접두 별칭 from의 앞부분도 아님 — 층 집합이 대상 중첩을 지움)은 없다(16.33.13절).
    Span<const PrefabArchetypePathAlias> PathAliases() const noexcept {
        return pathAliases_.View();
    }

    // 옛 주소가 다른 노드로 풀릴 수 있는가다(노드 별칭이나 접두 별칭이 하나라도 있음). 아니면 모든
    // 주소가 정규 주소라 정규화(CanonicalizePrefabOverrideSet)·한 노드 충돌 검사를 건너뛰어도 된다.
    bool HasAddressAliases() const noexcept {
        return !aliases_.IsEmpty() || !pathAliases_.IsEmpty();
    }

    // 노드 node의 정규 주소(경로 표 경로, NodeGuid)를 out에 쓴다(out은 들어올 때 비운다). node는
    // NodeCount() 미만이어야 한다(계약 위반은 fatal). 오류: 할당 실패.
    //
    // 사용 예:
    //   PrefabNodeAddress address(allocator);
    //   if (auto made = archetype.NodeAddress(found.Value(), address); !made) { return made; }
    Result<void> NodeAddress(uint32 node, PrefabNodeAddress& out) const noexcept;

    // 빈 경로 노드 node(NodeGuid)의 노드 번호다. 별칭은 보지 않는다. 오류: 빈 경로에 없는 NodeGuid
    // NotFound.
    Result<uint32> FindNode(const Guid& node) const noexcept;

    // 주소(경로, NodeGuid)까지 같은 노드의 번호다(색인 키는 주소 Entity — 15.4절). 정상 주소가
    // 없고 경로가 비지 않았으면 주소 별칭(Aliases())을 본다 — 별칭 from이 요청과 같을 때만 그
    // 노드다 (Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.6절). 그래도 없으면 접두
    // 별칭(PathAliases())에서 경로 앞부분과 같은 가장 긴 from을 그 대상 경로로 바꾸고 처음부터 다시
    // 찾는다(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.12절 — 바꿀 때마다 경로가 줄어 경로
    // 길이만큼 돌면 끝난다, 할당 없음). 오류: 없는 주소 NotFound(경로가 MaxPrefabNestingDepth보다
    // 길어도 NotFound).
    Result<uint32> FindNode(const PrefabNodeAddress& address) const noexcept;

    // 주소 (path, node)의 노드 번호다(위와 같다 — 경로 일부를 떼어 층 안 주소로 찾는 쪽이 쓴다).
    Result<uint32> FindNode(Span<const Guid> path, const Guid& node) const noexcept;

    // path 앞부분과 같은 from 가운데 가장 긴 접두 별칭이다(없으면 null — 16.33.12절). 표지 옮기기와
    // 별칭 넓히기가 쓴다.
    const PrefabArchetypePathAlias* FindPathAlias(Span<const Guid> path) const noexcept;

    // to가 정확히 to인 첫 접두 별칭 번호다(PathAliases() 번호 — 없으면 AliasChainEnd). 다음 번호는
    // NextPathAliasTo다. 옛 경로 넓히기(VisitPrefabAliasSources)가 경로 앞부분마다 찾는다.
    //
    // 사용 예:
    //   for (uint32 at = archetype.FirstPathAliasTo(prefix); at != PrefabArchetype::AliasChainEnd;
    //        at = archetype.NextPathAliasTo(at)) { ... archetype.PathAliases()[at] ... }
    uint32 FirstPathAliasTo(Span<const Guid> to) const noexcept;

    // 같은 to의 다음 접두 별칭 번호다(끝은 AliasChainEnd). alias는 PathAliases() 번호여야 한다(계약
    // 위반은 fatal).
    uint32 NextPathAliasTo(uint32 alias) const noexcept;

private:
    // NodeRoot, RootComponents, NetLayout을 채운다(PrefabArchetypeNet.cpp). table은 원형
    // NodeTable이다. 오류: 노드의 Outer가 그 노드보다 뒤에 있음 InvalidArgument(Error 로그), 미등록
    // 타입 NotFound, 할당 실패.
    Result<void> BuildNetTables(Allocator& allocator, TypeRegistry& types,
                                Span<const GraphNodeTableEntry> table) noexcept;

    // 정상 색인과 노드 별칭만 본다(FindNode의 한 바퀴).
    Result<uint32> FindNodeDirect(Span<const Guid> path, const Guid& node) const noexcept;

    friend struct detail::PrefabArchetypeAccess;

    AssetId asset_{};
    AssetId variantBase_{};
    ContentHash resolvedRevision_{};
    ClassDefaultsConfiguration configuration_ = ClassDefaultsConfiguration::Editor;
    Array<PrefabArchetypeGraph> graphs_;
    Array<PrefabNodeInfo> nodeInfo_;
    // 노드마다 경로 번호, Entity, 주소 열쇠다(nodeInfo_와 같은 길이).
    Array<uint32> nodePaths_;
    Array<Guid> nodeEntities_;
    Array<Guid> nodeKeys_;
    // 노드마다 타입 자리다(NodeType — nodeInfo_와 같은 길이).
    Array<PrefabArchetypeNodeType> nodeTypes_;
    Array<PrefabArchetypePath> paths_;
    // 경로 행 가운데 Entity 경로를 따로 가진 행이 있는지다(AddressEntity의 빠른 길).
    bool framed_ = false;
    // 주소 열쇠 → 노드 번호다.
    HashMap<Guid, uint32> nodeIndex_;
    // 펼친 주소 별칭과 그 색인(별칭 from의 주소 Entity → 그 열쇠 사슬의 첫 aliases_ 번호)이다.
    // 주소 Entity는 합성이라([Q] ++ ([M], X)와 ([Q], AddressEntity([M], X))가 같다) 한 열쇠에 같은
    // 대상의 별칭이 여럿일 수 있다 — aliasNext_가 같은 열쇠의 다음 번호다(끝은 AliasChainEnd).
    Array<PrefabArchetypeAlias> aliases_;
    HashMap<Guid, uint32> aliasIndex_;
    Array<uint32> aliasNext_;
    // 펼친 접두 별칭과 그 색인(from 경로 열쇠 → 첫 번호, 같은 열쇠의 다음 번호 pathAliasNext_),
    // 대상 색인(to 경로 열쇠 → 첫 번호, 다음 번호 pathAliasTargetNext_), from 머리 집합(빗나간
    // 찾기를 해시 한 번으로 끝낸다)과 가장 긴 from 길이다.
    Array<PrefabArchetypePathAlias> pathAliases_;
    HashMap<Guid, uint32> pathAliasIndex_;
    Array<uint32> pathAliasNext_;
    HashMap<Guid, uint32> pathAliasTargetIndex_;
    Array<uint32> pathAliasTargetNext_;
    HashSet<Guid> pathAliasHeads_;
    usize pathAliasLongest_ = 0;
    Array<uint32> roots_;
    // 노드마다 루트의 차례다(NodeRoot).
    Array<uint32> nodeRoots_;
    // 루트 순서로 이은 component 노드다. 루트 k의 것은 [rootComponentStarts_[k], 다음 값)이다.
    Array<uint32> rootComponents_;
    Array<uint32> rootComponentStarts_;
    uint32 netLayout_ = 0;
    Array<PrefabArchetypeIssue> issues_;
    Array<PrefabLayeredNested> layered_;
    SharedPtr<const PrefabArchetype> layeredBase_;
    // 층 원형이 쥔 상주 lease다(기준·층 prefab — AssetManager가 이 원형보다 오래 산다).
    Array<AssetLease> leases_;
    // 사라진 선언 부분을 뺀 원형이면 그 앞 원형이다. 앞 원형이 쥔 lease를 잇는다(없으면 null).
    SharedPtr<const PrefabArchetype> leaseSource_;
    // 본문 타입 lease다(모든 그래프 표 — 원형이 사는 동안 타입 등록이 풀리지 않게, 에셋 lease는
    // 쥐지 않는다).
    Array<TypeLease> types_;
    uint32 maxNestingHeight_ = 0;
    Array<PrefabReplacedRoot> replacedRoots_;
    bool layerChangedDefaults_ = false;
    bool emptiedRequired_ = false;
    bool holdsSoftEntityIds_ = false;
};

// asset(package의 대표 PrefabAsset)에서 해석 입력을 복사한다(본문 bulk·노드 정보·타입 표·노드 수·
// contentRevision, variant·중첩 칸·쿠킹 칸의 깊은 사본 — 노드 0이고 본문이 빈 참조면 bulk를 읽지
// 않는다). resolvedRevision은 호출자가 구한 키다(쿠킹 asset이면 cookedRevision이어야 한다). 패키지
// 종류를 대조한다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C2): 쿠킹 패키지는 cookedRevision이
// 0이 아니고 편집기 패키지는 0이어야 한다. Game 스레드(에셋 Registry 소유 스레드) 전용이다.
//
// 사용 예:
//   PrefabArchetypeInput input(allocator);
//   if (auto copied = CopyPrefabArchetypeInput(package, asset, id, key, input, &diagnostic);
//       !copied) { return copied; }
//
// 오류(failure 진단): 패키지 종류와 쿠킹 칸이 어긋남 CorruptData·CorruptPackage와 Error 로그,
// Package::BulkBytes의 오류(편집기 패키지의 지연 읽기 — CorruptPackage·ExternalModification 등 그
// 진단), 할당 실패.
ROCKS_PREFAB_API Result<void> CopyPrefabArchetypeInput(const Package& package,
                                                       const PrefabAsset& asset, AssetId id,
                                                       const ContentHash& resolvedRevision,
                                                       PrefabArchetypeInput& out,
                                                       AssetDiagnostic* failure = nullptr) noexcept;

// a와 b가 같은 노드 모양인지다(Docs/Design/Prefab/16-Pf7bInPlace.ko.md 16.24.2절 C1·C2 — 제자리
// 갱신 판정과 추적 항목 원형 바꾸기가 쓴다): 노드 수, 노드마다 NodeInfo(NodeGuid·종류·
// SubobjectGuid)·본문 NodeTable(타입·Outer·종류·SubobjectGuid — ReadPrefabArchetypeNodes)·경로
// 번호, 그래프 구간·import 표와 그래프마다 본문 타입 표(TypeId·스키마 버전), 경로
// 표(경로·transform· 중첩 prefab), variant 기준이 모두 같으면
// 참이다(Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E8 — 노드가 같아도 그래프 구간이
// 다르면 다른 모양이다). 같으면 한 원형 노드 순서의 handle 표가 다른 원형에도 그대로 맞는다.
// 값(노드 Record 내용)은 보지 않는다. 어느 스레드에서나 부른다. allocator는 NodeTable 읽기 임시
// 메모리다.
//
// 사용 예:
//   auto same = SamePrefabArchetypeShape(allocator, *record->archetype, *next);
//   if (same && same.Value()) { /* 제자리 갱신 후보 */ }
//
// 오류: 본문 NodeTable 읽기 오류(CorruptData 등), 할당 실패.
ROCKS_PREFAB_API Result<bool> SamePrefabArchetypeShape(Allocator& allocator,
                                                       const PrefabArchetype& a,
                                                       const PrefabArchetype& b) noexcept;

// archetype의 본문 NodeTable을 원형 노드 순서로 out에 담는다(Docs/Design/Prefab/
// 30-Pf8cPartialGraphs.ko.md 16.38.1절 E8 — 그래프마다 ReadGraphNodeTable을 부르고 outer를 원형
// 번호로 옮긴다: 그래프 지역 outer + firstNode, 0은 그대로 — 원형 번호 + 1 표기). record는 원형
// 그래프 byte를 가리킨다(원형이 사는 동안 유효 — 안의 참조 번호는 그래프 지역 번호 그대로다). out은
// 들어올 때 비운다. 어느 스레드에서나 부른다. 노드 타입·Outer만 쓰는 곳(번호 다시 매기기·쿠킹
// 평탄화·SamePrefabArchetypeShape)이 쓴다. record의 참조를 원형 노드로 읽으려면
// ReadPrefabArchetypeRecords를 쓴다.
//
// 사용 예:
//   Array<GraphNodeTableEntry> table(allocator);
//   if (auto read = ReadPrefabArchetypeNodes(allocator, archetype, table); !read) { return read; }
//   // table.Size() == archetype.NodeCount()
//
// 오류: NodeTable 읽기 오류(CorruptData 등), 할당 실패.
ROCKS_PREFAB_API Result<void> ReadPrefabArchetypeNodes(Allocator& allocator,
                                                       const PrefabArchetype& archetype,
                                                       Array<GraphNodeTableEntry>& out) noexcept;

// ReadPrefabArchetypeNodes와 같은 표를 out에 담되, record 안 참조 번호를 원형 번호 + 1로 옮긴
// record를 가리킨다(Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E8). 그래프 record의
// 참조는 그래프 지역 번호(같은 그래프 — 지역 번호 + 1)이거나 graph 외부 token(다른 그래프 — import
// slot)이라, 원형 record의 참조를 원형 노드로 읽는 곳(override 수집의 원형 값 비교, 되돌리기 계획,
// 제자리 갱신)이 이 함수를 쓴다. 그래프가 둘 이상이면 record를 storage에 복사하고
// RewriteRecordReferences로 번호를 바꾼다: 지역 k → firstNode + k, 외부 slot →
// imports[slot − 1] + 1(PrefabGraphImportNone이면 0 = null). 그래프 하나면 storage는 비고 record는
// 원형 byte다. out·storage는 들어올 때 비운다. record는 storage(그래프 둘 이상)나 원형(하나)이 사는
// 동안 유효하다 — storage를 옮기거나 고치지 않는다. types는 record 스키마를 걷는 데 쓴다.
//
// 사용 예:
//   Array<GraphNodeTableEntry> table(allocator);
//   Array<uint8> records(allocator);
//   if (auto read = ReadPrefabArchetypeRecords(allocator, types, archetype, table, records); !read)
//   {
//       return read;
//   }
//   // FindRecordUnit(allocator, table[node].record, ...)의 참조 값은 원형 노드 번호 + 1이다.
//
// 오류: ReadPrefabArchetypeNodes의 오류, 지역 범위 밖·slot 범위 밖 번호 CorruptData(Error 로그),
// 번호 표가 항등이 아닌 그래프(firstNode ≠ 0 또는 import 있음) record에 스키마로 걷지 못한 자리가
// 있음 InvalidArgument(Error 로그 — 그 자리 번호를 옮길 수 없다), RewriteRecordReferences의 오류,
// 할당 실패.
ROCKS_PREFAB_API Result<void> ReadPrefabArchetypeRecords(Allocator& allocator, TypeRegistry& types,
                                                         const PrefabArchetype& archetype,
                                                         Array<GraphNodeTableEntry>& out,
                                                         Array<uint8>& storage) noexcept;

} // namespace rocks
