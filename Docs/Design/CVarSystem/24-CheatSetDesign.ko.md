## 24. CVR8 상세 — 치트 집합·객체 콘솔

14.3·14.4절의 기본형을 구현 단위로 푼다(개정 23 — 선 리뷰 반영 개정 24, CVR8a 리뷰 반영 개정 25, CVR8b 리뷰 반영 개정 26, CVR8c 구현 상세 개정 27, CVR8c 리뷰 반영 개정 28). 함수 리플렉션([FunctionReflection](../FunctionReflection.ko.md) FR1)과 CVR6 명령 경로 위에 얹는다.

UE 대응은 `UCheatManager`·`UCheatManagerExtension`(`Engine/Classes/GameFramework/CheatManager.h`)과 콘솔 `obj list`·`get`·`set`이다. 다른 점:
- UE는 확장을 자동으로 만들지 않고 게임 코드가 `AddCheatManagerExtension`으로 붙인다(`OnCheatManagerCreated`). Rocks는 등록된 `CheatSet` 파생 클래스를 자동으로 만든다(CV8-D7).
- UE `get`·`set`은 클래스를 받아 그 클래스의 모든 인스턴스(`set`은 CDO 포함)에 적용한다. Rocks는 객체 하나를 지정한다.
- UE `obj list`는 크기 통계를 보이는 명령이다. Rocks `obj.list`는 인스턴스 목록이다.

### 24.1 단계

| 단계 | 내용 | 모듈 |
|---|---|---|
| CVR8a | 함수 지정자 `Cheat`·`Authority`·`Help`(24.2), Config 동적 명령 처리기·치트 판정 공개 함수(24.3) | MetaCompiler·MetaSchema·ObjectRuntime·Config |
| CVR8b | `CheatSet`·`CheatSystem`, 치트 명령 등록·인자 읽기·실행(24.4) | World |
| CVR8c | 객체 콘솔 `obj.list`·`obj.get`·`obj.set`(24.5) | World |

단계마다 리뷰어 한 명이 본다. 출시 규칙(24.6)과 시험(24.7)은 각 단계가 자기 몫을 한다.

### 24.2 함수 지정자와 schema(CVR8a)

- `ROCKS_FUNCTION(Cheat, Help = "…")`: 치트 함수다. `Help`는 필수다(`cvar::Command`의 `Help`와 같다 — 콘솔 `?`·`cvar.find`가 보인다). `Authority`는 서버 권한 치트다(`Cheat`와 함께만 — 24.4 실행 규칙). `Name = "…"`은 지금처럼 도구 이름이고 콘솔 이름의 바탕이 된다.
- `FunctionFlags`: `Cheat = 1 << 11`, `Authority = 1 << 12`(`KnownFunctionFlags = (1 << 13) - 1`). 등록 검사(TypeRegistry): `Authority`는 `Cheat`와 함께만, `Cheat`는 `Static`·`EditorOnly`와 함께 쓸 수 없다(InvalidArgument). 빈 help는 등록 검사가 막지 않는다(출시 빌드의 생성 코드가 help를 비운다 — 비어 있지 않은 help는 메타 컴파일러 RMC2707이 강제한다).
- `FunctionSchema::help`(`Span<const char>` — 치트 함수의 도움말, 마지막 칸): 치트가 아닌 함수는 비어 있어야 하고, UTF-8이고 `MaxHelpBytes`(Meta, 1024 — `cvar::MaxVarHelpBytes`와 같은 값) 이하다(InvalidArgument). FD12대로 편집 메타 블록이 아니라 실행 schema에 둔다(에디터 데이터가 없는 개발 게임 빌드의 콘솔이 쓴다). FR2가 일반 함수의 `Help`를 받게 되면 그것은 편집 메타 블록(같은 1024 한도 — `EditorSpecifiers.MaxHelpBytes`, RMC3404)으로 가고, 이 칸은 치트 전용으로 남는다.
- 생성 코드: 치트 함수의 help literal은 `#if ROCKS_BUILD_RELEASE` 아래에서 빈 값이다(출시 실행 파일에 도움말이 남지 않는다 — 24.6).
- 메타 컴파일러 검사(메시지 영어):
  - **RMC2707**(치트 함수 규칙): 소유 클래스가 `rocks::CheatSet` 파생이 아님, `static`, `EditorOnly`, Sparks 노출·재정의·계산 속성·`Notify`·`Pure`와 함께 씀, 반환이 `void`·`Result<void>`가 아님, `Help` 없음·1024 byte 초과·편집 Help와 같은 표시 문자열 규칙 위반(제어 문자는 줄바꿈만 — `EditorSpecifiers.IsDisplayText`, 런타임 동적 명령 텍스트 규칙보다 좁아 CheatSystem 등록에서 거부되지 않는다), 콘솔 이름(`cheat.` + 소문자 밑줄 이름)이 콘솔 이름 문법(`IsConsoleSettingName`, 128 byte 이하)에 맞지 않음, 콘솔 이름이 클래스와 기반 사슬(import 포함)의 다른 치트와 겹침(`GiveItem`·`Give_Item` — 런타임의 "앞 것만"은 모듈 사이 뒤늦은 겹침만 남는다), 콘솔에서 읽을 수 없는 매개변수 형식(아래).
  - **RMC2708**(지정자 짝): `Authority` 또는 `Help`를 `Cheat` 없이 씀.
  - 매개변수 형식: `bool`, 정수 8종, `float`·`double`, `String`·`StringView`, `Name`, `Text`, `Guid`, `AssetId`, ROCKS_ENUM enum, `ClassRef<T>`, 강한 참조·참조 배열이 없는 ROCKS_STRUCT·Binds 미러(값 또는 `const&` — 호출 frame이 사본을 담으므로 둘은 같다. 참조를 담은 struct는 struct 형질을 계산한 뒤 RMC2707로 거부한다 — 일반 함수의 RMC2704 static_assert보다 먼저). 컨테이너·`Optional`·객체 참조(`ObjectHandle`·`WeakObjectRef`·`SoftObjectRef`)는 RMC2707이다(콘솔 표기를 정하지 않았다 — 요구 시 더한다). 수 상한은 `MaxFunctionParameters`(16)다(`cvar::MaxCommandArguments` 8은 핸들 명령만이다).
