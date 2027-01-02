# 머티리얼로 그리기

[Render target 텍스처 설계](README.ko.md)의 일부.

## 7. 머티리얼로 그리기

UE `DrawMaterialToRenderTarget`(`KismetRenderingLibrary.cpp` 164–229)에 대응한다. 머티리얼 하나를 2D render target 전체의 사각형에 그린다.

### 7.1 부르는 쪽

창구는 `RenderTargetScene::DrawMaterial(target, material, done) → 번호`다. `material`은 `SceneMaterialRef`(머티리얼 에셋이나 런타임 머티리얼)이고, `done`은 결과를 한 번 받는 함수다(비워도 된다).

- **바로 그리지 않는다.** UE는 부른 자리에서 머티리얼의 컴파일을 기다린다. Rocks는 요청을 줄에 넣고 다음 packet에 싣는다. 머티리얼의 에셋, 텍스처, 셰이더를 읽는 중이면 준비될 때까지 요청이 줄에 남는다. 스트리밍하는 텍스처는 모든 mip이 올라올 때까지 기다린다(7.4절). 같은 프레임에 그 대상을 읽는 같은 World의 view는 그린 결과를 본다.
- **값은 부른 때의 것이다.** 한 틱에 "값을 바꾸고 그린다"를 되풀이하면 그림마다 값이 달라야 한다(UE와 같다). packet에는 머티리얼마다 마지막 값 하나만 실리므로, 런타임 머티리얼은 부른 때의 값을 사본에 담아 그 사본으로 그린다(7.4절). 에셋 머티리얼은 사본이 없다. 장면의 시간(시간, 실제 시간, 프레임 간격)도 부른 때의 값을 요청이 갖는다. view가 없는 packet에는 시간이 없기 때문이기도 하다.
- **순서.** 요청은 World 안에서 부른 순서대로 그린다. 앞 요청이 아직 준비되지 않았으면 뒤 요청도 기다린다. 앞의 결과를 뒤에서 읽을 수 있고, 무엇을 읽는지는 셰이더가 준비된 뒤에야 알기 때문이다. 대신 컴파일 중인 머티리얼 하나가 그 World의 다른 대상까지 늦춘다. 한 에셋을 여러 World가 그리면 World 사이의 순서는 정하지 않는다.
- **아직 읽지 못한 대상.** 에셋 대상을 읽는 중이면 요청을 받아 두고 기다린다. 2D가 아니거나 그릴 수 없는 형식인 것을 읽은 뒤에 알면 그 오류는 `done`으로 간다.
- **취소.** `CancelDraw(번호)`는 `done`을 부르지 않게 하고, 아직 보내지 않은 요청이면 버린다. 이미 보낸 요청은 그려질 수 있다. 그래서 취소는 대상이 그대로라고 약속하지 않는다.
- **다른 쓰기.** `Clear`는 같은 줄에 넣어 순서를 지킨다. 대상을 아직 읽는 중이면 줄이 비어 있어도 줄에 넣어 기다린다. 줄의 한계에 함께 세고, 실패는 Error로 남긴다. `Upload`는 lane 작업이라 packet보다 앞선다. 줄이 비고 보낸 요청의 결과가 모두 올 때까지, 대상과 상관없이 `Busy`다. 다른 대상이라도 줄의 그리기가 읽을 수 있다. `WriteTarget`으로 그래프에서 쓰는 쪽(지형, Plume)은 줄과 순서를 맞추지 않는다. 그 pass는 줄의 요청 뒤, view 앞이다.
- **읽기.** `Read`는 그리기를 기다리지 않는다. 그린 내용을 읽으려면 `done`에서 부른다. 그 사이에 뒤 요청이 같은 대상에 그렸으면 그것까지 읽힌다.
- **끝.** 다 그리면 `FinishRenderTargetWrite(UpToDate)`를 창구가 부른다. mip은 같은 그래프에서 이미 만들었다. 내용 번호는 그린 것이 확인된 뒤에 오른다. 기다리는 동안 프레임마다 오르면 그림자 캐시가 계속 버려지기 때문이다. 그래서 이 텍스처를 읽는 머티리얼의 그림자는 몇 프레임 늦게 바뀐다.
- **`done`이 불리는 때.** 연결이 통지를 받는 자리, 곧 틱에서 프레임을 열기 전이다. 그 안에서 `DrawMaterial`, `CancelDraw`, `Read`를 불러도 된다. 새 요청은 줄의 끝에 붙는다. 연결을 떼면 남은 요청이 `Cancelled`로 끝나고, 그 안에서 부른 `DrawMaterial`은 `Unsupported`다. World를 닫을 때는 부르지 않는다. 프레임을 여는 동안(packet을 채우는 동안) 창구를 부르면 다른 창구처럼 치명 오류다.
- 줄은 World마다 1024개까지다. 넘으면 `CapacityExceeded`다. packet 하나에는 앞에서부터 256개까지 싣고 나머지는 다음 packet이 싣는다.
- 여러 쓰기와 읽기를 한 차례로 이으려면 묶음을 쓴다(7.7절).
- 프레임이 돌아야 줄이 비워진다. 화면이 그대로면 쉬는 호스트(에디터)는 줄이 빌 때까지 프레임을 낸다(`RenderSceneConnection::HasRenderTargetDraws`).

