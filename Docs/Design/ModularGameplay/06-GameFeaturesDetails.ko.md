# 모듈식 게임플레이 — 6. Game Feature 구현 세부(MG6)

[목차](README.ko.md)

5장이 정한 동작을 코드로 만드는 규칙이다. 5장과 어긋나면 이 장이 맞다.

| 소단계 | 내용 | 절 |
|---|---|---|
| MG6a | 실행 중 플러그인 목록 `ProjectPluginSet`, 호스트 연결 | 6.1 |
| MG6b | `GameFeatureData`·`GameFeatureAction`, 하위 객체의 bundle, 쿠킹 규칙 | 6.2, 6.3 |
| MG6c | 상태 기계 `GameFeatureSubsystem`, 의존, 끄기 붙잡기, 정책, 진단 | 6.4–6.6 |
| MG6d | GameInstance 연결, 컴포넌트 action, 스크립트, 쿠킹부터 끄기까지의 전체 시험 | 6.7–6.9 |

## 6.1 플러그인 목록(MG6a)

게임은 어느 플러그인이 켜져 있고 어느 것이 기능인지 실행 중에 알아야 한다. 지금은 호스트가 `GameStartSources::pluginDirectories`에 빈 목록을 넘겨서 플러그인의 태그 폴더와 액션 이름 폴더도 읽지 않는다. 둘을 한 번에 고친다.

- `Projects` 모듈에 `ProjectPluginSet`을 둔다. MG5가 `AssetDatabase` 안에 만든 같은 이름의 private 클래스를 옮기고 넓힌 것이다. `AssetDatabase`는 이것을 쓴다.
- `Load(projectDirectory, engineDirectory)`가 기술자와 카탈로그를 읽고, `Resolve(context)`가 켜진 플러그인을 의존 순서로 정한다. 항목은 플러그인 기술자(이름, 폴더, 기능 여부, 시작 상태, 직접 적은 의존)와 소유자다. `Load`는 객체마다 한 번이다. 다시 읽으려면 새 객체를 만든다.
- `projectDirectory`는 기술자가 있는 바로 그 폴더다. 위로 올라가며 찾지 않는다. 프로젝트가 아닌 폴더를 넘기면 위쪽의 다른 프로젝트를 조용히 여는 대신 `NotFound`다.
- 게임은 자기 타깃 종류(Game·Client·Server)·플랫폼·구성으로 해석한다(`MakePluginContext`). 규칙은 빌드와 같다. Tryout과 도구는 Editor 타깃의 호스트 도구 규칙으로 해석한다(`MakeToolPluginContext`, MG5의 마운트와 같다).
- 실행 중에는 타깃 규칙(`TargetRules.Plugins`)이 보이지 않는다. 그래서 타깃 규칙으로만 켜거나 끈 프로젝트 플러그인이 게임 기능이거나 `Content`·`Config` 폴더를 가지면 빌드가 멈춘다. 문장은 프로젝트 기술자에 적으라고 알린다. 코드 모듈만 있는 플러그인은 지금처럼 타깃 규칙으로 켤 수 있다.
- 목록의 정본은 기술자 파일이다. 실행 파일 manifest의 `plugins`는 쓰지 않는다. 모듈이 있는 플러그인만 싣고, Monolithic에는 없기 때문이다(5.1절을 이것으로 고친다). UE도 배포본에 `.uproject`와 `.uplugin`을 싣는다. 패키징 도구가 생기면 기술자 파일을 함께 복사한다.
- 프로젝트가 없는 실행(엔진 샘플)은 빈 목록이다. 프로젝트가 있는데 읽기나 해석이 실패하면 시작 오류다. 플러그인 없이 조용히 돌지 않는다.
- 호스트(`DedicatedServer`, Strata 셸)는 목록을 `HostServices`에 올리고, 같은 목록으로 태그 폴더(`Config/Tags`)와 `pluginDirectories`를 채운다. 기능 플러그인의 태그와 액션 이름도 처음부터 넣는다. 두 사전은 시작 때 한 번 만들고 다시 만들지 않기 때문이다. 기능의 설정 층은 여기서 넣지 않는다(5.8절).
- 셸은 목록을 프로젝트를 연 뒤 한 번 만들어 셸이 끝날 때까지 쓴다. 콘텐츠 마운트와 셸 태그 사전도 그때 한 번 정해지므로 셋이 같은 플러그인을 본다. 기술자를 고치면 에디터를 다시 띄운다.
- 셸의 태그 사전, Sparks 리터럴 사전, 편집 World의 Sparks, Sparks 쿠킹은 `CollectSparksConfigDirectories` 하나로 `Config` 폴더를 모은다. 여기에 목록을 넘겨 켜진 플러그인의 `Config`를 엔진과 프로젝트 뒤에 의존 순서로 더한다. 쿠킹도 도구 문맥으로 해석한다. 셸이 그 문맥의 사전으로 Sparks를 검사하기 때문이다.

