# 15. Strata에서 navmesh 짓기(NV15)

[내비게이션 상세 설계](README.ko.md)의 15장이다. 편집 World가 저장한 navmesh로 열리고, 편집을 따라 tile을 다시 짓고, Build 메뉴에서 통째로 다시 지을 수 있게 한다. 5.2절 ND19의 "편집 World는 레벨 데이터를 붙이지 않는다"(차이 30)를 바꾼다. 경로 약어는 README와 같다.

상태: 교차 검증 1회 반영(15.11절). a와 b는 코드 리뷰까지 반영했고, c도 코드 리뷰까지 반영했다. 엔진 시험과 화면 확인은 아직 하지 않았다. 구현은 a, b, c 순이고 셋 다 Navigation 몫이다. c는 Rocks Strata 몫의 코드 리뷰를 받는다. NV14와 다른 묶음으로 올린다.

## 15.1 고칠 것

지금 Strata에는 navmesh를 지을 길이 없다.

- `NavigationWorldSubsystem`은 `TickInEditor`를 재정의하지 않는다. 편집 World의 `UpdateEditorFrame`이 `OnTick`을 부르지 않는다.
- 편집 World는 `Rebuild()`를 불러야 처음 짓는데, 그것을 부르는 에디터 코드가 없다.
- 그래서 `built_`가 늘 거짓이고 `ExportLevelData`는 `NotReady`다. 레벨 저장은 옛 byte를 옮기기만 한다. Strata로 만든 레벨에는 navigation 데이터가 들어갈 수 없다.

게임은 돈다. `Dynamic`은 늘 시작할 때 짓고, `Static`과 `DynamicModifiersOnly`도 데이터가 없으면 Warning을 내고 시작할 때 짓는다(`StartNavigation`). 대신 시작이 그만큼 멈추고, 미리 지어 두는 두 방식의 뜻이 없어진다. 편집기에서는 navmesh를 볼 수 없다.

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
| 자동 갱신을 껐고 바뀐 것이 있으면 화면에 "NAVMESH NEEDS TO BE REBUILT"를 낸다. 파티션된 World에서는 내지 않는다 | `NavigationSystem.cpp:6237–6256` |
| Build 메뉴의 Navigation 구역에 Build Paths가 있다. Geometry 구역 다음이고 Build All에 든다. 다 지을 때까지 막는다 | `LevelEditorMenu`의 `LevelEditorNavigation`, `UNavigationSystemV1::Build()` |
| Build Paths가 끝나면 레벨을 dirty로 둔다(External Actors를 쓰는 레벨은 빼고). 시작할 때 실행 취소 기록을 비운다 | `UnrealEd/Private/EditorBuildUtils.cpp:442–460` |
| 짓는 동안 "Building Navigation (N)" 알림과 취소 단추를 보인다. 자동 갱신은 0.1초를 넘을 때만이다 | `NavigationBuildingNotification.cpp` |
| 저장은 그때 있는 tile을 그대로 담는다. 짓기를 기다리지도, 덜 지었다고 적지도 않는다 | `RecastNavMesh.cpp`(`Serialize`) |

UE는 덜 지은 navmesh나 자동 갱신을 끈 채 낡은 navmesh를 저장할 수 있고, 다시 열면 그 사실을 모른다. Rocks는 이것을 따르지 않는다(15.6절).

## 15.3 부르는 쪽이 보는 함수(NV15a)

에디터 코드는 Navigation 모듈에 의존하지 않는다. `World`의 `NavigationSystem`에 가상 함수를 더한다. 모두 `#if ROCKS_WITH_EDITOR_DATA` 안이다. 게임과 전용 서버 빌드에는 선언도 구현도 없고, 부르는 쪽(LevelAssetsEditor)도 같은 `#if`로 감싼다. 기본 구현은 `Unsupported`나 빈 값이다.

| 함수 | 뜻 |
| --- | --- |
| `Result<void> RequestBuild()` | 켜진 agent의 모든 navmesh를 World의 형상으로 다시 짓게 한다. 막지 않는다. 자동 갱신이 꺼졌어도 짓는다 |
| `void CancelBuild()` | 요청한 짓기를 멈춘다(15.5절) |
| `NavigationBuildStatus BuildStatus() const` | 아래 표 |
| `void SetAutoUpdate(bool)` | 편집 중 자동 갱신 |
| `void SetBuildPaused(bool)` | tile을 새로 내지 않는다. 바뀐 것은 계속 적는다(Tryout) |
| `bool FinishBuild(uint32 milliseconds)` | 남은 일을 주어진 시간까지 지금 한다. 다 했으면 참이다 |
| `void RefreshStoredActors(ObjectHandle level, Span<const ObjectHandle> actors)` | 저장본에 들지 않은 Actor다(15.4절) |

`NavigationBuildStatus`는 남은 tile 수와 표시 묶음이다. 표시는 함께 설 수 있다.

