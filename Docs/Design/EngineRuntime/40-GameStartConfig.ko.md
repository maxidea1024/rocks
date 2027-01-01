# 엔진 런타임 — 40. 게임 시작 설명(SP-GM1)

[목차](README.ko.md)

## 40. 게임 시작 설명(SP-GM1)

설계일 2026-12-14(개정 6 2026-12-24 — 레벨 패키지를 여는 공용 맵 `LevelPackageMap`(ERD230), 지형 TN12a4가 쓴다, 리뷰 반영 개정 1 — 같은 날, 개정 2 2026-12-16 — `ScriptWorldSubsystem`을 catalog에 올림, [ScriptRuntime 32.93절](../ScriptRuntime/35-EI6f.ko.md) f-D1, 개정 3 2026-12-26 — 빠져 있던 `EnvQueryManager`를 catalog에 올림, 개정 4 2026-12-26 — `EqsTestSubsystem`을 올리고 `AiSystem`과 `EnvQueryManager`를 편집 World에도 만듦, 개정 5 2026-12-26 — `BehaviorTreeDebugSubsystem`을 올림). [Strata Tryout](../RocksStrata/35-Tryout.ko.md)의 선행 작업 SP-GM1(STD178)이다.

게임 실행 파일과 Tryout이 **같은 설명**으로 `GameInstanceConfig`(18.6절)를 만들게 하는 것이 목표다. 이 장은 그 재료 셋을 정한다:

- 프로젝트 맵·클래스 설정
- 모듈이 내놓는 Subsystem 목록
- 둘을 묶는 공용 함수

이 장을 쓸 때는 Sandbox만 `GameInstanceConfig`를 손으로 만들고, Tryout은 빈 설명(설정 문맥 없음)으로 돌았다.

UE 기준은 5.8(로컬 클론 `f45729c0b`)이다. 경로 약어:

- `GMS` = `Engine/Source/Runtime/EngineSettings/Classes/GameMapsSettings.h`
- `ESM` = `…/EngineSettings/Private/EngineSettingsModule.cpp`
- `GE` = `Engine/Source/Runtime/Engine/Private/GameEngine.cpp`
- `UE` = `Engine/Source/Runtime/Engine/Private/UnrealEngine.cpp`
- `PL` = `Engine/Source/Editor/UnrealEd/Private/PlayLevel.cpp`
- `SC` = `Engine/Source/Runtime/Engine/Private/Subsystems/SubsystemCollection.cpp`

**범위 밖.**

- 맵 접두사별 Director(`GameModeMapPrefixes`·`GameModeClassAliases`).
- 전환 맵(`TransitionMap`).
- 화면 나누기(`bUseSplitScreen` 등).
- 실행 중 모듈 적재에 따른 Subsystem 동적 추가(16.3절 — 모듈 로더 ML6 뒤).
- EngineSubsystem 목록(`EngineConfig::subsystems`). 지금처럼 호스트가 정한다.

### 40.1 UE 5.8 사실

- **맵·모드 설정**은 `UGameMapsSettings`(EngineSettings 모듈, `config=Engine`, Project Settings의 Maps & Modes)다. 시작에 쓰는 칸:
  - `GameDefaultMap`·`ServerDefaultMap` — `FSoftObjectPath`(`GMS:208–213`)
  - `GlobalDefaultGameMode`·`GlobalDefaultServerGameMode` — `FSoftClassPath`, `MetaClass=GameModeBase`(`GMS:216–224`)
  - `GameInstanceClass` — `FSoftClassPath`, `MetaClass=GameInstance`(`GMS:202–203`)
- **클래스 값**은 경로 문자열로 저장하고 쓸 때 해석한다(`FSoftClassPath`). 설정을 읽을 때는 클래스가 아직 없어도 된다.
- **기본 맵:** 전용 서버면 `ServerDefaultMap`, 아니면 `GameDefaultMap`이다. 서버 맵이 비어도 게임 맵으로 대신하지 않는다(`ESM:92–109`).
- **기본 GameMode:** 전용 서버이고 `GlobalDefaultServerGameMode`가 유효하면 그것, 아니면 `GlobalDefaultGameMode`다(`ESM:111–117`).
- **GameInstance 클래스:** 게임(`GE:1256–1262`)과 PIE(`PL:2998–3007`)가 같은 `GameInstanceClass`를 읽는다. 못 읽을 때는 둘 다 `UGameInstance`로 계속하지만 동작이 다르다:
  - 게임은 Error 로그를 남긴다.
  - PIE는 로그 없이 대신한다(`PL:3001–3007`).
- **LocalPlayer 클래스**는 맵 설정이 아니라 `UEngine::LocalPlayerClassName`이다.
  - 자리: `[/Script/Engine.Engine]`, Project Settings > Engine > General Settings > Default Classes(`Engine/Classes/Engine/Engine.h:814`).
  - `UGameInstance::CreateLocalPlayer`가 그 클래스로 만든다(`Engine/Private/GameInstance.cpp:896`).
  - 못 읽으면 `LoadEngineClass`가 Error 로그 뒤 `ULocalPlayer`로 계속한다(`UE:3412–3416`).
- **Subsystem**은 목록을 따로 두지 않는다. 묶음이 초기화될 때 Base 클래스의 파생 클래스를 리플렉션으로 모두 찾아 만든다(`SC:242–257`). 그래서 게임과 PIE가 같은 Subsystem 집합을 본다.
  - 모듈 적재·해제를 지켜보며 살아 있는 묶음에 더하고 빼는 것은 `UDynamicSubsystem` 파생(Engine·Editor Subsystem)뿐이다(`SC:697–722`).
  - World·GameInstance·LocalPlayer Subsystem은 묶음 초기화 때 적재된 클래스로 정해진다.

