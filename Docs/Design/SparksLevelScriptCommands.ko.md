# 레벨 스크립트 편집 명령(LS4d — Sparks 쪽)

Rocks Strata의 뷰포트와 Outliner는 고른 Actor의 참조 필드나 이벤트 handler를 레벨 스크립트에 넣는 명령을 제공한다([LevelScript](LevelScript/README.ko.md) 4.8절). 이 문서는 그 명령이 쓰는 Sparks 쪽을 정한다: 원문 편집을 계산하는 함수, 언어 서버 요청, VS Code 확장의 주소 처리기, 새 프로그램이 적용됐음을 편집기에 알리는 통로다. 메뉴, 이름과 타입 고르기, 필드 값 지정은 LevelScript 4.8절이 정한다.

- 개정 1(2026-12-28): 첫 판과 구현.

## 1. 흐름과 나눔

1. Strata가 필드 이름과 타입, 이벤트를 정한다.
2. 외부 편집기가 VS Code면 Strata가 `vscode://rocks.sparks/levelScript/…` 주소를 연다. 확장이 언어 서버에 편집을 묻고(2절), 받은 편집을 문서에 적용해 저장한다(4절). 다른 편집기면 Strata가 `EditLevelScript`(3절)로 얻은 원문을 파일에 쓴다.
3. 저장이 컴파일로 이어지고, 레벨 편집 session이 새 프로그램을 적용한다.
4. Strata가 알림(3.4절)을 받아 새 필드에 고른 Actor를 지정한다. 필드가 이미 있으면 저장할 편집이 없어 알림도 오지 않으므로, 기다리기 전에 필드부터 찾는다.

편집 계산은 `SparksTools`에 하나만 있다. 언어 서버와 Strata가 같은 `PlanLevelScriptEdit`를 쓰므로 편집기에 따라 결과가 달라지지 않는다.

## 2. 언어 서버 요청

`sparks-lsp`는 편집을 답으로만 돌려준다. 적용과 저장은 클라이언트가 한다(서버가 `workspace/applyEdit`를 보내면 저장과 커서 이동을 확장이 알 수 없다).

| 요청 | 매개변수 |
|---|---|
| `sparks/levelScript/addReference` | `uri`, `class`, `name`, `type`, `import`(Sparks 클래스일 때만) |
| `sparks/levelScript/addEvent` | `uri`, `class`, `field`, `event`, `reference: {name, type, import}`(없는 필드를 함께 넣을 때만) |

- `uri`의 문서는 열려 있어야 한다. 편집은 저장한 파일이 아니라 열린 내용에 대해 계산한다.
- `import`는 `<패키지>/<모듈 경로>`다(`Game/Characters/Door`).
- `reference.name`은 `field`와 같아야 한다.

답은 `{version, edits: [{range, newText}], cursor}`다. `version`은 계산에 쓴 문서 버전이고, `edits`의 위치는 편집 전 원문, `cursor`는 편집한 원문의 위치다. 이미 있는 필드와 handler에는 편집이 없고 `cursor`만 있다.

매개변수가 없거나 문자열이 아니면 `-32602`, 할 수 없는 편집이면 `-32803`(RequestFailed)이고 `message`는 사용자에게 보일 영어 한 문장이다.

## 3. 편집 계산

공개 함수는 `SparksTools/LevelScriptEdit.h`의 `EditLevelScript`다. 디스크의 작업 공간을 읽어 계산하고 파일은 쓰지 않는다.

### 3.1 넣는 자리

- **참조 필드:** `@edit var <이름>: <타입>?;`를 클래스의 마지막 `@edit` 필드 다음에 넣는다. 없으면 클래스 본문 처음이다. 레벨 스크립트의 객체 필드는 `?`가 필요하다(S0413).
- **handler:** `on <필드>.<이벤트>(…) { }`를 클래스 끝에 넣고 커서를 본문에 둔다.
- **import:** 타입이나 이벤트 매개변수가 다른 모듈의 것이면 import를 더한다. 확장 이벤트(`event Actor.X`)는 선언한 모듈을 import해야 보이므로(S0815), 스크립트의 패키지와 의존 패키지에서 그 이름을 선언한 모듈이 하나면 함께 import하고 둘 이상이면 거부한다.

줄 끝은 파일의 것을, 들여쓰기는 클래스의 첫 멤버의 것을 따른다. 멤버가 없으면 공백 넷이다.

handler의 매개변수 이름은 `_`다. 쓰지 않는 handler 인자는 오류(S0712)라, 이름을 붙여 넣으면 넣은 직후의 파일이 컴파일되지 않는다. 본문 첫 줄의 주석이 원래 이름을 알려 준다.

```sparks
on Gate.TriggerEntered(_: Actor, _: PrimitiveComponent) {
    // Parameters: other, trigger
}
```

### 3.2 이미 있을 때

- 같은 이름과 타입의 필드가 있으면 넣지 않는다. 다른 타입이거나 필드가 아닌 멤버면 거부한다. 이름은 Strata가 겹치지 않게 고른다.
- 필드가 다른 파일의 기반 클래스에 있으면 커서는 클래스 이름에 둔다.
- 같은 handler가 있으면 넣지 않고 커서만 그 본문으로 옮긴다.

### 3.3 거부

원문에 넣는 이름은 모두 식별자여야 한다. 요청이 바깥 프로그램에서 오므로, 이 검사가 임의의 코드를 넣지 못하게 막는다. 식별자가 아닌 값은 까닭에도 옮기지 않는다.

클래스가 없거나 `LevelScript`에서 파생하지 않았거나, 파일에 구문 오류가 있으면 거부한다. 원래 있던 다른 진단은 편집을 막지 않는다.

