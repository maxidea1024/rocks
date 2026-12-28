# 엔진 런타임 — 37. 카메라 시스템(CR29)

[목차](README.ko.md)

## 37. 카메라 시스템(CR29)

설계일 2026-12-08. [컴포넌트 도입](../ComponentCatalog/08-OutsideFolder.ko.md) 선행 CR29(카메라 시스템)다. 정본은 [엔진 구현 계획](../EngineImplementationPlan.ko.md) 20.5절이고, 이 장은 20.6절 `CameraDirector`(최소)를 UE `APlayerCameraManager` 범위로 넓힌다. 묶음 CM15(`CameraShakeSourceComponent`·`CinematicCameraComponent`)는 이 장 위에 올린다.

UE 기준은 5.8.4다. 경로 약어: `PCM` = `Engine/Source/Runtime/Engine/Private/PlayerCameraManager.cpp`, `CMod` = `…/Engine/Private/Camera/CameraModifier.cpp`, `CST` = `…/Engine/Private/Camera/CameraStackTypes.cpp`, `PC` = `…/Engine/Private/PlayerController.cpp`, `MU` = `Engine/Source/Runtime/Core/Public/Math/UnrealMathUtility.h`.

`CameraView`·`CameraDirector`는 `Gameplay/Camera/CameraDirector.h`, `CameraModifier`는 `Gameplay/Camera/CameraModifier.h`다(클래스당 파일).

### 37.1 단계

| 단계 | 범위 | 선행 |
|---|---|---|
| CR29a | `CameraDirector` 핵심: view target 전환 blend, camera modifier, 시점 입력·시점 제한, 화면 fade, camera cut, 직전 프레임 view | 20.6절 |
| CR29b | camera shake: shake 패턴(Wave oscillator·Perlin noise·Composite), shake 인스턴스(blend in/out·재생 공간·배율), shake modifier, `StartCameraShake`·`StopCameraShake`·월드 위치 shake(거리 감쇠) | CR29a |
| CR29c | 시네마틱 렌즈 데이터: 필름백·렌즈·초점 설정, 센서와 초점 거리에서 시야각, view의 DOF 값(그리기는 렌더러 A24) | CR29a |
| CM15a | `CameraShakeSourceComponent`(CR29b 위 — 원천 거리 감쇠·원천별 정지, 37.12절) | CR29b |
| CM15b | `CinematicCameraComponent`(CR29c 위 — 37.11.4절 계약) | CR29c |

CR29b 상세는 37.8절, CR29c 상세는 37.11절, CM15a는 37.12절, CM15b는 37.13절이다.

### 37.2 view 결과(`CameraView`)와 기본값

UE `FMinimalViewInfo` 가운데 지금 쓰는 값이다. 20.6절 필드(`location`·`rotation`·`fov`·`projection`·`orthoWidth`·`aspectRatio`·`constrainAspectRatio`)에 `cameraCut`(이 프레임 view가 이전 view와 이어지지 않는다 — 렌더러는 시간 누적을 버린다, 37.6절)을 더한다. fade는 view가 아니라 `CameraDirector` 상태다(UE도 `FMinimalViewInfo` 밖이다 — 37.5절).

`CameraDirector` 기본값(편집 속성, UE `DefaultFOV`·`DefaultAspectRatio`·`bDefaultConstrainAspectRatio`·`DefaultOrthoWidth`·`bIsOrthographic` — `PCM:46–49`):

| 필드 | 기본 |
|---|---|
| `defaultFov` | 90 |
| `defaultAspectRatio` | 1.33333(UE 값 그대로 — `CameraComponent` 기본 16/9와 다르다) |
| `defaultConstrainAspectRatio` | 거짓 |
| `defaultOrthoWidth` | 512 |
| `orthographic` | 거짓 |

view target view 계산은 먼저 결과를 이 기본값으로 채운다(UE `UpdateViewTarget` — `PCM:368–376`). 카메라 Component가 있으면 그 값이 덮는다(20.6절). 지금 코드의 "Component 없으면 `CameraComponent` 기본"을 이 값으로 바꾼다.

blend(`CameraView::Blend(other, weight)` — UE `FMinimalViewInfo::BlendViewInfo`, `CST:123–143`):

- `location`·`fov`·`orthoWidth`·`aspectRatio`는 선형 보간이다.
- 회전은 `rotation + weight × (other.rotation − rotation).GetNormalized()`다(성분마다 짧은 쪽으로). 결과는 감지 않는다(UE와 같다 — yaw 170과 −170의 절반은 180).
- `constrainAspectRatio`는 둘 중 하나라도 참이면 참이다.
- `projection`·`cameraCut`은 바꾸지 않는다(UE도 `ProjectionMode`를 섞지 않는다 — 나가는 쪽 값).

### 37.3 view target 전환 blend

전환 인자 `ViewTargetBlend`(UE `FViewTargetTransitionParams`):

| 필드 | 기본 | 뜻 |
|---|---|---|
| `blendTime` | 0 | 초. 0 이하·비유한이면 바로 바꾼다(+inf는 비율이 NaN이 된다) |
| `blendFunction` | `Cubic` | `Linear`·`Cubic`·`EaseIn`·`EaseOut`·`EaseInOut`·`PreBlended` |
| `blendExp` | 2 | `EaseIn`·`EaseOut`·`EaseInOut`의 지수. 양의 유한 값이 아니면 2로 두고 Warning |
| `lockOutgoing` | 거짓 | 참이면 나가는 대상은 전환 시작 때(직전 프레임) view에 고정한다 |

**대상 확인**(UE `CheckViewTarget` — `PCM:1573–1583`): 대상이 없거나 파괴 대기면 소유 PlayerController가 조종하는 살아 있는 Pawn, 없으면 PlayerController로 바꾼다(칸 기본값을 둔다). 상태만 고치고 hook은 내지 않는다 — hook은 아래 맞추기에서만 난다. `SetViewTarget` 처음과 `UpdateCamera` 시작(두 칸 모두)에서 한다. 관전 중 PlayerState 따라가기는 없다(37.7절 차이 3항).

**`ViewTarget()`**: 전환 중이면 도착 대상, 아니면 지금 대상이다(UE `GetViewTarget` — `PCM:244–260`).

**`SetViewTarget(target, blend = {})`**(UE `SetViewTarget` — `PCM:119–202`):

1. null이면 소유 PlayerController다. 지금 대상·도착 대상을 확인한다.
2. 도착 대상이 있고 그것과 같으면 아무것도 하지 않는다(인자도 저장하지 않는다).
3. 대상이 지금 대상과 다르거나, 전환 중이고 **진행 중 전환의** `lockOutgoing`(앞 호출에서 저장한 인자)이 참이면:
   - 새 `blendTime > 0`: 나가는 view를 직전 프레임 고정 view(37.6절)로 두고, 남은 시간 = `blendTime`, 도착 대상 = 새 대상. 이미 전환 중이었으면 나가는 대상은 처음 나가던 대상 그대로다(UE와 같다 — 새 인자의 `lockOutgoing`이 아니면 다음 갱신에서 그 대상의 view로 다시 계산된다).
   - 아니면 지금 대상 = 새 대상, 전환을 버린다.
   - 대상 칸이 바뀌면 그 칸 view의 `fov`·`aspectRatio`·`constrainAspectRatio`를 37.2절 기본으로 둔다(UE `AssignViewTarget`).
4. 대상이 지금 대상과 같으면(그리고 3이 아니면) 진행 중 전환만 버린다.
5. 새 인자를 저장한다 → view target hook을 맞춘다(아래). 2에서 돌아갈 때도 1의 확인이 칸을 바꿨으면 맞춘다.

modifier 안(`UpdateCamera`·`ProcessViewRotation` 중)에서 부르면 상태만 바꾸고 hook은 그 갱신·처리 끝에서 맞춘다. 도착 대상 계산 중에 대상이 바뀌면 그 갱신의 결과는 지금 칸 view이고 완료 판정을 하지 않는다(바뀐 상태는 다음 갱신부터). EndPlay에 들어선 뒤의 호출은 Warning과 함께 무시한다(Become의 짝 End를 낼 수 없다).

**view target hook**(Actor 사용자 hook `OnBecomeViewTarget(controller)`·`OnEndViewTarget(controller)` — UE `BecomeViewTarget`·`EndViewTarget`, ERD101): 대상 집합 = {지금 대상, 도착 대상}이다. `CameraDirector`는 Become을 받고 아직 End를 받지 않은 Actor 목록을 지니고, 상태를 다 정한 **뒤** 그 목록을 대상 집합에 맞춘다 — 빠진 것에 End(지금 → 도착 칸 순), 새로 든 것에 Become(같은 순). 그래서 한 Actor의 Become·End는 늘 짝이다(UE는 짝이 맞지 않는다 — 37.7절 차이 8항). hook 안에서 `SetViewTarget`을 다시 부르면 상태만 바꾸고 돌아오고, 바깥의 맞추기 반복이 바뀐 집합까지 맞춘다(마지막 호출이 이긴다). 파괴된(파괴 대기 포함) Actor는 hook 없이 목록에서 뺀다. `CameraDirector`가 끝날 때(EndPlay) 이유가 `Destroyed`(PlayerController 파괴·Logout)면 목록에 남은 살아 있는 Actor에 End를 내고, World·Level이 끝나는 이유(`LevelTransition`·`RemovedFromWorld`·`Quit`·`TryoutEnded`)면 내지 않는다(그 Actor들도 함께 끝난다 — 짝 보장의 유일한 예외).

**`UpdateCamera(dt)`**(UE `DoUpdateCamera` — `PCM:881–1007`):

0. 두 칸을 확인하고 hook을 맞춘다. hook이 상태를 바꿨으면 확인부터 다시 한다(바뀌지 않을 때까지 — 계산은 정해진 상태로만 한다).
1. 전환이 없거나 진행 중 전환의 `lockOutgoing`이 거짓이면 지금 대상의 view를 계산한다(기본값 → 20.6절 순서 → modifier 37.4절). `lockOutgoing`이면 나가는 view는 전환 시작 때 둔 값 그대로다.
2. 전환 중이면 남은 시간에서 `dt`를 빼고 도착 대상의 view를 계산한다(같은 순서).
   - 남은 시간 > 0: `t = (blendTime − 남은 시간) / blendTime`, 비율 `p`는 함수별로 `Linear t`, `Cubic CubicInterp(0, 0, 1, 0, t)`(= 3t² − 2t³), `EaseIn t^exp`, `EaseOut t^(1/exp)`(UE 그대로 — `MU` `InterpEaseOut`과 다르다), `EaseInOut InterpEaseInOut(0, 1, t, exp)`, `PreBlended 1`. 결과 = 나가는 view.Blend(도착 view, p).
   - 아니면 도착 대상을 지금 대상으로 하고 전환을 끝낸다. 결과 = 도착 view.
3. fade를 진행한다(37.5절).
4. 고정용 view(37.6절)를 이 결과로 둔다 → `cameraCut`을 표지 값으로 덮는다 → `OnUpdateView(result)` → 결과와 직전 프레임 view를 갱신한다.
5. 전환이 끝났으면 `blendCompleted` 이벤트 → hook을 맞춘다(나가던 대상이 집합에서 빠져 End, modifier 안 `SetViewTarget`이 바꾼 집합도). 이 hook이 대상을 바꾸면 이번 결과는 그대로 두고 다음 `UpdateCamera`에 반영된다.

`OnUpdateView`는 20.6절 사용자 hook이고 blend·modifier 뒤 마지막에 부른다(UE에는 없다 — UE는 `UpdateViewTarget`·`ModifyCamera` 재정의로 한다. 기존 계약 유지). 고정용 view는 `OnUpdateView` 전 값이라 전환 시작 때 hook이 두 번 적용되지 않는다.

**PlayerController 쪽**(UE `SetViewTargetWithBlend`·`bAutoManageActiveCameraTarget`): `SetViewTargetWithBlend(target, blend)`는 CameraDirector에 넘긴다. `autoManageActiveCameraTarget`(기본 참)이면 Possess는 `SetViewTarget(pawn)`, UnPossess는 `SetViewTarget(자신)`이다(즉시 전환 — hook이 난다). 거짓이면 view target을 건드리지 않는다. 카메라 Component의 `AutoActivateForPlayer`로 view target을 찾는 것(UE `FindAutoActivateViewTarget`)은 없다(차이 3항).

