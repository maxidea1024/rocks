# 에디터 AI 에이전트 연결 (EditorAgent)

AI 에이전트(Claude Code, Codex 등)가 열려 있는 Rocks Strata 에디터의 레벨을 보고 고치게 하는 엔진 플러그인이다. 에이전트는 MCP(Model Context Protocol)로 붙는다.

| 항목 | 내용 |
|---|---|
| 코드 | 플러그인 `Engine/Plugins/Editor/EditorAgent`, 연결 프로그램 `Programs/RocksAgent` |
| 참고한 것 | UE 5.9 `ModelContextProtocol`(실험) 플러그인과 AI Assistant 창 |
| MCP 판 | 2026-07-28, 그리고 `initialize`로 시작하는 2025-11-25 이하 네 판 |
| 확인 상태 | 시험 `Agent*`(EditorTests)를 함께 넣었다. 실제 에이전트를 붙인 확인은 아직이다 |

## 1. 목표

1. **토큰을 적게 쓴다.** 도구는 8개이고 이름·설명·스키마를 모두 더해 4 KB를 넘지 않는다(시험이 지킨다). 결과는 JSON이 아니라 짧은 줄 글이다. GUID와 경로 대신 `#12` 같은 번호를 쓴다. 값은 기본값과 다른 것만 준다.
2. **엔진 상태를 바로 안다.** 붙는 순간 지금 상태를 받는다. 그 뒤에는 모든 도구 결과 끝에 "지난번 뒤로 바뀐 것"이 붙는다. 그래서 에이전트가 상태를 되풀이해 묻지 않는다.
3. **되돌릴 수 있다.** 편집은 에디터 명령을 거친다. 한 번의 `edit`가 undo 한 단계다.

UE와 다른 점은 다음과 같다.

| | UE 5.9 | Rocks Strata |
|---|---|---|
| 통로 | `127.0.0.1` HTTP 포트 | 같은 사용자만 붙는 로컬 채널. 네트워크 포트를 열지 않는다 |
| 도구 | 도구 묶음을 찾는 메타 도구와 많은 도구 | 도구 8개 |
| 상태 | 에이전트가 도구로 묻는다 | 붙을 때 받고, 바뀐 것은 다음 결과에 붙어 온다 |
| 편집 | 도구 호출마다 | 여러 고치기를 한 번에, 전부 되거나 전부 안 된다 |

## 2. 켜고 끄기

기본으로 켜져 있다. `EditorAgent.rocksplugin`의 `enabledByDefault`가 `true`이고, 모듈 종류가 `Editor`라 게임 빌드에는 들어가지 않는다. 호스트는 기능 모듈 다음에 이 모듈을 싣는다(`StrataModules.cpp`의 `StrataPluginModules`).

- **프로젝트에서 끄기.** 프로젝트 기술자의 `plugins`에 `{ "name": "EditorAgent", "enabled": false }`를 적는다. 그 프로젝트를 연 에디터는 채널을 열지 않는다. 다시 빌드하지 않아도 된다.
- **빌드에서 빼기.** `RocksStrata.Target.cs`의 `Plugins`에 `new("EditorAgent", false)`를 더한다. 모듈이 없으므로 호스트가 건너뛴다.

에디터 창이 첫 프레임을 돌 때 채널을 연다. 창 없는 명령(`--run=`)은 열지 않는다.

## 3. 붙이기

`RocksAgent`는 RocksStrata와 함께 빌드된다. 에디터를 켜면 로그에 그 경로가 나온다.

```text
AI agents can connect: add <경로>/RocksAgent as a stdio MCP server
```

Claude Code라면 다음과 같이 등록한다.

```text
claude mcp add rocks -- <경로>/RocksAgent
```

- 에디터를 먼저 켠다. 받는 에디터가 없으면 `RocksAgent`는 까닭을 stderr에 쓰고 끝난다.
- 에디터가 여럿이면 `--process <프로세스 ID>`로 고른다. 고르지 않으면 ID 목록을 쓰고 끝난다.
- 에디터를 다시 켜면 에이전트에서 MCP 서버를 다시 연결한다.