- descriptor schema 22: 함수 flags에 `Cheat`·`Authority`, 함수 항목에 `help`(치트가 아니면 ""). reader는 등록 검사와 같은 조합을 거부한다(RMC1000).
- 콘솔 이름 변환 `CheatConsoleName(toolName)`(MetaCompiler `CheatRules.ConsoleName`과 World가 같은 규칙 — 양쪽 시험이 같은 테이블을 쓴다): `cheat.` + 도구 이름의 소문자 밑줄 형태. 대문자 앞에 `_`를 넣되, 앞 글자가 소문자·숫자이거나, 앞 글자가 대문자이고 뒤 글자가 소문자일 때만 넣는다(`God` → `cheat.god`, `GiveItem` → `cheat.give_item`, `SpawnAI` → `cheat.spawn_ai`, `AIDebug` → `cheat.ai_debug`, `Teleport2D` → `cheat.teleport2_d`). 이미 있는 `_`는 그대로 둔다.

### 24.3 Config 동적 명령 처리기(CVR8a)

치트 명령은 실행 중 schema에서 만들고(CV8-D1), 같은 이름을 게임 World 여럿이 쓸 수 있다(한 프로세스의 Tryout 서버·클라이언트 World, 겹친 Tryout 세션 — CV8-D2). 그래서 이름이 실행 중에 정해지는 명령과, 그 명령을 처리하는 대상의 쌓기를 Config에 더한다.

```cpp
// Config/ConfigContext.h
using DynamicCommandFunction = Result<void> (*)(cvar::CommandContext& context,
                                                StringView arguments) noexcept;

struct DynamicCommandDefinition {
    StringView name;      // 콘솔 이름(영역 테이블 안)
    StringView help;      // 필수
    StringView category;
    StringView usage;     // `?`가 보이는 매개변수 표기(`<enable: bool>` — 비어도 된다)
    uint32 flags = 0;     // cvar::VarFlags::Cheat만
    DynamicCommandFunction invoke = nullptr;
};

template <class T> Result<void> AddCommandHandler(const DynamicCommandDefinition&, T& target) noexcept;
template <class T> Result<void> RemoveCommandHandler(StringView name, T& target) noexcept;
bool UsesReleaseRules() const noexcept;                       // 새 공개 — ConfigContextOptions::releaseRules
bool CheatsAllowed(cvar::CVarScopeId scope) const noexcept;   // 새 공개 — 13.1절 판정

// Config/CVarCommand.h — CommandContext에 새 공개 접근자
StringView Command() const noexcept;                          // 실행 중인 명령 이름
ObjectHandle Caller() const noexcept;                         // 줄을 낸 플레이어(ConsoleSink::Caller), 로컬이면 null

// Config/ConfigContext.h — 이름이 치트로 등록된 변수나 명령인지
bool HasCheatFlag(StringView name) const noexcept;
```

