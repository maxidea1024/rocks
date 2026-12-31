# 에디터 AI 에이전트 연결 (EditorAgent)

[1. Assistant 창](01-AssistantPanel.ko.md) · [2. 대화와 권한](02-AssistantChat.ko.md) · [3. 정한 까닭](03-Decisions.ko.md)

대화 창은 1–3장의 설계로 다시 만들고 있다. 4절은 지금 코드의 설명이고, 다시 만든 부분부터 1–3장을 따른다.

AI 에이전트(Claude Code, Codex 등)가 열려 있는 Rocks Strata 에디터의 레벨을 보고 고치게 하는 엔진 플러그인이다. 에디터 안의 대화 창에서 쓰거나, 터미널의 에이전트를 붙여 쓴다. 에이전트는 MCP(Model Context Protocol)로 붙는다.

| 항목 | 내용 |
|---|---|
| 코드 | 플러그인 `Engine/Plugins/Editor/EditorAgent`, 연결 프로그램 `Programs/RocksAgent` |
| 참고한 것 | UE 5.9 `ModelContextProtocol`(실험) 플러그인과 AI Assistant 창 |
| MCP 판 | 2026-07-28, 그리고 `initialize`로 시작하는 2025-11-25 이하 네 판 |
| ACP 판 | 1 (대화 창이 Claude Code가 아닌 에이전트와 말하는 규격) |
| 확인 상태 | 시험 `Agent*`(EditorTests)를 함께 넣었다. 대화 창은 Codex, Gemini CLI, OpenCode와 대화를 여는 데까지 확인했다. 로그인한 에이전트로 레벨을 고치는 확인은 아직이다 |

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

기본으로 켜져 있다. `EditorAgent.rocksplugin`의 `enabledByDefault`가 `true`이고, 모듈 종류가 `Editor`라 게임 빌드에는 들어가지 않는다. 단계가 `PostEngineInit`이라 에디터가 기능 모듈 다음에 싣는다([빌드 타깃](../BuildTargets/03-Design/03.13-PluginExtensionPoints.ko.md) 3.13절).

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

## 4. 대화 창

도구 메뉴의 **AI Agent**가 연다. 창 메뉴에도 있고, 처음 열면 오른쪽에 붙는다. 위에서 에이전트를 고르고 아래에 말을 적는다. Enter는 보내고 Shift+Enter는 줄을 바꾼다. 창을 닫았다 열어도 대화가 이어진다.

### 4.1 에이전트 고르기

사용자가 어떤 에이전트를 쓰는지 에디터는 모른다. 그래서 하나에 묶지 않는다. 에이전트와 로그인은 사용자가 설치한 것을 그대로 쓴다.

| 처음부터 있는 이름 | 띄우는 명령 |
|---|---|
| Claude Code | 설치된 `claude`(stream-json) |
| Codex | `npx -y @agentclientprotocol/codex-acp` |
| Gemini CLI | `gemini --acp` |
| GitHub Copilot | `copilot --acp` |
| Cursor | `cursor-agent acp` |
| OpenCode | `opencode acp` |

