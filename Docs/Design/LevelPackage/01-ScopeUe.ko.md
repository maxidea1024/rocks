# 레벨 패키지 — 1. 범위·UE 대조

[목차](README.ko.md)

## 1.1 범위

- **들어간다**: 레벨 패키지 형식(`LevelAsset`과 본문), 편집기 저장·열기, 게임 런타임 로드와 편입, 쿠킹, 에셋 복제, World 객체 참조 형식 규칙(에셋 쪽), World registry의 WorldOnly 생성 정책, native 파생 Actor·Component 저장.
- **빠진다**(다른 단계):
  - 스트리밍·World Partition 셀(CR22), 로드 시간 분할(1.4절 한계).
  - 편입한 Level의 GC 클러스터(엔진 런타임 13.3절 — 6장 World 몫에서 시점을 정한다).
  - 프리팹 배치의 cooked 굽기(Prefab D9 (b) — 1차는 배치 기록 유지).
  - 쿠커가 만드는 Actor(WE-D11 — 그 쿠킹 처리기가 생길 때).
  - 썸네일, 레벨 브라우저 UI(Strata).
  - 세이브게임(EIP 951행 — 세이브게임 계층).

## 1.2 지금 막힌 이유와 이 문서의 답

[WorldEditing](../WorldEditing.ko.md) 4장이 적은 네 가지다.

| 막힌 이유 | 답 | 절 |
|---|---|---|
| (a) 에셋 Registry가 WorldOnly 생성을 거부한다(`RegistryPolicy::rejectWorldOnly` — `AssetManager.cpp:110`, `EditorPackageSet.cpp:239`) | 거부를 그대로 둔다. Level·Actor·Component는 에셋 Registry에 들어가지 않고, 대표 에셋 `LevelAsset`의 본문 byte로만 패키지에 실린다. 본문은 World registry로 바로 읽는다 | 2.1·3.3절, LP-D1 |
| (b) `WritePackage`는 Package 아래 `CollectInners`로 export를 모으는데 Actor·Level은 Outer·이름이 없어 들어가지 않는다(`PackageWriter.cpp:1311-1333`) | Level 객체는 export가 아니다. 본문 graph v2의 노드 집합은 World 몫 저장 집합 함수가 정한다(6장) | 2.2절, 6장 |
| (c) native 파생 Actor 타입은 graph 저장에서 `Unsupported`다(`GraphValues.cpp:40` — `completeFieldLayout` 거짓) | 리플렉션 조상의 배치로 저장·복원한다(native 파생은 영속 상태를 더하지 않는다는 기존 계약 — `NativeClass.h:6-10`) | 3.5절, LP-D7 |
| (d) 레벨 패키지 형식과 staged 생성 키(`worldOnlyCreationKey`)가 없다 | 2장 형식, 3.4절 키 | 2·3.4절, LP-D6 |

## 1.3 UE 5.8 구조

로컬 클론 `C:\github\UnrealEngine`(UE 5.8)에서 확인했다.

- **패키지 구조**: 맵 패키지의 대표 에셋은 `UWorld`이고, `UWorld::InitializeNewWorld`가 `PersistentLevel = NewObject<ULevel>(this, TEXT("PersistentLevel"))`로 Level을 World 아래 Outer로 만든다(`Engine/Private/World.cpp:2687-2694`). Actor의 Outer는 Level이고 모두 같은 패키지의 export다. 패키지를 읽으면 Actor가 바로 UObject로 생긴다.
- **World 편입**: 로드한 Level은 `UWorld::AddToWorld`(`World.cpp:3666`)가 World에 넣는다. 시간 제한(`bConsiderTimeLimit`)으로 여러 프레임에 나눈다.
- **PrimaryAsset**: 맵의 PrimaryAsset 타입은 `Map`이다(`Engine/Private/AssetManager.cpp:634` `UAssetManager::MapType`).
- **편집 전용 Actor**: `AActor::IsEditorOnly`(`Engine/Private/Actor.cpp:584`)와 `IsEditorOnlyObject`(`CoreUObject/Public/UObject/UObjectGlobals.h:3652`)로 쿠킹에서 뺀다.
- **레벨 인스턴스 Actor ID**: `AActor::ActorInstanceGuid`(`Engine/Classes/GameFramework/Actor.h:1105`) — Rocks는 WE-D15 Entity ID다.
- **Actor로의 Soft 참조**: `FSoftObjectPath`가 맵 패키지 경로 + 하위 경로(`PersistentLevel.Actor_3`)를 담는다. 쿠커는 그 패키지 경로를 따라간다. Rocks는 World 객체 참조를 `SoftEntityId`로 하고 패키지 경로를 정체성에 넣지 않는다(WorldEditing 2.5절). 쿠킹이 따라갈 레벨은 `LevelAsset.entityLevels` 표로 담는다(4.4절).

## 1.4 Rocks가 UE와 다른 점

| 항목 | UE | Rocks | 까닭 |
|---|---|---|---|
| Level·Actor의 자리 | 패키지 export(전역 UObject) | 대표 에셋의 본문 값. 로드는 World registry로 | 에셋 Registry는 패키지 정책(소속 객체는 Discard로만 죽고 outer → inner가 강한 간선 — ObjectFoundations 1.3·1.7절)이고, World 객체는 하나씩 파괴된다. 두 수명 규칙을 한 Registry에 섞지 않는다(LP-D1) |
| 에셋 Hard 참조 | Actor 필드의 하드 포인터가 패키지 import | World 객체는 `SoftObjectRef`만 담고(AS 6.3절), `LevelAsset.assetReferences`가 그 대상을 실제 import로 붙잡는다 | 같은 의미를 패키지 형식의 기존 대조 규칙 그대로 표현한다(LP-D2) |
| Actor의 Soft 참조 | `TSoftObjectPtr`은 지연(필요할 때 읽음) | World 타입의 Soft 필드는 기본이 "레벨과 함께 읽음"이고, 지연은 필드 지정자 `LazyLoad`로 연다. 다른 레벨을 여는 값은 늘 Soft | AS 6.3절(World 데이터의 Soft는 Hard 의미)을 지키면서 UE의 지연 쓰임을 남긴다(LP-D15) |
| 편집 전용 Actor | 클래스(`IsEditorOnly`)와 인스턴스(`bIsEditorOnlyActor`) 둘 다 | 클래스 단위(`ROCKS_CLASS(EditorOnly)`)만 | 인스턴스 표지는 필요가 생기면 World 필드로 더한다 |
| 모르는 Actor 클래스 | 경고 후 그 Actor를 빼고 연다 | 1차는 열기·로드가 `NotFound`(모르는 TypeId 목록 진단) | graph 부분 트리 건너뛰기가 필요하다 — 후속 LP9(LP-D16) |
| 레벨 Transform | `AddToWorld`가 LevelTransform을 받는다 | 1차는 없다 | 레벨 인스턴스·스트리밍과 함께 정한다(6장) |
| 같은 레벨 여러 번 | 동적 레벨 인스턴스가 이름을 바꾼 패키지로 한 번 더 읽는다(`<이름>_LevelInstance_<n>` — `Engine/Private/LevelStreaming.cpp:2828-2831`) | 같은 `LevelAsset` lease를 공유하고 편입마다 인스턴스 Guid로 Entity ID를 가른다(WE-D15) | 본문이 에셋 Registry 밖이라 사본이 필요 없다 |
| 로드 시간 분할 | `AddToWorld` 시간 제한 | 1차는 한 번에(graph Validate는 worker, 생성·적용·편입은 Game 스레드) | 분할은 스트리밍(CR22)과 함께 정한다. 측정 항목은 3.3절 |