### 40.2 결정

| ID | 결정 | 이유 |
|---|---|---|
| ERD131 | **맵·모드 설정은 기존 `MapsSettings`(LevelAssets, Section "Maps")에 더한다.** 칸은 `gameDefaultMap`·`serverDefaultMap`(레벨 패키지 경로 `/Game/...`), `globalDefaultDirector`·`globalDefaultServerDirector`, `gameInstanceClass`다. 저장은 프로젝트 층 `Engine.json5`다 | UE `UGameMapsSettings` 한 클래스에 맞춘다. Strata 38장이 같은 struct에 `editorStartupLevel`을 이미 두었다. Rocks 이름은 GameMode → Director(2절 명칭)다 |
| ERD132 | **LocalPlayer 클래스는 Gameplay 설정 `GameplayClassesSettings`(Branch Engine, Section "DefaultClasses")의 `localPlayerClass`다.** Gameplay 모듈의 `RegisterSettings`가 등록한다 | UE `LocalPlayerClassName`은 맵 설정이 아니라 Engine 일반 설정의 Default Classes에 있다. 같은 자리에 들어갈 다른 기본 클래스(뷰포트 클라이언트 등)는 생길 때 이 struct에 더한다 |
| ERD133 | **설정의 클래스 값은 문자열(타입 도구 이름 또는 TypeId 텍스트)이고, Engine 시작 때 엔진 TypeRegistry로 해석한다.** 세부는 아래 목록 | UE `FSoftClassPath`와 같은 이유다. 아래 목록 |
| ERD134 | **해석 실패는 시작 실패다.** 미등록은 `NotFound`, 이름 형식·클래스 아님·Base 파생 아님은 `InvalidArgument`다. Error 로그 한 줄(칸 이름·값·이유)을 남기고 `OnEngineStart`가 그 오류로 실패한다. 엔진 초기화 실패이므로 만든 것이 없다 | UE는 게임·LocalPlayer에서 Error 로그 뒤, PIE에서 로그 없이 기본 클래스로 계속한다(40.1절). Rocks는 조용한 대체를 하지 않는다. 설정이 가리킨 게임과 다른 게임이 도는 것보다 시작하지 않는 것이 낫다(문서화된 차이) |
| ERD135 | **Subsystem 목록은 모듈이 내놓는 catalog에서 모은다.** 세부는 아래 목록 | UE는 묶음 초기화 때 적재된 모든 Subsystem 클래스를 만든다(`SC:242–257`). Rocks Subsystem은 리플렉션 클래스가 아니라 설명(`SubsystemType` — 함수 포인터)이다. 그래서 "적재된 모듈의 Subsystem 전부"를 모듈 등록으로 같게 만든다. 아래 목록 |
| ERD136 | **공용 함수는 Gameplay `BuildGameStartConfig(sources, GameStartConfig& out)`다.** 세부는 아래 목록 | 게임 실행 파일과 Tryout이 같은 함수를 부르면 같은 설정에서 같은 게임이 시작된다(STD178). 아래 목록 |
| ERD230 | **레벨 패키지를 여는 맵은 Gameplay `LevelPackageMap(path, options)`가 만든다.** `BuildGameStartConfig`는 맵 이름이 차 있으면 이것으로 `defaultMap`을 채운다. 세부는 아래 목록 | UE는 맵 이름만 주면 `LoadMap`이 레벨 패키지를 연다. 여는 순서(`PrepareLevelNow` 다음 `AdoptPreparedLevel`)를 게임마다 다시 쓰면 주 Level 예약이나 오류 처리가 갈린다. 아래 목록 |

**ERD133 세부.**

- `GameInstanceConfig`에 이름 칸 `gameInstanceClass`·`localPlayerClass`·`defaultDirectorClass`(StringView)를 더한다. `GameInstanceClient::OnEngineStart`가 GameInstance를 만들기 전에 해석한다.
- 빈 이름 칸은 지정 안 함이다. 이때는 TypeId 칸을 쓴다.
- `none`(대소문자 무시)은 명시적 기본 클래스다. 이름 칸이 차 있는 것으로 센다.
- TypeId 칸과 이름 칸이 함께 차 있으면 `InvalidArgument`다.
- 해석 규칙은 ClassRef 텍스트와 같은 공용 함수 `ParseClassReferenceText`(ObjectRuntime `Object/ClassRef.h`)다:
  - `none`은 비움이다.
  - TypeId 텍스트(36자 또는 32자 소문자 16진수)는 그 TypeId다.
  - 그 밖은 타입 도구 이름이다.
  - 등록 여부·클래스인지·Base 파생인지를 본다.
  - 등록되지 않은 `defaultDirectorClass`는 엔진 계약 `PendingClassSource`에 한 번 더 묻는다. Sparks 클래스는 첫 World에서 등록되기 때문이다(ScriptRuntime 54.8절 11c-D4).
- 설정 문맥에서 해석하지 않는 이유: 설정 문맥(HostSettings)의 TypeRegistry는 엔진 TypeRegistry가 아니다. 거기에는 `RegisterSettings`를 가진 모듈의 타입 closure만 있다(`HostSettings.cpp:211–262`). 그 밖의 게임 모듈 클래스와 호스트가 `EngineConfig::registerTypes`로 올리는 native 클래스는 없다. 그래서 `ClassRef<Base>` 칸은 설정 파일을 읽을 때 해석할 수 없다.
- ReflectionText의 ClassRef 텍스트 해석(`TextScalar.cpp` `ParseClass`)을 공용 함수로 옮겨 규칙을 하나로 둔다.

