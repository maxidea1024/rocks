# Render target 텍스처 — Sparks

[설계 문서](README.ko.md)의 일부다. 앞 장은 [에디터와 지형](05-Editor.ko.md)이다. 단계 RT7이고 아직 설계만 있다.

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
| RTD14 | 실패는 원인 Warning 한 줄이고, 만드는 함수는 null, 나머지는 `false`다 | `World.Audio`와 같은 규칙이다. 스크립트가 멈추지 않는다 |
| RTD15 | 픽셀 읽기는 이 단계에 넣지 않는다 | 읽기는 몇 프레임 뒤에 끝난다. UE처럼 GPU를 기다리는 함수는 두지 않고, 기다리는 함수의 모양은 쓰는 곳이 생길 때 정한다 |

### 13.3 선언

`RenderTargetFormat`은 `RenderTargetTextureFormat`과 같은 이름과 순서다.

| 타입 | 함수 | C++ |
| --- | --- | --- |
| `RenderingSystem` | `CreateRenderTarget(width: int, height: int, format: RenderTargetFormat): RenderTarget?` | `RenderTargetScene::Create`. 2D이고 mip은 하나다 |
| | `OpenRenderTarget(asset: RenderTargetTexture2D): RenderTarget?` | `RenderTargetScene::AddUser` |
| | `CreateMaterial(parent: MaterialInterface): DynamicMaterial?` | `RenderMaterialScene::CreateRuntimeMaterial` |
| `RenderTarget` | `Width(): int`, `Height(): int` | `FindShape` |
| | `Resize(width: int, height: int): bool` | `Reshape` |
| | `Clear(color: vec4): bool` | `Clear`, 이어서 `FinishWrite` |
| | `Draw(material: DynamicMaterial): bool` | `DrawMaterial` |
| `DynamicMaterial` | `SetScalar(name: Name, value: float): bool` | `SetScalar` |
| | `SetVector(name: Name, value: vec4): bool` | `SetVector` |
| | `SetTexture(name: Name, texture: Texture): bool` | `SetTexture` |
| | `SetRenderTarget(name: Name, target: RenderTarget): bool` | 실행 중 대상은 `SetRenderTarget`, 에셋은 `SetTexture` |

- `Draw`의 `true`는 요청을 받았다는 뜻이다. 그리기는 다음 packet에 실리고, 뒤에 실패하면 C++이 Error를 남긴다(7장).
- 렌더 연결이 없는 World(전용 서버)에서 만들기는 되고 `Clear`와 `Draw`는 `false`다. 이때는 Warning을 남기지 않는다. 서버에서 정상인 상태다.
- 같은 대상을 한 프레임에 여러 번 그리면 부른 순서대로 그린다.

예:

```
class RippleBrush : Actor {
    var Target: RenderTarget? = null;
    var Ripple: DynamicMaterial? = null;
    on Enable() {
        Target = World.Rendering.CreateRenderTarget(256, 256, RenderTargetFormat.RGBA16Float);
        Ripple = World.Rendering.CreateMaterial(Asset("/Game/Effects/M_Ripple"));
    }
    fn Splash(strength: float) {
        Ripple?.SetScalar("Strength", strength);
        if (Target != null && Ripple != null) { Target.Draw(Ripple); }
    }
}
```

### 13.4 구현 전에 확인할 것

앞의 넷은 Sparks 세션에 묻는다. 답에 따라 13.3절의 모양이 달라질 수 있다.

1. 유지 자원을 다른 함수의 인자로 줄 수 있는지다(`Draw`, `SetRenderTarget`). 지금 있는 유지 자원 셋은 수신자로만 쓴다.
2. 함수의 인자로 쓰는 host 정의 `enum`이 있는지다.
3. 문자열 리터럴이 `Name` 인자로 바뀌는지다.
4. 예의 null 검사와 `?.` 문법이 맞는지다.
5. `Texture`, `RenderTargetTexture2D`, `MaterialInterface`에 `ScriptType`이 없다. 붙이면 스크립트 필드와 `Asset(...)`에 쓸 수 있는 타입이 된다.

### 13.5 시험

- 함수마다 양성 하나와 실패 하나, 값이 끝날 때 사용자 수가 하나 줄어듦, 같은 session의 다시 묶기.
- 에셋과 실행 중 대상에 같은 스크립트, 렌더 연결이 없는 World, 다른 World의 값.
- `EveryHostMember.spark`에 모든 함수를 더한다(ScriptRuntime 53장 a-D6).
- 편집 World의 구간(EI13a) 안에서 부르기는 EI13a 뒤에 더한다.