바로 돌려주는 오류:

| 오류 | 까닭 |
| --- | --- |
| `Unsupported` | 장면 연결이 없다(전용 서버), 대상이 정수 형식이다 |
| `UnsupportedCapability` | 장치가 대상의 형식에 블렌드하며 그리지 못한다(4.2절의 `Blendable`) |
| `NotFound` | 모르는 대상이나 머티리얼 |
| `InvalidArgument` | 빈 번호 |
| `TypeMismatch` | 대상이 2D가 아니다. UE도 2D만 받는다 |
| `CapacityExceeded` | 줄이 찼다 |

`done`이 받는 오류:

| 오류 | 까닭 |
| --- | --- |
| `InvalidArgument` | 머티리얼의 영역이 Surface나 UserInterface가 아니다. 머티리얼이 그 대상을 텍스처로 읽는다 |
| `UnsupportedCapability` | 쿠킹한 Surface 머티리얼에 이 용도의 셰이더가 없다(7.3절). 머티리얼이 parameter collection을 읽는데 렌더러가 아직 주지 않는다 |
| `StaleHandle` | 기다리거나 결과가 오는 동안 대상의 모양이 바뀌었다. 옛 크기로 그리려던 요청이라 새 대상에 그리지 않고, 옛 판에 그린 것은 버려졌다 |
| `Cancelled` | 연결을 뗐다 |
| `Destroyed` | 장치를 잃었다. 통지를 잃어 그렸는지 알 수 없다 |
| `TypeMismatch`, `Unsupported` | 읽은 뒤에 보니 대상이 2D가 아니거나 정수 형식이다 |
| 그 밖 | 머티리얼이나 텍스처를 읽지 못함, 셰이더 컴파일 실패(`DependencyFailed`) |

실패는 `done`이 없어도 같은 대상과 머티리얼의 같은 까닭마다 Error를 한 번 남긴다.

사용 예:

```cpp
RenderTargetScene& targets = world.GetSubsystem<RenderSceneSubsystem>()->RenderTargets();
(void)materials->SetScalar(ripple, "Strength", 1.0f);
(void)targets.DrawMaterial(heightTarget, ripple);
```

### 7.2 그리는 것

- 받는 영역은 Surface와 UserInterface다. UE의 canvas는 영역을 가리지 않지만, 후처리와 decal 영역은 읽을 장면이 없어 뜻이 없다.
- 사각형은 대상을 꼭 덮는다. 로컬 위치는 대상의 픽셀 좌표 (px, py, 0)이고 월드 변환은 단위 행렬이라 월드 위치도 같다. UV는 왼쪽 위가 (0, 0), 오른쪽 아래가 (1, 1)이다. Surface는 모든 UV 채널이 같다. 정점 색은 흰색, 접선 공간은 X (1, 0, 0), Y (0, 1, 0), Z (0, 0, 1)이다(UE `FCanvasTileRendererItem`, 타일 메시).
- UserInterface의 UV 채널은 UI와 같다: 0과 1은 UV, 2는 (1, 1), 3은 요소의 픽셀 크기(대상의 크기), 4는 로컬 UV, 5부터는 0이다. 글자 거리장처럼 그릴 것이 없는 UI 값은 UI의 빈 값이다.
- view는 대상 크기만큼을 보는 직교 view다. 가로와 세로가 달라도 되므로 grass map의 정사각형 view와 따로 만든다. 카메라 벡터는 (0, 0, 1)로 접선 Z와 같고, 뒷면을 버리지 않으며 늘 앞면이다. Fresnel과 양면 머티리얼의 값이 여기서 정해진다.
- 시간은 요청이 가진 값이다. 화면 위치 노드는 대상의 0..1이다. view를 따라가는 값(노출, 이전 프레임, 장면 색과 깊이)은 카드 view의 빈 값이다.
- World Position Offset과 CustomizedUV, 정점 보간은 적용한다(UE도 base pass 셰이더로 그린다).
- 조명은 없다. 출력은 Emissive다. 자르는 값은 UE처럼 형식에서 정한다: 16 bit float 형식은 65504, 그 밖은 자르지 않는다. UserInterface도 같다. 상한은 UI pass 상수의 빈 칸으로 주고, 화면의 UI에는 0(자르지 않음)을 준다. 블렌드를 가리지 않는다. unorm은 장치가 0..1로 자르고, sRGB 형식은 장치가 부호화한다.
- 있는 내용을 지우지 않고 그 위에 그린다. 새로 시작하려면 먼저 `Clear`를 부른다.

블렌드마다 대상에 남는 값이다. `C`는 Emissive, `a`는 0..1로 자른 Opacity, `D`와 `Da`는 있던 색과 알파다. 장면의 반투명 블렌드(`TranslucentBlendFor`)는 알파의 관례가 반대라 쓰지 않고, 이 pass의 블렌드 상태를 따로 정한다.

