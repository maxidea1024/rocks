# 리플렉션 헤더 파서 전환(UHT식)

기준일: 2027-01-02, 개정 5. 개정 5는 바뀐 모듈만 대조하는 값(HP5c)을 넣었다. 개정 4는 HP3 구현(리플렉션 상수 `ROCKS_CONSTANT`, 추상 지정 생성 검사 RMC3313 — 6.2절·4절)을 넣었다. 개정 3은 HP1 결과(선언 파서 — 저장소 inventory와 차이 0)와 interface 리플렉션 계약(2.7절)을 넣었다. 개정 2는 교차 검증을 반영했다.
- NATIVE pointer 검사를 선언 기반으로 바꿨다.
- NATIVE 값 형질을 빌드마다 유도·대조한다.
- 이름 찾기에 base 범위와 생성 `IsSameV`를 필수로 넣었다.
- 조건 블록 규칙과 원칙 1을 다시 정의했다.

상태: **HP0–HP3 끝**(HP3 2026-12-02 — 9절). **최우선 작업**(사용자 2026-12-02: 빌드마다 메타가 수십 분을 쓴다 — 도구가 바뀌면 모든 모듈이 clang JSON 경로로 다시 돈다). 이전 상태: **HP0·HP1 끝**(결정 HPD1–HPD14 권장안 확정). 구현 단계는 HP0–HP8이다. HP1 구현은 `Programs/Rocks.MetaCompiler/HeaderParsing/`(토큰화 `CppTokenizer`, 전처리 `HeaderPreprocessor`, 선언 파서 `ReflectionHeaderParser`)이고 아직 빌드 경로에 연결하지 않았다(HP5 shadow에서 연결).

리플렉션 메타 생성(MetaCompiler)의 앞단을 clang AST JSON에서 **모듈 리플렉션 헤더만 읽는 자체 파서**로 바꾼다. 의미 검사는 UE처럼 **생성 코드의 `static_assert`·템플릿 형질로 본 C++ 컴파일**이 한다.
- 사용자 결정(2026-12-01): "언리얼 방식이 맞다", "거대 JSON이 왜 필요하냐".
- 측정 근거는 [MetaCompiler 속도 개선 계획](MetaCompilerSpeed.ko.md) 1.4절이다. 본·게임 clang JSON이 각각 모듈 합 81.8억 자이고, 그중 모듈 자기 노드는 2.8%다. 해석·게임 조합·탐침·검증 컴파일이 모듈 합 851.7초의 약 80%다.

이름은 Rocks 이름이다. UE 이름은 근거와 대응표에만 쓴다. UE 근거는 UE 5.8 로컬 클론(`C:\github\UnrealEngine`)이고, 약어는 다음과 같다.
- `UHT/` = `Engine/Source/Programs/Shared/EpicGames.UHT/`
- `RT/` = `Engine/Source/Runtime/`

바뀌는 문서는 14절에 적는다.

## 1. 대응표

| Rocks | UE 5.8 | 뜻 |
|---|---|---|
| 리플렉션 헤더 파서 | UHT 헤더 파서(`UHT/Parsers/UhtHeaderFileParser.cs`) | 모듈 리플렉션 헤더를 토큰으로 읽어 선언 모델을 만든다. 매크로 확장·include 추적은 하지 않는다 |
| 타입 이름 표 | UHT 심볼 테이블(`UHT/Utils/UhtSymbolTable.cs`) | 이번 모듈 선언 + import descriptor + Core 키워드 표 |
| Core 키워드 표 | UHT 프로퍼티 키워드 표(`UHT/Tables/UhtPropertyTypeTable.cs`) + `TypeRedirects` | `rocks::int32`·`rocks::Vec3d`·`rocks::Array<…>` 같은 Core 이름 → 값 종류·플랫폼별 정규 철자 |
| 생성 검사 | `.gen.cpp`의 `STRUCT_OFFSET`·`sizeof`·`static_assert`·`TCppStructOps<T>` | 메타 단계가 못 보는 의미 사실을 본 컴파일이 확인한다 |
| NATIVE 값 형질 | `TStructOpsTypeTraits<T>`(`RT/CoreUObject/Public/UObject/Class.h:2244-2260`) | 리플렉션이 아닌 레코드를 NATIVE 멤버로 보관할 때의 형질(강한 참조 유무·WorldOnly) — 6.3절 |

## 2. 지금 clang이 주는 것과 대체(조사 2026-12-01, `Programs/Rocks.MetaCompiler`)

시점 표기는 다음과 같다.
- **M**: 메타 때 값이 필요하다(descriptor·생성 텍스트에 들어간다).
- **C**: 본 컴파일이 검사한다.

번호는 조사 목록(clang 의존 목록)의 번호다.

### 2.1 선언 발견·결합(조사 1)

모두 파서가 토큰으로 직접 본다(M). 진단 코드·위치는 그대로 둔다(원칙 2).

| 항목 | 지금 | 대체 |
|---|---|---|
| 마커 결합(`ROCKS_CLASS/STRUCT/ENUM` 바로 뒤 완전한 정의)·마커 원문 | AST + 원문 대조(`SourceChecks.cs:13-142`, `PrefixSourceVerifier.cs`) | 토큰 순서 그대로 — 원문 대조가 필요 없다 |
| annotation 배치(PROPERTY·NATIVE는 리플렉션 소유자의 비정적 데이터 멤버, FUNCTION은 직접 멤버 함수, ENUMERATOR, SETTER·GETTER, PROPERTY+NATIVE 동시 금지, GENERATED_BODY 표지 모양·중복) | `SourceChecks.cs:149-250` | 파서 규칙(같은 RMC2000·2701·2903·2204) |
| PROPERTY 출처(`ROCKS_PROPERTY(` 원문, 매크로 하나에 필드 하나, 사이 지시문 금지)·Site | `SourceChecks.cs:254-532` | 토큰 순서. Site는 표지 줄(매크로 확장이 없어 토큰 줄 = 원문 줄) |
| GENERATED_BODY 원문·존재(RMC2211) | `SourceChecks.cs:626-677`, `ClangAstParser.cs:969-980` | 파서 |
| 정규 한정 이름(namespace·inline namespace·중첩), 익명·템플릿 리플렉션 타입 거부 | `ClangAstParser.cs:825-866,1156-1193` | 파서의 namespace·클래스 스택 |
| 소유 모듈 판정(RMC2003) | 물리 파일 판정(`:874-895`) | 없어진다 — 자기 헤더만 읽는다. 재정의는 RMC2004가 이름으로 잡는다 |
| 입력 헤더마다 선언 ≥ 1 | `:82-95` | 파서(RMC2000) |
| 클래스 안 중첩 리플렉션 타입은 public(RMC2401·2000) | `:1157-1179` | 파서의 접근 지정자 추적 |
| 접근 지정자, private·protected 멤버(PROPERTY·NATIVE·Migrate·Validate·InitSubobjectDefaults·FUNCTION)는 GENERATED_BODY 필요, Subobject는 private 금지(RMC2000·2309·3003·2701·3002) | `:982-1135`, `Functions.cs:39-75` | 파서(같은 코드) |
| 모든 비정적 데이터 멤버에 PROPERTY 또는 NATIVE, 정적 멤버 annotation·이름 없는 멤버 거부 | `:811-820,1000-1110` | 파서. 매크로가 만든 멤버·건너뛴 조건 블록의 멤버는 7절 규칙으로 막는다 |
| 수동 `Trace` 금지, annotation 없는 Event 멤버 거부(RMC2801) | `:995-998,1101-1104` | 파서(Event는 쓴 철자) |
| API export 매크로(RMC2007·2002) | 원문 토큰(`Locations.cs:12-55`) | 파서 토큰(class 키워드와 이름 사이) |

### 2.2 지정자(조사 2)

| 항목 | 대체 |
|---|---|
| annotation 문자열(`#__VA_ARGS__`) → Specifiers | 매크로 인자 토큰을 직접 읽어 지금 문자열화 결과와 같은 문자열을 만든다(공백 정규화·escape — [기반](ReflectionFoundations.ko.md) 지정자 문법). Specifiers 이후는 그대로(M) |
| SETTER·GETTER 대상 이름 | 파서(M, RMC2903) |

### 2.3 클래스·struct 모양(조사 3)

| 항목 | 대체 | 시점 |
|---|---|---|
| base 목록 모양(클래스는 public 비가상 base 하나, struct base는 public 비가상, 미러는 base 없음 — RMC2000·2301) | 파서 | M |
| base 정규 이름 | 타입 이름 표 해석 + 생성 `IsBaseOfV`(이미 있음) | M, C |
| struct의 비리플렉션 빈 base | 쓴 철자를 해석해 생성 `static_assert(IsEmptyV && !IsPolymorphicV)`(이미 있음). 해석은 리플렉션 타입과 **같은 리플렉션 헤더의 비리플렉션 레코드·클래스 템플릿 이름**(파서가 모은다 — 2026-12-02)으로 한다. 저장소의 비리플렉션 struct base 3개가 모두 그렇다 | C |
| struct 다형성 금지 | 생성 `static_assert(!IsPolymorphicV<T>)` | C |
| 추상성 | **`Abstract` 지정자 필수** + 생성 `static_assert(IsAbstractV<T> == 지정)` | M, C |
| Validate·InitSubobjectDefaults·Migrate hook: 존재·개수(overload·템플릿 금지)·static 여부·consteval 금지·접근 | 파서(M, RMC2309·3003·2000) | M |
| 같은 hook의 정확한 시그니처 | 생성 `static_assert(IsSameV<decltype(&T::Validate), 기대 멤버 함수 포인터 형식>)`(지금 정규 형식 대조를 옮긴다, 메시지에 RMC2309·3003) | C |

