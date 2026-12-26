# 지형 — 17. render target(TN15r1–r3)

[지형 설계](README.ko.md)의 일부. 앞 장: [16. Polyte 지형](16-PolyteTerrain.ko.md). render target 에셋과 GPU 자원은 [Render target 텍스처](../RenderTargetTexture/README.ko.md)이고, 이 장은 그것을 쓰는 지형 쪽이다. 17.2–17.8절이 TN15r1, 17.9절이 TN15r2, 17.10절이 TN15r3이다.

## 17.1 범위

| 단계 | 내용 |
| --- | --- |
| TN15r1 | 에디터에서 지형의 높이와 weight를 render target으로 내보내고, render target의 값을 고른 edit layer로 가져온다 |
| TN15r2 | 실행 중에 heightmap과 weightmap을 render target에 그린다(UE `RenderHeightmap`, `RenderWeightmap(s)`) |
| TN15r3 | 텍스처 패치(15.10절)의 render target 소스 |

## 17.2 확인한 UE 5.8 사실

`Landscape/Private/LandscapeEdit.cpp` 8126–8540이다. 셋 다 Blueprint 함수이고 화면은 없다.

- **높이 가져오기** `LandscapeImportHeightmapFromRenderTarget(대상, RG 채널에서, edit layer 번호 = 0)`: RGBA16f, RGBA32f, RGBA8만 받는다. 범위는 지형과 대상이 겹치는 만큼이고 지형의 최소 좌표부터 쓴다. RG면 `ToFColor(false)`로 8 bit씩 읽어 합치고, 아니면 `(uint16)R`이라 소수를 버린다. RGBA8은 늘 RG다. `SetData(MinX, MinY, 폭 - 1, 높이 - 1, …)`은 끝 좌표 자리에 크기를 준다. 그래서 최소 좌표가 0이 아닌 지형에서는 값이 어긋난다.
- **높이 내보내기** `LandscapeExportHeightmapToRenderTarget(대상, RG 채널에, proxy 포함)`: 대상을 검정으로 지우고 component마다 heightmap을 머티리얼로 그린다. 최소 좌표가 대상의 (0, 0)이다. 넘치는 곳은 잘린다. 형식은 보지 않는다. 병합된 값이다.
- **weight 가져오기** `LandscapeImportWeightmapFromRenderTarget(대상, layer 이름, edit layer 번호 = 0)`: 형식은 보지 않는다. R을 8 bit로 양자화한다. 대상이 지형보다 작으면 거절한다. layer info가 있어야 한다.
- **weight 내보내기**는 없앤 함수다. 부르면 실패한다.
- 네 함수의 RG 인자 기본값은 거짓이다.

## 17.3 결정

| 번호 | 결정 | 까닭 |
| --- | --- | --- |
| TND48 | 값은 CPU의 정점 값에서 만들고 CPU에서 읽는다(그리지 않는다) | 에디터의 병합은 CPU에서 되고, 정점 값 그대로라 왕복하면 같다. GPU 그리기는 TN15r2의 몫이다 |
| TND49 | 높이는 R과 G에 나눠 담는 것이 기본이고, R만 쓰기는 고른다. UE와 반대다 | UE의 기본은 RGBA16f에서 2048보다 큰 높이를 잃는다. 높이 0이 32768이라 거의 모든 값이 그렇다 |
| TND50 | 쓰는 길은 콘솔 명령 넷이다(17.6절) | UE에 화면이 없으므로 패널을 만들지 않는다. Sparks의 에디터 도구가 생기면 같은 클래스를 내놓는다 |

## 17.4 값의 모양

**높이**의 형식이다. 다른 형식은 까닭을 알리고 거절한다.

| 형식 | R과 G에 나눔(기본) | R만(`--red-only`) |
| --- | --- | --- |
| RGBA8 | R = 위 8 bit, G = 아래 8 bit | 거절(8 bit로는 높이를 담지 못한다) |
| RGBA16Float | R = 위 / 255, G = 아래 / 255 | R = 높이(0–65535). 2048보다 크면 가까운 값으로 바뀌므로 Warning을 남긴다. 65504보다 큰 값은 담을 수 있는 가장 큰 값인 65504가 된다 |
| RGBA32Float | 위와 같다 | R = 높이 |
| R32Float | 늘 R만이다 | R = 높이 |

