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
| Clear(높이, weight, 칠 layer 하나) | `Unsupported`. 메뉴에는 나오지 않는다(`TerrainEditLayerEntry::storesData`) |
| Collapse(합쳐 없애기, 합침 받기) | 능력 질의가 거짓이라 거절한다. Collapse All도 거절하고 까닭에 layer 이름을 적는다 |
| component 더하기, 가져오기, region 옮기기, 크기 바꾸기 | 항목을 만들지도 찾지도 않는다. 크기를 바꾼 지형은 전체를 병합하므로 패치도 새 격자로 다시 계산한다 |
| `ReadHeights`, `WriteHeights`, `ReadWeights`, `WriteWeights` | `Unsupported` |
| `ReadCombinedHeights` | 패치를 계산해 넣는다(15.6절) |
| 칠 제한, 칠해진 layer 찾기, 칸마다의 허용 목록 | 저장한 값만 본다. 패치가 칠하는 layer는 병합 결과에서 센다 |
| 데이터 맞추기(`TerrainEditDataReconcile`) | 항목이 없는 것이 맞는 상태다. 남은 항목이 있으면 지우고 Warning을 남긴다 |
| 표시(`TerrainDisplayPlanes`) | 고른 edit layer의 weight 표시는 빈 값이다 |

### 15.4 `TerrainPatchComponent`

필드는 모두 `#if ROCKS_WITH_EDITOR_DATA` 안의 `EditorOnly`다. 안쪽 변경은 설정 함수로도 할 수 있다(`SetEnabled`, `SetPriority`, `SetTerrain`, `SetEditLayer`).

| 필드 | 기본 | 뜻 |
| --- | --- | --- |
| `enabled` | 참 | 거짓이면 지형을 바꾸지 않는다 |
| `priority` | 1000 | 같은 layer 안의 순서. 높을수록 뒤에 섞는다 |
| `priorityInitialization` | AcquireHighest | 만들 때와 복사할 때의 우선순위 |
| `terrain` | 비어 있음 | 지형의 주인 Actor(`SoftEntityId`) |
| `editLayer` | 0 | 패치 layer의 GUID(화면에는 이름 목록) |
| `isPlaced` | 거짓 | 처음 붙이기를 했다(숨은 값, 15.7절) |

- **키.** 패치 하나의 키는 `DeriveGuid(소유 Actor의 entityGuid, 컴포넌트 이름)`이다. 저장하고 다시 열어도 같고, 순서와 적용 기록에 쓴다.
- **순서.** (`priority`, 키) 순이다. UE는 이름 해시를 쓰지만 Rocks의 전체 이름은 레벨 이름에 따라 바뀐다. `priority`는 유한해야 한다.
- **등록.** `OnRegister`가 `TerrainWorldSubsystem`의 패치 목록에 자기를 넣고 `OnUnregister`가 뺀다. 목록이 바뀌거나, 위치가 바뀌거나(`OnTransformUpdated`), 설정 함수나 편집이 값을 바꾸면 목록의 번호 `PatchSerial()`이 오른다. 임시 Actor(`SpawnParams::transient` — 끌어 놓기 미리 보기)의 패치는 넣지 않는다.
- **유효한 패치**: 켜져 있고, `terrain`이 등록된 지형이고, `editLayer`가 그 지형의 `TerrainPatchLayer`다. 아니면 지형을 바꾸지 않는다. 15.8절의 검사가 까닭을 알린다.

### 15.5 `TerrainPatchSet`

World를 읽어 순수한 값으로 굳힌 패치 목록이다. 만들고 나면 World를 보지 않아 작업 스레드에서 읽을 수 있다.