### 2.4 형식(조사 4·5·6·7)

| 항목 | 대체 | 시점 |
|---|---|---|
| PROPERTY·NATIVE·함수 매개변수·반환 형식 → 값 종류·대상 | 타입 이름 표 해석(5절) → 지금과 같은 철자 문법(`SchemaValidator.ResolveKind`·`ResolveFunctionSlot`) | M |
| 해석 결과가 실제 형식과 같은가 | **모든 슬롯에 생성 `static_assert(IsSameV<decltype(T::m), 해석한 형식>)`**(함수는 멤버 함수 포인터 형식). 파서가 못 보는 일반 헤더 선언의 가림(shadowing)을 본 컴파일이 잡는다. 지금 `TargetValueCheck`(종류만)보다 강하다 | C |
| C 배열 원소·크기 | 원소는 해석, 크기는 6.2절 + 생성 extent static_assert | M, C |
| bitfield(폭 1, 부호 없는 정수 4종, `bool : 1` 거부) | 파서 + 키워드 표 | M |
| 리플렉션이 아닌 enum 형식의 PROPERTY | 리플렉션 enum만 허용한다(지금도 값 종류 판정이 리플렉션 enum을 요구한다 — HP0이 예외를 센다). 해석 실패는 RMC2001 | M |
| NATIVE raw pointer가 Object 파생을 가리킴(RMC2205) | 6.4절(선언 기반) | M, C |
| NATIVE 값 레코드 닫힘(강한 참조 RMC2205, WorldOnly RMC2206, struct 형질 `RequiresWorldOnlyOwner`) | 6.3절(빌드마다 유도·대조) | M, C |
| 컨테이너 원소 실패의 RMC 변환(`ArrayElementFailure`, `CompilerDriver.cs:506-662`) | 해석기가 원소 종류 규칙으로 메타 때 바로 RMC2304·2305·2306·2205를 낸다(첫 실행 실패를 거꾸로 해석하지 않는다) | M |
| 열거자 값·underlying | 6.1절 + 생성 static_assert(이미 있음 — `CppEmitter.cs:1946,1950`) | M, C |
| 리플렉션 헤더 자체의 컴파일 오류(본 실행 `-Werror`) | 메타 때 보지 않는다. 본 컴파일의 일반 오류다(UE와 같다) | C |

### 2.5 이름 탐침(조사 8)

| 항목 | 대체 | 시점 |
|---|---|---|
| Binds 실제 타입 | `Binds="…"`는 전역 완전 한정 철자만(지금 문법 `IsBindsSpelling`) + 생성 `static_assert(IsSameV<미러 실제 타입, Binds 철자>)` | M, C |
| Binds enum 미러 1:1(RMC2401) | 생성 함수가 실제 enum을 `switch`하고 미러 값마다 `case` 하나를 낸다(값이 같은 열거자 별칭은 생성기가 걸러 중복 case를 만들지 않는다). `default`는 없다. 빠진 열거자는 `-Wswitch`이고, 빌드가 경고를 오류로 본다(`/W4 /WX`·`-Wall -Werror` — `ActionGraph.cs:981-982,1023-1024`). 남는 이름은 컴파일 오류다 | C |
| Within | 이미 전역 완전 한정 필수 → 타입 이름 표 | M |

### 2.6 interface 리플렉션(InterfaceReflection 개정 2 — Sparks rocks-45, 2026-12-01)

interface 리플렉션(CU9)은 지금 clang 앞단에 먼저 들어가고(IF1a·IF1b), 새 파서가 같은 계약을 따른다. HP5 shadow 비교가 두 앞단 차이를 잡는다.
- **앞단 계약(IR-D13).** 새 clang 탐침은 없다. interface 판정은 이름 해석 + descriptor 종류(interface flag)로 한다. C++ 의미는 생성 `static_assert`·`static_cast`가 본 컴파일에서 확인하고 메시지에 RMC 코드를 싣는다. 대상은 다음 넷이다.
  - this-offset(Object 하위 객체 기준 — UE `VTABLE_OFFSET`식)
  - interface에 데이터 멤버가 없음(`sizeof` 식)
  - 구현이 빠지지 않음(`!IsAbstractV`)
  - override 시그니처
- **토큰 규칙(IR-D10)** — 파서가 토큰만으로 판정한다:
  - `ROCKS_INTERFACE(…)` 표지는 class/struct 키워드 바로 앞에 둔다.
  - interface 본문에는 데이터 멤버 선언이 없다.
  - interface의 base는 interface 하나까지다.
  - interface의 `ROCKS_FUNCTION`은 `virtual` 키워드가 필수다.
  - 이미 구현한 interface를 다시 base로 둘 수 없다.
  - 리플렉션하지 않은 순수 가상이 있으면 `NativeOnly`가 필수다.
- **base 목록 완화(IR-D4).** 리플렉션 클래스의 base 목록은 "리플렉션 데이터 base 하나 + interface base 여럿"이다(2.3절의 "클래스는 public 비가상 base 하나"를 대신한다). interface base인지는 이름 해석 + descriptor 종류로 판정한다.
- 반영 시점: 파서는 IF1a(`ROCKS_INTERFACE` 표지·interface 본문)·IF1b(base 목록 완화·구현 표)가 clang 앞단에 들어간 뒤 같은 규칙과 시험을 받는다(HP2 이후). **반영(2026-12-02, HP5 준비)**: 파서가 `ROCKS_INTERFACE` 타입과 멤버 함수의 `virtual`·`= 0`·소멸자(`~이름` — 본문에서 `~`로 시작하는 선언도 읽는다)를 읽고, 새 앞단(`HeaderFrontEnd.Interfaces`)이 clang `VisitInterface`와 같은 규칙·코드(RMC3301·3302·3303·3304·3306·2211)로 판정한다. 클래스 base 목록은 데이터 base 하나 + public 비가상 interface base 여럿이다(RMC3307).

### 2.7 번역 단위 컴파일(조사 9)

| 항목 | 대체 |
|---|---|
| 게임 조합 재실행·비교(RMC2503) | 없앤다(HPD9). 리플렉션 선언의 직접 `#if`는 파서가 잡는다(RMC2501·2502 — ConditionalScan을 파서에 합침). 블록 밖 EditorOnly 사용은 게임 타깃 본 컴파일이 잡는다. **지연이 생긴다**: 에디터 타깃만 빌드하면 게임 타깃 빌드(검증 체인·CI)에서야 드러난다. 그래서 검증 체인은 게임 타깃 하나를 반드시 빌드한다(HP6 완료 조건) |
| 생성 헤더별 검증 컴파일 | 없앤다. 생성 소스가 자기 생성 헤더를 맨 앞에 include하므로 본 컴파일이 생성 검사를 확인한다. **헤더 자립성은 확인되지 않는다**(리뷰 2026-12-02): 생성 소스는 유니티로 묶이고(UnityBuildPch UD5) 공유 PCH가 강제 include되어, 묶음 안 뒤 소스의 생성 헤더는 앞 include에 기대도 통과한다. 그래서 HP6 완료 조건에 검증 체인의 비유니티·PCH 없는 생성 헤더 단독 컴파일(헤더마다 `#include` 한 줄 TU)을 넣는다. 그 전까지는 검증 체인 shadow의 clang 실행이 검증 컴파일을 한다 |
| 의존 기록(depfile) | 8절 |
| 셰이더 파라미터 앞단(레이아웃) | 범위 밖 — clang 유지(HPD12, HP8) |

## 3. 원칙

1. **같은 모델, 같은 결과.**
   - 두 앞단(지금 clang 앞단, 새 파서 앞단)은 같은 SchemaModel과 descriptor를 내야 한다.
   - 같은 emitter를 쓰면 생성 텍스트도 byte 단위로 같아야 한다.
   - 생성 검사 추가(HP4)로 텍스트가 바뀌는 것은 따로 다룬다. 두 앞단 모두 새 emitter로 비교하고, 그 추가 목록을 문서에 남긴다.
   - 규칙 변경(4절)으로 생긴 헤더 수정도 목록으로 남긴다.
2. **진단 보존.**
   - 지금 메타 단계 RMC 진단은 새 파서가 같은 코드·위치로 낸다.
   - 본 컴파일로 옮긴 검사는 `static_assert` 메시지에 RMC 코드와 원인을 적는다. 예: `"RMC2205: native member holds a strong object reference"`.