| 블렌드 | 색 | 알파 | 상태(색, 알파) |
| --- | --- | --- | --- |
| Opaque | C | 1 | 블렌드 없음 |
| Masked | 버리지 않은 픽셀만 C | 1 | 블렌드 없음 |
| Translucent | C·a + D·(1 − a) | a + Da·(1 − a) | SrcAlpha/InvSrcAlpha, One/InvSrcAlpha |
| Additive | C·a + D | 그대로 | One/One, Zero/One |
| Modulate | C·D | 그대로 | Zero/SrcColor, 쓰기 마스크 RGB |
| Alpha Composite | C + D·(1 − a) | a + Da·(1 − a) | 둘 다 One/InvSrcAlpha |
| Alpha Holdout | D·(1 − a) | Da·(1 − a) | 둘 다 Zero/InvSrcAlpha |

- Additive의 `C·a`는 Surface만 pass 셰이더가 곱한다. UserInterface는 머티리얼 컴파일러가 이미 곱했다(`LowerSurface.cpp`).
- Thin Translucent는 블렌드가 아니라 shading model이다. 엔진의 반투명 pass처럼 `C + D·T`(T는 색이 있는 투과)이고, 알파는 투과의 평균을 뺀 값 `t = 1 − mean(T)`로 `t + Da·(1 − t)`다. 상태는 색 One/Src1Color, 알파 One/InvSrcAlpha다. 장치에 dual source 블렌드가 없으면 같은 pass처럼 회색 투과로 그린다(색과 알파 모두 One/InvSrcAlpha). 빛이 없으므로 더하는 색은 Emissive에서만 온다. 같은 pass처럼 Opacity와 표면이 덮은 정도를 곱한 값이고, 투과도 덮은 정도만큼만 적용한다.
- 투과를 합성하는 표면(투과 색이 있는 Unlit, closure를 낸 반투명, 블렌드 Colored Transmittance)은 반투명 pass와 같은 합성을 조명 없이 한다([LayeredSurface](../LayeredSurface/README.ko.md) 10.3절). 덮은 비율을 `k`, 덮은 부분의 투과를 `T`, 발광에 `k`를 곱한 색을 `L`이라 하면 `M = lerp(1, T, k)`이고 `t = 1 − mean(M)`이다.
  - Colored Transmittance는 `L + D·M`과 `t + Da·(1 − t)`다. 상태는 Thin Translucent와 같다. dual source 블렌드가 없으면 `M`의 평균을 곱한다.
  - Translucent는 늘 그 회색 투과다. Additive는 `L + D`, Modulate는 `D·M`이고 둘 다 알파를 그대로 둔다.
  - Alpha Composite는 Opacity 핀만큼 가린다(표의 식에서 `C`가 `L`). Alpha Holdout은 `k`만큼 가린다.
  - closure를 낸 불투명 머티리얼은 closure의 무게로 더한 발광이다.
- 방식은 장면과 같은 `TransmittanceBlendOf`가 고른다. UserInterface 영역에는 Colored Transmittance가 없다. 머티리얼이 준비되지 않아 오류로 끝난다.

UE는 알파를 뒤집어 담는다(불투명이 0). 장면 색의 관례가 canvas로 새어 나온 것이고, 그래서 UE에서는 결과를 UI나 PNG로 쓰려면 알파를 다시 뒤집는다. Rocks의 render target은 알파가 덮은 정도다. UE 프로젝트를 옮길 때 다른 점이므로 여기 적는다.

### 7.3 셰이더와 쿠킹

- **정점 입력 `RenderTargetQuad`.** StaticMesh 정점 입력의 변형이다(입자 메시, 스플라인 메시와 같은 방법). 정점 버퍼 대신 `SV_VertexID`로 사각형을 만든다. 물체 행은 GPU Scene 대신 셰이더가 만드는 단위 행이다. 바운드는 대상의 크기, custom primitive data는 0, 행의 표시와 그룹과 거리 한계도 0이다.
  - 행을 읽는 자리는 정점 단계와 픽셀 단계에 하나씩이다(`StaticMeshVertexInput.rsh`). 둘 다 바꾸고, 인스턴스 번호 버퍼를 읽는 `GetVertexInputInstanceIndex`와 UV 채널 수(`MeshDraw.texCoordCount`)도 지나친다.
  - 스플라인 메시처럼 `STATIC_MESH_INSTANCE_GROUP`은 0이고 `MATERIAL_SUPPLY_INSTANCE_GROUP`을 정의하지 않는다. 라이트맵(`STATIC_LIGHTING_POLICY`)과 속도(`VERTEX_INPUT_PREVIOUS_POSITION`)의 매크로도 정의하지 않는다.
