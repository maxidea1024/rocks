# 에디터 AI 에이전트 연결 — 2. 대화와 권한

[목차](README.ko.md) · [1. Assistant 창](01-AssistantPanel.ko.md) · [3. 정한 까닭](03-Decisions.ko.md)

## 2.1 대화의 자료

`AgentChat`은 대화 하나이고, 차례(`AgentChatTurn`)의 목록이다. 차례는 항목(`AgentChatEntry`)의 목록이다. 창은 아무것도 갖지 않는다. 쓰던 글, 펼침, 스크롤 자리도 대화 쪽에 둔다.

| 항목 | 가진 것 |
|---|---|
| User | 글, 붙인 것, 보낸 때 |
| Agent | 마크다운, 끝난 때 |
| Thought | 글, 걸린 시간 |
| Tool | 부름 ID, 이름, 보일 제목, 종류, 상태, 입력, 결과, 바뀐 줄, 걸린 시간 |
| Request | 물음의 종류와 내용, 답 |
| Plan | 줄마다 글과 상태 |
| Changes | 바뀐 객체와 필드, 파일 |
| Error | 문제의 종류와 까닭 |

- 차례의 상태는 `Starting → Running → Stopping → Ended`이고, 끝난 까닭은 Completed, Stopped, Failed, Interrupted다. 대화마다 끝나지 않은 차례는 하나다. 차례는 에이전트가 스스로 시작할 수도 있다(뒤에서 돌던 작업이 끝났을 때).
- 도구의 상태는 Waiting, Running, Done, Failed, Cancelled, Unknown이다. 차례가 정상으로 끝났는데 결과가 없으면 Unknown, 멈췄으면 Cancelled다.
- 화면에 보일 글만 자르고 잘렸다고 표시한다: 입력 16 KB, 결과 32 KB. 항목은 지우지 않는다. 화면은 최근 것부터 만들고 위로 올리면 더 만든다.

**도구의 두 면.** 도구를 부른다는 알림(stdout)과 실제 실행(MCP)은 다른 길로 오므로 순서가 정해져 있지 않다. 그래서 `announced`와 `executed`를 따로 두고 짝을 짓는다. Claude Code는 `tools/call`의 `_meta["claudecode/toolUseId"]`가 stream의 부름 ID와 같다. ID가 없는 에이전트는 같은 차례 안에서 이름과 인자가 같은 것을 먼저 온 순서로 짝짓는다. 짝이 없으면 따로 보인다. 레벨이 바뀌었는지는 `executed`만 답한다.

## 2.2 신호

두 규격(`AgentChatDialect`)이 받은 줄을 같은 신호로 바꾼다.

| 신호 | Claude Code(stream-json) | ACP |
|---|---|---|
| Started | `system/init` | `session/new`의 답 |
| Fragment, Message | `text_delta`, `assistant`의 `text` | `agent_message_chunk` |
| Thought | `thinking_delta`, `thinking` | `agent_thought_chunk` |
| ToolStarted | `assistant`의 `tool_use` | `tool_call` |
| ToolChanged | `user`의 `tool_result` | `tool_call_update` |
| Plan | `TodoWrite`의 입력 | `plan` |
| Asked, AskWithdrawn | `can_use_tool`, `control_cancel_request` | `session/request_permission`, 차례의 취소 |
| Options | `initialize`의 답 | `configOptions`, `config_option_update`, 옛 `modes` |
| Title | `generate_session_title`의 답 | `session_info_update` |
| Usage | `result`의 `usage`와 `modelUsage` | `usage_update` |
| Finished | `result` | `session/prompt`의 답 |

보낸 요청은 ID와 종류의 표로 기억한다. 지금처럼 하나만 기억하면 답을 기다리는 동안 모델을 바꿀 때 앞 요청의 답을 버려서 대화가 끝나지 않는다. 하위 에이전트의 줄은 부른 도구 안에 보인다. 모르는 줄은 건너뛴다.

## 2.3 선택

`AgentChatOption`은 ID, 이름, 종류(Mode, Model, Effort, Other), 고를 것(값, 이름, 설명), 지금 값이다. 목록은 에이전트가 준다. 에디터는 모델 이름을 갖고 있지 않다.