3. **추정 없는 해석.**
   - 파서가 확정할 수 없는 구성은 오류다. 모르는 형식 이름, 평가할 수 없는 상수식, 리플렉션 본문의 모르는 매크로 문장·인식하지 못한 조건 블록이 그렇다.
   - UHT는 모르는 매크로를 휴리스틱으로 건너뛰지만(`UhtHeaderFileParser.cs:766-818`), Rocks는 거부한다.
4. **보증 유지.**
   - 지금 빌드마다 보증하던 안전 규칙(RMC2205·2206·2401)은 전환 뒤에도 빌드마다 보증한다(메타 때 또는 본 컴파일 때).
   - CI로 미루지 않는다.
5. 하위 호환은 없다. 전환이 끝나면 clang 리플렉션 경로를 지운다.

## 4. 좁아지는 헤더 규칙

실측(2026-12-01): 리플렉션 헤더 563개, PROPERTY 4,189·NATIVE 274·ENUM 217·열거자 1,273·CLASS/STRUCT 900.

**HP0 결과(2026-12-01).** 정규식·중괄호 짝 기반 근사이고, 스크립트는 세션 작업 파일이다. 리플렉션 타입 이름은 EngineModular·Sandbox·Commandlet·UIDemo descriptor의 1,897개를 썼다.
- **리플렉션·Core 기본 집합 밖 PROPERTY 형식 이름: 22개, 모두 Core 이름이다.**
  - 값 이름: `Object`, `Vec2`·`Vec3`·`Vec4`·`Vec2d`·`Vec3d`·`Vec4d`·`IntVec2`·`IntVec3`, `Quat`·`Quatd`, `Transform`·`Transform3f`·`Transform3d`, `LinearColor`·`Color`, `FrameRate`, `ObjectHandle`.
  - 템플릿: `InterpCurve`·`InterpCurvePoint`·`InterpCurveMode`, `Box<double>`.
  - 모듈 사적 별칭은 0개다. 모두 키워드 표 항목이 된다.
- **리플렉션 본문의 매크로 문장(`ROCKS_*` 밖): 0개.**
- **리플렉션 본문의 조건 블록(편집기·0·1 밖): 0개.**
- **리플렉션 헤더의 `using namespace`·namespace 별칭: 0개.**
- **NATIVE 비리플렉션 값 이름: 75개**(템플릿 인자 포함).
  - 핸들·ID: `ObjectHandle` 30, `TypeId` 7, `DelegateHandle`, `SlotHandle`, `PhysicsBodyHandle` …
  - UI·입력·오디오 상태 레코드: `Brush`, `ButtonStyle`, `input::InputState`, `SoundPcmKey` …
  - 집합체 여부는 HP4가 형질 템플릿을 넣으며 판정한다(비집합체만 `ROCKS_NATIVE_MEMBERS`).
- **NATIVE raw pointer 대상: 9종** — `World`·`ObjectRegistry`·`input::InputState`·`Application`·`EditHookLog`·`Engine`·`GameInstanceConfig`·`detail::GameInstanceServices`·`ScreenContainer`. 모두 리플렉션 클래스가 아니다. `ROCKS_NATIVE_POINTEE` 9줄이 필요하다.
- **리플렉션이 아닌 Object 파생 클래스: 시험의 수동 등록 클래스 38개**(`ObjectRuntime/Tests`·`GcSoak` — `ROCKS_NATIVE_TYPE`). 이것들은 NATIVE pointer 대상이 될 수 없다(6.4절 `ROCKS_NATIVE_POINTEE`의 단언이 실패한다).

| 규칙 | UE 근거 | 걸리는 곳 | 처리 |
|---|---|---|---|
| 리플렉션 형식 철자는 Core 키워드 표 이름, 리플렉션 타입 이름(한정 또는 namespace 상대), Core 템플릿 키워드만 쓴다. 키워드 표에 없는 `typedef`·`using` 별칭은 안 된다 | 별칭 미추적(`UHT/Utils/UhtSession.cs:2617-2645`) | PROPERTY 고유 철자 963개. 대부분 키워드(`bool` 648, `float` 526, `int32` 319 …)와 Core 수학 별칭(`Vec3d` 47, `Vec2` 29, `LinearColor` 51 …)이다. 표 밖 별칭은 HP0이 센다 | Core 별칭은 키워드 표에 등록한다(생성 검사가 확인). 모듈 사적 별칭은 실제 이름으로 바꾼다 |
| 추상 클래스는 `Abstract` 지정자 필수 | `UCLASS(Abstract)` | descriptor Abstract 35개 중 지정자 없음 1개(HP3 확인 — 시험 fixture `AbstractBase`, HP0 집계의 나머지 5개는 이미 지정이 있었다) | 지정자를 더한다. 생성 검사가 지정 없는 추상 클래스를 거부한다(RMC3313 — interface 구현 누락은 RMC3310) |
| 열거자 초기값은 정수 상수식(6.1절) | UHT는 리터럴만 계산(`UHT/Parsers/UhtEnumParser.cs:147-230`) | 식 11개, 모두 `ReflectionTestFixtures` | 평가기가 받는다 |
| C 배열 크기는 리터럴이거나 리플렉션 상수(6.2절) | UHT는 원문을 컴파일러에 넘긴다(`CPP_ARRAY_DIM`) | 89개 중 이름 있는 상수 12개(`MaterialPhysicalMaterialMapSize`, `audio::MaxVoiceSends`, `detail::TickHookCount` 등) | 상수를 `ROCKS_CONSTANT`로 표시한다 |
| 리플렉션 클래스·struct 본문의 매크로 문장은 `ROCKS_*` 표지와 허용 목록만 | UHT는 건너뛴다 | HP0이 센다 | 매크로가 만든 멤버를 막는다 |
| 리플렉션 클래스·struct 본문 안의 조건 블록은 인식하는 조건(7절)만 | UHT는 허용 블록 밖 키워드만 오류 | HP0이 센다(플랫폼별 멤버 등) | 건너뛴 블록의 데이터 멤버가 멤버 규칙을 빠져나가는 구멍을 막는다. 플랫폼별 멤버는 NATIVE로 감싼 타입(플랫폼 헤더의 `struct PlatformHandle`)으로 옮긴다 |
| 리플렉션 헤더의 `using namespace`·namespace 별칭은 안 된다. namespace 범위 `using X::Y;`는 된다(5절 탐색에 반영) | — | HP0이 센다 | 헤더의 `using namespace`는 어차피 나쁜 습관이다(유니티 빌드 모호성 사고와 같은 이유) |
| 리플렉션이 아닌 레코드를 NATIVE 멤버로 보관하면 형질이 유도되거나(집합체) 선언되어야 한다(6.3절) | `TStructOpsTypeTraits` | NATIVE 고유 철자 111개 중 리플렉션이 아닌 레코드 약 60개(`Brush`·`ButtonStyle`·`input::InputState`·`SoundPcmKey` …). 집합체 여부는 HP0이 센다 | 비집합체만 멤버 목록 선언을 더한다 |
| NATIVE raw pointer의 대상은 6.4절이 확인할 수 있는 형식만 | — | HP0이 센다(`World*`·`ObjectRegistry*`·`Application*`·`Engine*` …) | 대상 타입 옆에 포인터 허용 선언을 더한다 |

## 5. 타입 이름 표와 해석

- **구성**
  - 이번 모듈 선언: 파서가 모은 클래스·struct·enum·리플렉션 상수·NATIVE 형질 선언이다. 정규 한정 이름과 중첩 관계를 함께 둔다.
  - import descriptor의 리플렉션 타입(중첩 타입은 `Outer::Inner` 한정 이름), `binds`, `constants`, `nativeValues`.
  - Core 키워드 표.
- **Core 키워드 표**
  - MetaCompiler 안의 표 하나이고, 항목은 **namespace에 속한 이름**이다(예: `rocks::int32`, `rocks::Vec3d`, `rocks::String`, `rocks::Array`).
  - 항목은 전역 키워드가 아니라 일반 탐색에 참여한다. 그래서 모듈 namespace의 같은 이름이 먼저 찾아지면 그것이 이긴다(C++와 같다).
  - 항목은 `(값 종류, 정규 철자)`다. 정규 철자는 지금 clang desugar 결과와 같아야 한다(원칙 1). 정수 별칭은 Core가 모든 대상에서 고정 철자로 정의하므로(`int64 = long long`, `uint64 = unsigned long long` — `Core/Types.h`) 대상과 무관하고, 대상에 따라 다른 것은 `usize`·`isize`(`decltype(sizeof(0))`)뿐이다 — Windows(LLP64) `unsigned long long`, 그 밖 64비트 대상(LP64) `unsigned long`. 구현은 `CoreKeywordTable`(별칭·Core 값·템플릿 기본 인자)이다.
  - 템플릿 키워드는 인자를 재귀로 해석한다(UE `UhtArrayProperty.cs:238-285`와 같은 구조). 대상: `Array`·`Optional`·`OrderedMap`·`OrderedSet`·`ObjectRef`·`WeakObjectRef`·`SoftObjectRef`·`ClassRef`·`ObjectRefArray`·`StructRefArray`·`ObjectRefMap`·`InstancedStruct`·`Event`·`SharedPtr`·`WeakPtr`·`UniquePtr` 등.
  - 항목마다 강한 참조 여부와 비소유 여부를 함께 둔다. 지금 `StrongReferenceTemplates`·`NonOwningTemplates`(`ClangAstParser.Canonical.cs:1144-1149`)를 옮긴 것이다.
  - CoreTypeBindings 모듈의 생성 소스가 항목마다 `static_assert(IsSameV<rocks::Vec3d, rocks::Vector3<double>>)`로 확인한다. 그래서 Core가 별칭을 바꾸면 그 빌드에서 바로 깨진다.
