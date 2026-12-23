## 15. 입력 소스와 콘솔 도구

- **파일**: Config 파일의 `Settings` 섹션(`"Settings": { "render.shadow.distance": 6000 }`)이다. JSON5라 주석·끝 쉼표를 쓸 수 있다(Config D1·4.1절). 출처는 `파일:줄:열`이다.
- **명령줄**: `--set=render.shadow.distance=3000`(세션 층, Config 5.4).
- **콘솔 입력**:

| 입력 | 동작 |
|---|---|
| `<이름>` | 유효값과 출처를 보인다. enum은 `3 (High)` |
| `<이름> ?` | Explain(아래) |
| `<이름> <값>` | 콘솔 층에 쓴다 |
| `<이름> reset` | 콘솔 층 값을 지운다(아래 층 값이 드러난다) |
| `cvar.find <텍스트>` | 이름·도움말·분류에 텍스트가 든 변수·명령 |
| `cvar.explain <이름>` | Explain |
| `cvar.dump` · `cvar.dump overrides` | 전체 값 / 기본값과 다른 값만(JSON) |
| `<명령> <인자…>` | 명령 실행 |
| 이름 접두 | 자동완성(`CompleteConsoleName`) |
| 이름 속 글자 | 제안(`FindConsoleNames` — 그 글자로 시작하는 이름이 먼저, 에디터 콘솔 입력이 쓴다) |

- **구현 규칙**(CVR6):
  - 값 표기는 ReflectionText 명령행 단일 값 표기 하나다. enum은 이름(대소문자 무시) 또는 수를 받는다 — 수는 Config가 그 enum 스키마의 열거자로 바꿔 넘긴다(ReflectionText enum 표기는 이름만이다. 수 입력은 CVar 값 규칙(4.4절)이라 Config 값 검사 한 곳에 둔다 — 콘솔·`--set`·파일이 같다). 표시는 `3 (High)`다.
  - `cvar.find`·`cvar.explain`·`cvar.dump`는 문맥이 등록하는 `ConsoleCommand`다(영역 `cvar`). 명령이므로 Sync 5단계에 실행되고 출력은 입력 때 받은 sink로 간다. `<이름>`·`<이름> ?`는 게임 lane이면 바로 출력한다.
  - 다른 스레드의 입력은 `ConsoleInputPort`(`ConfigContext::MakeConsoleInputPort` — 쓰기 통로를 참조 계수로 쥔다)로 넣는다. 10.1절 "다른 스레드가 들어오는 길은 쓰기 큐 하나" 원칙 그대로, 입구는 문맥 상태를 건드리지 않고 통로와 그 통로의 최신 snapshot만 본다. 문맥이 없어진 뒤의 입력은 `ShuttingDown`이다(정의된 동작). 통로는 문맥의 allocator에서 오므로 마지막 입구는 그 allocator보다 먼저 없어져야 한다. `ConfigContext::ExecuteConsoleLine`은 게임 lane 전용이다(다른 스레드면 `WrongThread`). 입구는 snapshot의 이름 색인(snapshot과 함께 게시되는 불변 표 — 이름·종류·플래그)으로 이름을 해석하고 권한(콘솔 읽기 전용·치트·복제·부팅 봉인)을 본다. 쓰기·`reset`은 쓰기 큐에 넣고(값 형식은 Sync가 꺼낼 때 검사해 거부하면 그 입력의 sink에 알린다), `<이름>`·`<이름> ?`·명령은 큐에 넣어 Sync 5단계에 게임 lane이 실행한다. 명령 도움말(`<명령> ?`)은 치트가 꺼져 있어도 받는다(게임 lane과 같다).
  - 출력 sink는 참조 계수 `ConsoleSink`(`SharedPtr<ConsoleSink>`)다. 큐에 든 일은 sink를 쥐고 있어 입력한 쪽이 먼저 놓아도 산다. 큐에 든 일의 출력은 게임 lane(Sync)이 쓰므로, 입력한 스레드와 동시에 sink를 쓰는 경우 sink가 스레드 안전해야 한다.
  - 인자와 `<이름> <값>`의 구분은 공백·탭이다. 따옴표 묶음은 없다(ReflectionText 단일 값 표기와 같다 — 공백이 든 값은 마지막 `StringView` 매개변수로 받거나 파일·`--set`으로 쓴다).
  - `cvar.explain`은 이름 토큰 하나만 받는다(그 밖은 `cvar.explain takes one name`).
  - 오류 문구는 `<이름> <사유>` 한 줄이다(예: `render.backend is a boot variable; set it in a config file or with --set and restart`). 그 밖의 진단은 `error <코드> <이름>: <사유>`다.
  - 출력 줄: `<이름> = <값> [boot]`, 재시작 대기면 `  pending restart: <값>`, 품질 묶음이면 `  quality.shadow@1 (requested 3, lowered: <사유>)`, 이어서 출처 스택(강한 것부터 `<층> <값> <출처>`, 마지막 `Default <값> code`).
- **Explain(name, scope)** 예:
  ```
  render.shadow.distance = 1200 (float, range 500..20000, clamp)
    scope player:1  Console   1200   console              <- applied
    scope world:3   (none)
    global          Console   2000   console
                    Session   3000   --set
                    Quality   6000   quality.shadow@2
                    Project   5000   Game/Config/Render.json5:12:5
                    Default   8000   code
  ```
- **DumpOverrides()**: 기본값과 다른 유효값만 Config 파일 형식(`{"Settings": {...}}`)으로 내고, 값마다 출처를 `//` 주석으로 단다. `BootCVar`는 `// [boot]`를 붙인다. 구현은 `ConfigContext::DumpConsoleValues(out, overridesOnly)`다(CVar·독립 콘솔 설정·설정 struct 필드의 콘솔 이름 — 이름 순서, JSON 값은 `Settings` 값 모양: bool·수·문자열, enum은 이름 문자열). 형식은 Config 층 문서(줄 주석 JSON — Config D1, JSON5 2단계 전)와 같다. 개발 빌드의 `Cheat()` 값도 넣는다(개발 도구다 — 출시 규칙에서는 숨긴 설정이라 나오지 않고, 출시 쿠킹은 허용 목록이 뺀다). 이 출력을 빈 문맥의 **세션 층**(`--config`·`AddLayerText(ConfigLayer::Session, ...)`)으로 다시 읽으면 같은 유효값이 나온다. 세션 층은 품질·기기 프로필 층보다 강하므로 그 층에서 온 값도 그대로 재현된다. 범위 값은 dump에 넣지 않는다(범위는 실행 중 객체다).
- 출시 빌드의 `--set`은 Config D5대로 서버 대상만 받는다.
- 콘솔 이름 영역 표(Config 5.1)에 `cvar`·`cheat`·`obj`를 더한다.
