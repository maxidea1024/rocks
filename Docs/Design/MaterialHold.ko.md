# 머티리얼 미리 쥐기(MaterialHold) 설계

기준일: 2026-12-31, 개정 3(MH1 구현). 구현은 Showcase 세션이 맡는다.

곧 쓸 머티리얼을 화면에 나오기 전에 올려 두는 방법을 정한다. 장면이 순간에 바뀌는 컷에서 새 머티리얼이 그 프레임에 바로 나오게 한다.

- Rocks 근거: 렌더 묶음 0aa4b2caff. 경로는 `Engine/Source/Runtime/WorldIntegration/` 기준이다.
- UE 근거: UE 5.8 로컬 클론. 경로는 `Engine/Source/Runtime/Engine/` 기준이다.
- 결정은 MHD, 단계는 MH로 적는다.

## 1. 문제

Rocks는 머티리얼을 **누가 쓰기 시작해야** 읽는다. 컴포넌트에 머티리얼을 지정하면 다음 `RenderSceneSubsystem::Prepare`가 장면 연결의 `UseMaterial`을 부르고, 그때 에셋 요청, 텍스처 올리기, 렌더러 등록이 차례로 시작된다. 끝날 때까지 몇 프레임이 걸린다.

그동안 장면은 앞 머티리얼을 그대로 그린다. 볼륨 구름은 Renderer 개정 922가 그렇게 한다. 같은 자리에서 머티리얼만 바꿀 때는 맞는 그림이다. 카메라도 함께 옮기는 컷에서는 틀린 그림이다.

실제 예: 항모 데모는 투어 140초에 구름 바다 위에서 골짜기로 컷을 넘긴다. 구름 머티리얼을 컷과 같은 프레임에 바꾸면 세 프레임 동안 항모의 구름 바다가 골짜기의 하늘을 덮어 화면이 어둡다(1060, 화면 평균 밝기 80.6, 새 구름이 나온 뒤 239).

## 2. UE와 견줌

UE 컴포넌트는 머티리얼을 하드 참조로 가리킨다. 레벨을 읽을 때 머티리얼도 함께 읽으므로, 실행 중에 바꿔 끼우는 머티리얼은 이미 메모리에 있다. 하드 참조가 보장하지 않는 것은 따로 부른다.

| 필요한 것 | UE | Rocks 지금 | 이 설계 |
|---|---|---|---|
| 머티리얼과 셰이더가 메모리에 있음 | 하드 참조 | 쓰는 컴포넌트가 있을 때만 | 쥐기 |
| 텍스처의 큰 mip | `UMaterialInterface::SetForceMipLevelsToBeResident`(`Public/Materials/MaterialInterface.h`), `AActor::PrestreamTextures` | 쓰는 컴포넌트가 있을 때만 | 쥐기 |
| 파이프라인(PSO) | `UMaterialInterface::PrecachePSOs` | 첫 그리기에서 만든다 | 범위 밖([PipelinePrewarm](PipelinePrewarm.ko.md)) |

### 2.1 "참조하면 준비돼 있다"를 일반 규칙으로 두지 않는 까닭 (MHD1)

UE처럼 에셋이나 컴포넌트가 가리키기만 해도 렌더 자원까지 준비하는 규칙을 먼저 살폈다. 두지 않는다.

- **알 수 없는 참조가 많다.** `SetMaterial`은 `SoftObjectRef`를 받는다. 게임 코드가 `AssetId`로 들고 있다가 넘기는 머티리얼은 컷 전에는 어느 컴포넌트에도 없다. 이 설계가 풀려는 경우가 바로 이것이라, 컴포넌트를 훑는 규칙으로는 풀리지 않는다.
- **메모리를 정할 수 없다.** 숨긴 레벨과 숨긴 액터의 머티리얼까지 텍스처를 모두 올리면 스트리밍이 아끼는 메모리를 되돌린다. UE도 큰 mip은 하드 참조만으로 올리지 않고 위의 함수를 따로 부르게 한다.
- **하드 참조의 몫은 그대로 있다.** 에셋을 하드 참조하면 파일 읽기는 끝나 있다(`AssetLease`). 남는 것은 렌더 자원과 등록이고, 이것은 얼마나 오래 필요한지를 아는 쪽만 정할 수 있다.