- B는 0, 알파는 1이다. 지형 밖은 검정(0, 0, 0, 1)이다(UE의 지우기). 채널이 하나인 형식의 지형 밖은 0이다.
- 읽을 때 나눈 값은 255를 곱해 반올림하고, R만의 값은 반올림한다. UE는 소수를 버린다. 셰이더로 계산한 값은 정수보다 조금 작을 수 있어 1이 낮아진다.
- 범위를 벗어난 값은 가장 가까운 값으로 바꾸고 그 수를 Warning으로 알린다. 수가 아닌 값(NaN, 무한대)이 하나라도 있으면 아무것도 쓰지 않고 첫 자리를 알린다.
- R16Float은 받지 않는다. R만 담을 수 있어 정수 높이를 2048 위에서 잃는다. RGBA8Srgb도 받지 않는다. 값이 곡선을 거쳐 달라진다.

**weight**는 R에 0–1로 담는다. 내보내는 형식은 R8, R16Float, R32Float, RGBA8, RGBA16Float, RGBA32Float이다. 나머지 채널과 지형 밖은 높이와 같다. 가져올 때는 정수가 아닌 모든 형식을 받는다(UE와 같다). `RenderTargetToLinear`로 푼 R을 0–1로 자르고 255를 곱해 반올림한다. 범위를 벗어난 값과 수가 아닌 값의 규칙은 높이와 같다.

**대상**은 2D 하나여야 한다. cube, volume, 배열은 거절한다. mip은 0만 쓰고 읽는다. `autoGenerateMips`의 나머지 mip은 `FinishRenderTargetWrite`가 만든다(RT4).

## 17.5 자리와 크기

- 지형의 최소 좌표에 있는 정점이 대상의 texel (0, 0)이고 정점 하나가 texel 하나다. 방향은 높이 파일과 같다. UE의 끝 좌표 문제는 따르지 않는다.
- **내보내기**: 겹치는 만큼 쓴다. 지형이 더 크면 잘린 것을 크기와 함께 Warning으로 알린다. 빈 칸(component가 없는 정점)의 값은 파일 내보내기와 같다(8.9.8절 "빈 칸의 값").
- **높이 가져오기**: 겹치는 만큼 쓴다. 나머지 정점은 그대로다. component가 없는 정점은 건너뛴다.
- **weight 가져오기**: 대상이 지형보다 한 변이라도 작으면 거절한다(UE와 같다). 크면 지형만큼 읽는다.
- 내보내는 값은 `--layer`를 주면 그 edit layer의 값이고, 주지 않으면 병합된 값이다(UE). 남은 병합은 먼저 끝낸다(앞에서 실패한 것도 다시 한다). 끝내지 못하면 옛 값을 쓰지 않고 실패한다.

## 17.6 콘솔 명령

Strata의 Output Log 콘솔에 적는다. 결과와 까닭은 로그에 남는다(Output Log에 바로 보인다).

```text
terrain.render_target.export_heights <대상 경로> [--terrain=<이름>] [--layer=<이름>] [--red-only]
terrain.render_target.import_heights <대상 경로> [--terrain=<이름>] [--layer=<이름>] [--red-only]
terrain.render_target.export_weights <대상 경로> --paint=<칠 layer> [--terrain=<이름>] [--layer=<이름>]
terrain.render_target.import_weights <대상 경로> --paint=<칠 layer> [--terrain=<이름>] [--layer=<이름>]
```

- 대상 경로는 `/Game/Textures/RT_Height`처럼 논리 경로다. 이름에 공백이 있으면 큰따옴표로 감싼다(`--terrain="Big Terrain"`).
- 지형, edit layer, 칠 layer를 고르는 규칙과 알림은 `terrain-import`와 `terrain-export` 명령줄과 같은 코드다(8.9.8절). 지형이 하나면 생략한다. 가져오기에서 `--layer`를 생략하면 맨 아래 layer다(UE의 0번). `--paint=Visibility`는 구멍이다.
- 인자가 틀리면 콘솔이 까닭과 사용법을 바로 쓴다. 그 밖의 검사는 명령을 받은 다음 프레임에 한다. 콘솔 명령은 설정 갱신 안에서 돌므로 거기서 World를 고치지 않는다.
- 한 번에 하나만 돈다. 도는 중에 다시 부르면 거절한다.
- 편집할 수 있을 때만 가져온다. 레벨이 읽기 전용이거나 Tryout 중이면 거절한다. 내보내기는 Tryout 중에만 거절한다.
- 장면 렌더러가 없으면(장치를 열지 못했거나 아직 띄우지 않음) 거절하고 그렇게 알린다. GPU 텍스처가 거기에 있다. 기다리는 중에 사라져도 같다.
- 명령은 셸이 붙어 있는 동안만 받는다. Tryout 중의 콘솔은 게임의 설정에 말하고, 거기에는 묶지 않으므로 시작하지 않는다.

