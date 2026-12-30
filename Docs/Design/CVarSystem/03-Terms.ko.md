## 3. 용어 대응

CVar는 Quake 이래 업계 공용어이므로 Rocks 이름으로 쓴다. 나머지 UE 이름은 이 표에만 둔다.

| Rocks | UE 5.8 대응 | 뜻 |
|---|---|---|
| CVar `CVar<T>` | `TAutoConsoleVariable<T>` | 실행 중 바꿀 수 있는 타입 있는 설정 변수 |
| 부팅 고정 변수 `BootCVar<T>` | `ECVF_ReadOnly` + 시작 시 값 | 이번 실행 동안 바뀌지 않는 변수 |
| 프리셋 묶음 `CVarGroup` | scalability group(`sg.*`) | 등급 하나가 여러 변수 값을 정하는 묶음(Config 품질 묶음) |
| 콘솔 명령 `ConsoleCommand` | `FAutoConsoleCommand` | 이름으로 부르는 동작 |
| 치트 집합 `CheatSet` | `UCheatManager`·`UCheatManagerExtension` | 치트 함수를 가진 객체 |
| 범위 `CVarScope` | — | 값을 덮어쓰는 단위(World·플레이어) |
| 설정 문맥 `ConfigContext` | `IConsoleManager` | 값·층·snapshot의 소유자(Config 2절) |
| 설정 snapshot `ConfigSnapshot` | 렌더 스레드 사본 | sync 지점에 게시하는 불변 값 블록 |
| 감시자 `cvar::Watcher<T>` | `FConsoleVariableSinkHandle` | 값 세대가 바뀌었는지 묻는 객체 |
| 범위 임시 변경 `cvar::ScopedOverride<T>` | `TGuardConsoleVariable` | 범위가 끝나면 되돌리는 쓰기 |