### 2.2 자리 (MHD2)

`RenderSceneSubsystem`(World마다 하나)에 둔다. 구현은 새 클래스에 나누고 subsystem은 그 목록 하나와 함수 하나만 가진다.

| 후보 | 고르지 않은 까닭 |
|---|---|
| `MaterialRenderCache` | 렌더러 등록을 모른다. 자원이 준비돼도 렌더러에 머티리얼 추가가 가야 쓸 수 있고(`RenderSceneConnection::IsMaterialSendable`), 그 일은 연결이 한다. 캐시는 호스트의 것이라 World의 게임 코드가 닿을 길도 없다 |
| `RenderSceneConnection` | World보다 오래 살고 여러 World가 함께 쓴다. World가 끝날 때 무엇을 놓을지 모른다. 연결은 바뀔 수도 있다 |
| `AssetManager`의 lease | 파일을 읽은 상태까지만 붙잡는다. 텍스처 올리기와 등록이 남는다 |

자원의 사용자 수는 지금처럼 연결과 캐시가 센다. 쥐기는 그 사용자 가운데 하나일 뿐이고, 자원을 얻는 새 길을 만들지 않는다.

## 3. 쓰는 법

```cpp
// 레벨을 연 뒤: 나중의 컷에서 쓸 구름을 미리 올린다.
auto held = scene->HoldMaterial(valleyClouds);
if (!held) { return held.Error(); }
valleyCloudsHold_ = Move(held.Value());

// 컷 직전 프레임(선택): 아직이면 컷을 미룬다. 끝나지 않을 수 있으므로 상한을 둔다.
if (!valleyCloudsHold_.IsSettled() && waited < MaxCutDelay) { return; }

// 컷: 이 프레임에 바로 새 구름이 나온다.
clouds.SetMaterial(valleyClouds);

// 새 구름이 나온 뒤에 놓는다(소멸해도 풀린다).
valleyCloudsHold_.Reset();
```

### 3.1 `RenderMaterialHold`

이동만 되는 핸들이다. 사라지거나 `Reset`하면 하나를 놓는다. 짝을 손으로 맞추는 함수를 두지 않는다(MHD3). `ComponentRequestHandle`과 같은 모양이다.

| 함수 | 뜻 |
|---|---|
| `IsValid()` | 쥐고 있고 World가 살아 있다 |
| `State()` | 아래 상태다 |
| `IsSettled()` | `Loading`이 아니다. 기다리는 쪽은 이것을 보고, **기다리는 시간의 상한을 스스로 둔다** |
| `Error()` | `Failed`의 까닭이다. `Ready`인데 일부 텍스처를 읽지 못했으면 `DependencyFailed`다. 그 밖에는 `None`이다 |
| `Reset()` | 지금 놓는다. 비어 있으면 아무것도 하지 않는다 |

### 3.2 상태 (MHD4)

| 상태 | 뜻 |
|---|---|
| `Empty` | 쥔 것이 없다. World가 끝난 핸들도 이것이다 |
| `NoRenderer` | World에 장면 연결이 없다(전용 서버, 화면 없는 실행). 기다려도 바뀌지 않을 수 있으므로 기다림이 아니다. 연결이 붙으면 `Loading`이 된다 |
| `Loading` | 준비하는 중이다 |
| `Ready` | 지금 컴포넌트에 지정하면 그 프레임에 이 머티리얼로 그린다 |
| `Failed` | 읽기, 해석, 셰이더 가운데 하나가 실패했거나, 요청하지 못했거나, 그래픽 장치를 잃었다 |

