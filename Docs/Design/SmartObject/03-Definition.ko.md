# Smart Object — 3. 정의 에셋

[목차](README.ko.md)

## 3. SMO2 — 정의 에셋

자리의 위치, 받는 사용자, 할 일을 적은 에셋이다. 같은 벤치 수백 개가 정의 하나를 같이 쓴다.

UE 5.8 원본: `SOM/Public/SmartObjectDefinition.h`, `SOM/Private/SmartObjectDefinition.cpp`, `SOM/Public/SmartObjectTypes.h`.

### 3.1 `SmartObjectDefinition`

`Asset` 파생 `ROCKS_CLASS`. 필드(괄호 안은 기본값):

| 필드 | 뜻 |
|---|---|
| `slots`(`ObjectRefArray<SmartObjectSlotDefinition>`) | 자리 목록(3.2절) |
| `defaultBehaviors` | 자리에 행동이 없을 때 쓰는 행동 정의 목록 |
| `preconditions`(`WorldConditionQuery`) | 객체 전체의 선택 조건 |
| `userTagFilter`(`TagQuery`) | 사용자 태그가 맞아야 할 질의. 비면 누구나 |
| `activityTags`(`TagSet`) | 이 객체로 할 수 있는 일의 태그 |
| `userTagsFilteringPolicy`(설정값) | `NoFilter`·`Combine`·`Override`(3.4절) |
| `activityTagsMergingPolicy`(설정값) | `Combine`·`Override`(3.4절) |
| `conditionSchema`(`ObjectRef<SmartObjectConditionSchema>`) | 조건 식의 스키마. 하위 객체다. UE는 클래스를 가리킨다. 객체로 두면 게임이 만든 스키마가 자기 설정값을 가질 수 있다 |
| `definitionData` | 객체 단위 자유 값 `InstancedStruct<>` 목록 |

설정값은 `SmartObjectSettings`(DeveloperSettings)의 `defaultUserTagsFilteringPolicy`(Override)·`defaultActivityTagsMergingPolicy`(Override)다. 새 에셋을 만드는 쪽이 `InitializeNewSmartObjectDefinition(assets, access, definition, settings)`을 한 번 불러 정책 둘과 기본 스키마 하위 객체를 채운다. 그래서 새 정의에는 조건만 더하면 된다. 클래스 기본값은 UE 설정의 기본과 같은 Override 둘이다. UE 설정의 기본 스키마 클래스는 두지 않는다. 설정 파일은 게임 클래스를 해석할 수 없기 때문이다([엔진 런타임 40장](../EngineRuntime/40-GameStartConfig.ko.md)). 다른 스키마는 정의마다 편집기에서 고른다.

정의 값은 `InstancedStruct`라 강한 객체 참조를 담을 수 없다. 에셋은 soft 참조로 가리킨다.

### 3.2 자리

`SmartObjectSlotDefinition`(`ROCKS_CLASS`, 정의의 하위 객체 — SMOD11):

| 필드 | 뜻 |
|---|---|
| `id`(Guid) | 에셋 안에서 겹치지 않는 id. 자리 연결과 매개변수가 가리킨다 |
| `name`(에디터 전용) | 편집기 표시 이름 |
| `offset`(`Vec3d`)·`rotation`(`Rotator`) | 객체 기준 위치와 방향 |
| `enabled`(참) | 시작할 때 켜져 있는지 |
| `userTagFilter`·`activityTags` | 자리 단위. 객체 값과 3.4절 규칙으로 합친다 |
| `runtimeTags`(`TagSet`) | 실행 상태의 자리 태그 시작값 |
| `selectionConditions`(`WorldConditionQuery`) | 자리의 선택 조건 |
| `behaviors` | 행동 정의 목록 |
| `definitionData` | 자리 단위 값. 입구·연결·사용자 충돌(5.1절)과 게임이 만든 struct |

### 3.3 행동 정의

`SmartObjectBehaviorDefinition`(추상 `ROCKS_CLASS`, 에셋 하위 객체)이 "이 자리에서 무엇을 하는가"다. `CreateRuntimeBehavior(SmartObjectBuildContext&)`가 불변 실행 객체 `SmartObjectRuntimeBehavior`를 만든다. 6장의 `StateTreeInteractionBehavior`가 첫 파생이다.

찾기는 클래스로 한다: 자리의 목록에서 그 클래스나 파생인 첫 정의, 없으면 `defaultBehaviors`에서 같은 방식으로 찾는다(UE `GetBehaviorDefinition`). 쓰는 쪽은 결과를 그 클래스의 실행 형식으로 바꾸므로, 구체 클래스에서 다시 파생한 정의는 기반 정의의 실행 형식이나 그 파생을 만들어야 한다.

