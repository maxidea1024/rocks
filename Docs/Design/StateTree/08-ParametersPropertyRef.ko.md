# StateTree — 8. 매개변수·property ref(SR2c)

[목차](README.ko.md)

## 8. 매개변수·property ref(SR2c)

UE 5.8 원본을 대조했다. 이 장의 `:줄`은 아래 파일의 줄이다.

- `STE/Private/StateTreeCompiler.cpp`: `CreateParameters`(`:752`), `CreateStateTasksAndParameters`(`:1160-1270`), `GetAndValidateBindings`.
- `STE/Private/StateTreePropertyBindingCompiler.cpp`: `CompileReferences`.
- `STE/Private/StateTreeEditorData.cpp`: `GetAccessibleStructsInExecutionPath`.
- `ST/Private/StateTreeExecutionContext.cpp`: `Start`(`:1508`), `UpdateInstanceData`(`:2565-2662`), `CopyAllBindingsOnActiveInstances`(`:3245`), `SetGlobalParameters`(`:3526`), `EnterState`(`:3786`), `TickTasks`(`:4820`), `SelectStateInternal`(`:7162-7203`).
- `ST/Private/StateTreePropertyRef.cpp`·`StateTreePropertyRefHelpers.cpp`.

### 8.1 SR2c 나눔과 범위

| 단계 | 내용 | 절 |
|---|---|---|
| SR2c1 | Core: 묶음(`PropertyBag`) 멤버의 값 자리 — `ValueLocation`이 런타임 struct 멤버를 푼다 | 8.2 |
| SR2c2 | 전역 매개변수(에셋 묶음·Start 인자·문맥 쓰기), 상태 매개변수(자리 기본값·binding·선택 때 임시 자리·Tick 복사) | 8.3–8.6 |
| SR2c3 | property ref | 8.7 |

이 장에 없는 것:

- Subtree 상태의 매개변수 자리(`SubtreeParameterData`), 연결 상태가 자식 frame에 넘기는 매개변수, 연결 에셋 매개변수 override는 SR4다. 들어가기·나가기 때의 상태 매개변수 복사(`:3298`·`:3786`)도 연결 상태(Linked·LinkedAsset)만 하므로 SR4다.
- 외부 전역 매개변수(`ExternalGlobalParameterData`, 스키마 `GetGlobalParameterDataType`)는 넣지 않는다. UE에서 이것을 쓰는 곳은 애니메이션 프레임워크(UAF)뿐이고 Rocks에는 소비자가 없다(SRD56).
- 상태 매개변수의 편집 칸 `PropertyOverrides`·`bFixedLayout`은 연결 상태가 대상의 매개변수 모양을 따라갈 때만 쓰므로 SR4가 더한다.

### 8.2 묶음 멤버의 값 자리(SR2c1)

**문제**

값 자리 풀기(7.2절)는 멤버마다 생성 주소 thunk를 쓴다. 묶음의 배치는 런타임 struct라 thunk가 없고, 멤버는 칸(`ErasedSlot`)에 있다. 칸에 든 값의 모양은 종류마다 다르다.

| 멤버 | 칸 안 모양 | C++ 형식 값의 주소 |
|---|---|---|
| Struct | `structure`가 struct 값 | 있다 |
| Name·Text, 생성 상자 컨테이너(2.3절 상자 표) | `structure`가 `T`·`Array<T>`·`Set<Name>` 값 | 있다 |
| String | `text`가 `String` 값 | 있다 |
| Bool·정수·실수·Enum | `bits`(부호 있는 정수·enum은 int64로 부호 확장) | 없다 — 좁은 폭으로 쓰면 정규형이 깨진다 |
| Object(weak)·SoftObject·Class | `guid`(와 `text`) | 없다 — 배치가 `WeakObjectRef` 등과 다르다 |
| enum·struct 원소 Array | `ErasedArray` | struct 원소만 있다 |
| Map, Name이 아닌 Set | `ErasedMap` | 없다 |

**단계**