### 37.4 camera modifier

`CameraModifier`(UE `UCameraModifier`)는 `CameraDirector`가 소유하는 C++ 다형 클래스다(ERD98).

| 필드 | 기본 | 뜻 |
|---|---|---|
| `priority` | 127 | 0–255. 작을수록 먼저 적용된다 |
| `exclusive` | 거짓 | 참이면 같은 priority의 modifier가 이미 있을 때 이 modifier의 추가를 거부한다 |
| `alphaInTime`·`alphaOutTime` | 0 | 켜질 때·꺼질 때 alpha가 0↔1을 가는 시간(초) |
| `alpha` | 0 | 현재 가중치(읽기 전용). 새 modifier는 0에서 시작한다 |

규칙(UE `CMod`·`PCM:287–307`·`559–603`·`1429–1441`):

- `AddCameraModifier(UniquePtr<CameraModifier>)`: priority 순서로 넣는다 — 같은 priority면 이미 있는 것 **앞**이다(UE `NewModifier->Priority <= M->Priority`에서 멈춘다). 새 modifier가 `exclusive`이고 같은 priority가 있으면 `AlreadyExists`(이미 있는 exclusive가 exclusive 아닌 새 modifier를 막지는 않는다 — UE와 같다). null이면 `InvalidArgument`. 성공하면 소유를 넘겨받고 그 포인터를 돌려준다(`CameraDirector`가 끝나거나 제거될 때까지 유효). `AddNewCameraModifier<T>(args…)`는 만들어서 넣는다. 추가 뒤 `OnAdded()` hook(UE `AddedToCamera`).
- `RemoveCameraModifier(modifier)`: 목록에서 빼고 파괴한다(없으면 거짓). 순회 중이면 파괴는 순회가 끝난 뒤다.
- 순회(적용·시점 처리)는 순회 시작 때 목록의 사본을 돈다(UE `ForEachCameraModifier`). 순회 중 제거한 modifier도 사본 뒤쪽이면 이번 순회에서 불리고, 순회 중 추가한 것은 다음 순회부터다. 시점 처리도 같은 규칙이다(UE는 실제 목록을 index로 돈다 — 차이 9항).
- `EnableModifier()`·`DisableModifier(immediate = false)`·`ToggleModifier()`: immediate면 바로 꺼진다(alpha는 그 값 그대로 남는다 — 다시 켜도 그 값에서 간다, UE와 같다). 아니면 꺼짐 대기 — alpha가 0이 되면 꺼진다. 꺼진 modifier는 적용·시점 처리에서 빠진다(alpha도 갱신하지 않는다).
- alpha 갱신(UE `UpdateAlpha`): 목표 = 꺼짐 대기면 0, 아니면 1. 시간 = 목표 0이면 `alphaOutTime`, 아니면 `alphaInTime`. 시간 ≤ 0이면 목표로 바로, 아니면 `dt / 시간`씩 넘치지 않게 간다.
- 적용(view target view 계산 끝, UE `ApplyCameraModifiers`): 켜진 것마다 `ModifyCamera(dt, view)`. 기본 구현은 alpha 갱신 → `OnModifyCamera(dt, view)`(사용자 hook) → 꺼짐 대기이고 alpha ≤ 0이면 꺼짐, 거짓(다음으로)이다. 참을 돌려주면 뒤 modifier를 건너뛴다. alpha로 결과를 섞는 것은 파생 클래스 몫이다(UE 기본도 섞지 않는다). view target 둘(전환 중)이면 둘 모두에 적용된다(UE와 같다 — alpha가 한 프레임에 두 번 간다).
- `ProcessViewRotation(viewTarget, dt, rotation, deltaRotation)`: 37.5절 시점 처리에서 부른다. `viewTarget`은 지금(나가는) 대상이다(UE `ViewTarget.Target`). 참이면 멈춘다. 기본은 거짓.
- modifier는 `Director()`로 소유 `CameraDirector`의 핸들을, `GetWorld()`로 그 World를(추가 전에는 null 핸들·null), `ViewTarget()`으로 `CameraDirector::ViewTarget()`(도착 대상 우선)을 본다. Director 본체는 `GetWorld()->With<CameraDirector>(Director(), …)`로 빌려 쓴다. modifier는 `ROCKS_NATIVE` 목록(`modifiers_`)이 값으로 담으므로 Object 파생 포인터를 들 수 없다(RMC2205 — GC가 추적하지 않는 강한 참조). 그래서 소유자를 날 포인터 대신 핸들로 들고, World(Object 아님)는 빌린 포인터로 든다.
- 수명: modifier는 World 객체가 아니다. `CameraDirector`의 EndPlay에서 목록을 비우며 파괴되고(제거와 같이 hook 없음), 소멸자에서는 World를 부르지 않는다.

#### 37.4.1 후처리 층(UE `PostProcessBlendCache`)

view 하나의 후처리는 볼륨 다음에 카메라 쪽 층을 쌓아 정한다(Renderer 51.9.4절). `CameraDirector`가 그 층을 갖는다.

- **카메라 층.** `CameraView`가 view target 카메라의 숫자 설정·가중치·에셋 소스 handle을 나른다. `CameraView::Blend`는 이 셋을 건드리지 않는다(나가는 쪽 값 — UE).
- **추가 층.** `AddPostProcessLayer(settings, weight, order = Base, assetSource = {})`(UE `AddCachedPPBlend`). `order`는 카메라 앞(`Base`)·뒤(`Override`)다. 가중치가 0 이하이거나 유한하지 않으면 넣지 않고, 1을 넘으면 1이다. 메모리가 없으면 넣지 않고 한 번 경고한다.
- **순서.** `CollectPostProcessLayers(out)`는 `Base` 층 → 카메라 → `Override` 층을 넣은 순서대로 준다. 돌려준 포인터는 다음 `UpdateCamera`까지 유효하다.
- **비우는 때.** 추가 층은 `UpdateCamera`가 modifier를 적용하기 직전에 비운다(UE `ClearCachedPPBlends`). 한 프레임짜리이므로 계속 쓰려면 매 프레임 넣는다.
- **modifier.** `OnModifyPostProcess(dt, weight, settings)`(UE `ModifyPostProcess`)를 재정의하면 `Base` 층이 된다. `weight`는 0으로 시작하고, 0보다 크게 써야 층이 된다. alpha는 재정의가 직접 곱한다(UE).
- **전환.** 들어오는 카메라는 가중치 × 전환 비율의 `Override` 층이다(UE `PCM:954`). 나가는 카메라는 자기 가중치 그대로다.
- **shake.** 37.8.3절.

### 37.5 시점 입력·시점 제한·fade

**시점 입력**(UE `AddYawInput` 등 — `PC:6080–6093`·`1033–1064`): PlayerController에 `AddPitchInput`·`AddYawInput`·`AddRollInput(value)`(도)를 둔다. 시점 입력 무시 수가 0보다 크면 더하지 않는다(Controller `SetIgnoreLookInput`·`ResetIgnoreLookInput`·`IsLookInputIgnored` — 이동 입력 무시와 같은 셈, UE `IgnoreLookInput`). UE legacy 배율(`InputYawScale_DEPRECATED`)은 없다.

PlayerController Tick의 회전 갱신(UE `UpdateRotation`)이 지금의 "control rotation 그대로 FaceRotation"을 바꾼다:

1. 입력 전달 뒤 무시 수가 0보다 크면 모은 입력을 0으로 한다(UE `PostProcessInput` — `PC:2783`).
2. pause가 아니고 `IsLocalController()`면(접속한 사람의 것만 거짓 — ERD190): view = `ControlRotation()`, delta = 모은 입력. CameraDirector가 있으면 `ProcessViewRotation(dt, view, delta)`: modifier(37.4절) → `view += delta` → 시점 제한. `SetControlRotation(view)` → 조종 Pawn이 있으면 `FaceRotation(view, dt)`. Pawn이 없어도(관전·대기) control rotation은 바뀐다(UE와 같다).
3. pause여도 모은 입력을 0으로 한다(UE pause 경로 `PC:5512`·`TickActor` 끝 `PC:5688` — 재개 때 몰아 들어가지 않는다).

시점 제한(UE `LimitViewPitch`·`Yaw`·`Roll` — `PCM:1104–1120`): 축마다 `Rotator::ClampAxis(ClampAngle(angle, min, max))`. 결과는 [0, 360)이다(pitch −30은 330으로 남는다 — UE와 같다. 이 값을 읽는 Rocks 코드는 헤엄 탈출 pitch 비교 하나이고 UE `CheckWaterJump`도 같은 값을 비교한다). 편집 속성 `viewPitchMin`·`viewPitchMax`(−89.9·89.9), `viewYawMin`·`viewYawMax`(0·359.999), `viewRollMin`·`viewRollMax`(−89.9·89.9)와 setter를 둔다(UE 생성자 `PCM:58–63`). `ClampAngle`은 Core `Rotator::ClampAngle`로 더한다(UE `FMath::ClampAngle` — 범위 가운데에서 짧은 쪽으로 잰 편차를 반폭으로 자른다). XR 머리 추적 예외는 XR 단계 때다.

**fade**(UE `StartCameraFade`·`StopCameraFade`·`SetManualCameraFade` — `PCM:1386–1427`):

- 상태: `fadeEnabled`, `fadeColor`(`LinearColor`), `fadeAmount`(0–1), `fadeFrom`·`fadeTo`, `fadeTime`, `fadeTimeRemaining`, `autoAnimateFade`, `holdFadeWhenFinished`, `fadeAudio`.
- `StartCameraFade(from, to, duration, color, fadeAudio = false, holdWhenFinished = false)`: 켜고 값을 둔다, 자동 진행. `fadeAudio`면 `audioFadeChanged(fadeOut, duration)` 이벤트(fadeOut = from < to 또는 to ≈ 1).
- 진행(37.3절 3단계): 켜져 있고 자동 진행이면 `remaining = max(remaining − dt, 0)`, `fadeTime > 0`이면 `amount = from + (1 − remaining/fadeTime)(to − from)`. hold가 아니고 remaining ≤ 0이면 `StopCameraFade`.
- `StopCameraFade()`: 켜져 있으면 `amount = to`로 끝내고 끈다.
- `SetManualCameraFade(amount, color, fadeAudio)`: 켜고 값을 그대로 둔다(자동 진행 없음, remaining 0).
- 읽기: `FadeEnabled()`·`FadeAmount()`·`FadeColor()`. 화면 합성은 렌더러가 이 값을 읽을 때(차이 4항). 오디오 음량 적용(UE `ApplyAudioFade`)은 오디오 연결 때다(차이 5항).

### 37.6 직전 프레임 view·camera cut

- `HasView()`는 `UpdateCamera`가 한 번이라도 돌았는지다(UE `GetCameraCacheTime() > 0`).
- `View()`는 이번 프레임 결과, `LastFrameView()`는 그 앞 결과다(UE `CameraCachePrivate`·`LastFrameCameraCachePrivate`, `FillCameraCache` — `PCM:1047–1063`). 같은 프레임(`GameClock::FrameIndex`)에 두 번 갱신하면 직전 값은 앞 프레임 것을 지킨다(UE는 World 시간으로 같은 판정).
- 전환 시작의 나가는 view는 직전 갱신의 고정용 view(`OnUpdateView` 전 값, 37.3절 4단계)다. `UpdateCamera`를 한 번도 하지 않았으면 기본값(원점)이다(UE와 같다).
- `SetCameraCutThisFrame()`(UE `SetGameCameraCutThisFrame`): 표지를 세운다. 다음 `UpdateCamera`가 결과 `cameraCut`에 옮기고 표지를 내린다(ERD99). view target 전환 자체는 cut을 세우지 않는다(UE와 같다 — 순간 이동처럼 필요한 쪽이 부른다).
- 일시 정지한 World는 `UpdateCamera`를 부르지 않는다. 그동안 `OutputView()`는 지난 view를 `cameraCut`을 내린 채 돌려준다. 화면은 계속 그려지므로, 내리지 않으면 프레임마다 끊긴 것으로 보아 잔상 누적과 노출이 다시 시작된다.