```cpp
// World의 지형 하나에 붙은 패치를 모은다. images는 텍스처 패치의 값을 준다(null이면 텍스처 패치가
// 있을 때 NotReady).
static Result<TerrainPatchSet> Collect(World& world, const TerrainInfo& info,
                                       TerrainPatchImageSource* images) noexcept;

// layer의 패치 가운데 component에 닿는 것이다(순서대로).
Span<const uint32> Touching(const Guid& layer, IntVec2 component) const noexcept;

// 패치 하나가 component 정점에 주는 높이와 alpha다.
Result<void> FillHeights(uint32 patch, IntVec2 component, Span<uint16> heights,
                         Span<uint16> alpha) const noexcept;

// 패치 하나가 칠 layer 하나에 주는 weight와 alpha다. 그 칠 layer를 바꾸지 않으면 거짓이다.
Result<bool> FillWeights(uint32 patch, const AssetId& paintLayer, IntVec2 component,
                         Span<uint8> weights, Span<uint16> alpha) const noexcept;
```

- **텍스처 값.** `TerrainPatchImageSource`는 에셋 하나를 풀어 돌려주는 interface다. 지형 편집 World 서비스가 구현해 `TerrainWorldSubsystem`에 등록한다(풀어 둔 값을 쥐고, 에셋이 바뀌면 버린다 — `TerrainEditorSplineModulation`과 같은 방식). 읽지 못하면 그 오류다. 텍스처 없음으로 바꾸지 않는다.
- **만드는 때.** `TerrainWorldEdit::Open`이 켜진 `TerrainPatchLayer`가 하나라도 있을 때만 만든다. 묶음이 소유한다.
- **닿음.** 패치의 정점 사각형(감쇠 포함, 바깥쪽으로 올림)과 component의 정점 사각형이 겹치는지다.
- 정점 (x, y)의 지형 좌표는 정수 그대로다. UE heightmap 화소 중심의 반 화소 옮김은 정점 좌표와 같은 자리다.

**원 패치.** 중심 c와 반지름은 지형 정점 공간의 값이다.

- 배율 s = |패치 scale.X| / |지형 scale.X|. R = `radius` · s + e, F = `falloff` · s + e. e는 `exclusiveRadius`면 0, 아니면 1이다(정점 하나만큼 넓혀 원에 걸친 삼각형까지 평평하다).
- 높이 = 중심의 지형 로컬 z를 16 bit로 바꾼 값이다. 범위 밖은 자른다.
- alpha = d ≤ R이면 1, 아니면 1 − min((d − R) / max(F, 1e−4), 1). 마커는 AlphaBlend다.
- `editVisibility`면 높이는 바꾸지 않고, d ≤ R인 정점의 구멍 weight가 1이다. 감쇠는 없다.
- 새로 놓을 때(복사가 아니면) 소유 Actor의 bounds 아래 면 가운데로 옮기고 `radius` = √(ex² + ey²), `falloff` = `radius` / 2로 둔다. bounds가 비었으면 기본값(500, 500) 그대로다.

**텍스처 패치.**

- 패치 → world는 컴포넌트 변환에서 기울기를 지형의 것으로 바꾼 것이다(도는 것은 자기 yaw만). 사각형은 `unscaledCoverage`이고, 해상도 r인 텍스처의 끝 texel 중심이 사각형의 변에 놓인다(전체 폭 = coverage / (r − 1) · r).
- 값은 bilinear, 되풀이(wrap), 가장 큰 mip에서 읽는다. 텍스처 변환(`scale`, `rotation`, `offset`, `useWorldUnitTiling`, `useWorldPosition`)은 `PA/Private/LandscapeTexturePatch.cpp`의 식을 그대로 쓴다.
- 감쇠: 폭 m = `falloff` / min(scale.X, scale.Y)를 짧은 변의 반으로 자르고, 자른 비율을 alpha에 곱한다. t를 가장자리 안쪽의 거리 비율로 두면 alpha = cos²(t · π / 2)다. 원은 짧은 변의 반을 반지름으로 쓴다(`PS/LandscapeTexturePatchPS.usf`의 `GetFalloffAlpha`).
- 높이: 저장 값 v에서 h = k · (v − z₀) + b. k = 128 · `worldSpaceScale` / 지형 scale.Z(NativePackedHeight는 1), `applyComponentZScale`면 컴포넌트 scale.Z를 곱한다. b는 `zeroHeightMeaning`을 따른다: PatchZ는 패치 원점의 높이, TerrainZ는 0, WorldZero는 world z 0의 높이(모두 지형 로컬 상대값). 결과는 32768 + h다.
- alpha = 감쇠 · alpha 소스의 값. 마커는 섞기 방식이다.
- weight 하나(`TerrainWeightPatch`): 칠 layer 이름, 구멍 여부, 소스와 channel, 텍스처 변환, 선택으로 자기 alpha와 섞기 방식. 같은 칠 layer가 둘이면 앞의 것을 쓴다.
- 소스 종류는 None, Internal(15.9절), TextureAsset이다.

