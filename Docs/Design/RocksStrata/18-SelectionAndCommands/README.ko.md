# Rocks Strata — 18. 선택 집합·편집 명령·검증기(ST4d 상세 설계)

[목차](../README.ko.md)

## 18. 선택 집합·편집 명령·검증기(ST4d 상세 설계)

이 장은 07장 7.2 표의 "선택"과 "명령과 검증기"를 정한다.
- 화면(Inspector·Outliner·viewport)과 외부 자동화가 문서를 바꿀 때 부르는 typed 명령
- 명령을 실행하기 전의 검증
- 기대 revision이 어긋났을 때의 충돌 응답
- 문서별 선택 집합과 그 undo 규칙

15장(값 Transaction)과 17장(구조 변경)의 기록부 위에 얹는다.

상태: 개정 31(2026-12-28 — 참조 비우기 `ClearEntityReference`, 18.6절). 개정 30(2026-12-27 — 에디터 버튼 명령 `PressButton`, 18.6절). 개정 29(2026-12-25 — 엔티티 참조 쓰기 `SetEntityReference`, 18.6절·29장 ST6d16, 지형 세션). 개정 28(2026-12-27 — `EditFields`가 화면에 내놓지 않은 필드를 받음, 18.6절). 개정 27(2026-12-26 — `EditFields`가 조건 필드를 함께 고치는 편집을 받음, 18.6절). 개정 26(2026-12-23 — 선택 거르기 `SetSelectionFilter`, 18.6절·51장 51.8절). 개정 25(2026-12-23 — `EditFields` 실패의 기록, 18.6절). 개정 24(2026-12-19 — 함수 편집 명령 `EditFields`, MeshEditor MXR7, 18.6절·18.9절 ST4d6). 개정 23(2026-12-19 — `Select` 범위 제목 인자, 18.6절·42장 ST9c1). 개정 22(2026-12-16 — Sparks EI6f3b1의 reload 미완 물러나기 `ClearReinstanced`, 18.4절). 개정 21(2026-12-16 — RM1b 리뷰 반영: Remap의 형 읽기 실패는 Reinstanced로 알림, 18.4절). 개정 20(2026-12-16 — RM1 교차검증 반영: Prune 미루기 뺌, 18.4절). 개정 19(2026-12-16 — reload remap `SelectionSet::Remap`, 18.4절·15장 15.13절 RM1). 개정 18(2026-12-12 — struct 원소 `EditContainer` Duplicate, 29장 ST6b3b4). 개정 17(2026-12-11 — `ResetToDefault` 명령, 29장 ST6c2). 개정 16(2026-12-11 — InstancedStruct 원소 `EditContainer`, 29장 ST6b3c3). 개정 15(2026-12-11 — `SetOptional`·`SetInstancedType` 명령, 29장 ST6b3c1). 개정 14(2026-12-11 — `EditContainer` 명령, 29장 ST6b3b1). 개정 13(2026-12-11 — 상태·이유 이름 함수, 29장 ST6b2a). 개정 12(2026-12-11 — 값 명령 범위 제목 인자, 29장 ST6b1). 개정 11(2026-12-08 — ST4e2b2 리뷰 반영: const `WouldChange`, 읽기 전용 끌기 취소). 개정 10(ST4e2b2 `WouldChange`, 바뀌지 않는 `Select`는 범위 없음). 개정 9(ST4d5 리뷰 반영, 장 폴더로 나눔). ST4d 끝.

UE 근거는 5.8 소스다(경로는 `Engine/Source/` 기준).
- `Runtime/TypedElementRuntime/Public/Elements/Framework/TypedElementSelectionSet.h` — 선택 집합이다.
  - 함수: `SelectElement`·`DeselectElement`·`ClearSelection`·`SetSelection`·`OnPreChange`·`OnChanged`.
  - 선택 옵션: `FTypedElementSelectionOptions`.
- `Runtime/TypedElementRuntime/Private/Elements/Framework/TypedElementSelectionSet.cpp`
  - 92–111행 `Modify`: 열린 Transaction(`GUndo`)이 있을 때만 선택 상태를 기록한다.
  - 125–175행 `Serialize`: 선택 원소를 transacted element로 저장하고 복원한다.
  - 70–89행 `PostEditUndo`: 복원한 선택을 undo 끝에 적용한다.
  - 608–626행: 목록을 바꾸기 앞에 `Modify`, 바꾼 뒤 `OnChanged`.
- `Editor/UnrealEd/Private/ViewportSelectionUtilities.cpp` 146·327행 — viewport 클릭 선택은 `FScopedTransaction`("Clicking on Elements"·"Clicking on Actors")을 연다. 선택만 바꾼 클릭도 undo 하나다.
- `Editor/UnrealEd/Private/EditorActor.cpp` 1107행 `DeleteActors` — 같은 Transaction 안에서 지울 Actor를 선택에서 뺀다(1468행 `DeselectElement`).
- `Editor/UnrealEd/Private/EditorSelectUtils.cpp` 665행 `SelectComponent` — 변경을 모았다가(`FScopedClearNewPendingChange`) `NotifyPendingChanges`로 한 번 알린다.
- 상세 패널 편집 가능 판정은 `Editor/PropertyEditor/Private/PropertyNode.cpp`에 있다.
  - 1436–1488행: 부모 사슬, 단계마다의 EditCondition과 struct `CanEditChange`.
  - 1506행: 여러 대상 중 하나라도 `CanEditChange`가 거짓이면 편집할 수 없다.
  - 1542–1553행.
- 같은 판정의 EditCondition 쪽은 `EditConditionContext.cpp`다.
  - 266–269행: 함수형 조건은 한 대상이라도 거짓이면 거짓이다.
  - 301–318행: bool 값이 대상마다 갈리면 정해지지 않은 것으로 보고 편집할 수 있다.
- `Runtime/CoreUObject/Private/UObject/PropertyAccessUtil.cpp` 722–750행 — 스크립트 쓰기(`set_editor_property`)가 보는 것은 Edit·BlueprintVisible, DisableEditOn*, ReadOnly 플래그뿐이다. 범위를 자르지도 거부하지도 않는다.

절 파일:

- [18.1 범위](18.01-Scope.ko.md)
- [18.2 UE 방식과 Rocks의 차이](18.02-UeDifferences.ko.md)
- [18.3 편집 문서 `EditDocument`](18.03-EditDocument.ko.md)
- [18.4 선택 집합 `SelectionSet`](18.04-SelectionSet.ko.md)
- [18.5 명령 머리·결과](18.05-CommandHeader.ko.md)
- [18.6 검증 순서와 명령](18.06-Validation.ko.md)
- [18.7 기록부·코어 추가(ST4d1·ST4d3)](18.07-HistoryAdditions.ko.md)
- [18.8 결정](18.08-Decisions.ko.md)
- [18.9 시험·단계](18.09-TestsAndStages.ko.md)
- [18.10 교차 검증 반영(개정 2)](18.10-CrossValidation.ko.md)
- [18.11 개정 기록](18.11-Revisions.ko.md)
- [18.12 ST4d3 리뷰 반영(개정 7)](18.12-ST4d3Review.ko.md)
- [18.13 ST4d4 리뷰 반영(개정 8)](18.13-ST4d4Review.ko.md)
- [18.14 ST4d5 리뷰 반영(개정 9)](18.14-ST4d5Review.ko.md)
