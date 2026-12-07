#pragma once

#include <AssetRuntime/BulkData.h>
#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Object/ObjectRefArray.h>
#include <Object/SoftObjectRef.h>
#include <WorldBody/WorldBodyTypes.h>

// 프리팹 패키지의 대표 에셋이다(Docs/Design/Prefab 3.6절·11.4절 — UE packed level actor·블루프린트
// 컴포넌트 템플릿 대응). 원형의 Actor·Component는 패키지 export가 아니라 body(graph v2 byte —
// 패키지 안 bulk)의 값이다. 모든 필드는 ReadOnly다(저장 단계만 쓴다).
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
    // 2 = 중첩 인스턴스(PF6)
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

// 프리팹 패키지의 대표 에셋이다. 사용 예(해석 — PF2d):
//   auto input = CopyPrefabArchetypeInput(package, asset, id, &diagnostic);
//   // body byte와 nodeInfo·bodyTypes·bodySubobjects로 해석된 원형을 만든다
ROCKS_CLASS()
class ROCKS_PREFAB_API PrefabAsset final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit PrefabAsset(Allocator& allocator) noexcept
        : nodeInfo(allocator), bodyTypes(allocator), bodySubobjects(allocator),
          assetReferences(allocator),
#if ROCKS_WITH_EDITOR_DATA
          editorAssetReferences(allocator),
#endif
          softReferences(allocator) {
    }

    // 원형 본문 — graph v2 byte(NodeTable 있음, BaseOuter 없음, 외부 참조 0). 패키지 안 bulk다
    // (11.4절 P2-D2 — 쿠킹 형태는 PF8).
    ROCKS_PROPERTY(ReadOnly) BulkDataRef body;
    // 본문 노드마다 한 행이다(노드 순서). MaxElements는 MaxPrefabNodes와 같은 값이다(리플렉션
    // 속성은 리터럴만 받는다 — PrefabAsset_NodeInfoMaxElementsMatchesLimit가 대조한다).
    ROCKS_PROPERTY(ReadOnly, MaxElements = 4096) Array<PrefabNodeInfo> nodeInfo;
    // 본문 노드 타입 지문 표(TypeId 정렬)다.
    ROCKS_PROPERTY(ReadOnly) Array<WorldBodyType> bodyTypes;
    // 본문 선언 subobject 노드의 subobject 기본값 지문 표((owner, subobject) 정렬)다.
    ROCKS_PROPERTY(ReadOnly) Array<WorldBodySubobject> bodySubobjects;
    // 본문 Soft 값 가운데 함께 읽을 대상(Hard 의존 — 패키지 import)이다.
    ROCKS_PROPERTY(ReadOnly) ObjectRefArray<Object> assetReferences;
#if ROCKS_WITH_EDITOR_DATA
    // EditorOnly 쓰임만 있는 대상(EditorOnly 의존)이다.
    ROCKS_PROPERTY(ReadOnly, EditorOnly) ObjectRefArray<Object> editorAssetReferences;
#endif
    // 함께 읽지 않는 대상(LazyLoad 필드 값 — Soft 의존)이다.
    ROCKS_PROPERTY(ReadOnly) Array<SoftObjectRef<>> softReferences;
    // 본문 노드 수다(NodeTable과 다르면 해석이 CorruptData).
    ROCKS_PROPERTY(ReadOnly) uint32 objectCount = 0;
    // 본문과 노드 정보의 해시다(ComputePrefabContentRevision — 11.4절 형식).
    ROCKS_PROPERTY(ReadOnly) ContentHash contentRevision;
};

} // namespace rocks
