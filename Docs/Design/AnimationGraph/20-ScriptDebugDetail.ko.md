# 20. Sparks와 진단 세부(AG8)

[목차](README.ko.md)

## 20.1 범위

| 단계 | 내용 | 먼저 있어야 할 것 |
|---|---|---|
| AG8a | 그래프 함수와 상태 이벤트를 Sparks에 내놓는다 | AG7 |
| AG8b | 실행 상태를 모으는 함수와 그것을 글로 쓰는 함수 | AG7 |
| AG8c | 게임플레이 디버거의 `Animation` 항목 | AG8b, GameplayDebugger(GD2) |

편집기의 실행 표시(AG9)도 AG8b의 자료를 읽는다. 화면에 따로 그리는 명령은 만들지 않는다. UE의 `ShowDebug Animation`에 해당하는 화면이 게임플레이 디버거의 항목이다(AGD74).

## 20.2 Sparks 함수(AG8a)

규칙은 컴포지션의 것과 같다([AnimationComposition 6.11절](../AnimationComposition/06-Playback.ko.md)). 이름은 `string`으로 받아 World의 이름 pool에 넣는다. 리플렉션 함수는 오버로드할 수 없으므로 파라미터의 타입마다 함수를 둔다(AGD72).

| Sparks 함수(`SkeletalMeshComponent`) | 돌려주는 값 |
|---|---|
| `SetAnimationGraph(graph: Soft<AnimationGraph>?)` | `Result<void>` |
| `IsAnimationGraphPlaying()` | `bool` |
| `SetAnimationParameterBool(name, value: bool)`, `…Int(name, value: int32)`, `…Float(name, value: float32)`, `…Vec2`, `…Vec3`, `…Name(name, value: string)` | `Result<void>` |
| `AnimationParameterBool(name)`, `…Int`, `…Float`, `…Vec2`, `…Vec3`, `…Name` | `bool?`, `int32?`, `float32?`, `vec2?`, `vec3?`, `string?` |
| `SetAnimationLayer(layer, graph: Soft<AnimationGraph>?)`, `ResetAnimationLayer(layer)` | `Result<void>` |
| `IsAnimationLayerLoadPending(layer)` | `bool` |
| `CurrentAnimationState(machine)` | `string?` |
| `AnimationStateWeight(machine, state)`, `AnimationStateSeconds(machine)` | `float32?` |
| `RequestAnimationTransition(name, lifetime: float32)` | `Result<void>` |
| `ClearAnimationTransitionRequests(name)` | 없음 |
| `SetPostProcessGraph(graph: Soft<AnimationGraph>?)`, `SetPostProcessEnabled(isEnabled)` | `Result<void>`, 없음 |

- 오류와 경로(`Upper/Recoil`, `PostProcess/…`)의 규칙은 C++ 함수와 같다.
- 값을 넣는 함수는 이름을 pool에 넣는다. 읽는 함수는 찾기만 한다. 없는 이름이면 값이 없다. 예외가 둘 있다. `PostProcess`는 엔진의 이름이므로 없으면 넣는다. 파라미터의 경로(`Upper/Recoil`)는 아무도 전체 글자를 pool에 넣지 않으므로, 파라미터를 읽는 함수는 경로를 이루는 이름이 모두 pool에 있으면 그 경로를 넣고 읽는다. 모르는 이름이나 빈 이름(`None`, `_5`)이 하나라도 있거나, 그래프가 부를 수 있는 깊이보다 긴 경로면 넣지 않는다. 그래서 스크립트가 모르는 글자를 아무리 물어도 pool이 늘지 않는다. 늘 수 있는 것은 이미 아는 이름을 이은 파라미터 경로뿐이다.
- 이름은 World의 pool에서 찾는다. 메시 에셋의 이름도 같은 pool에 있어야 한다(엔진은 pool 하나를 쓴다). 다르면 값을 넣지 못하고(`StaleHandle`) 읽는 함수는 비어 있다.
- `ClearAnimationTransitionRequests`의 빈 문자열은 전부다. 비어 있지 않은 이름이 pool에 없으면 요청이 있을 수 없으므로 아무것도 하지 않는다. 빈 이름으로 바꾸어 전부 지우지 않는다.
- `AnimationStateSeconds`는 C++의 `double`을 `float32`로 준다.
- 여러 레이어를 함께 바꾸는 `SetAnimationLayers`와 동기 그룹 읽기는 구조체의 배열이 필요하므로 C++에만 둔다. 스크립트에서 엔진 구조체를 만들 수 있게 되면 더한다.
- `AnimationGraph` 에셋 타입을 스크립트에 노출한다.