- 단계 종류 `ValueLocationStepKind::RuntimeMember`를 더한다. `index`는 멤버 번호이고, 결과는 그 칸 안의 값 주소(위 표에서 주소가 있는 멤버) 또는 칸 주소(없는 멤버)다. 어느 쪽인지는 단계 칸 `slotPart`(`Slot`·`Text`·`Structure`)가 정한다.
- 배치는 멤버 번호로만 찾는다. 단계를 푼 배치와 실행 중 값의 배치가 같은지는 쓰는 쪽이 확인한다. id만으로는 모자란다. 묶음 TypeId는 서술 해시라 id가 같으면 멤버 번호는 같지만, 멤버 struct가 `RegisterRevision`으로 바뀌면 같은 id의 새 배치가 등록되고 옛 배치는 retired로 남는다. 그래서 밖에서 받는 묶음(8.5절)은 배치 주소(`PropertyBag::Layout()`)로 비교한다. template 기본값의 사본인 자리는 늘 같은 배치다.
- Struct 멤버 다음 단계는 보통 struct처럼 내려간다.
- 묶음 값 자체(클래스·struct의 `PropertyBag` 멤버) 안으로는 여전히 내려가지 않는다(`NotStruct`). 묶음은 root로만 연다. UE도 binding 소스·대상은 매개변수 struct이고 노드 instance 안 묶음 멤버로 내려가는 경로는 없다.

**칸 값의 읽기·쓰기**

끝 값이 "주소 없음"이면 `ValueLocation::SlotAccess()`가 null이 아니다.

```cpp
// 칸에 든 값을 그 종류의 C++ 형식 값으로 옮긴다(정적 수명 표). slot은 멤버면 ErasedSlot 주소,
// 형식 지움 배열의 enum 원소면 int64 주소다 — 어느 쪽인지는 표가 정한다(서로 바꿔 쓰지 않는다).
struct ValueSlotAccess {
    // C++ 형식 값의 연산이다(크기·정렬·생성·소멸).
    const RuntimeValueOps* native;
    // 칸 → native 값(만들어 둔 값에 쓴다). 문자열 할당이 실패하면 OutOfMemory다.
    Result<void> (*load)(const void* slot, void* native) noexcept;
    // native 값 → 칸(정규형으로 쓴다). 실패하면 칸은 그대로다.
    Result<void> (*store)(void* slot, const void* native) noexcept;
};
```

- 멤버 표는 값 종류마다 하나다. Enum은 underlying 종류(8종)마다 하나이고, 종류는 `Kind()`가 Enum으로, 대상 형식이 enum id로 그대로 나온다.
- enum 원소 표는 따로 둔다(underlying 종류마다 하나). `ErasedArray`의 enum 원소는 `ErasedSlot`이 아니라 붙어 있는 int64라, 멤버 표로 쓰면 이웃 원소를 덮어쓴다.
- `load`·`store`는 `AssignErasedSlot`과 같은 정규형을 쓴다. 변환 함수를 한곳에 두어 두 벌이 되지 않게 한다.
- `store`는 enum 값이 선언된 열거자인지, 클래스가 Base의 파생인지 보지 않는다. C++ 멤버에 값을 쓰는 것과 같다. 형식 검사는 컴파일(7.7절)이 한다.
- `Ops()`는 `native`를 돌려준다. `CanCopy()`는 참이다.

**컨테이너**

- 생성 상자 `Array<T>`: 원소 주소·원소 연산·길이 함수를 생성 멤버와 같은 thunk로 준다. 배치가 멤버마다 표 하나를 가리킨다.
- `ErasedArray`: 원소 주소 함수는 struct 원소면 `StructAt`, enum 원소면 그 int64의 주소를 주고 범위 밖이면 null이다. 원소 수 세기(`StateTreeCopyArray`)가 null까지 세므로 enum 원소도 주소를 주어야 한다. 주지 않으면 길이를 0으로 보고 대상을 비운다. enum 원소의 int64 주소를 주는 공개 함수가 없으므로 `ErasedArray`에 더한다. enum 원소는 `ElementSlotAccess()`가 원소 표를, struct 원소는 `ElementOps()`가 배치의 struct 연산을 준다. 길이 함수는 `Reserve`·`AppendDefault`·`RemoveAt`로 만든다.
- Map·Set: 통째 끝 값으로만 풀린다. 묶음 ↔ 묶음 복사는 대상 배치의 형식으로 원소마다 옮기는 기존 규칙(`BagCopyMember` — 2.13절: 상자 copy로 옮기면 원천 배치의 struct 연산을 가리킨다)을 쓴다. 묶음의 형식 지움 Map·Set ↔ C++ `Map`·`Set` 멤버는 호환되지 않는다(컴파일이 형식이 맞지 않는다는 `TypeMismatch` Error를 낸다 — SRD57).

