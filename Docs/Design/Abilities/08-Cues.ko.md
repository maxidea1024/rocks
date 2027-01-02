# 능력 체계 — 8. 연출 신호

[목차](README.ko.md)

AB6의 범위다. 신호의 타입, 효과의 `cues` 칸, 보내는 길(8.2·8.3절)은 효과가 쓰므로 AB2에서 만든다. AB6 전에는 받는 곳이 없다. UE 원본은 `GA/Private/GameplayCueManager.cpp`, `GA/Public/GameplayCueNotify_Actor.h`, `GameplayCueNotify_Burst.h`·`BurstLatent.h`·`Looping.h`다.

## 8.1 나누는 까닭

"불이 붙었다"는 게임 결과이고 "불꽃 이펙트와 소리"는 연출이다. 능력은 태그 하나(`AbilityCue.Burn`)만 보내고, 무엇을 보일지는 에셋이 정한다. 전용 서버는 연출 모듈이 없고, 네트워크는 태그와 값 몇 개만 보낸다.

## 8.2 신호

| 신호 | 때 |
|---|---|
| `Started` | 붙은 순간을 본 사람에게(UE `OnActive`) |
| `Active` | 붙어 있는 것을 알게 됐을 때. 뒤늦게 온 사람도 받는다(UE `WhileActive`) |
| `Executed` | 즉시·주기 효과의 실행마다 |
| `Removed` | 떨어졌을 때 |

- 효과의 `cues` 항목은 `{TagIdSet tags, AttributeRef magnitude, float minLevel, float maxLevel}`이다. 크기를 0–1로 바꿔 함께 보낸다.
- 코드가 직접 보낼 수 있다: `ExecuteCue(tag, parameters)`, `AddCue(tag, parameters) → AbilityCueHandle`, `RemoveCue(handle)`. 앞의 둘에 넣을 기본값은 `MakeCueParameters()`가 만든다. 이 쪽에만 보이는 `ExecuteLocalCue`는 복제와 함께 AB9에서 더한다.
- 효과가 붙은 동안의 신호는 세어서 켠다. 두 효과가 같은 신호를 주면 하나가 끝나도 `Removed`가 오지 않는다. 마지막 것이 끝날 때 한 번 온다. UE는 끝날 때마다 `Removed`를 보내고, 받는 Actor가 태그가 아직 있는지 보고 넘긴다. 결과는 같고, 받는 쪽마다 그 검사를 두지 않아도 된다.
- 신호가 켜져 있는 동안 대상은 그 태그를 갖는다. UE와 같다. 효과가 준 몫으로 세므로 코드의 `RemoveLooseTag`로는 빠지지 않는다. UE는 합쳐 세므로 빠진다(2.5절).
- 켜고 끄는 때: 붙거나 쌓이거나 억제가 풀리면 `Started`·`Active`, 지우거나 억제되면 끈다. 억제된 채 붙은 효과는 보내지 않는다. 일부만 빼면 그대로다. 에셋을 고친 뒤 쌓여 신호가 바뀌었으면 없어진 것의 `Removed`를 먼저 보내고 새 것을 켠다. 새 것은 `suppressStackCues`여도 보인다.
- `AddCue`는 이미 켜진 태그라도 켤 때마다 `Started`·`Active`를 보내고 handle을 따로 준다. `RemoveCue`는 그 하나만 끈다. UE는 두 번째부터 `WhileActive`를 보내지 않고, `RemoveGameplayCue(tag)`가 그 태그를 모두 끈다. Rocks는 켠 쪽이 자기 것만 끄게 한다.
- 태그 사전이 없는 World는 신호의 태그를 모른다. 신호가 있는 붙는 효과와 코드의 신호는 `Unsupported`이고, 즉시 효과는 신호 없이 적용한다.
- 컴포넌트가 World를 떠나면 켜져 있던 신호마다 `Removed`를 보낸다. 딸린 값은 비었다.
- 적용이 가운데서 실패하면 아무 신호도 보내지 않는다.
- 같은 신호가 쌓일 때마다 다시 오는 것이 기본이고, `suppressStackCues`면 처음 한 번이다.

`AbilityCueParameters`는 정규화한 크기, 원래 크기, 효과 레벨, 일으킨 Actor와 물건, 원본 객체, 붙일 컴포넌트, 위치, 방향, 표면의 물리 재질과 표면 종류다. 능력 레벨은 AB4에서 더한다.

- 정규화한 크기는 효과 레벨을 `EffectCue`의 범위로 바꾼 것이다. 원래 크기는 `magnitude`의 수치를 바꾸는 변경의 합이다. `Executed`는 hook이 고치고 막은 뒤 실제로 한 크기를 더한다. 나머지는 셈한 크기를 모두 더한다. 붙어 있는 동안 바뀌는 태그 조건은 보지 않는다. 주기 효과의 변경은 실행할 때만 하므로 `Started`·`Active`·`Removed`의 크기는 0이다. UE도 이렇다. 다만 UE는 끝없는 효과도 0을 보내는데, Rocks는 기간이 있는 효과와 똑같이 보낸다.
- 위치와 방향은 문맥의 맞은 자리에서, 없으면 시작점에서 온다. 둘 다 없으면 비었고 대상의 자리를 쓴다.