- **pass 타입 `RenderTargetQuadVertex`와 `RenderTargetQuadPixel`.** 셰이더 파일은 `BasePass/RenderTargetQuadPass.rsf`이고, 지형 grass map과 같이 `MeshPassCommon.rsh`를 쓴다. Surface 영역만 컴파일한다.
- **UserInterface는 새 셰이더가 없다.** UI pass의 셰이더 `UiMaterialVertex`와 `UiMaterialPixel`(사각형 모양, 선형 출력)로 그린다. 이 영역의 머티리얼은 모두 그 셰이더를 이미 쿠킹한다. 그래서 용도를 켜지 않아도 되고, 화면의 UI와 값이 같다. 정점 넷은 UI의 정점 배치로 만든다: 위치는 픽셀 좌표, 색은 흰색, `material`은 로컬 UV와 대상의 크기다. 타입 이름과 순열, root constant는 RenderBase의 `UiMaterialShaders.h`에 두고 두 렌더러가 함께 쓴다. 타입의 desc와 필터는 UiRender가 그대로 등록한다.
- **짝.** 이 정점 입력은 이 두 타입하고만, 두 타입은 이 정점 입력하고만 짝이 된다.
- **용도.** Surface 머티리얼은 Usage에 `RenderTargetQuad`를 켠다. 켠 머티리얼만 이 조합을 쿠킹한다. UE의 타일은 StaticMesh 용도(기본값이 켬)의 셰이더를 쓰므로 거의 모든 머티리얼로 그릴 수 있지만, Rocks에서는 모든 머티리얼에 쓰지 않는 조합이 하나씩 는다. 실행 중에 부르는 코드만 아는 용도라 레벨에서 유도할 수도 없다. 켜지 않은 머티리얼로 그리면 설정의 이름을 적은 Error가 난다.
- 메시에 쓰지 않는 머티리얼은 StaticMesh 용도를 끄면 메시 셰이더를 쿠킹하지 않는다. 그 용도는 기본값이 켬이라 이 용도를 켜는 것만으로는 빠지지 않는다.
- 엔진 기본 머티리얼은 이 용도를 켜지 않는다. 컴파일하지 못한 머티리얼을 대신하지 않기 때문이다. 잘못된 그림을 대상에 남기는 것보다 오류로 끝내는 편이 낫다.

이 머티리얼을 막거나 더 쿠킹하는 자리와 고칠 것:

| 자리 | 고칠 것 |
| --- | --- |
| `MaterialPassShouldCompile` | 두 타입에 전용 필터를 준다. 지금은 아는 정점 입력과 Surface만 받는다 |
| 정점 입력의 공용 필터(메시 입력) | 두 타입을 뺀다. 새 입력은 자기 필터를 갖는다 |
| `MaterialBundlePasses` | 새 입력의 갈래를 둔다. 두 타입만 있으면 완전하다 |
| `RendererSupportsMaterial` | UserInterface를 거절한다. 이 pass는 `RenderTargetDrawSupported`로 따로 판정한다. 다른 자리의 판정은 그대로다 |
| `RenderMaterialTable`의 완전 판정 | `quadComplete`와 `quadReady`를 더한다. 이 입력만 가진 머티리얼이 "컴파일 중"이나 불완전으로 남지 않는다. UserInterface는 UI 셰이더 둘이 있으면 `quadReady`다. 셰이더가 있는지는 `MaterialHasRenderTargetDrawPasses`가 본다. 준비된 UserInterface 머티리얼도 메시와 지형에는 그리지 않는다 |
| `PrepareMaterial` | 메시도 지형도 아닌 머티리얼의 갈래를 더한다 |
| 지형 조합의 `UseOnlyVertexInput` | `RenderTargetQuad`도 끈다. 그러지 않으면 이 용도를 켠 부모의 지형 조합마다 사각형 셰이더를 쿠킹한다 |

### 7.4 프레임에 싣기

지형 grass map(Renderer 55.7절)과 비슷한 틀이지만, 그리기는 되풀이하면 결과가 달라지므로 순서와 다시 보내기의 규칙이 다르다.