**복사 종류**(7.7절 표에 더한다)

- 어느 한쪽에 `SlotAccess`가 있으면 지역 값 하나를 거친다: 소스가 칸이면 `load`로 지역 값에 읽고, 원래 복사 종류(Plain·Complex·Promote·ObjectHandle)를 지역 값 사이에서 하고, 대상이 칸이면 `store`로 쓴다. 지역 값 버퍼는 고정 크기(`StateTreeSlotValueBytes`)이고 가장 큰 native 값(`SoftObjectRef`)이 들어가는지 `static_assert`로 확인한다.
- `Struct`·`Complex`(String·Name·Text·Struct 멤버)는 주소가 있으므로 그대로다.
- 같은 형식 Array인데 한쪽이 `ErasedArray`면 `PromoteArray` 길(길이를 맞추고 원소마다)을 쓴다. 이때 승격 종류는 Opaque이고 원소 연산이 copy다.
- 복사가 실패하면 대상은 그대로다. `PromoteArray`만 예외다: 길이를 바꾼 뒤 원소 하나가 실패하면 앞 원소는 이미 바뀌었다(7.7절 배열 승격과 같다).
- 새 종류 `BagContainer`: 묶음 ↔ 묶음 Map·Set(그리고 두 쪽 모두 형식 지움인 Array).

**SR2c1 구현 결정**

- 끝 값 정보에 `SlotAccess()`·`ElementSlotAccess()`와 `ErasedCopy()`(형식 지움 상자 사이의 복사 함수 — 그 밖은 null)를 더한다. `ErasedCopy()`가 있는지가 "형식 지움 컨테이너" 표시도 겸한다(`EndType::erased`). `BagContainer` 복사는 대상 끝의 이 함수를 부른다.
- 배치 사이 상자 복사(`CopyErasedArrayValue`·`CopyErasedMapValue`)는 묶음 옮기기(2.13절)의 것을 파일로 떼어 같이 쓴다. 값 자리 쪽은 struct 연산을 배치에서 찾지 않고 대상 상자가 쥔 것(`ErasedArray::Inner()`·`ErasedMapShape::valueInner`)을 넘긴다. 묶음의 상자는 늘 자기 배치의 연산을 쥐므로 같은 것이다.
- Soft 원소 `Array`(생성 상자)는 길이 함수가 없다. 원소가 allocator 없이 만들어지지 않아서이며 C++ 멤버의 `resize`와 같은 규칙이다. 같은 형식끼리는 상자 복사(`Complex`)라 필요 없고, 파생 대상 Soft 배열 복사는 7.7절에도 없다.
- 묶음 단계는 첫 단계뿐이다(`ValueLocationBag::ResolveStep`). 그 뒤 struct 안 경로는 보통 길을 탄다. 묶음 필드에는 용도 플래그가 없어 `Flags()`의 시작 값은 0이다.
- 객체 소스 → 묶음 weak 멤버(`ObjectHandle`)도 칸 접근 표로 쓴다.
- 끝 값의 형식 정보를 만드는 함수는 `StateTreeCopyRules::EndTypeOf`로 옮겼다(컴파일과 시험이 같은 것을 쓴다).

**수명**

단계는 배치를 가리키지 않는다(번호와 정적 표). `ErasedArray`·`BagContainer`가 쓰는 대상 배치의 struct 연산은 배치 소유다. binding이 쥔 root lease(`BindingTypes()`)가 배치 등록을 붙잡으므로 template이 사는 동안 유효하다.

### 8.3 에셋과 컴파일(SR2c2)

