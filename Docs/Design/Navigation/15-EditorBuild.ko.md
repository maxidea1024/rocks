# 15. Strata에서 navmesh 짓기(NV15)

[내비게이션 상세 설계](README.ko.md)의 15장이다. 편집 World가 저장한 navmesh로 열리고, 편집을 따라 tile을 다시 짓고, Build 메뉴에서 통째로 다시 지을 수 있게 한다. 5.2절 ND19의 "편집 World는 레벨 데이터를 붙이지 않는다"(차이 30)를 바꾼다. 경로 약어는 README와 같다.

상태: 설계, 교차 검증 전. 구현은 a, b, c 순이고 셋 다 Navigation 몫이다. c는 Rocks Strata 몫의 코드 리뷰를 받는다. NV14와 다른 묶음으로 올린다.

## 15.1 고칠 것

지금 Strata에는 navmesh를 지을 길이 없다.

- `NavigationWorldSubsystem`은 `TickInEditor`를 재정의하지 않는다. 편집 World의 `UpdateEditorFrame`이 `OnTick`을 부르지 않는다.
- 편집 World는 `Rebuild()`를 불러야 처음 짓는데, 그것을 부르는 에디터 코드가 없다.
- 그래서 `built_`가 늘 거짓이고 `ExportLevelData`는 `NotReady`다. 레벨 저장은 옛 byte를 옮기기만 한다. Strata로 만든 레벨에는 navigation 데이터가 들어갈 수 없다.

`Dynamic` 게임은 시작할 때 지으므로 돈다. `Static`과 `DynamicModifiersOnly`는 데이터가 없는 레벨에서 시작한다.

코드를 읽고 안 것이다. **구현 앞에 증상부터 확인한다(NV15-0).**

1. 엔진 시험: 편집 World에 경계 volume과 바닥을 놓고 `UpdateEditorFrame`을 돌린 뒤 navmesh가 있는지 본다. 고치기 전의 첫 빌드에서 실패해야 한다.
2. 트렁크의 Strata를 별도 데스크톱에서 띄워 같은 일을 한다. Navigation 표시를 켠 화면을 찍고, 저장한 패키지의 navigation 데이터가 비었는지 본다.

둘 가운데 하나라도 증상이 없으면 멈추고 이 절부터 고친다.

## 15.2 UE

| 몫 | UE |
| --- | --- |
| 편집 중 자동 갱신은 사용자 설정 `bNavigationAutoUpdate`(기본 켬)다. 끄면 빌드를 잠그고, 다시 켜면 전부 다시 짓는다 | `NS/Private/NavigationSystem.cpp:4814`, `:1853` |
| 맵을 열면 저장한 navmesh를 그대로 쓴다. 여는 동안 쌓인 경계 바뀜을 버려 "열자마자 다시 짓기"를 막는다 | `NavigationSystem.cpp:1355`(`OnWorldInitDone`) |
| 끄는 동안에도 octree를 갱신하고 tile을 다시 짓는다 | `NS/Public/NavigationSystem.h:1185` |
| 한꺼번에 도는 tile 작업은 worker 수의 두 배까지다 | `NS/Private/NavMesh/RecastNavMeshGenerator.cpp` |
| PIE 중에는 편집 World의 navigation이 멈춘다 | `NavigationSystem.cpp:1642`(`bIsPIEActive`) |
| 자동 갱신을 껐고 바뀐 것이 있으면 화면에 "NAVMESH NEEDS TO BE REBUILT"를 낸다 | `NavigationSystem.cpp:6237–6256` |
| Build 메뉴의 Navigation 구역에 Build Paths가 있다. Geometry 구역 다음이고 Build All에 든다. 다 지을 때까지 막는다 | `LevelEditorMenu`의 `LevelEditorNavigation`, `UNavigationSystemV1::Build()` |
| Build Paths가 끝나면 레벨을 dirty로 둔다 | `EditorBuildUtils`(`MarkPackageDirty`) |
| 짓는 동안 "Building Navigation (N)" 알림과 취소 단추를 보인다. 자동 갱신은 0.1초를 넘을 때만이다 | `NavigationBuildingNotification.cpp` |
| 저장은 그때 있는 tile을 그대로 담는다. 짓기를 기다리지도, 덜 지었다고 적지도 않는다 | `RecastNavMesh.cpp`(`Serialize`) |

