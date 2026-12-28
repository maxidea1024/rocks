# 지형 — 15. 패치

[목차](README.ko.md)

## 15. 패치(TN15a–TN15d)

메시나 Actor에 붙여 지형을 그 모양에 맞추는 컴포넌트다. 패치를 옮기면 지형이 따라 바뀌고, 지우면 원래대로 돌아온다. 칠하거나 조각한 데이터는 건드리지 않는다. UE LandscapePatch 플러그인과 같은 기능이다.

경로 약어: `PA/` = `Engine/Plugins/Editor/LandscapePatch/Source/LandscapePatch/`, `PS/` = `Engine/Plugins/Editor/LandscapePatch/Shaders/Private/`.

### 15.1 UE 방식

1. **기반** `ULandscapePatchComponent`(`PA/Public/LandscapePatchComponent.h`): 에디터 전용 SceneComponent다. 값은 `Priority`, `PriorityInitialization`(AcquireHighest 기본, KeepOriginal, SmallIncrement), 지형, edit layer GUID, `bIsEnabled`다.
2. **붙이기.** 컴포넌트를 만들면 edit layer GUID → 지형 → 아무 지형의 차례로 붙을 곳을 찾는다. 지형에 붙을 때는 GUID가 가리키는 패치 layer, 없으면 첫 패치 layer, 그것도 없으면 "Patches" layer를 만든다. 그 뒤 우선순위를 정한다: AcquireHighest는 그 layer의 가장 높은 값 + 1, SmallIncrement는 자기 값 + 0.01이다.
3. **edit layer** `ULandscapePatchEditLayer`: 절차 layer다. 텍스처를 저장하지 않고, 여럿 둘 수 있고, 모든 대상 종류를 다룬다. 패치를 (우선순위, 이름 해시, 이름) 순으로 하나씩 따로 섞는다.
4. **원 패치** `ULandscapeCircleHeightPatch`: 원 안을 중심의 높이로 평평하게 하고 `Falloff` 동안 원래 높이로 돌아간다. `bEditVisibility`면 높이 대신 원 안을 구멍으로 만든다.
5. **텍스처 패치** `ULandscapeTexturePatch`: 사각형에 높이 텍스처와 칠 layer weight 텍스처를 붙인다. 섞기 방식(AlphaBlend, Additive, Min, Max), 가장자리 감쇠(원, 둥근 사각형), 높이 부호화, 텍스처 변환, alpha 소스를 고른다.
6. **다시 계산.** 값, 위치, 켜짐이 바뀌거나 등록, 파괴, undo 때마다 지형 전체의 갱신을 요청한다. 어느 component가 낡았는지는 저장하지 않는다.

### 15.2 Rocks 구조(TND36)

| UE | Rocks | 모듈 |
| --- | --- | --- |
| `ULandscapePatchEditLayer` | `TerrainPatchLayer` | `Terrain` |
| `ULandscapePatchComponent` | `TerrainPatchComponent`(추상, 에디터 전용) | `Terrain` |
| `ULandscapeCircleHeightPatch` | `TerrainCircleHeightPatch` | `Terrain` |
| `ULandscapeTexturePatch` | `TerrainTexturePatch` | `Terrain` |
| `ULandscapeWeightPatchTextureInfo` | `TerrainWeightPatch`(구조체) | `Terrain` |
| 패치마다의 `RenderLayer` | `TerrainPatchSet`(계산) | `TerrainTools` |

- **CPU에서 계산한다.** 병합이 CPU이므로(TND9) 패치도 정점마다 계산해 병합 입력으로 넣는다. GPU에서 그려 다시 읽는 길은 render target을 소스로 쓰는 패치가 생길 때 더한다(15.10절).
- **컴포넌트는 쿠킹에서 빠진다.** 에디터 전용 클래스라 `StripEditorOnlyLevelObjects`가 뺀다. 게임은 저장된 병합 결과만 읽는다.
- **`TerrainPatchLayer`**: `TerrainProceduralLayer`의 하위 클래스다. `NeedsPersistentTextures()` 거짓, `SupportsMultiple()` 참, 대상 종류 셋 모두 참, `HeightBlendMode()` AlphaBlend, 기본 이름 "Patches". 만들기 창에 종류로 나온다.

### 15.3 데이터를 저장하지 않는 edit layer

지금까지 모든 edit layer는 component마다 데이터 항목(`TerrainEditLayerData`)이 있었다. `NeedsPersistentTextures()`가 거짓인 layer는 항목을 두지 않는다.

- `TerrainEditLayerState::storesData`가 이 값을 나른다. 기본은 참이다.
- 항목 없음의 뜻은 하나다: `storesData`가 거짓이면 정상이고, 참이면 지금처럼 `InvalidArgument`다. `storesData`가 거짓인데 항목이 있으면 손상으로 보고 `InvalidArgument`다.
- 자리별 규칙:

| 자리 | `storesData`가 거짓인 layer |
| --- | --- |
| 만들기, 지우기 | component를 건드리지 않는다. 지우면 그 layer의 패치가 닿던 칸만 병합을 예약한다 |
| Clear(높이, weight, 칠 layer 하나), 칠 layer 하나로 채우기 | 도구로 고칠 수 없는 layer의 거절(`EditingUnsupported`)이 먼저다: Warning과 `InvalidArgument`. 메뉴에는 나오지 않는다(`TerrainEditLayerEntry::storesData`) |
| Collapse(합쳐 없애기, 합침 받기) | 능력 질의가 거짓이라 거절한다 |
| Collapse All | UE와 같다. 0번 layer를 합쳐 없앨 수 있으면 된다. 위에 있던 패치 layer는 그때의 모양으로 바닥에 합쳐져 없어지고, 그 패치는 붙은 layer를 잃는다(15.8절이 알린다) |
| component 더하기, 가져오기, region 옮기기, 크기 바꾸기 | 항목을 만들지도 찾지도 않는다 |
| 크기 바꾸기 뒤의 패치 | 새 지형 Actor와 새 layer GUID가 생긴다. 옛 지형에 붙은 패치의 `terrain`과 `editLayer`를 같은 Transaction에서 새 값으로 바꾸고, 지형 전체를 병합하므로 새 격자로 다시 계산된다(TN15a3) |
| `ReadHeights`, `ReadHeightAlpha`, `ReadWeights`와 그 짝인 쓰기 | `Unsupported` |
| edit layer 하나 내보내기(`TerrainImageReader::Open`), 그 layer를 고른 region 복사 | 시작할 때 `Unsupported`. 메뉴와 단추는 끈다 |
| `ReadCombinedHeights` | 패치를 계산해 넣는다(15.6절) |
| 칠 제한, 칠해진 layer 찾기, 칸마다의 허용 목록 | 저장한 값만 본다. 패치가 칠하는 layer는 병합 결과에서 센다 |
| 표시(`TerrainDisplayPlanes`) | 고른 edit layer의 weight 표시는 빈 값이다 |

### 15.4 `TerrainPatchComponent`