- **화면용 시점.** 디버그 카메라처럼 게임은 그대로 두고 화면만 다른 자리에서 볼 때 쓴다. `SetOutputOverride(view)`로 두고 `ClearOutputOverride()`로 뺀다. 화면을 그리는 쪽은 `OutputView()`를 읽는다. 두지 않았으면 `View()`와 같다. 두거나 뺀 프레임과 다음 프레임에는 `cameraCut`이 참이다. 둔 동안 `LodDistanceFactor()`와 `CollectPostProcessLayers()`도 그 시점의 것이고, 화면을 그리는 쪽은 fade를 적용하지 않는다(`HasOutputOverride()`). `View()`와 `PlayerViewPoint`는 바뀌지 않는다. 까닭은 [게임플레이 디버거 5.3절](../GameplayDebugger/05-CameraAndGameUi.ko.md)에 있다.

### 37.7 UE와 다른 점

1. modifier는 UObject가 아니라 소유되는 C++ 객체다. `FindCameraModifierByClass`·기본 modifier 목록(`DefaultModifiers` 클래스 배열)은 없다 — 추가가 돌려준 포인터를 호출자가 지닌다. 스크립트 modifier는 Sparks 클래스 확장(EI) 때 리플렉션 객체로 넓힌다(ERD98).
2. (해소 — 37.4.1절) modifier 후처리와 view target 후처리 blend가 있다.
3. 네트워크(client side camera update·`ClientSetViewTarget`·서버 view 보고), 관전 PlayerState 따라가기, photography mode, 색 배율 보간(`ColorScale`), anim camera, `LockedFOV`(`SetFOV`·`GetFOVAngle`), 전역 view target 변경 알림(`ViewTargetChangedDelegate`), 카메라 Component 자동 활성(`AutoActivateForPlayer`), 디버그 표시는 없다. 네트워크·관전은 전용 서버 단계, 자동 활성은 플레이어 여럿(split-screen) 때다.
4. fade는 값만 둔다. 화면에 색을 덮는 것은 렌더러 연결 때다(지금 렌더 세션 요청 없음).
5. `fadeAudio`는 이벤트만 낸다. 오디오 장치 음량(UE `FAudioDevice::SetTransientPrimaryVolume`)은 오디오 세션과 엮을 때다.
6. camera cut은 렌더 소비 뒤가 아니라 다음 `UpdateCamera`에서 view로 옮긴다. 같은 프레임 `CameraUpdate` 단계 뒤(PostUpdate 등)에 세운 표지는 다음 프레임 view에 붙는다(UE는 그 프레임 렌더에 들어간다 — ERD99).
7. `OnUpdateView` hook은 Rocks에만 있다(20.6절 기존 계약). 전환 고정 view는 hook 전 값이다.
8. view target hook은 늘 짝이 맞고 상태를 다 정한 뒤 부른다. UE는 첫 blend의 임시 칸 채우기(`PCM:148–151`) 때문에 전환 취소·전환 중 즉시 전환에서 End만·Become만 받는 Actor가 생기고, hook 안 재호출은 바깥 호출의 인자와 섞인다.
9. 시점 처리 순회도 사본을 돈다(UE는 실제 목록 index 순회).
10. 전환 시작의 나가는 view는 가장 최근 갱신의 hook 전 결과다. UE는 `GetLastFrameCameraCacheView`(그 한 프레임 앞 결과)를 써서 한 프레임 늦은 view에서 섞기 시작한다.
11. 재진입: modifier·hook 안에서 `UpdateCamera`·`ProcessViewRotation`을 다시 부르면 Error 로그와 함께 무시한다(UE는 정하지 않는다).
12. `blendCompleted`는 이번 결과·직전 프레임 view를 갱신한 뒤에 낸다(받는 쪽이 `View()`로 도착 view를 읽는다). UE는 fade 진행·캐시 갱신 전에 낸다.
13. shake 시작은 인스턴스 포인터가 아니라 `CameraShakeHandle`(Director 안 번호)을 돌려준다. 인스턴스는 끝나면 파괴되므로 낡은 핸들은 무시된다(UE는 GC가 붙든 UObject — 끝난 인스턴스에 `StopShake`면 ensure).
14. shake 정의는 패턴 목록 하나다 — 둘 이상이면 Composite 하나이고 Composite 중첩은 없다(펼친 목록과 결과가 같다). 사용자 패턴은 native 클래스를 `StartCameraShakePattern`으로 넘긴다(UE는 사용자 패턴을 정의 안 subobject로 둔다).
15. 사용자가 shake modifier를 지우면 shake API는 WrongContext다. UE는 `CachedCameraShakeMod`를 계속 써서 목록에 없는 modifier에 shake가 쌓인다(적용되지 않는다).
16. shake 난수는 shake modifier마다 고정 seed의 `RandomStream`이다(`SetRandomSeed`로 바꾼다 — 재현 가능). UE는 전역 `FMath::FRand`·`RandHelper`다.
17. 끝난 shake 인스턴스를 재사용하는 풀(UE 종류마다 5개 — `SaveShakeInExpiredPool`)은 없다. 시작마다 할당한다(결과는 같다).
18. shake 진동자 offset·결과는 double이다. UE는 float(Perlin 입력만 float로 넘긴다).
19. 정의별 정지(`StopAllInstancesOfCameraShake`)는 같은 정의만 멈춘다. UE `RemoveAllCameraShakesOfClass`는 `IsChildOf`로 하위 shake 클래스도 멈춘다(정의에 상속이 없다).
20. shake 갱신 중 시작·즉시 정지가 정해져 있다: 새 shake는 다음 프레임부터 갱신되고 즉시 정지한 것은 갱신 뒤 정리된다. 사용자 패턴 Start·Stop·Teardown 안 재진입도 같다 — 즉시 정지한 것은 가장 바깥 호출이 끝날 때 정리되고, 그 안에서 shake modifier를 지우면 파괴는 실행 중인 호출이 끝난 뒤다(`CameraModifier::IsInUse` — Director API 호출 끝이나 다음 갱신 정리 때, shake modifier를 직접 불러도 같다). UE는 범위 순회 중 배열을 바꿔 정하지 않는다.
21. 사용자 패턴(`StartCameraShakePattern`)은 single instance를 보지 않는다. UE는 single instance 클래스를 사용자 초기화로 시작하면 재생 중인 것을 즉시 멈추고 새로 만든다(사용자 패턴에 종류가 없다).
22. 분할 화면 배율(UE `SplitScreenShakeScale` 0.5)은 없다 — 분할 화면이 생길 때 더한다.
23. 렌즈 값은 double이다(UE float). 센서 종횡비는 저장하지 않고 계산한다(UE `SensorAspectRatio`는 저장된 파생 값 — `RecalcSensorAspectRatio`).
24. 렌즈 계산에 overscan(UE `Overscan`·`AsymmetricOverscan`·`bCropOverscan`)이 없다 — `CameraComponent`에 overscan이 생길 때 더한다(지금은 배율 1과 같다).
25. mm → cm는 0.1 고정이다(Rocks 단위는 cm 고정 — UE는 WorldSettings `WorldToMeters`로 바꿀 수 있다). 프리셋에 표시 이름(UE `FNamedFilmbackPreset::DisplayName`)이 없다 — 편집기 프리셋 고르기(Strata)가 생길 때 `Text`로 더한다. 추적 초점 대상은 같은 World의 `WeakObjectRef<Actor>`다(UE `TSoftObjectPtr`). 초점 디버그 그리기(초점 면·추적 점)는 디버그 그리기 때다.
26. (해소 — 37.4.1절) 렌즈 값은 카메라 후처리 설정이고, 전환 중에는 후처리 층으로 섞인다.
27. 초점 보간 재설정의 처음 값은 참이다(생성·로드 모두 첫 view에서 바로 맞춘다). UE는 실행 중 생성한 카메라만 0에서 보간해 끌려온다.
28. shake 원천에 single instance 정의를 넣어도 거부하지 않는다(재시작이 원천을 옮긴다 — UE 실행 중과 같다). UE 편집기는 넣는 순간 되돌린다(`PostEditChangeProperty`) — 편집 검사는 Strata 편집 메타 때.
29. shake 원천의 정의는 Component 안 값이다(종류 = 그 Component 필드 주소 — ERD102). UE는 shake 클래스라 원천 둘이 같은 클래스면 같은 종류다. 에셋 형식이 생기면 에셋 참조로 바꾼다.
30. 원천을 잃은 shake(원천이 사라졌거나 다른 종류)는 그 프레임에 갱신하지 않고 Stop 없이 정리된다(Teardown만). UE는 원천이 무효인 프레임에 감쇠 없이 한 번 더 갱신한 뒤 삭제 단계에서 지운다(`CMS:96–101·129` — 마지막 한 프레임이 전체 세기다). 원천 Component가 정리될 때는 그 전에 즉시 정지가 간다(UE `EndPlay`).
31. 시네마틱 카메라의 생성 값은 코드 기본값(UE `BaseEngine.ini` 기본 프리셋 값 — 16:9 Digital Film·Universal Zoom·No Crop·35 mm·f/2.8)이다. 프로젝트가 기본 프리셋 이름을 바꿔도 생성자에는 걸리지 않는다(Component 생성자는 설정을 읽을 수 없다 — 읽은 값이 저장 값을 덮지 않게) — `ApplyDefaultPresets()`를 부르는 쪽(편집기 배치·스폰 코드)이 건다. UE는 생성자가 `UCineCameraSettings`를 읽는다.
32. 시네마틱 카메라의 렌즈 시야각·종횡비는 view에만 쓰고 저장된 `fieldOfView`·`aspectRatio`는 그대로다(`fieldOfView` 속성 범위 [5, 170] 밖 값이 생긴다 — 1000 mm면 약 1.4도). 렌즈 값은 `HorizontalFieldOfView()`·`LensAspectRatio()`로 읽는다. UE `RecalcDerivedData`는 둘 다 저장 필드에 넣는다(`CCC:537–539`).
33. 시네마틱 카메라의 `SetFieldOfView` 재정의는 (0, 180)을 받아 `FocalLengthForFieldOfView`로 초점 거리를 바꾸고 바로 렌즈 범위로 자른다(다른 setter와 같다). UE 재정의(`CCC:258–273`)는 자르지 않아 다음 view에서야 잘린다.
34. 시네마틱 카메라 setter·프리셋 걸기·`SetCustomNearClippingPlane`은 잘못된 값을 InvalidArgument로 거부하고, `GetCameraView`는 속성으로 들어온 잘못된 값이면 Error 로그와 함께 기본 view만 낸다. UE는 검사 없이 받는다(`CCC:645–679`).

### 37.8 camera shake(CR29b)

UE `UCameraShakeBase`(`CSB` = `Engine/Source/Runtime/Engine/Private/Camera/CameraShakeBase.cpp`), `UCameraModifier_CameraShake`(`CMS` = `…/Private/Camera/CameraModifier_CameraShake.cpp`), 패턴은 플러그인 EngineCameras(`EC` = `Engine/Plugins/Cameras/EngineCameras/Source/EngineCameras/Private/Shakes/`)다. 형식은 `Gameplay/Camera/Shakes/`에 클래스당 파일로 둔다.

#### 37.8.1 정의 데이터(리플렉션 struct)