| Sparks 이벤트 | 인자 |
|---|---|
| `AnimationStateChanged` | `machine: string, previous: string, next: string` |

처리기가 도는 때, 문자열 할당 실패, 처리기가 없을 때의 규칙은 컴포지션의 이벤트와 같다. C++ 이벤트 바로 뒤에 낸다. C++ 처리기가 컴포넌트를 파괴했으면 내지 않는다.

```
class Hero : Actor {
    @edit var Body: SkeletalMeshComponent?;
    var Speed: float32 = 0.0;

    on Tick() {
        if (let mesh = Body) {
            _ = mesh.SetAnimationParameterFloat("Speed", Speed);
        }
    }

    on Body.AnimationStateChanged(machine: string, _: string, next: string) {
        if (machine == "Locomotion" && next == "Land") {
            ShakeCamera();
        }
    }
}
```

## 20.3 실행 상태 모으기(AG8b)

```cpp
// 도는 그래프와 마지막 갱신의 모습을 out에 모은다. 인스턴스를 바꾸지 않는다. 오류: 할당 실패.
// 그때 out은 비어 있다.
Result<void> AnimationGraphInstance::CollectTrace(AnimationGraphTrace& out) const noexcept;
```

`AnimationGraphTrace`는 아래 배열을 갖는다. 다시 부르면 지우고 채우며 자리를 다시 쓴다. 원소의 타입은 `AnimationGraph/Trace/`에 있다.

| 배열 | 원소 |
|---|---|
| `graphs` | 도는 그래프: 경로, 연결(`AnimationGraphBinding`), 다음 갱신에 대신 끼울 연결(없으면 nullptr), 부른 그래프의 번호와 부르는 노드의 번호, `nodes`에서 이 그래프의 범위. 바깥 그래프가 앞이다 |
| `nodes` | 마지막 갱신에 돈 pose 노드: 그래프의 번호, 노드의 번호, 가중, root motion의 비율, 입력 pose면 자세를 주는 바깥 노드의 번호. 그래프마다 노드의 번호 순서다 |
| `playbacks` | 재생: `nodes`의 번호, 클립인지 블렌드인지와 그 번호, 위치와 길이(블렌드면 0–1의 위치와 1), 가중, 동기 그룹, 이끄는지, 마커로 맞췄는지 |
| `machines` | 돈 상태 기계: 경로, `nodes`의 번호, 지금 상태, 머문 시간 |
| `states` | 가중이 있는 상태: `machines`의 번호, 이름, 가중 |

- 갱신한 적이 없거나 마지막 갱신이 실패했으면 `graphs`만 채운다. 실패했으면 `updateFailed`가 참이다. 갱신한 적이 없는 것과 구별한다.
- 돌지 않은 노드는 넣지 않는다. 편집기는 `graphs`의 프로그램에서 노드 전체를 읽고 `nodes`에 없는 것을 흐리게 보인다.
- 가중은 주 그래프의 결과에서 차지하는 비율이다. 재생의 가중은 노드의 가중에 재생의 몫을 곱한 것이다.
- 그 안의 연결 포인터는 다음 갱신, `SetLayer`, `Reset`까지 유효하다. 오래 둘 쪽은 필요한 값을 옮긴다.
- 갱신에는 비용을 더하지 않는다. 부를 때만 모은다. 동기 그룹을 이끌었는지만 갱신이 재생마다 적는다(`AnimationSyncRecord::leads`).
- 재생은 마지막 갱신의 목록에서 읽는다. 그 목록이 단위 안의 노드를 가리키므로 단위를 갈아 끼울 때 비운다.

