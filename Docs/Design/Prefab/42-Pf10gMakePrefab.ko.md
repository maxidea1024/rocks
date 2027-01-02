# prefab 설계 — PF10g 선택한 Actor를 prefab으로 만들기

[목차](README.ko.md). [38장](38-Pf10Stages.ko.md) 16.45.14절의 세부 설계다.

#### 16.45.21 PF10g 세부 설계(2027-01-02)

상태: 교차 검증을 반영했다(2027-01-02). PF10g1–g3의 코드를 썼고 빌드와 시험 전이다(2027-01-03). 바뀐 것은 이 절의 끝에 있다.

**지금 코드에서 모자란 것.** 16.45.14절의 규칙은 그대로 두고, 코드를 읽어 찾은 틈을 적는다.

- `SavePrefab`은 루트의 지금 값을 그대로 본문에 쓴다. 기준점을 뺀 자리로 저장할 길이 없다. 중첩 인스턴스의 자리도 같다.
- 고른 Actor가 밖의 Actor에 붙어 있으면 본문 인코딩이 부모를 밖의 참조로 보고 거부한다.
- 더한 Component의 NodeGuid는 부르는 쪽이 주어야 한다. 레벨의 보통 Actor에는 그 값이 없다.
- 지우기(`DeleteRecorded`)는 들어오는 강한 참조를 끊는다. 옮길 수는 없다.
- `SoftEntityId`와 weak 참조를 옮기고 기록하는 길은 복제와 지우기 어디에도 없다. 복제의 대응표는 새로 만드는 사본에만 쓴다.

**누가 무엇을 하나.**

| 부품 | 몫 |
|---|---|
| `PrefabEditor` | 기준점을 주고 저장하기(M1), 노드의 옛 handle과 주소의 표 |
| `EditorBackend` | 검사, 에셋 만들기, 레벨 바꾸기와 기록 |
| Strata | 메뉴, 경로와 기준점을 고르는 창, 거부 알림 |

**순서.**

1. 검사한다(`CheckMakePrefab`). World를 바꾸지 않는다.
2. 고른 것을 보통 Actor와 인스턴스로 나누고(`SplitPlacedActors`), 부착된 것을 함께 넣는다.
3. 기준점을 정한다.
4. 에셋을 만들고 저장한다(M1). 여기까지 실패하면 레벨은 그대로이고 새 패키지도 남지 않는다.
5. 새 인스턴스를 놓고 **바로 기록한다**(`PlacePrefabsRecorded`).
6. 밖에서 고른 것을 가리키던 참조를 새 노드로 옮긴다(M2). 쓰면서 열린 Transaction의 값 단계에 기록된다.
7. 고른 것을 지우고 기록한다(`DeleteRecorded`). 이 함수의 참조 끊기는 짝이 없는 것만 만난다. 6과 같은 값 단계에 들어가고, 첫 기록 규칙이 처음 값을 지킨다.

기록은 놓기, 참조, 지우기 차례여야 한다. redo는 앞에서부터 적용하므로, 참조를 쓸 때 새 노드가 이미 있어야 한다. undo는 거꾸로라 원래 Actor가 먼저 같은 handle로 돌아오고, 참조가 그것을 다시 가리키고, 인스턴스가 사라진다. 놓기의 기록을 끝으로 미루면 값 기록이 앞에 들어가 redo가 참조를 잃는다.

놓은 뒤부터 지우기 전까지 원래 Actor와 새 노드가 함께 있다. 복제할 때와 같다. 놓은 노드의 Entity ID는 새 `instanceGuid`에서 유도하므로 겹치지 않는다.

**M1 — 기준점을 주고 저장한다.** `PrefabSaveInput`에 더한다.

```cpp
// 저장할 본문과 중첩의 자리를 다시 잡는 값이다. 없으면 지금 값을 그대로 쓴다.
struct PrefabSaveSpace {
    // World의 이 점(cm)이 prefab의 원점이 된다. 회전과 scale은 그대로다.
    Vec3d pivot{};
};
Optional<PrefabSaveSpace> space;
```