**에셋 칸**

| Rocks | UE | 자리 |
|---|---|---|
| `StateTree::parametersId`(Guid) | `RootParametersGuid` | 전역 매개변수의 binding id |
| `StateTree::parameters`(`PropertyBag`) | `RootParameterPropertyBag` | 서술과 기본값 |
| `StateTreeState::parametersId` | `Parameters.ID` | 상태 매개변수의 binding id |
| `StateTreeState::parameters` | `Parameters.Parameters` | 서술과 기본값 |
| `StateTreeState::copyParameterBindingsOnTick` | `bCopyParameterBindingsOnTick` | Tick 복사 켜기(기본 거짓) |

- 묶음이 비어 있으면 id가 0이어도 된다. 비어 있지 않은데 id가 0이면 Error다. id는 문맥 data·상태·전환·노드 id와 한 번에 겹침을 검사한다(6장 id 검사에 더한다).
- UE는 생성자에서 id를 새 Guid로 채운다. Rocks 에셋 기본값은 결정적이어야 하므로 편집기(Strata)가 묶음을 처음 채울 때 id를 준다.

**template**

- `DefaultParameters()`: 전역 묶음의 사본. handle은 `GlobalParameterData`(번호 없음)다.
- 상태 매개변수 기본값은 지금 자리(3.8절 `StateTreeCompactParameters`)에 에셋 묶음의 사본을 넣는다.
- `StateTreeCompactState`에 `parameterBindingsBatch`와 `copyParameterBindingsOnTick`을 더한다.

**강한 참조**: 묶음은 담기 규칙(2.3절)이 강한 참조를 막는다. UE의 레벨 Actor 참조 검사(`ValidateNoLevelActorReferences`)에 해당하는 것은 weak Object 값이다. 에셋에 저장된 weak handle은 null이므로 검사할 것이 없다.

### 8.4 매개변수 binding(SR2c2)

**소스**

binding 컴파일의 소스 찾기(7.5절)에 매개변수 둘을 더한다. root는 묶음의 배치 struct이고, 값(InstancedStruct 단계 형식 맞추기)은 기본값 묶음이다.

| 소스 | 볼 수 있는 대상(UE `GetAccessibleStructsInExecutionPath`) |
|---|---|
| 전역 매개변수 | 모든 노드와 모든 상태 매개변수 |
| 상태 매개변수 | 그 상태의 enter condition·task·전환 condition, 그리고 자손 상태의 노드와 매개변수(Subtree에서 멈춤) |

- 출력 binding(노드의 `BindOutput` 멤버 → 매개변수)은 받는다. 노드가 매개변수에 결과를 쓰는 UE의 보통 길이다.

**대상**

- 상태 매개변수의 멤버가 대상이 될 수 있다. 볼 수 있는 소스는 문맥 data, evaluator·전역 task, 전역 매개변수, 조상 상태의 매개변수와 조상 상태의 task다. 자기 자신, 자기 상태의 task, 형제·자손의 것은 볼 수 없다. 진단은 7.5절의 "not updated before" 문장이다.
- 조상 task를 받는 것은 UE 기본(`StateTree.Compiler.EnableBindingSelectionNodeToInstanceData` 참)과 7.5절의 condition 규칙을 따른 것이다. 그 조상이 같은 전환에서 함께 들어가면 task instance가 아직 없어 그 복사만 빠지고, 매개변수는 기본값을 갖는다(8.6절).
- 묶음 멤버에는 용도 플래그가 없으므로 출력 대상이 될 수 없고, Input 필수·Context 자동 binding도 없다(UE와 같다).
- 전역 매개변수를 대상으로 한 binding은 Error다. UE는 CVar `EnableParameterDelegateDispatcherBinding`(기본 거짓)이 켜졌을 때만 Warning을 내고 컴파일이 실패하며, 기본으로는 검사하지 않아 binding이 조용히 쓰이지 않는다.
- 진단의 "node ({Node})" 자리에는 `state ({State}) parameters` 글을 쓴다. "not updated before" 문장의 끝도 `the node` 대신 `the parameters`다.
- binding 컴파일러의 대상 식별을 노드 번호에서 `{노드 번호 | 상태 번호}` 값 하나로 넓힌다. 묶음을 만드는 순서는 노드 번호 순 뒤 상태 번호 순이다(결정적).