- **이름 찾기**(C++ 비한정 이름 찾기, ADL 없음)
  - 멤버 선언 안에서는 다음 순서로 찾는다.
    1. 자기 클래스
    2. **base 클래스들** — base 사슬의 리플렉션 타입이 가진 중첩 리플렉션 타입. import descriptor의 한정 이름으로 본다.
    3. 바깥 클래스
    4. 선언이 있는 namespace부터 바깥 namespace
  - 처음 찾은 범위에서 멈춘다.
  - 한정 이름은 그 접두 범위에서 찾는다. namespace 범위 `using X::Y;`는 그 namespace에 `Y`를 더한다.
  - UE의 "마지막 두 토큰"(`UhtSession.cs:2434-2449`)보다 엄격하다.
- **해석의 한계와 안전망**
  - 파서는 일반 헤더의 비리플렉션 선언을 보지 못한다. 그래서 그 선언이 리플렉션 이름을 가리는지 알 수 없다.
  - 이것은 모든 슬롯의 생성 `IsSameV` 검사(2.4절)가 본 컴파일에서 잡는다.
- **해석 실패는 RMC2001이다.** 메시지는 철자, 위치, 찾은 범위다. 단 NATIVE 멤버의 비리플렉션 형식은 해석하지 않아도 된다 — 그 철자는 생성물·descriptor에 들어가지 않고(리플렉션 struct 판정과 Event 언급 판정에만 쓴다 — `CppEmitter`·`ModuleDescriptor` 조사 2026-12-01), 형질은 본 컴파일이 판정한다(6.3절). 그런 멤버의 철자는 쓴 철자 그대로 둔다.
- **구현·검증(HP2b, 2026-12-01).** `TypeSpellingResolver`가 clang 앞단 덤프(`--frontend-dump` — EngineModular 37개 모듈)와 비교해 필드·base·함수 매개변수·반환 형식 4,624개가 정규 철자까지 모두 같다. NATIVE는 해석되는 171개가 같고 100개는 비리플렉션 형식이다. 정규 철자 규칙은 다음과 같다.
  - 한정 이름은 앞 `::` 없이 쓴다.
  - 기본값과 같은 끝 템플릿 인자는 뺀다(`ObjectRef<Object>` → `rocks::ObjectRef<>`).
  - 중첩 닫기는 `>>`로 붙인다.
  - 수식자는 `const T &`·`const T *` 형식이다.

## 6. 메타 때 값과 형질

### 6.1 열거자 값

- 정수 상수식 평가기가 받는 것은 다음과 같다.
  - 10·16·8·2진 리터럴과 접미사
  - 같은 enum의 앞 열거자
  - 괄호, 단항 `-`·`~`·`!`, 이항 `+ - * / % << >> & | ^`
  - `static_cast<정수 키워드>(…)`, `정수 키워드{…}`
  - `NumericLimits<정수 키워드>::Min()/Max()`
- 계산은 128비트 정수로 한다. 0으로 나눔과 범위를 넘는 시프트는 오류다. underlying 범위 검사는 지금과 같다(RMC2401).
- 생성 코드의 열거자별 값 static_assert(`CppEmitter.cs:1950`)가 평가기와 컴파일러가 같은지 확인한다.

### 6.2 C 배열 크기

- **PROPERTY**만 값을 계산한다. 리터럴이면 그 값이다.
- 이름이면 **리플렉션 상수**여야 한다. 리플렉션 헤더 namespace 범위의 `ROCKS_CONSTANT inline constexpr <정수 키워드> 이름 = <정수 상수식>;`이다.
  - 이 줄도 리플렉션 헤더를 만드는 표지로 센다(`ReflectionHeaderScan` — 줄 첫머리 `ROCKS_CONSTANT inline`). 상수만 둔 헤더도 리플렉션 헤더다(두 앞단 모두 받는다).
  - 식은 6.1절 평가기가 받는 것이고, 이름은 앞 리플렉션 상수다. 찾는 순서는 5절 이름 찾기와 같다(멤버 선언이면 자기 → base → 바깥 → namespace 사슬, 상수 선언이면 그 namespace 사슬).
  - 형식은 정수 키워드(bool 제외)이고 값은 형식 범위 안이다. 정수가 아닌 형식, 범위 밖, 평가 실패, 중복 선언은 RMC2307이다. 클래스 범위의 표지는 파서 오류(RMC2000)다.
  - 쓰는 리플렉션 타입과 **같은 모듈**의 리플렉션 헤더에 둔다. 다른 모듈의 상수(descriptor `constants` import)는 쓰는 곳이 생길 때 넣는다. 지금은 0곳이고, 쓰면 RMC2307(크기 평가 실패)로 드러난다.
  - HP3 적용(2026-12-02): PROPERTY 크기의 이름 있는 상수 9개 — `MeshUvDensityChannels`·`MaterialConstantOperands`·`MaterialConstantImmediates`·`MaterialParameterComponents`(상수만 둔 헤더 `MaterialParameterMetadata.h`)·`MaterialPhysicalMaterialMapSize`(두 필드)·`GetterCorners`·`GridCells`.
- **NATIVE**는 크기를 계산하지 않고 쓴 철자를 그대로 둔다. NATIVE 형식 철자는 생성물·descriptor에 들지 않고(5절 — Event 언급 판정과 원소 struct 판정만, 원소는 `ElementSpelling`), 형질은 본 컴파일이 본다(6.3절). 그래서 `audio::MaxVoiceSends`처럼 리플렉션 모듈 밖의 상수도 NATIVE 크기로 쓸 수 있다.
- 생성 소스가 자기 정적 배열 필드마다 `static_assert(sizeof(T::m) / sizeof(T::m[0]) == N, "RMC2307: …")`로 확인한다(EditorOnly 필드는 편집기 조건 안). 이 검사는 두 앞단 모두에서 나온다.

### 6.3 NATIVE 값 형질(빌드마다 보증 — 원칙 4)

NATIVE 멤버의 직접 형식과 템플릿 인자에서 값으로 만나는 레코드마다 형질 두 가지가 정해져야 한다. 하나는 강한 참조를 담는지, 다른 하나는 WorldOnly 소유자를 요구하는지다.

- **리플렉션 struct·클래스:** descriptor 형질(`ContainsStrongReference`·`RequiresWorldOnlyOwner`)을 쓴다(M).
- **Core 키워드·템플릿:** 키워드 표 형질이고, 템플릿은 인자 형질을 재귀로 합친다(M).
- **그 밖의 레코드:** 메타 때는 형질 값을 모른다(파서가 그 헤더를 읽지 않는다). 그래서 형질 판정을 본 컴파일로 옮긴다.
  - 생성 소스가 `static_assert(!NativeContainsStrongReferenceV<decltype(T::m)>, "RMC2205: …")`를 낸다.
  - `NativeContainsStrongReferenceV<R>`는 Core 템플릿이고, 비리플렉션 레코드 R에 대해 다음과 같이 정한다.
    - **집합체(aggregate)**: 멤버를 구조화 바인딩으로 꺼내 멤버마다 재귀로 판정한다(C++17 집합체 멤버 열거 — 멤버 수 탐지 + 구조화 바인딩, Boost.PFR 방식). 선언이 필요 없다.
    - **비집합체**: 타입 본문의 `ROCKS_NATIVE_MEMBERS(a, b, c)` 한 줄이 필요하다.
      - 이 줄은 멤버 목록 미러 `struct { decltype(a) a; … }`를 만들고 `sizeof`·`alignof`·멤버 `offsetof` 사슬이 실제 타입과 같은지 단언한다.
      - 그래서 멤버가 늘면 그 타입의 다음 빌드에서 바로 깨진다(Binds 미러와 같은 방식).
      - 미러 멤버마다 재귀로 판정한다.
    - **서드파티 형식**: Rocks 객체 참조를 담을 수 없으므로 `ROCKS_NATIVE_OPAQUE(Type)` 선언 하나로 "강한 참조 없음, WorldOnly 아님"이다. 대상은 `ThirdParty/` 아래 헤더의 타입뿐이고, 생성 static_assert가 선언 위치를 확인한다(Core 매크로가 선언 파일 경로의 `ThirdParty` 마디를 단언).
    - 셋 다 아니면 정의되지 않은 특수화라 컴파일 오류다(메시지 RMC2205 "cannot verify").