- **줄.** `RenderTargetDrawQueue`가 요청을 순서대로 갖는다. 요청은 그리기나 `Clear`다. 번호는 프로세스 전체에서 하나씩 오른다. 한 lane이 여러 World의 통지를 번호로 가르기 때문이다. packet에는(`RendererFramePacket::targetDraws`) 번호, 대상의 handle과 모양(`RenderTargetDrawTarget` — 렌더 lane은 handle만으로 장치 텍스처의 설정을 모른다), mip 설정, `RenderMaterialId`, 시간이 들고, 살아 있는 가장 작은 번호(`oldestLive`)가 따로 든다. `Clear`는 줄이 비었으면 바로 lane 작업으로 하고, 아니면 줄에 선다. packet이 거부되면 다음 packet이 다시 싣는다.
- **보내기 전에 보는 것.** 앞에서부터 차례로 보고, 기다려야 하는 요청을 만나면 거기서 멈춘다. 런타임 머티리얼은 렌더 캐시가 마지막 값을 담았는지(`CheckLatest`)까지 본다. 다시 쓰는 사본은 새 텍스처를 읽는 동안 앞 요청의 텍스처를 그대로 갖고 있어서, 준비됐다고만 보면 옛 그림을 그린다. 실패했으면 그 요청을 오류로 끝내고 다음으로 간다.
- **텍스처의 mip.** 머티리얼이 읽는 텍스처의 모든 mip을 요구하고, 다 올라온 뒤에 그린다(`RenderSceneConnection::RequireLatestMaterial`). 그림은 한 번 그리면 남으므로, 꼬리만 올라온 텍스처로 그리면 흐린 채로 굳는다. UE는 그때 상주한 mip으로 그린다. 요구하지 않고 기다리기만 하면, 화면에 작게 보이거나 보이지 않는 텍스처는 끝내 올라오지 않아 줄이 멈춘다. 앞 요청에 막힌 요청의 텍스처도 256개(packet 하나의 상한)까지 함께 요구한다. 차례가 온 뒤에 올리기 시작하면 요청마다 몇 프레임씩 늦어진다. 그보다 뒤의 것까지 요구하면 맨 앞 요청이나 화면의 텍스처와 예산을 다툰다. 요구는 마지막으로 물은 뒤 120 프레임이 지나면 푼다. 큰 mip을 끝내 읽지 못하면 있는 mip으로 그린다(`MissingMips::UseResident`). 화면의 물체와 같은 규칙이고([TextureStreaming 5.7.3절](../TextureStreaming/05-MipTransfer.ko.md)), 까닭은 텍스처 캐시가 로그에 적는다. 뒤에 그 mip을 읽게 되어도 다시 그리지 않는다.
- **자기를 읽는 머티리얼**은 게임 쪽에서 대상의 정체로 견준다(머티리얼이 읽는 render target과 텍스처 에셋의 목록). handle로만 견주면 모양을 막 바꾼 대상을 놓친다. 렌더 lane도 handle로 한 번 더 본다.
- **`NotReady`와 다시 보내기.** 렌더 lane에서 셰이더나 텍스처가 준비되지 않은 요청은 `NotReady`로 돌아온다. 결과는 몇 프레임 뒤에 오므로 그 사이에 더 뒤의 번호를 실은 packet이 이미 갔을 수 있다. 순서는 두 규칙이 지킨다.
  1. 렌더러가 장면마다 막힌 번호 k를 기억하고, k보다 큰 번호를 모두 `NotReady`로 돌려준다. k가 다시 오거나, packet이 싣는 "살아 있는 가장 작은 번호"가 k보다 커지면 푼다. k가 이미 정해져 있으면 더 작은 번호만 바꾼다. 푸는 판정을 먼저 하고 그 프레임의 가장 작은 `NotReady` 번호를 뒤에 적는다(`RenderTargetDrawOrder`). 순서가 바뀌면 새로 막힌 번호를 잃는다.
  2. 줄은 `NotReady`를 하나라도 받으면, 보낸 요청의 결과가 모두 올 때까지 아무것도 싣지 않는다. 다 오면 가장 작은 번호부터 순서대로 다시 싣는다.

  규칙 1만으로는 부족하다. k의 결과를 받은 게임이 k와 새 번호 k+3을 함께 보내면, 아직 돌아오는 중인 k+1과 k+2보다 k+3이 먼저 그려진다.