## 20.4 글로 쓰기(AG8b)

```cpp
// 쓸 부분이다. 디버거는 켠 것만 고른다.
struct SkeletalMeshAnimationDescription {
    bool states = true;        // 파라미터, 레이어, 상태 기계
    bool playbacks = true;     // 재생과 동기 그룹
    bool nodes = true;
    bool compositions = true;
    bool curves = false;       // 수가 많아 처음에는 쓰지 않는다
};

Result<void> SkeletalMeshComponent::DescribeAnimation(
    StringBuilderBase& out, const SkeletalMeshAnimationDescription& parts = {},
    Array<SkeletalMeshAnimationLine>* lines = nullptr) const noexcept;
```

사람이 읽을 여러 줄의 글을 붙인다. 언어는 영어다. 로그, 콘솔, 시험이 쓴다.

```text
Animation graph: /Game/Hero/AG_Hero (playing)
Parameters:
  Speed: 320.50
  IsAiming: true
  Upper/Recoil: 0.25 (given)
Layers:
  Upper: /Game/Hero/AG_Rifle (loading /Game/Hero/AG_Sword)
State machines:
  Locomotion: Run 0.12s [Walk 40%, Run 60%]
    transition Walk -> Run 0.12/0.20s 60%
Playbacks:
  Clip /Game/Hero/Run_Fwd 80% 0.35/0.80s [Legs, leader, markers]
  Clip /Game/Hero/Walk_Fwd 20% 0.41/1.10s [Legs, markers]
  Blend /Game/Hero/Lean 100% at 0.25
Nodes:
  Output Pose 100%
    Slot 100%
      State Machine "Locomotion" 100%
        Play Clip 20%
        Play Clip 80%
Compositions:
  /Game/Hero/Reload Loop 0.42s 100%
Post process graph: /Game/Hero/AG_LookAt (playing)
Parameters:
...
```