- **WorldOnly 요구(M):** descriptor의 struct 형질 `RequiresWorldOnlyOwner`와 클래스 RMC2206 판정은 메타 때 값이 필요하다. 그래서 비리플렉션 레코드를 거쳐 WorldOnly를 요구하는 NATIVE 멤버는 **멤버 지정자 `ROCKS_NATIVE(WorldOnly)`로 적는다**.
  - 메타는 그 지정자로 형질을 정한다(리플렉션 헤더 안이라 메타 key에 든다).
  - 생성 `static_assert(NativeRequiresWorldOnlyOwnerV<decltype(T::m)> == 지정)`가 실제와 같은지 확인한다.
  - 그래서 비리플렉션 레코드가 WorldOnly 멤버를 새로 얻으면 지정이 없는 NATIVE 멤버의 빌드가 깨진다.
  - **구현(2026-12-02, HP5 준비)**: 지정자 `WorldOnly`(그 밖의 NATIVE 지정자는 거부). 새 앞단은 지정으로 형질을 정한다. clang 앞단은 탐침이 찾은 형질과 지정이 다르면 RMC2206이다(지정 누락·잘못된 지정 모두 — 검증 체인의 shadow가 잡는다). `RocksRequiresWorldOnlyOwner` 표지를 직접 가진 형식도 대상이다. 적용: `SaveActor::lease`(WorldTestFixtures), `InstancedWorldBound::token`(ReflectionTestFixtures), 시험 원본 8곳. 생성 static_assert 대조는 HP4다.

### 6.4 NATIVE raw pointer(RMC2205)

포인터 대상의 완전성은 문맥마다 달라 일반 static_assert로 판정할 수 없다(조사 5.3, `NativeMemberTraits.h:92-96`). 그래서 선언으로 정한다.
- **대상 이름이 리플렉션 클래스(Object 파생)로 해석되면** 메타 때 RMC2205다.
- **대상이 Core 키워드·리플렉션 struct·enum·스칼라면** 허용한다.
- **그 밖의 대상**은 대상 타입 옆에 `ROCKS_NATIVE_POINTEE(Type)`가 있어야 한다.
  - 이 매크로는 대상이 완전한 자리(정의 바로 뒤)에서 `static_assert(!IsBaseOfV<Object, Type>, "RMC2205: …")`를 단언하고 `NativePointeeDeclared<Type>` 특수화를 정의한다.
  - 생성 소스는 `static_assert(NativePointeeDeclaredV<Type>)`만 본다. 특수화는 선언 여부만 담으므로 완전성에 따라 값이 갈리지 않는다(ODR 문제가 없다).
  - 선언이 없으면 컴파일 오류(RMC2205 "cannot verify")다.
- 리플렉션이 아닌 Object 파생 클래스는 수동 등록(`ROCKS_NATIVE_TYPE` — 시험 38개, HP0)으로 있다. 이름 해석으로는 걸러지지 않지만, `ROCKS_NATIVE_POINTEE`를 붙이면 그 자리의 단언이 실패하고, 붙이지 않으면 생성 검사가 선언 없음으로 실패한다. 그래서 어느 쪽이든 빌드가 거부한다.

## 7. 파서

- **토큰화:** C++ 번역 단계 1–3을 따른다.
  - 줄 이음, 주석, 문자열·문자·raw string 리터럴과 접두, 숫자 구분자를 처리한다.
  - 리플렉션 헤더만 읽는다. include는 이름만 기록한다.
- **전처리**
  - `#if`는 `0`·`1`·`ROCKS_WITH_EDITOR_DATA`·`ROCKS_WITH_EDITOR`와 그 부정만 인식한다.
  - 편집기 조건 블록 안 선언은 파싱하고 EditorOnly 태그를 붙인다.
  - 인식하지 못한 조건 블록은 다음과 같이 다룬다.
    - **리플렉션 클래스·struct 본문 밖**(namespace 범위)이면 건너뛴다. 그 안에 `ROCKS_*` 표지가 있으면 오류다(RMC2501).
    - **리플렉션 클래스·struct 본문 안**이면 표지 유무와 상관없이 오류다(4절 — 건너뛴 블록의 멤버가 멤버 규칙을 빠져나가지 않게).
  - `#define`·`#pragma`·`#include`는 기록만 한다.
  - ConditionalScan(RMC2501·2502·2706)을 파서에 합친다.
- **선언 구조:** 다음을 다룬다.
  - namespace(inline 포함), `extern "C++"`
  - 클래스·struct: base 목록, 접근 지정자, 중첩(본문 없는 중첩 선언 `class Impl;`은 이름만 알리므로 데이터 멤버로 세지 않는다)
  - enum
  - 데이터 멤버: bitfield·배열, 기본 초기값은 건너뛴다
  - 멤버 함수: 선언과 인라인 본문(건너뜀), `= 0`·`= delete`·`noexcept`·`const`·ref 한정자·끝 반환형
  - friend, using 선언
  - 본문 중괄호는 짝만 맞춰 건너뛴다.
- **위치:** 모든 선언에 파일·줄을 둔다. 매크로를 확장하지 않으므로 토큰 줄이 원문 줄이다. 진단과 inventory `file/line`이 지금과 같다.
- **병렬:** 헤더마다 독립으로 토큰화·파싱한다(UE `UhtSession.cs:2141-2177`와 같다). 해석·검증은 모듈 단위다.
- **정규식 제한 시간:** 빌드 도구(MetaCompiler, Rocks.Build, 정책 검사)와 그 시험의 정규식은 모두 `RegexLimits.MatchTimeout`(30초)을 쓴다. .NET은 CPU 시간이 아니라 실제 경과 시간을 재므로, 1초로 두었을 때 다른 빌드가 CPU를 채운 동안 문제없는 헤더의 메타 단계가 실패했다(2026-12-27). 이 값은 끝나지 않는 되추적만 막는다.

## 8. 빌드 연결(메타 단계 증분)

- **메타 key·의존 기록**
  - key는 자기 리플렉션 헤더 내용, import descriptor 내용, 정의 헤더, 도구 ID다. clang depfile이 없으므로 의존 기록은 이 목록이다.
  - 생성물에 들어가는 메타 값은 모두 이 입력에서 나온다. 비리플렉션 레코드 형질(6.3절)·포인터 대상(6.4절)·별칭 정규 철자(5절)는 메타 값이 아니라 본 컴파일 검사다.
  - 그래서 일반 헤더 변경은 메타를 다시 돌리지 않고, 생성 소스의 본 컴파일 재실행(native 증분 — 그 헤더를 include)이 다시 확인한다.
- **clang 버전 결속:** 리플렉션에서는 없어진다(정규 철자가 키워드 표에서 나온다). 셰이더 파라미터에는 HP8까지 남는다.
- **모듈 병렬(MetaCompilerSpeed MCS4):** 전환 뒤 다시 잰다. 모듈 실행이 짧으면 타깃당 MetaCompiler 프로세스 하나가 모든 모듈을 의존 순서로 처리하는 편(UE처럼 타깃당 한 세션)이 프로세스 기동 비용까지 줄인다(HP7).

## 9. 단계

| 단계 | 내용 | 완료 조건 |
|---|---|---|
| HP0 | 4절 표의 "HP0이 센다" 항목을 실측한다. 세는 것은 다음이다. 그 뒤 4절을 확정 개정한다(**끝 — 4절 HP0 결과**, 집합체 판정만 HP4로) | 목록이 문서에 있다 |
| | - 표 밖 별칭, 본문 매크로 문장, 본문 조건 블록 | |
| | - `using namespace`·namespace 별칭 | |
| | - 비리플렉션 enum PROPERTY | |
| | - 비리플렉션 NATIVE 값 레코드의 집합체 여부, NATIVE raw pointer 대상 | |
| | - 리플렉션이 아닌 Object 파생 클래스 | |
| HP1 | 토큰화·전처리·선언 파서(7절)와 위치 | **끝(2026-12-01)**: 모든 리플렉션 헤더를 읽고, 타입·필드(subobject 포함)·함수의 한정 이름·파일·줄이 지금 identity inventory와 같다 — EngineModular 37개 모듈(저장소의 모든 리플렉션 모듈), 타입 1,127개 차이 0. 필드·함수의 inventory 줄은 표지 줄이 아니라 이름 줄이다(표지가 따로 한 줄이면 다르다). 대조는 세션 탐침(inventory 파일 집합을 입력으로)으로 했고, 빌드 연결 대조는 HP5다 |
| HP2 | **HP2a 끝**(앞단 모델 덤프 `--frontend-dump` — Cli 환경 변수 `ROCKS_META_FRONTEND_DUMP`가 켠다, 진단 자료). **HP2b 끝**(형식 해석 — 5절 구현·검증). **HP2c 진행(2026-12-01)**: 새 앞단 모델 구성 `HeaderFrontEnd`와 진단 명령 `frontend-replay <clang 덤프> <출력>`(clang 없이 새 앞단만 다시 돌려 덤프를 씀). EngineModular 37개 모듈 중 31개가 clang 덤프와 같다. 남은 차이는 셋이다.
  - NATIVE 비리플렉션 형식 철자 79건 — 5절대로 해석하지 않음, 생성물 무관.
  - WorldOnly NATIVE 1건 — HP4 `ROCKS_NATIVE(WorldOnly)`.
  - 나머지 6개 모듈은 이름 있는 상수 배열 크기 — HP3 `ROCKS_CONSTANT`.
  **HP2d 끝(2026-12-02)**: MetaCompiler 시험용 앞단 스위치 `ROCKS_META_FRONTEND=header`(빌드 Cli는 넘기지 않는다 — HP5·HP6에서 정식 옵션)로 meta 시험 전체 424개를 새 앞단으로 돌려 모두 통과했다(진단 RMC 코드·위치 동일). 같은 입력에서 두 앞단이 실제로 다르게 도는 것을 별도 탐침으로 확인했다(모듈 사적 별칭 — header는 해석 단계 진입, clang은 clang 진단). 타입 이름 표·Core 키워드 표·해석(5절)과 키워드 표 생성 검사. 새 앞단이 SchemaModel(ClassModel)을 만들고 2.1·2.2절 규칙을 돈다. ConditionalScan을 파서에 합친다 | 모든 슬롯의 값 종류·대상·정규 철자가 지금과 같다(플랫폼별). **모든 메타 진단 시험의 RMC 코드·위치가 지금과 같다**(HP1에서 옮김 — 모델을 만들어야 규칙을 돌 수 있다) |