**ERD135 세부.**

- World 모듈이 `WorldSubsystemCatalog`를, Gameplay 모듈이 `GameInstanceSubsystemCatalog`·`LocalPlayerSubsystemCatalog`를 모듈 수명 동안 호스트 서비스(`HostServices`)로 올린다.
- 모듈은 자기 `Startup`에서 자기 Subsystem 설명을 `Add`하고, `Shutdown`에서 받은 token으로 `Remove`한다.
- `GameInstanceConfig::moduleSubsystems`가 참이면 `OnEngineStart`가 `engine.Modules()`의 서비스 표에서 세 catalog를 읽는다. 설정 목록 뒤에 catalog 목록을 붙여 client 소유 배열(`services_`)에 둔다.
- 거짓(기본)이면 지금처럼 설정 목록만 쓴다. Sandbox·기존 시험이 그렇다.
- World·Gameplay가 catalog를 가지므로 Physics 같은 엔진 모듈이 Gameplay에 의존하지 않는다.
- Engine Subsystem도 같다: Engine 모듈이 `EngineSubsystemCatalog`를 올리고 `EngineConfig::moduleSubsystems`가 참이면 `Engine::Initialize`가 설정 목록 뒤에 붙인다. 목록에 같은 형식이 두 번 있으면 `InvalidArgument`다. 필수 의존이 목록에 없는 형식은 Info 한 줄을 남기고 건너뛴다(EI9c2d — [Sparks 출시](../SparksRelease.ko.md) 7.7절).
- 수집을 `OnEngineStart`에 두는 이유: 게임 실행 파일은 `Engine::Initialize`가 엔진 묶음을 스스로 시작한다(`Engine.cpp` StartEngineGroup). 그래서 설명을 만드는 시점에는 catalog가 아직 없다.

**ERD136 세부.**

- 입력: 설정 문맥(선택)·`NetMode`·엔진·프로젝트·플러그인 폴더를 받는다.
- 채우는 것: 맵·Director·클래스 이름·`moduleSubsystems = true`·액션 이름 폴더.
- 결과 `GameStartConfig`가 문자열을 소유하고, 그 안의 `GameInstanceConfig`가 그것을 가리킨다(복사 금지).
- 맵의 `prepare`와 `populate`는 `LevelPackageMap`의 것이다(ERD230). 맵 이름이 비면 둘 다 null이다. 다른 방식으로 채우는 호출자는 `defaultMap`을 통째로 바꾼다(Tryout은 복제한 본문, 코드로 만드는 맵은 자기 함수).
- 실패는 모두 함수 안에서 Error 로그 한 줄로 남긴다. 설정 struct 없음은 struct·모듈 이름을, 그 밖(할당 실패 등)은 단계 이름과 오류 이름을 적는다. 호출자는 따로 기록하지 않는다(Strata 요청, 2026-12-15).
- Gameplay는 `MapsSettings` 때문에 LevelAssets에 비공개로 의존한다. 의존 방향은 LevelAssets → EngineAssets → Engine → World이고 Gameplay → World·Engine이라 순환이 없다.

**ERD230 세부.**

- `ROCKS_GAMEPLAY_API MapDesc LevelPackageMap(StringView path, StringView options = {}) noexcept`(`Gameplay/LevelPackageMap.h`). `name`이 `path`이고 나머지 칸은 기본값이다. `path`와 `options`는 빌린 값이다(`MapDesc`의 규칙 그대로).
- 상태가 없다. 여는 함수는 World의 이름(`OpenWorld`가 맵 이름을 준다)에서 경로를 읽는다. 그래서 미룬 `OpenWorld` 요청이 context의 수명을 신경 쓰지 않는다.
- `prepare`: World의 `LevelLoader`가 쓰는 `AssetManager`에서 `FindByPath`로 에셋을 찾고, 주 Level로 `PrepareLevelNow`를 부른다. `populate`: 준비한 Level을 `AdoptPreparedLevel`로 편입한다.
- 쿠킹한 매니페스트와 에디터 에셋 소스 둘 다에서 같은 함수다(`AssetManager::FindByPath`가 소스에 먼저 묻는다).
- 오류: World에 `LevelLoader`가 없으면 `NotFound`, `AssetManager`가 없으면 `Unsupported`, 경로의 에셋이 없으면 `NotFound`(모두 Error 로그). 그 밖은 `PrepareLevelNow`와 `AdoptPreparedLevel`의 오류다. 어느 쪽이든 `OpenWorld`가 World를 정리한다.
- 맵 이름만으로 여는 이동(`GameInstanceConfig::resolveMap`)에 기본으로 걸지 않는다. 콘솔이나 접속한 서버가 준 이름을 받을지는 게임과 네트워킹이 정한다. 걸 때는 이 함수를 그대로 돌려주면 된다.

### 40.3 구조

**ObjectRuntime `Object/ClassRef.h`.**

- `enum class ClassReferenceTextFailure : uint8 { None, NotATypeName, UnknownClass, NotAClass, NotDerived }`.
- `Result<TypeId> ParseClassReferenceText(TypeRegistry& types, StringView text, TypeId base, ClassReferenceTextFailure* failure = nullptr) noexcept`. `none`은 `TypeId{}` 성공이다.
- 오류:

  | 경우 | 오류 | failure |
  |---|---|---|
  | 이름도 TypeId 텍스트도 아님(빈 문자열 포함) | `InvalidArgument` | NotATypeName |
  | 미등록 | `NotFound` | UnknownClass |
  | struct·enum 레코드 | `InvalidArgument` | NotAClass |
  | Base 파생 아님 | `InvalidArgument` | NotDerived |
  | 그 밖 조회 오류 | 그대로 | — |