## 6.2 데이터와 action 타입(MG6b)

```cpp
ROCKS_CLASS()
class ROCKS_GAMEFEATURES_API GameFeatureData final : public Asset {
    ROCKS_PROPERTY(Edit) ObjectRefArray<GameFeatureAction> actions;
    // 켜기 전에 메모리에 올릴 에셋이다. 앞의 것은 양쪽, 뒤의 둘은 한쪽만이다.
    ROCKS_PROPERTY(Edit, AssetBundles = "Client,Server") Array<SoftObjectRef<Asset>> preload;
    ROCKS_PROPERTY(Edit, AssetBundles = "Client") Array<SoftObjectRef<Asset>> clientPreload;
    ROCKS_PROPERTY(Edit, AssetBundles = "Server") Array<SoftObjectRef<Asset>> serverPreload;
};

ROCKS_CLASS(Abstract)
class ROCKS_GAMEFEATURES_API GameFeatureAction : public Object {
public:
    virtual Result<UniquePtr<GameFeatureActionRun>>
    CreateRun(const GameFeatureActionInit& init) const noexcept = 0;

    // 편집 데이터가 맞는지 본다. 틀리면 problem에 이유를 쓰고 InvalidArgument다.
    virtual Result<void> Validate(ObjectRegistry& registry,
                                  StringBuilderBase& problem) const noexcept;
};

class ROCKS_GAMEFEATURES_API GameFeatureActionRun {
public:
    virtual Result<void> OnRegistering() noexcept;
    virtual void OnUnregistering() noexcept;
    virtual Result<void> OnLoading() noexcept;
    virtual void OnUnloading() noexcept;
    virtual Result<void> OnActivating(GameFeatureActivation&) noexcept;
    virtual void OnDeactivating(GameFeatureDeactivation&) noexcept;
    virtual Result<void> OnInstanceAdded(GameFeatureInstance&) noexcept;
    virtual void OnInstanceNetModeChanged(GameFeatureInstance&) noexcept;
    virtual void OnInstanceRemoved(GameFeatureInstance&) noexcept;
};
```

- `GameFeatureAction`은 에셋 안의 읽기 전용 편집 데이터다. `Registered`로 들어갈 때 action마다 `CreateRun`을 한 번 부르고, 뒤의 hook은 모두 그 실행 객체가 받는다. `init`은 기능 이름, allocator, `Engine`을 준다. `CreateRun`은 필요한 값을 복사한다. 에셋 객체는 그 호출 동안만 빌리기 때문이다.
- 5.5절의 `GameFeatureActionState`는 `GameFeatureActionRun`으로 부른다. "상태"가 기능의 상태와 헷갈리기 때문이다.
- 들어가는 hook은 모두 `Result`를 돌려준다. UE는 `void`라 실패한 action이 있어도 기능이 켜진다.
- `actions`의 null 항목은 쿠킹과 등록에서 오류다. 플러그인이 꺼져 클래스를 찾지 못한 action이 조용히 빠지는 것을 막는다.
- 검사 함수는 `ValidateGameFeatureData` 하나다. null 항목, 쿠킹이 빼는 클래스(EditorOnly·Transient·Deprecated)의 action, action마다의 `Validate`를 차례로 본다. 첫 문제에서 멈추고 `action 2 (GameFeatureActionAddComponents): …`처럼 순번과 타입을 적는다. 등록(6.4절)과 쿠킹(6.3절)이 같은 함수를 부른다. `registry`는 이 action이 든 Registry다. 클래스나 이름을 찾아봐야 아는 문제를 볼 때 쓴다.
- 필드 지정자 `Required`는 쓰지 않는다. 편집하는 중간 상태의 저장까지 막기 때문이다. UE도 저장은 두고 데이터 검사에서 알린다.