| 표시 | 뜻 | 풀리는 때 |
| --- | --- | --- |
| `NeverBuilt` | 경계는 있는데 지은 것도 저장본도 없다 | 전체 짓기가 끝남 |
| `Unusable` | 저장본의 판이나 지문이 다르거나 읽지 못했다 | 전체 짓기가 끝남 |
| `StoredOutdated` | 저장본이 낡은 것으로 적혀 있다(15.6절) | 전체 짓기가 끝남 |
| `Cancelled` | 전체 짓기를 그만두었다 | 전체 짓기가 끝남 |
| `Pending` | 바뀌었는데 아직 짓지 않은 것이 있다 | 남은 일이 없어짐 |
| `WaitingForGeometry` | 형상이 아직 오지 않은 컴포넌트가 있다 | 모두 옴 |
| `Building` | 요청한 짓기가 돌고 있다 | 끝나거나 취소함 |

앞의 넷은 **전체 짓기가 켜진 agent 모두에서 끝나야** 풀린다. 낡은 레벨을 열어 상자 하나를 고치면 그 자리만 새로워질 뿐 나머지는 여전히 낡았기 때문이다. 앞의 여섯 가운데 하나라도 있으면 "낡았다"고 한다. 화면 문구, 저장의 표시, 명령의 `--check`(NV14e)가 이 값을 쓴다.

**남은 일의 판정은 한 곳이다.** 대기 좌표와 도는 작업만 세면 모자란다. 막 옮긴 상자는 다음 갱신에서야 좌표가 되고, 경계, link, nav 관여 컴포넌트, 인스턴스 메시, 맵 설정도 저마다 기다리는 목록이 있다. `Pending`은 이 모두를 보는 함수 하나로 정하고 `BuildStatus`, `FinishBuild`, `WantsEditorFrame`, 저장이 함께 쓴다. 지금의 `CountUnfinishedTiles`는 로그에 적을 수를 셀 때만 쓴다.

지금의 `Rebuild()`는 그대로 둔다. 게임과 시험이 쓰는 한 번에 짓는 함수다.

## 15.4 저장한 navmesh로 열기(NV15a)

편집기의 레벨 열기(`OpenLevel`)가 저장한 navigation 데이터와 낡음 표시를 읽어 `LevelAdoptOptions::navigationData`로 넘긴다. 주 Level만이다.

**쌓지 않고 되살린다.** 게임 World는 여러 레벨의 tile을 쌓고 뗀다(`NavLevelDataState`). 편집 World는 그 장부를 쓰지 않는다. 데이터로 navmesh를 만들어(`CreateForLevelData`, `LevelTile`, `CommitTiles`) `Rebuild()`가 만든 것과 같은 자리에 두고 `built_`를 켠다. 그 뒤로는 이 세션에서 지은 navmesh와 다르지 않다. 저장, 다시 짓기, 표시에 새 갈래가 생기지 않는다. 실행 중 갱신 방식은 지금처럼 `Dynamic`이다. tile 자리 수는 저장된 tile 수가 아니라 `Build`처럼 경계의 칸 수로 잡는다. 그러지 않으면 경계를 조금만 넓혀도 자리가 모자라 전체를 다시 짓는다.

되살리는 때는 `OnLevelAdopted`다. 그 앞에서는 맵 설정과 덮어쓰기 Actor가 아직 없어 어느 agent를 쓸지 모른다. `OnLevelAdopting`은 byte만 옮겨 가진다. 색인도 이때 채우고 켠다. 편입 도중의 등록·이동·배치 펼치기 통지는 색인이 꺼져 있어 지금처럼 버려진다. 지금의 채우기 함수 둘은 형상을 빼거나 다 모은 형상을 받으므로, 있는 형상만 넣고 없는 것은 기다림으로 적는 함수를 새로 둔다.

켜진 agent 모두의 지문이 맞아야 되살린다. 하나라도 다르거나 없으면 전부 되살리지 않고 `Unusable`이다. 일부만 되살리면 저장할 때 나머지 agent의 자리가 빈다. 저장한 상자와 지금 레벨의 경계 volume은 집합으로 견준다. 다르면(파일을 밖에서 고친 때) 되살리되 `StoredOutdated`다. 달라진 자리는 연 뒤에 경계를 바꾼 것처럼 다시 짓는다. navmesh와 World의 경계가 어긋난 채로 두지 않으려는 것이다.

**형상을 기다리는 컴포넌트.** 정적 메시의 형상은 편입 뒤 여러 프레임에 걸쳐 온다(14.1절). 그 도착을 "바뀜"으로 세면 열 때마다 레벨을 통째로 다시 짓고, 오기 전에 지으면 구멍이 난다. 그래서 `PrimitiveComponent::IsNavigationGeometryPending()`(가상, 기본 거짓)을 두고, navigation이 참인 컴포넌트를 집합으로 쥔다.

