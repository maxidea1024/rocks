## 16. 엔진 연결 지점

| 지점 | 위치 | 하는 일 |
|---|---|---|
| 등록 | `HostSettings` 부트 1단계(Config 5.4)와 각 모듈 등록 함수 | `config.Register(...)` |
| 봉인·미해결 보고 | 부트 5단계 `CompleteStartup` 바로 뒤 | `ReportUnresolved()` |
| Sync | 엔진 `RunFrame` 2단계 뒤, 3단계 전(Config 5.4) | 10절, 게임 lane 다시 묶기 |
| 렌더 lane | 프레임 packet 처리 시작(RenderBase RB1) | packet이 든 snapshot을 `SnapshotBinding`으로 묶는다 |
| worker | Task 생성 | 만든 lane의 묶음을 작업에 넘긴다 |
| World | `World::Initialize`·`Shutdown` | 범위 만들기·파괴 |
| 종료 | 문맥 파괴 전 | 모든 lane이 묶음을 놓았는지 Debug assert |