클래스가 `ROCKS_CLASS(EditorOnly)`라 쿠킹 데이터와 게임 World에는 없다. 필드의 쓰기(편집, undo, 설정 함수)는 모두 setter의 `Apply`를 지나 바뀐 것을 알린다.

| 필드 | 기본 | 뜻 |
| --- | --- | --- |
| `patchEnabled` | 참 | 거짓이면 지형을 바꾸지 않는다 |
| `priority` | 1000 | 같은 layer 안의 순서. 높을수록 뒤에 섞는다 |
| `priorityInitialization` | AcquireHighest | 만들 때와 복사할 때의 우선순위 |
| `terrain` | 비어 있음 | 지형의 주인 Actor(`SoftEntityId`) |
| `editLayer` | 0 | 패치 layer의 GUID(화면에는 이름 목록) |
| `isPlaced` | 거짓 | 처음 붙이기를 했다(숨은 값, 15.7절) |

- **키.** 패치 하나의 키는 `DeriveGuid(Actor::GetEntityGuid(소유 Actor), 컴포넌트 이름)`이다. 레벨 안의 값이라 저장하고 다시 열어도, 그 레벨을 레벨 인스턴스로 넣어도 같다. 같은 레벨을 둘 편입하면 겹치므로 적용 기록은 레벨과 함께 가른다(15.7절).
- **순서.** (`priority`, 키, 레벨 인스턴스 GUID) 순이다. UE는 이름 해시를 쓰지만 Rocks의 전체 이름은 레벨 이름에 따라 바뀐다. `priority`는 유한해야 한다.
- **등록.** `OnRegister`가 `TerrainWorldSubsystem`의 패치 목록에 자기를 넣고 `OnUnregister`가 뺀다. 목록이 바뀌거나, 위치가 바뀌거나(`OnTransformUpdated`), 설정 함수나 편집이 값을 바꾸면 목록의 번호 `PatchSerial()`이 오른다. 임시 Actor(`SpawnParams::transient` — 끌어 놓기 미리 보기)의 패치는 넣지 않는다.
- **유효한 패치**: 켜져 있고, `terrain`이 등록된 지형이고, `editLayer`가 그 지형의 `TerrainPatchLayer`다. layer의 보임은 보지 않는다. 아니면 지형을 바꾸지 않는다. 15.8절의 검사가 까닭을 알린다.

### 15.5 `TerrainPatchSet`

World를 읽어 순수한 값으로 굳힌 패치 목록이다. 만들고 나면 World를 보지 않아 작업 스레드에서 읽을 수 있다.

```cpp
// World의 지형 하나에 붙은 유효한 패치를 모은다. 텍스처는 풀지 않고 크기와 소스 해시만 묻는다.
static Result<TerrainPatchSet> Collect(World& world, const TerrainInfo& info) noexcept;

// layers의 패치 가운데 components에 닿는 것의 텍스처를 푼다. 읽지 못한 것은 Warning을 남기고, 그
// 텍스처를 쓰는 FillHeights와 FillWeights가 그 오류를 돌려준다.
Result<void> LoadImages(Span<const Guid> layers, Span<const IntVec2> components) noexcept;

// layer의 패치 가운데 component에 닿는 것이다(순서대로).
Result<void> Touching(const Guid& layer, IntVec2 component, Array<uint32>& out) const noexcept;

// 패치 하나가 component 정점에 주는 높이와 alpha다.
Result<void> FillHeights(uint32 patch, IntVec2 component, Span<uint16> heights,
                         Span<uint16> alpha) const noexcept;

// 패치 하나가 칠 layer 하나에 주는 weight와 alpha다. layerAlpha는 edit layer의 weight alpha이고
// 정점 alpha에 곱해 담는다(15.6절). 그 칠 layer를 바꾸지 않으면 거짓이다.
Result<bool> FillWeights(uint32 patch, const AssetId& paintLayer, float layerAlpha,
                         IntVec2 component, Span<uint8> weights,
                         Span<uint16> alpha) const noexcept;
```

- **접근 범위.** 패치를 읽는 쪽은 지형 World의 객체를 쥔 채(`World::With`) 텍스처를 묻는다. 텍스처는 에셋 패키지 집합의 객체라 그 범위에서는 `WrongContext`다. 에디터 구현이 여는 동안과 읽는 동안 집합의 `ObjectAccessScope`를 연다(개정 296).
- **텍스처 값.** `TerrainPatchImageSource`의 `Describe(id)`는 텍스처를 풀지 않고 크기와 상태 해시(소스 byte의 해시, 형식, 감마)를 준다. `Find(id, channel)`은 channel 하나를 푼 `TerrainPatchImage`를 `SharedPtr<const>`로 준다: 4096 × 4096 텍스처가 64 MB이고 RGBA를 다 풀면 256 MB다. sRGB 텍스처는 선형으로 푼 값이고, 회색 텍스처는 세 색 channel이 같고, 없는 alpha는 1이고, 유한하지 않은 값은 0이다. set이 함께 쥐므로 병합하는 동안 에셋이 바뀌어도 값이 그대로다. 지형 편집 World 서비스의 `TerrainEditorPatchImages`가 구현해 `TerrainWorldSubsystem::SetPatchImages`로 등록한다. 상태 해시가 바뀐 것은 다시 풀고, 쥔 것이 256 MB를 넘으면 오래 쓰지 않은 것부터 버린다. 풀지 못한 것과 이미 알린 것도 에셋이 바뀔 때까지 기억한다. 등록한 것이 없으면 텍스처를 읽는 패치는 `NotReady`로 실패한다.
- **만드는 때.** 병합(`TerrainWorldMerge::Process`)이 처리할 지형에 보이는 패치 layer가 있을 때 만들고, 예약된 component에 닿는 패치가 예약된 종류에 쓰는 텍스처만 푼다. 그 종류의 alpha가 0인 layer의 것도 풀지 않는다. 합성 읽기는 고른 layer 아래에 보이는 패치 layer가 있을 때만 만들고(`TerrainWorldEdit`가 첫 읽기에 만들어 끝까지 쓴다), `TerrainEditData::ReadCombinedHeights`는 인자로 받는다. 보이는 패치 layer가 있는데 인자가 null이면 `InvalidArgument`다. 도구는 `TerrainWorldEdit::ReadCombinedHeights`를 쓴다. 그래서 텍스처를 읽지 못해도 조각, 칠, layer 지우기 같은 다른 조작은 된다.
- **닿음.** 패치의 정점 사각형(감쇠 포함, 바깥쪽으로 올림)과 component의 정점 사각형이 겹치는지다.
- 정점 (x, y)의 지형 좌표는 정수 그대로다. UE heightmap 화소 중심의 반 화소 옮김은 정점 좌표와 같은 자리다.

**원 패치.** 중심 c와 반지름은 지형 정점 공간의 값이다.

