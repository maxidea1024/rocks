## 24. CVR8 상세 — 치트 집합·객체 콘솔

14.3·14.4절의 기본형을 구현 단위로 푼다(개정 23). 함수 리플렉션([FunctionReflection](../FunctionReflection.ko.md) FR1)과 CVR6 명령 경로 위에 얹는다. UE 대응은 `UCheatManager`·`UCheatManagerExtension`(`Engine/Classes/GameFramework/CheatManager.h`)과 콘솔 `obj list`·`get`·`set`이다.

### 24.1 단계

| 단계 | 내용 | 모듈 |
|---|---|---|
| CVR8a | 함수 지정자 `Cheat`·`Authority`·`Help`(24.2), Config 동적 명령 처리기(24.3) | MetaCompiler·MetaSchema·ObjectRuntime·Config |
| CVR8b | `CheatSet`·`CheatSystem`, 치트 명령 등록·인자 읽기·실행(24.4) | World |
| CVR8c | 객체 콘솔 `obj.list`·`obj.get`·`obj.set`(24.5) | World |

단계마다 리뷰어 한 명이 본다. 출시 규칙(24.6)과 시험(24.7)은 각 단계가 자기 몫을 한다.

### 24.2 함수 지정자와 schema(CVR8a)

- `ROCKS_FUNCTION(Cheat, Help = "…")`: 치트 함수다. `Help`는 필수다(`cvar::Command`의 `Help`와 같다 — 콘솔 `?`·`cvar.find`가 보인다). `Authority`는 서버 권한 치트다(`Cheat`와 함께만 — 24.4 실행 규칙). `Name = "…"`은 지금처럼 도구 이름이고 콘솔 이름의 바탕이 된다.
- `FunctionFlags`: `Cheat = 1 << 11`, `Authority = 1 << 12`(`KnownFunctionFlags = (1 << 13) - 1`). 등록 검사(TypeRegistry): `Authority`는 `Cheat`와 함께만, `Cheat`는 `Static`·`EditorOnly`와 함께 쓸 수 없다(InvalidArgument).
- `FunctionSchema::help`(`Span<const char>` — 치트 함수의 도움말): 치트가 아닌 함수는 비어 있어야 한다(InvalidArgument). FD12대로 편집 메타 블록이 아니라 실행 schema에 둔다(에디터 데이터가 없는 개발 게임 빌드의 콘솔이 쓴다). 길이는 `cvar::MaxVarHelpBytes` 이하다. FR2가 일반 함수의 `Help`를 받게 되면 그것은 편집 메타 블록으로 가고, 이 칸은 치트 전용으로 남는다.
- 생성 코드: 치트 함수의 help literal은 `#if ROCKS_BUILD_RELEASE` 아래에서 빈 값이다(출시 실행 파일에 도움말이 남지 않는다 — 24.6).
- 메타 컴파일러 검사(메시지 영어):
  - **RMC2707**(치트 함수 규칙): 소유 클래스가 `rocks::CheatSet` 파생이 아님, `static`, `EditorOnly`, Sparks 노출·재정의·계산 속성·`Notify`·`Pure`와 함께 씀, 반환이 `void`·`Result<void>`가 아님, `Help` 없음·`MaxVarHelpBytes` 초과, 콘솔 이름(`cheat.` + 소문자 밑줄 이름)이 콘솔 이름 문법에 맞지 않음, 콘솔에서 읽을 수 없는 매개변수 형식(아래).
  - **RMC2708**(지정자 짝): `Authority` 또는 `Help`를 `Cheat` 없이 씀.
  - 매개변수 형식: `bool`, 정수 8종, `float`·`double`, `String`·`StringView`, `Name`, `Text`, `Guid`, `AssetId`, ROCKS_ENUM enum, `ClassRef<T>`, 강한 참조가 없는 ROCKS_STRUCT·Binds 미러(`const&`). 컨테이너·`Optional`·객체 참조(`ObjectHandle`·`WeakObjectRef`·`SoftObjectRef`)는 RMC2707이다(콘솔 표기를 정하지 않았다 — 요구 시 더한다).