- 정적 메시와 인스턴스 메시는 메시 칸을 기다릴 때 참이다. 실행 중에 바뀌는 메시(`RuntimeCollisionMeshComponent`)의 비동기 충돌은 게임과 Tryout World에만 있고 편집 World에서는 바로 만들므로 재정의하지 않는다. 지형 충돌은 편집 중 병합을 기다리는 동안이 있으면 재정의한다. `ComponentAssetLoader`의 대기 수는 쓰지 않는다. 머티리얼과 소리까지 세기 때문이다.
- 등록과 바뀜 통지에서 넣고 뺀다. 메시 요청은 등록 통지 뒤에 나가므로 막 등록한 것은 우선 넣고, 기다리지 않는 것은 다음 갱신이 뺀다. 읽지 못한 메시는 통지가 없을 수 있으므로 갱신 때마다 집합에 든 것만 다시 묻는다.
- 도착은 낸 쪽이 밝힌다. 형상을 넣는 코드를 `PrimitiveComponent::ArriveNavigationGeometry(apply)`로 감싸고, 그 안에서 나간 통지만 도착으로 센다. 메시 하나의 도착이 통지를 여러 번 내므로(기본 충돌, 형상) 도착한 것은 다음 갱신까지 집합에 둔다.
- 도착한 프레임이라도 그 밖의 통지는 편집이다. 도착 때 앞자리를 색인에 넣었으므로 평소처럼 그 tile만 다시 짓는다. 인스턴스 메시는 표면이 다음 갱신에서야 색인에 들어가므로, 그 전에 바꾸면 전부 다시 짓는다.
- 기다리던 메시를 다른 것으로 바꾸면 통지가 새 메시의 도착뿐이라 앞 메시의 도착과 가릴 수 없다. 바꾸는 쪽이 앞 요청을 버리기 전에 `PrimitiveComponent::NotifyNavigationGeometryReplaced()`를 부른다. 편집 World에서 기다리는 중일 때만 바뀜 통지를 보낸다.
- 메시 칸이 비었거나 충돌이 없는 컴포넌트는 기다리는 것이 아니다.

**여는 창.** 편입하면서 집합에 든 컴포넌트가 하나라도 남은 동안이다. 창은 `OnLevelAdopted`에서 열리고, 갱신에서만 닫힌다. 통지 안에서 닫으면 같은 프레임의 나머지 통지가 창 밖의 것이 된다. 뒤에 놓은 컴포넌트는 창을 늘리지 않는다. 창 안에서는 이렇게 한다.

- tile을 내지 않는다.
- 편입한 컴포넌트에 처음 온 형상은 색인에만 넣는다. 저장할 때 이미 담았기 때문이다.
- 형상이 있는 컴포넌트가 바뀌면 그 자리를 대기열에 넣는다.
- 기다리는 컴포넌트가 옮겨지거나 지워지거나 다른 메시로 바뀌면, 저장한 navmesh의 어느 자리에 있었는지 알 수 없다. 모든 좌표를 다시 짓게 한다. 드문 일이고, 틀린 navmesh를 남기는 것보다 낫다.
- 창 안에서 바뀐 link와, 주인의 형상을 기다리는 nav 관여 컴포넌트의 바뀜도 앞자리를 모르므로 모든 좌표를 다시 짓게 한다. 창 안에서 새로 놓은 것은 그 자리만 짓는다.
- `ExportLevelData`는 `NotReady`다. 그래서 저장과 Tryout은 저장본을 쓴다(15.6절).

창이 닫히면 편입한 link를 비추고 표를 채운다. 이때도 dirty로 두지 않는다. 바닥이 오기 전에 비추면 틀린 자리에 붙는다. smart link는 되살린 tile에 다시 칠하고, id가 겹쳐 새 id를 받은 link의 자리만 다시 짓는다.

창이 닫힌 뒤 늦게 생기는 컴포넌트(식생, 레벨 인스턴스)는 그 자리의 tile을 다시 짓게 한다. 같은 입력이면 같은 tile이 나온다.

**저장본에 들지 않은 Actor.** 저장은 바탕 navmesh에 들지 않는 월드 레이어의 Actor를 뺀다(8.8절). 그래서 되살린 tile에는 그 형상이 없다. 그대로 두면 나중에 그 Actor의 레이어를 지워도 navmesh가 바뀌지 않고, 저장은 뺄 것이 없다고 보아 Actor가 빠진 tile을 그대로 담는다. 레벨 열기가 저장과 같은 함수로 뺀 Actor를 찾아 `RefreshStoredActors`로 넘기고, 창이 닫히면 그 자리를 다시 짓는다. 편집 World의 navmesh는 늘 World의 모든 형상으로 지은 것이 된다. 이것은 여는 일의 일부라 자동 갱신을 껐어도 하고, `Pending`에 세지 않으며 레벨을 dirty로 두지 않는다. 저장은 그 좌표를 어차피 빼고 다시 짓는다. 저장할 때 아직 남은 좌표 가운데 이제 빼지 않는 것이 있으면 `Pending`으로 센다.

**데이터가 없는 레벨.** 경계 volume이 없으면 빈 navmesh를 지은 것으로 센다. volume을 놓으면 자동 갱신이 짓는다. 경계 volume이 있으면 `NeverBuilt`이고 열 때 짓지 않는다. 큰 레벨을 열 때마다 짓게 하지 않으려는 것이고 UE도 그렇다. `NeverBuilt`와 `Unusable`인 동안 자동 갱신은 아무것도 하지 않는다. 화면의 알림을 보고 Build Paths를 누른다.

**navigation이 꺼진 맵.** 낡음 표시가 없다. 켜면 경계 volume이 있을 때 `NeverBuilt`가 된다. 켜진 채 연 맵에서 껐다 켜면 지금처럼 다시 짓는다.

**모르는 것.** 레벨이 닫힌 동안 메시를 다시 임포트하거나 prefab을 고치면 저장본은 낡지만 알 수 없다. 지문은 설정만 덮는다. UE도 같다. 형상까지 덮는 해시는 열 때마다 모든 형상을 읽어야 해서 이번에 하지 않는다.