- 부모가 없거나 밖에 있는 루트 Component의 상대 Transform은 World Transform에서 `pivot`을 뺀 것이 된다. 부모, socket, 절대 표지는 비운다. 절대 표지가 남으면 배치의 자리를 따르지 않는다. 부모가 함께 저장하는 본문 Actor면 상대 값을 그대로 둔다.
- 밖의 부모가 기울임(shear)을 만들면 TRS로 적을 수 없다(`TryWorldTransform`이 `Unsupported`). 조용히 모양을 바꾸지 않고 검사에서 거부한다.
- 중첩 배치의 자리는 World 자리에서 `pivot`을 뺀 것이다. 수집이 적는 자리는 레벨 좌표라 쓰지 않는다.
- 구현은 저장하는 동안만 root의 값을 바꿔 두었다가 되돌린다(`RootTransformSaveSwap`). 옮긴 Level을 저장할 때 쓰는 `LevelTransformSaveSwap`과 같은 방식이고, 통지, dirty, 기록, 월드 행렬 갱신이 없다. revision을 세는 두 번째 인코딩까지 이어진다. 새 값을 모두 구한 뒤에 바꾼다.
- 본문을 임시 Registry에 올려 다시 인코딩하는 길은 쓰지 않는다. 코드가 훨씬 길고, 두 번째 인코딩이 중첩을 가리키는 행을 잃는다. 저장용 World를 따로 띄우는 길도 쓰지 않는다. 타입마다 등록 hook이 돌고 원래 Entity ID를 다시 맞춰야 한다.
- 저장이 끝나면 `savedNodes`에 `객체 → 주소`의 표를 준다.
- 디스크 저장만 뺀 `WritePrefabPackage`를 둔다. 에셋 만들기의 init이 쓴다.

**NodeGuid.** Actor의 노드는 `entityGuid`, 선언 subobject는 유도한 값이라 정해져 있다. 더한 Component는 부를 때마다 새로 만들어 이 호출 동안 기억한다(`PrefabEditSession`의 발급과 같다). 저장이 두 번 인코딩하므로 같은 노드에 같은 값을 주어야 한다.

**M2 — 참조를 옮긴다.**

| 가리키는 값 | 길 |
|---|---|
| 강한 참조 | `CutStrongReferences`에 null 대신 짝을 쓰는 콜백을 준다(`UndoReferenceValue::ReplaceTargets`). 짝이 없으면 지금처럼 null이다. 짝이 있으면 Required를 이유로 거부하지 않는다 |
| weak 참조 | `ReplaceReferences`의 weak 순회와 같이 찾되, 바꾸기 전 값을 값 기록으로 남긴다. 짝이 없으면 둔다 |
| `SoftEntityId` | `MayHoldSoftEntityIds`가 참인 타입만 훑어 바꾸고 값 기록으로 남긴다. 표는 소유 Level마다 다르다(`DuplicateEntityIds`) |
| 이벤트 연결 | 값 기록에 들어가지 않는다. 첫 판은 거부한다(`FixedReference`) |
| 다른 인스턴스의 값 | 객체 참조는 이미 저장할 수 없으므로 `SoftEntityId`만 만난다. 명시 표지는 더하지 않는다. 밖의 Actor를 가리키는 값은 원형에 있을 수 없어 옮기기 전과 뒤 모두 원형과 다르고, 표지는 원형과 같은 값을 지킬 때만 쓰인다 |