## 8.3 보내는 길

`Abilities`는 `IAbilityCueSink`만 안다. 함수는 신호를 받는 `HandleCue(world, notice)`와, 곧 올 수 있는 신호를 알리는 `PreloadCues(tags)`(8.5절) 둘이다. `AbilityCueNotice`는 종류, 태그, 컴포넌트와 그 몸 Actor, `AbilityCueParameters`이고, 효과가 보낸 것이면 그 문맥과 원본·대상의 태그가 더 있다. 부르는 동안만 유효하다. `AbilityCues` 모듈의 World Subsystem `AbilityCueSubsystem`이 `AbilityWorldSubsystem::SetCueSink`로 자신을 등록한다. World마다 하나이고, 둘째는 `AlreadyExists`다. 없으면 신호는 사라진다. 전용 서버에서는 정상이므로 Debug 로그 한 번뿐이다.

- 신호는 효과를 적용하고 지우는 가운데, 게임 코드의 알림보다 먼저 보낸다. 그래서 알림이 그 효과를 지우거나 또 쌓아도 켜고 끄는 차례가 뒤집히지 않는다. 받는 쪽은 게임 상태를 바꿀 수 없고, 수치는 아직 다시 세지 않았을 수 있다. 재생은 그 프레임의 LateUpdate에 모아서 한다. 그래서 되돌리는 예측이 연출을 두 번 내지 않게 10장이 이 자리에서 거른다.

## 8.4 `AbilityCue` 에셋

`Asset`을 상속하고 태그 하나를 맡는다. 에셋 자체는 가볍다. Plume 시스템과 소리는 약한 참조이고 `Cue` bundle에 든다.

| 칸 | 뜻 |
|---|---|
| `tag` | 맡은 신호 태그 |
| `condition`, `placement` | 항목들이 함께 쓰는 조건과 자리 |
| `started` | `Started`에 한 번 내는 항목 |
| `loop` | `Active`에 켜고 `Removed`에 끄는 항목 |
| `executed` | `Executed`마다 내는 항목 |
| `removed` | `Removed`에 한 번 내는 항목 |
| `actor` | 움직임이나 코드가 있는 연출을 내는 Actor의 클래스와 쓰는 법(8.7절) |
| `callParent` | 자기 것을 낸 뒤 가장 가까운 조상 태그의 에셋도 낸다 |

목록 넷은 UE `GameplayCueNotify_Looping`의 네 묶음과 같다. 한 번만 내는 연출(UE `Burst`)은 `executed`만 채운 에셋이다. 그래서 에셋 타입을 둘로 나누지 않는다.

### 항목

항목은 `CueElement`를 상속한 하위 객체다. 효과의 규칙(5.1절)과 같은 방식이다. 에셋의 항목이 `CreateRuntimeElement(CueDataReader&)`로 바뀌지 않는 실행 객체 `CueRuntimeElement`를 만들고, World는 실행 객체만 쓴다. 다른 모듈이 새 종류를 더할 수 있다.

```cpp
class FlashElement final : public CueElement {
    ...
    Result<UniquePtr<CueRuntimeElement>>
    CreateRuntimeElement(CueDataReader& reader) const noexcept override {
        return reader.MakeElement<FlashRuntime>(brightness);
    }
};

// 실행 객체는 켠 것을 끄는 함수를 스스로 건다.
Result<void> FlashRuntime::Play(CuePlayContext& context) const noexcept {
    ...
    return context.StopWith([light](World& world) noexcept { ... });
}
```

- 항목마다 `condition`과 `placement`를 따로 정할 수 있다. `overrideCondition`, `overridePlacement`를 켠 것만 에셋의 것 대신 쓴다. UE와 같다.
- `StopWith`에 건 함수는 `loop`에서 켠 것을 끌 때 한 번 부른다. 나머지 세 목록에서는 `StopWith`가 `InvalidArgument`다. 끝나지 않는 것을 한 번짜리 목록에 넣은 잘못이 드러난다.
- 화면이나 패드에 내는 항목은 `CueRuntimeElement::NeedsPlace()`를 거짓으로 돌려준다. 신호에 위치가 없고 대상에 뿌리가 없어도 낸다.
- 항목 하나가 실패하면 에셋과 항목 번호를 넣어 Warning을 남기고 다음 항목으로 간다. 같은 에셋의 같은 항목은 World마다 한 번만 남긴다.

| 종류 | 단계 | 칸 | 끌 때 |
|---|---|---|---|
| `EffectCueElement` | AB6c | Plume 시스템, 크기를 넣을 변수 이름 | 새 입자를 멈추고 남은 입자는 끝까지 보인다 |
| `SoundCueElement` | AB6c | 소리, 음량, 음높이, 사라지는 시간(ms) | 정한 시간 동안 줄인다 |
| `CameraShakeCueElement` | AB6d | 흔들림, 세기, 축, 모두에게 낼지, 안쪽·바깥 반경과 줄어드는 지수 | 흔들림이 잦아들며 끝난다 |
| `HapticCueElement` | AB6d | 진동 에셋, 되풀이, 바꿔치기 이름 | 진동을 멈춘다 |
| `DecalCueElement` | 대기 | 머티리얼, 크기, 사라지기 시작할 때와 걸리는 시간 | 사라지기 시작한다 |

