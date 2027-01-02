# 입력 액션 계층 설계(CR21)

기준일: 2027-01-02, 개정 29(IA12 월드의 진동 설계와 교차 검증 반영 — 10장, IAD21–IAD23). 이전: 2026-12-28, 개정 28(IA6c7 — 입력 에셋 창 셋의 self-test, 9.10절). 이전: 2026-12-28, 개정 27(IA6c5 리뷰 반영 — 깨진 slot 비우기와 새 번호 겹침, 자기 에셋을 바꾼 Transaction에서만 커브 정리, 원소마다 번호 당기기, 섞인 값, 쓴 뒤 알림 갱신 — 9.6절). 이전: 2026-12-28, 개정 26(매핑 목록 복사·붙여넣기 — 커브 에셋 번호까지 옮기는 JSON, 목록 통째 바꾸기 — 9.4절). 이전: 2026-12-28, 개정 25(IA6c5 구현 — Chord Action·커브 에셋·매핑 이름 칸은 배치 대신 필드 칸으로 등록, 커브 정리는 Transaction이 닫히기 직전, 인라인 커브는 알림 — 9.2절·9.6절·9.7절). 이전: 2026-12-28, 개정 24(IA6c4 리뷰 반영 — 키와 프로필 이름은 줄을 두고 고침, 배치 실패에도 필드 숨김 유지, 긴 요약 줄이기, 관계없는 편집 거르기 — 9.4절). 이전: 2026-12-28, 개정 23(IA6c6 구현 — 진동 미리 재생 `HapticPreview`, 객체에서 읽는 `CopyHapticEffect`, 진동 없는 플랫폼은 꺼진 단추 대신 알림 — 9.8절). 이전: 2026-12-28, 개정 22(IA6c4 구현 — 매핑 편집 계층과 매핑 배치 `InputContextLayout`, 상한과 다시 짓기 규칙, 키 필드 등록 취소 — 9.4절·9.5절). 이전: 2026-12-28, 개정 21(매핑 이름 검사 `InputMappingNames`의 규칙 — 9.7절). 이전: 2026-12-27, 개정 20(IA6c3 리뷰 반영 — 읽기 전용이 되면 듣기와 고르기를 그만둠, 받은 키의 되풀이와 뗌도 삼킴, 듣기 단추 터치, 패드 접점은 한 번에 한 곳만. IA6c6 재생기 `HapticPreviewPlayer`의 규칙 — 9.8절). 이전: 2026-12-27, 개정 19(IA6c3 구현 — 키 고르기 칸 `InputKeyBox`, 듣는 동안만 여는 패드 접점, 받은 입력 삼키기, 낱말 강조 공용화). 이전: 2026-12-27, 개정 18(IA6c1 리뷰 반영 — 행 옮기기는 그 액션의 자리 안에서만, 참조 목록의 `Edit`는 숨기는 배치와 함께, 숨김 열거자 값의 이름 표시, 에셋이 없는 액션 id 건너뛰기). 이전: 2026-12-27, 개정 17(IA6c1 구현 — 대표 에셋의 실효 id는 늘 AssetId, 참조 목록의 `Edit`, 모듈 `EditorInputActions`의 매핑·커브 계산, 9.8절 진동 재생의 `GamepadBackend`). 이전: 개정 16(9장 편집기 설계 IA6c1–IA6c7, 대표 에셋의 실효 id는 늘 AssetId — IAD20). 이전: 2026-12-25, 개정 15(4.1절·4.2절 6 — 진행 중인 제스처도 놓을 때까지 무시, `ApplyPendingChanges`에 인식기 인자). 이전: 개정 14(제스처 키 — 2.2절·4.3절·5.2절, TouchInput TI4). 이전: 개정 13(IA11 UI 동작 표시줄 지원 — `PlayerMappingSettings::metadata`, `PlayerActionInput::ActionSettings`·id `InjectValue`·`BindingRevision`, IAD19, UiToolkit 51.7절 UG3b 요청). 이전: 개정 12(IA10 구현 — 8절, ScriptRuntime EI5c1 24.4절). 이전: 개정 11(IA10 액션 이름 사전 — 8절, IAD18, ScriptRuntime EI5c1). 이전: 개정 10(IA9 커브 에셋 slot — 2.9절, IAD17). 개정 9(IA8 입력 컴포넌트와 스택 — 5.5절, IAD16, 사용자 결정으로 CR26·CM4 입력 부분을 화면 마일스톤 전에). 개정 8(IA7 함수 바인딩 — 5.1절 `BindFunction`, `ActionEventData`·`InputValue` 리플렉션 struct·`ActionEvent` Flags enum, IAD15). 개정 7(IA6 상세 — 2.8절 에셋 타입(`InputAction`·`InputContext`의 `Asset` 파생, `HapticEffectAsset`, lease 읽기 도우미), 5.4절 PlayerController 에셋 컨텍스트·World 전체 다시 모으기, 7.1절 IA6a–IA6c·IA7 함수 바인딩, IAD13·IAD14 — 설계 리뷰 반영: 실효 id(`id` 0이면 AssetId), 에셋 컨텍스트 칸 세대 확인, 같은 에셋 다시 넣기의 lease 소유, EndPlay 제거 규칙). 개정 6(5.1절 함수 바인딩 대비 — `ActionEventData`는 강한 참조 없는 리플렉션 struct, 바인딩은 함수 리플렉션 FR4 뒤). 개정 5(IA2c 착수 전 보충 — 4.3절 키 판정·터치·무시 해제·chord 작업 배열·전달 뒤 정리, 4.4절 chord 억제 주체 정정(UE SourceAction = chord 트리거를 가진 쪽), 4.5절 hasPlayer). 개정 4(IA2 착수 전 보충·설계 리뷰 반영 — 객체와 평가기 데이터 사본의 경계 2.7절, 바인딩의 액션 참조는 Guid, `UpdateContext`, 액션 표 결정 순서, 액션 상태 짝짓기, 주입 액션 데이터, 키 이름 저장, PlayerController의 lease, IA2 세 단계, IAD10·IAD11). 개정 3(IA1 구현 리뷰 반영 — float 계산 예외·Enter와 숫자패드 Enter·DeadZone 임계 검증·FOV 문맥·chord 대상 표·RepeatedTap 시계). 개정 2(UE 원본 대조 리뷰 반영 — 값 변환·패드 원시 축·시간 dt·키 이벤트·정렬·chord·전달 순서·slot·커브·동적 진동·자원·오류). [컴포넌트 도입](../ComponentCatalog/04-Prerequisites.ko.md) CR21의 설계다.