- World 장부의 간선(`Level.actors` 등)은 바꾸지 않는다. 지우기와 같은 거르기를 쓴다. 바꾸면 새 Actor가 목록에 두 번 들고 원래 것이 빠진다. 지울 것 안의 객체가 가진 참조도 모두 뺀다. 짝이 없는 노드도 마찬가지다.
- `SoftEntityId`의 값은 같은 Level에서는 지역 Guid이고 다른 Level에서는 World의 ID다. 유도식을 손으로 계산하지 않는다. 원래 Actor와 새 Actor에서 두 값을 읽어 짝을 짓는다. 중첩은 `entityFrame`이 있을 수 있다.
- 열지 않은 Level이 가리키는 것은 고칠 수 없다. 한계로 둔다.
- 한 필드가 강한 참조와 `SoftEntityId`를 함께 담으면 기록 하나로 써야 한다. 할 수 없는 모양이면 거부한다.
- 기록할 수 없는 모양(정적 배열, struct 안의 강한 참조)이 고른 것을 가리키면 거부한다. 읽기 전용 Level의 객체가 가리켜도 거부한다. 모두 에셋을 저장하기 전에 본다.
- 식생은 기반 Component를 `SoftEntityId`로 기억하고, Transaction이 닫힐 때 찾지 못하면 그 식생을 없앤다. 그래서 `SoftEntityId`를 빠짐없이 옮겨야 한다. 더한 Component의 이름이 새 인스턴스에서도 같은지 구현할 때 확인한다(`subPath`가 이름에 기댄다).
- 부착(`SceneComponent.attachParent`)은 weak 필드지만 옮기지 않는다. 부모의 자식 목록은 저장하지 않는 장부라 값만 바꾸면 둘이 어긋난다. 고른 Actor에 붙은 것은 함께 들어가므로 밖에 남는 자식은 없다. 지우기와 놓기의 기록이 부착을 맡는다.
- Transient 필드와 Level 객체의 배치 기록은 보지 않는다. 배치 기록은 저장할 때 펼친 객체에서 다시 뜬다. 펼치지 못한 인스턴스의 기록이 가리키던 것은 옮겨지지 않는다. 한계로 둔다.
- 구현은 `ReferenceMove`다(EditorBackend). `Check`가 쓰지 않고 거부할 것을 찾고, `Move`가 쓸 값을 모두 준비한 뒤 `CutStrongReferences`와 `SwapRecorded`로 쓴다. 뒤 단계가 실패하면 `Revert`가 되돌린다. `SwapRecorded`는 준비한 값 상자를 객체와 맞바꾸고 기록한다.

**중첩으로 넣는 인스턴스.** 고른 인스턴스의 배치를 그대로 떠서 중첩으로 저장한다(`PrefabSaveInput::nested`). NodeGuid는 원래 `instanceGuid`다. 명시 표지와 더한 노드의 NodeGuid는 `PrefabSaveInput::inputs`에 `PrefabPlacementSync::FillCaptureInput`을 넘겨야 담긴다. 인스턴스 하나만 골랐어도 새 prefab을 만든다. variant 만들기와 다르다. 부착된 인스턴스는 부모가 어디든 수집이 거부한다. 편집기도 그런 부착을 막는다(E8). 보통 Actor가 고른 인스턴스에 붙은 것도 저장할 수 없다. 둘 다 에셋을 만들기 전에 거부한다. 푸는 것은 중첩의 부착을 저장하는 일(E8, PF10f)이다. 인스턴스가 함께 고른 보통 Actor를 객체로 가리키는 경우도 거부한다(E8).

**기준점.** UE와 같다. 종류가 Actor면 고르지 않은 레벨 Actor도 기준이 된다. 충돌하지 않는 Component와 자식 Actor 컴포넌트까지 넣은 경계 상자를 모두 합친다. 상자가 비었으면 그 Actor의 자리를 쓴다. 모두 비었으면 World 원점이다. 기본은 바닥 가운데다.

**이름과 폴더.** 고른 Actor의 이름은 원형 노드에 남는다. 폴더는 비운다. UE도 폴더를 비운다. 새 인스턴스의 폴더는 고른 Actor가 모두 같은 폴더면 그 폴더이고, 아니면 비운다. 이름은 비운다. 놓을 때와 같다. UE는 에셋의 이름을 붙이지만, Rocks는 빈 이름을 prefab 이름으로 보인다.

**선택.** 만든 뒤 새 인스턴스를 고른다. undo하면 원래 선택으로 돌아온다.