| HP3 | 메타 때 값(6.1·6.2절), `Abstract` 필수, 4절 헤더 변경. **끝(2026-12-02)**: `ROCKS_CONSTANT`(파서·평가·표지 scan·상수만 둔 헤더), 생성 크기 검사, 추상 지정 생성 검사(RMC3313 — 모든 클래스), 헤더 9곳·fixture 1곳. 시험 `Meta.ReflectedConstantExtents`(두 앞단)·`ReflectedConstantRejects`·`AbstractRequiresSpecifier`·`AbstractSpecifierAccepted`·`HeaderParserReadsReflectedConstants` | 열거자 값·배열 크기·추상성이 지금과 같다 |
| HP4 | 생성 검사: 2절 C 항목 전부, 6.3·6.4절의 Core 템플릿·매크로(`NativeContainsStrongReferenceV`·집합체 멤버 열거·`ROCKS_NATIVE_MEMBERS`·`ROCKS_NATIVE_OPAQUE`·`ROCKS_NATIVE_POINTEE`·`ROCKS_NATIVE(WorldOnly)`)와 기존 헤더 선언 추가. 이 단계부터 지금 clang 앞단도 새 emitter를 쓴다 | 음성 시험마다 본 컴파일이 RMC 코드가 든 메시지로 실패한다. 기존 빌드가 모두 통과한다 |
| HP5 | **shadow 비교**: 두 앞단을 함께 돌려 SchemaModel·descriptor·생성 텍스트를 비교한다(`ROCKS_META_FRONTEND=shadow`). **구현(2026-12-02)**: MetaCompiler `--frontend=clang\|header`(시험용 환경 변수 대신 — 인자라 메타 key에 든다), 빌드 `ROCKS_META_FRONTEND=clang\|header\|shadow`(모르는 값은 오류). shadow는 clang 출력을 게시하고 같은 모듈을 새 앞단으로 한 번 더 돌려 생성 헤더·생성 소스·descriptor·binding schema·inventory를 byte 단위로 대조한다(다르면 RMC3400, shadow 기록은 clang 기록과 key가 다르다). 새 앞단은 빌드 경로에서 NATIVE 탐침과 생성 헤더 검증 컴파일을 하지 않는다(2.7절·HPD15) | EngineModular·Sandbox·Commandlet·UIDemo·시험 fixture 전부 차이 0 |
| | **HP5 준비 결과(2026-12-02)**: 새 clang 덤프(EngineModular 37개 모듈)에 새 앞단 replay — 실패 0, 차이는 생성물에 들지 않는 범주뿐(NATIVE 철자 108·원소 5, WorldOnly 경로 문구 2). 그 전에 고친 것: 리플렉션 상수(HP3), interface(2.6절), struct 빈 base 해석(2.3절), `ROCKS_NATIVE(WorldOnly)`(6.3절) | |
| HP5b | **로컬 기본 전환(HPD15)**: HP5 차이 0이면 빌드 기본을 새 앞단으로 바꾸고, 검증 체인·CI는 shadow로 돈다(clang 검사 유지 + 두 앞단 일치). HP4·HP6은 그 뒤. **구현(2026-12-02)**: 빌드(build) 기본 header, 검증(test 명령 — 로컬 검증 체인) 기본 shadow, CI `ROCKS_META_FRONTEND=shadow`. EngineModular shadow 차이 0(37개 모듈), header 메타 단계 578.6 → 86.4초. 새 앞단은 NATIVE 탐침을 늘 하지 않고(--verify-sources와 무관), 생성 헤더 검증 컴파일은 --verify-sources일 때만 한다. meta 시험의 앞단은 시험 옵션 `--meta-frontend=clang\|header`다(시험 환경은 허용 목록으로 걸러져 환경 변수가 닿지 않는다 — HP2d의 "header 424 통과"는 실제로는 clang 실행이었다) | 기본 header, 검증·CI shadow |
| | 설치 SDK·게임 프로젝트의 메타 생성(`InstalledSdk`)은 빌드 경로라 기본 header다. 게임 모듈의 clang 판정은 게임 프로젝트가 `ROCKS_META_FRONTEND=shadow`로 검증할 때만 돈다(HP4가 생성 검사로 옮기면 필요 없어진다). 새 앞단이 읽는 파일은 모듈 리플렉션 헤더와 import descriptor뿐이고 둘 다 메타 key에 들어 있다(include 목록 key를 뺀 근거). 입력 밖 파일을 읽게 되면 key에 넣어야 한다 | |
| HP5c | **바뀐 모듈만 대조(2027-01-02)**: shadow는 모듈마다 clang 앞단을 하나씩 돌려 모듈 113개에 70분이 걸렸다. `ROCKS_META_FRONTEND=shadow:<git 리비전>`은 그 리비전과 갈라진 커밋(merge-base) 뒤로 리플렉션 헤더나 ID 명세가 바뀐 모듈만 shadow로 돌린다. 커밋하지 않은 변경도 센다. 나머지는 새 앞단으로 함께 돌고 공유 저장소를 쓴다. 대조하는 모듈은 clang 출력을 게시하고 하나씩 돈다. 빌드는 대조한 모듈의 수와 이름을 적는다. 놓치는 것: 바뀌지 않은 모듈이 import한 타입의 변경이나 MetaCompiler의 변경으로만 생기는 차이. 둘 다 빌드가 알린다(직접 기대는 모듈의 수, MetaCompiler의 변경). 리비전을 찾지 못하면 오류로 멈춘다. 전체 대조는 값 `shadow`이고 CI가 그렇게 돈다 | 묶음을 짓는 세션이 바뀐 모듈만 대조, 시험 `metadata-front-end` |
| HP4a | **로컬 빈틈 우선 메움(리뷰 2026-12-02)**: NATIVE raw pointer·참조 대상이 리플렉션 클래스(또는 `rocks::Object`)면 새 앞단이 메타 때 RMC2205(6.4절 첫 항목 — clang NativeMemberProbe와 같은 문구). Binds enum 미러 완전성은 생성 `switch`(HPD14, 두 앞단 공통 생성물). 리플렉션이 아닌 Object 파생 대상과 NATIVE 값 레코드 닫힘은 HP4 나머지 | |
| HP6 | 전환: 기본을 새 앞단으로 바꾸고 clang 리플렉션 경로를 지운다. 지우는 것은 해석부·탐침·게임 조합·검증 컴파일·`ArrayElementFailure`다. 메타 key·의존 기록 단순화(8절) | 모든 meta 시험 통과(옮긴 검사는 본 컴파일 실패 시험으로), 생성물 동일. 검증 체인이 게임 타깃 하나를 빌드한다 |
| HP7 | 모듈 병렬 또는 타깃당 한 세션(8절) | 측정으로 정한다 |
| | **HP7a(2026-12-02)**: 새 앞단 모듈과 모듈별 ids verify를 의존 순서대로 병렬 실행(`MetadataModuleScheduler` — 프로세서 수까지, clang·shadow는 메모리 때문에 하나씩). 측정(EngineModular 전체 재생성, 43개 모듈): 86.4 → 81.7초. 병렬로 각 구간이 자원을 다퉈 모듈 합이 늘었다 — clang-format 110.6초(서식 프로세스 과다), ids verify 21.6초, 게시 18.1초, dotnet 기동·환경 14.7초, 해석(parse·ast) 14.6초. 해석은 작다(모듈당 수백 ms) — 언어를 바꾸기보다 아래 셋을 없앤다 | |
| | **HP7b 끝(2026-12-02)**: 생성 코드 서식(clang-format)을 없앤다(HPD16). 생성기 출력을 그대로 쓴다. `--clang-format`·Cli 서식기 해석·판 확인·메타 key의 clang-format 칸·`GeneratedFormatter`·서식 시험을 지웠다 | 메타 key·인자·시험에서 clang-format이 빠진다 |
| | **HP7c 일부 끝(2026-12-02)**: 측정으로 찾은 나머지 셋. (1) 게시 트랜잭션이 생성 파일마다 모든 identity 명세를 다시 읽었다(48.6초) — 명세 대조를 단계마다 한 번(백업 전·쓰기 전·끝)으로, 취소는 파일마다(끝 대조 실패 시 되돌림은 그대로). (2) 새 앞단의 빌드 경로(--verify-sources 없음)는 네이티브 환경·컴파일러 해석·인자 검사를 하지 않는다(clang 실행이 없다). (3) inventory 대조를 생성 실행 안에서 한다(`--verify-inventory` — 모듈마다 `ids verify` 프로세스를 없앴다). 측정(EngineModular 전체 재생성, 43개 모듈): 81.7 → **21.4초**(게시 1.0초, 임계 경로 6.8초, 네이티브 전부 cache hit). 여러 세션이 함께 빌드하는 기계에서 같은 코드가 30초까지 흔들린다. 남은 것: 타깃당 한 프로세스(모듈마다 dotnet 기동), 셰이더 파라미터 3개 모듈 5초(clang — HP8) | 전체 재생성 수 초대 |
| | **HP7c 끝(2026-12-02)**: 빌드당 MetaCompiler 프로세스 하나 — `serve` 명령(표준 입력 한 줄에 요청 하나 `{"id","args"}`, 응답 한 줄 `{"id","exit","stdout","stderr"}`, 요청은 함께 돈다, 콘솔 출력은 비동기 흐름별 버퍼, 입력이 끝나면 남은 요청을 마치고 0, 잘못된 줄은 2로 멈춤, 셰이더 파라미터는 실행 간 캐시가 있어 받지 않음). Cli `MetaCompilerService`가 처음 쓸 때 띄우고 모듈 생성·shadow·ids verify-set을 보낸다(시간 초과는 서버를 끝내고 TimeoutException, 응답 없는 종료는 대기 요청 모두 실패 — 조용히 넘기지 않음). 모듈별 CPU·최대 메모리 보고 칸은 프로세스 단위라 빠진다. 측정(EngineModular 전체 재생성): 21.4 → **14.9초**(리플렉션 8.9초 — 모듈 임계 경로 3.8초, 셰이더 파라미터 3.8초, 게시 1.9초). 모듈 벽시계 합 34.2 → 12.0초. 셰이더 파라미터 모듈(출력 루트가 각자 따로)도 함께 돈다(3.8 → 2.2초) | |
| | **no-op 빌드 고정 비용(2026-12-04 — 메타 밖, 빌드마다 반복)**: EngineModular 변경 없는 재빌드 64 → **32초**(Cli 안 55 → 25초). 프로파일(dotnet-trace — 다른 세션의 Cli에 붙지 않게 명령 인자로 고른다)과 빌드 증거의 새 `native.*` 단계 시간으로 찾은 것: (1) `FileHashCache`(Rocks.Tooling.Common — 파일 정체가 같으면 기억한 SHA-256, 빌드 사이 `out/.rocks-file-hashes.json`·`out/.rocks-source-hashes.json`, 출력 판정과 같은 기준): 툴체인 실행 파일을 빌드마다 여러 번(엔진 시작·끝, 메타 세션, 선행 타깃) 다시 해시하던 것, BuildInfo 매니페스트의 소스·헤더 원본·정규화 해시, 빌드 증거의 저장소 전체 소스 스냅샷(시작·끝 × 선행 타깃). (2) 생성 헤더 가림 검사(`MetadataLayout.CheckShadowing`)의 같은 (디렉터리, 철자) 조회·경로 정규화·include 순서를 검사 안에서 기억(10.8초 → 약 2초). (3) BuildInfo의 경로 루트 판정(`PortablePaths.Best`) 기억(BuildInfo 12 → 5.7초). 남은 것: action 판정 4.5초, BuildInfo 5.7초, 선행 타깃 4.2초, Cli 밖(MSBuild 기동·도구 확인) 약 7초. 그 뒤(2026-12-04)는 [BuildReuse 9장](BuildReuse/09-PlanReuse.ko.md) — OS 호출·중복 판정 줄이기(Cli 24초, 할당 3.4GB)와 계획 기록 | |
| HP8 | 셰이더 파라미터 앞단 전환(자체 배치 규칙 + 생성 `offsetof` static_assert) | 셰이더 파라미터 생성물 byte 동일 |