범위:
- 입력 액션·매핑 컨텍스트·리바인딩·햅틱 출력(게임패드 진동)이다.
- UE 5.8 Enhanced Input 플러그인과 force feedback(`UForceFeedbackEffect`·`APlayerController::ClientPlayForceFeedback`)에 해당한다.

원칙:
- **구조는 UE 5.8과 같다.** 사용자 결정: 애매하면 UE 방식을 따른다.
- **이름은 Rocks 이름이다.** UE 이름은 1절 대응표와 근거에만 적는다.
- 상세 계획 [CoreObjectInputDetailedPlan](../CoreObjectInputDetailedPlan.ko.md) 21절에서 이 설계와 맞는 부분을 따른다.
  - 안정 ID와 표시 이름을 분리한다.
  - phase 이름은 Started·Ongoing·Triggered·Completed·Canceled다.
  - 시간 기준은 Tick이다.
  - 같은 우선순위의 순서는 안정 순서로 정한다.
- UE와 다른 일반화(processor 등록, 컴파일된 profile, 임의 함수 그래프)는 들이지 않는다(10절 IAD1).

UE 근거 경로 약어:
- `EI/` = `Engine/Plugins/EnhancedInput/Source/EnhancedInput/`
- `RT/` = `Engine/Source/Runtime/`

UE 버전은 5.8.4다.

## 목차

1. [이름과 모듈](01-NamesModules.ko.md)
2. [데이터 모델](02-DataModel.ko.md)
3. [모디파이어·트리거](03-ModifiersTriggers.ko.md)
4. [평가](04-Evaluation.ko.md)
5. [게임플레이 연결·리바인딩](05-GameplayRebinding.ko.md)
6. [햅틱](06-Haptics.ko.md)
7. [단계·결정·시험](07-StagesDecisions.ko.md)
8. [액션 이름 사전](08-ActionNames.ko.md)
9. [편집기](09-Editor.ko.md)
10. [월드의 진동](10-WorldHaptics.ko.md)
