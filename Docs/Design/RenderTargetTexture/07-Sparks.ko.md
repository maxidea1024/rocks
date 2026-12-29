# Render target 텍스처 — Sparks

[설계 문서](README.ko.md)의 일부다. 앞 장은 [에디터와 지형](05-Editor.ko.md)이다. 단계 RT7이다. 코드는 모듈 `ScriptRendering`에 있고 아직 빌드하지 않았다.

## 13. Sparks에서 만들고 그리기

Sparks 스크립트가 render target과 런타임 머티리얼을 만들고, 값을 바꾸고, 그린다. 첫 소비자는 지형의 스크립트 brush(TN15)다. brush의 그리기 함수는 편집 World에서 돈다(ScriptRuntime EI13a).

### 13.1 UE

- `UKismetRenderingLibrary`(`Engine/Classes/Kismet/KismetRenderingLibrary.h`): `CreateRenderTarget2D`(48), `ClearRenderTarget2D`(42), `ResizeRenderTarget2D`(74), `ReleaseRenderTarget2D`(67), `DrawMaterialToRenderTarget`(82), `ReadRenderTarget…`(152–198).
- 머티리얼 값은 `UMaterialInstanceDynamic`의 `SetScalarParameterValue`, `SetVectorParameterValue`, `SetTextureParameterValue`로 바꾼다.
- 두 객체 모두 GC가 거둔다. 그래서 UE에는 일찍 놓는 `ReleaseRenderTarget2D`가 따로 있다.

### 13.2 결정

| 번호 | 결정 | 까닭 |
| --- | --- | --- |
| RTD11 | 새 모듈 `ScriptRendering`이 `World.Rendering`(schema 이름 `RenderingSystem`)에 host 정의 함수를 넣는다 | 오디오(`World.Audio`, ScriptRuntime 30장)와 같은 모양이다. ScriptWorld는 렌더 모듈을 모른 채로 남는다 |
| RTD12 | render target과 런타임 머티리얼은 유지 자원(`held`) `RenderTarget`과 `DynamicMaterial`이다 | 번호는 객체가 아니라 사용자 수로 산다. 값이 끝나면 사용자 하나를 뺀다. 그래서 UE의 Release 함수가 필요 없다 |
| RTD13 | 에셋도 `RenderTarget` 값으로 연다(`OpenRenderTarget`) | 그 뒤의 함수가 에셋과 실행 중 render target을 가리지 않는다(`RenderTargetRef`와 같다) |
| RTD14 | 실패는 원인 Warning 한 줄이다. 만드는 함수는 null을 주고, 나머지는 돌려주는 값이 없다 | 스크립트가 멈추지 않는다. `bool`을 돌려주면 쓰지 않은 결과가 오류(S0713)라 부르는 자리마다 `_ =`를 써야 한다. `LoopHandle.Stop`과 같은 모양이다 |
| RTD15 | 픽셀 읽기는 이 단계에 넣지 않는다 | 읽기는 몇 프레임 뒤에 끝난다. UE처럼 GPU를 기다리는 함수는 두지 않고, 기다리는 함수의 모양은 쓰는 곳이 생길 때 정한다 |

### 13.3 선언

형식은 에셋이 쓰는 enum `RenderTargetTextureFormat`을 그대로 받는다. 색은 엔진 타입 `Color`다.

| 타입 | 함수 | C++ |
| --- | --- | --- |
| `RenderingSystem` | `CreateRenderTarget(width: int, height: int, format: RenderTargetTextureFormat): RenderTarget?` | `RenderTargetScene::Create`. 2D이고 mip은 하나다 |
| | `OpenRenderTarget(asset: RenderTargetTexture2D): RenderTarget?` | `RenderTargetScene::AddUser` |
| | `CreateMaterial(parent: MaterialBase): DynamicMaterial?` | `RenderMaterialScene::CreateRuntimeMaterial` |
| `RenderTarget` | `Width(): int`, `Height(): int` | `FindShape` |
| | `IsReady(): bool` | `FindShape`가 답하는지 |
| | `Resize(width: int, height: int)` | `Reshape` |
| | `Clear(color: Color)` | `Clear`, 이어서 `FinishWrite` |
| | `Draw(material: DynamicMaterial?)` | `DrawMaterial` |
| `DynamicMaterial` | `SetScalar(name: string, value: float)` | `SetScalar` |
| | `SetVector(name: string, value: Color)` | `SetVector` |
| | `SetTexture(name: string, texture: Texture)` | `SetTexture` |
| | `SetRenderTarget(name: string, target: RenderTarget?)` | 실행 중 대상은 `SetRenderTarget`, 에셋은 `SetTexture` |