- **처음 더하기**는 명령을 등록한다(문맥이 정의를 복사한다). 이름·도움말·텍스트 규칙은 `cvar::Command`와 같다(콘솔 이름 문법·영역 테이블·빈 help·길이·UTF-8, 모르는 flag, invoke 없음 — InvalidArgument). 같은 이름이 변수·설정 필드·핸들 명령이면 AlreadyExists다. 등록은 이름 공간을 바꾸므로 정적 등록과 같이 그 자리에서 snapshot을 게시한다(VD17 — 그래서 바로 다른 스레드 입구·자동완성에 보인다).
- **같은 이름 다시 더하기**는 정의(help·category·usage·flags·invoke)가 같아야 한다(다르면 AlreadyExists). 대상을 처리기 목록 끝에 넣는다. 같은 대상이 이미 있으면 AlreadyExists다. 처리기만 더하고 빼는 것은 이름 공간을 바꾸지 않으므로 게시하지 않는다.
- **실행 대상**은 목록의 마지막 대상이다(`CommandContext::Target<T>()` — 타입 확인은 `BindCommand`와 같다). `CommandContext::Command()`가 실행 중인 명령 이름을 준다(대상 하나가 여러 명령을 처리한다).
- **빼기**는 그 대상을 목록 어디서든 뺀다(없으면 NotFound). 목록이 비어도 명령은 남는다(이름 공간·`?`·자동완성). 명령 자리를 지우지 않으므로 대기 중인 명령 번호(`PendingCommand::command`)가 무효가 되지 않는다.
- **처리기 없음**: 게임 lane 입력은 넣을 때 `<이름> has no handler`로 거부한다(Rejected). 실행 때도 다시 보아 그 사이에 빠졌으면 같은 줄을 쓴다. 다른 스레드 입구(snapshot 이름 색인)는 처리기 유무를 모르므로 실행 때만 걸린다.
- **인자**는 줄의 나머지(앞뒤 공백을 뗀 텍스트) 하나다. 넣을 때 인자를 검사하지 않는다(처리기가 읽는다 — 24.4).
- **권한**: `Cheat` 명령은 핸들 명령과 같이 치트 허용 상태(13.1절)를 넣을 때·실행 때 본다(같은 문구·진단 코드 `CheatsDisabled`). 출시 규칙(`UsesReleaseRules()`)에서 `Cheat` 명령 더하기는 Unsupported다(`RegisterDynamic`과 같다).
- **`CheatsAllowed(scope)`**: 13.1절 판정(Global 실효값 AND 범위 사슬에서 처음 만난 `cheat.enabled` 범위 값)을 마지막 게시 snapshot으로 한다(콘솔 쓰기 판정 `SnapshotCheatsAllowed`와 한 구현). `CheatsEnabled.Get(scope)`는 범위 값이 Global을 이기는 읽기 규칙이라 판정에 쓰지 않는다. Global 범위(`{}` — 기본 인자 없이 넘긴다)면 Global 값이다. 초기화 전 문맥은 true다(`cheat.enabled`가 아직 없다 — 치트 판정은 초기화 뒤에만 의미가 있다). 게임 lane 전용(다른 스레드 Fatal — 읽기 전제 위반).
- **수명·스레드**: 처리기가 남은 채 문맥을 없애면 Fatal이다(`BindCommand`의 묶인 대상과 같은 규칙). 더하기·빼기는 게임 lane 전용이고 다른 스레드면 Fatal이다(`BindCommand`와 같다 — 대상의 파괴도 게임 lane에서 한다).
- **재진입**: 처리기는 실행 중에 문맥을 다시 불러도 된다. 자기 처리기를 빼면 그 실행은 끝까지 가고(실행은 invoke 뒤 처리기를 다시 읽지 않는다), 같은 Sync에 남은 같은 명령 줄은 `has no handler`다. 새 동적 명령을 더하면 Sync 5단계 도중 바로 게시된다(남은 대기 명령은 번호로 찾으므로 그대로 실행된다).
- **상태 모양**: `ConsoleCommandState`에 `UniquePtr<DynamicCommandState> dynamic`을 둔다. 동적 상태는 문맥이 소유한 정의 사본(`CommandDefinition` — `VarDefinition` 헤더의 name·help·category·flags가 상태의 문자열을 가리키고 `argumentCount` 0·`invoke` null), usage 문자열, 처리기 목록(대상·타입 마커 쌍), `DynamicCommandFunction`을 가진다. `definition`은 그 사본을 가리킨다. 명령을 쓰는 곳별 동작:

| 쓰는 곳 | 핸들 명령 | 동적 명령 |
|---|---|---|
| `ShowCommand`(`?`) | 매개변수 형식 | usage |
| `ParseArguments`(넣을 때·실행 때) | 형식 검사 | 건너뜀(나머지 텍스트) |
| `RunFind`·`BuildConsoleNameIndex`·자동완성 | 정의의 이름·help·flags | 같음(사본) |
| `RunPendingCommand` | `invoke(context, 값들)`, 대상은 `target` | 처리기 목록 끝이 대상, `invoke(context, 텍스트)` |
| `BindCommand` | 대상 묶기 | NotFound(동적 명령은 처리기로만 묶는다) |

### 24.4 `CheatSet`·`CheatSystem`(CVR8b)

