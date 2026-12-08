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
| CM15 | `CameraShakeSourceComponent`(CR29b 위)·`CinematicCameraComponent`(CR29c 위) | CR29b·CR29c |

CR29b·CR29c의 상세는 각 단계 시작 때 이 장에 더한다(37.8절 개요).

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
- modifier는 `Director()`로 소유 `CameraDirector`를, `ViewTarget()`으로 `CameraDirector::ViewTarget()`(도착 대상 우선)을 본다.
- 수명: modifier는 World 객체가 아니다. `CameraDirector`의 EndPlay에서 목록을 비우며 파괴되고(제거와 같이 hook 없음), 소멸자에서는 World를 부르지 않는다.

### 37.5 시점 입력·시점 제한·fade

**시점 입력**(UE `AddYawInput` 등 — `PC:6080–6093`·`1033–1064`): PlayerController에 `AddPitchInput`·`AddYawInput`·`AddRollInput(value)`(도)를 둔다. 시점 입력 무시 수가 0보다 크면 더하지 않는다(Controller `SetIgnoreLookInput`·`ResetIgnoreLookInput`·`IsLookInputIgnored` — 이동 입력 무시와 같은 셈, UE `IgnoreLookInput`). UE legacy 배율(`InputYawScale_DEPRECATED`)은 없다.

PlayerController Tick의 회전 갱신(UE `UpdateRotation`)이 지금의 "control rotation 그대로 FaceRotation"을 바꾼다:

1. 입력 전달 뒤 무시 수가 0보다 크면 모은 입력을 0으로 한다(UE `PostProcessInput` — `PC:2783`).
2. pause가 아니고 `IsLocalController()`면(네트워크 단계 전에는 늘 참 — ERD86): view = `ControlRotation()`, delta = 모은 입력. CameraDirector가 있으면 `ProcessViewRotation(dt, view, delta)`: modifier(37.4절) → `view += delta` → 시점 제한. `SetControlRotation(view)` → 조종 Pawn이 있으면 `FaceRotation(view, dt)`. Pawn이 없어도(관전·대기) control rotation은 바뀐다(UE와 같다).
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

- `View()`는 이번 프레임 결과, `LastFrameView()`는 그 앞 결과다(UE `CameraCachePrivate`·`LastFrameCameraCachePrivate`, `FillCameraCache` — `PCM:1047–1063`). 같은 프레임(`GameClock::FrameIndex`)에 두 번 갱신하면 직전 값은 앞 프레임 것을 지킨다(UE는 World 시간으로 같은 판정).
- 전환 시작의 나가는 view는 직전 갱신의 고정용 view(`OnUpdateView` 전 값, 37.3절 4단계)다. `UpdateCamera`를 한 번도 하지 않았으면 기본값(원점)이다(UE와 같다).
- `SetCameraCutThisFrame()`(UE `SetGameCameraCutThisFrame`): 표지를 세운다. 다음 `UpdateCamera`가 결과 `cameraCut`에 옮기고 표지를 내린다(ERD99). view target 전환 자체는 cut을 세우지 않는다(UE와 같다 — 순간 이동처럼 필요한 쪽이 부른다).

### 37.7 UE와 다른 점

1. modifier는 UObject가 아니라 소유되는 C++ 객체다. `FindCameraModifierByClass`·기본 modifier 목록(`DefaultModifiers` 클래스 배열)은 없다 — 추가가 돌려준 포인터를 호출자가 지닌다. 스크립트 modifier는 Sparks 클래스 확장(EI) 때 리플렉션 객체로 넓힌다(ERD98).
2. modifier 후처리(`ModifyPostProcess`·`AddCachedPPBlend`)와 view target 후처리 blend는 없다 — 후처리 값이 view에 들어올 때(RS6 후처리·CM15) 더한다.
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

### 37.8 CR29b·CR29c 개요

- **CR29b camera shake**(UE `UCameraShakeBase`·`UCameraModifier_CameraShake`, 패턴은 플러그인 `EngineCameras`): shake 정의는 패턴 하나를 담는 리플렉션 데이터 struct다(패턴 종류 Wave oscillator·Perlin noise·Composite). 인스턴스는 duration·blend in/out·재생 공간(CameraLocal·World·UserDefined)·배율·single instance를 따른다. `CameraDirector`가 shake modifier(priority는 UE 기본)를 스스로 가진다. `StartCameraShake`·`StopCameraShake`·`StopAllCameraShakes`·`PlayWorldCameraShake`(내·외 반경 감쇠 — UE `CalcRadialShakeScale`). shake 에셋 형식은 정의 struct를 에셋으로 감쌀 때 정한다.
- **CR29c 렌즈 데이터**(UE `UCineCameraComponent`·`UCineCameraSettings`): 필름백(센서 폭·높이), 렌즈(초점 거리·조리개 한계·최소 초점), 초점(수동·추적·없음, 초점 거리), 시야각 = `2·atan(센서 폭 / (2·초점 거리))`, view에 초점 거리·조리개·초점 거리 값을 더한다(DOF 그리기는 A24).

### 37.9 결정

| ID | 결정 | 근거 |
|---|---|---|
| ERD98 | camera modifier는 `CameraDirector`가 `UniquePtr`로 소유하는 C++ 다형 클래스다. EndPlay·제거 때 파괴하고 소멸자는 World를 부르지 않는다 | World는 Actor·Component·Level만 만든다(4.6절). modifier는 GC 그래프·직렬화가 필요 없는 실행 객체다. WorldSubsystem도 같은 모양이다 |
| ERD99 | camera cut 표지는 다음 `UpdateCamera`가 view의 `cameraCut`으로 옮기고 내린다 | 렌더러가 프레임마다 view 하나를 읽으면 같은 프레임의 결정이 그 view에 붙어 있다. 내리는 시점을 렌더러에 맡기지 않아 렌더 없이도 결정적이다 |
| ERD100 | 시점 입력·무시 수는 PlayerController·Controller에 둔다(UE와 같은 위치) | UE `AddYawInput`·`IgnoreLookInput`. 입력 액션 콜백이 부른다 |
| ERD101 | view target hook `OnBecomeViewTarget`·`OnEndViewTarget(controller)`는 Actor 사용자 hook이고 짝을 보장한다(받은 목록을 대상 집합에 맞춤, World·Level이 끝나는 EndPlay만 예외) | UE `AActor::BecomeViewTarget`·`EndViewTarget`. World는 PlayerController를 모르므로 인자는 `ObjectHandle`이다. UE의 짝 어긋남(차이 8항)은 자원을 잡고 놓는 hook에서 새는 원인이라 따르지 않는다 |

### 37.10 시험(CR29a)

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
