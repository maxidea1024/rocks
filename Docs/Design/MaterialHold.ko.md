# 머티리얼 미리 쥐기(MaterialHold) 설계

기준일: 2026-12-31, 개정 1. 구현 전이다(리뷰 대기). 구현은 Showcase 세션이 맡는다.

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

// 컷 직전 프레임(선택): 아직이면 컷을 미룰 수 있다.
if (!valleyCloudsHold_.IsSettled()) { return; }

// 컷: 이 프레임에 바로 새 구름이 나온다.
clouds.SetMaterial(valleyClouds);

// 더 쓰지 않는다(소멸해도 풀린다).
valleyCloudsHold_.Reset();
```

### 3.1 `RenderMaterialHold`

이동만 되는 핸들이다. 사라지거나 `Reset`하면 하나를 놓는다. 짝을 손으로 맞추는 함수를 두지 않는다(MHD3). `ComponentRequestHandle`과 같은 모양이다.

| 함수 | 뜻 |
|---|---|
| `IsValid()` | 쥐고 있고 World가 살아 있다 |
| `State()` | 아래 상태다 |
| `IsSettled()` | `Loading`이 아니다. 기다리는 쪽은 이것을 본다 |
| `Error()` | `Failed`의 까닭이다. `Ready`인데 일부 텍스처를 읽지 못했으면 `DependencyFailed`다. 그 밖에는 `None`이다 |
| `Reset()` | 지금 놓는다. 비어 있으면 아무것도 하지 않는다 |

### 3.2 상태 (MHD4)

| 상태 | 뜻 |
|---|---|
| `Empty` | 쥔 것이 없다. World가 끝난 핸들도 이것이다 |
| `NoRenderer` | World에 장면 연결이 없다(전용 서버, 화면 없는 실행). 기다려도 바뀌지 않을 수 있으므로 기다림이 아니다. 연결이 붙으면 `Loading`이 된다 |
| `Loading` | 준비하는 중이다 |
| `Ready` | 지금 컴포넌트에 지정하면 그 프레임에 이 머티리얼로 그린다 |
| `Failed` | 읽기, 해석, 셰이더 가운데 하나가 실패했거나 요청하지 못했다. 스스로 다시 하지 않는다 |

`Ready`가 약속하는 것:
1. 머티리얼 에셋과 셰이더 묶음을 읽었다. 소스 실행이면 셰이더 컴파일도 끝났다.
2. 텍스처의 모든 mip이 올라왔다. 읽지 못한 텍스처가 있으면 비운 채로 준비된 것으로 보고 `Error()`로 알린다.
3. 렌더러에 머티리얼이 등록됐거나 같은 packet에 실린다.

`Ready`가 약속하지 않는 것: **파이프라인.** 그 머티리얼로 처음 그리는 프레임은 드라이버 컴파일 때문에 길어질 수 있다. 그림은 틀리지 않는다. 공개 주석에도 그렇게 적는다. PipelinePrewarm을 구현할 때 쥔 머티리얼을 그 문서 6장의 모으기에 넣을지 정한다.

판정은 새로 만들지 않는다. `RenderSceneConnection::RequireLatestMaterial(material, MissingMips::UseResident)`가 1–3을 이미 본다. `NotReady`는 `Loading`이다. `DependencyFailed`는 셋으로 나눈다. 머티리얼 자원이 실패했거나 셰이더가 Fatal 판정이면 `Failed`다. 자원이 준비되고 렌더러에 등록됐으면(`IsMaterialSendable`) `Ready`와 `Error()`다. 다시 저장한 새 판이 실패해 옛 판을 보이는 경우가 여기 든다. 그 밖에는 `Loading`이다.

**한 번 `Ready`면 연결이 바뀔 때까지 `Ready`다.** 에셋을 다시 저장하면 캐시가 새 판을 옆에서 준비하고 그동안 옛 판을 보이므로(RocksStrata 49.3절), 새 판을 준비하는 동안에도 지정하면 바로 나온다. 새 판은 준비되면 보통 때처럼 자리를 바꾼다. 쥔 쪽이 할 일은 없다.

### 3.3 `HoldMaterial`

```cpp
Result<RenderMaterialHold> HoldMaterial(const SceneMaterialRef& material) noexcept;
```

- 에셋과 런타임 머티리얼을 모두 받는다. 런타임 머티리얼이면 `RuntimeMaterialStore`의 사용자도 하나 더해, 만든 쪽이 놓아도 값이 남는다.
- 같은 머티리얼을 여러 번 쥐면 핸들마다 따로 센다. 자원은 하나다.
- 오류: null이면 `InvalidArgument`, 이 World의 것이 아닌 런타임 머티리얼이면 `NotFound`, World가 끝났으면 `ShuttingDown`, 할당 실패. 읽기 실패는 여기서 나오지 않고 `State()`가 알린다.

**메모리.** 쥔 동안 그 머티리얼의 텍스처는 모든 mip을 요구한다(`MaterialUserKind::Unmeasured`). 큰 텍스처를 쓰는 머티리얼을 오래 쥐면 스트리밍 예산이 준다. 필요한 구간 직전에 쥐고 끝나면 놓도록 공개 주석에 적는다.

## 4. 동작

### 4.1 프레임 안의 순서 (MHD5)

장면 연결은 `BuildFrame`과 `Commit` 사이에 자원을 놓는 것을 금한다. 그래서 `HoldMaterial`과 `Reset`은 목록만 고치고, 실제로 잡고 놓는 일은 `RenderSceneSubsystem::Prepare`가 한다.

1. `Prepare`의 처음: 새로 쥔 것을 `UseMaterial(Unmeasured)`로 잡는다.
2. 메시, 지형, 광원, 구름, 데칼, 후처리가 자기 머티리얼을 잡는다(지금과 같다).
3. `Prepare`의 끝: 놓은 것을 `UnuseMaterial`로 놓는다.
4. `BuildChanges`의 끝: `Loading`인 것의 상태를 판정한다.

놓기를 끝에 두므로, 같은 프레임에 `SetMaterial`과 `Reset`을 불러도 순서와 관계없이 새 사용자가 먼저 잡는다. 머티리얼이 내려갔다 다시 올라오지 않는다.

상태는 다음 틱의 게임 코드가 본다. 이미 다른 컴포넌트가 쓰고 있는 머티리얼도 첫 판정까지는 `Loading`이다.

packet이 거부돼도(`Commit(false)`) `Ready`는 그대로다. 머티리얼 추가는 다음 packet에 다시 실리고, 그것을 쓰는 변경도 같은 packet이거나 그 뒤다.

### 4.2 수명 (MHD6)

| 일 | 쥔 것 | 핸들 |
|---|---|---|
| 연결을 뗀다(`AttachConnection(nullptr)`) | 연결의 사용자를 놓는다 | 살아 있다. `NoRenderer` |
| 다른 연결을 붙인다 | 새 연결에서 처음부터 다시 잡는다 | `Loading`부터 다시. `Failed`였던 것도 다시 한다 |
| World가 끝난다 | 모두 놓는다 | `Empty`. 뒤에 `Reset`하거나 사라져도 아무것도 하지 않는다 |
| subsystem이 핸들보다 먼저 사라진다 | 위와 같다 | 핸들은 목록을 약하게 가리킨다(`WeakPtr`) |

핸들은 게임 스레드에서만 쓰고 놓는다.

### 4.3 실패

- 요청이 실패하면(`UseMaterial`의 오류) `Failed`이고 그 오류를 준다.
- `Failed`가 되는 순간 Warning을 한 번 남긴다. 로그는 영어이고 머티리얼 이름과 까닭을 적는다.
- 쥔 적 없는 것을 놓는 일은 핸들이라 생기지 않는다.

## 5. 어디에 쓰이나

연결의 같은 사용자 표를 쓰므로 **장면 연결의 `UseMaterial`로 머티리얼을 잡는 모든 곳에** 그대로 통한다: 정적·스켈레탈 메시(하늘 메시도 메시다), 지형, 볼륨 구름, 이종 볼륨, 데칼, 광원 함수, 후처리, 파티클, 머티리얼로 render target 그리기.

통하지 않는 곳:
- UI 머티리얼. UI는 따로 잡는다.
- 지형의 풀. 카메라 둘레에 심는 일이라 머티리얼이 준비돼도 남는다(Terrain에 따로 묻는다).
- 메시 자체. 메시를 함께 바꾸면 메시는 지금처럼 기다린다. 메시 쥐기는 필요가 생기면 같은 모양으로 더한다.

## 6. 단계와 완료 조건

| 단계 | 내용 | 완료 조건 |
|---|---|---|
| MH1 | `RenderMaterialHold`, 목록, `HoldMaterial` | 아래 시험 |
| MH2 | 항모 데모가 두 하늘의 구름 머티리얼을 하늘을 만들 때 쥔다 | 투어 140초와 돌아오는 컷에서 앞 하늘이 보이는 프레임이 0이다. 1060에서 컷 프레임의 시간을 재 Rendering에 알린다 |

시험(`Tests/RenderSceneMaterialHoldTests.cpp`, 가짜 자원):
1. 쥔 머티리얼로 구름을 바꾸면 바꾼 프레임의 packet에 새 머티리얼이 실린다. 쥐지 않으면 기다린다(견줌).
2. 메시와 데칼도 같다.
3. 두 번 쥐고 하나를 놓으면 남고, 둘 다 놓으면 내려간다.
4. 같은 프레임에 `Reset`과 `SetMaterial`을 두 순서로 부른다. 자원을 놓은 횟수가 0이다.
5. `Loading` → `Ready`, 텍스처가 늦을 때, 읽기 실패, 요청 실패, 일부 텍스처 실패(`Ready`와 `DependencyFailed`), 셰이더를 기다릴 때와 컴파일이 실패했을 때.
6. `Ready` 뒤에 새 판을 준비하는 동안 `Ready`로 남고, 새 판이 나온다.
7. 연결 떼기, 다른 연결 붙이기, 연결 없는 World, World가 끝난 뒤의 `Reset`과 소멸.
8. 거부된 packet 뒤에도 `Ready`이고 다음 packet에 실린다.
9. 런타임 머티리얼: 만든 쪽이 먼저 놓아도 쥔 동안 값이 남는다.
10. 핸들 이동, 자기 자신에 이동, 쥔 핸들에 덮어쓰기.
11. 이미 `BuildFrame`이 끝나고 `Commit` 전일 때 `Reset`해도 Fatal이 나지 않는다.

## 7. 결정

| 번호 | 결정 |
|---|---|
| MHD1 | 참조만으로 렌더 자원을 준비하는 일반 규칙은 두지 않는다. 쓰는 쪽이 쥔다(2.1절) |
| MHD2 | 자리는 World의 `RenderSceneSubsystem`이다(2.2절) |
| MHD3 | 짝 함수 대신 이동만 되는 핸들이다(3.1절) |
| MHD4 | 준비 중, 준비됨, 실패, 렌더러 없음을 나눈다. 준비됨에 파이프라인은 들어가지 않는다(3.2절) |
| MHD5 | 잡기는 `Prepare`의 처음, 놓기는 끝이다(4.1절) |
| MHD6 | 연결이 바뀌면 다시 잡고, World가 끝나면 핸들은 빈다(4.2절) |

## 8. 개정

- 개정 1(2026-12-31): 처음 썼다. 조율과 Rendering의 의견(핸들, 실패 상태, 메모리 주석, 놓는 순서, 다시 컴파일된 머티리얼, 파이프라인을 약속하지 않는 이름)을 넣었다.