- 첫 줄은 재생 방식을 쓴다. 단일 재생이면 `Single animation: 에셋 0.35/0.80s`(블렌드면 `at 0.25`, 로드 전이면 `(loading)`)이고 고른 것이 없으면 `Single animation: none`, 단일 재생을 시작하지 않았거나, 읽지 못했거나, 메시와 연결하지 못했으면 `(not playing)`이다. 엔진이 방식을 정하지 않으면 `Custom`이다. 그래프면 에셋 뒤에 상태를 쓴다: `(playing)`, `(loading)`, `(not playing)`. 재생하고 있지만 마지막 갱신이 실패했으면 `(update failed)`이고 상태 기계부터 노드까지는 쓰지 않는다. `(loading)`은 그래프나 기억한 레이어의 로드를 실제로 기다리는 때만이다. 메시가 없거나 `enableAnimation`이 꺼졌으면 `(not playing)`이다. 후처리가 LOD 때문에 쉬며 시작해 한 번도 갱신하지 않은 것은 실패가 아니다. 그래프가 없으면 `Animation graph: none`이다.
- 다른 컴포넌트의 pose를 따르면 `Follows: 객체 경로` 한 줄만 쓴다.
- 쓸 것이 없는 부분은 제목도 쓰지 않는다. 후처리를 쓰지 않으면 `Post process graph`도 쓰지 않는다. 껐거나 주 그래프와 같은 그래프여서 돌지 않는 것도 그렇다. LOD 때문에 쉬면 `(skipped at this LOD)`다.
- 에셋은 `AssetManager::PathOf`의 경로다. 경로가 없으면 id를 쓴다.
- 파라미터는 도는 그래프의 순서(20.3절의 `graphs`)로, 그 안에서는 선언한 순서로 쓴다. 불린 그래프의 것은 경로를 붙인다. 값은 다음 갱신에 쓸 것이다(15.4절의 읽는 순서). 부르는 노드의 핀이 정하는 것은 끝에 `(given)`을 붙인다. 그런 이름 값은 글자를 되찾을 수 없으므로(13.2절) `(given)`만 쓴다. 재생하지 않으면 로드한 그래프가 선언한 것만 쓴다.
- 파라미터의 경로는 이름 pool에 넣고 읽는다. 그래프에 있는 것만 넣으므로 pool이 한없이 늘지 않는다.
- 레이어는 지금 도는 그래프를 쓴다. 로드가 끝나 다음 갱신에 끼울 것이 있으면 `(next 에셋)`을, 로드를 기다리는 것이 있으면 `(loading 에셋)`을 붙인다. 함께 고른 것을 기다리느라 기본 그래프로 되돌리지 못했으면 `(resetting)`이다. 거부된 레이어는 기다리는 것이 아니므로 표시하지 않는다.
- 상태는 상태 기계가 가진 순서다. 분기점에 머물면 상태의 이름 대신 `(junction)`이다. 섞고 있는 전이는 그 아래에 시작한 순서로 한 줄씩 쓴다: 떠난 상태와 도착하는 상태, 흐른 시간과 섞는 시간, 도착하는 상태로 간 비율. 관성 전이처럼 섞는 시간이 없는 것은 쓰지 않는다.
- 노드의 이름은 등록표의 표시 이름이고 상태 기계, 부르는 노드, 입력 pose는 자기 이름을 붙인다. 출력에서 입력으로 내려가며 두 칸씩 들여 쓴다. 마지막 갱신에 돌지 않은 것은 쓰지 않는다. 저장한 pose처럼 여러 곳에서 읽는 노드는 처음 나온 곳에만 입력을 펴고, 다음부터는 뒤에 `(above)`를 쓴다. 부르는 노드의 안쪽은 그 노드 아래에, 바깥에서 준 자세는 입력 pose 아래에 편다. 들여쓰기는 32단에서 멈춘다. 그보다 깊은 것도 줄은 나온다.
- 도는 컴포지션은 시작한 순서로 에셋, 섹션, 시간, 가중을 쓴다. 뒤에 `paused`, `blending out`, `at end`를 `[ ]` 안에 붙인다. 로드를 기다리는 것은 에셋 뒤에 `(loading)`만 붙여 그다음에 쓴다. 그래프가 없어도 쓴다.
- 커브는 맨 끝에 쓴다. 마지막 평가의 이름과 값이다. pose를 계산하지 않았으면 비어 있다.
- 셋째 인자로 `Array<SkeletalMeshAnimationLine>`을 주면 줄마다 글 안의 자리(`begin`, `size` — 줄 바꿈은 빼고)와 종류를 붙인다. 화면이 줄의 색을 정할 때 쓴다. 글을 다시 읽어 뜻을 찾지 않게 한다. 종류는 제목(`Title`), 내용(`Item`), 동기 그룹을 이끄는 재생(`Leading`), 가중이 0%로 보이는 재생·노드·컴포지션(`Idle`), 마지막 갱신이 실패한 그래프의 제목(`Failed`)이다. 넘치거나 메모리가 모자라 한 글자도 쓰지 못한 줄은 붙이지 않는다. 쓰다가 끊긴 줄은 쓴 데까지가 줄이다.
- 오류는 할당 실패와 이름 pool의 오류뿐이다. 그때까지 붙인 글은 남고, 그것은 늘 전체 글의 앞부분이다. 길이가 정해진 builder(`FixedStringBuilder`)는 Core의 규칙대로 넘친 글을 버리고 성공한다. 잘렸는지는 `out.Truncated()`로 안다.
- 컴포넌트를 바꾸지 않는다. 이벤트 처리기 안에서도 부를 수 있다. 스레드는 게임 스레드다.