### 3.4 태그 정책

- 활동 태그: `Combine`은 객체 + 자리다. `Override`는 자리에 있으면 자리만, 없으면 객체다. 있는지는 저장된 값으로 본다. 적은 태그가 모두 사전에서 사라졌어도 객체의 태그를 물려받지 않는다.
- 사용자 태그 질의: `NoFilter`는 보지 않는다. `Combine`은 객체와 자리 질의가 모두 맞아야 한다. `Override`는 자리 질의가 있으면 그것만, 없으면 객체 질의다. 빈 질의는 맞는 것으로 본다. `MatchesQuery`는 빈 질의에 거짓이므로 부르기 전에 `IsEmpty`를 본다.
- 사전에 없는 태그는 활동 태그든 질의든 만들 때 Warning이다. 질의에서는 아무도 갖지 않은 태그로 본다.

### 3.5 실행 사본

`BuildSmartObjectTemplate(ObjectRegistry&, access, ObjectHandle definition, const TagDictionary&, Allocator&)` → `Result<SharedPtr<const SmartObjectTemplate>>`. 레벨의 객체들은 에셋 하나의 사본 하나를 같이 쓴다. 컴포넌트 에셋 로드의 공유 값(EngineRuntime 33장)으로 둔다.

사본이 가지는 것: 자리마다 위치·방향·켜짐, 합친 활동 태그와 자리 자신의 활동 태그(`TagIdSet` — 자리 것은 6.5절 `FindSlotTask`가 본다), 사용자 질의 하나 또는 둘, 시작 태그, 조건 template, 행동 목록(클래스 lease와 실행 객체), 정의 값 사본, 그리고 경계 상자다. 활동 태그와 질의는 만들 때 미리 합친다. UE는 찾을 때마다 합친다.

경계 상자는 자리마다 위치 ± `SmartObjectSlotExtent`((40, 40, 90)cm — UE `DefaultSlotSize`)와 객체 원점을 모두 담는 상자다. 원점을 넣는 까닭은 찾기가 원점으로 거르기 때문이다(4.7절). UE는 자리만 담아서, 자리가 원점에서 멀면 원점이 상자 안이어도 찾지 못한다.

### 3.6 검사

만들기 Error(`InvalidArgument`)이고, 로그는 `Smart Object ({Asset})`로 시작한다. 한 번에 모두 알린다. 모양의 검사가 모두 맞으면 조건과 행동을 만들고, 만들지 못한 것도 모두 알린 뒤 첫 오류를 준다. 할당 실패만 바로 멈춘다. 이름이 없는 대표 에셋은 에셋 id로 부른다.

- 자리가 없다. 자리 목록에 빈 참조나 읽지 못하는(파괴된) 객체가 있거나 같은 자리가 두 번 있다.
- 행동 목록에 빈 참조가 있다.
- 기본 행동이 없는데 행동이 없는 자리가 있다.
- 자리 id가 비었거나 겹친다. 자리 연결(5.1절)이 비었거나 없는 id를 가리킨다. 뒤의 자리와 자기 자신은 가리켜도 된다.
- 입구(5.1절)의 값이 유한하지 않다. 길을 확인하는데 `transitionCheckRadius`가 0 이하다.
- 사용자 충돌이 자기 `capsule`을 쓰는데 크기를 쓸 수 없다(반지름·높이는 양수, 계단 높이는 0 이상).
- 자리가 65,535개를 넘는다(`CapacityExceeded`).
- 태그 질의의 모양이 깨졌다(`IsWellFormed`). 조건이 있는데 스키마가 없다. 조건 식 만들기의 오류(2.3절).
- 행동이나 스키마를 읽지 못한다. 행동이 실행 몫을 만들지 못한다. 정의 값이 복사할 수 없는 형식이다. 이 셋은 그 오류 코드를 준다.
- 위치나 방향이 유한하지 않다.
- 매개변수와 binding의 오류(7.3절의 목록).

편집기는 같은 검사를 `ValidateSmartObjectDefinition`으로 불러 목록을 보여 준다.

### 3.7 시험

- 왕복: 모든 필드를 채운 정의를 저장·로드·쿠킹해 같은 값인지. 하위 객체(조건·행동)와 자유 값도 본다.
- 태그 정책: 정책 3 × 2의 모든 조합을, 자리 값이 있을 때와 없을 때 본다.
- 행동 찾기: 자리의 파생 클래스가 기본의 정확한 클래스보다 먼저다. 없으면 빈 값이다.
- 검사: 3.6절의 줄마다 하나씩, 그리고 오류 둘이 한 번에 모두 나오는지.
- 할당 실패 주입으로 만들기를 끝까지 돌린다.