- **막음은 프레임을 끝낼 때 정한다.** 장면을 기록하지 못했거나 pass를 넣지 못한 요청도 `NotReady`가 되기 때문이다. 그래프가 도중에 실패하면 이미 적은 pass의 명령은 그대로 제출된다. 그래서 pass가 실행될 때 요청에 표시를 남기고, 표시가 없는 요청만 `NotReady`로 돌려주고 막는다. 표시가 있으면 그렸을 수 있으므로 `Destroyed`로 끝낸다(`RenderTargetDrawTagOf`).
- **취소한 요청.** 보내지 않았으면 줄에서 뺀다. 보냈으면 `done`만 버리고 결과가 올 때까지 남는다. 그렸으면 쓰기를 끝내고(내용 번호가 오른다), `NotReady`면 그때 뺀다.
- **잃은 통지.** 다시 보내지 않는다. 그렸는지 알 수 없어서, Additive를 두 번 그릴 수 있다. 대상을 쓴 것으로 치고 쓰기를 끝낸 뒤 요청은 `Destroyed`로 끝난다.
- **장치를 잃음.** lane이 packet을 버리고 결과도 보내지 않는다. 연결이 이를 보고, 보낸 요청과 기다리던 요청을 모두 `Destroyed`로 끝낸다.
- **오래 기다림.** 앞 요청이 준비되지 않으면 그 World의 그리기가 모두 선다. 가장 앞의 요청이 600 프레임을 기다리면 대상과 머티리얼을 적은 Warning을 한 번 남긴다. 요청은 버리지 않는다. 셰이더를 컴파일하는 중일 수 있다.
- **모양이 바뀜.** 요청은 부를 때의 대상의 판을 기억한다. 보낼 때와 결과를 받을 때 견주고, 다르면 `StaleHandle`이다. 이때 쓰기를 끝내지 않는다. 새 판은 아직 아무도 쓰지 않았다.
- **그래프.** 장면의 그래프에서 view보다 먼저, 요청마다 raster pass 하나다. 장면을 읽는 다른 준비(cone tracing의 voxel 만들기, 라이트맵이나 grass map)보다도 앞이다. 뒤에 두면 그 pass들이 앞 프레임의 내용을 읽는다. 대상은 `ImportTexture`로 넣고 load는 Load다. 같은 handle의 import는 하나로 묶이므로(5.3절) 뒤 요청과 view가 결과를 읽는다. `Clear`는 mip과 층을 모두 지운다. view가 없는 packet도 그린다.
- **mip.** `autoGenerateMips`인 대상은 같은 대상에 이어지는 요청 묶음이 끝날 때마다 `AddGenerateMipsPass`를 넣는다. 다른 대상에 그리는 다음 요청이 새 mip을 읽는다.
- **렌더 lane의 판정.** 머티리얼이 아직 없거나 컴파일 중이거나 텍스처를 올리는 중이면 `NotReady`다. 영역이 다르거나 대상을 읽으면 `InvalidArgument`, 셰이더가 없거나 collection을 읽으면 `UnsupportedCapability`, 나머지 실패는 `DependencyFailed`다. mip을 만들지 못하면 그 묶음의 마지막 요청이 그 오류로 끝난다. 그림은 그려졌으므로 내용 번호는 오른다. 머티리얼에서 이 pass의 셰이더만 열지 못하면 Error를 남기고, 메시는 그대로 그린다.
- **결과.** 요청마다 통지 하나다. 표시는 `EncodeRenderTargetDrawTag`로 만들고 번호, 오류, 대상에 그렸는지를 담는다. 오류여도 그렸으면 게임이 쓰기를 끝낸다. grass map과 읽기의 표시와 섞이지 않는다.
- **값 사본.** 런타임 머티리얼의 사본은 줄이 부모마다 모아 둔다. 요청이 끝나면 사본의 값을 모두 지운다(`ClearAll`). 지우지 않으면 사본이 읽던 render target의 사용자로 남는다. 다음 요청이 `CopyValues`로 다시 채운다. 에셋 머티리얼도 요청이 끝난 뒤 렌더러에 남긴다. 프레임마다 그리는 머티리얼을 매번 지우고 다시 더하지 않는다. 120 프레임 동안 쓰지 않은 사본과 머티리얼은 놓는다. 머티리얼에 없는 값의 Warning은 원본 머티리얼로 한 번만 남기고, 사본에서는 남기지 않는다.
- 요청이 끝날 때까지 줄이 대상과 머티리얼의 사용자다. 그래서 그리기를 부른 뒤 곧바로 대상을 놓아도 그림은 그려진다. 읽는 쪽이 없으면 그 뒤에 지워진다.
- 렌더 세션이 크게 고치는 파일(`RendererGpu`, `Renderer`, `RendererShaderParameters.h` 등)에는 호출과 멤버만 더한다. 구현은 `RendererTargetDraws.cpp`에 둔다.

### 7.5 단계와 시험

| 단계 | 내용 |
| --- | --- |
| RT6a | 정점 입력, pass 타입, 용도와 쿠킹, 7.3절의 판정 |
| RT6b | 줄, packet, 그래프 pass, 결과 |
| RT6c | 화면 자체 시험(7.6절) |

RT6a의 시험:

- 셰이더 컴파일: 블렌드마다, 백엔드 넷. 받지 않는 영역은 만들지 않는다.
- 이 용도만 켠 Surface 머티리얼은 메시 pass가 없고 판정이 "그린다"이다. 용도를 켜지 않은 UserInterface 머티리얼도 "그린다"이고 셰이더가 늘지 않는다.
- 이 용도를 켠 부모의 지형 조합은 사각형을 쿠킹하지 않는다. 다른 정점 입력에 새 타입이 붙지 않는다.

RT6b의 시험:

- 순서: 세 packet이 떠 있을 때 첫 번호가 `NotReady`(새 번호를 그 사이에 더함), 그 번호를 취소, 장면 기록 실패, 도중에 멈춘 그래프(적은 pass와 적지 않은 pass), 거부된 packet, 장치를 잃음, 오래 기다림.
- 취소: 보낸 요청이 그려진 경우(내용 번호가 오르고 `done`은 없다)와 돌아온 경우. 통지를 잃은 Additive는 두 번 그리지 않는다.
- 대상: 보낸 뒤 결과 전에 모양을 바꿈, 두 World가 한 에셋에 그림, 그린 직후 놓음(120 프레임을 기다리지 않고 사용자가 0), 연결을 뗌.
- 자기를 읽는 머티리얼: 에셋, 런타임 값, 모양을 바꾼 직후.
- 값: 한 틱에 scalar와 텍스처가 모두 다른 두 그림, 읽는 중인 텍스처나 실패한 텍스처로 다시 채운 사본, 꼬리만 올라온 텍스처(모든 mip의 요구, 막힌 요청의 요구, 큰 mip의 읽기 실패), 없는 값을 가진 머티리얼로 여러 번 그려도 Warning 하나.
- 결과가 오지 않은 동안의 `Upload`는 `Busy`, `done` 안에서 부른 `DrawMaterial`, view가 없는 packet의 시간, mip 묶음의 수.