- `CameraShakePlaySpace`(enum — UE `ECameraShakePlaySpace`): `CameraLocal`(기본), `World`, `UserDefined`.
- `CameraShakeOscillator`(struct — UE `FWaveOscillator`·`FPerlinNoiseShaker`): `amplitude`(1), `frequency`(1), `initialOffset`(`WaveOscillatorOffset::Random`·`Zero`, 기본 Random — Wave만 쓴다).
- `CameraShakePatternSettings`(struct — UE `USimpleCameraShakePattern`·`UWaveOscillatorCameraShakePattern`·`UPerlinNoiseCameraShakePattern`의 값): `kind`(`CameraShakePatternKind::WaveOscillator`·`PerlinNoise`, 기본 PerlinNoise), `duration`(1초, 0 이하면 무한 — UE `Duration > 0`), `blendInTime`·`blendOutTime`(0.2), `locationAmplitudeMultiplier`·`locationFrequencyMultiplier`(1), 진동자 `x`·`y`·`z`, `rotationAmplitudeMultiplier`(0 — UE 생성자 "위치만 흔든다")·`rotationFrequencyMultiplier`(1), 진동자 `pitch`·`yaw`·`roll`, 진동자 `fov`(진폭 0 — UE 생성자). 기본값은 UE 기본값이다.
- `CameraShakeDefinition`(struct, 할당자를 받는다 — UE shake 클래스 하나): `singleInstance`(거짓 — UE `bSingleInstance`), `patterns`(`Array<CameraShakePatternSettings>`). 패턴이 하나면 UE root 패턴 하나, 둘 이상이면 UE `UCompositeCameraShakePattern`(자식 순서대로)이다. 비면 시작을 거부한다(InvalidArgument).
- 정의의 주소가 shake 종류다(UE `ShakeClass` — single instance·종류별 정지가 비교한다). 정의는 그 정의로 시작한 shake가 끝날 때까지 살아 있어야 한다(ERD102). 시작 때 패턴 값을 복사하므로 그 뒤 정의 값을 바꿔도 이미 시작한 shake는 바뀌지 않는다(UE CDO 값 복사와 같다).

#### 37.8.2 패턴 실행(native 다형 클래스)

- `CameraShakePattern`(UE `UCameraShakePattern`): `Info()`(길이 종류 Fixed·Infinite·Custom과 초, blend in·out — UE `FCameraShakeInfo`), `Start(params)`(재시작 여부, 길이 덮어쓰기, 난수 — UE `FCameraShakePatternStartParams`), `Update(params, result)`(dt, 배율, 지금 view, 재생 공간, 후처리 층을 받을 `director` — UE `FCameraShakePatternUpdateParams`), `Scrub(params, result)`(절대 시간), `IsFinished()`, `Stop(immediately)`, `Teardown()`. 결과(UE `FCameraShakePatternUpdateResult`)는 위치·회전·fov 오프셋과 표지(`ApplyAsAbsolute`·`SkipAutoScale`·`SkipAutoPlaySpace`)다. 사용자 패턴은 이 클래스를 상속해 `StartCameraShakePattern`으로 넘긴다(UE 사용자 패턴 클래스·`Initializer` 경로 — 37.8.5).
- `CameraShakeState`(UE `FCameraShakeState` — `CSB:58–200`): 시작·blend·길이 상태. `Start(info, 길이 덮어쓰기)`: 길이 덮어쓰기는 늘 Fixed 길이다(무한 패턴도 유한이 되고 0 이하면 첫 갱신에서 끝난다 — UE `CSB:73–76`). 재생 중 재시작이면 세 경우다 — blend out 중이었으면 빠진 비율만큼 blend in을 앞당기고(`BlendIn × (1 − 지난 out / BlendOut)`), 앞 shake에 blend out이 없었으면 blend in을 건너뛰고(바로 1), blend out이 있지만 아직 그 단계 전이었으면(전체 가중치·blend in 중) blend in을 0부터 다시 한다(가중치가 한 번 떨어진다 — UE와 같다). `Update(dt)`는 가중치를 돌려준다: 경과 시간이 Fixed 길이 이상이면 끝(0), 남은 시간이 BlendOut보다 짧아지면 blend out 시작(지난 out 시간 = `BlendOut − 남은 시간`), blend in 중이면 `in / BlendIn`, blend out 중이면 `1 − out / BlendOut`(다 빠지면 끝 0)을 곱한다. `Stop(immediately)`: 바로이거나 blend out이 없으면 끝, 이미 blend out 중이면 그대로, 아니면 blend out을 0부터 시작. `Scrub(t)`는 처음부터 `t`만큼 한 번에 Update한다. Custom 길이는 경과 시간으로 끝내지 않는다(UE `HasDuration`은 Fixed만).
- `OscillatorCameraShakePattern`(UE Wave·Perlin 패턴 — `EC/WaveOscillatorCameraShakePattern.cpp`·`PerlinNoiseCameraShakePattern.cpp`, 바탕 `SimpleCameraShakePattern.cpp`): 설정 하나로 만든다. `Info`: duration > 0이면 Fixed, 아니면 Infinite. `Start`: 상태 시작, 재시작이 아니면 처음 offset을 정한다 — Wave는 진동자마다 `initialOffset` Random이면 `[0, 2π)` 난수·Zero면 0, Perlin은 모든 진동자 `[0, 254]` 정수 난수(UE `RandHelper(255)`). `Update`: 진동자마다 `진폭 × 배율`이 0이 아니면 offset을 `dt × 주파수 × 주파수 배율`(Wave는 `× 2π`)만큼 나아가 `진폭 × 배율 × sin(offset)`(Perlin은 `PerlinNoise1D(offset)`) — 0이면 offset도 멈추고 0. fov 진동자는 배율 1. 결과에 상태 가중치를 곱한다. `Scrub`: offset을 처음 값으로 되돌리고 절대 시간으로 Update. `IsFinished`는 상태가 끝났는지, `Teardown`은 상태 초기화다.
- `CompositeCameraShakePattern`(UE `UCompositeCameraShakePattern` — `EC/CompositeCameraShakePattern.cpp`): 자식 패턴 목록. `Info`: 자식 가운데 Infinite가 있으면 Infinite, 아니면 가장 긴 길이(Custom이 있으면 Custom). `Update`: 끝나지 않은 자식마다 지금 작업 view로 Update하고, 그 뒤에도 끝나지 않았으면 결과를 작업 view에 적용한다(37.8.3 — 배율·pitch 제한·재생 공간 모두 자식마다). 결과는 작업 view 값의 절대 적용이다. `Scrub`은 끝난 자식도 부르고 자식에게는 원래 view를 넘긴다(UE와 같다). 모든 자식이 끝나면 끝, `Stop`·`Teardown`은 모든 자식에게 넘긴다.
- 정의의 패턴이 둘 이상이면 Composite 하나에 담는다. 중첩 Composite는 없다 — 자식을 순서대로 같은 작업 view에 적용하므로 펼친 목록과 결과가 같다(37.7절 14항).

#### 37.8.3 shake 인스턴스(`CameraShake` — UE `UCameraShakeBase`)

- 값: root 패턴(소유), 정의 주소(종류 — 사용자 패턴이면 null), 배율(`shakeScale`), 재생 공간, 사용자 공간 회전, 활성 표지, 핸들.
- `Start(scale, playSpace, userRotation, 길이 덮어쓰기)`(UE `StartShake` — `CSB:316–345`): 값을 두고, 이미 활성이면 재시작으로 root `Start`를 부른다. 사용자 공간 회전은 UserDefined일 때만 쓴다(아니면 단위).
- `UpdateAndApply(dt, alpha, view)`(UE `UpdateAndApplyCameraShake`): 활성이 아니면 아무것도 하지 않는다. 배율 = `shakeScale × alpha`로 root를 Update하고, 그 뒤 끝나지 않았으면 결과를 적용한다. `ScrubAndApply(t, alpha, view)`는 같은 흐름의 Scrub이다(UE 공개 API — 부르는 곳은 Sequencer·편집기 미리보기 때 생긴다).
- 결과 적용(UE `ApplyResult` — `CSB:420–470`): 절대 표지가 없으면 (1) `SkipAutoScale`이 없을 때 위치·회전·fov에 배율을 곱하고, (2) pitch 제한 — `ClampAngle(NormalizeAxis(view pitch) + NormalizeAxis(오프셋 pitch), −89.9, 89.9) − NormalizeAxis(view pitch)`, (3) `SkipAutoPlaySpace`가 없을 때 재생 공간을 적용해 절대 값으로 바꾼다. 절대면 view 위치·회전·fov를 결과로 바꾸고, 아니면 더한다.
- 재생 공간(UE `ApplyPlaySpace`·`FCameraAnimationHelper::ApplyOffset`): CameraLocal은 위치 = view 위치 + view 회전으로 돌린 오프셋, 회전 = view 회전 · 오프셋 회전(카메라 로컬에서 먼저 돈다 — UE `OffsetRot * CameraRot`). World·UserDefined는 공간 회전 `U`(World는 단위)로 위치 = view 위치 + `U`로 돌린 오프셋, 회전 = `U · 오프셋 · U⁻¹ · view 회전`(오프셋을 공간 축에서 월드에 건다 — UE 행렬식과 같다). fov = view fov + 오프셋 fov. 곱은 `Quaternion` 곱(오른쪽이 먼저 — `Rotator::ToQuaternion`으로 바꿔 곱하고 `TryFromQuaternion`으로 되돌린다)이다. 회전 오프셋이 0이어도 view 회전이 왕복하므로 각 표기가 바뀔 수 있다(yaw 270 → −90 — UE 행렬 왕복과 같다). 되돌리기가 실패하면(단위 회전의 곱이라 일어나지 않는다) 회전 오프셋만 버리고 Warning이다.
- **후처리**(UE `FCameraShakeUpdateResult::PostProcessSettings`): 결과의 `postProcessBlendWeight`(기본 0)가 0보다 크면 배율을 곱해 `CameraDirector`의 `Override` 층으로 넣는다. director 없이 부르면(단독 미리보기) view의 후처리 자리에 넣는다. Composite는 자식에게 director를 그대로 넘긴다. UE의 Composite `Scrub`은 카메라 관리자를 넘기지 않아 자식 후처리가 사라진다 — Rocks는 `Update`와 `Scrub`이 같은 결과를 낸다(이름 붙인 차이).
- `Stop(immediately)`(UE `StopShake`)는 root에 넘긴다. `Teardown`은 root를 정리하고 활성을 끈다. `IsFinished`는 root가 끝났는지다.

#### 37.8.4 shake modifier(`CameraShakeModifier` — UE `UCameraModifier_CameraShake`)

- `CameraDirector`가 `OnFrameworkPostAwake`(UE `PostInitializeComponents`의 `DefaultModifiers` — `PCM:74·666`)에 `CameraModifier` 목록에 더한다(priority 127 — UE 기본). 같은 priority면 나중에 더한 것이 앞이므로(37.4절) 뒤에 더한 사용자 modifier 127은 shake보다 먼저 적용된다(UE와 같다). Director는 이 modifier 포인터를 캐시로 들고 `RemoveCameraModifier`가 그것을 지우면 바로 비운다(파괴가 순회 뒤로 미뤄져도). 지운 modifier가 실행 중이면(`IsInUse` — 기본 거짓, shake modifier는 사용자 패턴 코드로 들어간 호출 중 참) 파괴는 미뤄지고, 미룬 것의 정리(갱신·회전 처리 끝, shake API 호출 끝)는 실행 중인 것을 남긴다. 사용자가 `AddNewCameraModifier<CameraShakeModifier>`로 따로 더한 것은 shake API와 이어지지 않는다(직접 쓰는 modifier다). 만들지 못하면(할당 실패) Spawn 실패다. 사용자가 `RemoveCameraModifier`로 지우면 shake API는 WrongContext다(UE는 지워진 캐시 포인터를 계속 쓴다 — 37.7절 15항).
- 활성 shake 목록(시작 순서), 결정적 난수(`RandomStream` — 37.7절 16항, `SetRandomSeed`).
- `OnModifyCamera`(UE `ModifyCamera` — `CMS:68–140`): alpha가 0 이하면 아무것도 하지 않는다(shake가 멈춘다). 아니면 시작 순서대로 `UpdateAndApply(dt, alpha, view)`, 그 뒤 끝난 shake를 뒤에서부터 정리(`Teardown`)·제거한다. 참을 돌려주지 않는다(뒤 modifier를 막지 않는다). view target 전환 중에는 modifier가 지금·도착 대상 view에 한 번씩 적용되므로(37.4절) shake 시간이 한 프레임에 두 번 간다(`lockOutgoing`이면 한 번 — UE와 같다). 갱신 중 시작한 shake는 다음 프레임부터 갱신되고(목록 끝에 붙는다), 갱신 중 즉시 정지한 shake는 끝난 것으로 정리 단계가 지운다.
- 시작(UE `AddCameraShake` — `CMS:160–245`): 정의가 `singleInstance`이고 같은 정의의 활성 shake가 있으면 그것을 재시작(`Start(scale, playSpace, userRotation)` — 길이 덮어쓰기는 넘기지 않는다, UE와 같다)하고 그 핸들을 돌려준다. 아니면 새 인스턴스를 만들어 시작하고 목록 끝에 붙인다. 분할 화면 배율(UE `SplitScreenShakeScale`)은 분할 화면이 생길 때 더한다.
- 정지: 핸들 하나(UE `RemoveCameraShake`), 정의 하나의 모두(UE `RemoveAllCameraShakesOfClass`), 모두(UE `RemoveAllCameraShakes`). `immediately`면 정리·제거(갱신 중이면 정리 단계가), 아니면 blend out만 시작한다.

