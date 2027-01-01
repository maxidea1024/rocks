## 22. 에디터 패키지 원천 — SP-AS5

개정 35(2026-12-26 — 22.4절 1의 `NotifyWhenReplaceable` 무리를 없앰). 개정 34(2026-12-26 — 22.10절 EPS21: 사본의 타입과 의존). 개정 33(2026-12-25 — 22.10절 EPS20: `AssetCopyUse`, `previewNode`). 개정 32(2026-12-25 — 22.10절 EPS20: 미리보기 사본의 용도 `shownOn`). 개정 31(2026-12-25 — 22.10절 미리보기 사본 EPS19·EPS20). 개정 30(2026-12-24 — 22.4.2절 `typeUpdater`: 넘기기 직전의 타입 바꾸기). 개정 29(2026-12-23 — 22.4절 1 `NotifyWhenReplaceable`). 개정 28(2026-12-23 — 22.10절 AS5h 설계: 저장하지 않은 편집본 쿠킹). 개정 27(2026-12-23 — 22.9절 실패 뒤 다시 시도: `CompletedRefreshes`·`AssetVersionWatch`). 개정 26(22.9절 AS5g 리뷰 반영: 아직 넘겨받지 않은 소유자, 준비자 `HoldSuperseded`·`ReleaseSuperseded`, 한 집합은 한 번만). 개정 25(22.9절 AS5g 설계와 구현 맞춤. 그 앞은 2026-12-15, 설계 — 리뷰 3차 반영 확정 뒤 SP-AS6 요청 MAS14 반영, AS5a 구현 리뷰 반영, AS5b 세부, AS5c 세부, AS5d 세부, AS5d2 세부, AS5d2b 구현 맞춤, AS5d3 세부, AS5e 세부, AS5e1 구현 맞춤, AS5e2 구현 맞춤, AS5e3 구현 맞춤, AS5f 세부, AS5f1 구현 맞춤, AS5f2 구현 맞춤, AS5f3 나누기, AS5f3b 구현 맞춤, AS5f3c 세부, AS5f4 세부). Rocks Strata 선행 SP-AS5([08장](../../RocksStrata/08-Prerequisites.ko.md), [35장](../../RocksStrata/35-Tryout.ko.md) STD177, [37장](../../RocksStrata/37-LevelViewport.ko.md) 37.8절)를 정한다.

요청:
- 에디터 프로세스의 `AssetManager`가 쿠킹 결과 없이 프로젝트·`/Engine` 에디터 패키지의 에셋을 읽는다. EditorOnly는 빠진다.
- 셸의 레벨 viewport와 Tryout Engine이 같은 원천을 쓴다(37.8절).
- 렌더가 바로 쓸 파생 데이터(텍스처 mip·메시 버퍼·머티리얼 셰이더)를 주는지 확인하고, 주지 못하는 것은 새 선행으로 나눈다.

장별 파일(2026-12-15 — 500줄을 넘어 폴더로 옮겼다, 내용 변경 없음):

- [22.1 UE 5.8 확인 사실](22.1-UeFacts.ko.md)
- [22.2 Rocks 사정](22.2-RocksContext.ko.md)
- [22.3 결정](22.3-Decisions.ko.md)
- [22.4 구조](22.4-Structure.ko.md)
  - [22.4.1 AS5e 세부](22.4.1-AS5eDetails.ko.md)
  - [22.4.2 AS5f 세부 — 준비 스레드](22.4.2-AS5fDetails.ko.md)
- [22.5 파생 데이터 확인(37.8절 요청)](22.5-DerivedDataCheck.ko.md)
- [22.6 한계·UE와 다른 점](22.6-Limits.ko.md)
- [22.7 단계와 시험](22.7-StagesTests.ko.md)
- [22.8 개정 이력](22.8-Revisions.ko.md)
- [22.9 상주 에셋을 새 판으로 바꾸기 — AS5g](22.9-RefreshAssets.ko.md)
- [22.10 저장하지 않은 편집본을 쿠킹하기 — AS5h](22.10-EditedCopies.ko.md)
- [22.11 실패 하나는 오류 하나 — AS5i](22.11-ReportedFailures.ko.md)
