#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabSpawn.h>
#include <World/World.h>

// 레벨 한 층 풀기의 남는 인스턴스 J 만들기다(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.2절
// O5, 16.33.8절 B2–B7). 풀 인스턴스 I의 직속 중첩 층 L마다 J 추적 항목(override 집합 = 층 사슬을
// 쌓은 merged, 노드 handle 표 = I 쪽 handle)과 다시 걸 앵커·바꿀 출처를 만든다. 아무것도 바꾸지
// 않는다(SplitInstance 입력과 그 뒤 단계 재료만 만든다).
//
// 스레드: 편집기 게임 스레드 전용이다.
namespace rocks::prefab_editor_detail {

// J 실효 루트 Component 하나에 다시 걸 앵커다(16.33.8절 B7 — anchor = J transform, frame = J 원형의
// 그 루트 노드 경로 frame).
struct PrefabUnpackLayerRoot {
    ObjectHandle component;
    Transform anchor;
    ComponentAnchorFrame frame;
};

// 한 층 풀기 재료다.
struct PrefabUnpackLayers {
    explicit PrefabUnpackLayers(Allocator& allocator) noexcept
        : parts(allocator), layers(allocator), roots(allocator), adopted(allocator),
          body(allocator), remaining(allocator) {
    }

    // 층 순서(I 원형 길이 1 경로 행 순서)의 J 항목이다(SplitInstance 입력). 빈 층(B6)은 빠진다.
    Array<PrefabSplitPart> parts;
    // parts 순서의 층 NodeGuid L이다(세션 한 층 풀기의 접두 별칭 [N, L] → J — 16.33.14절 S5).
    Array<Guid> layers;
    // 지금 앵커가 있는 J 실효 루트 Component다(J 순서, 그 안 actors 순).
    Array<PrefabUnpackLayerRoot> roots;
    // I에서는 원형 노드(PrefabNode)였고 J에서는 추가 노드인 살아 있는 객체다(출처를 InstanceAdded로
    // 바꾼다 — O 추가 노드·variant 추가 노드와 그 선언 subobject).
    Array<ObjectHandle> adopted;
    // 본문 Actor다(I의 살아 있는 Actor 가운데 어느 J에도 없는 것 — live 순서).
    Array<ObjectHandle> body;
    // J Actor 전부다(J 순서).
    Array<ObjectHandle> remaining;
    // 버린 항목 수다(사슬 고아 — I unapplied는 세지 않는다).
    uint32 droppedEntries = 0;
    // 살아 있는 Actor가 없어 J를 만들지 않은 층 수다.
    uint32 droppedLayers = 0;
};

// archetype이 직속 중첩 층(길이 1 경로 행)을 가지는지다.
bool HasPrefabDirectLayers(const PrefabArchetype& archetype) noexcept;

// 추적 인스턴스 instance(record)의 직속 중첩 층마다 J를 out에 만든다(16.33.8절 B2–B7). live는 I의
// 살아 있는 Actor(장부 칸이 instance — record.actors 순)다. set은 층 사슬 저장물을 읽는 패키지
// 집합이다. 낡은 I 검사는 호출자 몫이다. out은 들어올 때 비운다.
//
// 오류(failure 진단 — 모두 Error 로그): 층 사슬을 찾지 못함·층 prefab이 원형과 다름
// InvalidArgument("rebase first"), 사슬 타입 버전 다름·믿을 수 없는 참조 번호 InvalidArgument
// (PrefabOverrideNeedsReview — "re-save"), shear Unsupported(PrefabTransformShear), Entity 경로
// 한도 InvalidArgument(PrefabDepthExceeded), J 열쇠 겹침 InvalidArgument, J 밖을 가리키는 강한 참조
// InvalidArgument(PrefabExternalReference), 대응·Entity 대조 어긋남 InvalidArgument, 패키지 읽기·
// 해석·병합 오류, 할당 실패.
Result<void> BuildPrefabUnpackLayers(PrefabLevelPlacements& placements, EditorPackageSet& set,
                                     PrefabInstanceId instance, const PrefabInstanceRecord& record,
                                     Span<const ObjectHandle> live, PrefabUnpackLayers& out,
                                     AssetDiagnostic* failure) noexcept;

} // namespace rocks::prefab_editor_detail