음량, 음높이, 흔들림의 세기는 `CueStrength{minimum, maximum}`이다. 정규화한 크기 0을 `minimum`, 1을 `maximum`으로 잇는다. 둘이 같으면 고정된 값이고, 반올림해도 두 값의 사이를 벗어나지 않는다. 기본은 둘 다 1이다. 범위를 벗어난 크기는 0과 1로 자른다. UE의 렌즈 효과와 입력 장치 속성은 그 기능이 엔진에 생길 때 항목으로 더한다.

### 이펙트와 소리

`EffectCueElement`

- 붙이지 않으면 `SpawnEffectAt`, 붙이면 `SpawnEffectAttached`로 만든다. 끝나면 스스로 사라진다. 읽었지만 돌릴 수 없는 시스템이면 Plume이 Warning을 남기고 이펙트를 없앤다.
- `magnitudeVariable`을 적으면 켜기 전에 그 User 변수(실수)에 정규화한 크기를 넣는다. 그 변수가 없는 시스템이면 Plume이 Warning을 남긴다.
- 끌 때는 새 입자만 멈춘다. 아직 켜지지 않았으면 만든 것을 바로 없앤다.
- 끝나지 않는 Plume 시스템을 한 번짜리 목록에 넣은 잘못은 아직 찾지 못한다. Plume에 시스템이 끝나는지 알려 주는 함수가 없다. UE는 `IsLooping`으로 검사한다.

`SoundCueElement`

- 놓아두는 소리는 `AudioWorldSubsystem::PlayAt`, 붙는 소리는 `SpawnSoundAttached`로 낸다. 대상이 사라지면 붙은 소리도 끝난다.
- `volume`과 `pitch`는 소리 에셋의 값에 곱한다. 음량은 0–4, 음높이는 0.4–2이고 벗어나면 `InvalidAbilityCue`다.
- `fadeOutMs`는 끌 때 줄어드는 시간이다. 기본 500이고 0–60000이다. 0이어도 딸깍 소리가 나지 않을 만큼(512 mix frame)은 줄인다.
- 되풀이하는 소리를 한 번짜리 목록에 넣으면 내지 않고 Warning을 남긴다. 소리 에셋을 읽어야 알 수 있어서 쿠킹이 아니라 낼 때 본다. 길이를 모르는 SoundGraph는 거르지 못한다.
- 오디오 장치가 없거나 동시에 낼 수 있는 수가 찼으면 소리가 나지 않는다. 잘못이 아니므로 로그도 남기지 않는다.

둘 다 참조가 비었거나 하위 객체를 가리키면 `InvalidAbilityCue`다. `Cue` bundle을 읽지 못한 에셋의 이펙트, 소리, 진동은 내지 않는다. 하나라도 읽지 못하면 그 연출의 것을 모두 내지 않는다. 항목은 읽은 에셋을 `CuePlayContext::LoadedAsset(asset)`으로 얻는다. 언어를 바꾼 뒤에도 읽을 때의 판을 준다. 항목이 스스로 거절할 때는 `CuePlayContext::Refuse(problem)`을 돌려주면 그 설명이 로그에 남는다.

### 카메라 흔들림과 진동

둘 다 이 컴퓨터의 플레이어에게만 낸다(`playInWorld`를 켠 진동은 아래). 대상에서 플레이어를 찾는 차례는 조건의 `viewer`(아래)와 같다. 플레이어가 없으면 아무 일도 하지 않는다. `viewer`를 따로 정하지 않아도 남의 신호로 내 화면이 흔들리지 않는다. 대상의 플레이어에게만 내는 것은 자리를 쓰지 않으므로, 뿌리가 없는 Controller나 PlayerState가 대상이어도 낸다.

`CameraShakeCueElement`

- `shake`는 `CameraShakeDefinition`(EngineRuntime 37.8절)이다. 항목이 값으로 갖는다. `strength`는 흔들림의 배율이고 0이면 내지 않는다.
- `playSpace`는 카메라 축(기본)이나 월드 축이다.
- `everyPlayer`를 켜면 Pawn을 조종하는 이 컴퓨터의 모든 플레이어에게 낸다. 폭발이 그렇다. 항목의 자리에서 Pawn까지의 거리로 세기를 줄인다. `innerRadius` 안은 그대로이고 `outerRadius`에서 0이 되며, 그 사이는 `falloff` 제곱으로 준다. `innerRadius`가 `outerRadius`보다 작지 않으면 `innerRadius`에서 끊긴다. 둘 다 0이면 거리를 보지 않는다. UE와 같다.
- `everyPlayer`가 꺼져 있으면 대상을 조종하는 플레이어의 카메라만 흔든다. 거리는 보지 않는다.
- 끝나지 않는 패턴(`duration`이 0 이하)을 한 번짜리 목록에 두면 `InvalidAbilityCue`다. 끌 때는 패턴의 `blendOutTime`에 걸쳐 잦아든다.
- `singleInstance`인 흔들림은 한 플레이어에게 항목마다 하나다. 두 대상이 켠 것을 함께 쓰므로, 하나를 끄면 남은 쪽의 것도 끝난다. UE와 같다. 다른 항목이나 다른 연출의 흔들림은 따로 센다. UE는 흔들림 클래스가 같으면 연출이 달라도 함께 센다.