UE는 덜 지은 navmesh나 자동 갱신을 끈 채 낡은 navmesh를 저장할 수 있고, 다시 열면 그 사실을 모른다. Rocks는 이것을 따르지 않는다(15.6절).

## 15.3 부르는 쪽이 보는 함수(NV15a)

에디터 코드는 Navigation 모듈에 의존하지 않는다. `World`의 `NavigationSystem`에 가상 함수를 더한다. 모두 `#if ROCKS_WITH_EDITOR_DATA` 안이다. 게임과 전용 서버 빌드에는 선언도 구현도 없다. 기본 구현은 `Unsupported`나 빈 값이다.

| 함수 | 뜻 |
| --- | --- |
| `Result<void> RequestBuild()` | 켜진 agent의 모든 navmesh를 World의 형상으로 다시 짓게 한다. 막지 않는다. 자동 갱신이 꺼졌어도 짓는다 |
| `void CancelBuild()` | 요청한 짓기를 멈춘다. 이미 넣은 tile은 둔다. 남은 좌표는 "낡음"으로 남는다 |
| `NavigationBuildStatus BuildStatus() const` | 남은 tile 수, 에셋을 기다리는지, 요청한 짓기가 도는지, 낡았는지와 그 까닭 |
| `void SetAutoUpdate(bool)` | 편집 중 자동 갱신 |
| `void SetBuildPaused(bool)` | tile을 새로 내지 않는다. 바뀐 것은 계속 적는다(Tryout) |
| `bool FinishBuild(uint32 milliseconds)` | 대기 tile을 주어진 시간까지 지금 짓는다. 다 지었으면 참이다(저장, Tryout 시작, 명령) |
| `void MarkStoredOutdated(ObjectHandle level)` | 연 레벨의 저장본이 낡은 것으로 적혀 있다(15.6절). 편입 앞에 부른다 |

`NavigationBuildStatus`의 낡은 까닭은 `None`, `NeverBuilt`(경계는 있는데 데이터가 없음), `Unusable`(판이나 지문이 다름, 읽지 못함), `StoredOutdated`(낡은 채 저장됨), `Pending`(바뀐 tile이 남음)이다. 화면 문구와 명령의 `--check`(NV14e)가 같은 값을 쓴다.

지금의 `Rebuild()`는 그대로 둔다. 게임과 시험이 쓰는 한 번에 짓는 함수다.

## 15.4 저장한 navmesh로 열기(NV15a)

편집기의 레벨 열기(`OpenLevel`)가 저장한 navigation 데이터를 읽어 `LevelAdoptOptions::navigationData`로 넘긴다. 주 Level만이다.

**쌓지 않고 되살린다.** 게임 World는 여러 레벨의 tile을 쌓고 뗀다(`NavLevelDataState`). 편집 World는 그 장부를 쓰지 않는다. 데이터로 navmesh를 만들어(`CreateForLevelData`, `LevelTile`, `CommitTiles`) `Rebuild()`가 만든 것과 같은 자리에 둔다. 색인을 채우고 `built_`를 켠다. 그 뒤로는 이 세션에서 지은 navmesh와 다르지 않다. 저장, 다시 짓기, 표시에 새 갈래가 생기지 않는다. 실행 중 갱신 방식은 지금처럼 `Dynamic`이다.

되살리는 때는 `OnLevelAdopted`다. 그 앞에서는 맵 설정과 덮어쓰기 Actor가 아직 없어 어느 agent를 쓸지 모른다. `OnLevelAdopting`은 byte만 옮겨 가진다.

켜진 agent 모두의 지문이 맞아야 되살린다. 하나라도 다르거나 없으면 전부 되살리지 않고 `Unusable`이다. 일부만 되살리면 저장할 때 나머지 agent의 자리가 빈다. 되살리지 못한 레벨을 저장하면 옛 byte를 그대로 옮긴다(지금과 같다).

경계도 견준다. 저장한 상자와 지금 레벨의 경계 volume이 다르면(파일을 밖에서 고친 때) 되살리되 `StoredOutdated`다.