- `World/CheatSet.h`: `ROCKS_CLASS(Abstract) class CheatSet : public Object`. `GetWorld()`(인스턴스를 만든 World), `Print(StringView)`(실행 중인 치트 명령의 출력 sink에 쓴다 — 명령 밖에서는 무동작). 게임 모듈은 파생 클래스를 리플렉션 등록만 한다.
- `World/CheatSystem.h`: WorldSubsystem. 생성 판정은 게임 World(Game·Tryout — `WorldSubsystemGameOnly`)이고 출시 빌드가 아닐 때다. World 모듈 `Startup`이 World Subsystem catalog에 올린다.
  - `Initialize`: 설정 문맥이 없거나 출시 규칙이면 아무것도 하지 않는다. 그때 등록된 타입 목록(`ListTypeVersions` — TypeId 순서, retired revision 제외)을 본다. World를 만든 뒤 로드된 모듈의 `CheatSet`은 그 World에 들어오지 않는다(다음 World부터).
  - 인스턴스(CV8-D7): `CheatSet` 파생이고 `Abstract`가 아니며 **다른 구체 `CheatSet` 클래스의 기반이 아닌** 클래스(가장 파생된 구체 클래스)마다 하나를 만든다(`Objects().NewObject` — World 장부 밖 객체, `RootRef`를 쥔다).
  - 명령: 인스턴스마다 클래스 사슬(자기 → 기반)의 `Cheat` 함수를 모은다. 같은 함수(FunctionId)는 한 번만 등록하고 TypeId 순서로 처음 만난 인스턴스에 단다(추상 기반의 치트를 구체 둘이 물려받아도 겹침이 아니다 — 가상 함수면 `invoke`가 그 인스턴스의 재정의를 부른다). 콘솔 이름 `CheatConsoleName(toolName)`으로 `AddCommandHandler(definition, *this)`를 부른다. 서로 다른 함수의 콘솔 이름이 겹치면 앞 것만 두고 Warning 로그를 남긴다. 다른 등록과 겹쳐 AlreadyExists면 그 함수를 Warning으로 건너뛴다. 할당 실패는 Initialize 실패다.
  - usage는 매개변수 schema에서 `<이름: 형식>`이다(형식은 도구 이름 — `bool`·`int32`·`String`·`Name`·`Text`·enum·struct 도구 이름·`ClassRef<기반 도구 이름>`).
  - `Deinitialize`: 더한 처리기를 모두 빼고 `RootRef`를 놓는다. World 생성 되돌림도 초기화한 Subsystem의 `Deinitialize`를 부른다. 소멸자의 정리는 그 밖의 경로를 위한 안전망이다(설정 문맥은 World보다 오래 산다).
- **대상 World**(CV8-D2): 게임 World가 여럿이면 마지막에 처리기를 더한 World(나중에 만든 World)가 실행한다. 그 World가 끝나면 앞 World로 돌아간다. 플레이어 단계·네트워크 단계가 대상 규칙(초점 플레이어, 권한 World)을 다시 정한다.
- **실행**(Sync 5단계, 게임 lane): `CommandContext::Command()`로 항목을 찾는다.
  1. `CheatsAllowed(world.CVarScope())`가 false면 핸들 명령과 같은 문구(`<이름> is a cheat and cheats are disabled (cheat.enabled is false)`)를 쓴다. Sync 5단계의 판정 snapshot은 그 Sync가 게시한 것이다.
  2. `Authority`이고 문맥의 네트워크 역할(`ConfigContext::GetNetworkRole` — 13.2절)이 `Client`면 줄을 그대로 `CheatForwarder`(`CheatSystem::SetForwarder` — 넷 모듈이 접속하는 동안 건다)에 넘기고 그 답을 쓴다. 건 것이 없으면 `<이름> needs server authority`를 쓴다(CV8-D6). 인자는 서버가 읽는다. 서버의 권한 확인과 답은 게임 네트워킹 8.18절이다. 서버에서 도는 치트는 `CheatSet::Caller()`로 누가 불렀는지 안다. 로컬 콘솔의 것은 null이고 로컬 플레이어를 뜻한다.
  3. 인자를 읽는다(아래). 실패하면 사유 줄과 `usage: <이름> <usage>` 줄을 쓴다(usage가 비면 `usage: <이름>`).
     - 수·토큰 문제: `<이름> <사유>`(`has too few arguments`·`has an unclosed quote` 등).
     - 값 문제: `<이름> <매개변수>: <사유>`. struct 대입 진단은 `<이름> <매개변수>.<경로>: <사유>`다(매개변수 자체의 진단이면 경로 없이).
  4. `FunctionCall`로 인스턴스에 부른다(FD8 Registry 오류는 `<이름>: cheat failed (<오류>)` 줄과 Warning 로그). 함수가 돌려준 실패(`FunctionError()`)도 같은 줄이다.
