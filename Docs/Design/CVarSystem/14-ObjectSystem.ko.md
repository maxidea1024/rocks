## 14. 객체 시스템과의 연결

CVar를 리플렉션·객체 수명과 묶어, 따로 만들 것을 줄이고 도구가 저절로 붙게 한다.

### 14.1 리플렉션을 값 표현으로

- **enum 이름**: 리플렉션 enum은 생성 메타데이터의 열거자 이름·도구 이름을 그대로 쓴다. 손으로 쓴 이름 표가 필요 없다.
- **값 표기**: 콘솔·`--set`·JSON의 값 해석은 ReflectionText 명령행 단일 값 표기 하나를 쓴다(Config 5.1과 같다). CVar 전용 파서를 만들지 않는다.
- **설정 struct 필드**: `ROCKS_STRUCT(Settings(...))` struct의 `ConsoleName` 필드는 같은 번호 체계에 들어가 CVar와 똑같이 콘솔·Explain·dump·프리셋 대상이 된다(저장소는 struct와 공유 — Config 7절). 묶어서 읽을 값은 설정 struct(`ConfigContext::Get<S>()`), 하나씩 자주 읽을 값은 CVar로 나눈다.
- **명령 인자**: 치트 함수(14.3)의 매개변수가 리플렉션 struct·enum·수학 타입(`Vec3` 등 CoreTypeBindings)이면 ReflectionText 표기로 읽는다(`cheat.teleport (X=0,Y=0,Z=100)` — 괄호 안은 멤버 대입 묶음, 24.4절 CV8-D3). `cvar::Command`는 지금처럼 단일 값 매개변수만 받는다.

### 14.2 범위는 객체가 소유한다

- `World`는 `Initialize`에서 Global의 자식 범위를 만들고 `Shutdown`에서 파괴한다(`World::CVarScope()`). World 안 객체(Actor·Component)는 `GetWorld().CVarScope()`로 읽는다.
  - 구현(CVR3): `WorldDesc::settings`(설정 문맥 — 엔진의 `EngineConfig::settings`를 `Engine::CreateWorld`가 넘긴다)가 있으면 `Initialize`가 범위를 만들고(실패하면 `Initialize` 실패), Subsystem 초기화가 실패해 되돌릴 때와 `Shutdown`(Actor·Subsystem·Level 정리 뒤)이 파괴한다. 설정 문맥이 없으면 `CVarScope()`는 Global이다. World는 설정 문맥과 같은 게임 lane에서 만들고 끝낸다(다른 스레드면 범위 API가 `WrongThread`). 범위 파괴가 실패하면(다른 스레드 등) World는 Warning 로그를 남기고 Debug 빌드에서 assert한다(조용히 버리지 않는다).
  - **수명**: 설정 문맥은 World보다 오래 살아야 한다(World가 문맥 포인터를 쥐고 `Shutdown`에서 범위를 파괴한다). 범위는 소유 객체가 문맥 파괴 전에 파괴해야 하므로, 범위가 남은 채 문맥을 파괴하면 Fatal이다(`ConfigContext destroyed while CVar scopes remain` — 명령 대상 묶음과 같은 규칙, 20절 CVR6 리뷰 반영). 그래서 World가 문맥보다 오래 살면 문맥 파괴가 그 자리에서 잡는다.
- 로컬 플레이어·Viewport(입력 계획의 플레이어 단계)는 World 범위의 자식 범위를 만든다. 분할 화면에서 플레이어마다 다른 값(시야 거리·디버그 표시)을 두는 데 쓴다.
- 범위 수명이 객체 수명과 같으므로 범위 id를 따로 관리할 일이 없다. 파괴 순서가 바뀌어도 8절의 재연결 규칙이 남은 자식을 살린다.

### 14.3 치트 집합 객체

함수 리플렉션(UiToolkit CU2 `ROCKS_FUNCTION`) 뒤의 기본형이다.

```cpp
ROCKS_CLASS()
class GameCheats : public CheatSet {
    ROCKS_GENERATED_BODY()

public:
    // 무적을 켜고 끈다.
    ROCKS_FUNCTION(Cheat, Help = "Toggle invulnerability")
    void God(bool enable);

    // 서버 권한이 필요한 치트다. 클라이언트에서 부르면 서버로 보낸다(네트워크 단계).
    ROCKS_FUNCTION(Cheat, Authority, Help = "Spawn an actor in front of the player")
    void Summon(ClassRef<Actor> type);
};
```