`Ready`가 약속하는 것:
1. 머티리얼 에셋과 셰이더 묶음을 읽었다. 소스 실행이면 셰이더 컴파일도 끝났다.
2. 텍스처의 모든 mip이 올라와 있고, 쥔 동안 내려가지 않는다. 읽지 못한 텍스처나 mip이 있으면 있는 것까지로 준비된 것으로 보고 `Error()`로 알린다.
3. 렌더러가 머티리얼을 받았다.
4. Polyte 메시가 대신 쓰는 머티리얼(`MaterialRenderInfo::polyteOverride`)이 있으면 그것도 1–3을 만족하거나 실패가 정해졌다. 실패하면 메시는 원래 머티리얼로 그리고, `Error()`는 `DependencyFailed`다. 대체 머티리얼의 텍스처를 읽지 못했을 때도 같다.

`Ready`가 약속하지 않는 것:
- **파이프라인.** 처음 그리는 프레임은 드라이버 컴파일 때문에 길어질 수 있다. 지금은 그 자리에서 만들므로 그림은 틀리지 않는다. PipelinePrewarm 7장의 기다림이 들어오면 section이 빠지거나 기본 머티리얼로 그려질 수 있으므로, 그때 `Ready`의 뜻을 함께 고친다.
- **화면이 읽어야 올라오는 것.** 가상 텍스처의 페이지와 sparse volume texture(SVT)의 큰 mip이다. 첫 프레임에는 성기게 보일 수 있다.

**판정은 프레임마다 다시 한다.** `Ready`나 `Failed`를 굳히지 않는다. 실패한 에셋을 고쳐 저장하면 캐시가 새 판을 읽으므로 상태도 `Loading`을 거쳐 `Ready`가 된다. 요청 자체가 실패한 것만은 사용자가 없으므로 연결이 바뀔 때까지 `Failed`다.

판정 순서는 다음과 같다. 장면 연결의 새 함수 `JudgeHeldMaterial`이 한다.

| 순서 | 조건 | 상태 |
|---|---|---|
| 1 | 자원이 실패했다. 셰이더가 Fatal 판정이다 | `Failed` |
| 2 | 자원이 `Ready`가 아니다. 렌더러가 추가를 아직 받아들이지 않았다. 셰이더를 기다린다 | `Loading` |
| 3 | 런타임 머티리얼의 `CheckLatest`가 `NotReady`다 | `Loading` |
| 4 | `CheckLatest`가 `NotReady`와 `DependencyFailed` 말고 다른 오류다 | `Failed` |
| 5 | 보이는 판의 텍스처 가운데 모든 mip이 올라오는 중인 것이 있다 | `Loading` |
| 6 | 텍스처, 텍스처의 mip, 삽입한 텍스처 값, SVT 가운데 실패한 것이 있다 | `Ready`, `Error()`는 `DependencyFailed` |
| 7 | 그 밖 | `Ready`, `Error()`는 `None` |

`RenderSceneConnection::RequireLatestMaterial`을 쓰지 않는 까닭(MHD7):
- 새 판을 기다리는 동안 `NotReady`를 준다. 여기서는 옛 판이 나오면 되므로 `Ready`다.
- 텍스처나 새 판이 실패하면 셰이더를 보기 전에 돌아온다. 셰이더를 컴파일하는 중인 것을 준비된 것으로 잘못 보게 된다.
- SVT의 실패를 알리지 않는다. 그 함수를 고치면 지형 grass map과 render target 그리기의 답도 바뀐다.
- `MissingMips::UseResident`는 큰 mip을 읽지 못한 것을 알리지 않는다.

받아들여진 뒤(`Shared::added`)에만 `Ready`로 하는 까닭: 실었다가 거부된 추가는 그 사이에 새 판이 새 SVT를 쓰게 되면 다음 packet에서 빠질 수 있다. 한 프레임 늦지만 틀리지 않는다.

### 3.3 `HoldMaterial`

```cpp
Result<RenderMaterialHold> HoldMaterial(const SceneMaterialRef& material) noexcept;
```

