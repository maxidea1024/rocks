# 입력 액션 계층 — 10. 월드의 진동

[목차](README.ko.md)

## 10. 월드의 진동(IA12)

월드의 한 자리에서 나는 진동이다. 가까운 플레이어의 패드는 세게, 먼 플레이어의 패드는 약하게 떤다. 폭발, 돌아가는 기계, 지나가는 차에 쓴다. 6장의 재생(`HapticPlayer`)은 플레이어 하나에게 바로 내는 것이고, 이 장은 그 결과에 합쳐진다.

UE 대응은 `UForceFeedbackComponent`, `FForceFeedbackManager`, `UForceFeedbackAttenuation`, `UGameplayStatics::SpawnForceFeedback*`다(`RT/Engine/Classes/Components/ForceFeedbackComponent.h`, `RT/Engine/Private/Components/ForceFeedbackComponent.cpp`).

### 10.1 이름과 자리

| Rocks | UE | 모듈 |
|---|---|---|
| `HapticComponent` | `UForceFeedbackComponent` | Gameplay |
| `WorldHapticPlayer` | `FForceFeedbackManager` | Gameplay(비공개) |
| `HapticAttenuation`(에셋) | `UForceFeedbackAttenuation` | InputActions |
| `ShapeAttenuationSettings` | `FBaseAttenuationSettings`·`FForceFeedbackAttenuationSettings` | Attenuation |
| `AttenuationShape`·`AttenuationModel`·`NaturalFalloffMode` | `EAttenuationShape`·`EAttenuationDistanceModel`·`ENaturalSoundFalloffMode` | Attenuation |

- 컴포넌트를 Gameplay에 두는 까닭: 값을 쓰는 `PlayerController`가 거기 있다. 다른 모듈에 두면 등록 목록과 서로 부르는 접점만 는다. UE도 둘이 같은 모듈이다.
- `WorldHapticPlayer`는 `GameplayWorldSubsystem`이 값으로 갖는다. 재생하는 World는 그 Subsystem이 있고 게임이 시작된(Playing) World다. 편집 World와 `GameInstance` 없이 만든 World에서는 재생하지 않는다.

### 10.2 감쇠 계산을 함께 쓰기(`Attenuation` 모듈)

UE는 모양 감쇠 하나(`FBaseAttenuationSettings`)를 소리와 진동이 함께 쓴다. Rocks에는 같은 계산이 `EngineAudio`의 `EvaluateShapeAttenuation`에 있고 소리 스냅숏(`SoundAttenuation`)만 받는다. 베끼지 않고 새 모듈로 옮긴다.

- `ShapeAttenuation`: 계산이 받는 값이다. 거리 설정(`audio::DistanceAttenuationSettings`), 모양, 크기, 원뿔 값 셋, `const TangentCurve* customCurve`다. 커브는 빌린 포인터라 부르는 동안만 살아 있으면 된다.
- 함수: `EvaluateAttenuationModel`, `EvaluateShapeAttenuation`, `MaxFalloffDistance`, `ShapeRadius`. 식과 연산 순서는 지금 것을 그대로 옮긴다.
- `EngineAudio`의 같은 이름 함수는 남고, `SoundAttenuation`에서 `ShapeAttenuation`을 만들어 부른다. 소리의 결과는 비트까지 같아야 한다(지금 있는 시험이 지킨다).
- 의존: `Attenuation` → Core, CoreTypeBindings(`Vec3` 필드), Curves, ObjectRuntime, Audio. InputActions와 EngineAudio가 `Attenuation`에 기대고, Gameplay는 컴포넌트의 로드 때문에 EngineAssets에 기댄다. 순환은 없다. Audio는 거리 모델 식(`EvaluateDistanceAttenuation`)이 거기 있어서다. Audio는 장치를 모르는 계산 모듈이라 전용 서버도 이미 링크한다.
- 소리 에셋의 리플렉션 열거형(`SoundDistanceModel` 등)은 바꾸지 않는다. 저장된 에셋과 번역 테이블이 그 이름을 쓴다. 새 열거형과 값이 같다는 것은(Hold, Silent, Continues 차례도 소리를 따른다) `static_assert`로 지킨다.

`ShapeAttenuationSettings`는 리플렉션 값 struct다. 기본값은 UE와 같다: Linear, Sphere, 크기 (400, 0, 0) cm, falloff 3600 cm, 원뿔 값 0, −60 dB, Continues. 사용자 커브는 `TangentCurve` 하나다.