## 20.5 디버거 항목(AG8c)

모듈 `AnimationDebug`가 `GameplayDebuggerCategoryOffer`로 `Animation` 항목을 올린다. `WorldIntegration`과 `GameplayDebugger`에 기댄다. `WorldIntegration`은 디버거를 모른다. 항목을 `WorldIntegration` 안에 두면 디버거와 함께 `Gameplay`와 `InputActions`가 메시를 쓰는 모든 프로그램에 들어오므로 모듈을 나눈다. 항목을 쓸 프로그램이 이 모듈을 넣는다. 대상이 필요하고 처음에는 꺼져 있다. 자리는 정하지 않고 빈 것을 받는다. 100ms마다 다시 모은다.

첫 줄은 부분 다섯의 켜짐과 키다. 켠 것은 초록, 끈 것은 회색이다. 그 아래에 대상의 `SkeletalMeshComponent`마다 20.4절의 글에서 켠 부분을 보인다. 첫 줄(재생 방식과 에셋)은 부분을 모두 꺼도 나온다. 컴포넌트가 둘 이상이면 앞에 이름을 쓰고, 하나도 없으면 `Skeletal mesh: none`이다. 켠 부분은 플레이어마다 기억한다(항목의 객체가 플레이어마다 하나다).

| 키 | 부분 | 처음 | UE |
|---|---|---|---|
| `Alt+1` | 노드 | 켜짐 | `Graph` |
| `Alt+2` | 재생과 동기 그룹 | 켜짐 | `SyncGroups` |
| `Alt+3` | 컴포지션 | 켜짐 | `Montages` |
| `Alt+4` | 상태 기계와 파라미터 | 켜짐 | 없음 |
| `Alt+5` | 커브 | 꺼짐 | `Curves` |

키가 `Shift`가 아니라 `Alt`인 까닭: `Abilities` 항목이 `Shift+1`부터 넷을 쓴다. 능력과 애니메이션은 함께 켜 놓고 보는 일이 많다.

색은 줄의 종류를 따른다: 제목은 흰색, 내용은 노란색, 이끄는 재생은 초록, 가중이 0%인 것은 회색, 갱신에 실패한 그래프는 붉은색이다. 메모리가 모자라 글을 다 쓰지 못하면 쓴 데까지 보이고 `(incomplete)`다.

## 20.6 시험

- Sparks: 함수마다 성공과 오류 하나, 타입이 다른 값, 없는 이름을 읽을 때 pool이 늘지 않는 것, 모르는 이름으로 지우기가 다른 요청을 지우지 않는 것, 이벤트의 인자와 순서, C++ 처리기가 컴포넌트를 파괴할 때, World에 이름 pool이 없을 때. 컴파일한 스크립트로 묶음 하나.
- 모으기: 섞기의 가중, 부르는 그래프와 레이어, 저장한 pose, 상태 기계의 전이 도중, 동기 그룹, 갱신 전과 실패한 뒤, 레이어를 갈아 끼운 바로 뒤, 할당마다 실패를 넣기, 모은 뒤의 갱신 결과가 모으지 않은 것과 같음.
- 글: 위의 예와 같은 모양의 golden, 재생 방식과 상태마다 첫 줄, 부르는 그래프의 경로와 `(given)`, 기다리는 레이어, 두 번 읽는 저장한 pose, 컴포지션, 후처리, 부분 고르기, 경로가 없는 에셋, 쓰는 도중의 할당 실패.
- 줄의 종류: 줄의 자리가 글과 맞음(앞에 다른 글이 있을 때도), 이끄는 재생, 0%인 재생과 노드, 실패한 그래프, 줄 배열의 할당 실패.
- 디버거 항목: 부분마다 켜고 끄기, 색, 컴포넌트가 둘인 대상과 없는 대상, leader를 따르는 컴포넌트, 모듈이 항목을 올림.