**API.** 에셋 세션이 필요하므로 16.45.14절의 모양에 인자를 하나 더한다.

```cpp
Result<Guid> MakePrefabFromActorsRecorded(EditorAssetSession& assets, TransactionHistory& history,
                                          World& world, const MakePrefabRequest& request,
                                          MakePrefabFailure* failure = nullptr) noexcept;
```

- 에셋은 `EditorAssetSession::CreateAsset`의 길로 만든다. 경로에 이미 에셋이 있으면 거부한다(`AssetNameChoice::Exact`). init이 `SavePrefab`에 해당하는 일을 한다. `SavePrefab`이 저장까지 하므로, 칸만 채우는 함수를 떼어 init과 `SavePrefab`이 함께 쓴다.
- 에셋 만들기는 에셋의 되돌리기 기록에 남는다. 참조자 검사는 디스크 색인과 열린 패키지를 본다. 저장하지 않은 레벨이 쓰는 prefab은 놓칠 수 있다. 구현할 때 확인하고, 놓치면 레벨 쪽이 놓인 배치를 알리게 한다.
- 열린 Transaction이 없으면 거부한다. 기록하지 않는 길은 두지 않는다. 고른 Actor를 잃을 수 있는 편집이기 때문이다.

**거부.**

| 경우 | 까닭 |
|---|---|
| 빈 목록, 다른 Level이 섞임 | `Empty`, `SeveralLevels` |
| WorldSettings, 레벨 스크립트 Actor, 저장하지 않는 Actor, 자식 Actor | `Unsaveable` |
| 지형, 칠한 식생 등 native 편집 데이터가 있음 | `NativeData` |
| 읽기 전용 Level | `ReadOnlyLevel` |
| 밖을 가리키는 객체 참조나 `SoftEntityId` | `OutsideReference` |
| 밖에서 가리키는데 옮기거나 기록할 수 없는 모양, 이벤트 연결 | `FixedReference` |
| 밖의 부모가 만든 기울임 | `Shear` |
| 부착된 인스턴스, 인스턴스에 붙은 본문 Actor, 고른 것의 자식 Actor에 붙은 다른 Actor(자식은 저장하지 않는다) | `NestedAttachment` |
| 중첩으로 넣을 수 없는 인스턴스 | `Instance`. `PlacedPrefabRefusal`을 함께 준다 |
| 고른 것의 일부만 지울 수 있음(지형 구역처럼 주인이 있는 Actor) | `PartOfAnother` |

16.45.14절은 밖을 가리키는 객체 참조만 거부한다고 했다. 본문 인코딩은 밖을 가리키는 `SoftEntityId`도 거부하므로 같이 거부한다.

**거부를 찾는 자리.** 선택의 구성, 읽기 전용 Level, 기울임, 인스턴스, 이벤트 연결, 밖에서 들어오는 참조는 에셋을 만들기 전에 본다. 밖을 가리키는 참조와 native 편집 데이터는 본문을 인코딩하며 찾고, 그 진단을 거부로 바꾼다. 인코딩이 실패하면 새 패키지를 닫으므로 이때도 에셋은 남지 않는다. 에셋을 만든 뒤에 실패하면 `MakePrefabFailure::asset`이 남은 prefab을 알린다.

**실패.** 기록한 구조 단계 하나만 빼는 길은 없다. 5 뒤에 실패하면 참조를 영수증(`CutReceipt`)으로 되돌리고, 놓은 인스턴스를 `RemovePlacedPrefabsRecorded`로 지운다. 놓기와 지우기가 함께 남지만 World는 처음과 같다. 그것도 실패하면 오류를 돌려주고, 부르는 쪽이 Transaction을 취소한다. 명령이 연 가장 바깥 Transaction은 `FinishCommandScope`가 이미 그렇게 한다. 에셋은 남기고 경로를 알린다.

**단계.**