`HapticCueElement`

- `effect`는 `input::HapticEffectAsset`이고 `Cue` bundle로 읽는다. 대상을 조종하는 플레이어의 패드에 낸다. 게임을 멈춘 동안에는 멈춰 있고 게임의 시간 배율을 따른다. UE와 같다.
- `looping`을 켠 것은 `loop`에만 둔다. 다른 목록이면 `InvalidAbilityCue`다.
- `playbackTag`를 적으면 같은 플레이어가 같은 이름으로 내던 진동을 바꿔 친다. 비우면 겹쳐 낸다.
- 끌 때는 진동 에셋과 `playbackTag`가 같은 것을 멈춘다. 다른 연출이 같은 에셋을 같은 이름으로 내고 있으면 그것도 멈춘다. UE와 같다. 따로 끄려면 두 연출에 서로 다른 `playbackTag`를 적는다. 한쪽이 비면 그것을 끌 때 같은 에셋의 진동을 모두 멈춘다.
- `playInWorld`(UE `bPlayInWorld`)를 켜면 대상의 패드 대신 연출의 자리에서 낸다. 대상이 누구든, 이 컴퓨터의 플레이어는 모두 자기 Pawn의 자리에서 느낀다(InputActions 10장).
  - `worldIntensity`는 세기의 배율이고, `attenuation`은 거리에 따른 감쇠 에셋(`input::HapticAttenuation`, `Cue` bundle)이다. 감쇠를 비우면 월드 어디서나 같은 세기다.
  - 소리와 같이 `attach`가 대상이면 붙어 따라가고, 아니면 그 자리에 남는다.
  - `playbackTag`는 쓰지 않는다. 끌 때는 그 신호가 낸 진동만 멈춘다.

`DecalCueElement`는 데칼 컴포넌트에 머티리얼을 정하는 길이 아직 본선에 없어 기다린다. 렌더링 쪽 작업이 합쳐지면 넣는다.

### 조건 `CueCondition`

| 칸 | 뜻 |
|---|---|
| `viewer` | 누구 화면에 내는지. `Everyone`, `LocallyControlled`, `NotLocallyControlled` |
| `viewerSource` | `viewer`를 대상으로 볼지 일으킨 사람으로 볼지. 기본은 UE와 같이 일으킨 사람 |
| `chance` | 낼 확률 0–1. 기본 1 |
| `allowedSurfaces`, `rejectedSurfaces` | 맞은 표면. `allowedSurfaces`가 비었으면 모든 표면 |
| `targetTags` | 대상이 갖출 태그(`TagRequirements`). 재생할 때의 태그를 본다 |

- 표면은 물리 재질의 표면 종류다. 맞은 표면을 모르거나 번호가 범위 밖이면 기본 표면으로 본다.
- `viewerSource`가 가리키는 Actor에서 플레이어를 찾는 차례는 Actor 자신(Controller), Pawn, 그것을 일으킨 Pawn, PlayerState다. UE와 같다. 플레이어가 없으면 `LocallyControlled`는 거짓이고 `NotLocallyControlled`는 참이다.
- 확률은 항목마다 따로 뽑는다. 에셋의 조건을 함께 쓰는 항목은 한 번 뽑은 것을 나눠 쓴다. "반의 확률로 불꽃과 소리를 함께"가 어긋나지 않는다. UE는 이때도 항목마다 뽑는다.

### 자리 `CuePlacement`

| 칸 | 뜻 |
|---|---|
| `attach` | `None`은 그 자리에 두고, `Target`은 대상을 따라간다. 기본은 `None` |
| `socket` | 대상의 소켓이나 뼈. 비었으면 대상 컴포넌트 |
| `overrideRotation`·`rotation`, `overrideScale`·`scale` | 켠 것은 늘 그 값이고, 붙인 뒤에도 대상을 따르지 않는다. 회전은 기본이 끔이고, 크기는 UE와 같이 기본이 켬이고 1이다 |