### 15.6 병합

- **높이.** `TerrainPatchLayer`는 병합 입력에서 닿는 패치 수만큼의 layer가 된다. 하나마다 `FillHeights`의 평면, AlphaBlend, 높이 alpha는 그 edit layer의 값이다. layer마다 양자화하므로 UE가 패치마다 따로 섞는 것과 같다.
- **음수 높이 alpha**는 그대로 병합 식에 넣는다. UE는 패치 높이 자체에도 layer alpha를 곱한다. 원 패치는 world 높이에 곱해서 지형이 world 0에서 떨어져 있으면 alpha 0.5에서 엉뚱한 높이로 간다. Rocks는 두 패치 모두 alpha로 앞 값과 섞기만 한다: 0.5면 패치 높이와 앞 높이의 가운데다.
- **weight.** 패치 하나가 weight 병합의 layer 하나다. 패치가 바꾸지 않는 칠 layer의 평면은 새 상태 **제외**(`TerrainWeightBlendMode::Excluded`)다: 앞 값을 그대로 두고, Premultiplied 묶음의 합 S와 S′에도 들지 않는다(UE는 renderer가 켠 target layer만으로 묶음을 만든다). weight를 하나도 바꾸지 않는 패치는 넣지 않는다.
- **칠 layer 목록.** component의 칠 layer는 저장한 항목의 합집합에 닿는 패치가 칠하는 layer를 더한 것이다. 이름은 지형의 칠 layer 목록에서 찾는다. 지형에 없는 이름은 칠하지 않고 검사가 알린다.
- **법선 경계.** 법선은 이웃 줄을 읽으므로 패치가 바꾼 component의 이웃 여덟도 지금의 병합 규칙대로 다시 계산한다.
- **합성 읽기.** `ReadCombinedHeights`는 고른 layer보다 아래의 패치 layer를 같은 `TerrainPatchSet`으로 넣는다. 그래서 도로 패치 위에서 Smooth를 쓰면 도로를 읽는다.

### 15.7 다시 병합하기(TND37)

component마다 **적용한 패치 행**을 저장한다: `TerrainAppliedPatch {key, level, state}`. `key`는 패치 키, `level`은 패치가 든 레벨 에셋, `state`는 그 패치의 굳힌 값(변환, 크기, 섞기, 텍스처 내용 해시, layer GUID)의 `ContentHash`다. 행의 차례는 섞은 차례다. 병합이 끝날 때 쓴다.

- **판정.** `TerrainEditorPatchWatch::Check()`가 지금의 `TerrainPatchSet`에서 component마다 있어야 할 행을 만들고 저장된 행과 견준다. 다르면 그 component의 병합을 예약한다. 높이만 바꾸는 패치의 차이는 높이만, weight가 든 차이는 둘 다 예약한다.
- 옮기기, 값 바꾸기, 끄기, 지우기, undo, 지형 옮기기, 텍스처 다시 가져오기, 레벨 다시 열기가 모두 이 판정 하나로 처리된다. UE는 바뀔 때마다 지형 전체를 다시 병합한다.
- **비용.** `PatchSerial()`, 지형 색인의 번호, 지형의 위치, 텍스처 값의 번호가 앞과 같으면 바로 돌아온다. 다르면 바뀐 지형의 행만 견준다.
- **끄는 동안**(gizmo): 놓을 때 한 번 병합한다. `updateEditLayersDuringInteractiveChanges`가 켜졌으면 끄는 동안에도 한다. 5.4절의 다른 값과 같은 규칙이고, UE는 프레임마다 한다.
- **로드되지 않은 레벨의 패치.** 행의 `level`이 World에 없으면 그 행의 빠짐은 차이로 보지 않는다. 다른 까닭으로 그 component를 병합하면 패치 없이 병합되고, 패치 이름을 든 Warning을 한 번 남긴다. 레벨이 다시 올라오면 행이 달라 다시 병합한다.
- **시점.** 병합 처리기가 병합보다 먼저 부른다(5.4절의 처리 지점: 도구 적용, Transaction을 닫기 전, undo 뒤, 저장 전, 프레임). 저장 전에는 앞서 실패한 것도 다시 한다.
- **텍스처를 읽지 못함.** 그 지형의 병합은 실패하고 예약이 남는다. 저장하면 남은 병합이 적히고(5.4절) 쿠킹이 거절한다. 같은 실패는 한 번만 알린다.