- Deprecated 클래스는 경고 없이 받는다(ClassRef 값 판정과 같다).
- native 여부는 보지 않는다. native 클래스(`ROCKS_NATIVE_TYPE`)는 도구 이름이 없어 TypeId 텍스트로만 가리킬 수 있다.
- ReflectionText `ParseClass`는 이 함수를 부르고 실패 종류를 지금의 진단 문구로 바꾼다(동작 그대로).

**LevelAssets `MapsSettings`(ERD131).**

- 범주 Default Maps: `gameDefaultMap`("Game Default Map"), `serverDefaultMap`("Server Default Map", 고급).
- 범주 Default Modes: `globalDefaultDirector`("Default Director"), `globalDefaultServerDirector`("Global Default Server Director", 고급).
- 범주 Game Instance: `gameInstanceClass`("Game Instance Class").
- 모두 `String`이다(빈 값 = 지정 안 함). Help는 UE 설명을 옮기고, 클래스 칸 Help에 "type tool name or TypeId"를 적는다.

**Gameplay `GameplayClassesSettings`(ERD132).**

- `ROCKS_STRUCT(Settings(Branch = "Engine", Section = "DefaultClasses"), DisplayName = "Default Classes")`, 범주 Default Classes: `localPlayerClass`("Local Player Class"), `defaultLevelScriptClass`("Default Level Script Class" — 에디터가 새 레벨 스크립트의 기반으로 읽는다. 게임은 읽지 않는다. [LevelScript](../LevelScript/README.ko.md) LD20).
- Gameplay 모듈 수명 객체(`GameplayModule`)를 `DefaultModuleImplementation`에서 고유 클래스로 바꾸고 `RegisterSettings`를 둔다.
- 호스트 전제(38장 STD205와 같다): Gameplay를 싣는 호스트는 HostSettings에 Gameplay 모듈을 포함한다. 포함하지 않은 호스트가 "DefaultClasses" 섹션이 든 `Engine.json5`를 읽으면 모르는 섹션(UnknownSection) 진단이다.

**`GameInstanceConfig` 이름 칸(ERD133).**

- `StringView gameInstanceClass`·`localPlayerClass`·`defaultDirectorClass`.
- `GameInstanceClient`는 `OnEngineStart` 맨 앞에서 해석한다. 해석한 TypeId는 client 소유 `detail::GameInstanceServices`(`gameInstanceType`·`localPlayerType`·`defaultDirectorType`)에 둔다. GameInstance 생성·LocalPlayer 생성·맵 Director 기본은 그 값을 본다.
- 해석 Base는 `GameInstance`·`LocalPlayer`·`GameDirector`다.
- 엔진 묶음을 다시 시작하면 `OnEngineStart`가 다시 해석한다.

**World `World/SubsystemCatalog.h`(ERD135).**

- `template <class Base> class SubsystemCatalog`:
  - `Add(StringView owner, Span<const SubsystemType<Base>> types) → Result<SubsystemCatalogToken>`. 설명은 정적 수명이라 Span을 빌린다. owner는 진단용 모듈 이름이고 복사한다.
  - `Remove(SubsystemCatalogToken)`. 모르는 token은 Warning이다(Fatal 아님).
  - `Collect(Array<SubsystemType<Base>>& out) const`. Add 순서로 내놓는다(모듈 시작 순서 = 의존 순서).
  - `OwnerOf(SubsystemKey) → StringView`(진단 — 없으면 빈 값), `OfferCount()`, `Kind()`(catalog 이름 "World"·"GameInstance"·"LocalPlayer").
- `template <class Catalog> class SubsystemCatalogOffer`: 모듈 수명 객체가 쥐는 도우미다. `Offer(Catalog* catalog, StringView owner, Span<const Catalog::Type> types)`는 catalog가 null이면 Error·`NotFound`, 아니면 `Add`하고 token을 쥔다. `Withdraw()`(소멸자도 부른다)가 `Remove`한다. 모듈은 `Startup`에서 `context.Services().Find<Catalog>()`를 넘긴다(그래서 World 공개 헤더가 ModuleLoader에 의존하지 않는다. 올리는 모듈은 ModuleLoader를 본다 — Engine 공개 의존으로 보이지 않는 World·Physics·Navigation은 비공개 의존을 더한다). 이미 올렸는데 다시 `Offer`하면 Error·`InvalidArgument`다.
- `Add` 오류:
  - 같은 Span 안 키 중복: `InvalidArgument`와 Error 로그.
  - 다른 등록(같은 owner 이름의 두 번째 Add 포함)이 이미 올린 키: `AlreadyExists`와 Error 로그(두 owner 이름).
  - 오류면 아무것도 올리지 않는다.
- 소멸 때 남은 항목은 owner마다 Warning이다.
- 스레드: 모듈 로더 스레드(게임 스레드) 전용이다. 두 Engine이 같은 로더를 쓰면 같은 catalog를 읽는다. 각자 `OnEngineStart` 때 복사하므로 그 뒤 catalog가 바뀌어도 이미 시작한 Engine은 그대로다.
- `class WorldSubsystemCatalog final : public SubsystemCatalog<WorldSubsystem>`(호스트 서비스 키 `ROCKS_DECLARE_HOST_SERVICE`). World 모듈 `Startup`이 만들어 올리고 `Shutdown`이 뗀다. Engine 모듈의 대기 작업 등록소와 같은 모양이다.