## 17.7 진행

`TerrainTargetTransfer`가 요청 하나를 프레임마다 진행한다. 셸의 `ShellFrameExtension`이 부른다. 끝날 때까지 `needsFrames`가 참이다.

1. **시작.** 대상 에셋을 찾고 지형과 layer를 고른다. 대상을 캐시에서 잡는다(`Acquire`).
2. **대상을 기다림.** `TextureRenderCache::WriteTarget`이 `NotReady`면 다음 프레임에 다시 본다. render target이 아닌 텍스처, 읽지 못한 에셋은 그 까닭으로 끝난다. 형식, 차원, 크기를 여기서 검사한다. 가져올 대상에 아무도 쓴 적이 없으면(`isWritten`이 거짓) 거절한다. 내용이 지우기 색뿐이라 지형이 한 높이로 덮인다. 내보낸 뒤 프로젝트를 닫았다 열면 이렇게 된다.
3. **내보내기**는 레벨에 열린 Transaction이 없으면 이 프레임에 끝난다. 병합한 값을 내보내는데 열려 있으면(병합을 끝낼 수 없다) 닫힐 때까지 기다린다. 값을 읽고, 대상 형식으로 바꾸고, `ClearRenderTarget` → `UploadRenderTarget` → `FinishRenderTargetWrite`를 부른다.
4. **가져오기**는 `ReadRenderTarget`으로 요청하고 결과를 기다린다. 결과가 오면 값을 풀고, 레벨에 열린 Transaction이 있으면(붓을 누르고 있다) 닫힐 때까지 더 기다린다. 그 뒤 `ApplyTerrainImport`로 넣는다. undo 하나이고 이름은 파일 가져오기와 같다. 같은 값뿐이면 undo도 없다.

- 기다리는 동안 레벨이 바뀌거나 Tryout이 시작되거나 지형이나 layer가 사라질 수 있다. World 포인터를 쥐지 않는다. 결과를 넣을 때 레벨 세션의 세대(`EditorLevelSession::Generation`)가 시작할 때와 같은지 보고, 지형과 layer를 GUID로 다시 찾는다. 하나라도 다르면 넣지 않고 알린다.
- **대상을 놓는 때.** 가져오기는 끝나면 놓는다. 내보낸 대상은 셸이 떨어질 때까지(프로젝트 바꾸기, 종료) 놓지 않는다. 마지막 사용자가 놓으면 GPU 텍스처와 함께 내보낸 내용이 사라지기 때문이다. UE도 render target 객체가 사는 동안 내용이 남는다. 같은 대상은 한 번만 잡는다.
- 내보내기의 성공은 lane에 올렸다는 뜻이다. 장치가 텍스처를 만들지 못하면 그 뒤에 텍스처 캐시가 Error를 남긴다.
- 셸이 떨어질 때 도는 요청은 취소하고(`CancelRenderTargetRead`) 알린다.

**코드.** `TerrainEditor/Private/RenderTargets/`에 둔다.

| 이름 | 하는 일 |
| --- | --- |
| `TerrainTargetPixels` | 높이와 weight를 형식의 byte로 바꾸고 되돌리는 순수 함수, 받는 형식의 판정 |
| `TerrainTargetStore` | 대상의 GPU 텍스처를 쓰는 접점(가상). `TerrainShellTargetStore`가 셸의 `TextureRenderCache`로 구현한다. 시험은 메모리 구현을 쓴다 |
| `TerrainTargetTransfer` | 요청 하나의 진행(위 1–4) |
| `TerrainTargetArguments` | 콘솔의 줄을 인자로 나누고 요청으로 읽는다 |
| `TerrainTargetCommands` | 콘솔 명령 넷의 정의, 등록, 묶기 |
| `TerrainTargetShell` | 셸의 프레임과 설정에 위의 것을 붙인다 |

지형을 고르는 `TerrainCommandTarget`은 `TerrainCommandReport`로 글을 쓴다. `TerrainCommandReport`는 셸의 문맥 대신 출력 함수(`CommandletOutput`)를 가져 콘솔에서도 쓴다(`TerrainTargetLogOutput`). 콘솔에서는 출력이 Info, 까닭이 Warning이다.

## 17.8 시험

