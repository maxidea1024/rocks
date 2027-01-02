# 2. 도구 틀 (MM1)

## 2.1 도구

```cpp
// 메시를 고치는 도구 하나다. 시작할 때마다 새로 만들고 끝나면 부순다.
class MeshTool : public EditorViewportInteraction {
public:
    virtual Result<void> Start(MeshToolContext& context) noexcept = 0;
    // end가 Accept면 결과를 context.Commit으로 넘긴다. 실패하면 도구는 끝나지 않는다.
    virtual Result<void> Finish(MeshToolEnd end) noexcept = 0;

    virtual bool HasAccept() const noexcept;    // 기본 참
    virtual bool CanAccept() const noexcept;    // 바뀐 것이 있는가
    virtual Result<void> DrawElements(const render::ViewDesc&, SceneViewElements&) noexcept;
    virtual bool NeedsTick() const noexcept;
    virtual void Tick(double seconds) noexcept;
    virtual bool OnKeyEvent(const ui::KeyEvent&) noexcept;
    // 사용자가 설정을 고쳤거나, 고친 것을 되돌렸거나 다시 했다.
    virtual void OnSettingsChanged() noexcept;
};
```

기즈모 대상(`GizmoTarget`)은 처음 쓰는 도구(MM6, MM8)와 함께 더한다. 지금 더하면 시험할 쓰임이 없다.

`HasAccept`가 거짓인 도구는 고치는 대로 결과이고 `Complete`로 끝난다. 화면에는 Accept와 Cancel 대신 Complete 하나가 보인다.

## 2.2 세션

도구의 목록은 `MeshToolRegistry`에 있다. 모듈이 하나를 갖고 창들이 나눠 쓴다. 창마다 등록하면 도구를 더하는 플러그인이 창이 열릴 때마다 불려야 하고, 도구 설정의 지난번 값이 창을 닫을 때 사라진다.

- `Register(MeshToolDesc)`: id, 이름, 도움말, 아이콘, 묶음, 설정 class, 쓸 수 있는지 묻는 함수, 만드는 함수. 토큰을 놓으면 뗀다. 켜진 도구를 떼면 모든 창에서 먼저 `Cancel`로 끝낸다. 기록부가 바쁘면 쉬게 된 뒤 끝내고, 그때까지 세션이 도구 모듈의 코드 lease를 쥔다.

`MeshToolSession`은 등록된 도구를 시작하고 끝낸다. 창이 하나를 갖는다.

- `Start(id)`: 켜진 도구가 있으면 먼저 끝낸다. 수락할 수 있으면 수락, 아니면 취소, 둘 다 없는 도구면 완료다(`ITF/Private/InteractiveToolManager.cpp` 264–290행, 기본값 `CustomizableAcceptIfAble`). 앞 도구의 수락이 실패하면 새 도구를 시작하지 않고 앞 도구가 남는다.
- `End(MeshToolEnd)`: 2.4절의 차례로 끝낸다. `Finish`가 실패하면 도구는 켜진 채 남는다. `Cancel`은 실패할 수 없다. 오류를 돌려주면 Error를 남기고 끝낸다.
- 도구의 함수나 알림 안에서 부른 `Start`와 `End`는 그 함수가 끝난 뒤로 미룬다. 자기 안에서 부서지지 않는다. 기록부가 바쁠 때의 요청은 다음 `Tick`에 한다. 마지막 요청 하나만 남긴다. 미룬 요청은 성공으로 돌려주고, 그때의 실패는 Warning이다.
- 알림(`MeshToolListener`): 시작함, 끝남(까닭 포함), 설정이 바뀜, 도구 목록이 바뀜. 패널과 덮개가 듣는다.

세션은 창, 에셋, 스킨 메시를 모른다. 창이 구현하는 `MeshToolHost`가 대상을 준다: 편집 중인 메시, 미리보기 viewport, 기록부, 작업 스레드, 알림 글. 도구는 이것을 바로 만지지 않고 `MeshToolContext`로 쓴다. 그래야 도구의 기록과 결과가 늘 세션의 차례를 거친다. 그래서 창 없이 시험하고, 레벨의 모델링 모드도 같은 세션을 쓴다.

## 2.3 키

세션이 미리보기 viewport의 도구(`EditorPreviewViewportTool`)가 된다. 스킨 메시 창에는 이미 `SkeletalMeshViewTool`이 있어 viewport에 거는 것은 지금처럼 그것이고, 그것이 세션을 품는다(천 칠하기를 품는 방식과 같다). 도구가 켜진 동안 본 고르기와 섹션 고르기는 도구가 허락할 때만 한다.

Enter는 수락하거나 완료하고, Esc는 취소하거나 완료한다. UE는 레벨의 모델링 모드에서만 두 키를 잇는다(`MTE/Private/ModelingToolsEditorMode.cpp` 2149행과 2159행). 우리는 세션이 이어 두 곳이 같다. 글 칸에 초점이 있으면 그 칸이 먼저 받는다. 천 칠하기와 도구는 함께 켜지지 않는다. 하나를 켜면 다른 하나가 끝난다.

