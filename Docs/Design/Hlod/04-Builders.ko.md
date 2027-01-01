# 4. 빌더

## 4.1 공통 모양

```cpp
// 셀 하나와 층 하나를 굽는다. 작업 스레드에서 불린다. World와 Object를 만지지 않는다.
class HlodBuilder {
public:
    virtual ~HlodBuilder() = default;
    virtual StringView Name() const noexcept = 0;
    virtual uint32 Version() const noexcept = 0;             // 결과가 달라지는 변경마다 올린다
    virtual Result<void> WriteKey(const HlodBuildInput& input, HlodKeyWriter& key) const noexcept = 0;
    virtual Result<void> Build(const HlodBuildInput& input, HlodBuildOutput& out) noexcept = 0;
};
```

- `HlodBuildInput`은 소스 목록(`HlodSource`), 층의 설정, 가시 거리, 셀 상자, 에셋을 읽는 함수다.
- `HlodBuildOutput`은 메시·텍스처·머티리얼 인스턴스의 원본 자료와, 만들 Component의 목록이다. 에셋으로 쓰고 `HlodActor`를 만드는 것은 게시(3.6절)가 게임 스레드에서 한다.
- `HlodBuilderTable`에 이름으로 등록한다. 플러그인이 꺼지면 함께 빠지고, 그 이름을 쓰는 층은 `HlodBuilderMissing`으로 실패한다.

**소스 변환.** Component를 `HlodSource`로 바꾸는 함수를 `HlodSourceTable`에 Component 종류마다 등록한다. 가장 가까운 기반 종류의 것을 쓴다. 변환은 다음을 정한다: 메시와 쓰는 LOD의 기하, 정점을 옮기는 변형(스플라인 메시의 휨), 인스턴스 변환 목록, 머티리얼, 그리는 설정. 등록이 없는 종류는 소스가 아니고 보고에 수로 남는다.

**Component가 고르는 빌더.** 종류마다 빌더 이름을 함께 등록할 수 있다(UE `GetCustomHLODBuilderClass`). 있으면 층의 종류와 무관하게 그 빌더가 그 Component를 굽는다. 지형이 쓴다(7.1절).

**나누기.** 한 셀과 층의 소스는 다음 차례로 갈린다.

1. 자기 빌더가 있는 Component → 그 빌더.
2. `hlodBatching`이 `Instances` → 인스턴스 빌더, `MeshSections` → 합치기 빌더(머티리얼을 굽지 않음).
3. 나머지 → 층의 빌더.

결과 Component는 모두 같은 `HlodActor`에 든다.

## 4.2 인스턴스(`Instances`)

소스 메시를 그대로 쓰되 같은 것끼리 묶어 가장 낮은 LOD로 그린다. 텍스처도 머티리얼도 새로 만들지 않아 메모리가 가장 적게 늘고, 가까운 단계에 맞다.

1. `LevelMeshBatching`의 `GroupMeshes`로 묶는다. 그 코드는 지금 그 모듈의 Private에 있으므로 내놓는다(8.4절 요청 R4). 묶는 기준은 그리는 설정 전부다. 먼저 HLOD에 뜻이 없는 설정(충돌, navigation, overlap, 그림자 캐시, LOD 강제, 라이트맵 크기, 편집 전용 값)을 기본값으로 바꿔 더 잘 묶이게 한다. UE `FHLODISMComponentDescriptor`가 하는 일이다.
2. 묶음마다 `HlodInstancedStaticMeshComponent` 하나를 만든다. 인스턴스가 하나면 `StaticMeshComponent`다. 인스턴스별 값(custom data)은 옮긴다.
3. 쓸 LOD를 강제한다. `instances.lod`가 `Lowest`면 마지막 LOD, `ByDistance`면 가시 거리에서 화면 크기로 고른 LOD다. 기본은 `Lowest`(UE와 같다).
4. Polyte 메시는 LOD 강제 대신 클러스터 고르기에 맡긴다. `instances.allowPolyte`(기본 참)가 거짓이면 대체 메시(fallback)의 마지막 LOD로 그린다.

| 칸 | 기본 | 뜻 |
|---|---|---|
| `lod` | `Lowest` | 위 3 |
| `allowPolyte` | 참 | 위 4(UE `bDisallowNanite`의 반대) |
| `filter` | `None` | 작은 것을 뺀다: `None`, `MinExtent`, `MinArea`, `MinVolume` |
| `filterValue` | 0 | 인스턴스의 상자로 잰다. cm, cm², cm³ |