| 항목 | 단언 |
| --- | --- |
| 높이의 왕복 | 형식 넷과 담는 방법마다 65536개 값이 모두 그대로다. RGBA16Float의 R만은 2048까지 그대로이고 그 위는 가장 가까운 half 값이다 |
| weight의 왕복 | 형식 여섯마다 256개 값이 모두 그대로다 |
| 읽기의 규칙 | 반올림, 범위 밖의 수, NaN과 무한대의 첫 자리, 거절하는 형식마다 하나, byte 수가 다름 |
| 내보내기 | 최소 좌표가 0이 아닌 지형, 대상이 더 큼(나머지가 검정)과 작음(잘림), 한 layer와 병합한 값, 끝내지 못한 병합, 지우기 → 올리기 → 끝내기의 순서 |
| 가져오기 | 내보낸 대상을 다른 edit layer에 넣어 값이 같음, undo와 redo, 같은 값이면 undo가 없음, 작은 대상의 높이와 거절되는 weight, 구멍 layer, 최소 좌표가 0이 아닌 지형, 빈 칸이 있는 지형, 아무도 쓰지 않은 대상 |
| 기다림 | 읽는 중인 에셋, 열린 Transaction(가져오기와 병합한 값의 내보내기), 그동안 닫힌 레벨·지워진 지형·지워진 layer·시작된 Tryout, 장치가 읽지 못함, 취소, 셸이 떨어짐 |
| 잡고 놓기 | 가져오기는 끝나면 사용자 수가 처음과 같다. 두 번 내보낸 대상은 한 번만 잡고 셸이 떨어질 때 놓는다. 모든 실패의 길에서 새지 않는다 |
| 셸의 접점 | 기록 장치의 `TextureRenderCache`로 쓰기와 읽기, 장면이 없을 때 |
| 셸 | 붙으면 명령이 돌고, 도는 동안 프레임을 부르고, 떨어지면 묶인 것이 없다. 다시 붙으면 또 돈다 |
| 명령 | 인자의 오류마다 하나, 따옴표, 도는 중의 두 번째 명령, 장면 연결이 없음, 읽기 전용 레벨 |
| 화면 | 산맥 레벨에서 render target으로 내보내고, 그 render target을 텍스처 편집기로 열어 모양을 본다. 빈 edit layer에 가져와 지형이 같은지 본다 |

## 17.9 실행 중에 그리기(TN15r2)

### 17.9.1 확인한 UE 5.8 사실

`Landscape/Classes/Landscape.h` 346–381, `Private/Landscape.cpp` 3663–4170, `Shaders/Private/LandscapeMergeTexturesPS.usf`다.

- 함수 셋은 Blueprint에서 실행 중에 부른다. `RenderHeightmap(world transform, 범위 상자, 대상)`, `RenderWeightmap(…, layer 이름, 대상)`, `RenderWeightmaps(…, layer 이름들, 대상)`이고 성공 여부를 준다.
- 높이의 형식은 RGBA8, BGRA8, RG8(R이 위 8 bit, G가 아래 8 bit)과 G16이다. float 형식은 받지 않는다. weight는 8 bit 형식만 받고, 채널 수 × 층 수가 layer 수 이상이어야 한다(2D나 2D 배열).
- 범위가 비면 로드된 지형 전체다. 정점의 상자라서 대상의 가장자리가 끝 정점의 중심이다.
- component의 텍스처를 subsection마다 임시 atlas 한 장에 모으고, atlas를 bilinear로 읽어 대상에 그린다. 범위의 transform은 xy만 쓴다. 지형 밖은 0이고 알파도 0이다.
- 겹치는 component가 없으면 대상을 건드리지 않고 성공을 준다.
- atlas가 장치의 텍스처 크기를 넘으면 실패한다. 텍스처가 없는 component는 말없이 건너뛴다. 층이 layer 수보다 많으면 남는 채널 수가 음수가 되어 멈춘다.

### 17.9.2 결정

| 번호 | 결정 | 까닭 |
| --- | --- | --- |
| TND51 | 임시 atlas 없이 component마다 대상에 바로 그린다 | 큰 지형에서 크기 한계와 큰 임시 텍스처가 없다. component 안의 bilinear는 같은 값을 준다. component의 경계 정점은 양쪽에 같은 값으로 있다 |
| TND52 | 겹치지 않아도 대상을 지우고, 범위에 닿는 component 가운데 텍스처가 없는 것이 있으면 그리지 않고 `NotReady`를 준다. 닿지 않는 component의 텍스처는 묻지도 올리지도 않는다 | 성공했는데 옛 내용이나 구멍이 남으면 부른 쪽이 알 길이 없다. 먼 곳이 막 스트리밍되는 중이라고 둘레를 못 그리면 안 된다 |
| TND53 | 범위를 비우면 정점의 상자를 사방으로 반 칸 넓힌다 | 대상의 크기가 정점의 수와 같으면 texel 하나가 정점 하나의 값이다. TN15r1이 내보낸 것과 같고 높이 파일의 크기와도 같다. UE는 끝 정점을 가장자리에 두어 값이 섞인다 |
| TND54 | 높이를 담는 규칙은 17.4절과 같다. float 형식도 받고 weight도 그렇다 | 형식마다 규칙이 둘이면 내보낸 값을 읽는 쪽이 갈린다 |