- descriptor schema 22: 함수 flags에 `Cheat`·`Authority`, 함수 항목에 `help`(치트가 아니면 ""). reader는 등록 검사와 같은 조합을 거부한다(RMC1000).
- 콘솔 이름 변환 `CheatConsoleName(toolName)`(MetaCompiler와 World가 같은 규칙 — 양쪽 시험이 같은 표를 쓴다): `cheat.` + 도구 이름의 소문자 밑줄 형태. 대문자 앞에 `_`를 넣되, 앞 글자가 소문자·숫자이거나, 앞 글자가 대문자이고 뒤 글자가 소문자일 때만 넣는다(`God` → `cheat.god`, `GiveItem` → `cheat.give_item`, `SpawnAI` → `cheat.spawn_ai`, `AIDebug` → `cheat.ai_debug`, `Teleport2D` → `cheat.teleport2_d`). 이미 있는 `_`는 그대로 둔다.

### 24.3 Config 동적 명령 처리기(CVR8a)

치트 명령은 실행 중 schema에서 만들고(24.8 CV8-D1), 같은 이름을 World 여럿이 쓴다(에디터 World 위의 Tryout World). 그래서 이름이 실행 중에 정해지는 명령과, 그 명령을 처리하는 대상의 쌓기를 Config에 더한다.

```cpp
// Config/ConfigContext.h
using DynamicCommandFunction = Result<void> (*)(cvar::CommandContext& context,
                                                StringView arguments) noexcept;

struct DynamicCommandDefinition {
    StringView name;      // 콘솔 이름(영역 표 안)
    StringView help;      // 필수
    StringView category;
    StringView usage;     // `?`가 보이는 매개변수 표기(`<enable: bool>` — 비어도 된다)
    uint32 flags = 0;     // cvar::VarFlags::Cheat만
    DynamicCommandFunction invoke = nullptr;
};

template <class T> Result<void> AddCommandHandler(const DynamicCommandDefinition&, T& target) noexcept;
template <class T> Result<void> RemoveCommandHandler(StringView name, T& target) noexcept;
bool UsesReleaseRules() const noexcept;   // ConfigContextOptions::releaseRules
```

- **처음 더하기**는 명령을 등록한다(문맥이 정의를 복사한다). 이름·도움말·텍스트 규칙은 `cvar::Command`와 같다(콘솔 이름 문법·영역 표·빈 help·길이·UTF-8 — InvalidArgument). 같은 이름이 변수·설정 필드·핸들 명령이면 AlreadyExists다.
- **같은 이름 다시 더하기**는 정의(help·category·usage·flags·invoke)가 같아야 한다(다르면 AlreadyExists). 대상을 처리기 목록 끝에 넣는다. 같은 대상이 이미 있으면 AlreadyExists다.
- **실행 대상**은 목록의 마지막 대상이다(`CommandContext::Target<T>()` — 타입 확인은 `BindCommand`와 같다). `CommandContext::Command()`가 실행 중인 명령 이름을 준다(대상 하나가 여러 명령을 처리한다).
- **빼기**는 그 대상을 목록 어디서든 뺀다(없으면 NotFound). 목록이 비어도 명령은 남는다(이름 공간·`?`·자동완성). 처리기 없는 명령의 입력은 넣을 때 `<이름> has no handler`로 거부하고(Rejected), 실행 때 다시 보아 그 사이에 빠졌으면 같은 줄을 쓴다. 명령 자리를 지우지 않으므로 대기 중인 명령 번호가 무효가 되지 않는다.
- 인자는 줄의 나머지(앞뒤 공백을 뗀 텍스트) 하나다. 넣을 때 인자를 검사하지 않는다(처리기가 읽는다 — 24.4).
- 권한: `Cheat` 명령은 핸들 명령과 같이 치트 허용 상태(13.1절)를 넣을 때·실행 때 본다. 출시 규칙(`UsesReleaseRules()`)에서 `Cheat` 명령 더하기는 Unsupported다.
- 수명: 처리기가 남은 채 문맥을 없애면 Fatal이다(`BindCommand`의 묶인 대상과 같은 규칙). 게임 lane 전용이다(다른 스레드 WrongThread).
- `?`는 `<이름> (command <usage>)`와 도움말을 쓴다.