- `CheatSet`은 Object 파생이고, 개발 빌드에서 플레이어(플레이어 단계 전에는 World)마다 등록된 치트 집합 클래스 인스턴스를 하나씩 만든다. 모듈은 자기 치트 집합 클래스를 등록만 하면 된다(UE `UCheatManagerExtension`처럼 모듈별로 나뉜다).
- 콘솔 이름은 `cheat.` + 함수 이름의 소문자 밑줄 형태다(`God` → `cheat.god`, `GiveItem` → `cheat.give_item`). `Name = "..."` 지정자로 바꾼다.
- 실행은 입력한 플레이어 범위의 치트 집합 인스턴스에서 한다. 인자는 리플렉션 함수 스키마로 읽는다. 치트 허용 상태(13.1)는 그 플레이어 범위의 값을 본다.
- 출시 빌드에서는 `CheatSet` 인스턴스·치트 명령을 만들지 않고 치트 함수의 도움말을 생성 코드가 비운다. 치트 명령 표는 따로 생성하지 않고 실행 중 함수 schema의 `Cheat` flag에서 만든다(개정 23 — 24장 CV8-D1·D5).
- 구현 단위(지정자·schema·동적 명령 처리기·`CheatSystem`·인자 문법·출시 규칙·시험)는 24장이다.
- CU2 전에는 1절의 `cvar::Command` 빌더로 같은 일을 한다. `CommandContext`가 입력한 범위·World·출력 sink를 준다. CU2 뒤에도 빌더는 객체가 필요 없는 명령(엔진 도구 명령)에 남는다.

### 14.4 객체 콘솔(개발 빌드)

리플렉션 경로 접근(`PathRead`·`PathWrite`)이 이미 있으므로 객체 필드를 콘솔에서 보고 바꾸는 명령을 저절로 얻는다.

| 명령 | 뜻 | UE 대응 |
|---|---|---|
| `obj.list <클래스>` | 살아 있는 인스턴스 목록 | `obj list` |
| `obj.get <객체> <필드 경로>` | 필드 값 | `get` |
| `obj.set <객체> <필드 경로> <값>` | 필드 쓰기(Cheat, 다음 Sync에 적용, struct 검증 hook 통과 필수) | `set` |

- 객체 지정은 객체 id(`#<slot>:<generation>`), `<outermost 이름>`, `<outermost 이름>:<경로>`다(`obj.list` 출력과 왕복 — 24.5절). 쓰기는 리플렉션 경로 쓰기의 검증(CV3의 struct 검증 hook)을 그대로 거친다. 명령 처리·출력 형식은 24.5절이다.

### 14.5 Sparks·도구

- Sparks 스크립트는 이름으로 찾은 `cvar::Index`로 읽고, 스크립트 변수는 `RegisterDynamic`으로 등록한다(언어 단계에서 문법을 정한다).
- 이름 조회는 `ConfigContext::FindVariable(name) -> Result<cvar::Index>`다(개정 19 — CVar 핸들·동적 변수의 이름이면 번호, 콘솔 명령·설정 struct 필드·없는 이름·출시 규칙에서 숨긴 변수는 NotFound, 다른 스레드 WrongThread). 범위 값은 `cvar::ReadDynamicScoped<T>(snapshot, index, scope, fallback)`로 읽는다(범위 사슬의 첫 범위 값, 없으면 `ReadDynamic` — 종류 확인·fallback은 `ReadDynamic`과 같다). 쓰는 쪽은 ScriptRuntime 21장 EI5d다.
- 범위 값의 바뀜은 `cvar::ScopeValuesDiffer(before, after, scope) -> bool`로 본다(개정 20 — `OnSynced`의 번호 목록은 Global 유효값만이다). 범위 scope의 사슬(자기 → 조상)에서 범위 값이 있는 노드를 차례로 맞춰 다른 노드 객체이거나 한쪽에만 있으면 true, Global이면 false다(개정 21 — 값 없는 범위는 읽기에 보태지 않아 건너뛴다: World를 만든 뒤 첫 Sync에 빈 범위 노드가 나타나는 것은 바뀜이 아니다). 범위 표는 바뀌지 않은 노드를 공유하므로(8절) 노드 비교로 충분하고, 같은 값을 다시 쓴 범위는 true일 수 있다(보수적). 쓰는 쪽은 ScriptRuntime 21장 EI5d3(`on CVars.Changed()`)이다.
- 값 변경은 trace 이벤트로 낼 수 있다(Trace 채널 `config.cvar` — 이름·이전 값·새 값·출처). 프레임 기록에서 "이 프레임에 무엇이 바뀌었나"를 볼 수 있다.