- **ACP.** `configOptions`를 그대로 옮기고 `session/set_config_option`으로 바꾼다. 답이 주는 전체 목록으로 갈아 끼운다. `modes`만 있으면 Mode 하나로 만든다.
- **Claude Code.** 시작하자마자 `initialize`를 보내 모델과 모델마다의 노력 목록을 받는다. `set_model`, `apply_flag_settings`, `set_permission_mode`로 실행 중에 바꾼다. 노력이나 Auto를 받지 않는 모델이면 그 줄을 끈다.
- 고르면 에이전트가 받아들일 때까지 적용 중으로 보이고, 거절하면 앞 값으로 돌리고 알린다. 새 목록에 없는 값을 저장해 두었으면 에이전트의 기본값으로 가고 한 줄로 알린다.
- 앞서 받은 목록은 따로 파일에 두고 새 목록이 올 때까지 보인다. 계정 정보는 저장하지 않는다.
- **미리 띄우기**는 창이 보이고 허락이 있을 때 Claude Code만 한다. 프로젝트의 설정을 읽지 않는 것을 확인했기 때문이다. 다른 에이전트는 첫 말에 띄운다.

## 2.4 모드와 문

에디터의 도구는 에이전트가 물어 오기를 기다리지 않고 **에디터가 막는다.** 에이전트마다 모드의 뜻이 다르고 판이 바뀌면 달라지기 때문이다. 문은 셋이다: `ReadOnly`, `Ask`, `Edit`.

| 모드 | 메뉴의 설명 | 문 | 파일 쓰기 | 명령 실행 | Claude Code에 보내는 값 |
|---|---|---|---|---|---|
| Manual | Always ask before making changes | Ask | 묻는다 | 묻는다 | `manual` |
| **Edit level**(기본) | Edit the level without asking. You can undo it | Edit | 묻는다 | 묻는다 | `manual` |
| Accept edits | Also edit project text files without asking | Edit | 에디터가 허락한다 | 묻는다 | `manual` |
| Plan | Create a plan before making changes | ReadOnly | 에이전트가 하지 않는다 | 읽는 명령만 | `plan` |
| Auto | The agent decides when to ask | Edit | 에이전트가 정한다 | 에이전트가 정한다 | `auto` |
| Bypass permissions | Never ask | Edit | 묻지 않는다 | 묻지 않는다 | `bypassPermissions` |

- **Accept edits는 `acceptEdits`를 보내지 않는다.** 그 값은 파일을 지우고 옮기는 명령까지 묻지 않는다. 대신 `Edit`·`Write`의 물음에 에디터가 답한다. 프로젝트 안의 글 파일만이고, `.git`, 에이전트 설정, `Saved`, 에디터가 연 레벨과 에셋은 뺀다. 허락 카드의 "Allow file edits in this chat"은 이 모드로 바꾸는 것과 같다.
- `ReadOnly`에서는 `edit`와 `undo`를 거절한다. `select`와 `view`는 된다. 거절하는 글은 "Plan mode is on. Present the plan first"다.
- 계획을 Approve하면 Plan 직전의 모드(없으면 Edit level)로 간다. 문을 먼저 바꾸고 허락을 보낸다.
- `Ask`에서는 도구의 답을 미루고 카드를 보인다. 에이전트가 부름을 취소하거나 연결이 끊기면 카드를 거두고, 늦게 온 허락으로 실행하지 않는다. 기다리는 사이 레벨이 바뀌었으면 거절한다.
- 에디터의 문이 물으므로 Claude Code에는 `--allowedTools mcp__rocks`를 준다. 같은 것을 두 번 묻지 않는다.
- ACP 에이전트의 모드는 이름이 제각각이다. `plan`이나 읽기 전용이라고 알린 모드는 `ReadOnly`, 나머지는 `Edit`다. 사용자가 문을 Manual로 정할 수 있게 ⋯ 메뉴에 Level Edits(Ask, Allow)를 둔다.
- Bypass는 처음 고를 때 무엇이 풀리는지 말하고 확인을 받는다. 쉬는 때에만 바뀌고 프로그램을 다시 띄운다. 저장하지 않으며 새 대화와 다시 켠 에디터에는 이어지지 않는다. 켜진 동안 단추는 경고 색이다.
- 사용자가 Claude Code에 직접 정한 허용 규칙(사용자 설정)은 그대로 듣는다. 모드 메뉴 아래에 그렇게 적는다.