- 배율 s = |패치 scale.X| / |지형 scale.X|. R = `radius` · s + e, F = `falloff` · s + e. e는 `exclusiveRadius`면 0, 아니면 1이다(정점 하나만큼 넓혀 원에 걸친 삼각형까지 평평하다).
- 높이 = 중심의 지형 로컬 z를 16 bit로 바꾼 값이다. 범위 밖은 자른다.
- alpha = d ≤ R이면 1, 아니면 1 − min((d − R) / max(F, 1e−4), 1). 마커는 AlphaBlend다.
- `editVisibility`면 높이는 바꾸지 않고, d ≤ R인 정점의 구멍 weight가 1이다. 감쇠는 없다.
- 새로 놓을 때(복사가 아니면) 소유 Actor의 bounds 아래 면 가운데로 옮기고 `radius` = √(ex² + ey²), `falloff` = `radius` / 2로 둔다. bounds가 비었으면 기본값(500, 500) 그대로다(UE는 0이 된다).

**텍스처 패치.**

- 패치 → world는 컴포넌트 변환에서 기울기를 지형의 것으로 바꾼 것이다(도는 것은 자기 yaw만). 사각형은 `unscaledCoverage`이고, 해상도 r인 텍스처의 끝 texel 중심이 사각형의 변에 놓인다(전체 폭 = coverage / max(r − 1, 1) · r). 그래서 높이와 weight마다 자기 텍스처의 해상도로 사각형과 감쇠를 따로 구한다.
- 정점은 지형 로컬 z가 0인 점으로 본다(UE는 heightmap 값 0의 자리다. 기울지 않은 지형에서는 같다). scale X나 Y가 0이면 지형을 바꾸지 않는다.
- 값은 bilinear, 되풀이(wrap), 가장 큰 mip에서 읽는다. 텍스처 변환(`scale`, `rotation`, `offset`, `useWorldUnitTiling`, `useWorldPosition`)은 `PA/Private/LandscapeTexturePatch.cpp`의 식을 그대로 쓴다.
- 감쇠(`PS/LandscapeTexturePatchPS.usf`의 `GetFalloffAlpha`): alpha = cos²(t · π / 2) · (m / m₀). t는 안쪽에서 0, 가장자리에서 1이다. m₀ = `falloff` / min(|scale.X|, |scale.Y|)이고(UE는 음수 scale에서 감쇠가 없어진다) m은 m₀를 L의 반으로 자른 값이다. L은 반 texel 테두리까지 든 전체 크기의 짧은 변이다. m₀가 0이면 비율은 1이고 안쪽은 t = 0, 바깥은 t = 1이다.
  - 둥근 사각형: d는 coverage의 두 변에서 안쪽으로 잰 거리(축마다)를 m으로 나눈 값이다. 두 축 모두 0과 1 사이면 t = min(1, |(1, 1) − d|), 아니면 t = 1 − min(1, min(d.x, d.y))다. 어느 축이든 −0.0001보다 작으면 바깥이다.
  - 원: 반지름 L / 2에서 안쪽으로 잰 거리 d로 t = max(0, 1 − d / m)이다. d ≤ 0이면 바깥이다.
- 높이: 저장 값 v에서 h = k · (v − z₀) + b. k = 128 · `worldSpaceScale` / 지형 scale.Z(NativePackedHeight는 1), `applyComponentZScale`면 컴포넌트 scale.Z를 곱한다. b는 `zeroHeightMeaning`을 따른다: PatchZ는 패치 원점의 높이, TerrainZ는 0, WorldZero는 world z 0의 높이(모두 지형 로컬 상대값). 결과는 32768 + h다. z₀는 NativePackedHeight와 Internal이면 32768, 나머지는 `zeroInEncoding`이다. NativePackedHeight 에셋의 v는 감마를 풀지 않은 RGBA8 원본의 R · 256 + G이고(다른 형식은 `Unsupported`), 나머지는 고른 channel의 값이다.
- `heightEncoding`을 사람이 Inspector에서 바꾸거나 `SetHeightEncoding`으로 바꾸면 `zeroInEncoding`과 `worldSpaceScale`도 그 부호화의 기본값이 된다: ZeroToOne은 0.5와 400, WorldUnits는 0과 1, NativePackedHeight는 그대로다(UE `ResetHeightEncodingMode`). 동반 필드로 알려 undo 한 번이 셋을 되돌린다.
- alpha = 감쇠 · alpha 소스의 값. 마커는 섞기 방식이다.
- weight 하나(`TerrainWeightPatch`): 칠 layer 이름, 구멍 여부, 소스와 channel, 텍스처 변환, 선택으로 자기 alpha와 섞기 방식. 같은 칠 layer가 둘이면 앞의 것을 쓴다(앞의 것이 영향 없는 소스여도 뒤의 것은 쓰지 않는다).
- 소스 종류는 None, Internal(15.9절), TextureAsset이다. TextureAsset인데 에셋을 고르지 않았으면 높이와 weight는 영향이 없고, alpha 소스면 1이다(UE와 같다). 고른 에셋을 읽지 못하면 오류다.
- alpha 소스는 None(1), Internal, TextureAsset, SourceTextureChannel(값 텍스처의 channel)이다. channel은 Red, Green, Blue, Alpha, Luminance다.
- 필드와 기본값:

| 묶음 | 필드(기본값) |
| --- | --- |
| Settings | `unscaledCoverage`(2000, 2000), `blendMode`(AlphaBlend), `falloffMode`(RoundedRectangle), `falloff`(0) |
| Height Patch | `heightSource`(None), `heightChannel`(Red), `heightTexture`, `heightTransform`, `heightAlpha`(소스 None, channel Alpha), `heightEncoding`(WorldUnits — 다른 값은 ZeroToOne, NativePackedHeight), `zeroInEncoding`(0), `worldSpaceScale`(1), `zeroHeightMeaning`(PatchZ), `applyComponentZScale`(참) |
| Weight Patches | `weightPatches`, `weightAlpha`(소스 None, channel Alpha), `weightBlendMode`(AlphaBlend) |
| `TerrainWeightPatch` | `layerName`, `editVisibility`(거짓), `source`(None), `texture`, `transform`, `channel`(Red), `overrideAlpha`(거짓)와 `alpha`, `overrideBlendMode`(거짓)와 `blendMode`(AlphaBlend) |
| 텍스처 변환 | `useWorldUnitTiling`(거짓), `useWorldPosition`(거짓), `scale`(1, 1), `rotation`(0), `offset`(0, 0) |
| Initialization(TN15c) | `baseResolutionOffTerrain`(참), `resolutionMultiplier`(1), `initSizeX`(33), `initSizeY`(33) |

### 15.6 병합