**Gameplay catalog.** `GameInstanceSubsystemCatalog`·`LocalPlayerSubsystemCatalog`(같은 템플릿)이다. Gameplay 모듈 `Startup`이 올린다.

**`OnEngineStart` 수집(ERD135).** 세 목록은 client 소유 `detail::GameInstanceServices`의 배열(`worldSubsystems`·`instanceSubsystems`·`localPlayerSubsystems`)이다. `OnEngineStart`가 매번 비우고 설정 목록을 넣으며, GameInstance Subsystem 초기화와 `CreateLocalPlayer`가 설정 Span 대신 이 배열을 본다. `moduleSubsystems`가 참일 때:

1. catalog 셋 중 하나라도 없으면 `NotFound`와 Error 로그(빠진 catalog 이름)다. `engine.Modules()`가 없을 때도 같다.
2. 설정 목록과 catalog 목록에 같은 키가 있으면 `InvalidArgument`와 Error 로그(이름·owner)다. 겹침을 조용히 하나로 합치지 않는다. 그대로 두어도 World 생성 때 `SubsystemCollection`의 정렬이 키 중복을 `InvalidArgument`로 막는다(`World/Subsystem.h` Sort). 여기서 먼저 막는 것은 시작 때 한 번, owner 이름을 담은 로그로 알리기 위해서다.
3. catalog 항목의 필수 의존(`dependencies`)이 합친 목록에 없으면 `InvalidArgument`와 Error 로그(항목·owner — 빠진 의존은 키뿐이라 이름을 알 수 없다)다. 그대로 두면 모든 World 생성이 정렬의 "목록에 없는 필수 의존"(`InvalidArgument` — 선언 오류)으로 실패한다. 여기서 먼저 막는 이유는 2와 같다.
4. 설정 목록끼리의 키 중복·빠진 필수 의존은 지금처럼 World 생성이 `InvalidArgument`로 실패한다(바꾸지 않는다). 의존 Subsystem이 `shouldCreate`로 만들어지지 않은 경우만 `SkippedSubsystem`(MissingDependency) 진단이다.
5. `GameplayWorldSubsystem`은 catalog에 올리지 않는다. 지금처럼 client가 합친 목록에 없을 때 끝에 붙인다.
6. 정한 목록은 `GameInstanceClient::WorldSubsystemTypes()`·`InstanceSubsystemTypes()`·`LocalPlayerSubsystemTypes()`로 읽는다(진단·시험 — 시작 전에는 빈다). 다음 `OnEngineStart`까지 그대로다. Engine 종료 뒤에도 비우지 않는다 — Editor·Inactive World가 Shutdown까지 World 목록 Span을 쥐기 때문이다.

**엔진 모듈의 World Subsystem(ERD135).**

- 모듈 수명 객체의 `Startup`이 서비스 표에서 `WorldSubsystemCatalog`를 찾아 자기 설명을 올리고, `Shutdown`이 뗀다.
- 찾지 못하면 Error·`NotFound`다. World에 의존하므로 계약 위반이다.
- 대상과 판정(UE처럼 적재된 것은 모두 넣되, 호스트 연결이 꼭 있어야 하는 것만 뺀다):

| Subsystem(이름) | 모듈 | 만드는 World | 의존 | 호스트 연결이 없을 때 | catalog |
|---|---|---|---|---|---|
| `PhysicsWorldSubsystem`("Physics") | Physics | Inactive 외 | 없음 | 설정이 없으면 기본값 | 넣음 |
| `BodyMaterialResolverSubsystem`("BodyMaterialResolver") | WorldIntegration | 소유자 기본 판정(16.4절) | `ComponentAssetLoader` 필수 | — | 넣음 |
| `ParameterCollectionSubsystem`("ParameterCollections") | WorldIntegration | 기본 판정 | 없음 | 에셋 관리자가 없으면 쓰기와 읽기가 `Unsupported`다(MaterialSystem 9.8절) | 넣음 |
| `RenderSceneSubsystem`("RenderScene") | WorldIntegration | 기본 판정 | 없음 | `RenderSceneEngineSubsystem`이 없으면 장면 연결 없이 돈다 | 넣음 |
| `AudioWorldSubsystem`("Audio") | EngineAudio | 기본 판정 | 없음 | `AudioEngineSubsystem`이 없으면 빈 handle이다. 소리를 내려면 호스트가 `EngineConfig::subsystems`에 `AudioEngineSubsystem`을 둔다 | 넣음 |
| `ComponentAssetLoader` | EngineAssets | 기본 판정 | 없음 | `EngineAssetsSubsystem`이 없으면 적재 없이 돈다 | 넣음 |
| `NavigationWorldSubsystem`("Navigation") | Navigation | Game·Tryout·Editor | 없음 | 설정이 없으면 기본값 | 넣음 |
| `LineBatchSubsystem`("LineBatch") | World | 기본 판정 | 없음 | — | 넣음 |
| `DebugTextSubsystem`("DebugText") | World | 기본 판정 | 없음 | — | 넣음 |
| `AiSystem` | Ai | Game·Editor·Tryout·Preview | 없음 | — | 넣음 |
| `AiPerceptionSystem` | Ai | Game·Tryout·Preview | 없음 | 설정이 없으면 기본값 | 넣음 |
| `EqsTestSubsystem`("EqsTest") | Ai | Game·Editor·Tryout·Preview | 없음 | `ComponentAssetLoader`가 없으면 질의를 로드하지 못한다 | 넣음(AiRuntime 16.1절) |
| `BehaviorTreeDebugSubsystem`("BehaviorTreeDebug") | Ai | Game·Tryout·Preview | 없음 | — | 넣음. Release에는 생기지 않는다(AiRuntime 17.2절) |
| `EnvQueryManager` | Ai | Game·Editor·Tryout·Preview | 없음 | 설정이 없으면 기본값 | 넣음(개정 3 — 그 전에는 빠져서 엔진으로 시작한 게임의 EQS 질의가 모두 시작하지 못했다) |
| `LevelLoader` | LevelAssets | 기본 판정 | 없음 | `EngineAssetsSubsystem`이 없으면 에셋 연결 없이 돈다 | 넣음 |
| `PrefabSubsystem`("Prefab") | Prefab | Game | 없음 | `EngineAssetsSubsystem`이 없으면 에셋 연결 없이 돈다 | 넣음 |
| `StateTreeDebugSubsystem`("StateTreeDebug") | GameplayStateTree | Game·Tryout·Preview(Release 구성에서는 만들지 않음) | 없음 | — | 넣음(StateTree 14.7절) |
| `ScriptWorldSubsystem`("Script") | ScriptWorld | Game·Tryout | 없음 | 바깥 조회 창이 `ScriptSession`을 주지 않으면 만들지 않는다(`shouldCreate` — GameOnly이고 바깥 `ScriptSession`이 있을 때만) | **넣음**(개정 2 — ScriptRuntime 32.93절 f-D1). 이전에는 뺐고 호스트가 `worldSubsystems`로 직접 넣었다. 지금은 `ScriptGameSubsystem`을 Engine Subsystem으로 둔 호스트(게임·Tryout)의 World에만 생긴다 |