- 자리는 신호의 위치, 대상의 소켓 순으로 고른다. 신호에 위치와 방향이 있으면 X축이 그쪽을 보고, 위치만 있으면 돌리지 않는다. UE와 같다.
- 대상 컴포넌트는 신호의 `attachComponent`다. 없으면 `socket`을 가진 컴포넌트를 몸 Actor에서 찾고, 그것도 없으면 뿌리 컴포넌트다. 소켓을 써야 하는데 어디에도 없으면 Warning을 남기고 뿌리의 자리를 쓴다. UE는 Character면 그 메시를 먼저 보는데, Rocks의 Character는 메시를 정해 두지 않으므로 소켓의 이름으로 찾는다.
- 자리는 내는 때의 것이다. 신호를 보낸 뒤 대상이 사라졌으면 받은 때 기억한 뿌리의 자리를 쓴다. 죽으면서 보낸 신호가 사라지지 않는다. 이때는 붙이지 않는다.
- 대상에 뿌리가 없고 신호에 위치도 없으면 내지 않는다. 대상의 크기가 0이거나 부모 때문에 비틀려 있어도 위치는 맞게 낸다.
- 크기가 0이거나 비틀린 곳에는 지금 자리를 지키며 붙을 수 없다. 이때는 가장 가까운 조상 컴포넌트에 붙는다. 붙을 조상도 없거나 연출이 물려받은 크기가 0이면 붙이지 않고 그 자리에 둔다.

## 8.5 태그로 에셋 찾기

UE는 정해진 폴더의 클래스를 모두 훑어 태그 테이블을 만든다. Rocks는 폴더를 정하지 않고 에셋 목록에서 `AbilityCue` 타입을 모두 찾는다.

- `AssetManager::ListPrimaryAssets(type, out)`을 더한다. `type`과 그 파생의 PrimaryAsset을 AssetId 순으로 준다. 쿠킹한 게임은 매니페스트를, 에디터는 색인을 본다. UE의 `GetPrimaryAssetIdList`와 같다.
- 연출 에셋은 아무도 가리키지 않아 그대로 두면 쿠킹되지 않는다. 프로젝트가 `primaryAssets` 규칙을 적게 하면 잊었을 때 연출이 조용히 빠진다. 그래서 처리기가 답한다: `CookProcessor::AlwaysPrimary(profile)`이 참인 타입은 규칙 없이도 PrimaryAsset이고 쿠킹의 뿌리다. `AbilityCue`는 화면이 없는 프로필(`graphicsBackends`가 빔 — 전용 서버)에서만 거짓이다. 제외 폴더와 꺼진 플러그인은 그대로 뺀다.
- 같은 태그를 둘이 맡으면 쿠킹 오류 `DuplicateAbilityCueTag`다. 에셋은 태그를 패키지 태그로도 적고, 처리기는 색인에서 같은 값을 찾는다. 쿠킹하는 쪽마다 이 오류를 받고 로그에 상대의 경로가 남는다. 이 입력은 처리기의 유도 키에 넣는다. 그래야 남이 태그를 바꿨을 때 다시 검사한다. 색인에 있는 것은 모두 센다. `neverCook` 폴더, 꺼진 플러그인, 지정하지 않은 언어 폴더에 있어 쿠킹하지 않는 것도 겹친 것이다. 에디터에서 실행할 때는 그것도 보이기 때문이다. 에디터 실행에 쓸 에셋을 준비할 때는 겹쳐도 받는다(`AbilityCueCookProcessor::SetAllowsSharedTags`). 그래야 태그를 고치기 전에도 실행해 볼 수 있다. 이때는 게임이 테이블을 만들며 Error를 남기고 AssetId가 앞선 것을 쓴다. 겹친 것이 있으면 두 쿠킹의 키가 달라, 에디터가 준비한 결과를 쿠킹이 다시 쓰지 않는다.
- 색인이 아는 태그가 에셋의 태그와 다르면 쿠킹이 멈춘다. 타입 hook이 없는 도구로 저장한 에셋이고, 그대로 두면 겹침을 찾지 못한다. 다시 저장하면 낫는다.
- 빈 태그와 사전에 없는 태그, 틀린 항목은 쿠킹 오류 `InvalidAbilityCue`다. 실행 사본을 만드는 함수(`MakeAbilityCueTemplate`)가 잘못을 모두 모으고, 쿠킹이 그것을 부른다.
- 언어별 에셋 판은 받지 않는다. 언어마다 다른 소리는 항목이 가리키는 소리 에셋이 판을 갖는다.

World마다 `AbilityCueSubsystem`이 시작할 때 목록의 에셋을 비동기로 읽어 실행 사본과 `태그 → 사본` 테이블을 만든다. World가 끝나면 놓는다. 엔진 전체에 하나를 두지 않은 까닭은 에디터에서 에셋을 만들고 고친 뒤 다시 실행하면 새 목록을 봐야 하고, 에셋이 가벼워 다시 읽는 값이 싸기 때문이다.