**처음 붙이기.** 에디터가 컴포넌트를 만들면 그 Transaction이 닫히기 전에(`TransactionClosingListener`) `isPlaced`가 거짓인 패치를 15.1절 2의 차례로 붙이고 우선순위와 처음 크기를 정한 뒤 `isPlaced`를 참으로 쓴다.

- "Patches" layer를 만들면 같은 Transaction에 기록된다. undo 한 번이 패치, 붙이기, layer를 모두 되돌린다. layer 수가 상한이면 붙이지 않고 까닭을 알린다.
- 지형이 둘 이상이면 패치 원점이 놓인 지형을 먼저 고르고, 없으면 색인 순서의 첫 지형이다. UE는 순서가 정해지지 않은 첫 지형이다.
- 붙일 지형이 없어도 `isPlaced`는 참이 된다. 나중에 지형을 만들었을 때 저절로 붙지 않는다(UE와 같다). 15.8절의 고치기가 붙인다.
- 복사와 붙여넣기는 `isPlaced`가 참인 채로 온다. 복사한 Transaction이 닫힐 때 새 패치의 우선순위만 `priorityInitialization`대로 정한다. 새 패치인지는 앞 확인에 없던 키인지로 안다.
- Transaction 밖에서 만든 패치(명령줄, 스크립트)는 저절로 붙지 않는다. `TerrainPatchBinding::Bind`를 부른다.

### 15.8 검사와 고치기

`TerrainPatchBinding`(`TerrainTools`)이 붙이기와 검사를 한다. 명령줄도 쓴다.

| 문제 | 고치기 |
| --- | --- |
| 켜져 있는데 지형이나 edit layer가 없다 | 처음 붙이기와 같은 차례로 붙인다 |
| GUID의 layer가 다른 지형에 있다 | 그 지형으로 바꾼다 |
| GUID의 layer가 패치 layer가 아니거나 없다 | 지형의 첫 패치 layer. 없으면 만든다 |
| 지형에 없는 칠 layer 이름 | 고치지 않는다. 알리기만 한다 |

- 콘솔 명령 `terrain.fix_patch_bindings`가 World의 모든 패치를 Transaction 하나로 고치고 고친 수를 로그에 남긴다. 지형 모드의 알림 자리에 문제 수와 "Fix Patch Bindings" 단추를 둔다.
- 레벨을 열 때와 저장할 때 문제가 있으면 Warning을 패치마다 한 번 남긴다.

### 15.9 텍스처 패치의 내부 데이터(TN15c)

소스가 Internal이면 값을 컴포넌트가 갖는다. 레벨 패키지의 부가 데이터로 저장한다(`WriteNativeEditData`, 2.3절과 같은 길): 높이 `uint16`, 선택 alpha `uint8`, weight 패치마다 `uint8`과 선택 alpha.