### 8.5 실행: 전역 매개변수(SR2c2)

- instance data가 전역 묶음 값 하나를 가진다. Start가 실행 상태를 되돌린 뒤(4.5절 4a) 채우고, Stop의 되돌리기가 비운다(UE `Storage.Reset`).
- Start는 쓸 값의 사본을 지역 값으로 먼저 만든 뒤, 실행 중이던 tree를 멈추고 되돌린 다음 옮겨 넣는다. 인자가 이 instance의 `GlobalParameters()`를 가리켜도(지금 값으로 다시 시작) 되돌리기가 소스를 비우지 못하게 한다.
- Start 인자 `StateTreeStartParameters::globalParameters`(`const PropertyBag*`, 기본 null)가 있고 배치가 template 기본값과 같으면(배치 주소 비교 — 8.2절) 그 사본을 쓴다. 다르면 Error를 남기고 기본값으로 시작한다(UE `ensure` 뒤 기본값 — `:1508`). 사본 할당 실패는 frame 만들기 실패처럼 Start가 Failed다.
- 채우는 때는 시작 상태를 찾기 전이다(UE 순서).
- `StateTreeExecutionContext::SetGlobalParameters(const PropertyBag&)`: 실행 중 통째로 바꾼다. 배치가 다르면 `TypeMismatch`를 돌려주고 바꾸지 않는다. 값은 다음 복사부터 보인다. frame이 없을 때(시작 전·멈춘 뒤) 부르면 `NotReady`다. UE는 받아 두지만 뒤따르는 Start가 지우므로, 쓰이지 않을 값을 조용히 받지 않는다. 판정은 실행 상태(`treeRunStatus`)가 아니라 frame이 있는지로 한다. 실행 상태는 전역 노드 시작과 evaluator tick 뒤에야 Running이 되는데, evaluator `TreeStart`와 전역 task `EnterState`에서 바꾼 값은 UE처럼 받아 첫 선택이 써야 한다.
- `StateTreeInstanceData::GlobalParameters()`: 읽기다.

### 8.6 실행: 상태 매개변수(SR2c2)

**선택 때 임시 자리**

UE는 상태를 고르는 동안, enter condition을 평가하기 전에 그 상태의 매개변수를 만들고 binding을 복사한다(`:7162-7203`). enter condition과 자손 상태의 매개변수가 그 값을 읽기 때문이다. Rocks는 이렇게 한다.

1. 걷기의 보통 길(4.8절 3)에서 상태를 선택에 넣은 뒤, enter condition 앞에서 한다. 공통 조상 길(소스 경로를 그대로 두는 길)에서는 하지 않는다(UE `SelectStateFromSourceInternal`과 같다).
2. 복사할 자리는 선택에 넣은 활성 상태 id로 정한다: 그 id의 임시 자리가 있으면 그것, 없고 활성 상태 가운데 id가 같은 것이 있으면 활성 자리, 둘 다 없으면 기본값 사본으로 임시 자리를 새로 만든다. 그 자리에 입력 묶음을 복사한다. `createNew`로 정하지 않는다. follow 전환의 안쪽 걷기는 아직 들어가지 않은 선택을 활성으로 보므로, `createNew`가 거짓인 것이 활성 자리가 있다는 뜻은 아니기 때문이다. 지금 에셋으로는 그런 id가 나오지 않는다. fallback은 `NextSelectableState`에만 붙고 그 대상과 후보는 늘 뒤 형제라, 펼치는 중인 상태로 돌아가지 않는다. id로 찾으면 이 사실에 기대지 않아도 된다.
3. 활성 자리에 복사한 값은 선택이 나중에 실패해도 남는다(UE와 같다).
4. 소스 자리가 무효라 빠진 복사는 선택에 영향을 주지 않는다(UE `:7201` "The copy can fail"). 할당 실패만 걷기를 실패시킨다. 둘을 가리도록 `CopyBatch`의 결과를 `StateTreeCopyBatchResult`(`Copied`·`Skipped`·`Failed`)로 바꾼다. 지금 부르는 곳의 동작은 그대로다.
5. 매개변수 묶음이 비어 있으면 임시 자리를 만들지 않는다. 읽을 멤버가 없어 결과가 같고 할당을 피한다(UE의 `@todo`).