- **높이.** `TerrainPatchLayer`는 병합 입력에서 닿는 패치 수만큼의 layer가 된다. 하나마다 `FillHeights`의 평면, AlphaBlend, 높이 alpha는 그 edit layer의 값이다. layer마다 양자화하므로 UE가 패치마다 따로 섞는 것과 같다.
- **음수 높이 alpha**는 그대로 병합 식에 넣는다. UE는 섞기 alpha를 1로 두고 패치 높이에 layer alpha를 곱한다. 원 패치는 world 높이에 곱해서 지형이 world 0에서 떨어져 있으면 alpha 0.5에서 엉뚱한 높이로 간다. Rocks는 두 패치 모두 alpha로 앞 값과 섞기만 한다: 0.5면 패치 높이와 앞 높이의 가운데다.
- **weight.** 패치 하나가 weight 병합의 layer 하나다. 패치가 바꾸지 않는 칠 layer의 평면은 새 상태 **제외**(`TerrainWeightBlendMode::Excluded`)다: 앞 값을 그대로 두고, Premultiplied 묶음의 합 S와 S′에도 들지 않는다(UE는 renderer가 켠 target layer만으로 묶음을 만든다). weight를 하나도 바꾸지 않는 패치는 넣지 않는다.
- **weight alpha.** edit layer의 weight alpha는 `FillWeights`가 정점 alpha에 곱하고, 병합 입력의 layer alpha는 1이다. 구멍도 같다(UE와 같다). 병합 식의 Premultiplied 단계와 구멍은 layer alpha를 쓰지 않으므로 거기에 넣으면 값이 사라진다.
- **칠 layer 목록.** component의 칠 layer는 저장한 항목의 합집합에 닿는 패치가 칠하는 layer를 더한 것이다. 이름은 지형의 칠 layer 목록에서 찾는다. 지형에 없는 이름은 칠하지 않고 검사가 알린다.
- **법선 경계.** 법선은 이웃 줄을 읽으므로 패치가 바꾼 component의 이웃 여덟도 지금의 병합 규칙대로 다시 계산한다.
- **합성 읽기.** `ReadCombinedHeights`는 고른 layer보다 아래의 패치 layer를 같은 `TerrainPatchSet`으로 넣는다. 그래서 도로 패치 위에서 Smooth를 쓰면 도로를 읽는다.

### 15.7 다시 병합하기(TND37)

component마다 **적용한 패치 행**을 저장한다(`TerrainMergedData::patches`). 행은 (`key`, `level`, `levelInstance`) 순서로 두고, 섞는 순서는 `state`에 든 우선순위와 layer가 나타낸다.

| `TerrainAppliedPatch` | 뜻 |
| --- | --- |
| `key`, `layer` | 패치 키와 edit layer GUID |
| `level`, `levelInstance` | 패치가 든 레벨 에셋과 레벨 인스턴스 GUID. component와 같은 레벨이면 둘 다 0이다 |
| `heightState`, `weightState` | 그 종류에 넣은 값의 `ContentHash`. 0이면 그 종류를 바꾸지 않는다 |
| `missing` | 아래 "로드되지 않은 레벨"의 행이다 |

- **같은 레벨을 비우는 까닭.** 새 레벨은 처음 저장할 때, 있던 레벨은 다른 이름으로 저장할 때 에셋 id가 바뀐다. 레벨을 인스턴스로 넣어도 바뀐다. id를 적으면 그때마다 값이 같은데도 다시 병합하고 패키지가 바뀐 것이 된다.
- **`state`의 입력**은 우선순위, layer의 GUID와 `FillHeights`, `FillWeights`가 읽는 굳힌 값 전부다: 지형 기준의 변환과 크기, 섞기, 감쇠, 부호화, 푼 칠 layer의 `AssetId`(없으면 0), 텍스처의 저장된 소스 해시, 계산 식의 버전 `TerrainPatchSet::Version`. 지형을 옮기거나 칠 layer의 정보 에셋을 바꾸면 값이 달라진다. 텍스처는 풀지 않고 해시만 읽으므로 레벨을 열 때 텍스처를 풀지 않는다.
- **텍스처의 자리**는 패치가 덮는 정점 사각형의 세 모서리가 읽는 uv(한 단위 1e−6)로 적고, 패치의 자리는 세 모서리가 놓인 정점(한 단위 1e−4)으로 적는다. 한 단위보다 작은 어긋남은 같은 상태다.
- **쓰기.** 병합이 component 하나의 높이나 weight를 실제로 쓴 뒤 그 종류의 `state`만 바꾼다. 높이만 병합했으면 weight의 `state`는 옛 값이라 weight가 낡은 것으로 남는다. 두 `state`가 모두 0이고 `missing`이 아닌 행은 지운다.
- **보임과 alpha**는 행에 넣지 않는다. 숨긴 layer의 패치도 행은 있다. 보임, alpha, layer 순서를 바꾸면 지금처럼 그 조작이 병합을 예약한다. 패치 layer를 지우면 그 GUID의 행이 있는 component만 예약한다.
- **판정.** `TerrainEditorPatchWatch::Check()`가 지금의 `TerrainPatchSet`에서 component마다 있어야 할 행을 만들고 저장된 행과 견준다. 다르면 다른 종류의 병합을 그 component에 예약한다. 다른 component에 닿는 패치의 텍스처는 예약하기 전에 푼다: 병합이 곧 쓸 값이고, 풀지 못하면 병합도 할 수 없다. 해시를 얻지 못했거나 풀지 못한 패치는 그 종류의 저장된 행 그대로로 보고, 한 번 알리고, 에셋이 바뀌거나 저장할 때 다시 묻는다. 그래서 읽지 못하는 텍스처 하나가 레벨을 여는 것만으로 레벨을 바뀐 것으로 만들지 않는다. 읽지 못하던 패치가 다시 읽히면, 내용이 저장된 행과 같아도 그 패치가 막아 남아 있던 예약을 마저 처리한다.
- 옮기기, 값 바꾸기, 끄기, 지우기, undo, 지형 옮기기, 텍스처 다시 가져오기, 레벨 다시 열기가 모두 이 판정 하나로 처리된다. UE는 바뀔 때마다 지형 전체를 다시 병합한다.
- **비용.** `PatchSerial()`, 지형 색인의 번호, 칠 layer 테이블의 번호(`TerrainInfo::LayersRevision`), 지형의 위치, 텍스처 값의 번호가 앞과 같으면 바로 돌아온다. 다르면 모든 지형의 행을 견준다. 로드된 레벨의 목록(레벨 에셋의 id까지: 다른 이름으로 저장하면 바뀐다)과 component 목록의 번호도 함께 본다. edit layer 목록은 보지 않는다: 그 조작과 undo가 병합을 예약한다.
- **끄는 동안**(gizmo): 놓을 때 한 번 병합한다. `updateEditLayersDuringInteractiveChanges`가 켜졌으면 끄는 동안에도 한다. 5.4절의 다른 값과 같은 규칙이고, UE는 프레임마다 한다.
- **로드되지 않은 레벨의 패치.** 행의 레벨(인스턴스)이 World에 없으면 그 행의 빠짐은 차이로 보지 않는다. 다른 까닭으로 그 component를 병합하면 패치 없이 병합되고, 행은 `missing`으로 남고, 레벨 이름을 든 Warning을 한 번 남긴다. 레벨이 다시 올라오면 다시 병합한다(패치가 없어졌으면 행을 지운다). 돌아온 패치의 `state`가 행과 같아도 병합한다: 그래야 `missing`이 지워진다. 돌아왔지만 텍스처를 읽지 못하는 패치는 읽힐 때까지 `missing`으로 남는다. 행의 layer가 지형에 없으면 레벨과 관계없이 없어진 패치다. Warning은 부르는 쪽이 `TerrainWorldMergeOptions::missingPatchLevels`로 받아 레벨 경로로 남기고, 받지 않으면 병합이 id로 남긴다. `missing` 행이 있는 component의 쿠킹은 레벨 이름을 들고 거절한다: 도로가 사라진 땅을 조용히 내보내지 않는다. UE는 지형 proxy를 로드할 때 겹친 패치 Actor를 함께 로드한다(`AffectsLandscapeActorDescProperty`).
- **크기 바꾸기와 Collapse All.** 로드되지 않은 레벨의 패치는 새 지형으로 옮기지도, 남는 layer에 굽지도 못한다. 조작은 하고 레벨마다 Warning을 남긴다: 레벨을 로드하고 `terrain.fix_patch_bindings`를 부르면 다시 붙는다. 크기 바꾸기가 도중에 실패하면 이미 옮긴 패치를 옛 지형으로 돌려놓는다.
- **유한하지 않은 값.** 우선순위, 크기나 자리가 유한하지 않은 패치는 알리고 뺀다. 패치 하나가 지형 전체의 병합을 막지 않는다.
- **영영 없어진 레벨.** 지금의 에디터는 레벨을 하나만 연다. 그래서 다른 레벨의 행은 명령줄과 시험에서만 생기고, 남으면 `terrain.forget_missing_patches`로 지운다. 여러 레벨을 함께 여는 편집을 들일 때 정할 것: 어떤 레벨 인스턴스 Actor도 만들지 않는 `levelInstance`의 행은 없어진 패치로 본다. 지형이 든 레벨을 인스턴스로 넣으면 행의 인스턴스 GUID가 달라지는 것도 그때 다룬다.
- **지형이 내려간 채 옮긴 패치.** 저장된 땅은 그 지형을 다시 열 때까지 옛 모양이고, 그 상태의 쿠킹은 옛 땅을 내보낸다. UE와 같다.
- **시점.** 병합 처리기가 5.4절의 모든 처리 지점(도구 적용, Transaction을 닫기 전, undo 뒤, 저장 전, 프레임)에서 병합보다 먼저 부른다. 예약이 없어 일찍 나가는 검사보다도 앞이다. 저장 전에는 앞서 실패한 것도 다시 한다. 닫을 때의 차례는 처음 붙이기, component와 그룹과 spline의 감시, 패치 판정, 병합이다.
- **텍스처를 읽지 못함.** 조각처럼 다른 까닭으로 예약된 component에 그 패치가 닿으면 그 component만 병합하지 않고 예약이 남는다. 다른 component는 병합된다. 처리는 실패가 아니다(`TerrainMergeOutcome::blockedComponents`): 실패로 두면 끄는 동안의 갱신이 상관없는 자리에서도 멈춘다. 저장하면 남은 병합이 적히고(5.4절) 쿠킹이 거절한다. 같은 텍스처는 한 번만 알린다(`TerrainPatchImageSource::ShouldReport`). Collapse All과 합성 읽기는 값을 정할 수 없으므로 실패한다.