## 2.4 되돌리기

도구가 켜진 동안의 변경은 `MeshToolStep`으로 문서 기록부에 들어간다. 도구는 이미 한 변경을 `MeshToolChange`(다시 하기, 되돌리기, 크기)로 `context.Record`에 넘긴다. 메시의 변경이면 `MeshToolMeshChange`가 `MeshChange`를 담는다. 이 단계는 에셋의 내용을 바꾸지 않으므로(`ChangesContent`가 거짓) 문서에 저장할 것이 생겼다고 표시되지 않는다. 단계의 크기(`SnapshotBytes`)는 쥔 변경의 byte다.

**시작.** "도구 시작" 단계를 하나 넣는다. 사용자가 이것까지 되돌리면 도구가 취소된다. 기록부가 적용하는 동안에는 단계를 뗄 수 없으므로 취소를 예약하고, 기록부가 쉬게 된 첫 `Tick`에서 끝낸다. 예약이 있는 동안 도구는 입력과 계산 결과를 받지 않는다. 그 전에 다시 하기로 시작 단계가 돌아오면 예약을 지운다.

**끝.** 수락은 아래 차례다.

1. 바깥 Transaction을 연다.
2. `Finish(Accept)`를 부른다. 도구는 결과를 `context.Commit`으로 넘긴다. 실패하면 Transaction을 취소한다. 도구와 도구 안의 되돌리기는 그대로 남는다.
3. 에셋에도 적용하기로 했으면 같은 Transaction에서 적용한다(3.3절). 적용이 실패하면 고친 것은 편집 중인 메시에 남고 도구는 끝난다. 까닭은 Error다.
4. Transaction을 닫고 도구의 단계를 뗀다. 떼기가 성공한 뒤에만 도구와 설정 객체를 부순다.

떼기 전에 Inspector가 고치던 값을 확정한다. 취소면 버린다. Inspector가 연 Transaction이 남아 있으면 항목이 목록에 남기 때문이다. 기록부가 바빠서(Busy) 떼지 못하면 도구는 "끝나는 중"으로 남아 입력을 받지 않고, 다음 `Tick`에 다시 뗀다. 취소도 같다.

사용자는 되돌리기 한 번으로 수락 전으로 간다. 도구가 다시 켜지지는 않는다(UE와 같다). 취소는 단계를 떼기만 한다. 되돌리기 목록은 도구를 켜기 전과 같다. 예외는 둘이다.

- 도구를 켤 때 지워진 다시 하기 목록은 돌아오지 않는다(UE와 같다).
- 도구 안의 기록이 커서 기록부의 예산을 넘으면 오래된 항목부터 밀려난다. 시작 단계가 밀려나면 되돌리기로는 도구를 취소할 수 없고, Cancel 단추와 Esc로는 된다.

어떻게 끝나느냐에 따라 적용이 다르다.

| 끝나는 길 | 도구 | 에셋에 적용 |
|---|---|---|
| Accept 단추, Enter | 수락 | 고른 대로(MMD6) |
| Cancel 단추, Esc | 취소 | 안 함 |
| 다른 도구 시작, 요소 선택 방식 바꾸기 | 수락할 수 있으면 수락, 아니면 완료나 취소 | 안 함 |
| 창의 저장 | 위와 같다. 저장한 뒤 같은 도구를 다시 켠다 | 함 |
| 밖에서 에셋을 고치는 명령(3.4절) | 위와 같다 | 함 |
| 창 닫기 | 위와 같다 | 물어서 정한다 |
| 모두 저장, 끝내기의 저장, 다른 창이 함께 저장, 자동 저장 | 그대로 켜져 있다 | 안 함(MMD7) |

**기록부에 더하는 것.** `DetachSelection(const SelectionSet&)`을 주인 하나를 떼는 함수로 넓힌다.

```cpp
// owner가 넣은 단계와 objects를 대상으로 한 값 기록을 모든 기록(닫힌 것, redo 목록, 열린
// Transaction, 떼어 둔 것)에서 빼고, 효과 있는 단계가 없는 닫힌 Transaction을 없앤다.
Result<void> TransactionHistory::DetachSteps(const void* owner,
                                             Span<const ObjectHandle> objects = {}) noexcept;
// 이 단계의 주인이 owner면 참조를 놓고 참이다. 뗀 단계는 HasEffect가 거짓이고 적용하면 아무 일도 없다.
virtual bool StructuralStep::DetachFrom(const void* owner) noexcept;
```