### 9.1 HP5 남은 진단 차이(2026-12-02 첫 실측 — header 모드 meta 457건 중 73건 실패, 아래 [끝] 반영 뒤 68건)

HP2d의 "header 모드 424건 통과"는 시험 환경 허용 목록이 `ROCKS_META_FRONTEND`를 걸러 실제로는 clang으로 돈 결과였다. 시험 옵션 `--meta-frontend`로 고친 뒤의 첫 실측이 아래다. 실제 저장소 헤더(EngineModular 37개 모듈)의 생성물은 shadow로 byte 동일하므로 차이는 모두 잘못된 입력의 진단이다. 고친 것은 [끝]으로 표시한다.

- 새 앞단에 없던 규칙
  - namespace 범위 `using X::Y;`(5절) [끝]
  - Binds는 CoreTypeBindings에서만(RMC2004 — clang 탐침 함수 안에 있던 앞단 무관 규칙) [끝]
  - struct virtual 함수 금지(RMC2301 — 본문은 메타 때, base는 생성 `!IsPolymorphicV`) [끝]
  - Binds enum 미러 완전성(생성 `switch` — 상수 조건 switch에는 clang이 -Wswitch를 내지 않아 lambda 매개변수로) [끝]
  - 리플렉션이 아닌 enum의 `ROCKS_ENUMERATOR`(RMC2000)
  - `ROCKS_GENERATED_BODY` 위조·감싼 표지, 매크로로 감싼 표지(접두 경계)
  - Event 멤버를 표지 없이 둠(RMC2801 — 지금은 RMC2000 "every nonstatic field")
  - Within 철자가 타입을 이름하지 않음(RMC2208 — 지금은 RMC2003)
  - 중첩 리플렉션 struct의 public 검사가 identity 조회보다 먼저(지금은 RMC2100이 먼저)
- 진단 코드·문구만 다름(입력은 거부)
  - 미리플렉션 base·참조 대상: clang RMC2003, 새 앞단 RMC2001(해석 실패) → 같은 헤더의 비리플렉션 이름이면 RMC2003으로
  - 표지 위치 오류(ROCKS_FUNCTION·SETTER·PROPERTY+NATIVE·static 멤버·ROCKS_ENUM 뒤 정의 없음·표지 겹침): 파서 RMC2000 문구 → clang과 같은 코드(RMC2701·2903·2204·2401)와 문구
  - 생성 static_assert 문구에 RMC 코드가 없는 것(Validate hook RMC2309, NATIVE 참조 struct·배열 RMC2205, Binds 대상 "does not name a complete class type"·"does not name an enum type")
  - 컨테이너 원소 실패: 새 앞단은 메타 때 RMC2304·2305·2306을 바로 낸다(2.4절) — 시험의 기대 문구("strong object reference")와 맞춘다
  - interface 두 번 구현: 새 앞단 RMC3308(정확), clang RMC3000 — 시험 기대를 앞단별로
  - Float32 bitfield 클래스 필드: 새 앞단 RMC2207(정확), clang RMC3000
- HP4 몫(새 앞단은 탐침을 돌리지 않는다): NATIVE 값 레코드 닫힘·raw pointer 대상(리플렉션이 아닌 Object 파생)·atomic·WeakPtr·공개 헤더 탐침 — CanonicalClosure 8건·Native 약 12건
- clang 전용 시험(HP6에서 바꾸거나 지운다): 게임 조합 비교 2건(HPD9), clang 실행 의존 기록(phase game-ast), clang 문법 오류 보존(RMC3000), 앞 열거자 밖 이름을 쓰는 열거자 식(6.1절 — 새 앞단은 RMC2001이 맞다), 템플릿 인자 안 C 배열(`Array<int[2]>`)

측정은 단계마다 [MetaCompilerSpeed](MetaCompilerSpeed.ko.md) 8절 S1–S3을 다시 잰다. 목표는 EngineModular 처음 빌드의 메타 단계 1분 안이다.

## 10. 시험

- **지금 meta 시험(약 170개)을 그대로 돌린다.**
  - 메타 단계 진단 시험은 같은 RMC 코드·위치를 기대한다.
  - 본 컴파일로 옮긴 검사의 시험은 "생성 소스 컴파일이 그 RMC 메시지로 실패"로 바꾼다. 목록은 HP4가 문서에 적는다.
- **파서 단위 시험**(규칙마다 양성·음성)
  - 토큰화 경계: 줄 이음, raw string, 숫자 구분자, 주석 안 표지
  - 조건 블록: 본문 밖 건너뜀, 본문 안 오류, 편집기 블록 태그
  - 이름 찾기
    - 같은 이름이 두 namespace에 있는 경우
    - 중첩 타입
    - **base 범위의 상속 중첩 타입**
    - **키워드 표 이름과 같은 이름의 모듈 타입**(모듈 타입이 이김)
    - `using X::Y;`
  - 평가기 경계: 128비트, 음수 시프트, 0으로 나눔