#### 37.8.5 `CameraDirector` API

- `StartCameraShake(const CameraShakeDefinition&, const CameraShakeStartParams& = {})` → `Result<CameraShakeHandle>`(UE `StartCameraShake(ShakeClass, FAddCameraShakeParams)`). `CameraShakeStartParams`: `scale`(1), `playSpace`(CameraLocal), `userPlaySpaceRotation`, `overrideDuration`·`duration`(UE `DurationOverride` — Composite면 모든 자식에 같은 덮어쓰기, 0 이하도 받는다). 오류: 패턴 없는 정의·비유한 값(InvalidArgument), shake modifier 없음·끝난 Director(WrongContext), 할당 실패.
- `StartCameraShakePattern(UniquePtr<CameraShakePattern>, params)` → `Result<CameraShakeHandle>`: 사용자 패턴(UE 사용자 패턴 클래스·`Initializer` — single instance에 걸리지 않는다). null은 InvalidArgument.
- `StopCameraShake(handle, immediately = true)`, `StopAllInstancesOfCameraShake(definition, immediately = true)`, `StopAllCameraShakes(immediately = true)`(UE 기본값 bImmediately 참). 낡은 핸들은 무시한다.
- `IsCameraShakeActive(handle)`(blend out 중은 참, 갱신 중 즉시 정지해 정리를 기다리면 거짓 — 정리 전 single instance 재시작은 그 인스턴스를 되살린다, UE 목록 항목 재시작과 같다), `SetCameraShakeScale(handle, scale)`(UE `ShakeScale` 쓰기 — 다음 갱신부터, 낡은 handle은 StaleHandle), `ShakeModifier()`(없으면 null).
- 정적 `CalcRadialShakeScale(director, epicenter, innerRadius, outerRadius, falloff)`(UE `PCM:1339`): inner < outer면 `(1 − clamp((거리 − inner) / (outer − inner), 0, 1))^falloff`(falloff 0이면 outer 밖도 1 — UE와 같다), 아니면 거리 < inner면 1·아니면 0(경계는 0). 거리는 Director의 마지막 view 위치(UE `GetCameraLocation`)다. 거리를 바로 주는 판 `CalcRadialShakeScale(distance, innerRadius, outerRadius, falloff)`도 있다.
- `CanStartCameraShake(definition)`: 정의로 시작할 수 있는지다(패턴이 하나 이상이고 모든 값이 유한하다). 에셋 검사가 쓴다.
- 정적 `PlayWorldCameraShake(world, definition, epicenter, inner, outer, falloff = 1, orientTowardsEpicenter = false)`(UE `PCM:1359`): World의 PlayerController마다 Director가 있으면 배율을 계산해 시작한다(배율 0도 시작한다 — UE와 같다). 시작하지 못한 Director는 Warning이다. `orientTowardsEpicenter`이고 Pawn이 있으면 UserDefined, 공간 회전은 `(epicenter − view 위치)`의 회전이다.
- `CameraShakeHandle`은 Director 안 증가 번호다(0 = null). UE는 인스턴스 UObject 포인터를 돌려준다(37.7절 13항).

#### 37.8.6 수명

- shake 인스턴스는 shake modifier가 `UniquePtr`로 소유하고 끝나거나 정지하면 파괴한다. Director EndPlay에서 modifier와 함께 파괴한다(ERD98). 인스턴스 풀(UE 종류마다 5개)은 두지 않는다(37.7절 17항).
- 패턴 소멸자는 World를 부르지 않는다.

#### 37.8.7 Perlin 잡음

`PerlinNoise1D`(UE `FMath::PerlinNoise1D` — 순열 256·기울기 ±k/8·5차 fade, (−1, 1))는 Core `Core/Math/PerlinNoise.h`(`math::PerlinNoise1D`)에 둔다. 오디오 잡음(AudioSystem 3.57.37절)이 쓰던 것을 옮겨 함께 쓴다(공용 모듈 — 같은 식을 두 곳에 두지 않는다).

#### 37.8.8 뒤 단계

- shake 원천은 CM15a(37.12절)다.
- 시퀀스 shake(UE `UCameraAnimationCameraShakePattern`·`USequenceCameraShakePattern` — Sequencer)와 옛 Matinee shake(`UMatineeCameraShake`·`ULegacyCameraShake`)는 Sequencer 도입 때. 디버그 그래프(`r.CameraShakeDebug`)는 디버그 그리기 때.
- shake 정의 에셋 형식은 정의 struct를 에셋으로 감쌀 때 정하고, 그때 종류 비교를 에셋 참조로 바꾼다(ERD102). 그 전에는 정의가 먼저 사라지고 같은 주소에 다른 정의가 생기면 옛 shake가 새 정의의 종류로 비교된다(계약 위반 — 알아챌 수단이 없다).

#### 37.8.9 시험

37.10절 CR29b 항목.

### 37.9 결정

| ID | 결정 | 근거 |
|---|---|---|
| ERD98 | camera modifier는 `CameraDirector`가 `UniquePtr`로 소유하는 C++ 다형 클래스다. EndPlay·제거 때 파괴하고 소멸자는 World를 부르지 않는다 | World는 Actor·Component·Level만 만든다(4.6절). modifier는 GC 그래프·직렬화가 필요 없는 실행 객체다. WorldSubsystem도 같은 모양이다 |
| ERD99 | camera cut 표지는 다음 `UpdateCamera`가 view의 `cameraCut`으로 옮기고 내린다 | 렌더러가 프레임마다 view 하나를 읽으면 같은 프레임의 결정이 그 view에 붙어 있다. 내리는 시점을 렌더러에 맡기지 않아 렌더 없이도 결정적이다 |
| ERD100 | 시점 입력·무시 수는 PlayerController·Controller에 둔다(UE와 같은 위치) | UE `AddYawInput`·`IgnoreLookInput`. 입력 액션 콜백이 부른다 |
| ERD101 | view target hook `OnBecomeViewTarget`·`OnEndViewTarget(controller)`는 Actor 사용자 hook이고 짝을 보장한다(받은 목록을 대상 집합에 맞춤, World·Level이 끝나는 EndPlay만 예외) | UE `AActor::BecomeViewTarget`·`EndViewTarget`. World는 PlayerController를 모르므로 인자는 `ObjectHandle`이다. UE의 짝 어긋남(차이 8항)은 자원을 잡고 놓는 hook에서 새는 원인이라 따르지 않는다 |
| ERD103 | 렌즈 데이터·계산·프리셋 설정은 World 모듈(`World/Camera/Lens/`)이다. 계산은 상태 없는 정적 함수(`CinematicLens`)와 초점 상태 struct로, `CinematicCameraComponent`(CM15)가 쓴다 | `CinematicCameraComponent`는 `CameraComponent`(World) 파생이라 Gameplay에 둘 수 없다. 계산을 Component 밖에 두면 Component 없이 시험하고 다른 카메라(시퀀스 등)가 같이 쓴다 |
| ERD102 | shake 종류는 정의(`CameraShakeDefinition`) 주소로 비교한다. 정의는 그 shake가 끝날 때까지 살아 있어야 한다 — 에셋 형식이 생기면 에셋 참조로 바꾼다 | UE는 shake 클래스로 single instance·종류별 정지를 한다. 에셋 전에는 정적·소유 정의 객체가 클래스 기본 객체 역할을 한다. 이름·번호 등록부를 따로 두지 않는다 |

### 37.10 시험(CR29a·CR29b)

`Gameplay/Tests/CameraDirectorTests.cpp`(12개 — 구현 끝, 전환 시험은 `SetViewTarget` 전에 `UpdateCamera`를 한 번 돌려 직전 view를 채운다):

- `CameraView::Blend`: 위치·fov 보간, 회전 짧은 쪽(yaw 170 → −170의 절반 = 정확히 180), constrain OR, projection 유지.
- 비율 함수: `t = 0.25·0.5` — Linear, Cubic 0.15625·0.5, EaseIn exp 2 0.0625, EaseOut exp 2 0.5·0.7071(√0.5), EaseInOut 0.125·0.5, PreBlended 1. `blendTime` 0 = 바로.
- 전환: 두 대상(위치가 다른 Actor) 사이 1초 Linear blend — 0.5초에 가운데, 끝에 도착·`blendCompleted` 한 번, 전환 중 `ViewTarget()`은 도착 대상, 도착 대상 재지정 무시, 지금 대상으로 되돌리면 전환 취소, `lockOutgoing`이면 나가는 대상을 움직여도 결과가 바뀌지 않는다, `OnUpdateView`가 fov를 더해도 전환 시작에 두 번 더해지지 않는다, 파괴된 대상 → 조종 Pawn, Pawn 없으면 PlayerController(전환 중 도착 대상 파괴 포함), 기본값(종횡비 1.33333).
- hook: 즉시 전환 End(옛) → Become(새), 전환 시작 Become(도착)만(나가는 대상은 아직 집합 안), 전환 끝에 나가던 대상 End(UE는 hook 없음 — `blendCompleted` 뒤), 전환 취소에 도착 대상 End, 전환 중 재지정(옛 도착 End·새 Become, 나가는 대상 hook 없음), 전환 중 즉시 전환(둘 다 End), 파괴된 대상 대체(파괴된 대상 hook 없음·Pawn Become), `autoManageActiveCameraTarget` 참의 Possess·UnPossess hook, hook 안 재호출이 이기고 짝이 맞는다(`UpdateCamera` 시작 맞추기 안 재호출 포함), Director `Destroyed` EndPlay에 End.
- modifier: priority 순서(같은 priority는 나중 것이 앞), exclusive 거부와 비대칭, null 거부, 참 반환이 뒤를 막는다, alpha in/out(`alphaInTime` 1 → 0.5초에 0.5, 전환 중에는 한 프레임에 두 번), 꺼짐 대기가 alpha 0에서 꺼진다, immediate 뒤 켜면 alpha 그대로, 순회 중 제거(사본 뒤쪽이면 이번 순회에서 불림·파괴는 끝난 뒤)·추가(다음 순회부터), 꺼진 modifier 건너뜀, `OnAdded`.
- 시점: yaw 입력 → control rotation, pitch 100 → 89.9, pitch −100 → 270.1, 무시 수(쌓인 입력도 버림), modifier `ProcessViewRotation` 참이 뒤를 막는다·사본 순회(처리 중 제거한 뒤쪽 modifier도 불림), pause 중 갱신 없고 입력도 버려진다, Pawn 없이도 control rotation 갱신, `autoManageActiveCameraTarget` 거짓이면 Possess가 view target을 바꾸지 않는다, `Rotator::ClampAngle`(Core 시험 — 감김 경계).
- fade: 1초 0 → 1 진행(0.5초에 0.5), 끝나면 꺼지고 amount 1, hold면 켜진 채, manual, stop, audio 이벤트.
- 직전 프레임 view·camera cut(표지 → 다음 view만 참).
- 회귀: 전환 중 도착 대상 계산에서 modifier가 바로 전환(완료 없음·hook은 갱신 끝), +inf `blendTime`은 바로, `blendExp` 0은 기본 지수, modifier 안 재진입 무시, `UpdateCamera` 시작 확인의 Pawn Become 안 재호출이 이긴다, 순회 중 제거한 modifier의 파괴 시점(소멸 수).

