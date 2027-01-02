# Rocks 내비게이션 — 12. 맵별 설정(NV12)

[목차](README.ko.md)

맵마다 내비게이션을 끄거나, 프로젝트 agent 가운데 일부만 짓거나, 실행 중 갱신을 끈다. 프로젝트 설정(`NavigationSettings`)은 가능한 agent를 모두 정하고, 맵 설정은 그 안에서 고르기만 한다. 값은 `WorldSettings::navigation`에 저장한다([WorldSettings](../WorldSettings/03-Fields.ko.md) 3.2절, 단계 WT7).

## 12.1 UE 기준(5.8)

- `AWorldSettings::NavigationSystemConfig`는 instanced `UNavigationSystemConfig`다. null이거나 `UNullNavSysConfig`면 그 World에 navigation system이 없다.
- 공통 필드(`E/Classes/AI/NavigationSystemConfig.h:14–51`): `NavigationSystemClass`, `SupportedAgentsMask`, `DefaultAgentName`.
- `UNavigationSystemModuleConfig`(`NS/Public/NavigationSystem.h:1500–1512`): `bStrictlyStatic`, `bCreateOnClient`, `bAutoSpawnMissingNavData`, `bSpawnNavDataInNavBoundsLevel`. `bStrictlyStatic`을 뺀 셋의 초깃값은 프로젝트 설정에서 온다(`NS/Private/NavigationSystem.cpp:6531–6546`).
- `ApplySupportedAgentsFilter`(같은 파일 6413)는 고르지 않은 agent를 목록에서 빼지 않고 무효로 만든다. agent 번호는 그대로다.
- `Configure`(6457): 기본 agent 이름은 맵 값, 프로젝트 설정의 `DefaultAgentName`, 고른 agent 가운데 첫 것의 차례로 정한다. 이름이 꺼진 agent를 가리키면 기본 navmesh를 찾지 못한다(2508). 기본 agent의 navmesh가 `MainNavData`이고, agent를 주지 않은 질의가 쓴다(2112·2508).
- `ConfigureAsStatic`(1034): 게임에서 컴포넌트 바뀜을 받지 않는다. 편집 World의 자동 갱신은 이어진다(`NavigationSystem.h:1204`). 값은 World마다가 아니라 프로세스 전체에 하나다.
- `NM_Client` World는 맵의 `bCreateOnClient`(6552)와 프로젝트의 `bAllowClientSideNavigation`(3374)이 모두 참일 때만 만든다. 프로젝트 기본은 거짓이다. 맵은 끌 수만 있다.
- `ANavSystemConfigOverride`는 스트리밍된 레벨이 설정을 바꾸는 Actor다(Override·Append·Skip).

## 12.2 필드

`WorldNavigationSettings`(World 모듈, `World/Navigation/WorldNavigationSettings.h`)를 `WorldSettings::navigation`에 값으로 둔다.

| Rocks 필드 | UE | 형 | 기본 | 뜻 |
| --- | --- | --- | --- | --- |
| `enabled` | 설정이 null이 아님 | bool | 참 | 거짓이면 이 맵은 navmesh를 짓지도 붙이지도 않는다 |
| `supportedAgents` | `SupportedAgentsMask` | `Array<Name>` | 빔 | 이 맵이 쓰는 agent 이름이다. 비면 모두 |
| `defaultAgent` | `DefaultAgentName` | `Name` | 빔 | 크기도 이름도 모르는 질의가 쓰는 agent다. 비면 4.6절 규칙 그대로 |
| `strictlyStatic` | `bStrictlyStatic` | bool | 거짓 | 게임·Tryout World를 `Static`으로 돌린다 |
| `createOnClient` | `bCreateOnClient` | bool | 참 | 거짓이면 권한 없는 World(네트워크 클라이언트)는 navigation을 갖지 않는다. 참이어도 프로젝트가 허락해야 한다 |

프로젝트 설정에는 `NavigationSettings::allowClientSideNavigation`(UE `bAllowClientSideNavigation`, 기본 거짓)을 더한다.

넣지 않는 것:

| UE | 까닭 |
| --- | --- |
| `NavigationSystemClass` | Rocks의 navigation은 World Subsystem 하나이고, 무엇을 넣을지는 호스트의 `worldSubsystems`가 정한다(WTD13과 같다). null 설정의 일은 `enabled`가 한다 |
| `bAutoSpawnMissingNavData`·`bSpawnNavDataInNavBoundsLevel` | navigation data Actor가 없다. navmesh는 subsystem이 가지고, 저장은 레벨 패키지 청크다(5장) |
| `bDirtyNavDataPackageOnNavigationGenerationFinished` | 같은 까닭. 레벨 저장이 navigation data를 함께 쓴다 |

## 12.3 agent 고르기

`agents_`와 `navMeshes_`의 자리와 번호는 프로젝트 설정 그대로 둔다. link와 invoker의 agent 마스크가 그 번호를 쓰기 때문이다(저장한 레벨 데이터는 이름으로 맞춘다). subsystem은 `uint32 enabledAgents_`(bit i = 설정 agent i)와 `defaultAgent_`를 더 가진다.