- **실행 계약**: 치트는 자기 World를 동기적으로 끝내면 안 된다(UE travel처럼 다음 프레임 요청으로 한다). 실행 중 `Deinitialize`가 오면 해제된 명령·World를 쓰게 되므로 `Release`가 Fatal로 막는다(`CheatSystem released while a cheat command is running`).
- **인자 문법**(CV8-D3): 매개변수마다 토큰 하나다.
  - 토큰은 공백으로 나눈다. `"`로 시작하면 닫는 `"`까지다(`\"`·`\\` escape — 공백을 담은 문자열). `(`로 시작하면 짝이 맞는 `)`까지다(공백 포함, 안쪽 괄호 중첩과 따옴표 안의 `(`·`)`·`,`는 건너뛴다).
  - 마지막 매개변수가 `String`·`StringView`면 줄의 나머지를 그대로 받는다(`cvar::Command`의 나머지 규칙과 같다 — 따옴표를 풀지 않는다).
  - 단일 값은 ReflectionText 단일 값 표기(`ParseTextScalar`)로 읽어 `SetArgument`로 넣는다: enum은 이름 또는 수, `ClassRef`는 클래스 도구 이름, `Name`은 NFC 이름, `Text`는 Invariant 원문(B9l), `Guid`·`AssetId`는 ReflectionText 표기, 따옴표 토큰은 escape를 푼 뒤 읽는다.
  - struct는 `(멤버 경로=값,…)`이다(빈 괄호 `()`는 기본값). 최상위 `,`로 나눈 대입 묶음을 `StructArgument` 칸에 적용한다(`AssignmentTarget::Value`, struct 검증 hook 켬 — CV3). 안쪽 struct는 경로(`pos.x=1`)나 중첩 괄호 값으로 쓴다. 괄호 중첩은 리플렉션 struct 깊이 상한(`MaxStructDepth` 16 — 최상위 struct가 1)까지다(넘으면 `nests structs too deeply`).
  - struct 멤버 값이 따옴표로 시작하면 따옴표를 풀어(`\"`·`\\` escape) 그대로 넘긴다. 쉼표·괄호·공백을 담은 `String` 멤버는 따옴표로 쓴다(`(label="a, (b)")`). 따옴표 없이 `(`로 시작해 `)`로 끝나는 값은 중첩 struct로 편다.

### 24.5 객체 콘솔(CVR8c)

`CheatSystem`이 같은 처리기 쌓기로 명령 셋을 더한다(그래서 대상 World 규칙이 치트와 같다).

| 명령 | 치트 | 동작 |
|---|---|---|
| `obj.list <클래스>` | 아님 | 그 World registry에서 클래스(도구 이름, 파생 포함)의 살아 있는 객체를 slot 순서로 한 줄씩 쓴다: `#<slot>:<generation> <클래스 도구 이름> <이름 지정 또는 ->`. `ObjectConsoleMaxLines`(1000, `World/CheatSystem.h`)줄을 넘으면 `... <n> more`로 끝낸다. 목록을 얻지 못하면(생성 트랜잭션 중 Busy 등) `obj.list failed (<오류>)` |
| `obj.get <객체> <경로>` | 아님 | 경로가 가리키는 값과 그 아래 값을 ReflectionText 줄 형식(`<경로>=<값>`)으로 쓴다 |
| `obj.set <객체> <경로> <값>` | 예 | 대입 하나를 대입 묶음으로 준비·게시한다(`AssignmentTarget::Live`, struct 검증 hook 켬). 진단은 줄마다 쓴다. 성공하면 `obj.get`과 같은 규칙으로 그 경로의 줄(아래 `obj.set` 결과) |

- **객체 지정**(CV8-D4) — `obj.list` 출력과 그대로 왕복한다:
  - `#<slot>:<generation>`: 그 World registry의 handle(언제나 출력된다).
  - `<outermost 이름>`: Outer 없는 이름 있는 객체 자신(`FindChild(null, 이름)`).
  - `<outermost 이름>:<경로>`: `FindObject(outermost, 경로)`다(경로는 `GetObjectPath` 형식 — outermost에 대표 자식이 있으면 그 아래에서 시작하고, 빈 경로는 대표 자식이다).
  - outermost에 이름이 없는 객체는 이름으로 지정할 수 없다(`obj.list`는 `-`를 쓴다 — id로 쓴다).
  - 없거나 사라진 객체는 `<명령> <객체> not found`.