**처음 붙이기.** 에디터가 컴포넌트를 만들면 그 Transaction이 닫히기 전에(`TransactionClosingListener`) `isPlaced`가 거짓인 패치를 15.1절 2의 차례로 붙이고 우선순위와 처음 크기를 정한 뒤 `isPlaced`를 참으로 쓴다. 이 자리에서만 한다. undo 뒤와 저장 전과 프레임에서는 하지 않는다.

- 대상은 닫히는 Transaction의 구조 기록에 새로 생긴 패치뿐이다. 레벨 로드, undo, redo, 이름 바꾸기로 새로 보이는 패치는 대상이 아니다. 병합을 미루는 조건(Interactive 편집)과 따로 본다. World가 Busy라 고치지 못하면 붙지 않은 패치로 남고 15.8절이 알린다.
- "Patches" layer를 만들면 같은 Transaction에 기록된다. undo 한 번이 패치, 붙이기, layer를 모두 되돌린다. 늘 맨 위에 만들고 자리를 묻지 않는다. UE는 창으로 묻지만 닫는 중에는 창을 열 수 없다. layer 수가 상한이면 붙이지 않고 까닭을 알린다.
- 지형이 둘 이상이면 패치 원점이 놓인 지형을 먼저 고르고, 없으면 색인 순서의 첫 지형이다. UE는 순서가 정해지지 않은 첫 지형이다.
- 붙일 지형이 없어도 `isPlaced`는 참이 된다. 나중에 지형을 만들었을 때 저절로 붙지 않는다(UE와 같다). 15.8절의 고치기가 붙인다.
- 복사와 붙여넣기는 `isPlaced`가 참인 채로 온다. 새로 생긴 것 가운데 참인 패치도 붙이고(이미 맞으면 아무것도 쓰지 않는다) 우선순위를 `priorityInitialization`대로 정한다. 크기와 자리는 그대로 둔다. UE도 복사본을 붙인다: 원본의 지형이 없는 레벨에 붙여 넣었을 수 있다. 여럿이면 원래 `priority`가 낮은 것부터, 같으면 만든 차례로 준다(복사본의 키는 새 값이라 원본의 차례를 나타내지 않는다).
- AcquireHighest는 같은 layer의 다른 패치 가운데 가장 높은 값과 1000 중 큰 쪽에 1을 더한다. 지형에 붙지 못했으면 값을 그대로 둔다. SmallIncrement는 늘 0.01을 더한다.
- 원 패치의 처음 크기: 소유 Actor의 등록된 primitive component의 경계를 모두 합친 상자에서, 자리는 바닥 가운데, `radius`는 √(ex² + ey²), `falloff`는 그 절반이다. 상자가 없거나 넓이가 0이면 자리와 기본값을 그대로 둔다(UE는 이때 월드 원점으로 옮긴다). 부모의 scale이 0이라 옮길 수 없어도 그대로 두고 알린다.
- 새로 생긴 객체는 `TransactionHistory::AppendCreated`가 준다. 저장하지 않는 Actor의 패치는 등록되지 않아 대상이 아니다. 실패한 패치는 `isPlaced`가 거짓으로 남고 Error를 남긴다.
- Transaction 밖에서 만든 패치(명령줄, 스크립트)는 저절로 붙지 않는다. `TerrainPatchBinding::Bind`를 부른다.

### 15.8 검사와 고치기

`TerrainPatchBinding`(`TerrainTools`)이 붙이기와 검사를 한다. 명령줄도 쓴다.

```cpp
// 문제를 하나 고르거나 None을 준다. World를 바꾸지 않는다. 패치가 아니면 읽기 오류다.
static Result<TerrainPatchProblem> Check(World& world, ObjectHandle patch) noexcept;

// 아래 테이블의 차례로 붙인다. layer를 만들면 settings의 상한을 따르고 sink에 기록한다. 붙일 지형이
// 없으면 NotFound, 상한이면 CapacityExceeded이고 아무것도 바꾸지 않는다.
static Result<void> Bind(World& world, ObjectHandle patch, const TerrainSettings& settings,
                         TerrainChangeSink& sink) noexcept;

// 크기 바꾸기가 쓴다. 옛 지형에 붙은 패치를 새 지형의 같은 자리 layer에 붙인다(15.3절).
static Result<void> Rebind(World& world, ObjectHandle oldTerrain, Span<const Guid> oldLayers,
                           ObjectHandle newTerrain, Span<const Guid> newLayers) noexcept;
```