임시 자리는 활성 상태 id(`StateTreeActiveState::id`)로 가리킨다. id는 고를 때마다 새로 나오므로 후보끼리 섞이지 않는다.

- 소스 찾기(7.9절 `FindSourceRoot`)의 `StateParameterData`: 걷는 중이고 선택 경로에 그 상태가 있으면 그 id로 위 2의 순서(임시 자리 → id가 같은 활성 자리)로 찾는다. 그 밖에는 활성 자리를 본다. 없으면 무효 소스다. id가 다른 활성 자리(같은 상태의 옛 instance)로 바꿔 읽지 않는다.
- 선택 경로는 `SelectState` 안에서만 정해진다. 들어올 때 앞 값을 기억하고 나갈 때 되돌린다(follow 전환이 안에서 다시 부른다). 선택이 요청으로 남은 동안 도는 나가기 복사, 상태 변화 때의 condition, 다른 전환의 condition은 경로가 없으므로 활성 자리를 읽는다.
- UE는 활성 자리를 먼저 본다. 그래서 활성인 상태를 새로 고르는 경우(완료된 상태, `ForceChanged`로 다시 고른 대상) 곧 나갈 활성 자리에 복사하고, 새로 들어간 상태는 기본값을 갖는다. Rocks는 임시 자리를 먼저 보아 새 상태가 새 값을 받게 하고, 나가는 상태의 값은 건드리지 않는다(SRD58).
- 되돌리기: 걷기가 실패하면 그 걷기가 만든 임시 자리도 지운다. 선택이 요청으로 남으면 그 id의 임시 자리도 남고, 들어가기가 끝나거나 호출이 끝날 때 모두 지운다.
- 할당 실패는 condition instance와 같다(4.12절): Error, `requestedStop = Failed`, 그 걷기는 거짓이다.

**들어가기**: `PushStateSlots`가 그 id의 임시 자리가 있으면 값을 옮기고, 없으면 기본값을 복사한다. 들어가기에서 매개변수 binding을 다시 복사하지 않는다(UE는 연결 상태만 — `:3786`).

**Tick**: `copyParameterBindingsOnTick`이면 상태마다 task tick 앞에서 복사한다(`:4820`). 그 상태에 tick할 task가 없어도 복사한다. 상태 반복이 그 상태에 이르면 늘 복사하고, 앞 상태에서 완료 판정에 드는 task가 실패해 반복이 끝나면(`:5030`) 뒤 상태는 복사하지 않는다.

**자리 접근**: 소스 root와 복사 대상은 `StateTreeCompactParameters`가 아니라 그 안 묶음 값이다. 형식 검사도 묶음 배치 id로 한다.

**SR2c2 구현 결정**

- 매개변수 실행 몫은 `StateTreeExecutionCore`의 새 파일 `StateTreeExecutionParameters.cpp`다. 임시 자리 목록은 `StateTreeExecutionCore`가 가진다(호출 하나 동안만 산다). 할당은 instance data의 allocator다.
- 걷기의 되돌리기는 임시 자리 수를 기억했다가 그 수로 줄인다. 자리는 만든 순서로 뒤에 붙으므로 그 걷기가 만든 것만 지워진다.
- 같은 id의 자리가 이미 있으면 새로 만들지 않고 다시 복사한다. 그래서 한 id의 임시 자리는 하나다.
- 매개변수 소스 root는 묶음의 `Data()`다. 실행 중 배치 id가 컴파일 때와 다르면 Fatal `StateTree binding parameter layout changed`(내부 오류)다. 자리는 늘 template 기본값의 사본이고, 밖에서 받는 묶음은 배치 주소로 이미 확인했다.
- 빈 매개변수가 대상인 binding은 Error `... binding target ({Id}) has no data`다. 전역 매개변수가 대상이면 Error `... binding target ({Id}) is the global parameters, which can not be bound`다.
- 매개변수 id 테이블은 빈 묶음이라도 id가 있으면 넣는다. 그래서 빈 묶음의 id도 겹침 검사를 받는다.
- 시작 실패(시작 상태를 못 찾음 등) 뒤에는 `GlobalParameters()`에 이 Start가 채운 값이 남는다. 다음 Start나 Stop이 되돌린다. frame이 없으므로 `SetGlobalParameters`는 `NotReady`다.