**어떤 모드에서도 에이전트가 스스로 하지 못하는 것:** 레벨 저장, 에셋과 레벨 지우기, 사용자의 편집 되돌리기. 프로그램의 첫 실행과 Bypass는 늘 사용자가 정한다.

### 2.4.1 Claude Code의 도구

`Read`, `Glob`, `Grep`, `Edit`, `Write`, 셸(Windows는 `PowerShell`, 그 밖은 `Bash`), `WebSearch`, `WebFetch`, `TodoWrite`, `ExitPlanMode`, `AskUserQuestion`이다. 스크립트를 쓰고 빌드 오류를 고치는 일이 레벨 편집과 이어지기 때문이다. `WebSearch`와 `WebFetch`는 자료를 밖으로 보내므로 Auto와 Bypass가 아니면 묻는다. 적게 쓰고 싶은 사람을 위해 설정에 Tools(All, Level Only)를 둔다.

### 2.4.2 멈추기

**Stop을 누른 순간 그 대화의 문을 닫는다.** 늦게 온 `edit`·`undo`·`select`는 거절하고, 다음 차례를 보낼 때 다시 연다. Claude Code에는 `interrupt`, ACP에는 `session/cancel`을 보낸다. 한 번 더 멈추면 프로그램을 끝낸다. 기다리던 물음은 취소로 답한다.

## 2.5 프로그램 띄우기

프로젝트를 여는 것만으로 명령이 실행되어서는 안 된다.

1. 실행 파일은 `PATH`의 절대 경로 항목에서만 찾아 **절대 경로로 확정한다.** 프로젝트 폴더 안이면 거절한다. cmd는 지금 폴더를 `PATH`보다 먼저 보므로, 프로젝트에 둔 가짜 `npx.cmd`가 실행됐다(확인함).
2. 자식의 환경에 `NoDefaultCurrentDirectoryInExePath=1`을 넣는다.
3. `.cmd`로 띄울 때 `& | < > ^ % ! "`와 줄바꿈이 든 인자는 거절한다.
4. 처음 실행할 때 한 번 묻는다. 카드는 확정한 경로, 인자, 프로젝트를 보인다. ACP 에이전트면 "이 에이전트는 프로젝트 폴더의 설정을 읽고 그 안의 명령을 실행할 수 있다"를 적는다. 허락의 열쇠는 경로, 인자, 프로젝트다.
5. 허락 목록, Default Mode, Tools, Custom Agents는 프로젝트의 설정 파일이 정하면 쓰지 않는다.

## 2.6 여러 대화

`AgentChatLibrary`가 프로젝트의 대화 전부를 안다. 다른 대화를 보는 동안에도 일하던 대화는 이어진다.

- 동시에 일하는 대화는 셋까지다. 넘으면 새 말은 대기한다. 쉬는 프로그램은 다음 말에 세션 ID로 이을 수 있을 때만 끝낸다. 이을 수 없는 에이전트는 끝내지 않는다.
- 두 대화와 사용자가 같은 레벨을 고칠 수 있다. 편집은 게임 스레드에서 차례로 돈다. **마지막으로 본 뒤 남이 바꾼 필드에 `set`하면 거절하고 지금 값을 준다.** 바뀐 것의 기록(512개)이 넘쳤으면 다시 읽으라고 거절한다.
- 사용자의 편집이 열려 있으면(끌기 등) 에이전트의 편집은 닫힐 때까지 미룬다.
- **연결과 대화를 잇는다.** 프로그램마다 난수 토큰을 만들어 `RocksAgent --process <id> --chat <토큰>`으로 준다. `RocksAgent`는 첫 줄에 `{"jsonrpc":"2.0","method":"rocks/chat","params":{"token":"…"}}`를 보낸다. 토큰은 프로그램과 함께 죽는다. 모르는 토큰은 연결을 거절한다. 토큰이 없으면 터미널의 에이전트이고, 그 편집은 대화에 속하지 않는다.
- 토큰은 보안의 경계가 아니다. 같은 사용자의 프로세스는 원래 붙을 수 있다. 다만 Plan인 대화가 있는 동안 새로 붙은 토큰 없는 연결의 편집은 사용자에게 묻는다.
- 연결은 대화 몫 6개, 터미널 몫 4개다. 연결되지 않은 대화는 오류 카드로 알리고 Reconnect를 준다.
- 에이전트를 바꾸면 그 에이전트의 대화 목록이 보이고 새 대화가 열린다. 앞 대화는 그대로 남는다.
- 일하는 대화가 있을 때 에디터를 닫으면 묻는다. 멈춤을 보내고 2초까지 기다린 뒤 끝낸다.