- Claude Code가 아닌 것은 모두 [Agent Client Protocol](https://agentclientprotocol.com)(ACP)로 말한다. 여러 회사의 에이전트가 함께 지원하는 규격이다.
- Codex는 이어 주는 npm 패키지를 처음 쓸 때 내려받아 실행한다. Node.js가 있어야 한다.
- **직접 더하기.** Editor Preferences의 AI Agent 절에서 Custom Agents에 이름과 명령을 적는다. ACP를 지원하면 된다. 처음부터 있는 이름을 적으면 그 명령을 대신한다.
- 고른 것과 더한 것은 사용자 설정(`Editor.AIAgent`)에 저장한다. 다른 에이전트를 고르면 새 대화를 시작한다.
- 프로젝트의 설정 파일이 `customAgents`를 정하면 쓰지 않고 로그로 알린다. 내려받은 프로젝트가 사용자의 컴퓨터에서 실행할 명령을 정하게 두지 않기 위해서다.

명령은 사용자의 셸을 거쳐 띄운다. 창으로 띄운 에디터는 셸의 `PATH`를 받지 못하기 때문이다. 명령줄은 빈칸과 큰따옴표로만 나누고 셸 문법으로 읽지 않는다.

### 4.2 토큰

- 에이전트 프로그램은 첫 말에 띄우고 대화 동안 켜 둔다. 앞 글을 다시 보내지 않고, 바뀐 것만 붙는 도구 결과(6절)도 이어진다.
- Claude Code에는 짧은 지시문을 쓰고 내장 도구는 `Read`, `Glob`, `Grep`만 준다. 창 아래에 마지막 답이 쓴 토큰 수가 나온다.
- 다른 에이전트의 지시문과 도구는 그 에이전트가 정한다.

### 4.3 허락

| | Claude Code | 다른 에이전트 |
|---|---|---|
| 레벨 고치기 | 묻지 않는다(undo로 되돌린다) | 에이전트가 물으면 사용자가 답한다 |
| 파일 쓰기와 명령 실행 | 도구를 주지 않는다 | 에이전트의 도구다. 에이전트가 물으면 사용자가 답한다 |
| 프로젝트 폴더의 에이전트 설정 | 읽지 않는다 | 에이전트가 정한다 |

허락은 입력 칸 위에 에이전트가 준 단추 그대로 나온다. 에디터가 대신 답하지 않는다. 무엇을 물을지는 에이전트가 정하므로, 묻지 않고 실행하도록 설정한 에이전트는 여기서도 묻지 않는다.

Stop은 답을 멈춘다. ACP 에이전트에는 그만하라고 말하고 기다린다. 한 번 더 누르면 프로그램을 끝낸다.

### 4.4 구조

```text
AgentChatPanel ── AgentChat ── AgentChatDialect(Claude Code 또는 ACP) ── AgentChatProcess ── 에이전트 프로그램 ── RocksAgent
```

| 부분 | 하는 일 |
|---|---|
| `AgentChatSelection` | 에이전트 목록과 고른 것. 설정을 읽고 쓴다 |
| `AgentChatCommand` | 띄울 명령을 짓는다 |
| `AgentChatProcess` | 프로그램을 띄우고 전용 스레드에서 줄을 나른다 |
| `AgentChatDialect` | 줄을 신호로, 말을 줄로 바꾼다. `AgentChatClaudeDialect`와 `AgentChatAcpDialect`가 있다 |
| `AgentChat` | 대화 하나. 패널과 따로 산다 |
| `AgentChatPanel` | 화면 |

에이전트 프로그램은 `RocksAgent --process <이 에디터>`를 MCP 서버로 띄운다. 그래서 에디터가 여럿이어도 이 에디터에 붙는다.

## 5. 연결의 구조

```text
에이전트 ── stdio ── RocksAgent ── 로컬 채널 "rocks-agent" ── AgentServer ── AgentProtocol ── AgentTools
```

| 부분 | 하는 일 |
|---|---|
| `AgentServer` | 연결 4개까지 받는다. 연결마다 읽기·쓰기 스레드를 두고 줄 단위로 큐에 넣는다. 새 줄이 오면 잠든 셸 루프를 깨운다 |
| `AgentProtocol` | MCP 메시지를 읽고 답한다. 연결마다 기억하는 것이 없어 두 세대의 MCP를 함께 받는다 |
| `AgentTools` | 도구 8개와 연결마다 어디까지 봤는지를 가진다 |
| `AgentChanges` | 레벨에서 바뀐 것을 순번과 함께 512개까지 기억한다 |
| `AgentObjectIds`, `AgentObjectIdStore` | 객체 번호를 준다. undo로 되살아나거나 다시 연 레벨의 Actor는 옛 번호를 그대로 쓴다. 다시 켠 뒤에도 같다(2.8.1절) |
| `AgentLevelEdit`, `AgentValueWriter`, `AgentValueReader` | 편집을 에디터 명령으로 바꾸고 값을 읽고 쓴다 |
| `EditorAgentService` | 셸 프레임마다 위의 것을 돌린다 |

도구는 모두 게임 스레드에서 차례로 돈다. 다른 스레드는 글을 나르기만 한다.

## 6. 도구

| 도구 | 하는 일 |
|---|---|
| `state` | 프로젝트, 레벨, 저장하지 않은 변경, 선택, Actor 목록. Actor가 40개를 넘으면 타입마다 센 수 |
| `find` | 이름 조각과 타입으로 Actor 찾기. `types`를 주면 놓을 수 있는 타입 찾기 |
| `get` | 기본값과 다른 값. `paths`를 주면 그 필드만 |
| `edit` | `set`, `spawn`, `add`, `delete`를 순서대로. 하나라도 실패하면 아무것도 바뀌지 않는다. `add`는 인스펙터의 Add와 같은 코드(`ComponentActions::AddWithin`)로 컴포넌트를 `parent`에 붙이고, `label`이나 타입 이름으로 겹치지 않는 이름을 준다. `parent`는 같은 Actor의 scene 컴포넌트다. 없거나 `null`이거나 Actor 자신이면 루트다. 목록 필드는 `get`이 보이는 모양의 목록으로 통째로 바꾼다. Optional 필드는 담긴 값의 모양 그대로 쓰고 `null`이면 끈다 |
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

시작 메시지 없이 바로 도구를 부른 연결의 첫 결과에는 붙지 않는다. 지난번이 없기 때문이다.

값은 다음 꼴로 주고받는다.

- 숫자만 든 작은 struct(멤버 4개까지)는 배열이다. 순서는 선언 순서다(`[x,y,z]`, `[r,g,b,a]`). 회전은 `[pitch,yaw,roll]`(도)이다. 필드 테이블은 필드 ID 순이라 이 순서로 쓰지 않는다. 선언 순서를 모르는 struct는 멤버 이름이 든 객체로 쓴다.
- 인스펙터에서 고칠 수 없는 필드(`Edit`가 없는 필드)는 에이전트도 고치지 못한다. 까닭은 `NotEditable`이다. 읽을 수는 있다.

## 7. 권한

- 편집은 바로 적용된다. 사용자는 undo로 되돌린다.
- 저장, 파일 지우기, 게임 실행, 콘솔 명령은 도구로 주지 않는다. 디스크에 남는 일은 사용자가 정한다.
- 문서는 `edit`, `select`, `undo`가 도는 동안만 바깥 명령(`CommandOrigin::Remote`)을 받는다.
- 에디터에서 게임이 도는 동안에는 `edit`를 거절한다.
- 이 절은 에디터가 주는 도구의 규칙이다. 에이전트가 따로 가진 도구는 4.3절을 본다.
- 모델을 고르거나 API 키를 넣는 곳은 에디터에 없다. 그것은 에이전트의 일이다. 대화 창은 어떤 에이전트를 띄울지만 고른다.

## 8. 아직 없는 것

- 대화 창에서 그림이나 파일 붙이기, 에이전트의 모델 고르기, 지난 대화 다시 열기
- ACP 에이전트의 토큰 수 보이기
- `RocksAgent`가 다시 켜진 에디터에 스스로 다시 붙기
- 화면 갈무리(뷰포트를 그림으로 보기)
- 에셋 내용 편집과 임포트
- 강한 에셋 참조(`AssetRef`) 쓰기. 소프트 참조는 `/Game/...` 경로로 쓴다