- **Reinitialize Height**: 사각형의 현재 병합 높이를 텍스처에 담는다. 부호화는 NativePackedHeight, alpha 소스는 None, 섞기는 AlphaBlend가 된다. 저장 값에서 `zeroHeightMeaning`의 b를 빼므로 결과 지형이 그대로다. 자기와 자기보다 뒤의 패치는 빼고 읽는다. 소스가 None이면 Internal로 바꾸고, TextureAsset이면 거절한다.
- **Reinitialize Weights**: 지형의 칠 layer마다 weight 패치를 내부 데이터로 만든다.
- **해상도**: `baseResolutionOffTerrain`이 참이면 ceil(coverage · scale / 지형 칸 크기 · `resolutionMultiplier`) + 1, 아니면 `initSizeX`, `initSizeY`다. 상한은 한 변 4096이고 넘으면 자르고 알린다.
- **Snap To Terrain**: yaw를 지형의 가장 가까운 90°로, 크기를 칸 수의 정수로(홀수 번 돌면 X와 Y를 바꿔), 가운데를 정점이나 칸 가운데로 맞춘다.
- 해상도를 바꾸면 bilinear로 다시 샘플링한다. 내용을 바꾸는 조작은 `StructuralStep` 하나로 기록한다(앞뒤 값을 맞바꾼다).

### 15.10 들이지 않는 것

| UE | 까닭 |
| --- | --- |
| texture-backed render target 소스 | Rocks에 render target 에셋이 없다. 생기면 소스 종류를 더한다 |
| `RequestLandscapeUpdate`(Blueprint) | 값이 바뀌면 판정이 스스로 안다 |
| 옛 `ALandscapePatchManager`와 옮기기 명령 | UE의 옛 저장 형식이다 |

### 15.11 화면

- **넣기.** 컴포넌트 더하기 메뉴의 Terrain 묶음에 "Terrain Circle Height Patch"와 "Terrain Texture Patch"가 나온다.
- **Inspector.** `terrain`은 Actor 고르기 행, `editLayer`는 그 지형의 패치 layer 이름 목록이다("None"과, 찾지 못한 GUID면 "Layer not found"). 텍스처 패치의 조작 단추(Reinitialize Height, Reinitialize Weights, Snap To Terrain)는 UE의 묶음 이름과 자리를 따른다. 값이 쓰이지 않는 필드는 UE와 같은 조건으로 끈다.
- **선택 표시.** 고른 텍스처 패치가 켜져 있으면 사각형을 빨간 선으로 그린다(두께 3, 지형 앞에). 원 패치는 UE에 표시가 없다.
- **edit layer 목록.** 패치 layer의 줄에는 도구로 고칠 수 없는 layer의 표시가 나온다(spline layer와 같다).

### 15.12 단계

| 단계 | 내용 | 시험 |
| --- | --- | --- |
| TN15a1 | `storesData`와 15.3절의 자리들, `TerrainPatchLayer`, 제외 상태 | 저장하지 않는 layer가 있는 지형의 모든 조작과 undo, 묶음 합 |
| TN15a2 | 기반 컴포넌트, 원 패치, 등록과 키, `TerrainPatchSet`, 병합과 합성 읽기 | 원의 식(UE 셰이더의 값), 이웃 component의 경계가 같음, 순서, 음수와 0.5 alpha |
| TN15a3 | 적용한 패치 행(편집 소스 형식 5), 판정, 처음 붙이기, 검사와 고치기 | 옮기기, undo, 다시 열기에 병합 없음, 지형 옮기기, 내려간 레벨, layer 만들기가 든 undo 한 번 |
| TN15b | 텍스처 패치(에셋 소스), weight 패치, 텍스처 값 소스 | 감쇠와 부호화의 식, 에셋 다시 가져오기, 읽지 못한 텍스처 |
| TN15c | 내부 데이터, Reinitialize, 해상도, Snap | 담은 뒤 지형이 그대로, 저장과 다시 열기, undo |
| TN15d | Inspector, 메뉴, 선택 표시, 알림과 단추 | 실제 UI 경로, 화면 직접 확인 |

TN15의 나머지(Polyte 지형, RVT, 스크립트 brush, 물리 머티리얼 출력, 위치 오프셋 충돌, render target)는 10장의 행 그대로이고 선행을 기다린다.