- **명령 정의**: 셋 다 category `object`이고 usage는 `<class>`·`<object> <path>`·`<object> <path> <value>`다. `obj.set`만 `VarFlags::Cheat`다. 설정 문맥이 없거나 출시 규칙이면 더하지 않는다(치트 명령과 같다). 구현은 `World/Private/CheatSystemObjects.cpp`다(`CheatSystem`의 기능별 파일).
- **인자**: 공백으로 나눈다. 수가 모자라거나(`<명령> has too few arguments`) 남으면(`obj.list`·`obj.get` — `<명령> has too many arguments`) 사유 줄과 `usage: <명령> <usage>` 줄을 쓴다. `obj.set`의 값은 경로 뒤 줄의 나머지(앞뒤 공백 제거)를 ReflectionText 값 표기 그대로 받는다(따옴표를 풀지 않는다). 경로 낱말에 `[...]`·key 따옴표 밖의 `=`가 있으면 대입이 다른 경로로 나뉘므로 `obj.set <객체> <경로>: path must not contain '='`로 거부한다. 경로 낱말의 `[`·key 따옴표가 닫히지 않으면(뒤에 붙인 `=`를 최상위에서 찾지 못한다) `obj.set <객체> <경로>: path has an unclosed '[' or quote`다.
- **`obj.list` 오류**: 모르는 도구 이름은 `obj.list <클래스> is not a known class`, 클래스가 아닌 타입은 `obj.list <클래스> is not a class`다. 클래스는 `TypeRegistry::AcquireByToolName`(ASCII 대소문자 무시)으로 찾는다. 이름 지정 열은 아래 지정 규칙으로 만든 뒤 그대로 다시 풀어 같은 객체가 나올 때만 쓴다(아니면 `-`).
- **경로 정규화**: 경로 해석은 필드 이름을 ASCII 대소문자 무시로 찾으므로, 줄을 고르기 전에 요청 경로를 그 객체 스키마로 해석해(`ParsePropertyPath` 객체 문맥 판) 정규 텍스트(`FormatPropertyPath` — 도구 이름·정규 key 표기)로 바꾼다. 해석하지 못하면(없는 필드·hook이 필요한 key 등) 입력 그대로 고른다.
- **`obj.get` 출력**: 객체 전체를 `ExportLines`(`TextUse::Report`)로 쓴 줄 중 경로가 요청 경로와 같거나 그 아래(`<경로>.`·`<경로>[`로 시작)인 줄만 쓴다. 비운 Optional 줄(`--unset=<경로>`)도 같은 규칙이다. 그런 줄이 없고 요청 경로가 한 줄로 묶인 컨테이너의 원소면(`values[0]` — 줄 경로 뒤가 `[`로 이어진다) 그 컨테이너 줄(`values=1,2,3`)을 쓴다. 그래도 없으면 `obj.get <객체> has no value at <경로>`다.
- **`obj.set` 결과**: 대입 진단은 줄마다 `obj.set <객체> <진단 경로>: <사유>`다. struct 검증 hook은 게시 때 돌고 같은 진단을 남기므로 게시 실패도 진단이 있으면 진단 줄이다. 진단 없이 실패하면(`Busy` 등) `obj.set failed (<오류>)`다. 성공하면 `obj.get`과 같은 규칙으로 그 경로의 줄을 쓰고, 고를 줄이 없으면 `obj.set <객체> has no value at <경로>`를 쓴다(조용히 끝내지 않는다). 게시 뒤 출력에서 할당이 실패하면 값은 이미 바뀌었고 명령만 `OutOfMemory`로 끝난다.
- **참조 값 텍스트**(콘솔 resolver — `TextReferenceResolver`): 강한·weak 참조는 출력이 `#<slot>:<generation>`이고 입력은 객체 지정 세 형식을 모두 받는다(같은 World registry, 기대 타입의 파생이 아니면 resolver가 거부). 소프트 참조는 `<AssetId>` 또는 `<AssetId>:<객체 경로>`다(로드하지 않는다). AssetId는 36자 소문자 표기 하나뿐이다(`AssetId::TryParse`·Guid 값 텍스트와 같다 — 대문자는 거부). 에셋 논리 경로는 에셋 도구 resolver의 몫이라 콘솔은 쓰지 않는다.
- **객체 접근 문맥**: 치트 함수와 객체 명령 모두 실행 동안 그 World의 `ObjectAccessScope`를 연다(`ObjectAccessScope::Current()`에 기대는 API를 치트 안에서도 쓸 수 있다).
- **실행 계약**: 객체 명령도 치트와 같은 `executing_` 표시 안에서 돌므로 실행 중 World 종료(게시의 변경 알림 hook 등)는 같은 Fatal이다. 표시가 한 자리라 사망 시험은 치트 쪽 하나로 덮는다.
- `obj.set`은 치트라 24.4의 1단계(`CheatsAllowed(world.CVarScope())`)를 똑같이 거친다. 실행 자체가 Sync 5단계이므로 값은 그 Sync에 바뀐다(14.4절의 "다음 Sync에 적용").
- ReadOnly·편집 불가 필드, 강한 참조 쓰기 규칙은 대입 묶음 규칙 그대로다(콘솔이 따로 풀지 않는다). World 장부 밖 객체(`CheatSet` 인스턴스 등)도 registry 객체라 쓸 수 있다. 장부 안 Actor·Component를 바꿔도 World hook은 없다(`World.h` 소유·수명 규약의 Registry 직접 조작과 같은 취지 — 값만 바뀐다).

### 24.6 출시 규칙

- 출시 빌드: `CheatSystem`이 만들어지지 않으므로 `CheatSet` 인스턴스·치트 명령·객체 콘솔이 없다. 치트 함수의 help literal은 생성 코드가 비운다. 함수 schema 자체(이름·매개변수)는 다른 리플렉션 함수처럼 남는다(CV8-D5). 출시 빌드에는 콘솔 입력도 없다(15절).
- 개발 빌드의 출시 규칙 시험(`ConfigContextOptions::releaseRules`): `CheatSystem::Initialize`가 아무것도 만들거나 더하지 않고, `Cheat` 동적 명령 더하기는 Unsupported다.

### 24.7 시험