| 단계 | 하는 일 |
|---|---|
| PF10g1 | `PrefabSaveSpace`, 칸만 채우는 함수, 주소 표(PrefabEditor) |
| PF10g2 | 참조 옮기기와 기록(EditorBackend) |
| PF10g3 | 검사, 기준점, 에셋 만들기, 레벨 바꾸기 |
| PF10g4 | `WorldCommands`의 명령. 화면은 Strata에 넘긴다 |

**시험.**

| 묶음 | 보는 것 |
|---|---|
| 자리 | 기준점 넷, 밖의 부모, 회전과 scale이 있는 부모, 옮겨 놓은 Level. 만든 뒤 모든 Component의 World 자리가 그대로다 |
| 내용 | 더한 Component, 부착된 Actor, 중첩 인스턴스와 그 override, 저장하고 다시 연 레벨 |
| 참조 | 강한, weak, `SoftEntityId`, 다른 인스턴스의 `SoftEntityId`와 표지, 다른 Level. 안에서 안으로. 장부의 목록에 같은 Actor가 두 번 들지 않는다 |
| 식생 | 바위에 심은 식생이 만들기, undo, redo 뒤에도 남는다 |
| 되돌리기 | 같은 handle, 참조, 부착, 선택. redo 뒤도 같다 |
| 거부 | 표의 줄마다. 에셋과 레벨이 그대로다 |
| 실패 | 저장 실패, 기록한 단계마다 그 뒤의 실패, 할당 실패를 자리마다. 레벨이 그대로다 |

**교차 검증에서 바뀐 것.**

| 처음 | 고친 것 |
|---|---|
| 기록을 끝에서 모두 한다 | 놓기를 먼저 기록한다. 아니면 redo가 참조를 잃는다 |
| 실패하면 한 것을 거꾸로 되돌린다 | 기록한 단계는 뺄 수 없어, 놓은 것을 기록하며 지운다 |
| 이벤트 연결도 옮긴다 | 값 기록에 들지 않아 첫 판은 거부한다 |
| 중첩의 노드에 붙은 루트는 상대 값을 둔다 | 본문과 중첩의 부착은 저장할 수 없다. 미리 거부한다 |
| 정하지 않음 | World 장부 거르기, 기울임, Level마다의 ID 표, 명시 표지, 식생의 기반 |
| 본문을 두 번 인코딩한다 | 구현하며 저장하는 동안만 값을 바꿔 두는 길로 바꿨다(`LevelTransformSaveSwap`의 선례) |

새 prefab을 저장해도 그것을 쓰는 인스턴스가 없어 전파는 할 일이 없다.

## 만들기 화면 (PF10g5)

UE `LevelInstanceEditorModule`의 Create Level Instance와 차례를 맞춘다. 코드는 LevelEditor의 `Private/Prefab`에 있다.

1. viewport와 Outliner의 Actor 메뉴에 `Level` 하위 메뉴를 두고, `Actor Selection` 절에 `Create Prefab...`을 둔다. 도는 게임의 World에서는 꺼진다.
2. 창 `New Prefab`이 기준점의 종류와 기준 Actor를 묻는다. 기준 Actor의 처음 값은 고른 첫 Actor다. 종류가 Actor가 아니면 고를 수 없고, 종류가 Actor인데 비었으면 OK가 꺼진다.
3. `Always show dialog`를 끄면 다음부터 창을 건너뛴다. 종류와 이 값은 사용자 설정 `Editor.MakePrefab`에 남는다.
4. 경로 창에서 새 에셋의 폴더와 이름을 고르면 `WorldCommands::MakePrefab`을 부른다.
5. 실패하면 창 `Create from selection failed`로 까닭을 알린다. UE는 로그를 보라고만 하지만, Rocks는 거부마다 글을 둔다.

UE와 다른 것: UE는 만들 수 없는 선택이면 항목을 숨긴다. Rocks는 항목을 두고 고른 뒤에 까닭을 알린다. 메뉴를 열 때마다 레벨의 참조를 모두 훑지 않기 위해서다. 체크 상자는 UE에서 단추 아래 줄이지만, 여기서는 공용 대화상자의 단추 줄 왼쪽이다.