커브 에셋 참조는 struct에 둘 수 없다(`FloatCurveSource`는 참조 struct다 — CurveAssets CAD7). 그래서 자리마다 다르게 한다.
- 에셋 `HapticAttenuation`: 필드 `attenuation`(struct)과 `customCurveAsset`(`ObjectRef<FloatCurveAsset>`). 참조가 있으면 그 커브를 쓰고, 없으면 struct의 커브를 쓴다.
- 컴포넌트의 직접 값 `attenuationOverrides`: struct의 커브만 쓴다. 커브 에셋이 필요하면 감쇠 에셋을 쓴다.

검사 `ValidateShapeAttenuation`: 유한하지 않은 값, 음수 크기·거리, 0보다 큰 dB, 모르는 열거형 값은 `InvalidArgument`다.

### 10.3 컴포넌트

`HapticComponent : SceneComponent`의 필드다. 이름 옆은 UE 기본값이고 그대로 쓴다.

| 필드 | 기본 | 뜻 |
|---|---|---|
| `effect` | 없음 | 낼 진동 에셋(`SoftObjectRef<HapticEffectAsset>`) |
| `autoActivate` | 참 | 게임이 시작되면 재생한다 |
| `looping` | 참 | 멈출 때까지 되풀이한다 |
| `ignoreTimeDilation` | 거짓 | 게임 속도와 상관없이 재생한다 |
| `intensityMultiplier` | 1 | 세기에 곱한다 |
| `overrideAttenuation` | 거짓 | 감쇠 에셋 대신 `attenuationOverrides`를 쓴다 |
| `attenuation` | 없음 | 감쇠 에셋(`SoftObjectRef<HapticAttenuation>`) |
| `attenuationOverrides` | 10.2절 | 직접 정한 감쇠 |
| `autoDestroy` | 거짓 | 끝나면 컴포넌트를 파괴한다(편집기에는 보이지 않는다) |
| `stopWhenOwnerDestroyed` | 거짓 | 컴포넌트가 사라지면 진동도 멈춘다(편집기에는 보이지 않는다) |
| `stopOnDisable` | 참 | 컴포넌트를 끄면 멈춘다(UE `Deactivate`, 소리와 같은 필드) |
| `playbackFinished` | | 재생이 끝났다는 알림 |

함수:
- `Play(startTime)`: 재생 중이면 먼저 멈추고 처음부터 다시 한다. 에셋을 로드하는 중이면 성공하고 로드가 끝나면 시작한다. 기다리는 동안 다시 부르면 시작 시각만 바뀐다. 오류: 음수·비유한 시작 시각과 효과 없음은 `InvalidArgument`, 에셋을 읽지 못했으면 `NotReady`, 재생할 수 없는 World면 `NotReady`, 할당 실패.
- `Stop()`: 로드를 기다리는 재생은 취소한다. `IsPlaying()`은 기다리는 동안에도 참이다.
- `SetIntensityMultiplier(value)`: 비유한 값과 음수는 `InvalidArgument`다. 필드에 바로 쓴 음수는 0으로 친다.
- `SetEffectAsset(asset)`: 재생 중이었으면 새 효과로 처음부터 다시 한다.
- `SetEffect(const HapticEffect&)`: 코드로 만든 효과다. 에셋 참조는 비운다. id 0과 비우지 않은 커브 slot은 `InvalidArgument`다(6.2절과 같다). 저장하지 않으므로 재생성되면 사라진다.
- `SetAttenuationAsset(asset)`, `AdjustAttenuation(settings)`: 재생 중인 진동에도 바로 쓴다. `AdjustAttenuation`은 `overrideAttenuation`을 켠다(UE와 같다). 검사에 실패하면 아무것도 바꾸지 않는다. `SetAttenuationAsset`은 `overrideAttenuation`을 건드리지 않는다.

`playbackFinished`는 시작한 재생이 끝까지 갔을 때, `Stop`을 불렀을 때, 다시 재생하느라 멈췄을 때 온다(UE `StopInternal`). 컴포넌트가 해제될 때와, 로드를 기다리다 시작하지 못한 재생에는 오지 않는다. 받는 함수가 컴포넌트를 다시 재생하거나 파괴해도 된다. 다시 재생하느라 멈춘 것은 `autoDestroy`로 파괴하지 않는다(UE와 같다).

`autoDestroy`는 알림을 보낸 다음에 본다. 컴포넌트를 handle로 다시 찾아, 새 재생도 로드를 기다리는 재생도 없으면 `World::DestroyFinishedComponent`로 없앤다(클라이언트가 서버에서 받은 컴포넌트는 없애지 않는다). 시작하지 못한 재생(로드 실패, 기다리는 중의 `Stop`)도 알림 없이 이 차례를 지난다. 그러지 않으면 끝날 일이 없어 영원히 남는다.