명령줄은 `TerrainDiscardChangeSink`를 넘긴다. 읽기 전용 레벨은 부르는 쪽이 막는다: 에디터는 읽기 전용 세션에서 편집을 열지 않고, 명령줄은 저장할 수 있는 레벨만 연다. 처음 붙이기는 `TerrainPatchPlacement::PlaceCreated`가 한다.

| 문제 | 고치기 |
| --- | --- |
| 켜져 있는데 지형이나 edit layer가 비었다(`Unbound`) | 처음 붙이기와 같은 차례로 붙인다 |
| 가리키는 지형이 World에 없고 그 layer도 없다(`TerrainMissing`) | 패치 원점의 지형, 없으면 첫 지형 |
| GUID의 layer가 다른 지형에 있다(`OtherTerrain`) | 그 지형으로 바꾼다 |
| GUID의 layer가 없거나(`LayerMissing`) 패치 layer가 아니다(`NotPatchLayer`) | 지형의 첫 패치 layer. 없으면 만든다 |
| 지형에 없는 칠 layer 이름 | 고치지 않는다. 알리기만 한다 |

- 패치 layer를 지워도 패치의 `editLayer`는 그대로 둔다. UE는 비운다. 그대로 두면 지우기의 undo가 패치를 다시 붙이고, 그동안은 위 검사가 알린다.
- 콘솔 명령 `terrain.fix_patch_bindings`가 World의 모든 패치를 Transaction 하나로 고치고 고친 수를 로그에 남긴다. 지형 모드의 알림 자리에 문제 수와 "Fix Patch Bindings" 단추를 둔다.
- 레벨을 열 때와 저장할 때 문제가 있으면 Warning을 패치마다 한 번 남긴다. 고쳤다가 다시 생긴 문제는 다시 알린다.
- **빠진 패치 잊기.** 콘솔 명령 `terrain.forget_missing_patches`가 열린 레벨의 모든 지형에서 `missing` 행을 지운다(`ForgetMissingTerrainPatches`). 패치가 든 레벨을 지웠으면 다시 로드할 수 없어, 이 명령이 없으면 그 지형을 쿠킹할 길이 없다. 땅은 그대로고 undo가 없다. 그 자리에서 패키지를 저장할 것으로 표시한다(표시하지 않으면 지운 것이 저장되지 않는다). 그 레벨을 다시 로드하면 패치가 다시 적용된다.
- 편집 World마다 `TerrainEditorPatchBindings`가 이 일을 하고 `TerrainEditorMerge`가 쥔다. 콘솔 명령은 횟수만 올리고 편집 World 서비스가 다음 프레임에 한다.

### 15.9 텍스처 패치의 내부 데이터(TN15c, TND38)

소스가 Internal이면 값을 컴포넌트가 갖는다.

- **데이터 묶음.** `TerrainPatchData`는 크기, 값(높이 `uint16` 또는 weight `uint8`), 선택 alpha(`uint8`)를 든 바뀌지 않는 값이다. id는 내용의 해시에서 만든 GUID라서 같은 내용은 같은 id다. 내용을 바꾸는 조작은 새 묶음을 만든다.
- **자리.** 묶음은 컴포넌트의 `TerrainPatchDataSet`이 쥐고, 필드에는 id만 둔다: `heightData`, `TerrainWeightPatch`의 `data`, `TerrainPatchAlphaSettings`의 `data`(모두 화면에 나오지 않는 필드). 그래서 배열 원소를 지우거나 옮기거나 복제해도, undo가 필드를 되돌려도 데이터가 맞다. 따로 기록하는 단계가 없다.
- **쓰지 않게 된 묶음**은 undo가 되돌릴 수 있으므로 레벨을 닫을 때까지 컴포넌트가 쥔다.
- **저장.** `WriteNativeEditData`가 싣는다(2.3절과 같은 길, 마커 "TNPD"와 버전 1). 레벨 저장과 복제는 필드가 가리키는 묶음만, 지운 컴포넌트의 undo 스냅샷은 모두 싣는다. 묶음은 id 순서이고 읽을 때 id를 다시 계산해 맞춘다. 손상은 `CorruptData`, 새 버전은 `Unsupported`이고 컴포넌트는 묶음이 없는 상태다.
- 필드가 가리키는 묶음이 없으면 읽지 못한 텍스처와 같다(`NotFound`, 15.7절). 저장된 지형은 그대로다.
- **병합.** 상태는 id다. 높이는 z₀ = 32768, k = 1로 읽고(NativePackedHeight와 같다) 부호화 필드와 channel은 쓰지 않는다. 풀어 둔 사본을 만들지 않고 묶음을 바로 샘플링한다(`TerrainPatchData::Sample`): 묶음은 바뀌지 않으므로 병합이 나눠 쥔다. 같은 id의 묶음이 여러 패치에 없으면 한 번만 알린다. alpha 소스가 SourceTextureChannel이면 묶음의 alpha이고 없으면 1이다. 텍스처 변환은 그대로 쓴다.
- **소스 바꾸기.** 사람이나 도구가 편집하면 컴포넌트의 `AfterEdit`가 하고, 코드는 `SetHeightSource`가 한다. 함께 바뀌는 필드는 동반 필드로 알려 undo 한 번이 되돌린다.
  - TextureAsset → Internal: 에셋의 해상도 그대로 묶음을 만들고 에셋 참조를 비운다. 높이는 지금의 부호화로 푼 heightmap 값이다: 32768 + 128 · `worldSpaceScale` / 지형 scale.Z · (v − `zeroInEncoding`)(UE `GetHeightConvertToNativeParams`). `worldSpaceScale`이 0이면 1로, 붙은 지형이 없으면 지형 scale.Z를 1로 본다(UE와 같다). alpha 소스가 SourceTextureChannel이면 그 channel을 묶음의 alpha로 담는다. UE는 에셋을 패치 해상도(기본 32)로 줄여 담는다. Rocks는 줄이지 않으므로 지형이 그대로다. 지형이 담지 못하는 높이(±256 cm · 지형 scale.Z 밖)는 자르고 그 수를 Warning으로 알린다.
  - None → Internal: 빈 묶음이다. 높이는 32768, weight와 alpha는 255다(UE와 같다). 크기는 아래 해상도 규칙이다.
  - TextureAsset이나 None으로: `data`를 비운다. None이면 에셋 참조도 비운다. alpha 소스의 SourceTextureChannel도 None처럼 비운다.
  - 에셋을 읽지 못하면 Warning을 남기고 소스를 TextureAsset으로 둔다.