### 24.4 `CheatSet`·`CheatSystem`(CVR8b)

- `World/CheatSet.h`: `ROCKS_CLASS(Abstract) class CheatSet : public Object`. `GetWorld()`(인스턴스를 만든 World), `Print(StringView)`(실행 중인 치트 명령의 출력 sink에 쓴다 — 명령 밖에서는 무동작). 게임 모듈은 파생 클래스를 리플렉션 등록만 한다(UE `UCheatManagerExtension`처럼 모듈별로 나뉜다).
- `World/CheatSystem.h`: WorldSubsystem. 생성 판정은 게임 World이고 출시 빌드가 아닐 때다. World 모듈 `Startup`이 World Subsystem catalog에 올린다.
  - `Initialize`: 설정 문맥이 없거나 출시 규칙이면 아무것도 하지 않는다. 등록된 타입 목록(`ListTypeVersions` — TypeId 순서)에서 `CheatSet` 파생이고 `Abstract`가 아닌 클래스마다 인스턴스를 하나 만들어(`Objects().NewObject` — World 장부 밖 객체, `RootRef`를 쥔다) 그 클래스 사슬의 `Cheat` 함수를 모은다.
  - 함수마다 콘솔 이름 `CheatConsoleName(toolName)`으로 `AddCommandHandler(definition, *this)`를 부른다. usage는 매개변수 schema에서 `<이름: 형식>`(형식은 도구 이름 — `bool`·`int32`·`Name`·enum·struct 도구 이름·`ClassRef<도구 이름>`)이다. 같은 World 안에서 이름이 겹치면(다른 클래스의 같은 이름) 앞 것만 두고 Warning 로그를 남긴다. 다른 등록과 겹쳐 AlreadyExists면 그 함수를 Warning으로 건너뛴다. 할당 실패는 Initialize 실패다.
  - `Deinitialize`: 더한 처리기를 모두 빼고 `RootRef`를 놓는다.
- **실행**(Sync 5단계, 게임 lane): 명령 이름으로 항목을 찾는다.
  1. 치트 허용 상태를 World 범위로 다시 본다(`CheatsEnabled.Get(world.CVarScope())` — Global AND 범위 사슬, 13.1절). 꺼져 있으면 `<이름> is a cheat and cheats are disabled` 줄을 쓴다.
  2. `Authority`이고 네트워크 역할이 `Client`면 `<이름> needs server authority` 줄을 쓴다(네트워크 단계가 서버로 보내는 경로를 더한다).
  3. 인자를 읽는다(CV8-D3). 수가 맞지 않거나 값이 틀리면 `<이름> <사유>`와 usage 줄을 쓴다.
  4. `FunctionCall`로 인스턴스에 부른다(대상 handle — FD8 Registry 오류는 `<이름>: cheat failed (<오류>)` 줄과 Warning 로그). 함수가 돌려준 실패(`FunctionError()`)도 같은 줄이다.