### 8.7 property ref(SR2c3)

노드가 값의 사본이 아니라 소스 자리를 가리키고 실행 중 읽고 쓴다. 세부(필드 형식 지정자, MetaCompiler 변경)는 SR2c3 착수 때 이 절에 더한다. 지금 정하는 것은 뼈대다.

- 노드 instance data 멤버 `StateTreePropertyRef`가 template 참조 표의 번호를 가진다. 컴파일이 instance 기본값에 번호를 써 넣는다(UE `RefAccessIndex`).
- 가리킬 수 있는 소스(UE `IsPropertyAccessibleForPropertyRef`): 전역·상태 매개변수, 그리고 evaluator·전역 task·상태 task의 `BindOutput` 멤버와 그 자체가 property ref인 멤버. event 소스는 SR3이 더한다. 문맥 data·condition은 안 된다. 대상 형식은 정확히 같아야 한다(파생·승격 없음).
- 다른 property ref를 가리키는 연쇄는 그 ref의 번호를 다시 쓴다. frame을 건너는 연쇄(연결 상태)는 SR4다.
- 묶음의 수·enum·참조 멤버는 C++ 값의 주소가 없다(8.2절). 그래서 UE `GetMutablePtr<T>` 하나 대신, 어디서나 되는 `TryRead`·`TryWrite`와 주소가 있는 값만 주는 `GetMutablePtr`를 둔다(SRD59).
- 묶이지 않은 ref는 Optional이 아니면 컴파일 Error다. 연쇄가 가리킨 ref가 묶이지 않았을 때도 대상 ref가 Optional이 아니면 Error다.

### 8.8 시험

| 시험 | 내용 |
|---|---|
| Core `ValueLocation_Bag*`(SR2c1) | 종류마다 load·store와 정규형(음수 좁은 정수·enum을 쓴 뒤 묶음 `GetInt64`·`PropertyBagIdentical`이 같은 값), struct 멤버 안 경로, 생성 상자 Array·`ErasedArray` 원소와 길이, 범위 밖 miss, 묶음 멤버 안으로 내려가기 거부, 없는 서술 id |
| `StateTreeCopyValues_Bag*`(SR2c1) | 복사 함수를 바로 부른다(묶음이 binding root가 되는 것은 SR2c2부터다). 묶음 → C++ 멤버, C++ 멤버 → 묶음, 묶음 → 묶음의 복사 종류 전부(승격·강등 포화·weak·Soft·Class·Array·Map·Set), enum 배열의 길이와 이웃 원소 보존, Map·Set ↔ C++ Error, 할당 실패 때 대상 그대로 |
| `StateTreeParameters_Compile*`(SR2c2) | id 규칙(빈 묶음 0 허용·0 Error·겹침), 접근 규칙 표의 줄마다 양성·음성(조상 상태의 매개변수·task, 형제 상태, 자기 상태의 task, 자기 자신), 전역 대상 Error, 출력 binding, 결정적 결과(같은 에셋 두 번) |
| `StateTreeParameters_Global*`(SR2c2) | 기본값, Start 인자, 배치가 다른 인자(Error 뒤 기본값 — 같은 id의 옛 revision 포함), 자기 `GlobalParameters()`로 다시 시작, `SetGlobalParameters`(다음 복사부터·형식 다름·시작 전·멈춘 뒤·`TreeStart`와 전역 `EnterState` 안에서 바꾼 값을 첫 선택이 읽음), 노드 출력으로 쓰기, Stop 뒤 다시 Start하면 기본값 |
| `StateTreeParameters_State*`(SR2c2) | enter condition이 새 값을 읽음, 자식 매개변수가 부모 임시 자리를 읽음, 실패한 후보의 임시 자리가 다음 후보에 보이지 않음, 유지되는 상태는 활성 자리 갱신, 완료된 상태를 다시 고르거나 `ForceChanged`로 다시 고르면 새 값(나가는 task와 나가는 동안의 condition은 옛 값), 조상 task 소스가 아직 없으면 기본값으로 들어감, Tick 마커 켬·끔(tick할 task가 없는 상태, 앞 상태의 완료 판정에 드는 실패·들지 않는 실패), TryFollowTransitions(따라간 자식이 follow 상태의 임시 자리를 읽음, 사슬에서 같은 상태가 새 id로 다시 후보가 되고 선택 도중 바뀐 전역 값을 받음), 다시 고르기가 실패해도 활성 자리에 복사한 값은 남음 |
| `StateTreeParameters_Failure*`(SR2c2) | 전역 사본·상태마다 임시 자리 만들기 실패, 선택 때 문자열 복사의 할당 하나만 실패(enter condition을 부르지 않고 뒤 형제로 감, tree는 Failed), Tick 복사 실패 |
| `StateTreeCompile_Deterministic`·`StateTreeAsset_PackageRoundTrip`(SR2c2) | 표본 트리에 전역·상태 매개변수, 그 사이 binding, Tick 복사 마커를 넣어 결정적 결과와 저장·복원을 본다 |