- **생성 검사 음성 시험**
  - 가림으로 해석과 실제 형식이 다름(`IsSameV`)
  - 추상 지정 누락
  - extent 불일치
  - Binds enum 빠진 열거자, **값이 같은 열거자 별칭**(중복 case 없이 통과)
  - 비리플렉션 집합체에 `ObjectRef` 추가
  - 비집합체 멤버 추가(미러 불일치)
  - **전방 선언만 보이는 NATIVE pointer**(`ROCKS_NATIVE_POINTEE` 없음 → 오류)
  - WorldOnly 지정 누락
- **shadow 비교(HP5)는 빌드 시험이다.**

## 11. 결정

| 번호 | 결정 | 근거 |
|---|---|---|
| HPD1 | 앞단은 리플렉션 헤더만 읽는 자체 파서다 | 사용자 결정. 비용의 근원(MetaCompilerSpeed 1.4절) |
| HPD2 | 의미 검사는 생성 코드의 static_assert·템플릿 형질로 본 컴파일이 한다 | UE 구조. 본 컴파일은 어차피 돈다 |
| HPD3 | 형식은 Core 키워드 표(namespace 이름, 플랫폼별 정규 철자) + 리플렉션 타입 이름. 표는 생성 검사로 확인한다 | UE 키워드 표·TypeRedirects |
| HPD4 | 이름 찾기는 C++ 비한정 이름 규칙(자기·base·바깥 클래스·namespace)이고, 모든 슬롯에 생성 `IsSameV` 검사가 필수다 | 파서가 못 보는 가림을 본 컴파일이 잡는다 |
| HPD5 | 추상 클래스는 `Abstract` 지정자 필수 + 생성 static_assert | UE `UCLASS(Abstract)` |
| HPD6 | 열거자 값은 정수 상수식 평가기, 배열 크기는 리터럴 또는 `ROCKS_CONSTANT`. 둘 다 생성 static_assert로 확인한다 | descriptor에 값이 필요하다(M) |
| HPD7 | 비리플렉션 NATIVE 값 레코드의 형질은 본 컴파일이 빌드마다 판정한다. 집합체는 자동 유도, 비집합체는 `ROCKS_NATIVE_MEMBERS` 미러 대조, 서드파티는 `ROCKS_NATIVE_OPAQUE`다 | 원칙 4. 선언이 멤버 변화에 뒤처지면 그 빌드에서 깨진다 |
| HPD8 | WorldOnly 요구는 NATIVE 멤버 지정자로 메타 때 적고, 생성 검사로 확인한다 | descriptor 형질(M)이 리플렉션 헤더(메타 key 안)에서만 나온다 |
| HPD9 | 게임 조합 재실행과 생성 헤더별 검증 컴파일을 없앤다. 검증 체인이 게임 타깃을 빌드한다 | UE도 하지 않는다. 에디터 타깃만 빌드할 때의 오류 지연은 체인이 막는다 |
| HPD10 | 리플렉션 본문의 모르는 매크로 문장과 인식하지 못한 조건 블록은 오류다 | 파서가 못 보는 멤버를 막는다(UE보다 엄격) |
| HPD11 | 전환은 shadow 비교(HP5) 차이 0 뒤에 한다 | 메타 증분 on과 같은 방식 |
| HPD12 | 셰이더 파라미터는 이번 범위 밖(HP8) | 레이아웃 값이 메타 때 필요하고 비용이 작다(6초) |
| HPD13 | NATIVE raw pointer 대상은 리플렉션 클래스면 메타 때 거부, 그 밖의 비키워드 대상은 `ROCKS_NATIVE_POINTEE` 선언이 필요하다 | 완전성이 문맥마다 달라 일반 static_assert로 판정할 수 없다. 선언 자리는 완전하다 |
| HPD14 | Binds enum 미러 완전성은 생성 `switch`(값마다 case 하나, default 없음)와 경고를 오류로 보는 빌드로 확인한다 | C++23으로 실제 enum의 열거자를 셀 수 없다. `-Wswitch`가 그 일을 한다 |
| HPD16 | 생성 코드에 clang-format을 돌리지 않는다(MetaCompilerSpeed MCD6·MCS1 대체) | 메타 단계의 가장 큰 구간이다(47초 순차, 병렬에선 110초 CPU). UE UHT도 출력을 서식하지 않는다. 생성물은 사람이 고치지 않고 본 컴파일만 읽는다. 생성기가 줄 단위 출력을 내므로 디버깅 때 읽을 수 있다 |
| HPD15 | HP5 차이 0 뒤 **로컬 빌드 기본을 먼저 새 앞단으로** 바꾸고(HP5b), clang 검사(정규 형식 탐침·NATIVE 닫힘·raw pointer 탐침·Binds·게임 조합)는 HP4가 생성 검사로 옮길 때까지 검증 체인·CI의 shadow 빌드가 한다. 그동안 로컬 header 빌드는 그 검사를 하지 않고, 위반은 체인에서 드러난다(게임 조합 지연과 같은 구조 — HPD9) | 사용자 지시(2026-12-02 — 빌드 시간 단축 최우선, 빌드마다 메타가 수십 분을 써 다른 작업을 막는다)에 따른 권장안. 검사는 빠지지 않고 자리만 체인으로 옮긴다 |
| HPD17 | 로컬에서는 바뀐 모듈만 대조할 수 있다(HP5c). 기준은 부르는 쪽이 리비전으로 준다 | 브랜치 이름을 빌드에 적지 않는다. 버린 대안: 대조한 결과를 입력 해시로 기억해 건너뛰기(첫 실행과 MetaCompiler가 바뀔 때마다 모두 돈다), 바뀐 모듈에 직접 기대는 모듈까지 대조(World·ObjectRuntime처럼 많이 쓰는 모듈의 헤더 하나로 수십 모듈이 돌아 전체 대조와 다를 것이 없다. 그 모듈의 헤더는 그대로라 두 앞단이 갈릴 곳은 import한 타입의 종류·이름·모듈이 바뀐 때뿐이고, 그것은 CI의 전체 대조가 본다) |

## 12. 버린 대안

- **clang을 유지하고 JSON만 줄이기**(MetaCompilerSpeed MCS3): 사용자 결정으로 버렸다. clang 버전 결속과 TU 전체 파싱 비용이 남는다.
- **clang 플러그인으로 필요한 선언만 덤프:** C++ 플러그인이 clang 판(21·22)에 묶이고 TU 전체를 파싱한다.
- **NATIVE 값 형질을 선언만 받고 정직성은 검증 체인 clang으로**(개정 1): 선언이 거짓이 된 빌드가 GC 안전 보증 없이 지나간다(원칙 4 위반).
- **NATIVE pointer를 생성 소스의 `!IsBaseOfV`로**(개정 1): 생성 소스는 비리플렉션 대상의 헤더를 모르므로 전방 선언 문맥이라 판정할 수 없다.
- **UHT처럼 모르는 매크로를 휴리스틱으로 건너뛰기, namespace 마지막 두 토큰만 보기:** 멤버를 조용히 놓치거나 다른 타입을 잘못 잇는다.

## 13. 위험

- 집합체 멤버 열거(6.3절)는 C++17 기법이라 base가 있는 집합체·참조 멤버·배열 멤버의 경계가 있다. 그런 레코드는 `ROCKS_NATIVE_MEMBERS`를 쓴다. HP4 시험이 경계를 고정한다.
- Core 키워드 표의 플랫폼별 정규 철자가 지금 clang desugar와 다르면 descriptor가 달라진다. HP5 shadow 비교를 플랫폼마다 돌린다(Windows 먼저, Linux·Android는 CI).

## 14. 다른 문서 개정(HP6 때 함께)

- [리플렉션 기반](ReflectionFoundations.ko.md):
  - 48행 "합성 번역 단위를 Clang에 준다" → 이 문서
  - 형식 철자 규칙(키워드 표), `Abstract` 필수, `ROCKS_CONSTANT`
  - NATIVE 형질(`ROCKS_NATIVE_MEMBERS`·`ROCKS_NATIVE_OPAQUE`·`ROCKS_NATIVE_POINTEE`·`ROCKS_NATIVE(WorldOnly)`)
- [리플렉션 확장](ReflectionExtensions.ko.md): Binds·Within 해석(정규 철자 → 완전 한정 철자 + 생성 검사).
- [리플렉션 생성 소스](ReflectionGeneratedSources.ko.md): 게시 전 검증 컴파일 삭제, 생성 검사 목록.
- [Clang 버전 지원](ClangVersionSupport.ko.md) 4절: 리플렉션에서 빠지고 셰이더 파라미터에만 남는다(HP8까지).
- [빌드 결과 재사용](BuildReuse/README.ko.md) 2.4절: 의존 기록이 depfile이 아니라 헤더·descriptor 목록이다.
- [MetaCompiler 속도 개선 계획](MetaCompilerSpeed.ko.md): MCS2·MCS3 폐기와 MCS4 재검토가 이 문서를 가리킨다.