- 에셋과 런타임 머티리얼을 모두 받는다. 런타임 머티리얼이면 `HoldMaterial` 안에서 바로 `RuntimeMaterialStore`의 사용자를 하나 더한다. 만든 쪽이 다음 줄에서 놓아도 값이 남는다.
- 런타임 머티리얼의 텍스처 값을 쥔 뒤에 바꾸면 새 텍스처가 올라올 때까지 `Loading`이다. 그동안은 앞 텍스처로 그린다. 값을 모두 정한 뒤에 쥐는 것이 좋다.
- 같은 머티리얼을 여러 번 쥐면 핸들마다 따로 센다. 자원은 하나다.
- 오류: null이면 `InvalidArgument`, 이 World의 것이 아닌 런타임 머티리얼이면 `NotFound`, World가 끝났으면 `ShuttingDown`, 할당 실패. 읽기 실패는 여기서 나오지 않고 `State()`가 알린다.

**메모리.** 쥔 동안 그 머티리얼의 텍스처는 모든 mip을 요구한다(`MaterialUserKind::Unmeasured`). 큰 텍스처를 쓰는 머티리얼을 오래 쥐면 스트리밍 예산이 준다. 예산이 모자라도 내려가지 않게 프레임마다 `RequireFullTextures`를 부르고, 그 요구는 놓은 뒤에도 최대 120프레임 남는다. 필요한 구간 직전에 쥐고 끝나면 놓도록 공개 주석에 적는다.

## 4. 동작

### 4.1 프레임 안의 순서 (MHD5)

장면 연결은 `BuildFrame`과 `Commit` 사이에 자원을 놓는 것을 금한다. 그래서 연결의 사용자를 잡고 놓는 일은 `RenderSceneSubsystem::Prepare`가 한다.

1. `Prepare`의 처음: 새로 쥔 것을 `UseMaterial(Unmeasured)`로 잡고, 잡았는지를 항목에 적는다.
2. 메시, 지형, 광원, 구름, 데칼, 후처리가 자기 머티리얼을 잡는다(지금과 같다).
3. `Prepare`의 맨 끝: 쥔 머티리얼의 Polyte 대체 머티리얼을 맞춘다. 바뀌었으면 새것을 잡고 앞의 것을 놓는다. 그다음 놓은 항목을 `UnuseMaterial`로 놓는다. 지금의 `FlushReleasedUses`는 지형과 광원보다 앞에서 돌므로 쓰지 않는다.
4. `BuildChanges`의 끝: 모든 항목의 상태를 판정하고 `RequireFullTextures`를 부른다.

**잡은 것만 놓는다.** 첫 `Prepare` 전에 놓은 항목과 잡지 못한 항목은 `UnuseMaterial`을 부르지 않고 지운다. 연결은 누가 잡았는지 모르므로, 부르면 같은 머티리얼을 쓰는 다른 컴포넌트의 몫이 사라진다.

런타임 머티리얼의 저장소 사용자는 `UnuseMaterial` 다음에 놓는다.

놓기를 끝에 두므로, 같은 프레임에 `SetMaterial`과 `Reset`을 불러도 순서와 관계없이 새 사용자가 먼저 잡는다. 그 프레임에 장면에 있고 메시가 준비된 컴포넌트일 때다. 숨겨져 있거나 메시를 읽는 중인 컴포넌트는 아직 잡지 않으므로 머티리얼이 내려갔다 다시 올라온다. 그래서 새 모습이 나온 뒤에 놓도록 권한다. 파티클과 render target 그리기는 게임 코드가 도는 동안, 곧 `Prepare`보다 먼저 잡는다.

상태는 다음 틱의 게임 코드가 본다. 이미 다른 컴포넌트가 쓰고 있는 머티리얼도 첫 판정까지는 `Loading`이다.

### 4.2 수명 (MHD6)