모든 World 종류에서 문제없는지 GM1b 구현 때 각 `Initialize`를 다시 확인한다. 표와 다르면 이 표를 먼저 고친다.

**Gameplay `Gameplay/GameStartConfig.h`(ERD136).**

- `struct GameStartSources`:
  - `const config::ConfigContext* settings = nullptr`
  - `NetMode netMode = NetMode::Standalone`
  - `StringView engineDirectory`·`projectDirectory`
  - `Span<const StringView> pluginDirectories`
- `class GameStartConfig`:
  - `GameStartConfig()`는 Gameplay 모듈의 기본 할당자를 쓴다(쓰는 쪽이 할당자를 넘기지 않는다). `explicit GameStartConfig(Allocator&)`는 할당 실패 주입 시험·전용 할당자 호스트용이다. 복사·이동 금지다.
  - `GameInstanceConfig& Game()`·`const GameInstanceConfig& Game() const`.
  - 맵 이름·클래스 이름·액션 폴더 문자열을 소유한다.
  - `Game()`을 받은 client(`GameInstanceClient`의 설정 사본)가 살아 있는 동안 같은 `GameStartConfig`로 `BuildGameStartConfig`를 다시 부르면 안 된다. out을 비우는 순간 client가 쥔 StringView·Span이 매달린다. 다시 만들려면 새 `GameStartConfig`를 쓴다.
- `Result<void> BuildGameStartConfig(const GameStartSources& sources, GameStartConfig& out) noexcept`. out을 먼저 비운다. 채우는 것:
  1. **설정.** `settings`가 있으면 `FindSettings`로 `MapsSettings`·`GameplayClassesSettings`를 읽고, 없으면 기본값(빈 칸)이다.
     - `defaultMap`: 아래 이름의 `LevelPackageMap`이다(ERD230). 이름이 비면 빈 `MapDesc`다.
     - `defaultMap.name`: 전용 서버면 `serverDefaultMap`, 아니면 `gameDefaultMap`이다. UE처럼 대신하지 않는다.
     - `defaultDirectorClass`: 전용 서버이고 `globalDefaultServerDirector`가 차 있으면 그것, 아니면 `globalDefaultDirector`다.
     - `gameInstanceClass`, `localPlayerClass`.
     - `netMode` = sources 값.
  2. **Subsystem.** `moduleSubsystems = true`이고 목록 칸은 빈다. 수집은 `OnEngineStart`가 한다.
  3. **액션 이름 폴더.** 비어 있지 않은 폴더마다 `<폴더>/Config/InputActions`를 엔진 → 프로젝트 → 플러그인(넘긴 순서) 순으로 넣는다. InputActions 8.3절대로 모두 합치고 이름·id 충돌은 오류다(나중 폴더가 덮지 않는다).
- 오류:
  - 설정 문맥이 있는데 `MapsSettings` 또는 `GameplayClassesSettings`가 등록되지 않음: `NotFound`와 Error 로그(빠진 struct 이름). LevelAssets·Gameplay 모듈이 HostSettings에 없는 호스트다. 설정 문맥을 넘기지 않으면 된다.
  - 할당 실패: 그 오류(`OutOfMemory` 등).
  - 실패하면 out은 빈 상태다(반쯤 채운 칸을 남기지 않는다 — `moduleSubsystems`도 거짓).
- 맵이 비어도 실패하지 않는다. Tryout은 맵 이름을 덮는다. 게임은 `StartGameInstance`가 지금처럼 `InvalidArgument`다.
- 사용 예(Tryout):

  ```cpp
  GameStartConfig start;
  BuildGameStartConfig({&tryoutSettings, NetMode::Standalone, engineDir, projectDir}, start);
  args.game = start.Game();  // start는 세션보다 오래 산다
  ```

  Tryout은 지금 `settings = nullptr`로 돌므로 설정 문맥을 넘기도록 Strata가 바꾼다(GM1c 알림).