에셋은 `ComponentAssetLoader`로 읽는다. slot은 `ComponentHapticEffectAssetSlot`과 `ComponentHapticAttenuationAssetSlot`이다. 둘 다 끝나거나 실패할 때까지 `IsReadyToStart()`가 거짓이라, `autoActivate`는 로드가 끝난 뒤 `OnStart`에서 재생한다. 감쇠 에셋을 읽지 못하면 Warning을 남기고 재생하지 않는다. 재생 중에 바꾼 감쇠를 읽지 못하면 그 재생을 멈춘다. 감쇠 없이 내면 월드 어디서나 최대로 떨기 때문이다. `overrideAttenuation`이 참이면 감쇠 에셋은 기다리지 않고 실패해도 상관없다.

같은 에셋을 쓰는 컴포넌트는 평탄화한 사본을 나눠 가진다(`ComponentAssetShared`). 편집기에서 에셋을 다시 저장하면 새 판을 재생 중인 진동에도 쓴다.

서버도 에셋을 읽고 재생을 진행한다(UE와 같다). 그래야 `playbackFinished`와 `autoDestroy`가 클라이언트와 같이 온다. 로컬 플레이어가 없어 진동을 합치는 일만 없다. 재생 상태는 복제하지 않는다(UE와 같다). 여러 컴퓨터에서 나야 하면 게임이 저마다에서 부른다.

### 10.4 재생 기록(`WorldHapticPlayer`)

재생 중인 진동은 컴포넌트가 아니라 기록이 갖는다: 번호, 컴포넌트 handle, 효과 사본(공유), 길이, 재생 시각, 반복, 시간 무시, 세기, 감쇠 사본(공유), 자리와 회전. 컴포넌트가 있으면 반복, 시간 무시, 세기, 감쇠, 자리는 갱신하고 합칠 때마다 컴포넌트에서 읽는다. 재생 중에 바꾼 필드가 바로 듣게 하려는 것이다(UE와 같다). 갱신 때마다 마지막 값을 기록에 적어 두고, 컴포넌트가 사라진 뒤에는 그것을 쓴다.

기록으로 두는 까닭은 UE의 동작을 분명하게 하려는 것이다. UE는 `bStopWhenOwnerDestroyed`가 거짓이면 Actor가 파괴된 뒤에도 진동을 남긴다. 그 진동은 GC가 컴포넌트를 거둘 때까지 살아서, 끝나는 때가 GC 시점에 달렸다. Rocks는 이렇게 정한다.
- 재생성으로 끝난 컴포넌트(`World::IsEndedForRegeneration`)의 기록은 언제나 없앤다. 새 컴포넌트가 다시 시작하므로, 남기면 두 번 난다.
- 컴포넌트가 해제될 때 `stopWhenOwnerDestroyed`가 참이면 멈춘다.
- 거짓이고 반복이 아니면, 마지막 자리에서 끝까지 재생한다.
- 거짓이고 반복이면 멈춘다. 멈출 주인이 없어 끝나지 않기 때문이다.
- World의 게임이 끝나면(`OnWorldEndPlay`) 모두 비운다.

이 네 경우에는 알림이 없다.

갱신: `GameplayWorldSubsystem`이 `PreRender` 단계의 Tick 함수에서 한 번 한다. 등록은 `PostInitialize`에서 한다(초기화 중에는 등록할 수 없다). Actor Tick 뒤이고, 일시정지 중에는 돌지 않는다(UE의 tickable 객체와 같다).
- 시각 += dt다. `ignoreTimeDilation`이면 unscaled dt다.
- 시각 > 길이이고, 반복이 아니거나 길이가 0이면 끝난다.
- 먼저 모두 진행하고 끝난 기록에 표시만 한다. 그다음 표시된 기록을 하나씩 빼고 바로 알린다. 하나를 알릴 때마다 목록을 처음부터 다시 찾으므로, 알림 안에서 다른 컴포넌트를 재생하거나 멈추거나 파괴해도 된다. 같은 프레임에 끝난 다른 컴포넌트를 알림 안에서 다시 재생하면, 그 `Play`가 표시된 기록을 빼면서 끝남을 한 번 알린다. 그래서 밀린 끝남이 새 재생을 파괴하는 일이 없다.
- 표시된 기록은 합치지 않는다. 갱신은 할당하지 않는다.