## 2.7 되돌리기

차례의 편집은 명령 기록의 거래들이다. `AgentLevelEdit`가 거래 번호와 바뀐 필드를 차례에 적는다. 되돌리기는 기록에서 거래를 꺼내지 않고 **거꾸로 쓰는 단계 하나를 새로 더한다.**

```text
앞:  [나 A] [차례 1] [차례 2] [나 B]
뒤:  [나 A] [차례 1] [차례 2] [나 B] [Undo Assistant Changes]
```

- `TransactionHistory::Reverse(ids, filter, title)`가 원래 단계를 함께 쥐고 반대쪽으로 적용하는 거래를 더한다([RocksStrata 15.16절](../RocksStrata/15-Transactions.ko.md)). 원래 거래가 예산에서 밀려나도 단계는 산다.
- 순서를 바꾸는 방식은 쓰지 않는다. 지운 Actor의 기록은 Level 목록의 위치를, 부착의 기록은 자식 색인을 절대값으로 쥐므로 순서를 바꾸면 틀린다.
- **충돌**은 값이 아니라 기록으로 본다. 그 단계 뒤에 다른 거래가 같은 (객체, 필드)를 썼으면 그 필드는 남긴다. 고르기만 한 거래는 세지 않는다.
- 만든 Actor를 되돌릴 때 사용자가 그것을 고쳤거나 거기에 무언가를 붙였으면 그 Actor는 남긴다. 구조 단계는 쪼개지 않는다.
- 되돌리기 전에 `PlanReversal(ids)`이 되돌릴 것과 남길 것을 준다. 화면의 수는 여기서 온다. 아무것도 쓰지 않는다.
- 중간에 실패하면 취소하고 무엇이 되돌아갔는지 결과로 알린다.
- undo 장벽 앞의 거래, 버려진 거래, Reset 뒤에는 하지 않고 까닭을 준다.
- 거래 수의 상한 100은 사용자의 기록까지 밀어낸다. 상자와 byte 예산이 따로 있으므로 1000으로 올린다.
- 에이전트의 `undo` 도구도 이 길을 쓴다. 자기 대화의 거래만 되돌린다.

파일은 `Edit`·`Write` 결과의 `originalFile`과 ACP의 `diff`에서 앞 내용을 얻는다. 파일 하나 1 MB, 대화 하나 50 MB까지 보관한다. 넘으면 Revert가 꺼지고 까닭을 말한다.

## 2.8 저장

사용자 데이터 폴더의 `Assistant/<프로젝트 ID>/<대화 ID>/`에 둔다. 프로젝트 폴더에 두지 않는다. 개인의 대화가 프로젝트와 함께 넘어가고, 받은 프로젝트의 파일이 대화의 모드와 세션을 정하게 되기 때문이다.

- `log.jsonl`: 줄을 **덧붙이기만 한다.** 첫 줄은 판, 에이전트, 규격, 명령줄이다. 말을 보낼 때, 세션 ID를 받을 때, 도구가 끝날 때, 차례가 끝날 때 쓴다. 쓰기는 작업 스레드에서 한다.
- `chat.json`: 목록에 필요한 것(제목, 고정, 쓴 때, 세션 ID, 고른 선택)이다. 통째로 바꿔 끼운다. Bypass는 적지 않는다.
- `images/`: 붙인 그림, `files/`: 고치기 전 파일이다.
- 읽는 파일은 믿지 않는다. 세션 ID는 `[A-Za-z0-9_-]` 1–128자이고 `-`로 시작하지 않아야 쓴다. 끊긴 마지막 줄은 버리고 알린다. 끝나지 않은 차례는 Interrupted로 닫는다. 판이 더 높으면 읽기만 한다.
- 대화마다 `FileLock` 하나를 쥔다. 다른 에디터가 쥐고 있으면 읽기만 하고 그렇게 말한다.
- 저장된 에이전트의 규격이나 명령이 지금과 다르면 읽기만 하고 "Continue with 〈에이전트〉"로 새 세션을 연다.
- 에이전트가 기억하던 대화가 없어졌으면 보이던 글은 남기고 새 세션으로 시작하며 그렇다고 말한다.
- 디스크에 쓰지 못하면 한 번 알리고 대화는 이어 간다.

