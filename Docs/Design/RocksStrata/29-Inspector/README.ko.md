# Rocks Strata — 29. Inspector(ST6 상세 설계)

[목차](../README.ko.md)

## 29. Inspector(ST6 상세 설계)

ST6(09장)의 기준이다. 선택한 객체의 리플렉션 필드를 UiToolkit 35장 `PropertyGrid`(ToolElements — 겉모습)에 행으로 보이고, 편집을 18장 편집 명령(Transaction 하나)으로 보낸다. 상태: 개정 82(2026-12-28 — ST6d23 CC4 떨어진 곡선 창·그라데이션 설계). 개정 81(2026-12-28 — ST6d23 곡선 값 칸 설계). 개정 76(2026-12-28 — 에디터 버튼 줄 ST6d18). 개정 75(2026-12-25 — ST6d17 배치 줄의 `editsTargets`, 후보 읽기 실패의 기억). 개정 74(2026-12-25 — ST6d16 `SoftEntityId` 행의 객체 고르기, Guid 후보). 개정 73(2026-12-25 — ST6d15 배치의 후보 목록). 개정 72(2026-12-25 — ST6d14 리뷰 반영). 개정 71(2026-12-24 — ST6d14 필드 행의 덮어쓰기 체크 상자·안내·타입의 편집 거부). 개정 70(2026-12-24 — 클래스 배치를 delegate로도 등록). 개정 69(2026-12-24 — 공개 에셋 칸의 거르기, `accepts`와 합침). 개정 68(2026-12-23 — ST6d7 필드 경로 행의 값 칸 바꾸기). 개정 66(2026-12-26 — 필드 경로 행의 `hidesToggle`). 개정 64(2026-12-26 — 공개 에셋 칸의 `accepts`). 개정 63(2026-12-26 — 메뉴 항목의 툴팁, 보기 메뉴에 더하는 거르기). 개정 62(2026-12-26 — ST6d12 묶음 안 묶음, ST6d13 필드 행 뒤의 줄·처음에 접힌 분류·이름의 모양). 개정 60(2026-12-25 — ST6d11 행마다 다른 대상·두 번 누르기·제안하는 글 칸). 개정 59(2026-12-25 — ST6b3a 세부 7 struct 행의 멤버 칸). 개정 58(2026-12-24 — ST6d10 struct 필드를 경로 행으로 펼치는 공용 함수). 개정 56(2026-12-23 — 에셋 id 칸 `InspectorAssetEntryBox`). 개정 55(2026-12-22 — ST6d7 경로 행을 컴포넌트별 배치에 맞춤). 개정 51·50(2026-12-22 — ST6d7·ST6d6). 개정 49(2026-12-19 — ST6d5 구현 기록). 개정 48(2026-12-19 — ST6d5 리뷰 반영: 사용자 정의 행 되돌리기·복사 조건). 개정 47(2026-12-19 — ST6d5 공개 에셋 칸 설계, MeshEditor MXR8). 개정 46(2026-12-19 — ST6d4 사용자 정의 행·인스턴스 배치 설계, MeshEditor MXR1). 개정 45(2026-12-17 — 배치 `RestrictFieldClass`, 41.6절 2 WSP1d2). 개정 44(2026-12-12 — ST6b3d1–ST6b3d4 끝(ST6b3d), ST6c1·ST6c2·ST6d1·ST6d2a·ST6d2b·ST6d2c1·ST6d2c2 끝(ST6d2), ST6d3a·ST6d3b·ST6d3c 끝(ST6d3), ST6e1·ST6e2·ST6e3 끝(ST6e), ST6b3b4 끝(ST6b3b), ST6 교차검증 반영).

- [29.1 확인한 사실](29.01-Facts.ko.md)
- [29.2 결정](29.02-Decisions.ko.md)
- [29.3 구조](29.03-Structure.ko.md)
- [29.4 세부](29.04-Details.ko.md)
- [29.5 시험](29.05-Tests.ko.md)
- [29.6 선행](29.06-Prerequisites.ko.md)
- [29.7 한계와 후속](29.07-Limits.ko.md)
- [29.8 단계](29.08-Stages.ko.md)
- [29.8 세부: ST6b 값 칸·컨테이너·참조](29.08b-ValueCellsAndContainers.ko.md)
- [29.8 세부: ST6c 편집 조건·기본값](29.08c-ConditionsAndDefaults.ko.md)
- [29.8 세부: ST6d 사용자 정의 배치·갤러리](29.08d-CustomLayouts.ko.md)
- [29.8 세부: ST6d23 곡선 값 칸](29.08e-CurveValues.ko.md)
- [29.9 개정 이력](29.09-Revisions.ko.md)