| 일 | 쥔 것 | 핸들 |
|---|---|---|
| 연결을 뗀다(`AttachConnection(nullptr)`) | 연결의 사용자를 놓는다 | 살아 있다. `NoRenderer` |
| 다른 연결을 붙인다 | 새 연결에서 처음부터 다시 잡는다 | `Loading`부터 다시. `Failed`였던 것도 다시 한다 |
| 그래픽 장치를 잃는다(`LoseDevice`) | 그대로 쥔다 | `Failed`이고 `Error()`는 `Destroyed`다. 다른 연결을 붙이면 다시 한다 |
| World가 끝난다 | 모두 놓는다 | `Empty`. 뒤에 `Reset`하거나 사라져도 아무것도 하지 않는다 |
| subsystem이 핸들보다 먼저 사라진다 | 위와 같다 | 핸들은 목록을 약하게 가리킨다(`WeakPtr`) |

핸들은 게임 스레드에서만 쓰고 놓는다.

### 4.3 실패와 기다림

- 요청이 실패하면(`UseMaterial`의 오류) `Failed`이고 그 오류를 준다.
- `Failed`가 되는 순간 Warning을 한 번 남긴다. 다시 준비됐다가 또 실패하면 다시 남긴다. 로그는 영어이고 머티리얼 이름과 까닭을 적는다.
- **`Loading`은 끝난다는 보장이 없다.** 셰이더 컴파일이 길 수 있고, id 한도나 메모리 때문에 profile이나 SVT를 잡지 못하면 연결이 프레임마다 다시 하며, 호스트가 프레임을 만들지 않으면 판정도 돌지 않는다. 기다리는 쪽이 상한을 둔다. 공개 주석과 예에 적는다.

## 5. 어디에 쓰이나

연결의 같은 사용자 표를 쓰므로 `UseMaterial`에 쥔 머티리얼을 그대로 넘기는 곳에 통한다: 정적·스켈레탈 메시(하늘 메시도 메시다), 볼륨 구름, 이종 볼륨, 데칼, 광원 함수, 후처리, 파티클, 머티리얼로 render target 그리기.

통하지 않는 곳:
- 지형. 지형 component는 칠한 layer의 조합마다 만든 파생 머티리얼로 그린다. 원본을 쥐어도 조합은 읽히지 않는다.
- 런타임 머티리얼로 render target에 그리기. 그리는 순간의 값을 담은 사본을 쓰므로 사본의 등록을 기다린다.
- UI 머티리얼. UI는 따로 잡는다.
- 지형의 풀. 카메라 둘레에 심는 일이라 머티리얼이 준비돼도 남는다. 미리 심는 기능은 Terrain이 따로 설계했다(지형 개정 314, `Terrain/06-Grass.ko.md` 6.8.8절). 멀리서 심으면 풀 텍스처의 작은 mip만 있을 수 있으므로, 풀 머티리얼은 이 기능으로 함께 쥔다.
- 메시 자체. 메시를 함께 바꾸거나 숨긴 메시를 처음 보이면 메시는 지금처럼 기다린다. 메시 쥐기는 필요가 생기면 같은 모양으로 더한다.

## 6. 단계와 완료 조건

| 단계 | 내용 | 완료 조건 |
|---|---|---|
| MH1 | `RenderMaterialHold`, 목록, `HoldMaterial` | 아래 시험 |
| MH2 | 항모 데모가 두 하늘의 구름 머티리얼을 하늘을 만들 때 쥔다 | 투어 140초와 돌아오는 컷에서 앞 하늘이 보이는 프레임이 0이다. 1060에서 컷 프레임의 시간을 재 Rendering에 알린다 |