- **C# meta(CVR8a)**:
  - 지정자 묶음의 descriptor·생성 schema golden(flag 비트·help·`#if ROCKS_BUILD_RELEASE`)과 생성 코드 컴파일.
  - RMC2707 사례마다(파생 아님·static·EditorOnly·노출 조합·반환·Help 없음·길이·제어 문자·이름·콘솔 이름 겹침·매개변수 형식 각각 — 컨테이너·`Optional`·객체 참조 셋·참조 struct), RMC2708 둘. 받는 형식 전부(정수 8종·`float`·`Name`·`Text`·`Guid`·`AssetId`·값 struct)와 1024 byte·줄바꿈 help의 양성 사례, 출시 빌드 가지 컴파일.
  - 모듈 사이: 기반 모듈의 치트 flag·help가 descriptor로 전해짐, reader 거부(Cheat 없는 Authority·치트 아닌 함수의 help·Static·EditorOnly·Pure·Notify 치트·빈·1025 byte·제어 문자 help).
  - 콘솔 이름 변환 테이블.
- **C++ TypeRegistry(CVR8a)**: `Authority` 단독·`Cheat`+`Static`·`Cheat`+`EditorOnly`·치트 아닌 함수의 help·UTF-8 아닌 help·1025 byte help 거부, 1024 byte help 등록과 깊은 복사.
- **Config(CVR8a)**:
  - 처음 등록·같은 정의 다시 더하기·다른 정의 AlreadyExists·변수/핸들 명령과 이름 겹침(양방향)·같은 대상 두 번·정의 규칙 위반 InvalidArgument.
  - 등록 직후 다른 스레드 입구·자동완성에서 보임, 처리기만 바꿀 때 게시 없음.
  - 쌓기 순서(마지막이 대상, 가운데 빼기, 마지막 빼기 뒤 앞 대상), 없는 대상 빼기 NotFound, 동적 명령의 `BindCommand` NotFound.
  - 처리기 없는 명령: 게임 lane은 넣을 때 거부, 넣은 뒤 빠지면 실행 때 거부, 다른 스레드 입구는 실행 때 거부.
  - `Command()`·`?` usage·`cvar.find`, 나머지 텍스트 전달(앞뒤 공백 제거).
  - 치트 명령 CheatsDisabled(같은 문구), 출시 규칙 Unsupported.
  - `CheatsAllowed(scope)`: Global false + 범위 true → false, Global true + 범위 false → false, 범위 값 없음 → Global, Global 범위.
  - 할당 실패 전수.
  - 재진입: 처리기 안에서 자기 빼기(같은 Sync의 다음 줄은 처리기 없음), 새 동적 명령 더하기(Sync 도중 게시·다음 입력부터 실행).
  - 사망 시험(`cvar-death`): 다른 스레드의 더하기·빼기, 다른 스레드의 `CheatsAllowed`, 처리기가 남은 문맥 파괴, 동적 명령 대상을 다른 타입으로 꺼냄.
- **World(CVR8b)**:
  - fixture 치트 집합: 추상 기반(치트 있음) + 구체 둘, 구체 A와 그 구체 파생 A2(A는 인스턴스 없음), 서로 다른 함수의 콘솔 이름 겹침(Warning·앞 것만), 매개변수 형식 테이블 전부, `Result<void>` 실패, `Authority`, `String` 멤버 struct.
  - 콘솔 줄 → Sync → 호출 값 확인, `Print` 출력, struct `String` 멤버의 따옴표 값(쉼표·괄호·escape)과 따옴표 없는 값.
  - 다른 등록과 이름이 겹친 치트는 Warning 로그로 건너뜀(그 이름은 다른 등록이 실행), 치트끼리 겹침 Warning 로그.
  - 편집·미리보기 World에 `CheatSystem` 없음, Tryout World에 있음.
  - 처리기 더하기의 할당 실패 위치마다 World 생성 실패와 남은 처리기 없음.
  - 사망 시험(`cheat-death`): 치트가 자기 World를 끝내면 Fatal.
  - 치트 판정: Global false + World 범위 true → 거부, Global true + World 범위 false → 거부.
  - `Client` 역할의 `Authority` 거부와 넘기기(줄 그대로, 넘기기 실패, 치트가 꺼졌으면 넘기지 않음), `Standalone`·`Server` 실행, 부른 사람(`Caller`)이 다음 줄에 남지 않음.
  - 인자 오류 사유: 수 부족·초과, 형식, 닫히지 않은 따옴표·괄호, 따옴표 안의 `)`·`,`, 중첩 struct, 중첩 깊이 상한(16단 통과·17단 거부), struct 검증 hook 거부, `ClassRef` 기반 아님, 16개 매개변수.
  - World 둘의 쌓기와 뒤 World 종료 뒤 앞 World로 돌아감, 종료 뒤 처리기 없음.
  - 설정 문맥 없는 World, 출시 규칙 문맥에서 명령·인스턴스 없음.