- 값 기록은 객체와 앞뒤 값을 같은 번호로 함께 뺀다. 모두 빠진 값 단계는 지금 규칙(`HasNoEffect`)으로 효과 없음이 된다.
- 뗀 `MeshToolStep`은 `MeshChange`를 바로 놓고 크기 0을 준다. 수락의 항목과 섞여 남아도 메모리를 쥐지 않는다.
- owner는 단계를 넣은 쪽과 떼는 쪽이 같은 타입의 포인터로 준다. null이면 단계는 떼지 않는다(`objects`의 값 기록은 뗀다).
- 편집이 열려 있는 동안(값을 끄는 중) `objects`를 주면 Busy다. 열린 편집이 가리키는 기록을 뺄 수 없기 때문이다.

`objects`가 필요한 까닭: 도구의 설정은 Inspector가 고치므로 단계가 아니라 값 기록으로 들어간다. 도구가 끝나면 설정 객체도 사라지므로 그 기록도 빼야 한다.

`DetachSelection`은 없애고 부르는 세 곳(`AssetEditing.cpp`)을 새 함수로 옮겼다. 선택 단계의 주인은 선택 집합이다. 동작은 같다: 적용 중과 통지 중에는 Busy, 열린 Transaction이 있으면 떼기만 하고 항목은 남는다. 그래서 세션은 남이 연 Transaction 안에서는 도구를 끝내지 않고 미룬다.

기록부는 에셋 창 전체가 나눠 쓴다. 창이 닫힐 때도 세션과 편집 중인 메시가 자기 단계를 떼므로 기록이 부서진 객체를 가리키지 않는다.

## 2.5 설정

도구의 설정은 리플렉션 class 하나이고 Inspector가 보인다. class는 `Transient`로 선언한다. 에셋의 패키지 아래에 만들어 세부 창이 고칠 수 있지만, 저장되지 않고 에셋을 고친 것으로도 세지 않는다. 세션이 도구를 켤 때 만들고 도구가 끝나면 없앤다. 끝날 때 값을 객체 그래프 byte로 등록부에 적어 두고 같은 도구를 다시 시작하면 채운다(창이 달라도). 채울 수 없으면 Warning을 남기고 기본값으로 시작한다. 에디터를 끄면 사라진다(UE `SaveProperties`, `RestoreProperties`와 같다). 설정을 고친 것은 되돌리기에 들어간다.

## 2.6 오래 걸리는 계산

Smooth처럼 메시 전체를 고치는 도구는 계산을 작업 스레드에서 한다. 도구는 시작할 때의 메시 사본과 설정 사본을 넘긴다. 설정이 바뀌면 도는 계산을 그만두게 하고 마지막 설정으로 다시 시작한다. 끝난 결과는 `Tick`에서 받는다. 계산이 끝나지 않았으면 `CanAccept`는 거짓이다. 도구가 끝날 때는 그만두게 한 뒤 기다린다(UE `UMeshOpPreviewWithBackgroundCompute`). 이 일은 `MeshToolCompute`가 한다. 계산 하나는 `MeshOperation`이고, 그만두라는 요청은 `MeshOperationStop`으로 묻는다. 다시 시작할 때는 앞 계산을 기다리지 않으므로 메시의 사본은 도구가 끝날 때까지 바뀌지 않아야 한다.

끝난 결과는 `MeshToolContext::ShowPreview`로 보인다. 창은 편집 중인 메시 대신 그것을 그린다. 메시는 도구의 것이므로 넘기기 전과 도구가 부서지기 전에 거둔다(세션이 늘 거둔다). 계산 하나로 메시 전체를 고치는 도구는 `MeshOperationTool`에서 물려받아 설정을 계산으로 바꾸는 함수 하나만 쓴다(UE `UBaseMeshProcessingTool`). 다시 계산하는 동안에는 앞 결과가 보이고 수락할 수 없다. 계산이 실패하면 글로 알린다.

## 2.7 시험

- 세션: 시작, 수락, 취소, 완료. 켜진 채 다른 도구 시작(수락할 수 있을 때, 없을 때, 수락이 실패할 때). 도구의 함수 안에서 끝내기와 시작하기. 등록을 떼면 취소.
- 되돌리기: 도구 안의 변경 셋을 되돌리고 다시 함. 시작 단계까지 되돌리면 취소, 그 전에 다시 하면 도구가 남음. 한 프레임에 되돌리기 두 번. 수락과 적용이 항목 하나. 수락이 실패하면 도구 안의 되돌리기가 남음. 설정을 두 번 고치고 취소하면 목록이 시작 전과 같음. 예산이 시작 단계를 밀어낸 뒤의 취소. 도구를 켠 채 세부 창에서 고친 것이 있을 때의 차례. 다시 하기 쪽에 있는 단계도 떨어짐. 저장할 것 표시가 생기지 않음.
- 기록부: 선택 집합 시험이 새 함수로도 통과. 주인 둘이 섞인 Transaction에서 하나만 떼면 남음. 값 기록에서 객체 둘 중 하나만 뺌. 적용 중과 열린 Transaction 안. 장벽과 redo 수.
- 계산: 늦은 결과를 버림, 도는 동안 끝내기, 오류를 돌려준 계산. 잠들기 없이 gate로 순서를 정한다.