## 15.5 편집을 따라가기(NV15b)

`TickInEditor()`를 참으로 한다. 편집 World에서 `OnTick`은 맵 설정 읽기, 자동 갱신, 요청한 짓기를 하고, 비동기 경로를 부른 코드가 있으면 그 결과도 전한다. crowd는 편집 World에 없다. 레벨을 편입하지 않는 미리보기 World는 지은 navmesh가 없어 바로 돌아간다.

**한가할 때 쉰다.** `WantsEditorFrame()`은 할 수 있는 일이 남았을 때만 참이다. 남은 일(15.3절의 판정)이 있고 자동 갱신이 켜졌거나 요청한 짓기가 도는 중이거나, 거둘 작업이 있거나, 여는 일이 남았을 때다. 자동 갱신을 껐으면 바뀐 것이 남아도 거짓이다. Tryout으로 멈춘 동안에는 거둘 작업이 있을 때만 참이다. 다 지으면 화면을 한 번 다시 그리게 한다.

**끄는 동안.** UE처럼 끄는 동안에도 다시 짓는다. 매 프레임의 바뀜은 좌표마다 하나로 합쳐진다. 이미 대기 중인 좌표는 다시 넣지 않고, 도는 중인 좌표는 끝난 뒤 한 번 더 짓는다. 그래서 끄는 시간이 길어도 대기열은 좌표 수를 넘지 않는다.

| 한도 | Rocks | UE |
| --- | --- | --- |
| 도는 작업 | min(worker 수, `maxTileJobs`) | min(worker 수 × 2, `MaxSimultaneousTileGenerationJobsCount`) |
| 한 프레임에 게임 스레드가 형상을 모으는 시간 | 새 설정 `editorTileCollectMilliseconds`(기본 4). 적어도 하나는 낸다 | 없음 |
| 경계 바뀜 | 32 tile까지 그 자리만, 넘으면 0.5초 뒤 전체(지금과 같다) | 바뀐 영역 |

시간 한도는 편집 World에만 있다. 한도는 언제 짓는지만 바꾸고 무엇을 짓는지는 바꾸지 않는다. tile 하나의 수집보다 잘게 끊지는 못한다.

**전체 짓기도 나눠 한다.** 지금은 네 길(메모리 부족과 수집 오류의 `RequestFullRebuild`, 0.5초 뒤의 경계 바뀜, 맵 설정과 agent 바뀜, 실패 뒤 다시 하기)이 모두 다음 갱신의 막는 `Rebuild()`로 모인다. 편집 World에서는 이 길을 모두 "모든 좌표를 다시" 표시 하나로 모은다. 표시는 메모리를 잡지 않고, 자동 갱신을 껐거나 멈춘 것을 따른다. 요청한 짓기도 같은 표시로 시작한다.

1. 준비: 수집 Warning을 비우고, 모든 link를 다시 비추고, 색인을 다시 채운다. `Rebuild()`와 같은 일이다. 형상을 기다리는 컴포넌트가 있으면 모두 온 뒤 시작한다.
2. 처음부터 지을 때의 원점, 높이, tile 자리를 셈해 지금 navmesh와 견준다.
   - 같으면 모든 좌표를 대기열에 넣는다. 새 tile이 하나씩 바뀐다. 모든 좌표에는 지금 navmesh가 가진 tile의 좌표도 든다. 줄어든 경계 밖에 남은 tile을 지우기 위해서다.
   - 다르면 빈 navmesh를 **옆에** 두고 거기에 짓는다. 다 되면 바꾼다. 그동안 화면, 질의, 저장은 지금 navmesh를 쓴다. 짓는 중의 편집은 새 navmesh의 좌표로 들어간다.
3. 마무리: smart link를 칠하고 버린 link를 알린다.

입력 오류(경계가 너무 높은 등)로 짓지 못한 agent가 있으면 그 agent는 앞의 navmesh를 쓰고, 전체 짓기가 온전히 끝날 때까지 `incomplete`로 낡았다고 알린다. 저절로 되풀이하지는 않는다.

그래서 Build Paths의 결과는 편집한 순서와 상관없이 `Rebuild()`와 byte가 같다.

**취소와 멈춤.** 둘 다 도는 작업이 끝난 결과는 넣는다. `DiscardTileJobs`는 대기 좌표까지 비우므로 쓰지 않는다.

- 취소: 요청한 짓기가 넣은 좌표를 대기열에서 빼고 `Cancelled`를 세운다. 편집이 넣은 좌표는 남긴다. 옆에 짓던 navmesh는 버린다. 색인에 모였지만 아직 좌표로 바꾸지 않은 편집은 짓기를 시작할 때 먼저 좌표로 바꾸므로 함께 남는다. 화면은 앞의 navmesh 그대로다. 그사이의 편집은 거기에 담기지 않았지만 `Cancelled`가 그것을 알린다. `NeverBuilt`나 `Unusable`인 레벨의 짓기를 취소하면 요청하기 전처럼 편집을 따라가지 않는다. 형상을 기다리느라 아직 시작하지 못한 때도 같다.
- 멈춤: 새로 내지 않고 대기열을 둔다. 풀면 이어 짓는다.