### 17.9.3 쓰는 쪽

`TerrainWorldSubsystem`의 함수다. 다른 World 질의처럼 지형의 GUID를 받는다. 게임과 에디터에서 모두 쓴다.

```cpp
RenderTargetScene& targets = world.GetSubsystem<RenderSceneSubsystem>()->RenderTargets();
RenderTargetTextureDesc desc;
desc.sizeX = 505;
desc.sizeY = 505;
desc.format = RenderTargetTextureFormat::RGBA8;
auto height = targets.Create(desc);
...
// 지형 전체다.
(void)terrains->RenderHeightmap(terrainGuid, height.Value());

// 주인공 둘레 100 m다. 상자는 toWorld의 xy 평면에 놓인다.
TerrainTargetArea area;
area.toWorld.translation = playerLocation;
area.minimum = Vec2d(-5000.0, -5000.0);
area.maximum = Vec2d(5000.0, 5000.0);
(void)terrains->RenderHeightmap(terrainGuid, height.Value(), area);

const Name layers[] = {grass, rock};
(void)terrains->RenderWeightmaps(terrainGuid, weights.Value(), Span<const Name>(layers), area);
```

- 부르는 쪽이 대상의 사용자여야 한다(`Create`나 `AddUser`). 함수는 사용자를 더하지 않는다.
- 부른 때의 지형을 한 번 그린다. 지형이 바뀌면 다시 부른다. 에디터에서는 화면에 보이는 병합 결과다.
- 그리기는 렌더 lane에서 한다. 성공은 lane에 올렸다는 뜻이다. 셰이더나 장치의 실패는 lane이 Error를 남긴다(mip 생성과 같다).
- 숨긴 component도 그린다. 렌더 텍스처가 없으면 그리는 동안만 만든다.
- 구멍은 이름이 `EngineTerrainHoleLayerName`인 layer다. `targetLayers`에 없어도 안다. 높이에는 나타나지 않는다.
- 로드된 component만 그린다. 스트리밍으로 아직 없는 곳은 지형 밖과 같다.

**범위.** `TerrainTargetArea`는 `toWorld`, `minimum`, `maximum`이다. 대상의 왼쪽 위 모서리가 `minimum`, 오른쪽 아래 모서리가 `maximum`이다. 회전해도 된다. 지형의 로컬 위쪽 축을 따라 지형에 내린다. 기본값(`minimum`과 `maximum`이 같다)은 로드된 지형 전체다. `LoadedTargetArea(guid)`가 그 범위를 준다. 다른 화면에서 같은 자리를 맞추는 데 쓴다.

**오류.** 아무것도 바꾸지 않는다. 하나만 다르다. mip을 다시 만드는 작업을 lane에 올리지 못하면 그 오류를 주는데, mip 0은 이미 새 내용이다.

| 오류 | 까닭 |
| --- | --- |
| `NotFound` | 지형이 없다. 범위를 비웠는데 로드된 component가 없다. 대상을 모른다. `targetLayers`에도 로드된 component에도 없는 layer 이름이다(이름을 로그에 남긴다) |
| `Unsupported` | 렌더 연결이 없다(전용 서버) |
| `NotReady` | 범위에 닿는 component의 heightmap이나 대상의 GPU 텍스처가 아직 없다. 다음 프레임에 다시 부른다 |
| `InvalidArgument` | 유한하지 않은 범위, 한 변이 0인 범위, 지형을 옆에서 보는 범위, 담을 수 없는 형식, 2D가 아닌 높이의 대상, 2D나 2D 배열이 아닌 weight의 대상, 모자란 채널, 빈 layer 목록 |

`targetLayers`에는 있고 로드된 component에는 없는 layer는 오류가 아니다. 0이 그려진다.

### 17.9.4 값의 모양