CR29b(단위는 `Gameplay/Tests/CameraShakeTests.cpp`, Director 연결은 `CameraDirectorTests.cpp`의 `CameraDirector_Shake*`·`CameraDirector_WorldShake`):

- `CameraShakeState`: blend in 0.2·out 0.2·길이 1 — 0.1초 가중치 0.5, 가운데 1, 0.9초 0.5, 1초에 끝. 무한 길이(duration 0)는 끝나지 않고 `Stop(false)`면 blend out 뒤 끝, `Stop(false)` 두 번은 blend out을 다시 시작하지 않는다, `Stop(true)`면 바로. 재시작 세 경우(blend out 중 → blend in 앞당김, blend out 없음 → 바로 1, 전체 가중치 중 → 0부터). 길이 덮어쓰기(무한 → Fixed). Scrub(t)는 처음부터 t.
- 진동자: Wave `initialOffset` Zero·주파수 1·진폭 2 — 0.25초에 x = 2(sin π/2), 위치 배율·주파수 배율, 회전 배율 기본 0이면 회전 0. Wave Random 위상은 같은 seed면 같은 결과다. Perlin은 `PerlinNoise1D(정수 offset + t·주파수)` 값과 같다. 진폭 0 진동자는 0.
- 결과 적용: CameraLocal(yaw 90 카메라에 x 오프셋 10 → 월드 +Y 10, 회전 오프셋은 카메라 로컬), World(오프셋 그대로), UserDefined(yaw 90 공간), 배율 `scale × alpha`, pitch 제한(view pitch 89·오프셋 5 → 89.9), fov 오프셋, 절대·SkipAutoScale·SkipAutoPlaySpace 표지(사용자 패턴). 각 비교는 허용 오차로 본다(회전 왕복).
- Composite: 두 패턴 결과의 합(CameraLocal 위치 오프셋), 길이는 긴 쪽·무한 하나면 무한, 짧은 자식이 끝나도 긴 자식은 계속, `Stop(false)`가 모든 자식에 간다, 길이 덮어쓰기가 모든 자식에 간다.
- 재진입(`CameraDirector_ShakeReentrantHooks`): Start 안 전체 즉시 정지(자기 자신 — 호출 끝에 정리), Teardown 안 전체 즉시 정지(다른 shake도 거둠), 갱신 중 즉시 정지한 single instance의 정리 전 재시작(같은 handle로 산다), Stop·갱신 안 shake modifier 제거(호출·순회 뒤 파괴, 패턴 파괴), 활성 shake를 가진 Director 파괴(패턴 파괴), shake modifier 직접 호출 중 제거, 사용자 Start 안 제거 뒤 `UpdateCamera`(실행 중 modifier는 그 갱신 정리에서 살아남는다). 인스턴스 Scrub(`CameraShake_InstanceScrub`): 앞선 갱신과 무관하게 처음부터 t, alpha 배율. 다른 축 회전(pitch 30 카메라·yaw 10 오프셋의 CameraLocal·World 앞 벡터, yaw 90 공간 pitch 10의 +Y).
- Director: 기본 shake modifier(priority 127, 뒤에 더한 사용자 modifier 127이 그 앞), 시작·끝나면 제거(`IsCameraShakeActive` 거짓), single instance 재시작이 같은 handle·길이 덮어쓰기 버림, 정의별 정지는 같은 값의 다른 정의를 멈추지 않음, 전체·handle 정지(즉시·blend out — blend out 중 `IsCameraShakeActive` 참), 낡은 handle 무시·`SetCameraShakeScale` StaleHandle, 배율 바꾸기, 빈 정의·null 사용자 패턴·비유한 값 거부, modifier를 지우면 WrongContext, modifier 끄기(alpha 0)면 shake가 멈춘다, 갱신 중 사용자 패턴이 시작·정지해도 안전(즉시 정지는 `IsCameraShakeActive` 거짓), view target 전환 중 시간이 두 번 간다(`lockOutgoing`이면 한 번).
- `CalcRadialShakeScale`: inner 100·outer 300·falloff 1 — 거리 50 → 1, 200 → 0.5, 400 → 0, falloff 2 → 0.25, inner ≥ outer면 절벽(경계 0). `PlayWorldCameraShake`: PlayerController의 Director에 배율대로 시작, `orientTowardsEpicenter`면 Pawn이 있을 때만 UserDefined.
- `PerlinNoise1D` 이동: Core 시험(정수 점 0, 범위 (−1, 1), 손 계산 기준값), 오디오 잡음 시험은 그대로 통과.

### 37.11 시네마틱 렌즈(CR29c)

UE `CineCameraSettings.h`·`CineCameraComponent.cpp`(`CCC`)·`BaseEngine.ini [/Script/CinematicCamera.CineCameraSettings]`다. CR29c는 데이터·계산·프리셋 설정·view 값까지이고, Component(`CinematicCameraComponent` — 필드 보관·프리셋 이름으로 고르기·`GetCameraView` 재정의·camera cut 때 보간 재설정)는 CM15다(계약은 37.11.4절). 헤더는 `World/Camera/Lens/`(클래스당 파일)다.

#### 37.11.1 데이터(리플렉션 struct·enum)

길이 단위: 센서·초점 거리(focal length)·최소 초점 거리는 mm, 초점 거리(focus distance)·추적 오프셋은 cm(UE와 같다).

| struct | 필드(기본 — UE 생성자 값) |
|---|---|
| `CameraFilmbackSettings` | `sensorWidth`(24.89), `sensorHeight`(18.67), `sensorHorizontalOffset`(0), `sensorVerticalOffset`(0). `SensorAspectRatio()` = 높이 > 0이면 폭 / 높이, 아니면 0 |
| `CameraLensSettings` | `minFocalLength`(50), `maxFocalLength`(50), `minFStop`(2), `maxFStop`(2), `minimumFocusDistance`(15), `squeezeFactor`(1), `diaphragmBladeCount`(5 — UE `kDefaultDepthOfFieldBladeCount`) |
| `PlateCropSettings` | `aspectRatio`(0 = 자르지 않음) |
| `CameraTrackingFocusSettings` | `actorToTrack`(`WeakObjectRef<Actor>`), `relativeOffset`(0 — 대상이 있으면 대상 Transform 안, 없으면 월드 점) |
| `CameraFocusSettings` | `focusMethod`(Manual), `manualFocusDistance`(100000), `trackingFocusSettings`, `smoothFocusChanges`(거짓), `focusSmoothingInterpSpeed`(8), `focusOffset`(0) |

enum `CameraFocusMethod`: `DoNotOverride`(덮지 않음 — 장면 후처리 값 유지), `Manual`, `Tracking`, `Disable`(DOF 끔 — 초점 거리 0으로 덮음). enum `CameraExposureMethod`: `DoNotOverride`, `Enabled`(렌즈·필름백에서 노출 — 조리개 값을 덮는다).

프리셋 struct: `NamedFilmbackPreset{name, filmbackSettings}`, `NamedLensPreset{name, lensSettings}`, `NamedPlateCropPreset{name, cropSettings}`.

#### 37.11.2 프리셋 설정(`CinematicCameraSettings` — UE `UCineCameraSettings`)

`ROCKS_STRUCT(Settings(Branch = "Engine", Section = "CinematicCamera"))`: `filmbackPresets`, `defaultFilmbackPreset`, `lensPresets`, `defaultLensPresetName`, `cropPresets`, `defaultCropPresetName`, `defaultLensFocalLength`(35), `defaultLensFStop`(2.8). 값은 `Engine/Config/Engine.json5`의 `CinematicCamera` 섹션이고 UE `BaseEngine.ini`와 같은 프리셋이다(필름백 13 — 기본 "16:9 Digital Film", 렌즈 9 — 기본 "Universal Zoom", 크롭 4 — 기본 "No Crop"). 코드 기본값은 빈 목록·빈 이름·35·2.8이다. World 모듈 진입점의 `RegisterSettings`가 등록한다(Collision과 같은 방식).

찾기(UE `SetFilmbackPresetByNameInternal`·`GetFilmbackPresetName`): `FindFilmbackPreset(settings, name)`·`FindLensPreset`·`FindCropPreset` → 없으면 null(호출자가 Warning — CM15), `FilmbackPresetNameOf(settings, filmback)`·`LensPresetNameOf`·`CropPresetNameOf` → 값이 같은 첫 프리셋 이름, 없으면 빈 뷰(UE는 같은 값을 `==`로 찾는다 — 필름백은 네 필드, 렌즈는 일곱 필드).

#### 37.11.3 계산(`CinematicLens` — 정적 함수, UE `CCC` 함수에서 Component 상태를 인자로)

`CinematicLensSetup`(리플렉션 아님 — Component가 매 프레임 채운다): `filmback`, `lens`, `crop`, `focus`, `exposureMethod`(Enabled — UE Component 생성자), `focalLength`(35), `aperture`(2.8).

- 잘린 센서 폭(UE `GetHorizontalFieldOfViewInternal`): `w = 센서 폭 × squeeze`. 크롭 > 0이고 크롭 < 펼친 종횡비(`센서 폭 × squeeze / 센서 높이`)면 `w ×= 크롭 / 펼친 종횡비`. 잘린 높이: `h = 센서 높이`, 펼친 종횡비 < 크롭이면 `h ×= 펼친 종횡비 / 크롭`.
- `HorizontalFieldOfView(setup)` = 초점 거리 > 0이면 `2·atan(w / (2·초점 거리))`(도), 아니면 0. `VerticalFieldOfView`는 h로 같다.
- `FocalLengthForFieldOfView(setup, fov)` = `(w / 2) / tan(fov / 2)`(UE `SetFieldOfView` — 편집기 전용이지만 Rocks는 늘). fov가 (0, 180) 밖이면 InvalidArgument.
- `HorizontalProjectionOffset(setup)` = `2 · 수평 센서 오프셋 / w`, `VerticalProjectionOffset` = `2 · 수직 센서 오프셋 / h`(UE `GetHorizontalProjectionOffset` — overscan 1).
- `AspectRatio(setup)` = 크롭 > 0이면 크롭, 아니면 `SensorAspectRatio() × squeeze`.
- `MinimumFocusDistance(lens)` = `minimumFocusDistance × 0.1`(mm → cm — UE `WorldToMeters / 1000`, Rocks 1 m = 100 cm).
- `ClampToLens(setup)`(UE `RecalcDerivedData`의 검사 부분): `maxFocalLength = max(min, max)`, 초점 거리를 [min, max]로, 조리개를 [minFStop, maxFStop]로(UE `Clamp` 식 그대로 — min > max면 값 < min일 때 min, 아니면 max), `manualFocusDistance = max(그것, MinimumFocusDistance)`.
- `DesiredFocusDistance(setup, viewLocation, forward, trackedActor)`(UE `GetDesiredFocusDistance`): Manual이면 수동 값, Tracking이면 초점 점(`trackedActor`가 있으면 그 Transform으로 `relativeOffset`을 옮긴 점, null이면 `relativeOffset` 그대로)이 카메라 뒤(`dot(forward, 점 − 위치) < 0`)면 0, 아니면 앞 방향 직선 위 가장 가까운 점까지 거리(`dot`). 나머지 방법은 0. 끝에 `focusOffset`을 더한다. `trackedActor`는 호출자가 `actorToTrack`을 풀어 넘긴다(없거나 파괴 대기면 null — UE `Get()`이 null인 경우와 같다).
- `UpdateLensView(setup, focusState, deltaSeconds, viewLocation, forward, trackedActor, PostProcessSettings& out)`(UE `UpdateCameraLens`):
  - 노출·초점 둘 다 DoNotOverride면 조리개 덮기 끔, 아니면 `fstop = aperture`로 덮는다.
  - 초점 DoNotOverride면 나머지 덮기를 끈다. Disable이면 초점 거리를 0으로 덮는다(나머지는 그대로).
  - 그 밖(Manual·Tracking)이면 `minFstop = minFStop`, `bladeCount = diaphragmBladeCount`, 초점 거리 = `max(DesiredFocusDistance, MinimumFocusDistance)`. `smoothFocusChanges`이고 `resetInterpolation`이 거짓이면 `FInterpTo(last, 그것, dt, focusSmoothingInterpSpeed)`. `last = current = 그 값`. `sensorWidth = 센서 폭`, `squeezeFactor = squeeze`, `aspectRatioScalar = 1`을 덮는다(overscan 1).
  - `resetInterpolation`은 내리지 않는다 — 내리는 것은 Component의 `GetCameraView` 끝이다(UE `CCC:606`).
