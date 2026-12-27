# 가상 텍스처 — 5. 런타임 가상 텍스처의 에셋과 볼륨

[목차](README.ko.md)

## 5.1 에셋 `RuntimeVirtualTexture`

픽셀 데이터가 없는 설정 에셋이다. 콘텐츠 브라우저에서 만들고, 접두사는 `RVT_`다.

| 필드 | 기본 | 범위와 뜻 |
| --- | --- | --- |
| `content` | `BaseColorNormalSpecular` | 담는 내용의 종류. 2.4절 |
| `tileCountLog2` | 8 | 긴 축의 타일 수. 0–12. adaptive면 20까지(VT8) |
| `tileSize` | 256 | 64, 128, 256, 512, 1024 가운데 하나(열거형) |
| `tileBorder` | 4 | 0, 2, 4, 6, 8 가운데 하나(열거형) |
| `removeLowMips` | 0 | 0–5. 가장 거친 level을 뺀다 |
| `adaptive` | false | 9.2절. 필드도 VT8에서 더한다 |
| `continuousUpdate` | false | 3.4절 |
| `compressTextures` | true | |
| `useLowQualityCompression` | false | `BaseColorNormalRoughness`에서만 |
| `useCustomPriority`, `customPriority` | false, `Normal` | 끄면 종류가 정한다: 색은 `High`, `Mask4`는 `BelowNormal`, 높이는 `Low`, 변위는 `Lower` |
| `clearTextures` | true | 끄면 타일을 지우지 않고 그린다. 지형처럼 전부 덮을 때만 쓴다 |
| `customMaterialData` | (0, 0, 0, 0) | `RuntimeVirtualTextureCustomData` 노드가 읽는다 |

UE는 타일 크기와 테두리를 단계 번호로 적지만 Rocks의 열거형은 값이 곧 texel 수다. 에디터의 선택지도 texel 수다.

필드의 값은 `RuntimeVirtualTextureValues`(RenderData)로 옮겨 다닌다. 객체를 빌리지 않는 사본이다. 순수 함수도 이 값을 받는다.

- `CheckRuntimeVirtualTexture(values)` → 만들 수 없는 첫 까닭. 범위 밖의 값이나 목록에 없는 열거 값이다.
- `RuntimeVirtualTextureTiles(values, volumeSizeX, volumeSizeY, countBias)` → 축마다의 타일 수(1.2절 2). 볼륨의 크기는 cm이고 부호를 보지 않는다. bias는 log2에 더하고, 더한 값을 0과 상한 사이로 자른다.
- `RuntimeVirtualTextureMaxLevel(values, tiles)`. 0보다 작아지지 않는다.
- `RuntimeVirtualTexturePriority(values)` → `useCustomPriority`가 꺼졌으면 종류가 정한 값이다.
- `RuntimeVirtualTextureLayerCount(content)`.

모두 담을 때의 크기는 형식 표(2.4절)가 있어야 하므로 VT4에서 더한다.

에디터에서는 필드의 범위와 열거형이 잘못된 값을 막는다. 쿠킹은 값을 고치지 않고 `CheckRuntimeVirtualTexture`의 까닭을 오류로 낸다. 쿠킹 결과는 같은 필드이고, 게임 쿠킹에도 들어간다.

## 5.2 볼륨 `VirtualTextureVolumeComponent`

`SceneComponent`의 하위 형이다. 로컬의 [0, 1]³ 상자를 변환으로 늘려 덮을 범위를 정한다(UE와 같다). 로컬 X가 U, Y가 V이고, Z는 그릴 깊이의 범위다. `WorldHeight`는 세계 Z를 볼륨의 세계 bounds의 Z 범위로 적는다. 회전할 수 있다. 음수 크기는 받지 않는다. 에디터가 막고, 실행 중에는 크기 0과 같이 다룬다(5.3절).

| 필드 | 기본 | 뜻 |
| --- | --- | --- |
| `virtualTexture` | null | 에셋 |
| `hidePrimitives` | false | 켜면 `FromVirtualTexture`인 물체를 주 pass에서 뺀다(8.2절) |
| `enableInGame` | 참(플랫폼마다) | 끄면 게임과 Tryout에서 만들지 않는다. 에디터 화면에는 늘 만든다 |
| `enableScalability`, `scalabilityGroup` | false, 0 | 0–2. 타일 수를 줄이는 CVar를 고른다 |
| `enableForPolyteOnly` | false | Polyte를 쓰는 화면에서만 만든다 |
| `boundsAlignActor`, `snapBoundsToTerrain`, `expandBounds` | null, false, 0 | 에디터 전용. 9.1절(VT7) |