- **높이**는 17.4절의 형식 넷이고 채널을 담는 방법도 같다(`TerrainHeightChannels`). 받는 형식의 판정은 에디터와 같은 함수를 쓴다. 정점 사이는 16 bit 높이로 bilinear 보간한다. R과 G에 나눌 때는 보간한 값을 반올림한 뒤에 나눈다. R만 쓸 때는 소수가 남는다. `RGBA16Float`의 R은 65504에서 자른다(17.4절).
- **weight**는 17.4절의 내보내는 형식 여섯에 `RG8`, `RG16Float`, `RG32Float`를 더한다. layer는 채널 순서로 놓고, 채널이 차면 다음 층으로 간다. 층이 여덟인 RGBA8 배열은 layer 서른둘을 담는다. 이름 목록에 같은 이름이 있어도 된다.
- 지형 밖은 높이와 weight 모두 0이다. layer를 담는 알파도 0이다. 쓰지 않는 채널은 B가 0, 알파가 1이다. 남는 층은 (0, 0, 0, 1)이다.
- 정점 자리에서 1/1024 칸 안쪽이면 그 정점의 값이다. 그래서 정점 하나가 texel 하나인 대상에는 정점의 값이 그대로 나온다. `RGBA8`, `R8`과 `R32Float`는 TN15r1이 내보낸 것과 byte까지 같다. 나머지 float 형식은 장치의 나눗셈과 반올림이 달라 끝 자리가 다를 수 있다. 17.4절처럼 읽으면 같은 정수다.
- 가장자리의 정점 밖 반 칸은 그 정점의 값이다. 이웃 component가 없는 쪽만 그렇다. 대각선에만 이웃이 있으면 정점 밖의 그 모서리는 이웃의 것이다. 이웃의 가장자리에 걸친 자리도 그렇다.

### 17.9.5 만드는 것

| 곳 | 이름 | 하는 일 |
| --- | --- | --- |
| World | `TerrainHeightChannels` | 에디터에서 옮긴다. 에디터와 게임이 함께 쓴다 |
| World | `SceneTerrainTarget` | 그릴 값: 대상, 정점 좌표로 바꾼 범위, component 목록(자리, 크기, 텍스처, channel) |
| World | `RenderTerrainScene::DrawToTarget` | 접점의 새 함수 |
| WorldIntegration | `TerrainTargetFormats.h` | 형식의 판정. 에디터의 `TerrainTargetPixels`도 이것을 쓴다 |
| WorldIntegration | `TerrainTargetPlan` | 순수 함수. 값과 대상의 크기로 그리기 목록을 만든다 |
| RenderBase | `TerrainTargetDrawing.h`, `Utility/TerrainTarget.rsf` | 렌더 lane 작업과 셰이더 |
| Terrain | `TerrainWorldSubsystemTargets.cpp` | 지형, 범위, layer를 찾아 접점에 넘긴다 |

- **차례.** Terrain이 component마다 heightmap(이나 weightmap)을 `Acquire`하고 `DrawToTarget`을 부르고 `Release`한다. `DrawToTarget`은 대상을 얻고(`WriteTarget`) 형식을 보고 계획을 만들어 lane 작업을 올린 뒤 `FinishWrite`를 부른다. mip은 그것이 만든다. 작업은 텍스처를 올린 작업 뒤, 텍스처를 놓는 작업 앞에 있다. BuildFrame과 Commit 사이에 부르면 접점의 다른 함수처럼 Fatal이다.
- **계획.** 범위를 double로 정점 좌표의 평행사변형으로 바꾼다. 범위에 닿지 않는 component는 텍스처 없이 이웃으로만 목록에 있다. 닿는지는 범위를 감싸는 상자와 component를 반 칸 넓힌 상자로 본다. component마다 픽셀에서 사각형(scissor)을 구하고 대상과 겹치지 않으면 뺀다. 셰이더에는 그 사각형의 왼쪽 위 픽셀을 원점으로 하는 component 안의 좌표를 준다. 그래서 원점에서 먼 지형도 float로 충분하다. component는 행 우선 순서로 그린다. 접점은 이 순서가 아니면 `InvalidArgument`를 준다. 이웃을 이 순서로 찾는다. 둘레 반 칸이 대각선의 두 component에서 겹치면 뒤에 그린 것이 남는다. 모든 component에 소스가 없는 층은 지우기만 한다.
- **그리기.** 층마다 pass 하나다. 기록하다가 실패하면 그 뒤의 층은 건드리지 않고, 대상은 셰이더가 읽는 상태로 돌려놓는다. 지우기는 pass의 clear다. 전체화면 삼각형을 scissor로 잘라 component마다 한 번 그린다. 셰이더는 component 밖의 픽셀을 버리고 안쪽은 subsection 하나의 texel 넷을 읽어 섞는다. 샘플러를 쓰지 않으므로 이웃 텍셀이 섞이지 않는다. weight는 한 번에 텍스처 넷까지 읽는다.
- **상수**는 96 byte다. 어느 장치에서나 그리기별 상수에 들어간다.