머티리얼에 WPO가 있으면 끈다. 먼 거리에서 흔들림은 보이지 않고 비용만 든다.

## 4.3 합치기(`Merge`)

소스의 삼각형을 한 메시로 모은다. draw가 줄고 삼각형 수는 그대로다.

1. 소스마다 LOD를 고른다: `ByDistance`(기본 — 가시 거리에서 그 LOD의 오차가 `pixelError` 화소를 넘지 않는 가장 낮은 것), `Specific`, `Lowest`.
2. world 변환을 적용하고 셀 중심을 메시 원점으로 삼는다. 음수 배율이면 삼각형 차례를 뒤집는다.
3. 같은 머티리얼(같은 에셋, 또는 부모와 값이 모두 같은 인스턴스)의 구간을 합친다.
4. `bakeMaterials`면 4.5–4.6절로 머티리얼을 하나로 굽는다. 거짓(기본)이면 소스 머티리얼을 그대로 쓴다.
5. 삼각형이 메시 에셋의 한도를 넘거나 상자가 너무 넓어 위치 정밀도가 모자라면 메시를 나눈다. 나누는 기준은 셀 상자의 정해진 등분이라 결과가 결정적이다.

| 칸 | 기본 |
|---|---|
| `lodSelection`, `specificLod` | `ByDistance`, 0 |
| `pixelError` | 1 |
| `bakeMaterials` | 거짓 |
| `mergeEquivalentMaterials` | 참 |
| `cullUnderTerrain` | 거짓 — 지형 아래에 완전히 묻힌 삼각형을 뺀다 |
| `polyte` | `Auto` — 소스 가운데 Polyte 메시가 있으면 켠다. `On`, `Off` |

## 4.4 줄이기(`Simplify`)와 감싸기(`Wrap`)

### 4.4.1 줄이기

합친 메시를 `SimplifyMesh`로 줄인다. 구멍과 내부 면이 남지만 원래 모양에 충실하다.

1. 4.3절 1–2로 모은다. 완전히 가려진 내부 면은 `removeHidden`(기본 참)이면 뺀다(4.4.3절).
2. 위치가 `weldDistance` 안인 정점을 잇는다. 기본은 0이고 목표 오차의 1/4까지만 쓴다.
3. 목표 오차까지 `CrossSeams` 모드로 줄이고, 그래도 `maxTriangles`를 넘으면 `IgnoreTopology`로 더 줄인다.
4. 새 UV를 펴고(4.5절) 소스의 표면을 굽는다(4.6절).

### 4.4.2 감싸기

소스를 닫힌 껍데기 하나로 바꾼다. 창문, 안쪽, 겹친 벽이 모두 사라져 가장 먼 단계에 맞다. UE Approximate Actors가 하는 일이다.

1. 소스 삼각형을 모은다. 얇은 판(`autoThicken`, 기본 참)은 두께가 `thickenRatio`(1.5) × voxel이 되게 부풀린다. `ignoreTinyParts`면 상자가 셀 상자의 `tinyPartRatio`(0.05) × 정확도보다 작은 조각을 뺀다.
2. 정확도(`accuracy`)로 voxel 크기를 정한다. 기본은 자동이고 목표 오차(4.5절)와 같다. 축마다 `maxVoxels`(1024)를 넘으면 voxel을 키운다.
3. 빠른 winding number(삼각형 트리 + 먼 것은 근사)로 voxel 꼭짓점의 안팎을 정한다. 기준은 `windingThreshold`(0.5)다. 열린 메시와 겹친 메시도 안팎이 정해지는 것이 이 방법을 쓰는 까닭이다.
4. 틈 메우기: `fillGaps`(기본 참)면 `gapDistance`만큼 넓혔다가 다시 줄인다.
5. 바닥 막기(`baseCapping`): 땅에 놓인 열린 메시의 바닥을 막는다. 기본은 없음이다.
6. 경계를 삼각형으로 바꾼다(dual contouring. 모서리를 살린다). 
7. 가려진 면과 땅 아래(`clipUnderTerrain`)를 뺀다(4.4.3절).
8. 목표 오차까지 줄인다. `maxTriangles`(기본 0 — 자동)가 있으면 지킨다.
9. 정점을 소스의 가장 가까운 면으로 옮긴다. 옮기는 거리는 voxel 하나까지다.
10. 법선: `hardNormalAngle`(60도)보다 꺾인 모서리는 나눈다.
11. 새 UV를 펴고 소스의 표면을 굽는다.