- **World(CVR8c)**:
  - `obj.list`: 파생 포함·slot 순서·이름 없는 객체 `-`·클래스 아님·모르는 이름·`ObjectConsoleMaxLines` 넘김.
  - `obj.list` 출력의 id·이름 지정을 그대로 `obj.get`에 넣어 성공(왕복), 대표 자식이 있는 outermost, outermost 자신.
  - `obj.get`: 단일 값·struct·컨테이너·묶인 컨테이너 원소(`values[0]`)·없는 경로·경로 앞부분만 같은 이름(`spo`).
  - `obj.set`: 성공·ReadOnly 거부·struct 검증 hook 거부·치트 꺼짐(Global·World 범위)·사라진 id·장부 밖 객체(`CheatSet` 인스턴스).
  - 참조 값: weak 필드에 id·이름 지정·`none` 대입과 `#<slot>:<generation>` 출력, 기대 타입의 파생 아님 거부. 소프트 필드에 `<AssetId>`·`<AssetId>:<경로>`·`none` 왕복, 36자 미만·37번째가 `:`가 아님·형식이 틀린 Guid·대문자 Guid 거부.
  - 경로 대소문자 무시(`obj.get ProbeA Health`, `obj.set ProbeA HEALTH 2` → `health=2`), 경로 낱말의 `=` 거부·닫히지 않은 `[` 거부, `obj.set`의 사라진 id(세대+1·세대 0·회수된 id), `obj.list` 생성 트랜잭션 중 `obj.list failed (Busy)`.
  - 세 명령의 인자 수 부족·초과 사유와 usage 줄, World 둘의 쌓기·종료 뒤 처리기 없음.

### 24.8 결정

| 번호 | 결정(권장안) | 버린 안 | 까닭 |
|---|---|---|---|
| CV8-D1 | 치트 명령 테이블을 실행 중 함수 schema(`Cheat` flag)에서 만든다 | 메타 컴파일러가 따로 치트 테이블을 생성(14.3절 초안) | 함수 schema가 이름·매개변수·help를 이미 담는다. 생성 테이블을 따로 두면 같은 정보가 둘이 되고 모듈 사이 상속(다른 모듈의 `CheatSet` 파생)을 다시 풀어야 한다 |
| CV8-D2 | 동적 명령 + 처리기 쌓기(마지막 대상이 실행) | 명령마다 대상 하나(`BindCommand`) | 게임 World가 여럿(Tryout 서버·클라이언트 World, 겹친 Tryout)이고 같은 치트 이름을 쓴다. 뒤 World가 끝나면 앞 World로 돌아가야 한다. 플레이어·네트워크 단계가 대상 규칙을 다시 정한다 |
| CV8-D3 | 매개변수마다 토큰, 따옴표 문자열, 괄호 struct 대입, 마지막 문자열은 나머지 | 공백으로 나눈 struct 성분(14.1절 초안) | 매개변수 수와 토큰 수가 언제나 1:1이라 오류 사유가 분명하다. 괄호 안은 ReflectionText 대입 묶음이 그대로 읽는다 |
| CV8-D4 | 객체 지정은 `#slot:generation`, `<outermost 이름>`, `<outermost 이름>:<경로>` — `obj.list` 출력과 왕복 | 객체 id만 / 최상위부터 점 경로 | 이름 있는 객체는 사람이 경로로, 이름 없는 Actor는 id로 쓴다. 세대가 있어 회수된 자리를 다른 객체로 착각하지 않는다. `GetObjectPath`는 outermost 이름을 넣지 않으므로 구분자로 나눠야 출력과 왕복한다 |
| CV8-D5 | 출시 빌드에서 치트 함수 schema는 남고 help만 비운다 | 치트 함수를 출시 빌드 schema에서 빼기(EditorOnly처럼 두 변형) | 함수 이름은 다른 리플렉션 함수처럼 이미 실행 파일에 있다(C++ 함수 자체가 남는다). 두 변형 비교·ID 명세를 늘리는 비용에 비해 얻는 것이 도움말 문자열뿐이라 help만 뺀다. 실행 경로(인스턴스·명령)는 출시 빌드에 없다 |
| CV8-D6 | `Authority`는 문맥 네트워크 역할이 `Client`면 거부 | 클라이언트에서도 로컬 실행 / World에 역할 칸을 새로 둠 | 서버 권한 치트를 클라이언트가 로컬로 바꾸면 상태가 갈린다. 역할의 출처는 이미 있는 `ConfigContext` 네트워크 역할(13.2절 — 넷 모듈이 정한다)이다. 서버로 보내는 경로는 네트워크 모듈이 `CheatForwarder`로 붙인다(개정 30) |
| CV8-D7 | 등록된 가장 파생된 구체 `CheatSet` 클래스를 자동으로 하나씩 만들고 같은 함수는 한 번만 등록 | UE처럼 게임 코드가 확장을 붙임 / 모든 구체 클래스를 만듦 | 모듈은 클래스를 등록만 하면 된다(14.3절). 기반·파생 구체 클래스를 둘 다 만들면 기반 치트가 구조적으로 겹친다 |