- **해상도**: `baseResolutionOffTerrain`이 참이고 붙은 지형이 있으면 max(1, ceil(|coverage · scale / (q / `resolutionMultiplier`)|) + 1)이다. q는 지형 칸의 긴 변이고, 배율이 0 이하이면 1이다. 아니면 `initSizeX`, `initSizeY`다. 상한은 한 변 4096이고 넘으면 자르고 알린다. 4096보다 큰 에셋을 담을 때도 bilinear로 줄이고 알린다. 묶음마다 크기가 따로 있으므로, 하나를 새로 담을 때 다른 묶음을 다시 샘플링하지 않는다(UE는 모두 같은 해상도로 바꾼다).
- **담을 값 읽기.** `ReadTerrainPatchBase`가 그 패치 바로 앞까지 섞은 높이와 weight를 준다: 아래의 edit layer 전부와, 같은 layer에서 (우선순위, 키) 순서로 앞선 패치다. 저장된 병합 결과에는 자기와 뒤의 것이 들어 있어 쓰지 않는다. 자기 layer보다 위의 edit layer도 빼므로, 담은 값 위에 그것들이 다시 얹힌다. 병합은 Collapse All과 같은 `TerrainEditLayerMerge`를 쓴다. 아래의 패치가 텍스처를 읽지 못하면 조작이 그 오류로 실패한다.
- texel (i, j)의 자리는 텍스처의 끝 texel 가운데를 coverage의 변에 놓는 규칙(15.5절)의 정점 공간 자리이고, 그 자리의 네 정점을 bilinear로 읽는다. 자리가 빈 칸이면 지형의 경계로 자른 자리에서 가장 가까운 component의 가장 가까운 점을 읽고 한 번 알린다. 칸의 경계에 10⁻⁴ 정점 안으로 가까우면 이웃 칸의 것으로도 보아, 지형의 변에 맞춘 패치가 빈 칸으로 가지 않는다.
- **Reinitialize Height**: 앞 높이를 새 묶음에 담는다. 켜져 있지 않거나, 지형이나 layer에 붙지 않았거나, 소스가 TextureAsset이면 까닭을 알리고 거절한다. 소스가 None이면 Internal로 바꾼다. alpha 소스는 None, 섞기는 AlphaBlend, 텍스처 변환은 기본값이 된다(UE는 변환을 그대로 두어 기본값이 아니면 땅이 어긋난다). `zeroHeightMeaning`의 b를 빼고 `applyComponentZScale`이면 scale.Z로 나눠 담는다. UE는 나누지 않아 scale.Z가 1이 아니면 땅이 달라진다. scale.Z가 0이면 거절한다. 감쇠가 0이고 texel이 정점에 맞으면(Snap To Terrain과 배율 1) 땅이 그대로다. 나머지는 bilinear 오차만큼 다르다. scale.Z가 1보다 크면 저장 값 한 칸이 그만큼 커서 scale.Z / 2칸까지 다르다. 반올림은 `TerrainPatchHeightRounding`이 담기와 섞기를 짝으로 한다: 담을 때 내리고 섞을 때 올려 정수 높이가 그대로 돌아온다(scale.Z가 음수면 반대). 값이 갈리는 자리는 0.5가 아니라 0.5에서 10⁻⁴만큼 옮긴 곳이다: 패치 높이가 꼭 반 칸이어도 계산 오차로 한 칸이 오르내리지 않는다. `uint16`을 넘는 값은 자르고 알린다.
- **Reinitialize Weights**: 지형의 칠 layer마다 weight 패치를 내부 데이터로 만든다(정의 에셋이 없는 이름은 뺀다). 담는 값은 마지막 FinalWeightBlending 정규화 **앞**의 것이다(`TerrainMerge::MergeUnfinishedWeights`): 정규화한 값을 담으면 위의 edit layer가 더 섞인 뒤의 비가 달라진다. 8 bit로 담으므로 한 칸까지 다를 수 있다. 구멍은 지형의 목록에 있거나, 이 패치가 이미 구멍을 뚫거나, 사각형 안에 구멍이 있을 때다. 이미 뚫는 패치에는 구멍이 없는 것도 담아 옛 구멍을 지운다. 이미 있는 것은 다시 쓰고(같은 layer가 여럿이면 모두) 자기 alpha와 섞기를 끄고 변환을 기본값으로 둔다. 소스가 TextureAsset인 것은 알리고 건너뛴다. 패치 전체의 alpha 소스는 None이 된다. 하나도 담지 않았으면(모두 TextureAsset) 아무것도 바꾸지 않는다. 패치 전체의 섞기가 AlphaBlend가 아니면 다시 쓴 것만 자기 섞기를 AlphaBlend로 켠다(UE와 같다).
- **Snap To Terrain**: yaw를 지형의 가장 가까운 90°로, 기울기를 지형의 것으로, 크기를 칸 수의 정수로(홀수 번 돌면 X와 Y를 바꿔), 가운데를 정점이나 칸 가운데로 맞춘다. 칸 수는 적어도 1이고, 지형이나 패치의 scale X나 Y가 0이면 거절한다(UE는 돌리기만 하고 끝낸다). 기운 지형에서 90°나 180° 돌린 패치는 yaw만 더하므로 칸에 꼭 맞지 않는다(UE와 같다). 칸의 X와 Y가 다른 지형에서는 해상도가 긴 변을 따르므로 짧은 변의 texel이 정점에 맞지 않아, 맞춘 뒤에 담아도 bilinear 오차가 남는다.
- 세 조작은 `TerrainTexturePatchOps`다. 편집 한 번(출처 Tool)이라 undo 한 번이 되돌린다. 하지 않은 까닭은 `TerrainTexturePatchRefusal`(꺼짐, 붙지 않음, 텍스처 에셋, 크기 0)로 주고 로그를 남기지 않는다. 화면이 까닭을 보인다.
- 데이터를 잃은 weight 패치(프리팹)가 있어도 다른 원소는 고칠 수 있다: `SetWeightPatches`는 목록의 Internal 원소가 이미 가리키던 id를 받는다. 자리는 달라도 되고(다른 원소를 지울 수 있다) 값과 alpha를 따로 본다. 빈 id는 받지 않는다.
- **한계.** 프리팹은 native 편집 데이터를 싣지 않는다. 프리팹에 넣은 패치는 소스를 TextureAsset으로 쓴다. Internal이면 `NotFound`로 알린다.

### 15.10 들이지 않는 것

| UE | 까닭 |
| --- | --- |
| 패치가 가진 render target(texture-backed render target) 소스 | 텍스처 칸에 render target 에셋을 고르고, 저장하려면 소스를 Internal로 바꾼다([17.10절](17-RenderTargets.ko.md)) |
| `RequestLandscapeUpdate`(Blueprint) | 값이 바뀌면 판정이 스스로 안다 |
| 옛 `ALandscapePatchManager`와 옮기기 명령 | UE의 옛 저장 형식이다 |
| 지형 proxy를 로드할 때 패치 Actor를 함께 로드하기 | 대신 빠진 패치를 행에 남기고 쿠킹이 거절한다(15.7절) |

### 15.11 화면(TN15d, TND39)