- 설정 문맥과 World의 이름 pool은 다를 수 있다(패키지 게임이 그렇다 — `Name` 비교는 pool이 다르면 늘 다르다). `Initialize`가 agent 이름을 World pool로 옮겨 담는다(area 이름의 `ReinternAreaNames`와 같다). 그 뒤의 비교는 모두 World pool의 `Name`이다. pool이 다른 것은 정상이므로 옮길 때 Warning이 아니라 Debug 한 줄을 남긴다.
- 맵의 이름 목록에서 빈 이름 원소는 무시한다. 빈 이름만 있으면 빈 목록과 같다.
- 프로젝트에 없는 이름은 Warning 뒤 무시한다. 이름을 주었는데 맞는 agent가 하나도 없으면 이 World는 navigation을 갖지 않는다. 모든 agent로 조용히 넓히지 않는다.
- `defaultAgent`가 꺼졌거나 모르는 이름이면 Warning 뒤 비운 것과 같다.
- 꺼진 agent의 navmesh는 늘 비어 있다. agent를 도는 루프는 대부분 빈 navmesh를 이미 건너뛴다. 아래 자리만 따로 다룬다.

| 자리 | 꺼진 agent |
| --- | --- |
| `RebuildNavMeshes`의 `NavMeshBuilder::Build` | 부르지 않고 `NavMesh()`로 둔다. `replaced` bit를 세워 옛 tile을 다시 넣지 않게 하고(`RequeueKeptTiles`), 활성 집합도 비운다 |
| 레벨 데이터·스트리밍 셀 붙이기 | 건너뛰고 Debug 한 줄("supported agent가 아님" Warning이 아니다). "데이터에 이 agent가 없음" Warning도 켜진 agent만 낸다 |
| `ApplyBoundsChange` | 바뀐 tile은 없지만 `tileEnds`에 지금 크기를 넣는다(받는 쪽이 agent 번호로 읽는다). 뒤의 `UpdateBounds` 루프도 건너뛴다. 막지 않으면 경계를 움직일 때마다 전체를 다시 짓는다 |
| `ExportLevelData`(저장) | 건너뛴다. "no navmesh" Warning도 없다 |
| crowd | `NavCrowdManager`는 agent 0 대신 `defaultAgent`, 비었으면 **켜진 첫 agent**를 쓴다(UE는 기본 agent를 지원하는 navmesh). 7장 ND37을 고친다 |

`SelectNavAgent`는 켜진 agent만 후보로 본다. 인자 `enabledAgents`(기본 전부)와 `defaultAgent`(기본 없음)를 더한다. 규칙은 이 차례다.

1. 켜진 agent가 없으면 `NavAgentSelection::none` 표지를 세우고 `index`는 0이다. agent가 하나뿐인 프로젝트도 이 규칙이 먼저다. 0번 navmesh가 비어 있으므로 번호로 읽는 쪽은 그대로 "경로 없음"을 얻는다. `AgentNameFor`만 표지를 보고 빈 이름을 돌려준다.
2. 켜진 agent가 하나면 그것이다.
3. `preferredAgent`가 켜진 agent면 그것이다. 꺼진 이름은 모르는 이름과 같다(`unknownName`, 크기로 고름).
4. 크기를 모르고 `preferredAgent`도 비었고 `defaultAgent`가 있으면 그것이다. `unknownSize`를 세우지 않는다(맵이 답을 정했다).
5. 나머지는 지금의 크기 비교를 켜진 agent에만 한다.

규칙 4는 UE와 조금 다르다. UE는 agent를 아예 주지 않은 질의만 기본 agent로 보내고, 크기를 모르는 agent를 주면 크기를 비교한다. Rocks의 질의는 늘 `NavAgentProperties`를 받으므로 크기도 이름도 없는 것이 "주지 않음"이다.

## 12.4 navigation을 갖지 않는 World

`enabled`가 거짓이거나, 맞는 agent가 없거나, 권한 없는 World인데 클라이언트 navigation이 꺼졌으면 그 World는 navigation을 갖지 않는다. subsystem과 `World::SetNavigationSystem` 연결은 둔다(등록·해제하는 컴포넌트가 상대를 따로 살피지 않아도 되고, 편집 World가 다시 켤 수 있다). 대신 새 질의 `NavigationSystem::HasNavigation()`이 거짓이다.

- 레벨 데이터는 받자마자 버린다.
- BeginPlay는 Info 한 줄만 남긴다. 형상을 모으지도 짓지도 않는다. 레벨 데이터가 없다는 Warning과 invoker Warning도 없다.
- `AiController`의 이동 요청은 거짓을 navigation system이 없는 것과 같게 다룬다. 경로를 찾지 않는 직선 이동도 거부한다(UE `BuildPathfindingQuery`와 같다).
- `ExportLevelData`는 빈 byte와 `Success(0)`을 돌려준다(`built_` 검사보다 먼저). 저장 쪽은 빈 byte를 "지움"으로 다루므로, 꺼진 맵에 옛 데이터가 남아 쿠킹에 실리지 않는다. 권한 때문에 꺼진 World는 레벨을 저장하지 않으므로 여기 들지 않는다.

## 12.5 적용하는 때

World Subsystem은 맵을 읽기 전에 초기화되므로 `Initialize`는 맵 설정을 모른다. `ApplyMapSettings()`가 유효 WorldSettings를 읽어 `enabledAgents_`·`defaultAgent_`·갱신 방식을 정한다. 필드 값 사본과 비교해 같으면 아무것도 하지 않는다. 이름 찾기와 Warning은 값이 바뀐 때만 한다.

**게임·Tryout World**는 플레이 전에만 적용한다.
1. WorldSettings listener. 맵 열기는 예약(`ReserveMainLevel`) → Director → 편입이므로 보통 여기서 정해진다.
2. `OnLevelAdopting`의 맨 앞. 예약 없이 주 Level을 편입하면 listener보다 레벨 데이터가 먼저 온다. 이때 주 Level은 이미 정해져 있어 새 값이 보인다. 따라서 주 Level과 그 뒤 레벨의 데이터는 늘 맵 설정 뒤에 붙는다. 주 Level보다 먼저 편입한 레벨이 있으면 꺼진 agent의 몫만 떼고 켜진 agent의 몫을 장부에서 붙인다(12.7.5·12.7.6절). 데이터 없이 들어온 레벨은 계속 기억하고, 내려가는 중인 레벨은 세지 않는다.
3. `OnWorldBeginPlay`의 맨 앞. 그 뒤로 고정한다.