**열 때 할 일을 만들지 않는다.** 열면서 등록된 컴포넌트는 색인에만 들고 tile을 다시 짓게 하지 않는다. 저장할 때 이미 담았기 때문이다.

문제는 메시다. 정적 메시의 형상은 편입 뒤 여러 프레임에 걸쳐 온다(14.1절). 그 도착도 "바뀜"으로 세면 열 때마다 레벨을 통째로 다시 짓는다. 그래서 **여는 창**을 둔다.

- 창은 편입에서 시작해, `OnLevelAdopted`가 왔고 World가 기다리는 에셋이 없을 때 닫힌다.
- 창 안에서는 tile을 내지 않는다. 덜 온 형상으로 지으면 구멍이 난다.
- 창 안에서 처음 온 형상은 색인에만 넣는다.
- 창 안에서 형상이 이미 있는 컴포넌트가 바뀌면 평소처럼 그 자리만 다시 짓는다.
- 아직 형상이 없는 컴포넌트가 옮겨지거나 지워지거나 다른 메시로 바뀌면, 저장한 navmesh의 어느 자리에 있었는지 알 수 없다. 이때는 모든 좌표를 다시 짓는다. 드문 일이고, 틀린 navmesh를 남기는 것보다 낫다.
- 읽지 못한 메시는 실패 통지로 끝나므로 창을 붙잡지 않는다.

World가 기다리는 에셋이 있는지는 `World::SubsystemsHavePendingAssets()`로 본다. `WorldSubsystem::HasPendingAssets()`(기본 거짓)를 두고 `ComponentAssetLoader`가 재정의한다. `SubsystemsWantEditorFrame`과 같은 꼴이다. 새 판을 기다리는 것(다시 임포트)은 세지 않는다. 그 메시는 도착할 때 바뀜으로 온다.

창이 닫힌 뒤 늦게 생기는 컴포넌트(식생, 레벨 인스턴스)는 그 자리의 tile을 다시 짓게 한다. 같은 입력이라 같은 tile이 나온다. 계산만 쓰고 레벨은 dirty가 되지 않는다(15.6절).

되살린 tile에는 월드 레이어로 뺀 Actor(8.8절)의 형상이 없다. 게임이 받을 것이 그것이므로 그대로 보인다. 그 tile을 다시 지으면 그 Actor가 든다. 저장은 어느 쪽이든 지금처럼 빼고 다시 짓는다.

**데이터가 없는 레벨.** 경계 volume이 없으면 빈 navmesh를 지은 것으로 센다. volume을 놓으면 자동 갱신이 짓는다. 경계 volume이 있으면 `NeverBuilt`이고 열 때 짓지 않는다. 큰 레벨을 열 때마다 짓게 하지 않으려는 것이고 UE도 그렇다. 화면의 알림을 보고 Build Paths를 누른다.

## 15.5 편집을 따라가기(NV15b)

`TickInEditor()`를 참으로 한다. 편집 World에서 `OnTick`은 맵 설정 읽기, 자동 갱신, 요청한 짓기를 한다. crowd와 비동기 경로는 편집 World에 없다.

**한가할 때 쉰다.** `WantsEditorFrame()`은 다음 가운데 하나일 때만 참이다: 낼 수 있는 대기 tile이나 도는 작업이 있음, 미룬 전체 다시 짓기를 세는 중, 여는 창이 열림. 자동 갱신을 껐거나 멈췄는데 요청한 짓기도 없으면 대기 tile이 남아도 거짓이다. 다 지은 뒤 한 번 화면을 다시 그리게 한다.

**끄는 동안.** UE처럼 끄는 동안에도 다시 짓는다. 매 프레임의 바뀜은 좌표마다 하나로 합쳐진다. 이미 대기 중인 좌표는 다시 넣지 않고, 도는 중인 좌표는 끝난 뒤 한 번 더 짓는다. 그래서 끄는 시간이 길어도 대기열은 좌표 수를 넘지 않는다.

| 한도 | Rocks | UE |
| --- | --- | --- |
| 도는 작업 | min(worker 수, `maxTileJobs`) | min(worker 수 × 2, `MaxSimultaneousTileGenerationJobsCount`) |
| 한 프레임에 게임 스레드가 형상을 모으는 시간 | 새 설정 `editorTileCollectMilliseconds`(기본 4). 적어도 하나는 낸다 | 없음 |
| 경계 바뀜 | 32 tile까지 그 자리만, 넘으면 0.5초 뒤 전체(지금과 같다) | 바뀐 영역 |

