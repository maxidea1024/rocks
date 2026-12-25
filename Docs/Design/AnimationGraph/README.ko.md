# 애니메이션 그래프

기준일: 2026-12-25, 개정 2(초안, 설계 리뷰 반영). UE 5.8.4와 비교했다.

여러 클립, 블렌드, 컴포지션을 이어 한 캐릭터의 자세를 만드는 에셋이다. UE의 Animation Blueprint에서 AnimGraph와 상태 기계가 하는 일에 대응한다. 이름은 `AnimationGraph`다.

| 장 | 내용 |
|---|---|
| [1. 요약](01-Summary.ko.md) | 무엇을 만드는지, 범위, 전체 구조, 뒤로 미룬 UE 기능 |
| [2. 용어](02-Terms.ko.md) | 이름과 UE 대응, 헷갈리기 쉬운 말 |
| [3. 에셋과 컴파일](03-AssetCompile.ko.md) | 문서, 프로그램, 검증, 쿠킹 |
| [4. 값](04-Values.ko.md) | 파라미터, 값 노드, 조건 |
| [5. 실행](05-Execution.ko.md) | 한 프레임의 순서, 가중, 초기화, 평가 |
| [6. 상태 기계](06-StateMachine.ko.md) | 상태, 전이, 분기점, 요청 |
| [7. 동기 그룹](07-SyncGroups.ko.md) | 이끄는 재생, 마커, 길이 비율 |
| [8. 노드](08-Nodes.ko.md) | 처음에 넣는 노드와 그 규칙 |
| [9. 컴포넌트](09-Component.ko.md) | 재생 방식, 게임 코드 API, 이벤트, 네트워크 |
| [10. UE와 다른 점](10-UeDifferences.ko.md) | 다르게 하는 것과 까닭 |
| [11. 단계와 시험](11-StagesTests.ko.md) | 구현 순서, 완료 조건 |
| [12. 결정](12-Decisions.ko.md) | 정한 것과 까닭 |