`Initialize`가 갱신 방식에 따라 만드는 것(`dynamic_`·`activeTiles_`·`levelData_`)은 `ConfigureGeneration(NavRuntimeGeneration)`으로 옮긴다. `Initialize`가 프로젝트 값으로 부르고, `strictlyStatic`이면 `ApplyMapSettings`가 `Static`으로 다시 부른다. invoker·link·custom link·관여 컴포넌트 장부는 `dynamic_` 밖에 있어 잃지 않는다. `levelData_`는 앞뒤 방식이 모두 레벨 데이터를 붙이면 그대로 둔다. 미리 준 seed(`SetNavigationSeedLocations`)는 agent만 바뀌면 그대로 남는다(`Static`에서는 쓰이지 않는다). 대기 중인 비동기 경로 요청이 고른 agent가 꺼지면 켜진 agent로 다시 고른다. `strictlyStatic`이 invoker 둘레만 짓기를 끄면 등록된 invoker가 쓰이지 않는다고 한 번 알린다(Warning).

플레이 중에 바뀐 값은 적용하지 않는다. 플레이 중에 새 주 Level을 편입할 때만 새 맵의 값으로 바꾼다(12.7.7절).

**편집 World**는 Tick마다 비교하고, 바뀌면 `NavBoundsRebuildDelay`(0.5초)를 기다린 뒤 적용한다(배열을 고치는 중간 값에 전체를 다시 짓지 않게). 기다리는 동안 또 바뀌면 다시 센다. 적용은 비동기 질의와 tile job을 멈추고, 새로 꺼진 agent의 navmesh를 비우고, 전체 다시 짓기를 요청한다.
- 갱신 방식은 늘 `Dynamic`이고 `dynamic_`을 유지한다. navigation을 끄면 색인만 끄고, 다시 켜면 `Rebuild`가 색인을 채운다. `strictlyStatic`과 `createOnClient`는 영향이 없다. 아직 한 번도 짓지 않은 편집 World(`built_` 거짓)는 값만 적용하고, 짓기는 원래 시작하는 쪽에 맡긴다.
- `ExportLevelData`는 기다리지 않고 먼저 적용한다. 다시 짓기가 남아 있으면 그 자리에서 짓는다. 옛 agent 묶음으로 저장하거나 Tryout을 시작하지 않는다. (NV15b부터 편집 World는 막고 짓지 않는다 — 15.6절.)

## 12.6 클라이언트 기본값

네트워크 클라이언트 World는 UE처럼 기본으로 navigation을 갖지 않는다. 클라이언트에서 navmesh를 쓰는 프로젝트(누른 곳으로 이동)는 `allowClientSideNavigation`을 켠다. 클라이언트 예측은 navmesh를 요구하지 않는다. 이동 모드 `NavWalking`은 늘 Walking으로 움직인다.

## 12.7 플레이 중 덮어쓰기(NV12b)

스트리밍된 레벨이 맵의 내비게이션 설정을 덮거나 agent를 더하는 Actor다. 같은 World에서 주 맵을 바꿀 때 새 맵의 설정을 받는 일도 같은 길을 쓴다. 상태: 구현(NV12b1–NV12b3), 미빌드.

### 12.7.1 UE 기준(5.8)

- `ANavSystemConfigOverride`(`NS/Private/NavSystemConfigOverride.cpp`): 게임은 `BeginPlay`(67), 편집 World는 컴포넌트 등록(151)에서 적용한다. 편집 쪽은 쿠킹 중과 스트리밍 레벨을 새로 고치는 중에는 적용하지 않는다.
- 정책(73–92, 기본 `Override`): `Override`는 navigation system을 자기 설정으로 새로 만든다. `Append`는 꺼진 agent를 켠다(`NavigationSystem.cpp:6485`). `Skip`은 이미 있으면 아무것도 하지 않는다. navigation system이 없으면 정책과 상관없이 새로 만든다. 설정이 null이면 만들지 않는다(121).
- `Override`를 플레이 중에 하면 옛 navmesh의 tile을 지운다. `Dynamic`은 처음부터 다시 짓고, `Static`은 짓지 않아 비어 있게 된다. crowd에 등록한 agent와 비동기 질의도 새 system으로 옮겨지지 않는다.
- `Append`는 더한 agent의 navmesh를 만들지 않는다(6503의 todo). 그 agent의 질의는 보통 다른 agent의 navmesh로 간다.
- 게임에서는 Actor가 내려가도 되돌리지 않는다. 편집 World는 `Override`만 되돌린다(210).
- `bLoadOnClient`(기본 거짓)가 거짓이면 네트워크 클라이언트에서 이 Actor를 없앤다.

따르지 않는 것: UE의 `Static` `Override`와 `Append`는 켠 agent의 navmesh가 비는 결함이 있다. Rocks는 저장한 데이터나 형상으로 채운다. 바뀌지 않은 agent의 navmesh, crowd, 비동기 질의는 그대로 둔다.

### 12.7.2 Actor

`NavigationSettingsOverride`(Navigation 모듈, `Actor` 파생)의 필드:

| 필드 | 기본 | 뜻 |
| --- | --- | --- |
| `settings` | `WorldNavigationSettings` 기본값 | 덮을 값이다. navigation을 없애려면 `enabled`를 끈다 |
| `policy` | `Override` | `Override`·`Append`·`Skip` |
| `loadOnClient` | 거짓 | 거짓이면 권한 없는 World는 이 Actor를 무시한다 |