시간 한도는 편집 World에만 있다. 한도는 언제 짓는지만 바꾸고 무엇을 짓는지는 바꾸지 않는다.

**전체 짓기도 나눠 한다.** 지금 전체 다시 짓기는 게임 스레드에서 다 끝날 때까지 막는다. 편집 World에서는 요청한 짓기와 0.5초 뒤의 전체 다시 짓기를 모두 좌표 대기열로 한다.

- 처음부터 지을 때의 원점·높이·tile 자리를 셈해 지금 navmesh와 견준다. 같으면 navmesh를 두고 모든 좌표를 대기열에 넣는다. 새 tile이 하나씩 바뀌고, 취소하면 나머지는 옛것이다.
- 다르면 빈 navmesh로 바꾸고 모든 좌표를 넣는다. 그래서 Build Paths의 결과는 편집한 순서와 상관없이 `Rebuild()`와 byte가 같다.
- 에셋을 기다리는 동안에는 시작하지 않고 상태에 "기다림"을 보인다.

**자동 갱신 설정.** 사용자 설정 `NavigationBuildUserSettings::updateAutomatically`(기본 켬)다. `LightingBuildUserSettings`와 같은 자리에 둔다. 끄면 바뀐 좌표를 적기만 하고 짓지 않는다. 다시 켜면 적어 둔 좌표만 짓는다. UE는 전부 다시 짓지만, 적어 둔 것이 있으므로 그럴 필요가 없다. 적다가 메모리가 모자라면 모든 좌표로 바꾼다.

**실행 취소.** navmesh는 기록에 넣지 않는다. 취소와 다시 실행은 컴포넌트 통지로 오고, 그 자리의 tile을 다시 짓는다. 입력이 같으면 tile의 byte도 같다.

**Tryout.** Tryout이 도는 동안 셸이 `SetBuildPaused(true)`를 부른다. 도는 작업은 거두고 새로 내지 않는다. 편집 World의 바뀜은 계속 적고, 끝나면 이어 짓는다. Tryout World는 자기 navmesh를 따로 가지므로 서로 닿지 않는다.

**레벨 인스턴스.** 저장 데이터는 주 Level의 것만 되살린다. 옆에 올라온 레벨의 경계와 형상은 평소의 바뀜이다. 그 자리를 다시 짓는다. 스트리밍 셀은 저장할 때 나뉘고(8장) 편집 World에서는 레벨 하나라 따로 할 일이 없다.

## 15.6 저장과 dirty(NV15b)

낡은 navmesh를 말없이 저장하지 않는다.

**저장할 때.** 사용자가 저장하면 `FinishBuild(saveWaitMilliseconds)`를 먼저 부른다(기본 1000). 상자 하나를 옮기고 바로 저장하는 흔한 경우가 여기서 끝난다. 자동 갱신이 꺼졌거나 Tryout 중이면 기다리지 않는다. 자동 저장과 사본 저장도 기다리지 않는다.

그래도 남은 것이 있으면 지금 있는 tile을 저장하고 `LevelAsset::navigationOutdated`를 참으로 적는다. 로그에는 남은 tile 수와 함께 Warning을 낸다. 화면에는 15.7절의 알림이 이미 떠 있다.

옛 byte를 옮기는 저장(되살리지 못함, 지은 적 없음)도 경계 volume이 있으면 참으로 적는다. 다 지은 navmesh를 담았을 때만 거짓이다.

`navigationOutdated`는 EditorOnly 필드다. navigation 데이터의 형식에 넣지 않는다. 데이터를 풀지 않고 읽을 수 있고, NV14의 판 3과 얽히지 않는다. 쿠킹은 이 값이 참인 레벨마다 Warning을 낸다. 필드가 없는 옛 패키지는 거짓이다.

**다시 열 때.** 참이면 `StoredOutdated`다. 저장한 navmesh를 되살리고 알림을 띄운다. 저절로 짓지는 않는다.

**레벨이 dirty가 되는 때.**