### 40.4 한계·UE와 다른 점

- **클래스 해석 실패는 시작 실패다**(ERD134). UE는 기본 클래스로 계속한다.
- **설정 화면의 클래스 칸은 문자열 입력이다.**
  - UE는 `MetaClass`로 클래스 선택 목록을 띄운다.
  - Rocks의 클래스 선택은 `ClassRef<Base>`의 기대 타입이 맡는다([편집기 메타데이터](../EditorMetadata/02-Vocabulary.ko.md) 101행). 설정 칸은 문자열이라 목록이 없다.
  - 문자열 칸에 Base 클래스를 알려 주는 표지(예: `ClassName(Base = "...")`)와 Strata 설정 화면의 선택 목록은 후속이다(Strata에 알린다).
- **Subsystem은 리플렉션 탐색이 아니라 모듈 등록이다**(ERD135).
  - 모듈이 올리지 않은 Subsystem은 목록에 없다.
  - 호스트 연결이 꼭 있어야 하는 `ScriptWorldSubsystem`은 catalog에 있지만, 바깥 `ScriptSession`이 없는 World에는 만들지 않는다(40.3절 표, 개정 2).
  - World·GameInstance·LocalPlayer Subsystem 집합이 묶음 초기화 때 정해지는 것은 UE와 같다(40.1절). 수집 시점이 `OnEngineStart`라서, 그 뒤 모듈이 바뀌어도 이미 시작한 Engine에는 반영되지 않는다.
- **Tryout World에는 아직 PrefabSubsystem이 없다.** `PrefabSubsystem`의 `shouldCreate`가 Game World만 받기 때문이다(Tryout은 PF5g 대기). 그때까지 Tryout과 게임의 World Subsystem 집합은 이만큼 다르다.
- **Sandbox는 손으로 만든 설명을 쓴다.** 도구라 설정의 맵 대신 자기 Director와 장면을 쓴다(21.5절). World Subsystem은 다른 게임처럼 모듈 catalog에서 모은다(`moduleSubsystems = true`, 개정 3). `--level=<경로>`는 `LevelPackageMap`으로 레벨을 연다.

### 40.5 단계

| 단계 | 내용 | 시험 |
|---|---|---|
| GM1a | `ParseClassReferenceText`(ObjectRuntime)와 ReflectionText `ParseClass` 이전, `MapsSettings` 칸, `GameplayClassesSettings`·Gameplay 모듈 `RegisterSettings`, `GameInstanceConfig` 이름 칸·`OnEngineStart` 해석(ERD131–ERD134) | `ClassRef_ParseText`, ReflectionText ClassRef 시험 회귀, `GameStart_ResolvesClassNames`, `GameStart_UnresolvedClassFailsStart`, `GameStart_HostSettingsReadsGameSections` |
| GM1b | `SubsystemCatalog`·World·Gameplay catalog 서비스, 엔진 모듈 World Subsystem 올리기, `moduleSubsystems`와 `OnEngineStart` 수집(ERD135) | `SubsystemCatalog_AddRemoveCollect`, `SubsystemCatalog_DuplicateKeyRejected`, `GameStart_EngineModulesOfferWorldSubsystems`, `GameStart_ModuleSubsystemsCollected`, `GameStart_ModuleSubsystemsRejected`, `GameStart_ModuleSubsystemsAfterRestart` |
| GM1c | `GameStartConfig`·`BuildGameStartConfig`(ERD136), Strata에 알림(Tryout 연결은 Strata 몫) | `GameStart_BuildFromSettings`, `GameStart_ServerUsesServerFields`, `GameStart_BuildWithoutSources`, `GameStart_BuildAllocationFailure`, `GameStart_BuiltConfigStartsEngine` |
| GM1d | `LevelPackageMap`과 `BuildGameStartConfig` 연결(ERD230), Sandbox `--level` | `LevelPackageMap_OpensCookedLevel`, `LevelPackageMap_Failures`, 넓힌 `GameStart_BuildFromSettings`, `GameStart_BuiltConfigStartsEngine` |

### 40.6 시험

**GM1a.**

- `ClassRef_ParseText`(ObjectSerialization `ClassRefFieldTests.cpp` — ClassRef 시험 고정물이 거기 있다):
  - `none`·`None`은 빈 TypeId다.
  - 타입 도구 이름·TypeId 텍스트(36자·32자)는 그 클래스다. 파생 클래스는 Base 아래에서 받는다. 추상 클래스도 받는다.
  - 미등록 이름은 `NotFound`·UnknownClass다.
  - struct 이름은 NotAClass, Base 밖 클래스는 NotDerived다.
  - 빈 문자열·공백 섞인 이름은 NotATypeName이다.
  - Deprecated 클래스는 받는다.
  - failure 인자는 생략할 수 있다.
- ReflectionText ClassRef 시험(기존 `TextValue`·`TextJson` ClassRef 사례)이 바뀌지 않고 통과한다.
- `GameStart_ResolvesClassNames`(Gameplay):
  - 시험 GameInstance·LocalPlayer·Director 파생을 엔진에 등록하고 이름 칸(TypeId 텍스트)으로 시작하면 GameInstance·첫 LocalPlayer·맵 Director가 그 클래스다.
  - 도구 이름·`none`은 기본 클래스다.
  - 세 칸 각각 TypeId 칸과 이름 칸이 함께 차면 `InvalidArgument`다. 이름 칸이 `none`이어도 같다.