**하위 객체의 bundle.** `CollectAssetBundleTags`는 대표 에셋만 봤다. 저장이 패키지의 모든 객체를 하나씩 보도록 넓힌다(`CollectPackageBundleTags`). 보는 객체는 쿠킹 패키지에 남는 것이다. Transient·Deprecated·EditorOnly 클래스와 실행 중에 만든 객체는 그 아래까지 뺀다. 그러면 action은 필드에 `AssetBundles = "Client"`만 적으면 되고, 5.5절의 `CollectBundleAssets` hook은 필요 없다. 객체마다 목록의 교집합을 새로 시작한다. 하위 객체를 담은 필드의 목록은 안쪽을 제한하지 않는다.

Sparks 클래스는 에셋이 아니라 프로그램에 들어 있으므로 컴포넌트 클래스는 bundle에 넣지 않는다(5.6절을 이것으로 고친다).

## 6.3 쿠킹(MG6b)

- 게임 기능 마운트마다 `/<기능>/<기능>` 에셋이 뿌리이고 PrimaryAsset이다. 쿠킹 설정에 적지 않아도 된다.
- 전체 쿠킹에서 그 에셋이 없으면 `MissingDependency` 오류다. 문장은 `Game feature mount /Fishing has no data asset /Fishing/Fishing`이다. `neverCook`이나 EditorOnly 클래스로 빠지면 `NeverCookReferenced` 오류다. 대상에서 꺼진 플러그인은 보지 않는다.
- 부분 쿠킹과 에디터의 에셋 준비는 PrimaryAsset 표시만 한다. 데이터 에셋을 뿌리로 넣거나 없다고 멈추지 않는다. 레벨 하나를 쿠킹하는 데 모든 기능의 콘텐츠를 끌어오지 않게 하려는 것이다.
- `Content` 폴더가 없는 기능은 마운트도 없어서 대상 계산이 알 수 없다. 쿠킹이 대상의 플러그인을 해석할 때(`ProjectCookPluginMounts`) 오류로 알린다.
- 이 규칙은 `AssetCooker`에 있고 타입은 보지 않는다. 엔진 모듈의 클래스를 쿠커가 알 필요가 없게 하려는 것이다. 타입이 다르면 등록할 때 `TypeMismatch`다.
- `GameFeatureData`의 쿠킹 처리기는 Developer 모듈 `GameFeaturesCook`에 있다. `ValidateGameFeatureData`가 문제를 찾으면 이유를 Error로 남기고 진단 `InvalidGameFeatureData`로 실패한다. 문제가 없으면 기본 쓰기다. 언어별 판은 받지 않는다. 기능은 원본 경로로 데이터를 찾기 때문이다. `asset-cook`과 `asset-new`가 이 타입을 알도록 `GameFeatures`를 에셋 타입 모듈 목록(`AssetTypeModules`)에 넣는다([Abilities](../Abilities/03-EffectAsset.ko.md) 3.6절).
- `AssetManager::HasBundle(asset, name)`을 더한다. 빈 bundle은 매니페스트에 없고 `LoadPrimaryAsset`은 없는 이름을 거부하므로, 있는 것만 골라 부른다.

## 6.4 상태 기계(MG6c)

기능마다 갖는 것: 지금 상태, 바라는 상태(`wanted` — 사용자나 시작 상태가 정한다), 가는 중인 단계 하나, 마지막 오류, 답을 기다리는 `done` 하나.

**목표.** 기능 F의 목표 = max(`wanted`(F), F에 기대는 G마다 max(목표(G), 상태(G))). 기대는 쪽이 아직 내려가지 않았으면 그 상태를 지켜야 하므로 G의 지금 상태도 넣는다. 의존은 순환이 없고 목록이 의존 순서라 뒤에서 앞으로 한 번 훑으면 된다.

**한 걸음.** 목표가 위면 한 단계 올라가고 아래면 한 단계 내려간다.

- 오르기는 기대는 기능이 모두 그 단계에 있을 때만 시작한다. 내려가기는 나에게 기대는 기능이 모두 그 아래에 있을 때만 시작한다.
- 걸음은 `OnFrameBegin`에서 간다. 오르기는 의존 순서, 내려가기는 역순으로 훑고, 더 갈 것이 없을 때까지 되풀이한다. 한 기능은 한 프레임에 6걸음까지다(끝에서 끝까지 갔다 오는 거리). hook이 목표를 서로 뒤집어도 프레임이 멈추지 않는다.
- 에셋을 기다리는 걸음은 다음 프레임에 이어 본다. 기다리는 동안 목표가 아래로 바뀌면 요청을 취소하고 앞 상태에 남는다.
- hook 안의 `SetTargetState`는 목표만 바꾼다. 지금 도는 걸음이 끝난 뒤에 본다.