### 10.5 플레이어에게 합치기

`PlayerController`가 진동을 합칠 때(6.3절) `WorldHapticPlayer::Accumulate(자리)`의 값을 함께 넘긴다.

1. 플레이어의 자리는 조종하는 Pawn의 위치다(UE `GetFocalLocation`). Pawn이 없으면 `PlayerController::StreamingOrigin()`(시작했거나 Pawn을 잃은 자리)을 쓰고, 그것도 없으면 월드의 진동은 0이다.
2. 기록마다 배율 = 세기 × 감쇠다. 감쇠가 정해지지 않았으면 1이라 거리와 상관없이 낸다(UE와 같다). 컴포넌트가 살아 있으면 지금 자리와 회전을, 아니면 마지막 것을 쓴다. 스케일은 쓰지 않는다.
3. 배율이 0보다 크면 커브 값에 곱해 모터마다 최댓값으로 합친다. `HapticEffect::AccumulateValues`에 배율 인자를 더한다(UE `GetValues`의 `ValueMultiplier`).
4. `HapticUpdateContext::worldMotors`로 넘기고, `HapticPlayer::Update`가 동적 진동 다음에 최댓값으로 합친다. 일시정지 중이면 쓰지 않는다. 그 뒤의 `input.haptic_scale`과 `input.enable_haptics`는 월드의 진동에도 똑같이 걸린다.

평가 시각은 6.2절의 식과 같다. 길이가 0이면 0이다.

### 10.6 한 번 내기

`GameplayWorldSubsystem`의 함수다.
- `PlayHapticAt(effect, transform, options)`: 컴포넌트 없이 그 자리에서 낸다(UE `SpawnForceFeedbackAtLocation`). 번호를 돌려주고 `StopWorldHaptic(번호)`로 멈춘다. UE는 WorldSettings에 컴포넌트를 만든다. Rocks는 기록이 따로 있어 필요 없다.
- `SpawnHapticAttached(attachTo, effect, options)`: `attachTo`의 Actor에 `autoDestroy`인 `HapticComponent`를 붙여 재생하고 그 handle을 돌려준다(UE `SpawnForceFeedbackAttached`). 소켓과 시작할 자리는 `SpawnSoundAttached`와 같은 규칙이다.

`options`는 반복(기본 거짓), 세기, 시작 시각, 감쇠다. 붙이는 쪽에는 `stopWhenOwnerDestroyed`(기본 거짓)와 소켓, 자리가 더 있다. 효과와 감쇠는 값으로 주고 사본을 쓴다. 에셋은 `CopyHapticEffect`와 `CopyHapticAttenuation`으로 읽어 준다.

어빌리티 큐의 `HapticCueElement`에 `playInWorld`, `worldIntensity`(기본 1), `attenuation`(`AssetBundles = "Cue"`)을 더한다(Abilities 8.4절 — UE `FGameplayCueNotify_ForceFeedbackInfo`). 켜면 대상 플레이어의 패드에 내는 대신 큐의 자리에서 낸다.
- 자리와 붙이기는 소리 큐(`SoundCueRuntime`)와 같다: 부모가 있으면 붙이고, 없으면 그 자리에 낸다.
- 대상이 이 컴퓨터의 플레이어가 아니어도 낸다. 가까이 있는 플레이어가 느끼는 진동이기 때문이다.
- 켜 두는 큐를 끄면 붙인 컴포넌트나 번호로 멈춘다. `playbackTag`는 쓰지 않는다.
- Abilities 8장의 "이 컴퓨터의 플레이어에게만 낸다"와 미룬 것 목록을 함께 고친다.

### 10.7 편집기

- 아이콘: `editor_sprites::HapticComponent`. 그림은 SVG 원본에서 만든다. `autoActivate`에 따라 `AudioComponent`와 같은 규칙으로 색을 나눈다(UE는 그림이 둘이다).
- 고르면 감쇠의 안쪽과 바깥을 선으로 그린다. 소리와 같은 색과 모양이다. 그리는 코드는 World의 `AppendEditorFalloffArea`(`World/Editor/EditorFalloffArea.h`)이고 함께 쓴다. World가 Audio를 보지 않도록 World에는 자기 모양 열거형과 크기만 있는 값 struct(`EditorFalloffArea`)를 두고, EngineAudio와 Gameplay가 저마다 채운다. 편집 World에서도 감쇠 에셋은 읽고, 읽으면 뷰포트를 다시 그리게 한다. 재생할 수 없는 값(음수 거리 등)에는 선이 없다.
- 에셋 만들기 메뉴에 `HapticAttenuation`(표시 이름 "Haptic Attenuation")을 더한다. Input 아래 Haptics 묶음에 있고, 창은 공용 에셋 창이다.