**자동 갱신 설정.** 사용자 설정 `NavigationBuildUserSettings::updateAutomatically`(기본 켬)다. `LightingBuildUserSettings`와 같은 자리에 둔다(NV15c). 끄면 바뀐 좌표를 적기만 하고 짓지 않는다. 다시 켜면 적어 둔 좌표만 짓는다. UE는 전부 다시 짓지만, 적어 둔 것이 있으므로 그럴 필요가 없다.

**실행 취소.** navmesh는 기록에 넣지 않는다. 취소와 다시 실행은 컴포넌트 통지로 오고, 그 자리의 tile을 다시 짓는다. 입력이 같으면 tile의 byte도 같다. Build Paths는 UE와 달리 실행 취소 기록을 비우지 않는다.

**Tryout.** Tryout 세션이 있는 동안 셸이 `SetBuildPaused(true)`를 부른다. 시작 요청만 걸려 기다리는 동안에는 멈추지 않는다. 시작하면서 부르는 `FinishBuild`가 남은 tile을 지어야 하기 때문이다(15.6절). 편집 World의 바뀜은 계속 적고, 끝나면 이어 짓는다. Tryout World는 자기 navmesh를 따로 가지므로 서로 닿지 않는다.

**레벨 인스턴스와 셀.** 저장 데이터는 주 Level의 것만 되살린다. 옆에 올라온 레벨의 경계와 형상은 평소의 바뀜이다. 스트리밍 셀은 저장한 것을 쿠킹과 Tryout이 나누고(8장) 편집 World에서는 레벨 하나라 따로 할 일이 없다.

## 15.6 저장과 dirty(NV15b)

낡은 줄 아는 navmesh를 말없이 저장하지 않는다.

**저장할 때.** 기다리기는 내보내기 바로 앞(`StageLevelNavigation`)에서 한다. 저장 hook이 지형 병합처럼 형상을 바꾸고, 모두 저장과 명령도 이 길을 지나기 때문이다. `FinishBuild(1000)`은 먼저 모인 통지를 모두 좌표로 바꾸고, 비동기 경로 질의를 멈춘 뒤 짓는다. 상자 하나를 옮기고 바로 저장하는 흔한 경우가 여기서 끝난다. 자동 갱신이 꺼졌거나 멈췄으면 기다리지 않는다. 자동 저장과 사본 저장도 기다리지 않는다.

| 그때의 상태 | 담는 데이터 | 낡음 표시 |
| --- | --- | --- |
| 낡지 않음 | 지금 navmesh | 거짓 |
| `Pending`, `StoredOutdated`, `Cancelled`, `incomplete`, 창이 닫힌 뒤의 `WaitingForGeometry` | 지금 navmesh | 참 |
| 옆에 새로 짓는 중 | 지금 navmesh | 참 |
| 여는 창 안 | 옛 byte | 옛 표시. 그사이 바뀐 것이 있으면 참 |
| `NeverBuilt`, `Unusable`, 맵 설정이 바뀌어 지문이 맞지 않음 | 옛 byte | 참 |
| navigation system이 없거나 내보내기 실패 | 옛 byte | 옛 표시. 남은 일이나 전체 짓기가 필요한 표시가 있으면 참 |
| navigation이 꺼진 맵 | 비움(지금과 같다) | 거짓 |

- 여는 창 안에서 내보내면 안 된다. 뺀 Actor의 좌표를 아직 오지 않은 형상으로 다시 지어 멀쩡한 저장본에 구멍을 낸다. 그래서 `ExportLevelData`는 창 안에서 `NotReady`다.
- 창이 닫힐 때 link 표를 채우지 못했으면(여는 동안의 편집 때문에 전체를 다시 지어야 하는 때) 전체 짓기가 표를 채운다. 그 앞에 Actor를 빼고 저장하면 `NotReady`다. 뺀 자리를 link 없이 다시 지은 tile을 저장하지 않는다.
- 옆에 새로 짓는 중에는 navmesh를 통째로 바꿀 것이므로 남은 tile을 경계 안의 모든 tile로 센다.
- 편집 World에 경계 volume이 하나도 없으면 빈 데이터를 성공으로 낸다. 저장은 옛 데이터를 지운다. `NotReady`로 두면 volume을 모두 지운 레벨에 옛 navmesh가 남아 게임이 그것을 붙인다. 지은 적이 없거나 다시 짓기를 기다리는 중이어도 같다.
- `ExportLevelData`는 지금 맵 설정이 바뀌었으면 그 자리에서 전체를 막고 짓는다(12.5절). 편집 World에서는 이 갈래를 없앤다. 시간 한도도, 자동 저장이 기다리지 않는 것도 지킬 수 없기 때문이다.
- 앞의 맵 설정으로 지은 navmesh도 `StoredOutdated`로 본다. 새 설정의 전체 짓기가 끝나면 풀린다.
- 표시가 참이면 까닭과 남은 tile 수를 Warning으로 적는다. 화면에는 15.7절의 알림이 떠 있다.

표시는 `LevelAsset::navigationOutdated`다. EditorOnly 필드이고 navigation 데이터의 형식에 넣지 않는다. 데이터를 풀지 않고 읽을 수 있고, NV14의 판 3과 얽히지 않는다. navigation 필드는 지금 내보낸 때에만 쓰므로, 이 필드는 그것과 따로 늘 쓴다. 자동 저장 사본이 메모리의 값을 바꾸지 않게 `LevelCopyFields`의 되돌리기에도 넣는다. 쿠킹은 이 값이 참인 레벨마다 Warning을 낸다. 필드가 없는 옛 패키지는 거짓이다.