공간으로 스트리밍하지 않는 것이 기본이다. `OnFrameworkComponentsRegistered`에서 subsystem에 등록하고 `OnFrameworkComponentsUnregistering`에서 뺀다(편집 World에서도 불리는 짝이다). 편집 World는 맵 설정과 같이 Tick마다 필드 값이 바뀌었는지 보고 다시 읽는다. 모르는 agent 이름의 Warning은 등록할 때와 값이 바뀔 때 한 번이다.

### 12.7.3 유효 설정

이름은 읽을 때 agent 번호로 푼다. subsystem은 푼 값(`agent bit 집합`, `기본 agent`, `갱신 방식`)만 다룬다. bit 집합이 비면 navigation이 없는 것이다. 빈 이름만 있는 목록은 모든 agent다.

| 지금 값 | `Override` | `Append` | `Skip` |
| --- | --- | --- | --- |
| navigation 있음 | 덮는 값으로 바꾼다 | bit를 합친다. 기본 agent는 없을 때만 채운다. 갱신 방식은 그대로 | 그대로 |
| navigation 없음 | 덮는 값으로 바꾼다 | 덮는 값으로 바꾼다 | 덮는 값으로 바꾼다 |

클라이언트 허락(`allowClientSideNavigation`)은 맨 끝에 본다. 어떤 덮어쓰기도 프로젝트가 막은 것을 켜지 못한다(ND97).

- **게임·Tryout World**는 결과 값 하나를 쌓아 간다. 새 덮어쓰기는 지금 값에 적용하고, Actor가 내려가도 되돌리지 않는다(UE와 같다). 레벨이 다시 올라오면 다시 적용한다. 맵의 값은 플레이 전과 주 Level 편입 때만 읽는다. 앞 주 Level이 내려가 유효 WorldSettings가 persistent Level의 것으로 돌아간 사이와, 플레이 중 필드를 직접 쓴 것은 보지 않는다(ND99).
- **편집 World**는 12.7.8절을 따른다.

### 12.7.4 적용하는 때

- **플레이 전**: 12.5절의 때에는 맵의 값만 적용한다. `OnWorldBeginPlay`가 그때 등록된 덮어쓰기를 등록 차례로 모두 적용한 뒤 짓는다. UE와 달리 두 번 짓지 않는다.
- **플레이 중**: 등록은 줄에 넣기만 한다. 다음 `OnTick`에서 비동기 결과를 전달한 뒤, 셀 줄을 처리하기 전에 한 번 적용한다(지금 `PollMapSettings`의 자리). 그 사이 내려간 Actor의 것도 적용한다.
- **주 Level 편입**: `OnLevelAdopting`의 맨 앞에서 적용한다(12.7.7절). 예약만 한 주 Level은 플레이 중에는 보지 않는다. 편입이 실패할 수 있기 때문이다.

### 12.7.5 레벨 데이터 장부

agent를 나중에 켜려면 레벨마다 무엇을 가졌는지 알아야 한다. 지금은 꺼진 agent의 몫을 버리고, navigation이 없으면 레벨을 적지도 않는다. subsystem에 장부를 둔다. `levelData_` 밖에 두어 `ConfigureGeneration`이 지우지 않게 한다.

게임·Tryout World는 편입하는 레벨마다 한 항목을 적는다. `OnLevelAdopting`에서 일찍 돌아가는 모든 길보다 먼저 적고, `OnLevelRemoving`에서 늘 지운다.

| 항목 | 쓰임 |
| --- | --- |
| 편입 차례 | tile 쌓기의 `order`다. 나중에 붙여도 원래 차례를 쓴다 |
| 종류 | 데이터 없음, 걷는 영역 없음, 한 덩어리, 셀로 나눈 맵의 주 데이터, 셀. 옮긴 레벨(5.4절)은 데이터 없음이다 |
| 데이터에 있는 agent의 bit | 켠 agent가 이 레벨에 없으면 알린다 |
| byte | 아직 붙이지 않은 몫을 붙일 때 쓴다 |

byte를 쥐는 규칙:
- 빌린 byte(패키지에서 바로 읽은 것)는 늘 쥔다. 레벨이 내려갈 때까지 유효하고 메모리가 더 들지 않는다.
- 플레이 전에는 가져온 byte도 모두 쥔다. 주 Level의 설정이 agent나 갱신 방식을 바꿀 수 있기 때문이다. `OnWorldBeginPlay`가 아래 규칙대로 놓는다. 그동안만 tile 메모리가 두 벌이다.
- 플레이 중에는 꺼진 agent의 몫이 있을 때만 가져온 byte를 쥔다. 켜진 agent의 몫은 이미 붙었거나 붙일 수 없는 것이다. 줄에서 나눠 붙는 셀은 다 붙을 때까지 쥔다.
- 플레이 중인 `Dynamic` World와, 프로젝트가 막아 navigation이 없는 클라이언트는 가져온 byte를 쥐지 않는다. 다만 새 맵의 시작을 기다리는 동안(12.7.7절)에는 그 맵의 덮어쓰기가 갱신 방식을 바꿀 수 있으므로 시작할 때까지 쥔다.

붙이지 못한 몫(지문이 다름, 손상, 메모리 부족)은 agent bit에서 뺀다. 같은 레벨에 든 다른 agent의 몫은 남는다. 쓸 몫이 하나도 없는 레벨은 데이터 없음이 된다. 새 주 데이터를 편입하면 앞 맵의 주 데이터와 셀도 데이터 없음이 된다.

