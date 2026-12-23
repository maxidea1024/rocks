# Smart Object — 7. EQS·스크립트·매개변수·모음

[목차](README.ko.md)

## 7. SMO7·SMO8

### 7.1 EQS(SMO7)

- item 형식 `EnvQueryItemTypeSmartObject`(VectorBase 파생): 위치와 자리 handle. blackboard에는 Vector key에 위치, Struct key(`SmartObjectSlotHandle`)에 handle을 쓴다.
- 생성기 `EnvQueryGeneratorSmartObjects`: `originContext`(Querier), `filter`(4.7절), `queryBoxExtent`((2000, 2000, 500)), `onlyClaimable`(참). 원점마다 상자로 찾고, 원점이 여럿이면 같은 자리를 하나로 합친다. `onlyClaimable`은 filter의 `claimPriority`로 본다. UE는 늘 Normal로 본다.

UE 5.8 원본: `SOM/Private/EnvQueryGenerator_SmartObjects.cpp`·`EnvQueryItemType_SmartObject.cpp`.

### 7.2 Sparks(SMO7)

`GameplayInteractions` 모듈에 둔다(1.3절). `World`에서 부르는 정적 함수 묶음 `SmartObjects`: 찾기, 예약·해제, 켜고 끄기, 자리 위치, 태그, 자리 event 보내기, 입구 찾기, AI로 쓰기(`UseSmartObject` — 끝을 기다리는 비동기 함수). 이름은 C++ subsystem과 같다. 컴포넌트의 event와 `WorldCondition` 파생 스크립트(`WorldConditionScript` — 판정 함수 하나, 캐시하지 않음)도 연다. 세부는 구현 전에 이 절을 고쳐 정한다.

### 7.3 정의 매개변수(SMO8)

정의에 `PropertyBag parameters`와 binding 목록을 더하고, 컴포넌트가 값을 바꾼다. 예: 벤치 정의 하나로 자리의 활동 태그만 다르게 쓴다. UE는 바꾼 값마다 에셋을 복제한다. Rocks는 값의 해시마다 실행 사본을 하나 더 만들어 같이 쓴다. binding의 경로·복사는 `PropertyBinding` 모듈을 쓴다. 대상은 자리 필드, 정의 값, 조건·행동의 필드다.

### 7.4 모음(SMO8)

월드 스트리밍에서 언로드된 레벨의 객체도 찾을 수 있게 하는 목록이다(UE `ASmartObjectPersistentCollection`). 예: 마을에 가까이 가기 전에 군중이 벤치를 예약한다.

- 컴포넌트의 `canBePartOfCollection`(거짓)이 켜진 것만 든다.
- 쿠킹이 World마다 목록(고정 id, 정의, transform, 경계, 태그)을 만들어 늘 로드되는 레벨에 둔다. 고정 id는 Entity GUID와 컴포넌트 GUID를 합친 값이다.
- 레벨이 로드되면 컴포넌트가 같은 id의 객체에 묶이고, 레벨이 언로드되면 풀리기만 한다. 그때 점유한 자리는 `SlotInvalidated`로 중단하고, 예약만 한 자리는 남긴다(SMOD10). 객체의 Actor가 파괴되면 모음에서도 없앤다. UE는 파괴된 객체도 모음에 남긴다. 모음에 들지 않은 객체는 4.3절처럼 없어진다.
- 묶임과 풀림은 event `ComponentBound`·`ComponentUnbound`로 안다(4.8절). 조건은 4.10절처럼 다시 활성화한다.
- 시험: 언로드·Actor 파괴·World 끝 셋에서 예약한 자리와 점유한 자리의 결과, 다시 로드한 뒤 이어지는 예약.

쿠킹 단계와 레벨 배치는 월드 스트리밍 세부 설계와 함께 정한다.