| 일 | dirty |
| --- | --- |
| 레벨을 열고 저장본을 되살림 | 아니다 |
| 편집을 따라 tile을 다시 지음 | 아니다. 편집이 이미 dirty로 두었다 |
| 창이 닫힌 뒤 온 컴포넌트로 다시 지음 | 아니다 |
| Build Paths가 끝남 | 그렇다(UE와 같다) |
| 낡은 채 저장했는데 그 뒤 다 지어짐 | 그렇다. 저장본이 화면과 다르다 |

셸이 기록 밖 변경으로 dirty를 둔다(`TransactionHistory::MarkPackages`, `NoteUnrecorded`). 그래야 실행 취소로 저장한 때까지 돌아가도 dirty가 풀리지 않는다.

**Tryout 시작.** `Static`과 `DynamicModifiersOnly`의 Tryout은 편집 World의 navmesh를 받는다. 저장과 같이 `FinishBuild`를 부르고, 남으면 지금처럼 남은 수를 로그에 적는다.

## 15.7 메뉴와 화면(NV15c)

Build Lighting의 선례를 따른다. 파일은 `EditorFramework/Private/Shell/ShellNavigationMenu`와 `ShellNavigationBuild`이고, 토큰, `canExecute`, 까닭을 적는 툴팁, 취소 항목의 꼴이 같다.

- **자리.** Build 메뉴의 Navigation 구역이다. Lighting 다음이고, 앞으로 Reflections·Visibility·Geometry 구역이 생기면 그 다음이다.
- **항목.** `Build Paths`, `Cancel Navigation Build`, 체크 항목 `Update Navigation Automatically`. UE는 마지막 것을 설정 창에 둔다. Strata의 설정 창에도 같은 값이 보이고, 메뉴의 것은 그 지름길이다.
- **할 수 없는 까닭.** 레벨 없음, 읽기 전용 레벨, 이미 짓는 중, Tryout 중, navigation이 꺼진 맵.
- **Build All.** 아직 없다. 생기면 UE처럼 넣는다.
- **진행.** 요청한 짓기는 바로, 자동 갱신은 0.1초를 넘으면 상태 표시줄의 진행 작업 "Building Navigation (N)"을 보인다. 취소할 수 있다. 요청한 짓기가 끝나면 알림 "Navigation building completed."를 낸다. 실패하면 까닭을 알린다.
- **낡음 알림.** 레벨 viewport 왼쪽 위에 "NAVMESH NEEDS TO BE REBUILT"를 보인다. "LIGHTING NEEDS TO BE REBUILT"의 아랫줄이다. 낡은 까닭이 있고 아무것도 짓고 있지 않을 때만이다. 자동 갱신이 켜진 채 짓는 중이면 곧 풀릴 일이라 띄우지 않는다. 사용자 설정 `showUnbuiltMessage`로 끌 수 있다.
- **레벨을 닫을 때.** 짓는 중이어도 막지 않는다. 조명 굽기와 달리 결과가 World 안에만 있고, 남는 worker 프로세스도 없다.

`ShellNavigationState`(`PanelContext`)가 viewport에 낡았는지를 준다. `ShellLightingState`와 같은 꼴이다.

## 15.8 단계와 시험

| 단계 | 내용 |
| --- | --- |
| NV15-0 | 증상 확인(15.1절) |
| NV15a | `NavigationSystem` 함수, 저장본 되살리기, 여는 창, `HasPendingAssets` |
| NV15b | 편집 프레임 갱신, 나눠 짓는 전체 짓기, 자동 갱신 끄기, 저장과 dirty, `navigationOutdated`, 쿠킹 Warning |
| NV15c | 메뉴, 진행, 알림, 설정, Strata self-test와 화면 확인 |

시험은 형상이 오는 때를 시험이 정한다. 시간이나 worker 속도에 기대지 않는다.