저장은 켜진 agent만 쓰므로 보통 맵에는 붙이지 않은 몫이 없다.

레벨 데이터가 꺼진 agent의 것뿐이면 붙이기 결과를 새 값 `Kept`로 한다. "쓸 데이터가 없음" Warning은 바로 내지 않는다. 다음 Tick에 자기 Actor가 그 agent를 켤 레벨이 다시 저장하라는 말을 듣지 않게 한다. 그때까지 켜지지 않으면 한 번 알린다(플레이 전이면 데이터 World로 시작할 때). 조용한 구멍을 남기지 않는다.

**데이터 World**는 데이터를 붙이는 갱신 방식이면서 장부에 **켜진 agent의** 한 덩어리나 주 데이터가 하나라도 있는 World다. byte를 놓았어도 같다. 켜진 agent의 데이터가 하나도 없으면 형상으로 짓는다(맵이 고른 agent로 다시 저장하지 않은 맵도 길이 있다). 형상으로 지을지는 붙은 레벨 수가 아니라 이것으로 정한다. 모든 agent를 껐다 켜도 데이터 World가 형상 World로 바뀌지 않는다. 플레이 중에 데이터를 쓰던 agent를 끄고 데이터가 없는 agent만 켜면 그때 형상으로 짓는다.

### 12.7.6 agent를 끄고 켜기

`SwitchAgents`를 agent 하나씩 끄고 켜는 두 함수로 바꾼다. 바뀌지 않은 agent의 navmesh, 대기 tile, 도는 job은 건드리지 않는다. 플레이 전에도 같은 길을 쓴다. 따라서 12.5절 2의 "먼저 붙인 데이터는 떼고 데이터 없는 레벨로 센다"는 없어진다.

**끄기**
- 비우는 것: navmesh, 대기 tile과 job, `NavAgentLevelState` 전체, 레벨 기록에서 그 agent의 몫, 셀 줄에서 그 agent의 일.
- 몫이 하나도 남지 않은 레벨도 기록에 둔다. 붙은 레벨 수로 판단하는 자리가 흔들리지 않는다.
- 관찰하던 경로는 `CheckWatchedPaths`가 무효로 알린다. 대기 중이거나 끝났지만 아직 전달하지 않은 비동기 질의는 대기로 돌리고 agent를 다시 고른다.

**켜기**: 아래 두 일을 차례로 한다. 해당하지 않으면 건너뛴다.
1. 형상으로 지은 World(`geometryBuilt_`)와 `Dynamic` World: 그 agent만 형상으로 짓는다. 활성 tile 모드는 빈 navmesh를 만들고 다음 invoker 갱신이 채운다. 전체 `Rebuild`는 부르지 않는다. 데이터가 붙은 World에서는 거부되어 매 Tick 되풀이되고, 다른 agent의 경로도 모두 무효가 된다. 이 agent의 데이터를 곧 붙일 레벨의 형상은 뺀다. 넣으면 레벨이 내려간 뒤에도 바닥과 link가 남는다. 셀로 나눈 맵의 주 데이터를 붙이면 올라온 셀도 뺀다. `DynamicModifiersOnly`는 지금 형상이 아니라 시작할 때 고정한 형상으로 짓는다.
2. 데이터를 붙이는 World: 장부에서 그 agent의 몫을 편입 차례로 붙인다. 셀로 나눈 맵은 주 데이터가 먼저고, 올라온 셀은 셀 줄에 넣는다.

켠 뒤:
- `DynamicModifiersOnly`: 붙인 좌표를 모두 다시 짓게 한다. 저장한 tile은 플레이 중에 바뀐 modifier를 모른다. 셀로 나눈 agent는 주 데이터가 적은 좌표를 모두 바뀐 좌표(`streamed.changed`)에 넣어 나중에 오는 셀도 다시 짓는다. 바뀐 좌표 목록은 agent가 켜져 있던 동안만 쌓이기 때문이다.
- 장부의 레벨 가운데 데이터에 그 agent가 없거나, 있었지만 byte를 놓은 레벨을 하나씩 Warning으로 알린다. 걷는 영역이 없는 레벨, 몫이 없는 셀, 패키지에서 오지 않은 데이터 없는 레벨은 뺀다. 1에서 형상으로 지었으면 그 영역이 이미 들어 있으므로 알리지 않는다.

**나중에 붙이는 함수**는 `AttachLevel`을 다시 부르지 않는다. 그 함수는 이미 적힌 레벨을 거부하고, 주 데이터면 모든 셀을 떼고 앞 맵을 잊는다. 새 함수 `AttachLevelAgentsLater(level, agents)`는 있는 기록에 몫을 더하고, 장부의 차례를 쓰고, 맵 교체 단계를 하지 않는다. 쌓기는 `order`를 보고 제자리에 넣는다. `NavCellWork`는 기록의 몫을 번호 짝이 아니라 agent로 찾는다. 지금 짝(`parts[i]`와 `sources[i]`)은 몫을 더하거나 빼면 다른 agent의 tile을 붙인다.

**navigation이 없던 World가 켜짐**: BeginPlay의 뒷부분을 `StartNavigation`으로 떼어 함께 쓴다. 데이터 World면 장부에서 붙이고, 아니면 형상으로 짓는다. 지금 `TickNavMeshes`는 `built_`가 거짓이면 바로 돌아가므로, 이 일은 설정을 적용하는 자리에서 한다. `DynamicModifiersOnly`의 색인도 그때 채우고, 붙인 tile을 다시 짓게 하는 일은 색인을 채운 뒤에 한다. 꺼져 있던 동안 색인과 link 표가 멈춰 있었기 때문이다.