**다시 열 때.** 참이면 `StoredOutdated`다. 저장한 navmesh를 되살리고 알림을 띄운다. 저절로 짓지는 않는다.

**레벨이 dirty가 되는 때.**

| 일 | dirty |
| --- | --- |
| 레벨을 열고 저장본을 되살림, 뺀 Actor의 자리를 다시 지음 | 아니다 |
| 편집을 따라 tile을 다시 지음 | 아니다. 편집이 이미 dirty로 두었다 |
| 창이 닫힌 뒤 온 컴포넌트로 다시 지음 | 아니다 |
| Build Paths가 끝남 | 그렇다(UE와 같다) |
| 이 세션에서 표시를 참으로 저장했는데 그 뒤 낡지 않게 됨 | 그렇다. 한 번이다. 저장본이 화면과 다르다 |

막 놓은 메시가 오기 전에 저장한 경우가 마지막 줄이다. 기다리는 컴포넌트가 있어 참으로 저장되고, 메시가 와서 다 지어지면 dirty가 된다.

dirty를 두는 것은 셸의 일이다(NV15c). `EditorLevelSession::NoteNavigationRebuilt`가 기록 밖 변경으로 둔다(`TransactionHistory::MarkPackages`, `NoteUnrecorded`). 끄는 중처럼 기록이 바쁘거나 Tryout이 돌면 풀린 뒤에 둔다. 저장이 무엇을 담았는지는 `LevelSaveResult::navigation`(그대로 둠, 낡음, 맞음)이 알리고 레벨 세션이 기억한다. 짓는 동안의 저장이 남은 것을 마저 지어 담았으면(맞음) 저장본이 화면과 같으므로 dirty로 두지 않는다. 그래야 실행 취소로 저장한 때까지 돌아가도 dirty가 풀리지 않는다.

**명령.** 레벨을 고쳐 저장하는 다른 명령은 에셋을 기다리지 않는다. 창 안의 저장이라 옛 byte를 옮기고, 바뀐 것이 있으면 참이 된다. `build-navigation`(NV14e)은 창이 닫힐 때까지 기다리고 시간 한도 없이 짓는다.

**Tryout 시작.** 스트리밍하는 레벨은 편집 World의 navmesh를 받는다(`ReadTryoutNavigation`). 저장과 같이 `FinishBuild`를 부르고, 남으면 지금처럼 남은 수를 로그에 적는다. 창 안이면 `NotReady`라 저장본을 받는다. 스트리밍하지 않는 레벨은 데이터를 받지 않고 시작할 때 형상으로 짓는다. 이것은 지금과 같다.

## 15.7 메뉴와 화면(NV15c)

Build Lighting의 선례를 따른다. 파일은 `EditorFramework/Private/Shell/ShellNavigationMenu`와 `ShellNavigationBuild`이고, 토큰, `canExecute`, 까닭을 적는 툴팁, 취소 항목의 꼴이 같다.

- **자리.** Build 메뉴의 Navigation 구역이다. Lighting 다음이고, 앞으로 Reflections·Visibility·Geometry 구역이 생기면 그 다음이다.
- **항목.** `Build Paths`, `Cancel Navigation Build`, 체크 항목 `Update Navigation Automatically`. UE는 마지막 것을 설정 창에 둔다. Strata의 설정 창에도 같은 값이 보이고, 메뉴의 것은 그 지름길이다. 설정은 `EditorBackend/Navigation/NavigationBuildUserSettings`이고, 셸이 편집 World를 갱신하기 바로 앞에서 World에 넘긴다.
- **할 수 없는 까닭.** 레벨 없음, 읽기 전용 레벨, 이미 짓는 중, Tryout 중, navigation이 꺼진 맵.
- **Build All.** 아직 없다. 생기면 UE처럼 넣는다.
- **진행.** 요청한 짓기는 바로, 자동 갱신은 0.1초를 넘으면 진행 작업 "Building Navigation (N)"을 시작한다. 자동 갱신의 것은 멎고 1초 뒤에 끝낸다(두 값은 UE와 같다). 상태 표시줄은 모든 백그라운드 작업을 3초 뒤부터 보이므로 짧은 짓기는 보이지 않는다.
- **취소.** 요청한 짓기만 취소할 수 있다. 메뉴의 취소와 상태 표시줄의 취소가 같다. 취소를 누른 프레임에 짓기가 끝났으면 끝난 것으로 본다. 자동 갱신은 취소할 수 없다. UE의 취소는 남은 바뀜을 버리지만 우리는 적어 두므로 곧 다시 시작한다. 멈추려면 자동 갱신을 끈다.
- **끝났을 때.** 요청한 짓기만 5초짜리 알림을 낸다. "Navigation building completed.", "failed.", "cancelled." 가운데 하나다. 진행 작업이 있으면 실패는 진행 표시가 알리므로 따로 내지 않는다. 짓는 동안 맵의 navigation을 끄면 취소로 본다.
- **낡음 알림.** 레벨 viewport 왼쪽 위에 "NAVMESH NEEDS TO BE REBUILT"를 보인다. "LIGHTING NEEDS TO BE REBUILT"의 아랫줄이다. 전체를 다시 지어야 풀리는 상태이거나, 자동 갱신을 끈 채 `Pending`이면 띄운다. `WaitingForGeometry`만 있으면 자동 갱신을 껐어도 띄우지 않는다. 형상이 온 뒤에야 바뀐 자리가 생긴다. 요청한 짓기나 Tryout이 도는 동안에는 숨긴다. 사용자 설정 `showUnbuiltMessage`로 끌 수 있다.
- **레벨을 닫을 때.** 짓는 중이어도 막지 않는다. 조명 굽기와 달리 결과가 World 안에만 있고, 남는 worker 프로세스도 없다.

