# 머티리얼 에디터(MaterialEditor) 설계 — 5. ME1 세부

[목차](../README.ko.md)

## 5. ME1 세부

ME1(4.1절)을 하위 단계 넷으로 나눈다. 단계마다 리뷰어 하나를 거쳐 push한다. 결정은 모두 권장안이다. 2장의 MED 결정을 구현할 이름과 경계로 내린다. 코드 사실은 2026-12-17 `feature/rocks-strata` 기준이다(개정 3은 2026-12-16 a061552ec 기준 초안을 리뷰로 고친 것이다).

| 절 | 내용 |
|---|---|
| [5.1](05.01-CurrentState.ko.md) | 지금 상태(사실) |
| [5.2](05.02-Stages.ko.md) | 하위 단계 |
| [5.3](05.03-HideTabWell.ko.md) | DockManager 탭 줄 숨김(ME1a) |
| [5.4](05.04-PreSaveHooks.ko.md) | 저장 전 hook 테이블(ME1a — MED11) |
| [5.5](05.05-GraphSessionClose.ko.md) | 그래프 세션 닫기(ME1a — MED1b) |
| [5.6](05.06-ShellGraphOwnership.ko.md) | 셸 그래프 기반 소유(ME1a — MED1b) |
| [5.7](05.07-AssetEditorHost.ko.md) | 공개 에셋 편집기 host(ME1b — MED1a·MED2·MED2a·MED4·4.4절) |
| [5.8](05.08-EditorMaterial.ko.md) | EditorMaterial 모듈(ME1c — MED1·MED3·MED4·MED5·MED6·MED10·MED11·MED12) |
| [5.9](05.09-Requests.ko.md) | 다른 세션·문서 요청 |
| [5.10](05.10-Tests.ko.md) | 시험 |
