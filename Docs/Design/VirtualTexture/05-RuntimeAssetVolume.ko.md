# 가상 텍스처 — 5. 런타임 가상 텍스처의 에셋과 볼륨

[목차](README.ko.md)

## 5.1 에셋 `RuntimeVirtualTexture`

픽셀 데이터가 없는 설정 에셋이다. 콘텐츠 브라우저에서 만들고, 접두사는 `RVT_`다.

| 필드 | 기본 | 범위와 뜻 |
| --- | --- | --- |
| `materialType` | `BaseColorNormalSpecular` | 2.4절 |
| `tileCountLog2` | 8 | 긴 축의 타일 수. 0–12, adaptive면 11–20 |
| `tileSize` | 256 | 64, 128, 256, 512, 1024 |
| `tileBorderSize` | 4 | 0, 2, 4, 6, 8 |
| `removeLowMips` | 0 | 0–5. 가장 거친 level을 뺀다 |
| `adaptive` | false | 9.2절 |
| `continuousUpdate` | false | 3.4절 |
| `compressTextures` | true | |
| `useLowQualityCompression` | false | `BaseColorNormalRoughness`에서만 |
| `useCustomPriority`, `customPriority` | false, `Normal` | 끄면 종류가 정한다: 색은 `High`, `Mask4`는 `BelowNormal`, 높이는 `Low`, 변위는 `Lower` |
| `clearTextures` | true | 끄면 타일을 지우지 않고 그린다. 지형처럼 전부 덮을 때만 쓴다 |
| `customMaterialData` | (0, 0, 0, 0) | `RuntimeVirtualTextureCustomData` 노드가 읽는다 |

UE는 타일 크기와 테두리를 단계 번호로 적지만 Rocks는 실제 texel 수를 적는다. 에디터의 선택지가 곧 값이다.

순수 함수(`VirtualTextureTypes`):

- `RuntimeVirtualTextureTiles(asset, volumeExtentX, volumeExtentY, countBias)` → 축마다의 타일 수(1.2절 2). bias를 뺀 뒤 1보다 작아지지 않는다.
- `RuntimeVirtualTextureMaxLevel(tiles, removeLowMips)`.
- `RuntimeVirtualTextureMemory(...)` → 모든 페이지를 담을 때의 byte. 에디터가 보여 준다.

검증은 저장과 쿠킹에서 같다. 범위를 벗어난 값은 오류다. 쿠킹 결과는 같은 필드이고, 게임 쿠킹에도 들어간다.

## 5.2 볼륨 `VirtualTextureVolumeComponent`

`SceneComponent`의 하위 형이다. 로컬의 [0, 1]³ 상자를 변환으로 늘려 덮을 범위를 정한다(UE와 같다). 로컬 X가 U, Y가 V이고, Z는 그릴 깊이의 범위다. `WorldHeight`는 세계 Z를 볼륨의 세계 bounds의 Z 범위로 적는다. 회전할 수 있다. 음수 크기는 받지 않는다. 에디터가 막고, 실행 중에는 크기 0과 같이 다룬다(5.3절).

| 필드 | 기본 | 뜻 |
| --- | --- | --- |
| `virtualTexture` | null | 에셋 |
| `hidePrimitives` | false | 켜면 `FromVirtualTexture`인 물체를 주 pass에서 뺀다(8.2절) |
| `enableInGame` | 참(플랫폼마다) | 끄면 게임에서 만들지 않는다 |
| `useMinQuality`, `minQuality` | false, `Low`(플랫폼마다) | 머티리얼 품질이 이보다 낮으면 게임에서 만들지 않는다. UE의 모바일용 값은 플랫폼마다의 값으로 적는다 |
| `enableScalability`, `scalabilityGroup` | false, 0 | 0–2. 타일 수를 줄이는 CVar를 고른다 |
| `enableForPolyteOnly` | false | Polyte를 쓰는 화면에서만 만든다 |
| `boundsAlignActor`, `snapBoundsToTerrain`, `expandBounds` | null, false, 0 | 에디터 전용. 9.1절 |

Actor `VirtualTextureVolume`은 이 component 하나를 갖는다.

함수:

- `Invalidate(bounds, priority)`: 세계 bounds가 덮는 페이지를 다시 그린다. 빈 bounds면 전체다.
- `RequestPreload(bounds, level)`: 그 범위의 페이지를 미리 만든다(8.4절).

## 5.3 장면에 넣기

- WorldIntegration이 에셋마다 `RenderVirtualTextureId`를 만든다. 머티리얼과 물체와 볼륨은 이 id로 만난다. id는 에셋의 판이 아니라 에셋을 가리킨다. 설정을 고쳐도 머티리얼을 다시 만들지 않는다.
- `SceneChangeList`에 볼륨 추가, 갱신, 제거를 더한다. `RenderVirtualTextureVolumeDesc`는 id, 에셋의 값 사본, 변환, 계산에 쓸 타일 수, `hidePrimitives`, 등록 순서 번호를 갖는다.
- 렌더러의 장면은 (id → 볼륨) 표를 갖는다. 같은 id가 둘이면 등록 순서가 늦은 것을 쓴다(VTD10).
- 변환이나 에셋의 값이 바뀌면 가상 텍스처를 새로 만든다. 옛것은 새것의 잠근 페이지가 그려질 때까지 남겨 화면이 비지 않게 한다. 보이는 옛것과 준비 중인 새것은 하나씩이다. 볼륨을 끌면 변환이 프레임마다 바뀌는데, 더 새로운 값이 오면 준비 중인 것을 버리고 다시 시작한다. 끄는 동안에는 옛 그림이 남고 멈추면 바뀐다. 공간이나 풀이 모자라 둘을 함께 둘 수 없으면 옛것을 먼저 없앤다. 새것이 Error로 실패하면 옛것도 없앤다.
- 크기가 0이거나 음수인 축이 있는 볼륨은 만들지 않고 Warning을 한 번 남긴다.
- 전용 서버와 렌더 연결이 없는 World에서는 아무 일도 하지 않는다.