`ShellNavigationState`(`PanelContext`)가 viewport에 낡았는지를 준다. `ShellLightingState`와 같은 꼴이다.

## 15.8 단계와 시험

| 단계 | 내용 |
| --- | --- |
| NV15-0 | 증상 확인(15.1절) |
| NV15a | `NavigationSystem` 함수, 저장본 되살리기, 형상을 기다리는 컴포넌트와 여는 창, 뺀 Actor, 창 안의 내보내기. 큰 레벨(tile 1만 개)의 열기 시간을 잰다 |
| NV15b | 편집 프레임 갱신, 나눠 짓는 전체 짓기, 취소와 멈춤, 저장, `navigationOutdated`(안정 ID 등록), 쿠킹 Warning |
| NV15c | 메뉴, 진행, 알림, 사용자 설정, 레벨의 dirty, Strata self-test와 화면 확인 |

a만 들어가면 편집을 따라가지 않는 navmesh를 새것으로 저장하게 된다. **a와 b는 한 묶음으로 올린다.**

시험은 형상이 오는 때를 시험이 정한다. 시간이나 worker 속도에 기대지 않는다.

- a 열기: 되살린 tile의 byte가 저장본과 같다. link와 smart link가 있는 레벨도 열고 형상이 다 온 뒤 다시 지은 tile이 0이고 패키지가 dirty가 아니다. agent 하나의 지문이 다르면 되살리지 않는다. 경계 상자의 순서만 다르면 낡지 않았다.
- a 창: 형상이 오기 전에 컴포넌트를 옮기고 지우고 바꾼 세 경우의 결과가 `Rebuild()`와 같다. 형상이 이미 온 것과 충돌이 없는 것을 옮기면 전체를 짓지 않는다. 읽기에 실패한 메시가 창을 옳게 닫는다. 읽는 중인 정적 메시를 바꾸면 앞 메시를 버린다는 통지가 먼저 온다. 형상이 온 그 프레임에 끄고, 비우고, 바꾼 뒤 옮기고, 인스턴스를 더한 것과 창 안에서 옮기고 끄고 지운 link의 결과도 `Rebuild()`와 같다. 경계 volume을 모두 지우고 저장하면 데이터가 빈다. 창 안의 저장과 Tryout이 저장본의 byte를 쓴다.
- a 뺀 Actor: 레이어를 지우고 저장하면 그 Actor가 navmesh에 든다.
- b 갱신: 경계 volume을 놓으면 지어진다. 끄는 프레임이 이어져도 대기열에 좌표가 한 번만 든다. 끈 채 고친 뒤 켜면 그 좌표만 짓는다. 15.3절의 기다리는 목록마다 `WantsEditorFrame`이 참이었다가 거짓이 된다. 끈 채 남은 것이 있으면 거짓이다. 멈춘 동안 tile을 내지 않고, 풀면 이어 짓는다.
- b 전체 짓기: 결과가 `Rebuild()`와 byte가 같다(원점이 그대로인 때, 바뀐 때, link의 바닥이 내려간 때). 두 경우 모두 취소하면 앞 navmesh가 남고 `Cancelled`다. 옆에 짓는 중의 저장은 앞 navmesh를 담고 참이다. 시작을 기다리는 첫 짓기를 취소하면 요청하기 전으로 돌아간다. 짓기를 시작하기 바로 앞의 편집은 취소해도 남는다. 자동 갱신을 끄고 옮긴 경계와, 옮긴 경계의 짓기를 취소한 뒤의 전체 짓기에 옛 tile이 남지 않는다. 입력 오류로 끝난 짓기는 낡았다고 알린다. 할당 실패는 `NavigationAllocator`에 실패를 넣을 수 없어 시험하지 못한다. 그래서 메모리가 모자랄 때 `FinishBuild`가 멈추는 것도 시험이 없다.
- b 저장: link 표를 채우기 전에 Actor를 빼고 저장하면 `NotReady`다. 15.6절 첫 표의 줄마다 데이터와 표시를 본다. 상자를 옮긴 그 프레임의 저장, 메시가 오기 전의 저장과 그 뒤의 dirty, 낡은 레벨을 열어 일부만 고친 저장(여전히 참), 자동 저장 뒤 메모리의 값, 실행 취소 뒤의 tile byte.
- c: 시험은 편집 World에 상태를 정할 수 있는 navigation system을 달아 셸만 본다. 메뉴의 항목과 까닭마다의 툴팁, 진행과 취소, 알림이 뜨고 사라지는 조건, Build Paths 뒤의 dirty, 실행 취소로 풀리지 않음. 짓는 동안의 저장, 두 알림의 자리도 본다. Strata self-test(`RunNavigationSelfTest`)는 진짜 navigation으로 저절로 짓기, 자동 갱신을 끄고 바닥을 옮긴 뒤의 알림, Build Paths, 저장하고 다시 열기를 본다. Strata를 띄워 volume 놓기, 상자 끌기, 저장, 다시 열기, Tryout 다녀오기를 화면으로 확인한다.
- 게임과 전용 서버 구성(`ROCKS_WITH_EDITOR_DATA=0`)에서 빌드된다.