- 인자 읽기: 매개변수마다 토큰 하나다. 토큰은 공백으로 나누고, `"`로 시작하면 닫는 `"`까지(`\"`·`\\` escape — 공백을 담은 문자열), `(`로 시작하면 짝이 맞는 `)`까지(공백 포함)다. 마지막 매개변수가 `String`·`StringView`면 줄의 나머지를 그대로 받는다(`cvar::Command`의 나머지 규칙과 같다). 단일 값은 ReflectionText 단일 값 표기(`ParseTextScalar` — enum은 이름 또는 수, `ClassRef`는 도구 이름)로 읽어 `SetArgument`로 넣는다. struct는 `(멤버 경로=값,…)`(빈 괄호 `()`는 기본값)를 최상위 `,`로 나눈 대입 묶음으로 `StructArgument` 칸에 적용한다(`AssignmentTarget::Value`, struct 검증 hook 켬 — CV3). 따옴표로 묶은 struct 멤버 값 안의 `,`는 나누지 않는다.

### 24.5 객체 콘솔(CVR8c)

`CheatSystem`이 같은 처리기 쌓기로 명령 셋을 더한다(그래서 대상 World 규칙이 치트와 같다).

| 명령 | 치트 | 동작 |
|---|---|---|
| `obj.list <클래스>` | 아님 | 그 World registry에서 클래스(도구 이름, 파생 포함)의 살아 있는 객체를 slot 순서로 한 줄씩 쓴다: `#<slot>:<generation> <클래스 도구 이름> <객체 경로>`(이름 없으면 경로 자리는 `-`). 1000줄을 넘으면 `... <n> more`로 끝낸다 |
| `obj.get <객체> <경로>` | 아님 | 경로가 가리키는 값과 그 아래 값을 ReflectionText 줄 형식(`<경로>=<값>`)으로 쓴다 |
| `obj.set <객체> <경로> <값>` | 예 | 대입 하나를 대입 묶음으로 준비·게시한다(`AssignmentTarget::Live`, struct 검증 hook 켬). 진단은 줄마다 쓴다. 성공하면 `<경로>=<새 값>` 한 줄 |

- 객체 지정(CV8-D4): `#<slot>:<generation>`(`obj.list`가 보인 id — 그 World registry의 handle) 또는 이름 경로 `A.B.C`(첫 마디는 Outer 없는 최상위 이름 — `FindChild(null, A)` 뒤 `FindObject`). 없거나 사라진 객체는 `<명령> <객체> not found`.
- `obj.set`은 치트라 24.4의 1단계(World 범위 치트 판정)를 똑같이 거친다. 실행 자체가 Sync 5단계이므로 값은 그 Sync에 바뀐다(14.4절의 "다음 Sync에 적용").
- ReadOnly·편집 불가 필드, 강한 참조 쓰기 규칙은 대입 묶음 규칙 그대로다(콘솔이 따로 풀지 않는다).

### 24.6 출시 규칙

- 출시 빌드: `CheatSystem`이 만들어지지 않으므로 `CheatSet` 인스턴스·치트 명령·객체 콘솔이 없다. 치트 함수의 help literal은 생성 코드가 비운다. 함수 schema 자체(이름·매개변수)는 다른 리플렉션 함수처럼 남는다(CV8-D5). 출시 빌드에는 콘솔 입력도 없다(15절).
- 개발 빌드의 출시 규칙 시험(`ConfigContextOptions::releaseRules`): `CheatSystem::Initialize`가 아무것도 더하지 않고, `Cheat` 동적 명령 더하기는 Unsupported다.

### 24.7 시험

