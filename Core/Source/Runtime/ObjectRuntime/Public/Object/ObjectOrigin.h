#pragma once

#include <Base/Types.h>

namespace rocks {

// 객체가 어디서 만들어졌는지다(Docs/Design/Prefab 3.3절 10항·10.5절 — UE EComponentCreationMethod
// 대응). Registry 슬롯 표지로 두고 생성 때 정한다. 바꾸는 길은 ObjectRegistry::SetOrigin
// 하나이고 Default·PrefabNode·InstanceAdded 사이만 바꾼다(16.31절 — prefab Unpack과 그 undo,
// UE AActor::AddInstanceComponent가 CreationMethod를 바꾸는 것과 같다). graph 저장이 읽는다(선언
// subobject는 노드 종류로 따로 저장한다). graph 형식에는 출처를 넣지 않는다: 구조 되살리기
// (ObjectSlotHold — undo)는 붙잡힌 슬롯의 옛 출처를 되살리고, 붙여넣기·복제는 새 객체라 그
// 트랜잭션의 출처를 받는다(Docs/Design/Prefab 14.2절 PF5a).
//   Default        — 일반 생성(NewObject·AddComponent·그래프 복원의 객체 노드).
//   ClassSubobject — 클래스 선언 subobject(ConstructionContext::CreateDeclaredSubobjects).
//   PrefabNode     — prefab 원형 노드에서 만든 객체(spawn·프리팹 편집 열기 —
//                    ConstructionContext::SetCreationOrigin, Docs/Design/Prefab 12.3절). graph
//                    저장은 Default와 같이 일반 객체 노드로 쓴다.
//   InstanceAdded  — prefab 인스턴스 override의 추가 노드로 만든 객체(spawn — Docs/Design/
//                    Prefab 14.4절 PF5b). 수집은 Default와 같이 추가 노드로 본다.
//   Runtime        — 게임 실행 중(hook·Tick 안, Playing·EndingPlay) World::SpawnActor·
//                    AddComponent로 만든 객체(14.4절). 패키지·레벨·원형 저장(graph Exclude 정책
//                    — IsUnsaveableObject)이 부분 트리째 뺀다.
enum class ObjectOrigin : uint8 {
    Default,
    ClassSubobject,
    PrefabNode,
    InstanceAdded,
    Runtime
};

} // namespace rocks