- 태그에 맞는 에셋이 없으면 조상 태그의 에셋을 쓴다. `AbilityCue.Burn.Heavy`가 없으면 `AbilityCue.Burn`이다. 조상에도 없으면 태그마다 한 번 Debug 로그를 남긴다. 연출이 없는 신호는 흔해서 Warning이 아니다.
- 에셋 하나를 읽지 못하거나 잘못이 있으면 Error를 남기고 그것 없이 이어 간다.
- 엔진의 World는 엔진의 AssetManager를 쓰고, 에디터처럼 바깥이 준 World는 그것을 쓴다(`FindAssetManager`). 둘 다 없으면 `BindManager`로 정한다. 정하지 않은 World는 첫 신호에 Warning을 한 번 남긴다.
- `IsLoadingCues()`가 거짓이 될 때까지 불러오는 화면을 두면 첫 연출이 늦지 않는다. 연출 에셋과, 그때까지 부탁받은 이펙트와 소리를 모두 읽었다는 뜻이다. `BindManager`로 읽을 곳을 정하는 World에서는 정한 뒤에만 뜻이 있다. 그 전에는 늘 거짓이다. 능력을 미리 읽는 것은 따로 기다린다(`AbilityTemplateLease`).

### 늦게 읽힌 것

Plume 시스템과 소리는 `Cue` bundle로 처음 쓸 때 읽고, World가 끝날 때까지 쥔다. 처음 쓸 때 읽으면 늦으므로 미리 읽는 길이 있다.

- 능력과 효과의 실행 사본은 거기서 닿는 모든 효과와 능력이 보낼 신호 태그의 목록을 갖는다(`AbilityTemplateSet::CueTags`). 효과의 `cues`와 능력 정의의 `extraCues`를 모은 것이다. `extraCues`에는 능력의 코드가 보내는 태그를 적는다.
- World가 사본을 만들 때마다 `IAbilityCueSink::PreloadCues(tags)`를 부르고, `AbilityCueSubsystem`이 그 신호로 낼 이펙트와 소리를 읽기 시작한다. 태그에 맞는 에셋과, `callParent`로 함께 낼 에셋의 것이다. 사본은 능력을 받을 때, 컴포넌트가 시작 능력과 시작 효과, 태그 효과 테이블, `AbilityInputMap`을 읽을 때, `Preload`를 부를 때 만든다. 그래서 능력이나 효과를 미리 읽으면 연출도 함께 읽는다.
- 태그 테이블을 아직 만드는 중이면 태그를 적어 두었다가 만든 뒤에 읽는다. 받는 곳을 늦게 정하면 이미 살아 있는 사본의 태그를 그때 알린다.
- 능력 밖의 코드가 보내는 신호는 `AbilityCueSubsystem::PreloadCues(tags)`로 미리 읽는다. 코드가 `Build*TemplateSet`으로 스스로 만든 사본도 World가 모르므로 `CueTags()`를 거기에 준다.
- 미리 읽기를 시작하지 못하면(할당 실패) Error를 남기고, 처음 쓸 때 다시 읽는다. 읽다가 실패한 것은 다시 읽지 않는다. 에디터에서 에셋을 다시 저장했을 때만 다시 읽는다(3.7절).
- 권한이 없는 쪽(클라이언트)은 시작 능력을 읽지 않으므로 그 연출을 미리 읽지 못한다. AB9에서 고친다(10.6절).
- 적지 않은 신호도 난다. 처음 한 번 늦을 뿐이다. UE의 패키징한 게임은 늘 읽어 두는 라이브러리의 연출 클래스를 시작할 때 모두 읽는다. Rocks는 쓸 능력이 정해질 때 그 몫만 읽는다.
- 그래도 아직 읽지 못했으면 읽은 뒤에 낸다. 신호를 받은 때부터 `game.abilities.cue_max_delay_ms`(기본 500)가 넘었으면 `Started`, `Executed`, `Removed`의 한 번짜리는 버린다. `Active`의 `loop`는 늦어도 켠다. 그 사이에 `Removed`가 왔으면 켜지 않는다. `callParent`로 함께 낼 에셋이 있으면 모두 읽은 뒤에 한꺼번에 낸다.
- 태그 테이블을 아직 만드는 중에 온 신호도 같은 규칙으로 기다린다.
- 기다린 적이 없는 신호는 프레임이 길었어도 버리지 않는다. 버리면 태그마다 한 번 Warning을 남긴다.
- 이펙트나 소리를 읽지 못했으면 Error를 한 번 남긴다. bundle은 한꺼번에 읽으므로 하나가 깨지면 그 에셋의 이펙트와 소리를 모두 내지 않는다. 읽을 것이 없는 항목은 낸다.
- 기다리는 시간은 World의 시각으로 잰다. 멈춘 동안에는 늦어지지 않는다.

## 8.6 재생

`AbilityCueSubsystem`은 신호를 받으면 값을 베껴 줄에 넣기만 한다. 재생은 `LateUpdate`의 자기 차례에 온 순서대로 한다. 다만 `Active` 뒤에 그것을 끄는 `Removed`가 이미 와 있으면 `loop`를 켜지 않는다. 켰다 바로 끄면 이펙트가 한 번 번쩍인다. 효과를 적용하는 가운데에는 Actor가 빌려져 있어 컴포넌트를 더할 수 없고, 카메라가 움직이기 전에 자리를 잡아야 해서다. 재생하는 동안 새로 온 신호는 다음 프레임에 낸다. 연출이 연출을 끝없이 부르지 않는다.