- `CinematicFocusState`: `currentFocusDistance`, `lastFocusDistance`(0), `resetInterpolation`(참 — 첫 view는 보간 없이 맞춘다). camera cut 때 `resetInterpolation = true`(UE `NotifyCameraCut`). UE는 로드(`PostLoad` — `CCC:147`)·편집 변경(`CCC:239`) 때 참이고 실행 중 생성은 0 초기화(거짓 — 첫 보간이 0에서 시작)라, Rocks는 생성·로드를 가리지 않고 참이다(37.7절 27항).
- `Validate(setup)` → 오류 InvalidArgument: 센서 폭·높이·초점 거리 한계(min·max)가 양의 유한 값이 아님, squeeze가 [1, 2] 밖, 날 수가 [4, 16] 밖, 크롭이 음수·비유한, 초점 거리·조리개·수동 초점 거리·오프셋·보간 속도가 비유한(UE는 편집기 `ClampMin`만 — `CineCameraSettings.h:20·24·105·109·125·129`). 계산 함수는 검사를 통과한 setup을 전제한다(높이 0이면 투영 오프셋이 비유한이 된다). CM15 setter·프리셋 적용이 부르고 거부한다.

#### 37.11.4 CM15 몫(이 API를 쓰는 Component의 계약)

- `CameraComponent::GetCameraView`를 const가 아니게 바꾼다(UE도 non-const). 시네마틱 카메라는 그 안에서 UE `GetCameraView`(`CCC:593–607`) 순서로: setup을 자기 필드로 채움 → `ClampToLens` 결과를 저장 필드(초점 거리·조리개·수동 초점·최대 초점 거리)에 되씀 → 기본 view → `fieldOfView = HorizontalFieldOfView`·`aspectRatio = AspectRatio`를 view에 바로 쓴다(`SetFieldOfView`의 [5, 170] 검사를 거치지 않는다 — 1000 mm면 약 1.4도. 저장된 `fieldOfView`·`aspectRatio`는 바꾸지 않는다 — 37.7절 32항) → `UpdateLensView` → near clip(덮기 켜면 `customNearClippingPlane`, 아니면 −1) → 투영 오프셋 → `resetInterpolation = false`.
- `forward`는 기본 view 회전의 앞 방향이다. UE는 Component `GetForwardVector`지만, `UCameraComponent::GetCameraView`가 `bUsePawnControlRotation`이면 먼저 Component를 control rotation으로 돌리므로 결국 view 회전과 같다(37.13.1절 — Rocks는 Component를 돌리지 않고 control rotation을 view 입력으로 받는다). 위치는 기본 view 위치다.
- `CameraComponent`에 가상 `NotifyCameraCut()`를 더하고 시네마틱 카메라가 `resetInterpolation`을 세운다(UE `CameraComponent.cpp:530`, 부르는 쪽은 Sequencer camera cut 트랙).
- 생성자 값: `constrainAspectRatio` 참(`CCC:45`), 노출 Enabled, 필름백·렌즈·크롭·초점 거리·조리개는 코드 기본값(37.7절 31항 — 설정의 기본 프리셋은 `ApplyDefaultPresets()`), `customNearClippingPlane` 10(UE `GNearClippingPlane` 기본)·`overrideCustomNearClippingPlane` 거짓. 세부는 37.13절이다.

#### 37.11.5 view 값

렌즈 값은 `PostProcessSettings`의 DOF 필드 일곱(조리개·최소 조리개·날 수·초점 거리·센서 폭·squeeze·종횡비 배율과 그 덮기 표지)에 쓴다. 따로 된 렌즈 타입은 없다. `CameraViewInfo`(World)와 `CameraView`(Gameplay)에 후처리 셋(37.4.1절), `offCenterProjectionOffset`(Vec2d, 0 — UE `OffCenterProjectionOffset`), `perspectiveNearClipPlane`(−1 = 전역 값 — UE `PerspectiveNearClipPlane`)을 더한다. `CameraDirector`가 `CameraViewInfo`에서 옮긴다. `CameraView::Blend`는 오프셋·near clip을 선형 보간하고(UE `BlendViewInfo`) 후처리는 바꾸지 않는다(37.4.1절). 렌더러가 읽는 것(off-center 투영·near clip·DOF 그리기 A24)은 렌더 세션 몫이다.

#### 37.11.6 시험(`World/Tests/CinematicLensTests.cpp`, CameraView는 `CameraDirectorTests.cpp`)

- 기본값이 UE와 같다(필름백·렌즈·크롭·초점·설정 struct·Setup).
- 시야각: 16:9 Digital Film(23.76 × 13.365)·35 mm → `2·atan(23.76 / 70)`, 수직 `2·atan(13.365 / 70)`, 초점 거리 0이면 0, squeeze 2면 폭 두 배, 크롭 2.39(펼친 1.78보다 넓음)면 수직이 잘림, 크롭 1.33(좁음)이면 수평이 잘림. `FocalLengthForFieldOfView`가 역함수이고 0·180은 InvalidArgument.
- 투영 오프셋(수평 2.376 / 23.76 → 0.2, 수직 같은 식), 종횡비(크롭 우선, 아니면 센서 × squeeze, 높이 0이면 0).
- `Validate`: 높이 0·비유한 초점 거리·squeeze 3·날 3 거부, 기본·프리셋 값 통과.
- `ClampToLens`: max < min 고침, 초점 거리·조리개 자르기, 수동 초점 하한 15 mm → 1.5 cm.
- `DesiredFocusDistance`: 수동 + 오프셋, 추적(대상 Transform 안 오프셋, 앞 방향 투영 거리 — 옆으로 비킨 점도 앞 성분만), 카메라 뒤 → 0 + 오프셋, 대상 null → 월드 점, Disable·DoNotOverride → 오프셋만.
- `UpdateLensView`: 둘 다 DoNotOverride → 덮기 없음, 노출만 → 조리개만, Disable → 초점 거리 0만(+조리개), Manual → 일곱 값, 최소 초점 하한, 보간(`FInterpTo` 값), `resetInterpolation`이면 보간 없음.
- 설정: `Engine.json5`의 `CinematicCamera` 섹션을 읽어 프리셋 수·기본 이름·값(Universal Zoom 4–1000 mm), 찾기·이름 찾기(없으면 null·빈 뷰).
- `CameraView`: 새 필드 기본값(오프셋 0·near clip −1·덮기 없음), Blend가 오프셋·near clip을 보간하고 후처리는 나가는 쪽. `CameraViewInfo` → `CameraView` 옮김은 CM15 시네마틱 카메라 시험이 본다.

### 37.12 shake 원천(CM15a — `CameraShakeSourceComponent`)

UE `UCameraShakeSourceComponent`(`CSS` = `Engine/Source/Runtime/Engine/Private/Camera/CameraShakeSourceComponent.cpp`)와 `CMS`의 원천 처리다. Gameplay 모듈 `Gameplay/Camera/CameraShakeSourceComponent.h`(SceneComponent 파생 — shake 정의가 Gameplay에 있다).

#### 37.12.1 데이터

enum `CameraShakeAttenuation`: `Linear`(지수 1), `Quadratic`(지수 2). 편집 속성(UE 생성자 값 — `CSS:22–27`): `attenuation`(Quadratic), `innerAttenuationRadius`(100), `outerAttenuationRadius`(1000), `cameraShake`(`CameraShakeDefinition` — Component 안 값, 37.7절 29항), `autoStart`(거짓). 반지름 setter는 비유한을 InvalidArgument로 거부한다(UE는 검사 없음 — 음수는 그대로 받는다).

#### 37.12.2 Component API

- `GetAttenuationFactor(location)`(UE `CSS:185–207`): 거리 = |Component 월드 위치 − location|. inner < outer면 `(1 − clamp((거리 − inner) / (outer − inner), 0, 1))^지수`, 아니면 outer > 0이면 거리² < outer²일 때 1·아니면 0, 아니면 1. (`CalcRadialShakeScale`과 다르다 — 그쪽은 inner 기준 절벽, 이쪽은 outer 기준.)
- `StartCameraShake(definition, params = {})`(UE `CSS:98–118`): World의 PlayerController마다 Director가 있으면 `params.source = 이 Component`로 `StartCameraShake`. 시작하지 못한 Director는 Warning(37.8.5절 `PlayWorldCameraShake`와 같다). 끝난 Component(정리 중·정리 뒤)면 아무것도 하지 않는다.
- `Start()`(UE `CSS:76–86`): `cameraShake`에 패턴이 없으면 Error 로그, 아니면 `StartCameraShake(cameraShake)`.
- `StopAllCameraShakesOfType(definition, immediately = true)`·`StopAllCameraShakes(immediately = true)`(UE `CSS:120–150`): PlayerController마다 Director의 원천별 정지.
- 수명: `OnStart`에 `autoStart`면 `Start()`(UE `BeginPlay`), `OnDestroy`에 `StopAllCameraShakes(true)`(UE `EndPlay`).

#### 37.12.3 Director·modifier 쪽

- `CameraShakeStartParams.source`(`ObjectHandle`, 기본 null — UE `FAddCameraShakeParams::SourceComponent`). shake 인스턴스가 지닌다(`CameraShake::Source()`). single instance 재시작은 원천을 새 값으로 바꾼다(UE `CMS:245`).
- `StopAllInstancesOfCameraShakeFromSource(definition, source, immediately = true)`·`StopAllCameraShakesFromSource(source, immediately = true)`(UE `PCM` 같은 이름 — 기본 즉시). 원천이 null이면 아무것도 하지 않는다.
- 갱신(UE `CMS:96–101`): 원천이 있는 shake는 원천 Component를 Director의 World에서 풀어 `alpha × GetAttenuationFactor(작업 view 위치)`로 갱신한다(앞 shake가 고친 위치 — UE와 같다). 원천이 사라졌거나(StaleHandle·NotFound·Destroyed) 다른 종류(TypeMismatch)면 그 shake는 갱신하지 않고 버림 표지를 세워 끝난 것으로 정리된다(Stop 없이 Teardown — 37.7절 30항). 그 밖의 오류는 원천이 살아 있을 수 있어 Error 로그를 남기고 이번 갱신만 감쇠 없이 한다. 정리 대기 중인 원천도 풀리면 감쇠를 쓴다. 재시작(single instance)은 버림 표지를 내린다 — 정리 전 같은 갱신 안 재시작은 새 원천으로 산다(UE와 같다). `Stop…FromSource`도 다른 shake API처럼 modifier 깊이(Enter·Leave) 안에서 멈추고 호출 끝에 Director 정리를 한다(37.8.4절).

#### 37.12.4 시험(`Gameplay/Tests/CameraDirectorTests.cpp`)

- `GetAttenuationFactor`: inner 100·outer 1000 — 거리 50 → 1, 550 → 0.5²(Quadratic)·0.5(Linear), 2000 → 0, inner ≥ outer면 outer 안 1·밖 0(경계 0), outer 0이면 1.
- 원천 시작: PlayerController의 Director에 원천이 붙은 shake가 하나, 갱신 결과가 감쇠만큼 줄어든다(Wave 진폭·원천 거리), 원천을 옮기면 다음 갱신에 감쇠가 바뀐다, single instance 재시작이 원천을 옮긴다.
- 원천별 정지: 같은 정의라도 다른 원천의 shake는 남는다, 원천 없는 shake는 남는다, null 원천은 아무것도 멈추지 않는다.
- `autoStart`: 시작 프레임에 shake 시작, 패턴 없는 정의면 Error 로그·시작 없음. 원천 Actor 파괴: 즉시 정지·정리. 원천을 잃은 shake(파괴된 Component handle을 원천으로 시작): 다음 갱신에 Stop 없이 Teardown·제거. Component `StopAllCameraShakesOfType`: 정의·원천이 둘 다 맞아야 멈춘다(같은 원천의 다른 정의는 남는다). 원천 A→B로 옮긴 single instance는 A 정지로 멈추지 않는다. 원천 정지 blend out(즉시 아님) 동안 감쇠가 계속 걸린다. PlayerController 둘의 Director별 감쇠는 분할 화면이 생길 때 시험한다.