- `Draw`는 요청을 받는 데까지다. 그리기는 다음 packet에 실리고, 뒤에 실패하면 C++이 Error를 남긴다(7장).
- **유지 자원 인자.** 매개변수는 `?`를 붙여 선언한다. 유지 자원 필드는 늘 `T?`라서 `?`가 없으면 필드를 줄 수 없다. null을 받으면 Warning을 남기고 아무것도 하지 않는다. 인자는 부르는 동안만 빌린다. `SetRenderTarget`은 부른 뒤에도 대상을 쓰므로 C++의 머티리얼이 자기 몫의 사용자를 따로 더한다. 새로 만든 자원을 바로 인자로 줄 수는 없다(Sparks SD104).
- **이름.** Sparks에는 `Name` 타입이 없어 `string`으로 받는다. C++은 `NamePool::TryIntern`으로 풀에 더한다. 머티리얼의 파라미터 이름은 머티리얼을 읽은 뒤에야 풀에 들어올 수 있어서, 풀에 없다는 것만으로 틀린 이름이라고 할 수 없다. 머티리얼에 없는 이름을 가리는 일은 C++의 파라미터 설정과 같다.
- **에셋의 크기.** 연 에셋의 `Width`와 `Height`는 장면이 가진 모양이다. 렌더 캐시가 아직 읽지 않았거나 렌더 연결이 없으면 열 때 상주하던 에셋의 크기를 준다. 그것도 모르면 0이다.
- **읽는 중인 에셋.** `OpenRenderTarget`은 에셋을 기다리지 않는다. 연 자리에서 바로 부른 `Clear`와 `Draw`는 줄에 서서 기다리고 부른 순서대로 나간다. `Resize`는 `NotReady` Warning이다. 읽었는지는 `IsReady()`가 답한다. 실행 중에 만든 것은 늘 참이고, 렌더 연결이 없는 World의 에셋은 늘 거짓이다.
- **크기 바꾸기와 순서.** `Draw`를 부른 프레임에 `Resize`를 부르면 앞 그리기는 버려지고 C++이 Error를 남긴다(7장의 `StaleHandle`). 크기를 바꾼 뒤에 다시 그린다. 장치가 만들지 못하는 크기면 Warning을 남기고 앞 크기로 둔다.
- **값의 번호.** host 값의 번호는 `세대 << 16 | 칸`이다. 끝난 값의 번호가 다른 값을 가리키지 않는다. 종류마다 동시에 65536개까지다. 넘으면 Warning을 남기고 null을 준다.
- 렌더 연결이 없는 World(전용 서버)에서 만들기는 되고 `Clear`와 `Draw`, 에셋의 `Resize`는 아무것도 하지 않는다. 이때는 Warning을 남기지 않는다. 서버에서 정상인 상태다.
- 같은 대상을 한 프레임에 여러 번 그리면 부른 순서대로 그린다.

예:

```
class RippleSurface : Actor {
    var Target: RenderTarget? = null;
    var Ripple: DynamicMaterial? = null;
    on Enable() {
        Target = World.Rendering.CreateRenderTarget(256, 256, RenderTargetTextureFormat.RGBA16Float);
        Ripple = World.Rendering.CreateMaterial(Asset("/Game/Effects/M_Ripple"));
    }
    fn Splash(strength: float) {
        Ripple?.SetScalar("Strength", strength);
        Target?.Draw(Ripple);
    }
}
```

- 필드는 null 검사로 좁혀지지 않으므로 늘 `?.`로 부른다(S0412). `if (let …)`도 유지 자원에는 쓸 수 없다(S0903).
- 편집 World에서는 `on Enable` 같은 수명 hook이 돌지 않는다. 지형의 스크립트 brush는 재정의한 그리기 함수에서 처음 쓸 때 만든다: `if (Target == null) { Target = World.Rendering.CreateRenderTarget(…); }`. 지역 변수에 담으려면 같은 블록에 `await`가 있어야 하므로(S0905) brush는 필드에 담는다.

### 13.4 다른 모듈에서 바뀐 것

1. `Texture`와 `RenderTargetTextureFormat`에 `ScriptType`을 붙였다. 파생 텍스처도 스크립트 필드와 `Asset(...)`에 쓸 수 있는 타입이 된다. `MaterialBase`에는 이미 있다.
2. `ScriptHostValueKind`에 `RenderTarget`과 `DynamicMaterial`을 더했다.
3. `ScriptWorldContext`에 null 아닌 계산 속성 `Rendering`이 있다. `ScriptWorldSubsystem`이 문맥과 함께 만든다.
4. `ScriptProgramHost`가 bridge를 넣는다. `WorldIntegration`은 보통 Runtime 모듈이라 전용 서버도 링크한다.
5. 유지 자원을 인자로 주는 규칙(SD104)과 편집 World의 구간(EI13a)은 본선에 있다. enum을 인자로 받는 host 함수는 `World.SetLayer`가 먼저 있었다. 묶기 서술자에서 enum은 `e`다(`CreateRenderTarget`은 `x,i64,i64,e>?<x>`).

### 13.5 시험

- 함수마다 양성 하나와 실패 하나, 값이 끝날 때 사용자 수가 하나 줄어듦, 같은 session의 다시 묶기.
- `enum` 인자의 값마다 실행 한 번, 유지 자원 인자의 값과 null, 인자로 준 대상을 스크립트가 놓은 뒤의 머티리얼.
- 에셋과 실행 중 대상에 같은 스크립트, 렌더 연결이 없는 World, 다른 World의 값.
- `EveryHostMember.spark`에 모든 함수를 더한다(ScriptRuntime 53장 a-D6).
- 편집 World의 구간(EI13a) 안에서 부르기는 지형의 스크립트 brush(TN15)의 시험이 본다.