**갱신 방식**: 플레이 중 덮어쓰기는 `Static`으로만 바꿀 수 있다. 실행 중 갱신을 멈추고 지금 tile을 둔다. 활성 tile 모드였거나 아직 담지 않은 바뀜(막 올라온 레벨, 대기 tile, 경계)이 있으면 켜진 agent를 형상으로 한 번 짓는다. 레벨 데이터를 쓰는 World는 형상으로 다시 지을 수 없으므로 남은 tile을 그 자리에서 모두 짓는다. `Dynamic`이 이미 형상으로 지은 레벨의 데이터는 장부에서 빼서, 멈춘 뒤에도 형상 World로 둔다. `Dynamic`에서 바뀐 World가 셀을 스트리밍하면 그 뒤에 오는 셀에 navmesh가 없으므로 Warning을 한 번 낸다. `Static`에서 다른 방식으로 바꾸는 덮어쓰기는 agent만 받고 방식은 Warning 뒤 그대로 둔다. 플레이 전과 주 Level을 바꿀 때는 어느 쪽으로든 바뀐다.

### 12.7.7 같은 World에서 주 맵 바꾸기

새 주 Level을 편입할 때:
1. 새 맵의 값에서 시작해, 남는 레벨에 살아 있는 덮어쓰기를 등록 차례로 다시 적용한다. 파괴를 기다리는 레벨과 앞 맵의 셀은 남는 레벨이 아니다. 내려간 레벨이 남긴 덮어쓰기는 여기서 사라진다.
2. 앞 맵 셀의 장부 항목은 byte를 놓고 데이터 없음으로 바꾼다. 원점과 지문이 같으면 새 맵에 붙을 수 있기 때문이다.
3. 새 주 Level을 장부에 먼저 적어, 새 맵이 데이터 World인지 안다.
   - 데이터 World가 아니면 모든 navmesh를 비우고 다음 Tick에 시작한다. 편입 중에는 새 맵의 Actor가 아직 등록되지 않았다. 새 맵에 든 덮어쓰기는 그 시작보다 먼저 적용되므로 두 번 짓지 않는다. 그 덮어쓰기가 데이터가 있는 agent를 켜거나 갱신을 멈춰 데이터를 쓸 수 있게 하면 짓지 않고 데이터를 붙인다. 앞 맵의 고정한 형상도 함께 비운다.
   - 플레이 중에 첫 주 Level을 받은 `Dynamic` World는 비울 앞 맵이 없다. 갱신 방식이 그대로면 navmesh를 두고 새 Actor의 등록을 따라가 짓는다.
   - 데이터 World면 agent를 하나씩 끄고 켠다. 앞 맵이 형상으로 지은 것이면 켜진 agent도 모두 비우고 다시 켠다. 남은 tile에 앞 맵의 바닥이 들어 있기 때문이다. 이때 형상은 남는 레벨에서만 모은다.
   - 갱신 방식이 바뀌어 레벨 데이터를 쓰거나 쓰지 않게 되면 모두 비우고 장부에 남은 레벨을 다시 붙인다. 두 방식이 모두 레벨 데이터를 쓰면 붙은 tile을 둔다(놓은 byte는 다시 붙일 수 없다). `Static`에서 `DynamicModifiersOnly`로 바뀌면 둔 tile도 모두 다시 짓게 한다. 그동안의 modifier를 모르기 때문이다. 레벨 데이터를 쓰게 되었지만 남은 byte가 하나도 없으면 데이터 World가 아니다.
   - 붙은 것이 하나도 없는 navmesh는 버린다. 앞 맵의 원점을 쓰므로, 두면 새 맵의 tile이 먼 원점을 기준으로 놓이고 너무 멀면 붙지 못한다.
4. 새 주 Level의 데이터를 지금 길로 붙인다. 하나도 붙이지 못했고 데이터 World도 아니면 3의 첫 경우로 돌아간다.

앞 맵의 셀이나 파괴를 기다리는 레벨은 새 맵이 온 뒤에 내려갈 수 있다. 레벨 데이터를 쓸 수 있는 갱신 방식은 그 레벨의 형상과 경계를 모으지 않는다. 내려가도 바닥이 남기 때문이다. `Dynamic`은 내려가는 것을 따라가므로 빼지 않는다.

NV12a의 "다른 설정" Warning은 없앤다. 새 주 Level 없이 앞 주 Level만 내려가면 설정을 바꾸지 않는다.

### 12.7.8 편집 World와 저장

덮는 레벨이 게임에서 늘 올라와 있지는 않다. 덮은 결과대로 저장하면 주 맵의 데이터가 줄거나 지워진다. 그래서 편집 World의 agent 집합은 **WorldSettings가 켠 것과 등록된 덮어쓰기가 켜는 것의 합집합**이다.

- 덮어쓰기는 agent를 빼거나 navigation을 끄지 못한다. 저장한 데이터를 지우는 것은 합집합이 빌 때뿐이다.
- 기본 agent는 12.7.3절의 표를 등록 차례로 적용한 결과다. 갱신 방식은 늘 `Dynamic`이다. 권한과 `loadOnClient`는 보지 않는다.
- 값은 Tick마다 처음부터 다시 구한다. 덮어쓰기를 놓거나 지우거나 고치면 12.5절의 기다림 뒤에 적용한다. UE의 `ApplyChanges` 버튼은 두지 않는다.
- 게임과 다르게 보이는 점: 덮어쓰기가 끄는 agent도 편집 화면에는 보인다.

쿠킹 검사(12.8절)는 WorldSettings만 본다. 덮어쓰기가 켜는 agent가 데이터에 없으면 실행 중 Warning이 알린다.

## 12.8 쿠킹 검사