넣은 뒤에는 원문을 다시 컴파일해, 전에 없던 진단이 생겼으면 거부하고 그 진단을 까닭에 적는다. 작업 공간의 다른 파일도 본다. 파생한 클래스에 같은 이름의 멤버가 있으면 그 파일이 깨지기 때문이다(S0313).

원래 진단이 있던 멤버 안의 새 진단은 거부하지 않는다. 코드에서 `Gate`를 먼저 쓰고 참조를 나중에 넣으면, `Gate`가 풀리면서 그 함수에 가려져 있던 진단이 드러난다. 컴파일러는 풀지 못한 이름의 여파를 그 함수 안에서만 숨기므로 범위도 멤버 하나면 된다.

거부하면 편집을 하나도 돌려주지 않는다. 까닭이 필드의 이름뿐이면 `nameTaken`이 참이고, 다른 이름이면 될 수 있다. 다른 멤버나 `@edit`가 없는 필드가 그 이름을 쓰거나, 새 진단이 모두 이름 진단(S0306·S0307·S0310·S0312·S0313 가운데 멤버 이름에 관한 것)일 때다.

### 3.4 프로그램 변화 알림

저장한 뒤 새 필드가 편집기에 보이기까지 컴파일과 적용이 남아 있다. `ShellSparksEditScripts::SetChangeListener`가 그 결과를 알린다.

| `SparksProgramChange` | 뜻 | 기다리는 명령 |
|---|---|---|
| `Applied` | 새 프로그램을 적용했다 | 필드를 다시 찾는다 |
| `Rebuilt` | session을 새로 세웠다 | session부터 다시 얻는다 |
| `CompileFailed` | 컴파일이 실패했다. 앞 프로그램이 남아 있다 | 계속 기다리며 까닭을 보인다 |
| `Refused` | 컴파일했지만 적용하지 못했다. 앞 프로그램이 남아 있다 | 계속 기다리며 까닭을 보인다 |
| `Blocked` | 레벨을 다시 열거나 옛 객체를 닫아야 적용된다 | 계속 기다리며 까닭을 보인다 |
| `Unavailable` | session을 새로 세우다 프로그램을 열지 못했다 | 계속 기다리며 까닭을 보인다 |

- 셸 Tick 끝에 많아야 한 번 부른다. 한 Tick에 여러 일이 있었으면 마지막 것만 알린다. 미뤘던 적용과 그 뒤 컴파일의 실패가 겹치면 `CompileFailed`다.
- 무엇이 바뀌었는지는 알리지 않는다. 적용은 다른 파일의 저장에서도 일어나므로, 받는 쪽은 어느 알림에서나 자기 필드가 생겼는지부터 확인한다.
- `Applied`는 열린 Transaction이 없고 기록부의 교체 구간이 닫힌 뒤에 오므로, 받은 자리에서 Transaction을 열 수 있다. 다른 알림은 사용자가 끄는 중에도 올 수 있다.
- 열린 Transaction이 있으면 적용이 미뤄지고 알림도 함께 미뤄진다.
- 취소한 컴파일은 알리지 않는다. 변경 표시가 남아 다시 컴파일한다.
- 레벨이 닫히면 기다리던 지정은 대상이 없다. 받는 쪽이 레벨을 닫을 때 끝낸다.
- listener는 하나다. 셸이 닫히기 시작하면 부르지 않는다.

## 4. VS Code 확장

`src/levelScript.ts`의 `LevelScriptUriHandler`가 주소를 받는다.

```
vscode://rocks.sparks/levelScript/addReference?<percent-encoding한 JSON 객체>
```

- query는 요청의 매개변수와 같은 JSON 객체 하나다. `uri` 값 안의 `%3A` 같은 글자는 JSON을 감쌀 때 한 번 더 encoding한다. VS Code는 query를 한 번만 푼다.
- 확장이 꺼져 있으면 VS Code가 켠다(`onUri`).
- 요청은 하나씩 처리한다. 앞 편집이 적용된 원문에 다음 편집을 계산한다.
- 문서 버전이 답의 `version`과 다르면 적용하지 않고 다시 하라고 알린다.
- 저장하지 않은 변경이 있던 파일은 편집만 하고 저장하지 않는다. 사용자가 끝내지 않은 내용을 컴파일하지 않기 위해서이고, 저장해야 Strata에 반영된다고 알린다.

어느 프로그램이나 웹 페이지도 이 주소를 열 수 있다. 확장은 신뢰한 작업 공간 안의 `.spark` 파일만 고치고(`..`는 푼 뒤에 본다), 넣을 글자는 서버가 검사한다(3.3절). VS Code의 알림은 `[글자](command:…)`를 링크로 그리므로, 알림에 보일 글자는 링크가 되지 않게 끊는다.

VS Code 창이 여럿이면 주소는 마지막으로 쓴 창이 받는다. 그 창이 연 폴더에 파일이 없으면 오류를 알리고 아무것도 바꾸지 않는다. 알맞은 창을 앞으로 가져오는 일은 LevelScript LS4e가 실제 VS Code에서 확인한다.

## 5. 시험

- `SparksLevelScriptEdit_*`: 넣는 자리, import, 이미 있는 필드와 handler, 필드와 handler를 함께 넣기, 원래 있던 진단 유지, 거부, 식별자가 아닌 글자, 언어 서버의 요청과 답, 할당 실패 전수.
- `ShellSparksEditScripts_NotifiesProgramChanges`: 알림 여섯 가지, 열린 Transaction 동안의 미룸, 취소한 컴파일, 받은 자리에서 Transaction 열기, 종료 중 침묵.
- `SparksVSCodeTests`: 확장 manifest의 `onUri`. 확장이 실제 VS Code에서 주소를 받는 것은 LS4e에서 본다.