## 4. 구조

```text
에이전트 ── stdio ── RocksAgent ── 로컬 채널 "rocks-agent" ── AgentServer ── AgentProtocol ── AgentTools
```

| 부분 | 하는 일 |
|---|---|
| `AgentServer` | 연결 4개까지 받는다. 연결마다 읽기·쓰기 스레드를 두고 줄 단위로 큐에 넣는다. 새 줄이 오면 잠든 셸 루프를 깨운다 |
| `AgentProtocol` | MCP 메시지를 읽고 답한다. 연결마다 기억하는 것이 없어 두 세대의 MCP를 함께 받는다 |
| `AgentTools` | 도구 8개와 연결마다 어디까지 봤는지를 가진다 |
| `AgentChanges` | 레벨에서 바뀐 것을 순번과 함께 512개까지 기억한다 |
| `AgentObjectIds` | 객체 번호를 준다. undo로 되살아난 Actor는 옛 번호를 그대로 쓴다 |
| `AgentLevelEdit`, `AgentValueWriter`, `AgentValueReader` | 편집을 에디터 명령으로 바꾸고 값을 읽고 쓴다 |
| `EditorAgentService` | 셸 프레임마다 위의 것을 돌린다 |

도구는 모두 게임 스레드에서 차례로 돈다. 다른 스레드는 글을 나르기만 한다.

## 5. 도구

| 도구 | 하는 일 |
|---|---|
| `state` | 프로젝트, 레벨, 저장하지 않은 변경, 선택, Actor 목록. Actor가 40개를 넘으면 타입마다 센 수 |
| `find` | 이름 조각과 타입으로 Actor 찾기. `types`를 주면 놓을 수 있는 타입 찾기 |
| `get` | 기본값과 다른 값. `paths`를 주면 그 필드만 |
| `edit` | `set`, `spawn`, `add`, `delete`를 순서대로. 하나라도 실패하면 아무것도 바뀌지 않는다 |
| `select` | 객체를 선택해 사용자에게 보인다 |
| `undo` | 되돌리기와 다시 하기 |
| `assets` | 프로젝트 에셋 찾기 |
| `log` | 새 로그. 기본은 경고 이상 20줄 |

객체 한 줄은 `#번호 이름:타입 @x,y,z ^#부모`다. 예를 들면 다음과 같다.

```text
#12 Lamp:PointLightActor @100,0,200 ^#3
```

결과 끝에 붙는 것은 다음과 같다. 바뀐 것이 없으면 붙지 않는다.

```text
-- changed since your last call
+#31 Crate:StaticMeshActor
~#12 label
selected #31 Crate:StaticMeshActor
2 new errors; log since=88
```

자기가 한 편집은 알리지 않는다. 다만 `undo`는 무엇이 되돌아갔는지 모르므로 알린다.

## 6. 권한

- 편집은 바로 적용된다. 사용자는 undo로 되돌린다.
- 저장, 파일 지우기, 게임 실행, 콘솔 명령은 도구로 주지 않는다. 디스크에 남는 일은 사용자가 정한다.
- 문서는 `edit`, `select`, `undo`가 도는 동안만 바깥 명령(`CommandOrigin::Remote`)을 받는다.
- 에디터에서 게임이 도는 동안에는 `edit`를 거절한다.
- 모델을 고르거나 API 키를 넣는 곳은 에디터에 없다. 그것은 에이전트의 일이다.

## 7. 아직 없는 것

- 에디터 안에서 에이전트와 대화하는 창
- `RocksAgent`가 다시 켜진 에디터에 스스로 다시 붙기
- 화면 갈무리(뷰포트를 그림으로 보기)
- 에셋 내용 편집과 임포트
- 강한 에셋 참조(`AssetRef`) 쓰기. 소프트 참조는 `/Game/...` 경로로 쓴다