- 켜진 `loop`는 (컴포넌트, 태그)마다 하나다. 조상 태그의 에셋이 켠 것도 함께 끈다. 이미 켜져 있을 때 온 `Active`는 `loop`를 다시 켜지 않는다. `Started`의 항목은 올 때마다 낸다.
- `Removed`는 `loop`를 먼저 끄고 `removed`를 낸다. 끄는 것은 에셋을 기다리지 않는다.
- 같은 (컴포넌트, 태그)의 신호는 앞선 것이 에셋을 기다리면 뒤의 것도 기다린다. `Active`가 `Started`를 앞지르지 않는다. 낼 것이 없는 신호는 기다리지 않는다.
- 대상 컴포넌트나 몸 Actor가 사라지면 `loop`를 끄고 `removed`는 내지 않는다. 몸이 없으면 `loop`를 켜지도 않는다. 신호에 위치가 있어도 그렇다. UE와 같다. 죽어서 사라질 때의 연출은 게임이 신호로 따로 보낸다.
- World가 끝나면 모두 끈다. 줄에 남은 신호는 버린다.
- 몸 Actor가 `IAbilityCueReceiver`를 구현하면 재생하는 자리에서 먼저 묻는다. `Handled`라고 답하면 에셋을 찾지 않는다. 컴포넌트가 아니라 몸 Actor에만 묻는 것은 UE와 같다. 신호마다 한 번만 묻고, 에셋을 기다리는 동안 다시 묻지 않는다. 효과의 문맥과 태그는 모아 두지 않으므로 주지 않는다. `Removed`에 `Handled`라고 답해도 에셋이 켠 `loop`는 끈다.
- 스크립트를 다시 만들어 몸 Actor가 바뀌면 줄의 신호와 켜진 `loop`가 새 Actor를 따른다. 능력 컴포넌트가 바뀌면 효과도 함께 사라졌으므로 `loop`를 끈다. 게임이 끝낸 것이 아니므로 `removed`는 내지 않는다.
- 줄의 자리를 잡지 못하면 Error를 남기고 신호를 버린다. 버린 것이 `Removed`여도 켜 둔 것은 다음 프레임에 끈다.

## 8.7 `AbilityCueActor`

움직임이나 코드가 있는 연출이다. 항목으로 나타낼 수 없는 것(번개가 옮겨 다니거나, 방패가 대상을 도는 것)에 쓴다. 게임이 `AbilityCueActor`를 파생하고 연출 에셋의 `actor`에 적는다.

```cpp
ROCKS_CLASS()
class ShieldCue final : public AbilityCueActor {
    ...
protected:
    void OnCueActive(ObjectHandle target, const AbilityCueParameters& parameters) noexcept override;
    void OnCueRemoved(ObjectHandle target, const AbilityCueParameters& parameters) noexcept override;
};
```

| 함수 | 부르는 때 |
|---|---|
| `OnCueStarted` | `Started` |
| `OnCueActive` | `Active` |
| `OnCueExecuted` | `Executed` |
| `OnCueRemoved` | `Removed`. `target`은 켤 때의 몸 Actor다. 그것이 사라졌거나 켜진 채 `FinishCue()`로 끝나면 null이고 값이 비었다. `Executed`만 받은 Actor와, World가 끝날 때는 오지 않는다 |
| `OnRecycle` | 다 써서 모아 두기 직전. 거짓을 돌려주면 모으지 않고 없앤다 |

에셋의 `actor` 칸은 `CueActorSettings`다. UE는 이 값을 클래스에 두지만 Rocks는 에셋에 둔다. 만들기 전에 알아야 하는 값이고, 에셋에 있으면 쿠킹이 검사하고 디자이너가 코드 없이 고친다.

| 칸 | 기본 | 뜻 |
|---|---|---|
| `type` | 빔 | `ClassRef<AbilityCueActor>`. 비면 Actor를 쓰지 않는다 |
| `perInstigator`, `perSourceObject` | 끔 | 일으킨 Actor나 원본 객체가 다르면 Actor도 따로 쓴다 |
| `repeatsStarted`, `repeatsActive` | 켬 | 이미 받은 Actor에도 `Started`나 `Active`가 올 때마다 다시 부른다 |
| `createsOnExecuted` | 켬 | `Executed`만으로도 Actor를 만든다. 끄면 `Executed`는 이미 켜진 Actor만 받는다. UE의 `HandlesEvent`로 거르는 것에 맞는다 |
| `finishesItself` | 끔 | 켜면 시간으로 끝내지 않는다. Actor가 `FinishCue()`를 부를 때 끝난다 |
| `finishDelayMs` | 0 | `Removed` 뒤 끝날 때까지의 시간. 사라지는 연출을 마칠 시간이다 |
| `executedLifeMs` | 5000 | `Executed`만 받은 Actor가 끝날 때까지의 시간. 0이면 그 프레임에 끝나 보이지 않는다 |
| `preallocated` | 0 | 미리 만들어 둘 수. 64까지다 |