### 10.8 단계

| 단계 | 내용 | 시험 |
|---|---|---|
| IA12a | `Attenuation` 모듈, `EngineAudio`가 그것을 씀, `ShapeAttenuationSettings`와 검사 | 모양 넷 × 모델 여섯의 경계 안·위·밖, 사용자 커브, 빈 커브, 기본값 = UE, 소리의 지금 시험 그대로 |
| IA12b | `HapticAttenuation`, `WorldHapticPlayer`, `HapticComponent`, `PlayerController` 합치기 | 거리마다의 값, 최댓값 합성, 배율, 반복·끝·길이 0·시작 시각, 일시정지, 시간 배율과 무시, 두 플레이어가 저마다의 값, Pawn 없음, 끔과 `haptic_scale`, 해제 세 경우와 재생성, 게임 끝, 재생 중에 바꾼 필드, 알림 안에서 자신과 같은 프레임에 끝난 다른 것을 다시 재생·파괴, 끄기, 로드를 기다리는 중의 멈춤과 실패(`autoDestroy` 포함), 로컬 플레이어가 없는 서버, 에셋 새 판과 나눠 쓰는 사본, 레벨 저장과 쿠킹 왕복 |
| IA12c | `PlayHapticAt`, `SpawnHapticAttached`, `HapticCueElement::playInWorld` | 번호로 멈추기, 붙은 것 따라가기, 끝나면 사라짐, 잘못된 인자, 큐의 켜기·끄기 |
| IA12d | 편집기 아이콘, 선택 선, 에셋 메뉴 | 아이콘 에셋 대조, 모양마다 선, 메뉴 항목, 화면 확인 |

### 10.9 UE와 다른 점

| 항목 | UE | Rocks | 이유 |
|---|---|---|---|
| 일시정지 중 월드의 진동 | 시각은 멈추고 값은 계속 낸다 | 0이다 | UE는 일시정지 화면에서 패드가 같은 세기로 계속 떤다. 플레이어의 진동은 UE도 멈추므로 빠뜨린 것으로 본다 |
| 주인이 사라진 진동 | GC까지 남는다 | 한 번짜리는 끝까지, 반복은 멈춘다 | 10.4절 |
| 해제될 때의 끝남 알림 | `bStopWhenOwnerDestroyed`면 온다 | 오지 않는다 | 사라지는 객체의 함수를 부르지 않는다. 소리와 같다 |
| 시작한 적도 Pawn도 없는 플레이어 | `SpawnLocation`(원점일 수 있다) | 월드의 진동이 0이다 | 뜻 없는 자리로 재지 않는다 |
| 길이 0인 효과의 평가 시각 | 0 ÷ 0 | 0 | 6.2절과 같다 |
| 컴포넌트 직접 값의 커브 에셋 | 둘 수 있다 | 커브만 | 10.2절 |
| 감쇠 에셋을 읽지 못함 | 감쇠 없이 낸다 | 재생하지 않고 Warning | 월드 어디서나 최대로 떨지 않게 |
| 한 자리에서 내기 | 컴포넌트를 돌려준다 | 번호를 돌려준다 | 10.6절 |

기기별 채널(`PerDeviceOverrides`)이 없는 것은 7.4절과 같다.

### 10.10 결정

| ID | 항목 | 결정 | 근거·버린 대안 |
|---|---|---|---|
| IAD21 | 감쇠 계산 | 새 모듈 `Attenuation`을 소리와 진동이 함께 쓴다. 소리 에셋의 형식은 그대로다 | UE의 공용 기반과 같다. 버린 대안: 식 베끼기(두 벌이 갈라진다), 진동이 `AudioAssets`에 기대기(소리 전용 이름과 필드가 섞인다), 소리 에셋을 새 struct로 바꾸기(저장된 에셋을 모두 옮겨야 하고 얻는 것이 없다) |
| IAD22 | 재생 상태의 주인 | 컴포넌트가 아니라 World의 기록 | 주인이 사라진 뒤의 동작이 GC와 상관없이 정해진다. 컴포넌트 없이 내는 것도 같은 길이다 |
| IAD23 | 자리 | 컴포넌트는 Gameplay, 에셋은 InputActions | 10.1절. 버린 대안: 새 모듈 `WorldHaptics`(Gameplay가 그것에 기대거나 접점을 하나 더 둬야 한다) |