시험 저장소의 레벨 여섯에는 navigation 데이터가 없다. 새 필드의 기본값이 거짓이라 다시 저장하지 않는다.

## 15.9 결정

| 번호 | 결정 | 까닭 |
| --- | --- | --- |
| ND121 | 에디터는 `NavigationSystem`의 가상 함수만 부른다. 함수는 편집기 구성에만 있다 | 셸이 Navigation에 의존하지 않고, 게임 빌드에 편집기 코드가 없다 |
| ND122 | 편집 World는 저장본을 쌓지 않고 되살린다 | 되살린 뒤에는 이 세션에서 지은 것과 같아 갈래가 없다. ND19를 바꾼다 |
| ND123 | 열 때 온 형상은 tile을 다시 짓게 하지 않는다. 기다리는 컴포넌트가 바뀌면 모두 다시 짓는다. 기다림은 컴포넌트가 스스로 말한다 | 여는 비용이 없고, 옛 자리를 모르는 채 틀린 tile을 남기지 않는다. 에셋 로더의 대기 수는 형상과 상관없는 것까지 센다 |
| ND124 | 낡은 저장본은 `LevelAsset::navigationOutdated`로 적고, 전체 짓기가 끝나야 푼다 | 다시 열거나 쿠킹할 때도 알 수 있다. 일부만 새로 지은 것을 새것으로 적지 않는다 |
| ND125 | 낡은 레벨을 열어도 저절로 짓지 않는다 | 여는 시간이 레벨 크기에 끌려가지 않는다. UE와 같다 |
| ND126 | 저장은 정한 시간까지만 기다린다 | 흔한 경우는 다 지어 저장하고, 큰 짓기가 저장을 붙잡지 않는다 |
| ND127 | 편집 World의 전체 짓기는 모두 좌표 대기열로 한다. 원점이 바뀌면 옆에 짓고 바꾼다 | 편집기가 멈추지 않는다. 취소하거나 짓는 중에 저장해도 앞 navmesh를 잃지 않는다. 대신 그동안 navmesh 둘의 메모리를 쓴다 |
| ND128 | 자동 갱신을 꺼도 바뀐 좌표를 적는다 | 다시 켤 때 전부 짓지 않는다 |
| ND129 | 편집 World의 navmesh는 늘 World의 모든 형상으로 지은 것이다. 뺀 Actor의 자리는 열 때 다시 짓는다 | 레이어를 바꿔도 저장할 navmesh가 맞다 |
| ND130 | 여는 창에서는 저장본을 쓴다 | 덜 온 형상으로 저장본을 망치지 않는다 |

## 15.10 UE와 다른 점(14.10절에서 이어짐)

- 106. 낡은 navmesh를 저장하면 그 사실을 레벨에 적고, 다시 열 때와 쿠킹할 때 알린다. UE는 연 채로 있을 때만 안다.
- 107. 저장이 대기 tile을 1초까지 기다린다. UE는 기다리지 않는다.
- 108. 자동 갱신을 다시 켜면 바뀐 좌표만 짓는다. UE는 전부 다시 짓는다.
- 109. Build Paths가 편집기를 막지 않고 실행 취소 기록도 비우지 않는다. UE는 다 지을 때까지 막고 기록을 비운다.
- 110. 알림 "NAVMESH NEEDS TO BE REBUILT"가 자동 갱신이 켜졌어도 저장본이 낡았거나 쓸 수 없으면 뜬다. 스트리밍하는 레벨에서도 뜬다.
- 111. `Update Navigation Automatically`가 Build 메뉴에도 있다.
- 112. 자동 갱신의 진행 작업은 취소할 수 없다. UE는 취소하면 남은 바뀜을 버린다.

차이 30은 없어진다.

## 15.11 교차 검증

| 회차 | 지적 | 처리 |
| --- | --- | --- |
| 1 | 29건(높음 7, 중간 11, 중간~낮음 3, 낮음 8) | 28건을 반영했다. 크게 바뀐 것은 남은 일의 판정(15.3절), 형상을 기다리는 컴포넌트와 뺀 Actor(15.4절), 전체 짓기와 취소(15.5절), 저장할 때의 표(15.6절)다. 닫힌 동안 바뀐 에셋을 해시로 알아내자는 것은 한계로 적었다(15.4절 끝) |
| NV15a 구현 | 6건(높음 3, 중간 2, 낮음 1) | 도착한 프레임의 편집이 도착으로 묻히던 것(도착을 낸 쪽이 밝힘), 창 안에서 끈 link, 경계 volume을 모두 지운 저장, 시험 상자의 높이를 고쳤다. 뺀 Actor의 다시 짓기가 남은 tile로 세어지는 것은 b에서 고친다. 스킨 메시와 지형은 고칠 것이 없었다 |