객체 번호의 시작값도 여기 저장한다. 다음 실행은 그 뒤 번호부터 쓴다. 다시 띄운 프로그램의 첫 말에는 "객체 번호가 바뀌었다"를 붙인다.

## 2.9 도구 `view`

에이전트가 자기가 만든 장면을 볼 수 없으면 배치와 조명을 짐작으로 한다. 아홉째 도구로 viewport의 그림을 준다.

- 인자는 `focus`(객체 번호, 없으면 지금 시점)와 `size`(긴 변, 기본 768, 최대 1568)다. 결과는 PNG 하나와 시점 한 줄이다. 인코딩한 그림은 4 MB를 넘지 않게 줄인다.
- 마지막으로 쓴 레벨 viewport를 찍는다. 게임이 돌면 게임 화면이고 그렇게 적는다.
- `focus`는 사용자의 시점을 옮기지 않고 따로 그린다.
- 그림은 몇 프레임이 걸리므로 답을 미룬다(2.4절의 `Ask`와 같은 길이다). 5초 안에 준비되지 않으면 그림과 함께 그렇게 적는다. 기다리는 동안 레벨이 닫히면 실패다.
- 도구 아홉의 이름, 설명, 스키마도 모두 더해 4 KB를 넘지 않는다.

## 2.10 순서

| 단계 | 내용 |
|---|---|
| AP1 | 프로그램 찾기와 첫 실행의 허락, 이름 정리, 객체 번호, `undo`의 범위, Tryout 검사 |
| AP2 | 화면 틀: 서랍 칸, 옆줄, 제목 줄, 시작 화면, 카드, 입력 칸, 메뉴, 아이콘. 대본대로 말하는 가짜 에이전트로 돌려 UE 그림과 견준다 |
| AP3 | `ReversalStep`, 차례의 변경과 되돌리기, 파일의 Revert |
| AP4 | 토큰, 문, 미루는 답, 취소, 멈춘 뒤의 거절, 낡은 `set`의 거절 |
| AP5 | 두 규격의 모든 신호, 선택, Claude Code의 도구와 모드 |
| AP6 | 여러 대화, 저장, 찾기, 제목 |
| AP7 | 붙이는 것, 답의 링크, `view` |
| AP8 | 상태 막대 단추, Alt+F1, F1, Ask Assistant, 알림, 설정 |

쓰기 도구(`Edit`, `Write`, 셸)는 AP1과 AP4가 끝난 뒤에 켠다. 모두 구현한 뒤에 끝난 것으로 본다. 동작하지 않는 단추는 두지 않는다. 엔진 빌드와 push는 묶어서 한 번이다.

## 2.11 시험

- **가짜 에이전트.** 두 규격을 대본대로 말하고 진짜 `RocksAgent`로 진짜 `AgentServer`에 붙는다. 로그인 없이 끝에서 끝까지 본다.
- **순서 섞기.** stdout과 MCP의 사건을 가능한 모든 순서로 섞어 마지막 상태가 같은지 본다. 기다리는 시간에 기대지 않는다.
- **되돌리기.** 편집, 만들기, 지우기, 붙이기를 섞은 차례와 사용자의 편집을 번갈아 하고, 되돌린 뒤의 값을 필드마다 견준다. Ctrl+Z와 Ctrl+Y로 다시 오간다.
- **저장.** 로그를 모든 byte 자리에서 잘라 읽는다. 심어 둔 세션 ID와 모드가 쓰이지 않는지 본다.
- **프로그램 찾기.** 작업 폴더에 둔 가짜 `npx.cmd`가 실행되지 않는지 본다.
- **실제 에이전트.** 마지막에 로그인한 Claude Code로 레벨을 고치고, 멈추고, 되돌린다.