### 17.9.6 시험

| 항목 | 단언 |
| --- | --- |
| 계획 | 정점 하나가 texel 하나인 범위, 일부, 회전, 뒤집힘(음수 scale), 원점에서 먼 지형, 겹치지 않음, 이웃이 있는 쪽과 없는 쪽, 대각선 이웃, 옆에서 보는 범위 |
| 형식 | 높이와 weight의 받는 형식과 거절하는 형식, 채널 × 층의 수, layer가 층 사이에 놓이는 자리, 층마다의 지우기 값 |
| lane | 기록 장치로 pass, 지우기, scissor, 상수, 묶은 텍스처와 그리기의 수, 끝난 뒤 셰이더 읽기 상태, 지워진 handle, 셰이더가 없음(Error 한 번), 놓은 소스, 기록하다가 실패해도 읽는 상태 |
| 장면 | 대상과 텍스처의 순서, mip을 다시 만듦, 내용의 번호가 오름, 모르는 텍스처, 연결이 없음 |
| Terrain | 가짜 장면이 받은 값: 이름으로 고른 channel, layer가 없는 component, 숨긴 component를 빌리고 놓음, region에 나뉜 지형, 로드된 범위, 범위 밖의 준비되지 않은 component와 거기에만 칠한 layer, 오류마다 하나 |
| 화면 | RT6의 장치 시험: 정점 하나가 texel 하나일 때 높이와 weight가 CPU의 값과 같다. 돌린 범위가 `SampleHeight`의 bilinear와 같다 |

## 17.10 패치의 render target 소스(TN15r3)

### 17.10.1 확인한 UE 5.8 사실

`Engine/Plugins/Editor/LandscapePatch/Source/LandscapePatch/Public/LandscapeTexturePatch.h` 30–90, 600–640, `Public/LandscapeTextureBackedRenderTarget.h`다.

- 소스 종류가 넷이다. `TextureAsset`은 텍스처 에셋이고 render target 에셋도 된다. `TextureBackedRenderTarget`은 패치가 가진 render target이고 Blueprint가 그린다. 저장할 때 내부 텍스처로 옮긴다. 그래서 메모리를 두 배 쓴다.
- 내용이 바뀐 것을 스스로 알지 못한다. 그린 쪽이 `RequestLandscapeUpdate`를 부른다.
- render target 에셋의 내용은 저장되지 않는다. 레벨을 다시 열고 병합하면 지우기 색으로 병합한다.

### 17.10.2 결정

| 번호 | 결정 | 까닭 |
| --- | --- | --- |
| TND55 | 패치의 텍스처 칸 셋(높이, weight, alpha)이 `Texture2D`와 `RenderTargetTexture2D`를 받는다. 소스 종류는 늘리지 않는다 | UE의 `TextureAsset`과 같다 |
| TND56 | 패치가 render target을 갖지 않는다. 그린 것을 저장하려면 소스를 Internal로 바꾼다. 그때의 내용이 내부 데이터가 된다 | 내부 데이터(15.9절)가 이미 저장, 복제, undo를 한다. 같은 내용을 두 벌 두지 않는다 |
| TND57 | 내용 번호가 오르면 스스로 읽어 와 다시 병합한다 | `FinishWrite`가 번호를 올린다. 따로 부를 것이 없다 |
| TND58 | 쓴 적이 없는 render target은 읽지 못한 텍스처와 같다(`NotFound`). 저장된 지형을 그대로 둔다 | 레벨을 다시 여는 것만으로 땅이 0으로 꺼지지 않는다 |

### 17.10.3 쓰는 쪽

패치의 Texture Asset 칸에 render target 에셋을 고른다. 그리는 쪽은 여느 render target처럼 쓰고 `FinishWrite`를 부른다. 몇 프레임 뒤에 지형이 따라온다.

- 결과는 지형에 저장된다. 레벨을 다시 열면 render target이 비어 있어도 지형은 그대로다. 다시 그리면 다시 병합한다. 내용이 같으면 병합하지 않는다.
- 비어 있는 동안 그 패치가 닿는 땅을 고치면 그 component의 병합이 막히고 한 번 알린다(15.7절). 다시 그리면 이어진다. 저장된 것과 같은 그림이어도 그렇다.
- 셸이 붙지 않는 명령줄에서는 읽을 수 없다(`Unsupported`). 저장된 결과를 쓰고 한 번 알린다. 셸이 붙어 있는데 아직 그릴 준비가 안 됐으면 `NotReady`다.
- 채널, 부호화, 감쇠, 텍스처 변환은 `Texture2D`와 같다. NativePackedHeight는 `RGBA8`만 된다. 정수 형식은 `Unsupported`다.
- `RGBA8Srgb`는 선형으로 푼 값이다. 회색 형식(`R8`, `R16Float`, `R32Float`)은 세 색이 같고 alpha가 1이다. `RG8` 계열의 파랑은 0이고 alpha는 1이다.