### 4.4.3 보이지 않는 면

껍데기나 메시의 면마다 정해진 방향 묶음으로 광선을 쏴 하나라도 밖으로 나가면 보이는 면이다. 방향은 고정된 표라 결정적이다. `occludeFromBelow`(기본 참)면 아래쪽 방향은 밖으로 치지 않는다.

가려진 것으로 판정하는 것은 자기 셀의 소스만이다. 다른 셀의 물체는 따로 오르내린다.

## 4.5 크기를 정하는 한 기준

먼 거리의 메시에서 삼각형 수와 텍스처 크기를 사람이 정하게 하면 대개 너무 크거나 작다. Rocks는 **가시 거리에서 몇 화소의 오차까지 받아들이는가** 하나로 정한다(HLD5).

기준 화면은 가로 1920 화소, 가로 시야각 90도다(UE `HLODBuilderMeshSimplify`가 쓰는 값). 거리 d(cm)에서 1 cm는

```
화소(d) = 1920 / (2 · d · tan 45°) = 960 / d
```

다. 그래서

- 목표 오차(cm) = `pixelError` / 화소(d). d = 25600이고 1 화소면 약 26.7 cm다.
- 텍스처 전체 texel 수 = Σ(면적) × 화소(d)² × `texelsPerPixel`² / 채움 비율. 정사각형이고 2의 거듭제곱으로 올리며 `minSize`(32)와 `maxSize`(2048) 사이다. `maxSize`를 넘으면 밀도를 낮추고 보고에 적는다.

거리 d는 셀 상자의 가장 가까운 점까지의 거리이므로 셀 안의 모든 점은 이보다 멀다. 사용자가 직접 정하고 싶으면 `HlodMaterialSettings::sizing`을 `Fixed`(크기)나 `TexelDensity`(m당 texel)로 바꾼다. UE의 나머지 방식(화면 비율, 메시 크기 따라가기)은 이 셋으로 바꿔 적을 수 있다.

**UV 펴기.** 새 도구 `UnwrapMesh`(`MeshTools`)가 xatlas(MIT, 소스 하나)를 감싼다. chart 나누기와 배치가 쉬운 일이 아니고 UE도 이것을 쓴다(HLD6). 작업 스레드 없이 돌려 결과가 결정적이다. chart 사이는 `gutter`(4 texel)만큼 띄우고, 구운 뒤 가장자리 색을 그만큼 밖으로 번지게 한다.

합치기에서 머티리얼을 굽는 때는 원래 UV가 겹치지 않는 메시면 그것을 배치만 하고(`LayoutLightmapUvs`), 아니면 펴기를 쓴다. 같은 메시와 같은 머티리얼의 인스턴스들은, 머티리얼이 world 위치·인스턴스별 값·물체 변환을 읽지 않으면 atlas 자리를 함께 쓴다. 읽는지는 Material IR로 안다.

## 4.6 머티리얼 굽기

### 4.6.1 방법

결과 텍스처의 texel마다 소스의 표면 점을 찾고, 그 점에서 소스 머티리얼을 CPU로 평가한다.

- 합치기: texel이 소스 삼각형에 바로 대응한다.
- 줄이기·감싸기: 껍데기의 점에서 법선 양쪽으로 광선을 쏴 소스의 가장 가까운 면을 찾는다. 거리의 상한은 목표 오차의 4배이고, 넘으면 이웃 texel로 메운다. 메운 비율이 10%를 넘으면 보고에 적는다. 투명한 점(masked에서 잘린 곳)은 지나쳐 계속 찾는다.

UE는 메시를 GPU로 찍거나(Approximate Actors) 머티리얼을 GPU로 그린다(MaterialBaking). Rocks는 CPU 평가기를 쓴다(HLD4): GPU 없는 명령 실행에서 돌고, 기계마다 같은 결과가 나와 key로 재사용할 수 있고, Ignis가 이미 쓰고 있다.

### 4.6.2 채널