저장한 데이터가 하나라도 붙으면 형상으로 짓지 않는다(ND20). 맵이 agent를 넓힌 뒤 다시 저장하지 않으면 새 agent는 게임에서 navmesh가 없다. 지금 검사(`FindUnusableLevelAgents`)는 데이터에 있는 agent만 보므로 알 수 없다. 쿠킹은 **맵에서 켜졌는데 데이터에 없는 agent**도 Warning으로 알린다.

남는 한계: 두 맵이 같은 하위 레벨을 쓰면 하위 레벨의 데이터에는 마지막으로 저장한 맵의 agent만 들어간다. 하위 레벨에도 자기 WorldSettings가 있고, 쿠킹은 레벨마다 그 레벨의 설정으로 검사한다. 하위 레벨의 설정이 비어 있으면(모든 agent) agent를 줄인 맵에서 저장한 하위 레벨은 빠진 agent를 알린다. 뜻한 것이면 하위 레벨의 `supportedAgents`를 맵과 같게 둔다.

## 12.9 단계와 시험

| 단계 | 내용 |
| --- | --- |
| NV12a(WT7) | `WorldNavigationSettings`, agent 고르기, 갱신 방식, 클라이언트 기본값. 구현, 미빌드 |
| NV12b1 | 레벨 데이터 장부, agent 하나씩 끄고 켜기(플레이 전 포함), `Kept`. 구현, 미빌드 |
| NV12b2 | 덮어쓰기 Actor, 플레이 중 적용, 갱신 방식, 편집 World의 합집합. 구현, 미빌드 |
| NV12b3 | 같은 World의 주 맵 바꾸기. 구현, 미빌드 |

NV12a 시험(`NavMapConfig_`, 고르기 표와 이름 pool은 `NavSubsystem_`, 쿠킹은 `NavLevelAttach_`·`LevelNavigationCook_`, 이동 요청은 `AiMove_`):
- agent 둘 가운데 하나만 고름: 그 agent만 navmesh가 있고, 꺼진 이름·작은 크기의 질의도 켜진 agent로 간다. 레벨 저장에 켜진 agent만 들어간다.
- 고른 이름이 프로젝트에 없음: Warning, navmesh 없음.
- `enabled` 거짓: 경로 없음, `HasNavMesh` 거짓, 컴포넌트 등록·해제와 World 종료가 정상, 색인 없음.
- `strictlyStatic`: 프로젝트가 `Dynamic`이어도 플레이 중 물체를 옮겼을 때 tile을 다시 짓지 않는다. 붙은 레벨 데이터는 쓴다.
- `defaultAgent`: 크기를 모르는 질의가 그 agent로 간다. 크기를 준 질의는 크기로 고른다.
- 권한 없는 World: 프로젝트 기본(꺼짐), 프로젝트 켬, 프로젝트 켬 + 맵 끔.
- 편집 World: agent를 끄고 켜면 기다린 뒤 한 번 다시 짓는다. 경계를 움직여도 꺼진 agent 때문에 전체 다시 짓기가 일어나지 않는다(다시 짓기 수로 확인).
- 플레이 중 필드를 씀: 바뀌지 않는다.
- 예약 없이 주 Level을 편입함: 꺼진 agent의 레벨 데이터가 붙지 않는다. 프로젝트가 `Dynamic`이고 맵이 `strictlyStatic`이면 데이터가 붙는다.
- 주 Level의 설정이 agent를 끔: 먼저 붙은 데이터는 켜진 agent의 몫만 남는다. 갱신 방식만 바뀌면 데이터 없이 들어온 레벨을 한 번씩 알리고, 내려가는 레벨은 알리지 않는다. seed가 남아 그 둘레 tile부터 짓는다.
- 주 Level의 설정이 agent나 navigation을 켬(NV12b1): 먼저 들어온 레벨의 데이터가 붙고 형상으로 짓지 않는다. 프로젝트가 `Dynamic`이고 맵이 정적이어도 같다. 미리 형상으로 지었으면 켠 agent만 더 짓는다.
- 꺼진 agent의 데이터만 있는 레벨(NV12b1): 형상으로 짓는 World에서는 알리지 않고, 데이터 World에서는 시작할 때, 플레이 중에 들어오면 다음 Tick에 한 번 알린다.
- agent를 끄기 전에 넣은 비동기 경로 요청: 켜진 agent가 답한다.
- invoker를 등록한 뒤 `strictlyStatic`: Warning 한 번.
- 플레이 중 설정이 다른 주 Level을 예약하고 편입함: 예약만으로는 그대로고, 편입하면 새 설정을 쓴다.
- 프로젝트 첫 agent를 끈 맵의 crowd 이동: 켜진 agent의 navmesh에서 움직인다.
- navigation이 없는 World: 레벨 데이터가 있어도 Warning이 없고, 직선 이동 요청도 실패하고, 저장하면 데이터가 지워진다.
- 편집 World에서 껐다 켠 뒤 물체를 옮기면 tile이 따라온다. 배열에 빈 이름을 더해도 다시 짓지 않는다. 적용을 기다리는 중에 저장하면 새 agent 묶음으로 저장된다.
- 쿠킹: 데이터에 없는 켜진 agent를 알리고, 꺼진 agent는 알리지 않는다.
- 설정과 World의 이름 pool이 다를 때 `preferredAgent`가 맞는다.
- `SelectNavAgent` 표: 규칙 1–5마다 하나씩, 마스크 전부면 지금 결과와 같음.