- C# meta(CVR8a): 지정자 묶음의 descriptor·생성 schema golden(flag 비트·help·`#if ROCKS_BUILD_RELEASE`), RMC2707 사례마다(파생 아님·static·EditorOnly·노출 조합·반환·Help 없음·길이·이름·매개변수 형식 각각), RMC2708 둘, descriptor 왕복과 reader 거부, 콘솔 이름 변환 표.
- C++ TypeRegistry(CVR8a): `Authority` 단독·`Cheat`+`Static`·`Cheat`+`EditorOnly`·치트 아닌 함수의 help 거부.
- Config(CVR8a): 처음 등록·같은 정의 다시 더하기·다른 정의 AlreadyExists·변수/핸들 명령과 이름 겹침(양방향)·같은 대상 두 번·쌓기 순서(마지막이 대상, 가운데 빼기, 마지막 빼기 뒤 앞 대상)·없는 대상 빼기 NotFound·처리기 없는 명령의 넣을 때·실행 때 거부·`Command()`·`?` usage·자동완성·다른 스레드 입구 경유 실행·치트 명령 CheatsDisabled·출시 규칙 Unsupported·다른 스레드 WrongThread·할당 실패 전수.
- World(CVR8b): fixture 치트 집합(추상 기반 + 구체 둘, 매개변수 형식 표 전부, `Result<void>` 실패, `Authority`, 이름 겹침)으로 콘솔 줄 → Sync → 호출 값 확인, World 범위 치트 꺼짐, Client의 `Authority` 거부, 인자 오류 사유(수·형식·따옴표·괄호 짝·struct 검증 hook 거부), Tryout처럼 World 둘의 쌓기와 뒤 World 종료 뒤 앞 World로 돌아감, 종료 뒤 처리기 없음, 설정 문맥 없는 World, 출시 규칙 문맥에서 명령 없음, `Print` 출력.
- World(CVR8c): `obj.list`(파생 포함·순서·이름 없는 객체·클래스 아님·모르는 이름·1000줄 넘김), `obj.get`(단일 값·struct·컨테이너·없는 경로), `obj.set`(성공·ReadOnly 거부·struct 검증 hook 거부·치트 꺼짐·객체 id 사라짐·이름 경로).

### 24.8 결정

| 번호 | 결정(권장안) | 버린 안 | 까닭 |
|---|---|---|---|
| CV8-D1 | 치트 명령 표를 실행 중 함수 schema(`Cheat` flag)에서 만든다 | 메타 컴파일러가 따로 치트 표를 생성(14.3절 초안) | 함수 schema가 이름·매개변수·help를 이미 담는다. 생성 표를 따로 두면 같은 정보가 둘이 되고 모듈 사이 상속(다른 모듈의 `CheatSet` 파생)을 다시 풀어야 한다 |
| CV8-D2 | 동적 명령 + 처리기 쌓기(마지막 대상이 실행) | 명령마다 대상 하나(`BindCommand`) | World가 여럿(에디터 + Tryout)이고 같은 치트 이름을 쓴다. 뒤 World가 끝나면 앞 World로 돌아가야 한다. 플레이어 단계가 오면 플레이어마다 쌓는다 |
| CV8-D3 | 매개변수마다 토큰, 따옴표 문자열, 괄호 struct 대입, 마지막 문자열은 나머지 | 공백으로 나눈 struct 성분(14.1절 초안) | 매개변수 수와 토큰 수가 언제나 1:1이라 오류 사유가 분명하다. 괄호 안은 ReflectionText 대입 묶음이 그대로 읽는다 |
| CV8-D4 | 객체 지정은 `#slot:generation` 또는 최상위 이름 경로 | 객체 id만 | 이름 있는 객체는 사람이 경로로, 이름 없는 Actor는 `obj.list`가 보인 id로 쓴다. 세대가 있어 회수된 자리를 다른 객체로 착각하지 않는다 |
| CV8-D5 | 출시 빌드에서 치트 함수 schema는 남고 help만 비운다 | 치트 함수를 출시 빌드 schema에서 빼기(EditorOnly처럼 두 변형) | 함수 이름은 다른 리플렉션 함수처럼 이미 실행 파일에 있다(C++ 함수 자체가 남는다). 두 변형 비교·ID 명세를 늘리는 비용에 비해 얻는 것이 도움말 문자열뿐이라 help만 뺀다. 실행 경로(인스턴스·명령)는 출시 빌드에 없다 |
| CV8-D6 | `Authority`는 네트워크 단계 전까지 Client 역할에서 거부 | 클라이언트에서도 로컬 실행 | 서버 권한 치트를 클라이언트가 로컬로 바꾸면 상태가 갈린다. 전송은 네트워크 모듈이 붙인다 |