RT6c의 시험(픽셀 값):

- 상수, 가로와 세로가 다른 대상의 비대칭 무늬, UV 채널 1 이상, 텍스처, UI 머티리얼과 UI 채널 2–4.
- 블렌드마다 0도 1도 아닌 알파 위에 그린 색과 알파. UI Additive는 a = 0.5로 본다.
- Masked가 버린 픽셀, 65504를 넘는 값, sRGB 대상의 블렌드, 양면과 Fresnel, WPO로 옮긴 사각형.
- 물체 위치와 바운드 노드. GPU Scene의 0번 행에 단위가 아닌 물체를 둔다. 행을 읽는 자리가 남아 있으면 드러난다.
- 앞 그림과 그 낮은 mip을 읽는 두 번째 그림, 같은 프레임의 view가 읽는 값.

### 7.6 화면 자체 시험(장면 TD)

Sandbox의 `--renderer-self-test`가 도는 장면이다. 렌더러에 packet을 바로 넣는다. 줄과 창구는 단위 시험이 보고, 이 장면은 셰이더와 블렌드 상태와 순서를 실제 장치에서 본다. 코드는 `Programs/Sandbox/Private/MaterialSceneTargetDraw.cpp`, 머티리얼은 `Programs/Sandbox/TestContent/Sources/TargetDraw/make_target_draw.py`가 만든다(`/Game/TargetDraw`).

- **대상.** 시험마다 24×10 하나다. 가로와 세로가 달라 축을 바꾼 것이 드러난다. 형식은 RGBA16F가 기본이고, 자르는 값은 RGBA32F와 견주며, 블렌드 하나는 sRGB 8 bit에서도 본다. 그리기 전에 (0.4, 0.2, 0.1, 0.5)로 지운다. 0도 1도 아니라서 블렌드 식이 갈린다.
- **기대값**은 머티리얼의 상수로 따로 계산한 값이고, 모든 픽셀을 본다.
- **mip.** 16×16 대상에 UV를 그리고 mip을 만든 다음 mip 0과 1을 읽어 그린다. 고르게 느는 값이라 가운데는 두 mip이 같고, 가장자리에서 멈추는 폭이 달라 구별된다. 그 뒤에 같은 대상을 상수로 덮는다. 앞에서 읽은 그림은 그대로이고 대상의 모든 mip은 상수여야 한다.
- **물체 행.** GPU Scene의 0번 행은 돌리고 옮긴 plane이다.
- **시간.** 요청마다 장면 시간이 다르다. 같은 머티리얼을 한 프레임에 두 번 그려 저마다 자기 요청의 시간을 읽는지 본다.
- **자르기.** 65504는 블렌드 앞에서 자른다. Opaque, Translucent, Additive(opacity를 곱한 뒤), Modulate를 본다.
- **UI.** 표면 노드(`Material.SurfaceUserInterface`)와 결과 노드의 핀, 두 길을 모두 그린다. 블렌드는 Translucent, Additive, Modulate, AlphaComposite, AlphaHoldout, Masked다.
- **투과.** 투과 색이 있는 Unlit을 Translucent와 Colored Transmittance로 그린다. dual source 블렌드가 없는 장치에서는 둘이 같다. 무게를 준 slab 하나는 Translucent와 같은 값이어야 한다.
- **머티리얼 규칙.** AlphaComposite의 opacity는 결과 노드의 `Opacity` 핀에 잇는다. AlphaHoldout은 셰이딩 모델이 Unlit이고 반투명 pass가 `BeforeDepthOfField`여야 컴파일된다.
- **순서.** `import_target_draw.sh`로 임포트한 뒤 TestContent를 쿠킹한다. `/Game/TargetDraw/`는 늘 쿠킹하는 폴더다.

UI 영역의 Additive는 opacity를 색에 곱한다. UI 표면 노드, 결과 노드의 핀, `Material.SurfaceFromShadingModel`, 속성 집합이 모두 같다(MaterialSystem 개정 206 — 뒤의 둘은 전에 곱하지 않았다). 이 장면은 그 조합을 쓰지 않는다.