시험(`Tests/RenderSceneMaterialHoldTests.cpp`, 가짜 자원):
1. 쥔 머티리얼로 구름을 바꾸면 바꾼 프레임의 packet에 새 머티리얼이 실린다. 쥐지 않으면 기다린다(견줌).
2. 메시와 데칼도 같다. Polyte 대체 머티리얼이 있는 메시도 같다. 대체가 늦으면 `Loading`이고, 대체가 실패하면 `Ready`이며, 새 판에서 대체가 바뀌면 새것을 잡고 앞의 것을 놓는다.
3. 두 번 쥐고 하나를 놓으면 남고, 둘 다 놓으면 내려간다.
4. 다른 컴포넌트가 쓰는 머티리얼을 쥐었다가 첫 `Prepare` 전에 놓는다. 요청이 실패한 핸들을 놓는다. 두 경우 모두 다른 컴포넌트의 사용자 수가 그대로다.
5. 같은 프레임에 `Reset`과 `SetMaterial`을 두 순서로 부른다. 자원을 놓은 횟수가 0이다.
6. `Loading` → `Ready`, 텍스처가 늦을 때, 읽기 실패, 요청 실패, 셰이더를 기다릴 때와 컴파일이 실패했을 때. 텍스처 하나가 실패했고 셰이더는 아직 컴파일 중이면 `Loading`이다.
7. 일부 텍스처 실패, 큰 mip 실패, SVT 실패는 `Ready`와 `DependencyFailed`다.
8. 새 판을 준비하는 동안 `Ready`로 남고 새 판이 나온다. 새 판이 실패해도 `Ready`다. `Failed`인 에셋의 새 판이 오면 `Loading`을 거쳐 `Ready`가 된다.
9. 연결 떼기, 다른 연결 붙이기, 연결 없는 World, 장치를 잃음, World가 끝난 뒤의 `Reset`과 소멸.
10. 거부된 packet이 실은 추가로는 `Ready`가 되지 않고, 받아들여진 뒤에 된다.
11. 런타임 머티리얼: 쥔 직후, `Prepare` 전에 만든 쪽이 놓아도 값이 남는다. 텍스처 값을 바꾸면 `Loading`이 됐다가 돌아온다. 다른 World의 것은 `NotFound`다.
12. 핸들 이동, 자기 자신에 이동, 쥔 핸들에 덮어쓰기.
13. `BuildFrame`이 끝나고 `Commit` 전에 `Reset`해도 Fatal이 나지 않는다.
14. `Ready` 뒤 `BuildFrame`을 130번 넘게 돌려도 모든 mip의 요구가 남는다.

## 7. 결정

| 번호 | 결정 |
|---|---|
| MHD1 | 참조만으로 렌더 자원을 준비하는 일반 규칙은 두지 않는다. 쓰는 쪽이 쥔다(2.1절) |
| MHD2 | 자리는 World의 `RenderSceneSubsystem`이다(2.2절) |
| MHD3 | 짝 함수 대신 이동만 되는 핸들이다(3.1절) |
| MHD4 | 준비 중, 준비됨, 실패, 렌더러 없음을 나눈다. 준비됨에 파이프라인은 들어가지 않는다(3.2절) |
| MHD5 | 잡기는 `Prepare`의 처음, 놓기는 맨 끝이다. 잡은 것만 놓는다(4.1절) |
| MHD6 | 연결이 바뀌면 다시 잡고, World가 끝나면 핸들은 빈다(4.2절) |
| MHD7 | 상태는 프레임마다 새 함수로 판정한다. 굳히지 않는다(3.2절) |

## 8. 개정

- 개정 3(2026-12-31): MH1을 구현했다. 공개 타입은 `RenderMaterialHold`, `RenderMaterialHoldState`, `RenderMaterialHoldStatus`이고 목록은 `Private/Rendering/RenderMaterialHoldList`다. 대체 머티리얼이 실패했을 때도 `DependencyFailed`로 알리는 것을 정했다. 지형 풀을 미리 심는 설계를 5장에 이었다.
- 개정 2(2026-12-31): Rendering, Materials, 반례 리뷰를 반영했다. 잡지 않은 것을 놓지 않음, 상태를 굳히지 않고 프레임마다 판정, 셰이더를 먼저 봄, Polyte 대체 머티리얼을 함께 쥠, 큰 mip과 SVT의 실패를 알림, 모든 mip을 쥔 동안 고정, 장치를 잃었을 때, 기다림의 상한, 지형은 통하지 않음, 받아들여진 뒤에만 `Ready`.
- 개정 1(2026-12-31): 처음 썼다. 조율과 Rendering의 의견(핸들, 실패 상태, 메모리 주석, 놓는 순서, 다시 컴파일된 머티리얼, 파이프라인을 약속하지 않는 이름)을 넣었다.