### 17.10.4 만드는 것

| 곳 | 이름 | 하는 일 |
| --- | --- | --- |
| Terrain | `heightTexture`, `TerrainWeightPatch::texture`, `TerrainPatchAlphaSettings::texture` | `SoftObjectRef<Texture>`와 `AllowedTypes` |
| Terrain | `TerrainPatchImageSource::BeginReview`, `EndReview` | 모든 패치를 다시 모으는 동안 묻지 않은 텍스처를 놓게 한다 |
| WorldIntegration | `RenderTargetWriteTarget::contentRevision` | 읽은 뒤에 바뀌었는지 본다 |
| TerrainEditor | `TerrainPatchTargets` | 물어 온 render target을 잡고, 번호가 바뀌면 읽고, 읽어 온 픽셀과 해시를 쥔다 |
| TerrainEditor | `TerrainEditorPatchImages` | 에셋이 render target이면 위에 묻는다 |
| TerrainEditor | `TerrainTargetShell` | 프레임마다 위를 진행시키고, 읽는 동안 프레임을 요청한다 |

- **상태 해시**는 읽어 온 mip 0의 픽셀, 형식, 크기, 풀기의 버전이다. 번호를 넣지 않으므로 같은 그림을 다시 그리면 같은 상태다.
- **읽기.** render target마다 한 번에 하나다. 읽는 동안 다시 그렸으면 끝난 뒤에 한 번 더 읽는다. 그래서 프레임마다 그려도 요청이 쌓이지 않는다. 새 값이 올 때까지는 앞 값을 준다.
- **번호.** 해시가 달라졌을 때만 `Serial()`이 오른다. 다음 Tick의 판정이 바뀐 component만 예약한다.
- **크기를 바꾸면** 내용이 사라진다. 쥔 값도 버리고 다시 그릴 때까지 `NotFound`다. 저장된 지형은 그대로다.
- **놓기.** 모든 패치를 다시 모은 뒤 아무 패치도 묻지 않은 것은 더 읽지 않는다. 그린 적이 없는 것은 놓는다. 그린 것은 GPU 텍스처를 잡고 있는다. 놓으면 내용이 사라져, 소스를 바꿨다가 undo한 패치가 빈 render target을 보기 때문이다(UE는 undo 기록이 에셋을 잡는다). 하나라도 모으지 못했으면 그대로 둔다. World가 끝나거나 셸이 떨어지면 모두 놓는다.
- **실패.** 읽기가 실패하면 그 오류를 준다. 다음에 그리거나 에셋이 바뀔 때 다시 읽는다. 장치를 잃었으면 셸이 다시 붙을 때 처음부터 한다.
- **알림.** 쓴 적이 없으면 다른 읽지 못한 텍스처와 같은 Warning이 그것을 말한다. 바뀔 때까지 한 번이다. 읽는 중(`NotReady`)이면 알리지 않는다. 읽었지만 풀지 못하는 것(packed 높이를 다른 형식에서 읽음)은 까닭이 같으면 다시 그려도 되풀이하지 않는다.

### 17.10.5 시험

| 항목 | 단언 |
| --- | --- |
| 값 | 형식마다 채널의 값, sRGB, 회색, `RG8`, packed 높이, 거절하는 정수 형식 |
| 읽기 | 쓴 적 없음, 읽는 중, 읽은 뒤, 읽는 동안 다시 씀, 같은 내용을 다시 씀(병합 없음), 크기 바꿈, 읽기 실패 뒤 다시 씀, 셸이 떨어짐 |
| 병합 | 그린 높이와 weight가 지형에 닿음, 닿는 component만 예약됨, 저장하고 다시 열면 병합이 없음(비어 있어도) |
| 소스 바꾸기 | Internal로 바꾸면 읽은 내용이 담기고 undo가 되돌림. 읽기 전이면 소스가 그대로고 알림 |
| 놓기 | 묻지 않는 것은 읽지 않음, 그린 것은 레벨을 닫을 때까지 잡음, 소스를 바꿨다가 undo하면 그림이 돌아옴 |
| 알림 | 프레임마다 그려도 풀지 못한 까닭은 한 번, 셸이 없으면 한 번, 막힌 병합은 같은 그림을 다시 그리면 이어짐 |