**실패.** 걸음이 실패하면 그 걸음에서 성공한 hook을 역순으로 되돌리고 앞 상태에 남는다. 켜기를 되돌리는 `OnDeactivating`도 끄기를 붙잡을 수 있다. 그때는 token이 풀릴 때까지 다음 걸음을 시작하지 않는다.

- F의 `wanted`가 지금 상태보다 높으면 지금 상태로 낮추고, 이유를 Error 로그와 `LastError`에 남긴다. 다음에 성공한 요청을 받으면 `LastError`를 비운다.
- F에 기대는 기능(건너 기대는 것 포함) 가운데 F가 머문 상태보다 높은 것을 바라는 기능도 `DependencyFailed`로 실패한다. `wanted`를 F가 머문 상태로 낮추고 이유에 F의 이름을 적는다. 기대는 기능이 어디까지 갔는지에 결과가 좌우되지 않게 하려고 자기 상태가 아니라 F의 상태를 쓴다.
- 스스로 다시 시도하지 않는다. 의존으로 다시 끌려 올라가는 일도 없다. 끌어 올릴 기능의 `wanted`를 함께 낮췄기 때문이다.

**사용자가 낮출 때(MGD9).** F의 `wanted`를 낮추면 F에 기대는 기능(건너 기대는 것 포함) 가운데 `wanted`가 더 높은 것을 같은 상태로 낮춘다. 이름 목록을 Info로 남긴다.

**답.** `done`은 상태가 바뀌는 자리(`OnFrameBegin`)에서만 부른다. 부른 함수 안에서 바로 오지 않는다. 이미 그 상태여도 다음 프레임에 온다. 새 요청이 오거나 MGD9로 `wanted`가 낮아지면 앞의 답은 `Cancelled`다. 엔진이 끝나면 `ShuttingDown`이다. F에 기대는 기능이 F를 필요로 해서 `wanted`보다 위에 남으면 답은 성공이다. 요청한 상태를 만족하기 때문이다. 기대는 기능이 내려가는 중(끄기를 붙잡힘)이라 남아 있을 뿐이면 함께 내려간 뒤에 답한다. 요청이 오류를 돌려주면 `done`은 부르지 않고 호출자에게 남는다.

**시작.** `EnterInitialStates()`가 모든 기능의 시작 상태까지 가고 나서 돌아온다. 첫 게임 World를 열기 직전에 한 번 부른다(6.7절). 그때는 `PostEngineInit` 단계 모듈까지 시작해 action 클래스가 모두 등록되어 있다. 그 전에 `SetTargetState`를 받은 기능은 그 값을 따른다. 거기 기대는 기능의 시작 상태도 그 값까지로 낮춘다(MGD9와 같다). 에셋은 기다려 읽는다. 프레임 안이면 읽는 동안만 `EngineBlockingSection`을 연다. hook은 그 밖에서 부른다. 그래서 첫 맵의 Actor는 시작 때 켜는 기능을 처음부터 받는다. UE는 순서를 보장하지 않아 게임마다 따로 기다려야 한다(MGD13). 시작 상태에 이르지 못한 기능은 Error를 남기고 게임은 계속 시작한다.

**종료.** `BeginShutdown`에서 모든 기능을 `Installed`로 내린다. 로드 중인 요청은 취소하고, 끄기를 붙잡은 token은 기다리지 않고 이유를 Info로 남긴다. 그 뒤의 `SetTargetState`는 `ShuttingDown`이다. World와 `AssetManager`가 아직 살아 있는 때라 lease와 컴포넌트 요청을 정상으로 놓는다.

**순서.** `GameFeatureSubsystem`은 `EngineAssetsSubsystem`에 기댄다. 그래서 그 프레임에 끝난 로드를 같은 프레임에 본다. 엔진은 Subsystem의 `OnFrameBegin`을 GameInstance Tick보다 먼저 부른다. 호스트는 엔진 Subsystem 목록에 둘을 함께 넣는다.

**읽기.** `Registered`로 갈 때 `/<기능>/<기능>`을 `GameFeatureData`로 요청한다. `Loaded`로 갈 때 `LoadPrimaryAsset`에 이 실행 파일이 쓰는 bundle 가운데 있는 것만 넘긴다. Client 타깃은 `Client`, Server 타깃은 `Server`, Game과 Editor 타깃은 둘 다다. 타깃 종류는 `ProjectPluginSet::TargetType()`이 준다. 정책의 `ExtraPreloadAssets`는 따로 요청한다. 시작 때 기다려 읽으려고 `AssetManager::LoadPrimaryBlocking`을 더한다.