`BakeMaterialUse`에 `Hlod`를 더한다. 얻는 값은 base color, normal, metallic, roughness, specular, emissive, opacity mask, ambient occlusion이다. 입력은 표면 점의 UV들, 정점 색, 법선·접선, world 위치, 물체 변환, 인스턴스별 값이고, 시간은 0, 카메라는 그 면을 법선 방향에서 가시 거리만큼 떨어져 본다.

결과는 텍스처 셋이다.

| 텍스처 | 채널 | 형식 |
|---|---|---|
| `BaseColor` | RGB base color, A opacity mask | sRGB |
| `Normal` | 껍데기의 접선 공간 법선 | 법선 압축 |
| `Surface` | R AO, G roughness, B metallic, A specular | 선형 |
| `Emissive` | RGB. 모든 texel이 0이면 만들지 않는다 | 선형 HDR |

한 채널이 모두 같은 값이면 텍스처 대신 머티리얼 인스턴스의 상수로 넣는다. 텍스처의 그룹은 `HierarchicalLOD`, 가상 텍스처로 바꾸지 않고, mip을 만든다.

머티리얼은 엔진의 `/Engine/Hlod/M_HlodSurface`(Opaque)와 `M_HlodSurfaceMasked`(소스에 masked가 있을 때)의 인스턴스다. 층의 `material.overrideMaterial`로 바꿀 수 있고, 그때 같은 이름의 파라미터가 있어야 한다. 셰이딩 모델은 `DefaultLit`이다. 다른 셰이딩 모델(나뭇잎, 피부 등)은 그 색과 거칠기만 남는다. UE도 같다.

two-sided는 소스에 하나라도 있으면 켠다. 감싸기의 결과는 닫혀 있으므로 켜지 않는다.

### 4.6.3 평가할 수 없는 머티리얼

평가기가 못 읽는 것(Custom HLSL, 장면 텍스처·깊이, 거리장, 가상 텍스처 읽기)은 다음 차례로 푼다.

1. 머티리얼 안에 `Material.ProxyBakePassSwitch`가 있으면 HLOD 굽기는 그 `ProxyBake` 쪽 입력을 평가한다. 지원하지 않는 노드가 그쪽에 없으면 된다.
2. 층의 `material.replacements`(머티리얼 → 대신 쓸 머티리얼)에 있으면 그것을 평가한다.
3. 둘 다 없으면 `HlodMaterialUnsupported`로 그 셀이 실패한다. 진단은 머티리얼과 노드 이름, 위의 두 방법을 알린다.

평균색 같은 것으로 조용히 바꾸지 않는다.

**반투명.** 반투명 소스는 머티리얼을 굽는 빌더에서 뺀다(`HlodSourceSkipped`). 유리를 불투명으로 칠하면 더 나쁘다. 물처럼 넓은 반투명 면은 `hlodBatching`을 `Instances`로 두면 그대로 남는다.

**Decal.** 소스가 아니다.

### 4.6.4 `HlodMaterialSettings`

| 칸 | 기본 |
|---|---|
| `sizing`, `texelsPerPixel` | `ByDistance`, 1 |
| `fixedSize`, `texelsPerMeter` | 1024, 5 |
| `minSize`, `maxSize` | 32, 2048 |
| `gutter` | 4 |
| `bakeNormal`, `bakeSurface`, `bakeEmissive` | 참, 참, 참. 끄면 상수를 쓴다 |
| `metallic`, `roughness`, `specular` | 0, 0.5, 0.5(끌 때의 상수) |
| `overrideMaterial` | 비어 있음 |
| `replacements` | 비어 있음 |
| `samples` | 4 — texel마다 표본 수(고정된 자리) |

UE 기본은 normal만 켠다. Rocks는 셋 다 켠다. 같은 값이면 상수로 접히므로 켜서 드는 비용이 작다.

## 4.7 결과 메시의 설정

- LOD는 하나다. 더 먼 모습은 다음 단계가 맡는다. Polyte면 클러스터가 맡는다.
- 충돌 없음, 거리장 없음(UE `bAllowDistanceField` 거짓), 라이트맵 UV 없음, 광선 추적 자료는 만든다.
- 가까이에서 볼 일이 없으므로 메시 에셋의 편집 원본은 결과 기하 그대로이고 다시 임포트할 수 없다.