- `GameStart_UnresolvedClassFailsStart`:
  - 미등록 이름은 `NotFound`, Base 밖 클래스와 이름 형식 오류는 `InvalidArgument`로 엔진 초기화가 실패한다.
  - Error 로그(캡처)가 칸 이름·값·이유를 담고 GameInstance가 남지 않는다.
- `GameStart_HostSettingsReadsGameSections`(Gameplay): 시험 모듈 로더 전체(Gameplay·LevelAssets 포함)로 HostSettings를 부팅하고 엔진 층 `Engine.json5`에 "Maps"(다섯 칸)·"DefaultClasses"(`localPlayerClass`)를 넣는다. `LoadFiles`가 성공하고(UnknownSection 없음 — Gameplay 타입 closure 등록 경로), 두 struct의 값이 그대로다.

**GM1b.**

- `SubsystemCatalog_AddRemoveCollect`(World):
  - 두 owner의 Add 순서대로 Collect한다. Remove 뒤에는 빠진다.
  - 모르는 token Remove는 Warning이고 목록은 그대로다.
  - 소멸 때 남은 owner는 Warning이다.
- `SubsystemCatalog_DuplicateKeyRejected`:
  - 다른 등록이 같은 키를 올리면 `AlreadyExists`이고 첫 등록이 남는다.
  - 같은 Span 안 중복은 `InvalidArgument`이고 아무것도 오르지 않는다.
- `GameStart_EngineModulesOfferWorldSubsystems`(Gameplay — 시험 모듈 로더의 엔진 묶음): `WorldSubsystemCatalog`에 40.3절 표의 "넣음"이 모두 있다(이름으로 대조). `Script`가 바깥 session 없는 World에 생기지 않는 것은 ScriptWorld `ScriptWorld_BindErrors`와 EditorTests `TryoutSession_RunsSparksProgram`이 본다.
- `GameStart_ModuleSubsystemsCollected`:
  - `moduleSubsystems`로 시작하면 게임 World에 catalog의 World Subsystem이 있고, 시험 owner가 올린 GameInstance·LocalPlayer Subsystem이 초기화된다.
  - World 목록에 엔진 모듈과 시험 owner의 항목이 있고 `GameplayWorldSubsystem`은 한 번이다(`Script`는 바깥 session이 없어 생기지 않는다 — 개정 2).
  - 두 Engine이 같은 catalog에서 각자 같은 목록(이름 순서까지)을 얻는다.
  - 시작 뒤 catalog에 더한 항목은 이미 시작한 Engine 목록에 없고, 새 Engine 목록에는 있다(시작 때 한 번 모으기).
- `GameStart_ModuleSubsystemsRejected`(각각 `OnEngineStart` 실패와 Error 로그):
  - catalog가 없는 서비스 표 → `NotFound`.
  - 설정 목록과 catalog의 키 중복 → `InvalidArgument`.
  - catalog 항목의 필수 의존이 없음 → `InvalidArgument`(World·GameInstance·LocalPlayer catalog 각각).
- `GameStart_ModuleSubsystemsAfterRestart`: 엔진 묶음을 멈췄다 다시 시작하면 catalog가 다시 채워지고 새 `OnEngineStart`가 같은 World 목록(이름 순서까지)을 얻는다. 멈춘 동안 catalog 서비스가 없다.

**GM1c.**

- `GameStart_BuildFromSettings`:
  - 맵 이름이 차 있으면 `defaultMap`에 `LevelPackageMap`의 `prepare`와 `populate`가 있고, 비면 둘 다 null이다.
  - 설정으로 만든 설명의 맵·Director·클래스 이름·`moduleSubsystems`·액션 폴더(엔진 → 프로젝트 → 플러그인 순)가 기대와 같다.
  - 두 번 부르면 앞 결과를 비우고 같은 값이다. 같은 객체로 설정 없이 다시 부르면 앞 칸이 남지 않는다.
- `GameStart_ServerUsesServerFields`:
  - `DedicatedServer`면 서버 맵·서버 Director다.
  - 서버 Director가 비면 기본 Director다.
  - 서버 맵이 비면 맵 이름이 빈다(게임 맵으로 대신하지 않음).
- `GameStart_BuildWithoutSources`:
  - 설정 없이 부르면 칸이 빈다.
  - 설정 문맥에 `MapsSettings` 또는 `GameplayClassesSettings`가 없으면 `NotFound`와 Error 로그다.
- `GameStart_BuildAllocationFailure`: n번째 할당을 실패시키면(실패가 없을 때까지 n을 늘린다) `OutOfMemory`이고 out이 빈다.
- `GameStart_BuiltConfigStartsEngine`: 만든 설명(맵은 시험이 바꿈)으로 `GameInstanceClient`를 돌리면 GameInstance·첫 LocalPlayer·맵 Director가 설정의 클래스이고, 게임 World에 catalog의 World Subsystem이 있다. 엔진 폴더 `Config/InputActions`의 원천이 액션 이름 사전에 들어간다.

**GM1d.**

- `LevelPackageMap_OpensCookedLevel`: 디스크의 쿠킹한 레벨을 경로로 연다. World의 주 Level이 그 패키지의 Level이고 World 이름이 경로다. 옵션은 `MapDesc`에 그대로 있다.
- `LevelPackageMap_Failures`: 없는 경로와 `LevelLoader`가 없는 World는 `NotFound`와 Error 로그 하나이고, World가 남지 않는다.