**조회.** 기능 목록은 `Count()`·`At(index)`가 준다. `At`은 이름, 지금 상태, `wanted`, 목표, 가는 중인지, 마지막 오류를 값으로 돌려준다. 5.3절의 `Features()`를 대신한다. 상태를 두 벌로 갖지 않기 위해서다.

## 6.5 끄기 붙잡기(MG6c)

- `GameFeatureDeactivation::Hold(reason)`이 이동만 되는 `GameFeatureHold`를 준다. 놓으면 풀린다. `OnDeactivating` 동안에만 부를 수 있다.
- 모든 action의 `OnDeactivating`을 부른 뒤 token이 남았으면 그 걸음은 가는 중이다. 상태는 아직 `Active`이고 `IsActive`는 거짓이다.
- 붙잡는 동안 다시 켜라고 하면 token이 모두 풀린 뒤 `Loaded`를 거쳐 다시 켠다.
- 10초(`game.feature_hold_warning_ms`)가 지나면 이유 목록을 Warning으로 한 번 남긴다. 시간은 엔진 프레임의 실제 시간이다. 게임이 멈춰 있어도 센다. 0이면 알리지 않는다.
- token은 subsystem보다 오래 살아도 된다.

## 6.6 정책·설정·진단(MG6c)

- 정책은 `HostServices`에 올리는 `GameFeaturePolicy` 객체 하나다. 없으면 모두 허락하고 기술자의 시작 상태를 쓴다. `IsAllowed`는 `Installed`보다 위로 올리려 할 때 묻는다. 의존 때문에 올라가는 기능도 묻는다. 하나라도 거절하면 `SetTargetState`가 `Unsupported`를 바로 돌려주고 아무것도 바꾸지 않는다. 거절한 기능과 이유는 Warning으로 남긴다. 정책의 함수 안에서 부른 `SetTargetState`는 `Busy`다.
- 시작 상태를 바꾸는 값은 CVar `game.features`(문자열, 시작 때 한 번 읽음)다. `--set=game.features=Fishing:Active,Racing:Installed`처럼 준다. 5.7절의 전용 명령줄 인자는 두지 않는다. 같은 일을 하는 길이 둘이 되기 때문이다. 모르는 기능이나 상태 이름, 같은 기능을 두 번 적은 값은 시작 오류다. 정책이 이것보다 세다.
- 콘솔 명령은 `game.listfeatures`(이름, 지금·목표 상태, 기대는 기능, 붙잡은 이유, 마지막 오류)와 `game.setfeature <이름> <상태>`(치트)다. 명령 이름의 첫 마디는 정해진 목록에 있어야 하므로 5.7절의 이름을 이것으로 고친다.
- 알림 `stateChanged`·`failed`는 걸음이 끝난 뒤 보낸다. 받는 쪽은 그 안에서 `SetTargetState`를 불러도 된다. 구독을 끊는 것도 된다.

## 6.7 GameInstance 연결(MG6d)

- `GameFeatureInstance`는 `GameInstanceSubsystem`이고 모듈이 목록에 올린다. `ActorExtensionSubsystem`에 기댄다. 엔진에 `GameFeatureSubsystem`이 없으면 만들지 않는다. 그런데 켜진 플러그인에 기능이 있으면 Warning을 남긴다. 호스트가 엔진 목록에서 빠뜨린 것이다.
- 게임 World를 처음 열 때(`OnWorldOpening`) 먼저 `EnterInitialStates()`를 부른다. 그다음 켜진 기능의 실행 객체마다 `OnInstanceAdded`를 부른다. 이때는 다른 GameInstance Subsystem이 모두 있고 Actor는 아직 없다. 그 뒤에 켜진 기능은 켤 때 이미 있는 instance마다 부른다.
- 켤 때 부른 `OnInstanceAdded`가 실패하면 켜기가 실패한다. 나중에 온 instance에서 실패하면 Error를 남기고 그 기능에서 그 instance만 뺀다. 돌고 있는 기능을 다른 게임 때문에 끄지 않는다.
- 나갈 때는 거꾸로다. 끄기는 instance마다 `OnInstanceRemoved`를 action의 역순으로 부르고 나서 `OnDeactivating`을 부른다. 그래서 컴포넌트가 먼저 떨어진다. 게임이 끝나면 그 instance에서만 나온다. 들어가지 못한 action에는 나가는 hook을 부르지 않는다.
- 끄는 중(붙잡힘)인 기능에는 새 instance가 들어가지 않는다. 다시 켜질 때 함께 들어간다.
- 다음 World를 다른 네트워크 모드로 열면 `OnInstanceNetModeChanged`를 부른다. 맵의 Actor가 놓이기 전이다. 모드가 그대로면 아무것도 부르지 않는다.
- `GameFeatureInstance::GetSubsystem<T>()`가 그 게임의 Subsystem을, `GetNetMode()`가 지금 World의 모드를 준다. 게임이 끝나는 동안 `GetSubsystem`은 null이다.
- 에디터의 Tryout Engine도 게임이므로 셸이 `EngineAssets`와 함께 `GameFeatureSubsystem`을 넣는다.