- 자리와 조건은 에셋의 `placement`와 `condition`을 항목과 똑같이 쓴다. 조건은 신호마다 한 번 정해 항목과 나눠 쓴다. `Removed`에는 조건을 보지 않는다. UE는 붙이기를 따로 정하고 늘 대상의 자리에 둔다.
- 한 신호에서 항목을 먼저 내고 Actor를 부른다. `Removed`만은 Actor를 먼저 부른다. 끄는 것은 에셋을 기다리지 않기 때문이다.
- Actor는 (컴포넌트, 몸 Actor, 신호 태그, 에셋)마다 하나다. 같은 것에 온 신호는 그 Actor가 다시 받고, 자리는 옮기지 않는다. 옮길 연출은 `parameters`를 보고 스스로 옮긴다. `Instigator()`는 마지막에 받은 신호의 것으로 바꾼다.
- 끝나 가는 Actor는 새 신호를 받지 않는다. `Removed`를 받은 뒤나 `Executed`만 받은 Actor다. 새 신호에는 새 Actor를 쓴다. 그래서 폭발이 겹쳐도 앞의 것이 끊기지 않는다. UE는 `Executed`를 받은 Actor를 `bAutoDestroyOnRemove`일 때만, 그것도 `Removed`까지 불러 끝낸다. 아니면 다음 신호가 같은 Actor를 다시 쓴다.
- 에셋을 기다리는 동안 `Removed`가 지나간 `Started`는 Actor를 켜지 않는다. 그것을 끝낼 신호가 다시 오지 않기 때문이다. 항목은 낸다.
- `Executed`는 켜진 Actor가 있으면 그것이 받는다. 주기 효과의 불꽃이 틱마다 번쩍이는 것이다.
- `Removed`는 그 신호의 켜진 Actor에게 모두 간다. `perInstigator`로 나눈 것도 신호가 완전히 꺼질 때 함께 끝난다. 효과 하나가 끝날 때마다 `Removed`가 오지는 않기 때문이다(8.2절). 켜진 Actor가 없으면 새로 만들지 않는다.
- 컴포넌트나 몸 Actor가 사라지면 그 프레임의 재생하는 자리에서 끝낸다. 켜져 있었으면 `OnCueRemoved`를 빈 대상으로 먼저 부른다. 몸 Actor가 없으면 새로 만들지 않는다. UE와 같다. UE의 `EndGameplayCuesFor`처럼 한 대상의 연출만 골라 끝내는 함수는 없다. 그 컴포넌트의 효과와 신호를 지우면 함께 끝난다.
- `FinishCue()`는 어디서나 불러도 된다. 재생하는 자리에서 끝낸다. 켜진 채 끝내면 `OnCueRemoved`가 먼저 온다. 신호가 아직 켜져 있어도 다음 신호가 올 때까지 새로 만들지 않는다.
- 소유자는 몸 Actor, `Instigator()`는 일으킨 Actor다. 저장되지 않는다.

다 쓴 Actor는 World마다 클래스별로 모아 두고 다시 쓴다.

- 모을 때 `OnRecycle`을 부르고, 충돌을 끄고, 숨기고, 끄고(`SetEnabled(false)`), 있던 자리에 둔 채 떼고, 소유자를 비운다. 다시 쓸 때는 자리를 잡아 붙이고 소유자를 정한 뒤 되돌린다. 그래서 `OnEnable`과 `OnDisable`은 쓸 때마다 오고, 둘 다 붙어 있는 Actor를 본다. `OnAwake`와 `OnStart`는 한 번만 온다.
- 새 Actor도 끈 채 깨우고 자리를 잡은 뒤 켠다. `OnAwake`까지 정한 숨김과 충돌을 적어 두고 쓸 때마다 되돌린다. 새로 만든 것과 미리 만든 것이 같다.
- 새로 만든 Actor는 `OnStart`보다 `OnCueStarted`가 먼저 온다. 준비는 `OnAwake`에서 한다. 그때는 대상도 자리도 모른다.
- 수명(`initialLifeSpan`)이 있는 Actor는 `OnRecycle`까지만 부르고 없앤다. 다시 쓰는 도중에 사라지기 때문이다.
- 게임이 Actor를 직접 없애도 된다. 끝난 것으로 본다. UE는 오류로 남긴다.
- `preallocated`는 연출 에셋을 모두 읽은 뒤 프레임마다 하나씩 만든다. 같은 클래스를 여러 에셋이 쓰면 가장 큰 수다. 만들지 못하면 Error를 남기고 그 클래스는 미리 만들지 않는다.
- 스스로 끝내는 Actor(`finishesItself`)가 끝나 가는 동안 스크립트가 격리되거나 스크립트를 다시 읽으면(9.7절) 그 프레임에 끝낸다. `FinishCue()`를 부를 것이 없기 때문이다.
- 뿌리 `base`의 자리는 엔진이 정한다. 파생은 보일 것을 그 아래에 붙인다.

`type`이 없는 클래스이거나, `AbilityCueActor`의 파생이 아니거나, 추상 클래스이거나, 시간이 0–60000 ms를 벗어나거나, `preallocated`가 64를 넘으면 쿠킹 오류 `InvalidAbilityCue`다. Sparks로 만드는 것은 9.7절이다.