Inspector와 선택 표시는 엔진의 공용 기능을 넓혀 쓰고, 지형은 무엇을 보일지만 준다(TND39). 지형만의 칸이나 그리기 경로는 없다.

- **넣기.** 컴포넌트 더하기 메뉴의 Terrain 묶음에 "Terrain Circle Height Patch"와 "Terrain Texture Patch"가 나온다.
- **지형 고르기.** `terrain`은 레벨의 지형 Actor를 고르는 행이다(RocksStrata 29장 ST6d16, `AllowedTypes = "rocks::Terrain"`). region은 고를 수 없다. 로드되지 않은 레벨의 지형이면 "Not Loaded"다.
- **지형을 바꾼 뒤.** 사용자가 `terrain`을 바꾸면 `editLayer`가 같은 편집에서 따라간다(UE `SetLandscape`). undo 하나로 둘 다 돌아간다.

  | 새 값 | `editLayer` |
  | --- | --- |
  | 비었다 | 비운다 |
  | 지금 layer가 새 지형의 패치 layer다 | 그대로 둔다 |
  | 새 지형에 패치 layer가 있다 | 첫 패치 layer |
  | 새 지형에 패치 layer가 없다 | 비우고, Transaction이 닫힐 때 "Patches" layer를 만들어 붙인다 |
  | 풀리지 않는다 | 그대로 둔다. 로드되면 15.8절의 검사가 본다 |

  layer 만들기는 구조 편집이라 필드 편집 안에서 할 수 없다. 그래서 `TerrainPatchComponent::AfterEdit`는 subsystem에 붙일 패치로 적기만 하고, 새 패치를 붙이는 자리(`TerrainEditorPatchBindings`, Transaction이 닫히기 직전)가 함께 처리한다. 취소된 Transaction의 기록은 버린다.
- **edit layer 고르기.** `editLayer`는 그 지형의 패치 layer 이름 목록이다. 맨 앞은 "None"이고, 찾지 못한 GUID는 "Layer Not Found"다. 고른 패치들의 지형이 서로 다르면 목록이 비고 "None"만 고를 수 있다.
- **단추.** UE의 `CallInEditor` 함수와 같은 범주에 둔다. 고른 패치 모두에 undo 하나로 적용한다.

  | 범주 | 단추 | 하는 일(15.9절) |
  | --- | --- | --- |
  | Height Patch | Reinitialize Height | 지금 땅의 높이를 패치에 담는다 |
  | Weight Patches | Reinitialize Weights | 지금 땅의 weight를 패치에 담는다 |
  | Initialization | Snap To Terrain | 자리와 크기를 지형의 정점에 맞춘다 |

  읽기 전용 레벨과 prefab 에셋에서는 꺼진다. 거절하면 까닭을 에디터 알림으로 보인다. 여럿 가운데 일부만 거절하면 나머지는 적용하고 거절한 수와 첫 까닭을 알린다. 담을 weight가 없는 Reinitialize Weights(칠 layer가 없거나 모두 텍스처 에셋을 쓴다)도 거절이다. 실패하면 모두 되돌리고, 되돌리지도 못했으면 일부가 바뀌었을 수 있다고 알린다.
- **선택 표시.** 고른 텍스처 패치가 켜져 있으면 사각형을 빨간 선으로 그린다(두께 3, 지형에 가리지 않는다). 가운데는 패치의 자리, 크기는 덮는 크기에 배율을 곱한 값이다. 원 패치는 UE에 표시가 없다.
  - 컴포넌트의 선택 선(`AppendEditorSelectionLines`)은 지금까지 아이콘이 있는 컴포넌트에만 불렸다. `HasEditorSelectionLines()`를 참으로 재정의하면 아이콘이 없어도 불린다. 선마다 앞에 그릴지를 정한다(`ShapeLine::isForeground`). 둘 다 다른 컴포넌트도 쓴다.
  - 레벨 뷰포트의 `LevelSelectionOutline`은 프리미티브에만 선택 표시를 했다. 선을 그릴 수 있는 컴포넌트(`ShowsEditorSelectionLines()`: 아이콘이 있거나 `HasEditorSelectionLines()`가 참)에도 한다. 오디오의 감쇠 모양(AudioSystem 3.63.13절)도 이것으로 보인다.
- **알림.** 붙지 않은 패치가 있으면 지형 모드의 알림 자리에 "N terrain patches are not assigned to an edit layer."와 "Fix Patch Bindings" 단추를 둔다. 수는 패치나 지형이 바뀐 뒤에만 다시 센다. 다른 알림이 있으면 그것이 먼저다. 붙일 지형이 없으면 보이지 않는다. 단추를 눌러도 붙지 않은 패치가 남으면 글이 "could not be assigned"로 바뀌고 Output Log를 가리킨다.
- **edit layer 목록.** 패치 layer의 줄은 그 종류의 아이콘과 도움말을 보이고, 고르면 도구로 고칠 수 없는 layer의 까닭이 목록 아래에 나온다(`TerrainEditBlock::LayerUnsupported`, 8.11.3절).

### 15.12 단계

| 단계 | 내용 | 시험 |
| --- | --- | --- |
| TN15a1 | `storesData`와 15.3절의 자리들, `TerrainPatchLayer`, 제외 상태 | 저장하지 않는 layer가 있는 지형의 모든 조작과 undo, 묶음 합 |
| TN15a2 | 기반 컴포넌트, 원 패치, 등록과 키, `TerrainPatchSet`, 병합과 합성 읽기 | 원의 식(UE 셰이더의 값), 이웃 component의 경계가 같음, 순서, 음수와 0.5 alpha |
| TN15a3 | 적용한 패치 행(편집 소스 형식 5), 판정, 처음 붙이기, 검사와 고치기 | 옮기기, undo, 다시 열기에 병합 없음, 지형 옮기기, 내려간 레벨(같은 레벨을 둘 놓고 하나만 내리기 포함)과 쿠킹 거절, 칠 layer 정보 바꾸기, 높이만 병합한 뒤의 weight, 여럿 복사, 크기 바꾸기, layer 만들기가 든 undo 한 번 |
| TN15b | 텍스처 패치(에셋 소스), weight 패치, 텍스처 값 소스 | 감쇠와 부호화의 식, 에셋 다시 가져오기, 읽지 못한 텍스처 |
| TN15c | 내부 데이터(15.9절): c1 데이터 묶음과 소스 바꾸기, c2 병합, c3 Reinitialize와 Snap | 담은 뒤 지형이 그대로, 저장과 다시 열기, undo, weight 패치 배열의 지우기와 복제, 읽지 못한 에셋 |
| TN15d | 15.11절: d1 Inspector의 엔티티 참조 행과 Guid 후보, d2 지형과 layer 고르기, 단추, d3 선택 선과 알림 | 지형을 바꾼 뒤의 네 경우와 undo, 취소, 여럿 고르기, 단추의 적용과 거절, 아이콘 없는 컴포넌트의 선, 실제 UI 경로, 화면 직접 확인 |

TN15의 나머지(Polyte 지형, RVT, 스크립트 brush, render target)는 10장의 행 그대로이고 선행을 기다린다.