## 6.8 컴포넌트 action(MG6d)

- 항목은 5.6절의 네 칸이다. 클래스 칸은 `ClassRef<Actor>`·`ClassRef<Component>`다.
- 데이터 검사는 빈 클래스 칸, `Actor` 자신을 적은 항목, 어느 쪽에도 붙지 않는 항목, 같은 두 클래스를 다른 flag로 적은 항목(MGD6)을 알린다. 컴포넌트로 만들 수 없는 클래스(추상 등)는 켤 때 알린다.
- 실행 객체는 instance마다 요청 handle 배열을 갖는다. `OnInstanceAdded`가 모드에 맞는 항목의 요청을 넣는다. 하나라도 실패하면 이 instance에 넣은 것을 놓고 그 오류를 돌려준다.
- 모드가 바뀌면 필요 없어진 요청을 놓고 필요해진 요청을 넣는다. 계속 필요한 것은 그대로 둔다.
- 놓은 요청의 컴포넌트는 `ActorExtensionSubsystem`이 뗀다(3.3절).

## 6.9 스크립트와 시험(MG6d)

`World.System<GameFeatureSystem>()`: `IsActive(name) -> bool`, `StateOf(name) -> GameFeatureState?`, `SetTargetState(name, state) -> bool`(받아들였는지), event `StateChanged(feature, state)`, `Failed(feature, state)`.

- 객체는 World마다 하나이고, 처음 얻은 뒤의 변화만 알린다. 기능의 상태는 엔진의 것이라 맵을 바꿔도 남는다.
- event는 스크립트의 다음 차례에 순서대로 간다. 엔진은 그 사이 여러 단계를 갈 수 있으므로 처리기가 묻는 `StateOf`는 event의 `state`보다 앞서 있을 수 있다.
- `SetTargetState`가 거짓이면 이유가 Warning에 있다. 정책의 거절은 정책 검사가 남긴 것 하나뿐이다.
- 편집 World이거나 엔진에 기능이 없으면 처음 한 번 Warning을 남기고 거짓과 빈 값을 준다.

시험은 5.9절 목록에 다음을 더한다.

- 목록: 기능·의존·소유자·폴더, 프로젝트 없음, 깨진 기술자, 게임 타깃에서만 꺼진 플러그인, 서버가 플러그인의 태그와 액션 이름을 읽음.
- bundle: 하위 객체의 필드가 태그가 됨, 하위 객체의 하위 객체, `EditorOnly` 필드와 `EditorOnly` 클래스의 부분 트리는 빠짐, 저장한 파일의 태그, `HasBundle`의 있음·없음·PrimaryAsset 아님.
- 쿠킹: 데이터 에셋이 저절로 뿌리가 됨, 없거나 빠지면 오류, 부분 쿠킹은 표시만, 대상에서 꺼지면 보지 않음, `Content` 없는 기능, 처리기가 null 항목·빠지는 클래스·action의 문제를 알림.
- 걸음: 한 프레임 상한, hook 안의 목표 바꾸기, 목표를 서로 뒤집는 hook, 이미 그 상태인 요청의 답, 종료 때 붙잡힌 기능.
- 시작: 첫 맵의 Actor가 컴포넌트를 처음부터 가짐, 하나가 실패해도 나머지가 켜짐.
- 연결: 이미 있는 게임과 나중에 온 게임, 두 번째 게임에서 실패했을 때의 되돌리기, 모드가 바뀌는 맵, 끄는 중에 온 게임, 게임이 들어가는 길의 할당 실패.
- 전체 흐름: 플러그인 콘텐츠를 진짜 쿠킹으로 굽고, 그 결과를 읽는 게임에서 켜고 끈다. 끄면 에셋이 내려간다.
