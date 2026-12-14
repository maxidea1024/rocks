# 머티리얼 에디터(MaterialEditor) 설계

기준일: 2026-12-13, 개정 1. 이 문서는 Rocks Strata의 머티리얼 에셋 편집기(`EditorMaterial` 모듈)를 정한다. 노드 그래프 기반([NodeGraph](../NodeGraph/README.ko.md))의 첫 적용이다.

기준은 UE 5.8 Material Editor(`ED/MaterialEditor`)다. 목표는 UE와 같은 수준으로 실제 머티리얼을 만들 수 있는 편집기다. 축소하지 않는다(사용자 결정 2026-12-13). 화면 모양은 UE 구성을 따르되, 노드 그래프 그림은 NodeGraphProcessor처럼 깔끔하게 정돈한다(사용자 지시 2026-12-13, 3장).

UE 근거는 UE 5.8.4 로컬 클론(`C:\github\UnrealEngine`)이다. 경로 약어는 [NodeGraph](../NodeGraph/README.ko.md)와 같다(`ED/` = `Engine/Source/Editor/`).

상태: **설계 초안(개정 1)**. 결정은 모두 권장안이다.

## 장

| 장 | 내용 |
|---|---|
| [01-UnrealReference](01-UnrealReference.ko.md) | UE 5.8 Material Editor 구성: 탭 배치 v17, 툴바, 명령, 탭별 내용 |
| [02-EditorFrame](02-EditorFrame.ko.md) | 편집기 창·탭·툴바·명령·저장의 결정(MED1–MED12) |
| [03-GraphLook](03-GraphLook.ko.md) | 그래프 화면 시각 정돈(GraphView 기본 모양 — MEG1–MEG8) |
| [04-Stages](04-Stages.ko.md) | 단계 ME0–ME9, 선행, 완료 기준, 화면 확인 |

## 요약

- **창 하나에 UE 배치.** 에셋을 열면 에셋마다 새 창 하나가 열린다. 창 안은 독 영역이고 기본 배치는 UE v17과 같다.
  - 왼쪽 기둥: 위 미리보기(Viewport), 아래 Details·Parameter Defaults·Material Overview 탭
  - 가운데: 그래프, 그 아래 Stats·Find Results 탭
  - 오른쪽 옆줄(sidebar): Palette
- **툴바.** UE 묶음 순서 그대로다: 에셋(Save·Browse) → 머티리얼(Apply·Search·Home·Live Update) → 그래프(Clean Up·Hierarchy·Hide Unrelated) → 통계(Stats·Platform Stats).
- **그래프는 공용 GraphView 캔버스.** 머티리얼 에셋의 `graph`·`layout` 필드를 EditorBackend 그래프 세션(`GraphSessionModel`)으로 편집한다. undo는 에셋 편집 기록부 하나다.
- **Details.** 선택이 없으면 머티리얼 에셋 속성, 노드를 고르면 그 노드 속성이다(UE와 같음).
- **미리보기·통계는 MaterialSystem MS5를 쓴다.** 미리보기 viewport는 Strata ST9b(`EditorViewport`) 뒤다. 그 전에는 탭이 막힌 사유를 보인다(4장 ME6).
- **그래프 그림 정돈.** 노드 본문 단색·제목 줄 넉넉히·입력/출력 열 구분·작은 고리 핀·넓은 줄 간격·얇은 테두리·하늘색 선택 테두리다(3장). 그라데이션은 없다.

## 다른 문서와의 관계

- 노드 그래프 단계 NG6b–NG6f는 이 문서 단계 사이에 들어간다(4장 4.2절 — 주석·palette·찾기가 머티리얼 에디터 탭이다).
- MaterialSystem 14장(E1–E15)이 이 편집기가 쓰는 기능이다. 미리보기·컴파일 조정·통계는 MaterialSystem MS5다.
- Strata ST12 묶음 F의 첫 편집기다([Strata 9장](../RocksStrata/09-Milestones.ko.md)).

## 개정

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-13 | 첫 초안. 사용자 지시(툴바 없음·실사용 불가 지적, NodeGraphProcessor 수준의 정돈, UE 5.8 구성 — 왼쪽 미리보기·가운데 그래프·오른쪽 인스펙터·아래 통계)로 머티리얼 에디터를 NG7 뒤에서 앞당겼다 |