UE의 `bUseMinMaterialQuality`와 `MinInGameMaterialQuality`는 두지 않는다. Rocks에는 실행 중에 바뀌는 머티리얼 품질이 아직 없다. 머티리얼 시스템이 그것을 만들 때 함께 더한다.

에디터, 게임, Tryout World에서만 장면에 넣는다. 미리 보기와 저장용 World에서는 넣지 않는다. Mobility의 기본은 `Stationary`다. bounds는 로컬 [0, 1]³ 상자를 변환한 것이다.

Actor `VirtualTextureVolume`은 이 component 하나를 갖는다. 레벨 스트리밍의 셀로 나뉘지 않는다(`spatiallyLoaded`의 기본이 false).

함수:

- `Invalidate(bounds, priority)`: 세계 bounds가 덮는 페이지를 다시 그린다. 빈 bounds면 전체다.
- `RequestPreload(bounds, level)`: 그 범위의 페이지를 미리 만든다(8.4절).

## 5.3 장면에 넣기

- 머티리얼과 물체와 볼륨은 `RenderVirtualTextureId`(에셋의 id, VTD18)로 만난다. 에셋의 판이 아니라 에셋을 가리키므로 설정을 고쳐도 머티리얼을 다시 만들지 않는다.
- `SceneChangeList`에 볼륨 추가, 갱신, 제거를 더한다. `RenderVirtualTextureVolumeDesc`는 `RenderVirtualTextureId`, 에셋의 값 사본, 변환(위치, 회전, 크기), 등록 순서 번호, `scalabilityGroup`(없음이거나 0–2), `hidePrimitives`, `polyteOnly`를 갖는다. 타일 수는 렌더러가 센다. 줄이는 CVar가 render lane의 것이기 때문이다. `WorldHeight`의 Z 범위도 렌더러가 변환에서 구한다.
- component는 에셋을 다 불러온 뒤에 볼륨을 넣는다. 에셋의 값이 바뀌면 갱신을 보낸다. 불러오지 못하면 Warning을 남기고 넣지 않는다.
- 등록 순서 번호는 World마다 1부터 늘고, 볼륨을 넣기로 한 때, 곧 에셋을 요청하기 전에 정한다. 에셋을 먼저 불러온 것이 이기지 않게 하려는 것이다. 갱신은 번호를 바꾸지 않는다. 그래야 필드를 고쳤다고 이기는 볼륨이 바뀌지 않는다. 에셋을 다른 것으로 바꾸면 새로 넣은 것이라 새 번호를 받는다. `enableInGame`을 껐다가 켜도 같다. 렌더 연결이 바뀌면 모두 다시 넣고, 이때도 전의 순서를 지킨다.
- 렌더러의 장면은 볼륨 표와, (`RenderVirtualTextureId` → 쓰는 볼륨)을 갖는다. 같은 id가 여럿이면 등록 순서가 가장 늦은 것을 쓴다(VTD10). 다음은 후보가 아니다.
  - 크기가 0이거나 음수인 축이 있는 볼륨. Warning을 한 번 남긴다. 값이 고쳐졌다가 다시 틀리면 또 남긴다.
  - Polyte가 꺼졌을 때의 `polyteOnly` 볼륨.
  후보에서 빠지면 앞의 것이 이긴다. 후보가 둘 이상이 되면 Warning을 한 번 남기고, 하나로 줄었다가 다시 늘면 또 남긴다.
- 변환이나 에셋의 값이 바뀌면 가상 텍스처를 새로 만든다(VT4). 옛것은 새것의 잠근 페이지가 그려질 때까지 남겨 화면이 비지 않게 한다. 보이는 옛것과 준비 중인 새것은 하나씩이다. 볼륨을 끌면 변환이 프레임마다 바뀌는데, 더 새로운 값이 오면 준비 중인 것을 버리고 다시 시작한다. 끄는 동안에는 옛 그림이 남고 멈추면 바뀐다. 공간이나 풀이 모자라 둘을 함께 둘 수 없으면 옛것을 먼저 없앤다. 새것이 Error로 실패하면 옛것도 없앤다.
- 보이기 설정(`visible`)은 보지 않는다. UE처럼 볼륨은 그리는 물체가 아니라 범위다. 끄려면 에셋을 비우거나 `enableInGame`을 쓴다.
- 전용 서버와 렌더 연결이 없는 World에서는 아무 일도 하지 않는다.