걷기가 실패할 때 임시 자리를 지우는 것(8.6절)은 시험으로 가리지 않는다. id가 겹치지 않아 남아도 값이 달라지지 않고, 호출이 끝나면 함께 사라진다. 코드 검토로 확인한다.

### 8.9 앞 장 변경

- 1.7절 표: SR2c를 SR2c1–SR2c3으로 나눈다.
- 3.4·3.5절 에셋 칸, 3.7절 id 검사, 3.8절 `DefaultParameters()`·상태 자리 기본값·`StateTreeCompactState` 칸.
- 4.8절 걷기(임시 자리), 4.9절 들어가기(자리 채우기), 4.10절 Tick, 5.2절 Start 인자.
- 7.2절 "묶음 안으로는 내려가지 않는다"는 묶음 멤버 이야기다. 묶음 배치가 root인 경우는 8.2절이다. 7.5절 소스 표, 7.7절 복사 종류. 7.9절의 UE `WithValidation` 이야기(첫 무효 소스에서 묶음을 멈추는 차이가 드러나는 곳)에 선택 때의 매개변수 복사를 더하고, `CopyBatch`의 결과를 셋으로 고친다.

각 단계의 구현이 해당 장을 고친다.

### 8.10 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD56 | 외부 전역 매개변수(`ExternalGlobalParameterData`)를 넣지 않는다 | 쓰는 곳이 UAF 하나이고, 메모리 주소를 복사 정보마다 등록하는 모양이라 소비자 없이는 시험할 수 없다. 자리 종류 enum에 뒤에 더할 수 있다 |
| SRD57 | 묶음 멤버는 단계 `RuntimeMember`와 칸 접근 표(`load`·`store`)로 푼다. 칸 저장 모양은 바꾸지 않는다. 묶음의 형식 지움 Map·Set ↔ C++ Map·Set은 Error다 | 칸 정규형은 해시·같음·wire가 기대므로 native 주소로 쓰면 깨진다. Map·Set의 C++ 쪽은 원소를 형식 없이 넣는 함수가 없다. 필요해지면 값 자리에 그 함수를 더한다 |
| SRD58 | 선택 때 임시 자리를 활성 상태 id로 가리키고 활성 자리보다 먼저 본다 | UE는 활성인 상태를 새로 고를 때 곧 사라질 자리에 복사하고 새 상태에 기본값을 준다. binding한 값이 조용히 사라지는 결과라 따르지 않는다 |
| SRD59 | property ref는 `TryRead`·`TryWrite`를 기본으로 하고 `GetMutablePtr`는 주소가 있는 값만 준다 | 묶음의 수·enum·참조 멤버에는 C++ 값의 주소가 없다 |