| 프레임 | 하는 일 |
| --- | --- |
| 0 | view 없이 모든 대상을 지운다. 텍스처가 아직 없는 그리기와 그 뒤의 준비된 그리기가 `NotReady`이고 아무것도 쓰지 않는다 |
| 1 | 텍스처를 잇고 그 둘을 같은 번호로 다시 보낸다. 나머지를 모두 그린다. 자기 대상을 읽는 머티리얼은 `InvalidArgument`, 용도를 켜지 않은 머티리얼은 `UnsupportedCapability`이고 대상은 그대로다. Forward+와 Deferred view가 이 프레임에 그린 대상을 읽는다 |
| 2 | 그 대상을 다른 색으로 지우고, 두 view가 바로 그 색을 읽는다 |
| 3 | view 없이 대상을 복사하고, 소스를 다른 색으로 덮고, 사본을 다시 복사한다. 두 사본은 덮기 전의 값이어야 한다. mip이 있는 대상에 복사하면 모든 mip이 새 값을 따른다. 자기에게, 형식이 다른 것에, 크기가 다른 것에 복사하면 `InvalidArgument`이고 대상은 그대로다 |

### 7.7 묶음

`BeginGroup()`과 `EndGroup(done)` 사이에 부른 올리기, 복사, 그리기, 지우기, 읽기는 모두 부른 순서로 줄에 선다. CPU의 값을 올리고, 그 위에 여러 번 그리고, 결과를 읽어 오는 일을 한 번에 요청할 때 쓴다(지형의 스크립트 brush — Terrain 18.6절). 묶음 밖의 동작은 그대로다.

```cpp
auto group = targets.BeginGroup();
(void)targets.Upload(input, 0, region, rowBytes, Move(pixels));
(void)targets.Copy(output, input);          // output ← input
(void)targets.DrawMaterial(output, brush);  // 이 그리기는 input을 읽을 수 있다
auto read = targets.Read(output);
(void)targets.EndGroup(Move(done));         // 모두 끝나면 done, 그 안에서 TakeRead(read)
```

- **`Copy(destination, source)`**는 mip 0을 그대로 옮긴다. 둘 다 2D이고 크기와 형식이 같아야 한다. 묶음 밖에서도 부를 수 있고 늘 줄에 선다. 요청의 종류 `RenderTargetDrawKind::Copy`이고, 렌더러는 Copy pass 하나로 한다. 자동 mip은 그리기와 같이 만든다.
- **`DrawPasses(target, passes, done)`**는 다른 모듈의 pass로 그린다(요청의 종류 `Passes`). 순서, 취소, `done`, 대상의 제한은 `DrawMaterial`과 같다. 줄은 내용을 모르고 `RenderTargetPassSource`에 물어 준비와 사본을 얻는다. [ScreenCanvas 7장](../ScreenCanvas.ko.md)이 쓴다.
- **올리기와 읽기는 lane 작업이다.** packet에 싣지 않는다. 앞선 요청의 결과가 모두 온 뒤에 줄이 lane에 올린다. 그 전에 올리면 앞 그리기가 새 값을 읽거나, `NotReady`로 돌아와 다시 그릴 내용을 놓친다. 그 뒤의 요청은 같은 프레임에 이어진다. 그래서 읽고 다시 올리는 자리마다 결과가 돌아오는 시간(두세 프레임)이 든다.
- **올리기**는 mip 0이면 자동 mip을 다시 만들고 쓰기를 스스로 끝낸다. 픽셀을 `RenderBlob`으로 넘기면 복사하지 않는다.
- **읽기**의 번호는 부른 자리에서 정해진다. lane에 올리기 전에 대상의 모양이 바뀌면 그 읽기는 `StaleHandle`이다.
- **실패.** 하나가 실패하면 그 묶음의 아직 보내지 않은 요청을 모두 버린다. 앞의 결과를 읽는 요청이 뒤에 있기 때문이다. 줄에 넣지 못하고 곧바로 거절된 부르기도 묶음의 실패로 센다. Sparks처럼 부른 쪽이 오류를 보지 않는 코드가 묶음 안에서 그릴 수 있어서다. `done`은 묶음의 요청과 읽기가 모두 끝나면 한 번 불리고 첫 오류를 받는다. 성공이면 읽기를 모두 `TakeRead`로 가져갈 수 있다. 실패면 읽기는 이미 놓였다. 열린 묶음이 이미 실패했는지는 `GroupError()`로 본다: 스크립트를 부른 직후에 보면 누가 거절된 그리기를 했는지 안다.
- **막아 두기.** `ProtectInGroup(target)`은 다음에 부를 때까지 이 묶음이 target에 쓰는 것을 거절한다(빈 번호를 주면 푼다). 스크립트에 읽기용으로 준 대상을 지킨다. 거절은 `InvalidArgument`이고 Warning을 남기며 묶음의 실패다.
- 묶음은 겹치지 않는다. 이미 열려 있으면 `BeginGroup`은 `Busy`다. 열어 둔 채 프레임을 만들면 치명 오류다. 끝낸 묶음 여럿이 함께 기다릴 수 있다.
- `CancelGroup(번호)`은 `CancelDraw`처럼 `done`을 부르지 않게 하고 남은 요청과 읽기를 버린다. 연결을 떼면 끝낸 묶음은 `Cancelled`로 끝나고, 열린 묶음은 없어져 `EndGroup`이 `InvalidArgument`다.
- 읽기만 남은 묶음도 쉬는 호스트가 프레임을 내게 한다(`HasRenderTargetDraws`).