### 37.13 시네마틱 카메라(CM15b — `CinematicCameraComponent`)

UE `UCineCameraComponent`(`CCC`)다. World 모듈 `World/Camera/CinematicCameraComponent.h`(`CameraComponent` 파생 — ERD103). 계산은 37.11.3절 `CinematicLens`, 계약은 37.11.4절이다.

#### 37.13.1 `CameraComponent` 바꿈

- `GetCameraView(deltaSeconds, out)`를 const가 아니게 한다(UE도 non-const — 파생이 상태를 고친다).
- control rotation 입력: `CameraViewInfo`에 `hasControlRotation`(거짓)·`controlRotation`(quaternion)을 더한다. `CameraDirector`는 view target이 Pawn이면 Camera 탐색 전에 `GetControlRotation`을 풀어 넣는다. 기본 `GetCameraView`는 `usePawnControlRotation`이고 입력이 있으면 `out.rotation`을 그 값으로 한다(UE `CameraComponent.cpp` 앞부분 `SetWorldRotation(PawnViewRotation)` — Rocks는 Component 회전을 바꾸지 않는다). Director는 지금처럼 그 경우 view 회전을 Rotator로 바로 쓴다(quaternion 왕복 없이 — 결과 같음).
- `SetFieldOfView`를 가상으로 한다(UE `UCameraComponent::SetFieldOfView` virtual).
- 가상 `NotifyCameraCut()`(기본 아무것도 안 함 — UE `UCameraComponent::NotifyCameraCut`). 부르는 쪽은 Sequencer camera cut 트랙이 생길 때다(지금은 사용자 코드).

#### 37.13.2 데이터(편집 속성)

`filmback`(`CameraFilmbackSettings`), `lensSettings`, `focusSettings`, `cropSettings`, `currentFocalLength`(mm), `currentAperture`, `exposureMethod`(Enabled), `overrideCustomNearClippingPlane`(거짓), `customNearClippingPlane`(cm, 기본 10 — UE `GNearClippingPlane` 기본). 생성 값은 37.7절 31항 코드 기본값과 `constrainAspectRatio` 참(UE `CCC:45`). 실행 상태(속성 아님): 초점 상태(`CinematicFocusState`), `CurrentFocusDistance()`(UE `CurrentFocusDistance` — 마지막 view의 초점 거리).

#### 37.13.3 API

- 검사 조각: `CinematicLens`에 `ValidateFilmback`·`ValidateLensSettings`·`ValidateFocusSettings`·`ValidateCrop`을 더하고 `Validate`는 그 넷과 초점 거리·조리개 유한 검사의 합이다.
- setter(UE `SetFilmback`·`SetLensSettings`·`SetFocusSettings`·`SetCropSettings`·`SetCurrentFocalLength`·`SetCurrentAperture` — 각자 `RecalcDerivedData`): 바꾸는 칸만 검사한다(조각 검사, 초점 거리·조리개는 유한). 실패면 InvalidArgument·값 그대로. 받은 뒤 setup 전체가 `Validate`를 통과하면 `ClampToLens` 결과를 필드에 되쓴다(바뀐 칸만, 변경 통지 없음 — UE도 직접 쓴다; 다른 칸이 이미 잘못됐으면 자르지 않고 받기만 한다 — 그 칸을 고치는 setter가 자른다). 예: 35 mm에서 렌즈를 12 mm 단렌즈로 바꾸면 초점 거리 12, 최소 초점 거리가 커지면 수동 초점이 끌어올려진다.
- `SetFieldOfView(degrees)` 재정의: (0, 180) 밖이거나 지금 값이 잘못돼 계산할 수 없으면 InvalidArgument, 아니면 `SetCurrentFocalLength(FocalLengthForFieldOfView(...))`(37.7절 33항). 기본 `fieldOfView`는 바꾸지 않는다. `SetCustomNearClippingPlane(cm)`(양의 유한 값 — 아니면 InvalidArgument)·`SetOverrideCustomNearClippingPlane(bool)`·`SetExposureMethod`.
- 읽기: 위 값과 `HorizontalFieldOfView()`·`VerticalFieldOfView()`·`LensAspectRatio()`(기본 `AspectRatio()`는 저장 값이라 이름을 나눈다)·`HorizontalProjectionOffset()`·`VerticalProjectionOffset()`(`CinematicLens`에 지금 setup — UE 같은 이름, 값이 잘못돼 있으면 0), `LensSetup()`(지금 값의 setup 사본).
- 프리셋(UE `SetFilmbackPresetByName`·`SetLensPresetByName`·`SetCropPresetByName`·`Get…PresetName`·`GetDefaultFilmbackPresetName`): World 설정 문맥의 `CinematicCameraSettings`(37.11.2절)에서 찾는다. 이름이 없으면 NotFound, 설정 문맥이 없으면 WrongContext(호출자에게 돌려준다 — UE는 조용히 무시). 이름 읽기는 값이 같은 첫 프리셋 이름(없거나 문맥 없으면 빈 뷰). 프리셋 걸기는 그 칸의 setter와 같은 경로다(조각 검사 — 프로젝트가 고친 잘못된 프리셋이면 InvalidArgument, 받은 뒤 되쓰기 — UE `CCC:393–397·431–435·469–473`의 `RecalcDerivedData`). `ApplyDefaultPresets()`: UE 생성자 순서대로 기본 필름백·렌즈·크롭 프리셋과 기본 초점 거리·조리개를 넣고 마지막에 한 번만 되쓴다(칸마다 자르면 결과가 다르다). 없는 이름·잘못된 프리셋 값은 Warning으로 알리고 그 칸만 그대로, 문맥이 없으면 WrongContext(아무것도 바꾸지 않음).
- 로드 뒤 되쓰기: `OnAwake`에서 setup이 `Validate`를 통과하면 `ClampToLens`를 되쓴다(UE `PostLoad`·`PostInitProperties`의 `RecalcDerivedData` — `CCC:130–147`). 잘못된 값이면 손대지 않는다(첫 view가 Error를 낸다). UE `PostLoad`의 `FocusMethod >= MAX` 고침은 필요 없다(리플렉션 로드가 모르는 enum 값을 거부한다).
- `GetCameraView`(UE `CCC:593–607`): setup을 필드로 → `Validate` 실패면 Error 로그(잘못된 동안 한 번 — 정상 view가 한 번 나면 다시 낼 수 있다)와 함께 기본 `CameraComponent` view만 → `ClampToLens` 되쓰기 → 기본 view → `fieldOfView`·`aspectRatio`를 렌즈 값으로 → `UpdateLensView`(forward = 기본 view 회전의 앞 방향, 추적 대상은 `actorToTrack`을 풀어 root 월드 Transform — 없거나 풀리지 않거나 파괴 대기면 null. 대상이 자기 Actor여도 된다 — Director가 쥔 Actor borrow와 겹치는 읽기 borrow) → `perspectiveNearClipPlane`(덮기면 custom, 아니면 −1) → 투영 오프셋 → 초점 보간 재설정 내림.
- `NotifyCameraCut()`: 초점 보간 재설정을 세운다(UE `CCC:768–774`).

#### 37.13.4 시험(`World/Tests/CinematicCameraComponentTests.cpp`, 코드 기본값 비교는 `CinematicLensTests.cpp`, Director는 `Gameplay/Tests/ControllerPawnTests.cpp`)

잘못된 저장값은 시험 전용 friend(`CinematicCameraComponentTestAccess`)가 넣는다(리플렉션 로드·편집기 쓰기 대신 — `ReadOnly` 속성은 경로 쓰기가 막힌다).

- 생성 값(코드 기본 프리셋·constrain 참·near clip 10)이 `Engine/Config/Engine.json5` 기본 프리셋 값과 같다(설정 문맥으로 읽어 비교 — 31항의 두 곳이 어긋나지 않게).
- setter 검사(잘못된 값 거부·값 그대로)와 되쓰기(초점 거리 1000 mm 초과 → 1000, 조리개 하한, 12 mm 단렌즈로 바꾸면 35 → 12, 최소 초점 거리 상향이 수동 초점을 끌어올림). 저장값이 이미 잘못된 상태(필름백 높이 0)에서 `SetCurrentFocalLength(50)`은 받되 자르지 않고, `SetFilmback`으로 고치면 그때 자른다.
- `SetFieldOfView` 재정의: 초점 거리가 역함수 값으로 바뀐다(렌즈 범위로 자름), 0·180 거부, `fieldOfView` 그대로. `OnAwake` 되쓰기(범위 밖 초점 거리를 넣은 뒤 Awake).
- `GetCameraView`: 16:9 Digital Film·35 mm의 fov·종횡비, 투영 오프셋, near clip 덮기, 렌즈 값(수동 초점), 추적 초점(대상 Actor root 위치 — 앞 성분), 자기 Actor 추적, 보간과 `NotifyCameraCut`(재설정 뒤 바로 맞춤), 잘못된 값이 속성으로 들어오면 Error 한 번·기본 view, 고치면 정상 view, 다시 잘못되면 Error 한 번 더.
- control rotation: `usePawnControlRotation` 카메라에 입력이 있으면 view 회전이 그 값이고, 시네마틱 추적 초점의 앞 방향도 그 값이다(Component 회전과 다르게 둔다).
- 프리셋: 설정 문맥이 있으면 이름으로 걸기·이름 읽기, 걸기 뒤 되쓰기(렌즈 프리셋 12 mm Prime → 초점 거리 12), 없는 이름 NotFound, 문맥 없으면 WrongContext, `ApplyDefaultPresets`(바꾼 기본 이름이 걸림, 없는 이름은 Warning·그 칸 그대로).
- Director: view target의 시네마틱 카메라 값이 `CameraView`로 옮겨진다(fov·종횡비·오프셋·near clip·후처리 설정). Pawn view target의 `usePawnControlRotation` 시네마틱 카메라가 control rotation 기준으로 추적 초점을 잰다.

### 37.14 전역 near clip(PUO34)

near clip을 정하지 않은 원근 카메라(`perspectiveNearClipPlane` ≤ 0)가 쓰는 거리다. UE는 `GNearClippingPlane`에 두고 `BaseEngine.ini`의 `NearClipPlane`과 콘솔 명령 `r.SetNearClipPlane`으로 바꾼다.

- **설정.** CVar `world.camera.near_clip_plane`(cm, 기본 10, 1–100000으로 보정). UE의 콘솔 명령도 1보다 작은 값을 1로 올린다. 프로젝트 기본값은 Config에 쓴다.
- **API.** `World/Camera/NearClipPlane.h`의 `GlobalPerspectiveNearClipPlane()`이 전역 값을, `ResolvePerspectiveNearClipPlane(값)`이 카메라의 값과 전역 값 가운데 쓸 것을 돌려준다(UE `GetFinalPerspectiveNearClipPlane`). 설정 문맥이 없는 도구와 시험에서는 기본값이다.
- **World에 두는 까닭.** 카메라, Gameplay, Plume, 에디터가 모두 World 위에 있다. RenderData는 World를 모르므로 `ViewDesc::nearPlane`의 기본값은 10으로 남고, 카메라로 view를 채우는 쪽이 이 함수로 값을 넣는다.
- **쓰는 곳.** Tryout의 게임 화면과 월드 위젯 투영, 에디터 원근 viewport, Sandbox 화면, Plume CameraPort. 게임 카메라의 화면과 위젯의 투영은 같은 값을 써야 어긋나지 않는다.
- **쓰지 않는 곳.** 반사 capture와 sky light capture는 자기 near를 쓴다. 직교 view는 `orthoNearPlane`을 쓴다. 시네마틱 카메라의 `customNearClippingPlane` 기본값은 10 그대로다(덮기를 켰을 때만 쓴다).
- **시험.** `World/Tests/NearClipPlaneTests.cpp`(기본값, 콘솔로 바꾸기, 보정, 카메라 값 우선), `EditorViewport_FillNearClipPlane`.
