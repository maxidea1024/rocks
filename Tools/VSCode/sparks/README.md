# Sparks VS Code 확장

Sparks(`.spark`) 언어 등록·문법 강조와 언어 서버 `sparks-lsp`(진단·의미 강조·자동완성·hover·정의 이동·빠른 수정·서식)·디버거 연결이다. 저장소 안 개발용이며 마켓에 올리지 않는다. 설계는 [Docs/Design/SparksTools/08-VSCodeExtension.ko.md](../../../Docs/Design/SparksTools/08-VSCodeExtension.ko.md) 12절.

## 준비

1. 언어 서버 빌드(저장소 뿌리에서): `dotnet msbuild Rocks.proj /t:Build /p:RocksTarget=SparksLsp`
2. 확장 빌드(이 폴더에서, Node.js 20 이상): `npm ci` → `npm run compile`
3. 설치: VS Code 명령 `Developer: Install Extension from Location...`에 이 폴더를 준다. 확장을 고치며 쓸 때는 이 폴더를 VS Code로 열고 F5(확장 개발 창).

## 설정

| 설정 | 기본 | 뜻 |
|---|---|---|
| `sparks.server.path` | 빈 글자 | 서버 실행 파일. 비우면 작업 공간 위의 Rocks 저장소에서 `out/dotnet-<플랫폼>-sparkslsp-<구성>/bin`의 가장 최근 빌드 |
| `sparks.server.schemas` | `[]` | 엔진 binding schema 폴더(`*.sparkbind.json`·`*.sparkbind.json5`) — 상대 경로는 첫 작업 공간 폴더 기준 |
| `sparks.trace.server` | `off` | 프로토콜 기록(`Sparks` 출력 창) |

schema 폴더의 파일(엔진을 다시 빌드하면 바뀐다)이나 작업 공간의 `.spark`가 편집기 밖에서 바뀌면 진단이 곧바로 따라온다.

## 디버깅

실행 중인 Rocks Strata의 Tryout이나 게임에 붙어 멈추고, 한 문장씩 진행하고, 값을 본다. 설계는 [Docs/Design/SparksDebugger.ko.md](../../../Docs/Design/SparksDebugger.ko.md).

1. Strata를 켠다. 게임이면 `--set=script.debug=true`로 시작한다. 시작 코드부터 멈추려면 `--set=script.debug_wait=true`를 더한다.
2. `.spark` 파일의 줄 번호 왼쪽을 눌러 breakpoint를 건다. 조건(`Health < 10`), 횟수(`5`, `>=3`, `%2`), 로그 메시지(`health {Health}`)도 된다.
3. F5를 누른다. 붙을 프로그램이 여럿이면 고른다.

`launch.json`의 구성:

| 항목 | 비우면 | 뜻 |
|---|---|---|
| `processId` | 하나면 그것, 여럿이면 고르기 | 붙을 process. `${command:PickProcess}`는 언제나 고르는 창을 띄운다 |
| `allProcesses` | `false` | 모든 프로그램에, 나중에 뜨는 것까지 붙는다(프로그램마다 세션 하나) |
| `workspaceFolders` | 연 폴더 전부 | Sparks 원문 폴더 |
| `schemas` | `sparks.server.schemas` | 조건과 조사식이 쓰는 엔진 binding schema 폴더 |

원문을 저장했는데 프로그램이 아직 새 코드를 읽지 않았으면 그 파일의 breakpoint는 회색이다. 프로그램이 코드를 다시 읽으면 다시 켜진다.

## Rocks Strata에서 레벨 스크립트 고치기

Strata에서 Actor를 고르고 레벨 스크립트에 참조나 이벤트를 넣는 명령을 고르면, 확장이 그 파일을 열어 필드나 handler를 넣고 저장한다. 프로젝트 폴더를 연 창이 있으면 그 창에서, 없으면 창을 새로 열어 고친다. 작업 공간을 신뢰해야 한다. 새로 연 창이 신뢰를 물으면 10분 안에 답해야 이어서 고친다. 파일에 저장하지 않은 변경이 있었으면 넣기만 하고 저장하지 않는다.

## 서버를 켠 채 다시 빌드하기

확장은 빌드 출력의 `SparksLsp`를 직접 실행하지 않는다. 확장 저장소의 칸(`server/<창 pid>/<내용 해시>/`)에 복사해 그것을 실행하므로, 편집기를 연 채 서버를 다시 빌드해도 링크가 잠긴 파일과 부딪히지 않는다. 원본이 바뀌면 새 칸을 만들어 서버를 갈아 끼운다(상태 표시줄에 `Sparks language server updated`). 알림이 빠지면 `Sparks: Restart Language Server` 명령이 같은 일을 한다.

## 한계

- 폴더를 열지 않고 연 `.spark` 파일은 분석하지 않는다(서식만 된다 — 단일 파일 모드 없음).
- 문법 강조는 서버 없을 때의 어휘 강조이고, 이름의 종류는 서버의 의미 강조가 칠한다.