NV12b 시험(`NavOverride_`):
- 정책 셋과 "navigation 있음·없음"의 표 여섯 칸. 모르는 이름, 빈 이름만 있는 목록.
- 데이터 World에서 agent를 켬: 저장한 tile이 붙고, 이미 있던 agent의 navmesh와 관찰하던 경로는 그대로다. 겹치는 레벨 둘의 쌓기 차례가 편입 차례와 같다.
- 형상으로 지은 뒤 데이터 레벨이 얹힌 World에서 agent를 켬: 두 영역이 모두 있고, 다음 Tick들에 다시 짓기가 되풀이되지 않는다.
- 처음부터 올라온 레벨의 덮어쓰기: 붙은 데이터를 쓰고 형상으로 짓지 않는다(짓기 수 0).
- navigation을 끈 채 시작한 World를 켬. 껐다 켬: byte를 놓은 레벨마다 Warning, 형상으로 짓지 않음.
- 켜진 agent의 몫을 붙이지 못한 레벨에서, 꺼진 agent의 몫은 켤 때 붙는다.
- 켠 agent의 데이터를 붙인 레벨이 내려가면 그 바닥도 없어진다. `DynamicModifiersOnly`에서 켠 agent는 데이터의 표면으로, 형상으로 지은 World에서는 켠 때의 형상으로 짓는다(14.5절).
- 갱신을 멈추는 덮어쓰기와 같은 프레임에 온 바뀜도 담긴다. 멈춘 형상 World는 `Rebuild`로 다시 지을 수 있다.
- 데이터를 쓰던 agent를 끄고 데이터가 없는 agent를 켜면 형상으로 한 번 짓는다.
- 껐다 켠 World는 꺼진 동안의 바뀜을 알고, 켠 뒤의 바뀜도 따라간다.
- 셀로 나눈 맵: 셀이 줄에서 붙는 중에 agent를 켜고 끔. 다른 agent의 tile이 섞이지 않는다.
- `DynamicModifiersOnly`: 문을 치운 뒤 켠 agent도 문이 없는 길을 찾는다. 나중에 온 셀도 같다.
- 끈 agent로 끝난 비동기 질의가 전달 전이면 켜진 agent가 답한다.
- 주 맵 바꾸기(`NavMapSwitch_`): 설정이 다른 두 맵, 갱신 방식이 다른 두 맵(앞 맵의 tile이 남지 않음), 내려간 레벨의 덮어쓰기가 새 맵에 남지 않음, 두 맵 사이에 온 덮어쓰기, 시작하기 전에 갱신을 멈추는 덮어쓰기, 아직 올라와 있는 앞 맵의 셀, 원점이 다른 데이터, 플레이 중에 온 첫 맵.
- 편집 World: `enabled`를 끈 덮어쓰기가 올라와 있어도 저장한 데이터가 줄지 않는다. 켜는 agent는 더해진다.
- 클라이언트: `loadOnClient`와 프로젝트 허락의 네 조합.

## 12.10 결정

| ID | 결정 | 버린 안 |
| --- | --- | --- |
| ND94 | agent는 이름 목록으로 고른다 | UE 마스크: 프로젝트 설정에서 agent 차례를 바꾸면 저장한 맵이 다른 agent를 가리킨다 |
| ND95 | 꺼진 agent는 자리를 지키고 navmesh만 비운다(UE와 같다) | 목록에서 뺌: link·invoker 마스크의 bit가 다른 agent를 뜻하게 된다 |
| ND96 | navigation을 끈 World도 subsystem은 연결해 두고 `HasNavigation()`으로 알린다 | UE처럼 만들지 않음: 맵 설정을 알기 전에 이미 만들어졌고, 편집 World에서 다시 켤 수 없다 |
| ND97 | 클라이언트 기본은 UE와 같이 꺼짐이고, 맵은 끌 수만 있다 | 맵이 프로젝트의 끔을 이기는 세 갈래 값: UE에 없는 규칙이고, 프로젝트 설정만 보고 클라이언트 비용을 알 수 없게 된다 |
| ND98 | 맞는 agent가 없으면 모두로 넓히지 않고 끈다 | 넓히기: 이름 오타가 의도와 다른 navmesh를 만든다 |
| ND99 | 플레이 중에는 맵 설정을 바꾸지 않는다(새 주 Level을 편입할 때만 바꾼다) | 바로 적용: 건너뛴 레벨 데이터를 다시 붙일 길이 없어 켠 agent의 navmesh가 빈 채로 남는다(NV12b가 만든다) |
| ND100 | 게임에서 덮어쓰기는 레벨이 내려가도 남는다(UE와 같다). 주 맵을 바꾸면 사라진다 | 내려가면 되돌림: UE와 다르고, 스트리밍 경계를 넘나들 때마다 navmesh를 비우고 다시 붙인다 |
| ND101 | 편집 World는 덮어쓰기를 합집합으로만 본다 | 게임과 똑같이 보임: 덮는 레벨을 연 채 저장하면 주 맵의 데이터가 줄거나 지워진다 |
| ND102 | 레벨 데이터 장부를 갱신 상태 밖에 둔다 | 붙은 레벨 기록만 봄: 꺼진 agent와 navigation이 없던 동안의 레벨을 알 수 없어 조용한 구멍이 생긴다 |
| ND103 | 가져온 byte는 붙이지 않은 몫이 있을 때만 쥔다 | 늘 쥠: 덮어쓰기를 쓰지 않는 게임도 tile 메모리가 두 배다. 끈 agent를 숨겨 둔 채 붙임: 끈 agent의 메모리를 그대로 쓴다 |
| ND104 | 플레이 중 덮어쓰기는 갱신 방식을 `Static`으로만 바꾼다 | 어느 쪽으로든: 형상을 모으고 색인을 새로 채우는 일이 플레이 도중에 생기고, 붙은 데이터를 버려야 한다. 쓰는 곳이 없다 |