- a: 되살린 navmesh의 tile byte가 저장본과 같다. 열고 에셋이 다 온 뒤에도 다시 지은 tile이 0이고 패키지가 dirty가 아니다. 형상이 오기 전에 컴포넌트를 옮기고 지우고 바꾼 세 경우의 결과가 `Rebuild()`와 같다. 형상이 이미 온 컴포넌트를 옮기면 그 자리만 짓는다. 읽기에 실패한 메시가 창을 붙잡지 않는다. agent 하나의 지문이 다르면 되살리지 않고, 저장이 옛 byte를 옮긴다.
- b: 경계 volume을 놓으면 지어진다. 끄는 프레임이 이어져도 대기열에 좌표가 한 번만 든다. 끈 채 고친 뒤 켜면 그 좌표만 짓는다. 다 지은 뒤 `WantsEditorFrame`이 거짓이다. 끈 채 바뀐 것이 남아도 거짓이다. 요청한 짓기의 결과가 `Rebuild()`와 byte가 같다(원점이 그대로인 때와 바뀐 때). 취소하면 옛 tile이 남고 `Pending`이다. 실행 취소 뒤 tile byte가 처음과 같다. 낡은 채 저장하면 필드가 참이고, 다시 열면 `StoredOutdated`이고, 다 지어지면 레벨이 dirty가 된다. 멈춘 동안 tile을 내지 않고, 풀면 이어 짓는다.
- c: 메뉴의 항목과 까닭마다의 툴팁, 진행과 취소, 알림이 뜨고 사라지는 조건, Build Paths 뒤의 dirty, 실행 취소로 풀리지 않음. Strata를 띄워 volume 놓기, 상자 끌기, 저장, 다시 열기, Tryout 다녀오기를 화면으로 확인한다.
- 게임과 전용 서버 구성(`ROCKS_WITH_EDITOR_DATA=0`)에서 빌드된다.

시험 저장소의 레벨 여섯에는 navigation 데이터가 없다. 새 필드의 기본값이 거짓이라 다시 저장하지 않는다.

## 15.9 결정

| 번호 | 결정 | 까닭 |
| --- | --- | --- |
| ND121 | 에디터는 `NavigationSystem`의 가상 함수만 부른다. 함수는 편집기 구성에만 있다 | 셸이 Navigation에 의존하지 않고, 게임 빌드에 편집기 코드가 없다 |
| ND122 | 편집 World는 저장본을 쌓지 않고 되살린다 | 되살린 뒤에는 이 세션에서 지은 것과 같아 갈래가 없다. ND19를 바꾼다 |
| ND123 | 열 때 온 형상은 tile을 다시 짓게 하지 않는다. 형상 없는 컴포넌트가 바뀌면 모두 다시 짓는다 | 여는 비용이 없고, 옛 자리를 모르는 채 틀린 tile을 남기지 않는다 |
| ND124 | 낡은 저장본은 `LevelAsset::navigationOutdated`로 적는다 | 다시 열거나 쿠킹할 때도 알 수 있다. 데이터 형식을 바꾸지 않는다 |
| ND125 | 낡은 레벨을 열어도 저절로 짓지 않는다 | 여는 시간이 레벨 크기에 끌려가지 않는다. UE와 같다 |
| ND126 | 저장은 정한 시간까지만 기다린다 | 흔한 경우는 다 지어 저장하고, 큰 짓기가 저장을 붙잡지 않는다 |
| ND127 | 편집 World의 전체 짓기는 좌표 대기열로 한다 | 편집기가 멈추지 않고 취소할 수 있다 |
| ND128 | 자동 갱신을 꺼도 바뀐 좌표를 적는다 | 다시 켤 때 전부 짓지 않는다 |

## 15.10 UE와 다른 점(14.10절에서 이어짐)

- 106. 낡은 navmesh를 저장하면 그 사실을 레벨에 적고, 다시 열 때와 쿠킹할 때 알린다. UE는 연 채로 있을 때만 안다.
- 107. 저장이 대기 tile을 1초까지 기다린다. UE는 기다리지 않는다.
- 108. 자동 갱신을 다시 켜면 바뀐 좌표만 짓는다. UE는 전부 다시 짓는다.
- 109. Build Paths가 편집기를 막지 않는다. UE는 다 지을 때까지 막는다.
- 110. 알림 "NAVMESH NEEDS TO BE REBUILT"가 자동 갱신이 켜졌어도 저장본이 낡았거나 쓸 수 없으면 뜬다.
- 111. `Update Navigation Automatically`가 Build 메뉴에도 있다.

차이 30은 없어진다.
