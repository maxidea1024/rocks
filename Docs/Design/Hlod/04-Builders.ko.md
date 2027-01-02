# 4. 빌더

## 4.1 공통 모양

```cpp
// 셀 하나와 층 하나를 굽는다. 작업 스레드에서 불린다. World와 Object를 만지지 않는다.
class HlodBuilder {
public:
    virtual ~HlodBuilder() = default;
    virtual StringView Name() const noexcept = 0;
    virtual uint32 Version() const noexcept = 0;             // 결과가 달라지는 변경마다 올린다
    // 층에서 이 빌더가 읽는 설정이다. Build는 층 대신 이것을 받고, key에는 모든 칸이 든다.
    virtual Result<void> ReadSettings(const HlodLayerAsset& layer, TypeRegistry& types,
                                      Allocator& allocator, InstancedStruct<>& out) const noexcept = 0;
    virtual Result<void> Build(Allocator& allocator, const HlodBuildInput& input,
                               HlodBuildOutput& out) const noexcept = 0;
};
```

- `HlodBuildInput`의 칸은 3.5절 표의 행과 같다: 소스 목록(`HlodSource`), 그 빌더의 설정, 가시 거리, 소스 상자(1.2절), 에셋을 여는 함수 `OpenAsset`, `Uses`로 청한 묶음. 빌더는 이 밖의 것(프로젝트 설정, 프로필, World)을 읽지 않는다.
- key는 공통 코드가 이 struct에서 만든다. 빌더는 key를 적지 않는다. 자기 빌더를 둔 종류만 아는 값(지형의 높이)은 그 모듈이 정의한 리플렉션 struct 하나에 담아 `HlodSource::custom`에 단다. 공통 코드는 모양을 몰라도 리플렉션으로 모든 칸을 적는다. 그래서 칸을 더하고 key에 넣는 것을 잊을 수 없다.
- `HlodBuildOutput`은 메시·텍스처·머티리얼 인스턴스의 원본 자료와, 만들 Component의 목록이다. 에셋으로 쓰고 `HlodActor`를 만드는 것은 게시(3.6절)가 게임 스레드에서 한다.
- 빌더는 층 에셋을 보지 않는다. `ReadSettings`에서 고른 리플렉션 struct 하나(`InstancedStruct`)만 `Build`에 간다. 공통 코드가 그 struct의 Record(`SaveStructRecord`)를 key에 적는다. 층의 다른 종류의 설정을 고쳐도 key가 그대로고, 읽는 값을 key에서 빠뜨릴 수 없다.
- 메시에서 나온 값(지역 상자, LOD마다의 화면 크기)은 `HlodMeshFacts` 표로 간다. 굽기가 게임 스레드에서 채우고 내용 해시를 함께 적는다. 그래서 인스턴스 빌더는 에셋을 열지 않는다. 화면 크기는 빌더가 `UsesLodScreenSizes`로 쓴다고 답한 대신을 실제로 구울 때만 채운다. 인스턴스 빌더는 `lod`가 `ByDistance`일 때만 쓴다. 값은 쿠킹과 같은 함수로 구한다(`BuildStaticMeshScreenSizes`).
- 쓸 입력의 묶음을 말하는 `Uses`와 에셋을 여는 `OpenAsset`은 그것을 처음 쓰는 합치기 빌더(HL5)와 함께 더한다. 그 전의 입력에는 청할 묶음도 열 에셋도 없다.
- `HlodBuilderTable`에 이름으로 등록한다. 플러그인이 꺼지면 함께 빠지고, 그 이름을 쓰는 층은 `HlodBuilderMissing`으로 실패한다.

**소스 변환.** Component를 `HlodSource`로 바꾸는 함수를 `HlodSourceTable`에 Component 종류마다 등록한다. 가장 가까운 기반 종류의 것을 쓴다. 변환은 다음을 정한다: 메시와 쓰는 LOD의 기하, 정점을 옮기는 변형(스플라인 메시의 휨), 인스턴스 변환 목록(행렬이다. 비틀린 부모 아래의 물체는 shear가 있어 `Transform`에 담기지 않는다), 머티리얼, 그리는 설정. 등록이 없는 종류는 소스가 아니고 보고에 수로 남는다. 변환은 그 Component를 인스턴스로 그릴 수 있는지도 답한다(shear가 없는 정적 메시와 그 인스턴스만 그렇다).

- 변환은 `HlodSourceConverter`를 구현한 객체다. 맡은 클래스(`ComponentType`), 자기 빌더의 이름(`Builder`, 대개 비어 있음), `Convert`를 답한다. 표는 클래스마다 하나만 받고, 등록하지 않은 클래스를 물으면 "변환 없음"이 아니라 오류다.
- 숨김, Movable, `includeInHlod`처럼 모든 종류에 같은 조건(2.3.2절)은 부르기 전에 굽기가 본다. 변환은 그릴 것이 없을 때(메시가 비었거나 인스턴스가 없음)만 거짓을 답한다.
- 굽기는 레벨 하나의 소스를 모으기 전후로 변환마다 `Begin`과 `End`를 부른다. 메시 에셋의 슬롯과 크기처럼 여러 Component가 함께 쓰는 자료를 그 사이에만 둔다. 메시가 같은 바위 만 개가 있어도 에셋은 한 번만 연다.
- 정적 메시의 파생 클래스는 기반 클래스의 설정으로 옮긴다. 파생 클래스가 더한 값은 대신에 남지 않는다. 스플라인 메시는 자기 클래스의 설정을 남긴다.
- 크기가 0이거나 비유한 인스턴스는 그려지지 않으므로 뺀다. 뒤 인스턴스의 번호가 당겨져 `PerInstanceRandom`이 달라질 수 있다.

- 머티리얼은 에셋이다. override, 메시 슬롯 순으로 고르고, key와 결과에는 슬롯마다 고른 에셋을 적는다. 머티리얼을 굽는 빌더에는 그 에셋의 Polyte 대체를 준다. 단, [Polyte 12.2절](../Polyte/12-MaterialOverride.ko.md)의 판정으로 대체를 쓰는 Component일 때만이고, CVar는 기본값으로 본다. 가까이에서 보이는 것이 대체이기 때문이다(UE `GetMaterial`도 그렇다). 그대로 쓰는 빌더에는 원래 에셋을 준다. 런타임이 대체를 고른다. **런타임 머티리얼**(`MeshComponent::CreateRuntimeMaterial`)은 대신에 나오지 않는다. 저장되지 않고, 렌더 장면이 없는 명령 프로세스에서는 만들어지지 않는다(`NotReady`). construction이 `CreateRuntimeMaterial(index, source)`로 머티리얼까지 바꾸는 때는 `source`가 override로 남아야 한다. 지금 코드는 장면을 먼저 보아 `source`를 버리므로, 대입을 앞으로 옮긴다(HL4. UE도 먼저 대입한다). 따로 만든 것을 `SetRuntimeMaterial`로 거는 슬롯은 걸기 전의 에셋으로 구워진다. 에디터의 Details가 이런 Component에 대신의 모습이 다를 수 있다고 알린다(7.9절). 물체마다 색을 바꾸려면 custom primitive data나 머티리얼 인스턴스 에셋을 쓴다.
- 그리기 거리와 인스턴스의 컬링 거리는 그리는 설정이라 인스턴스 빌더가 옮긴다. 메시 묶기처럼 정적 메시의 거리는 인스턴스의 거리로 바꿔 적고, 거리가 있는 인스턴스 Component는 혼자 한 묶음이 된다(Prefab 16.43.3절의 3, `MeshBatchRecord.cpp`). Component의 거리로 두면 묶음이 통째로 사라진다. 다른 빌더는 보지 않는다(UE와 같다). 가까이에서만 보이는 물체는 `includeInHlod`를 끈다.
- 주 화면에 보이지 않는 메시(`renderInMainPass`가 꺼졌거나 `visibleInSceneCaptureOnly`, `onlyOwnerSee`, `holdout`이 켜진 것)는 기하를 합치는 빌더(`Merge`, `Simplify`, `Wrap`)에서 뺀다(`HlodSourceSkipped`). 합치면 그 설정이 사라져 그림자만 내던 상자가 멀리서 보인다. 인스턴스 빌더는 설정을 옮기므로 그대로 둔다.

**Component가 고르는 빌더.** 종류마다 빌더 이름을 함께 등록할 수 있다(UE `GetCustomHLODBuilderClass`). 있으면 층의 종류와 무관하게 그 빌더가 그 Component를 굽는다. 지형이 쓴다(7.1절).

**땅 높이 조회.** 땅에 묻힌 면을 빼는 옵션(4.4.3절)은 지형의 높이와 구멍을 알아야 하는데 `HlodBuild`는 지형을 모른다. 지형 모듈이 `HlodGroundSource`를 등록한다. 상자 하나를 주면 그 안의 높이 격자와, 그 높이와 구멍을 정한 값의 해시를 준다. 해시는 key에 든다. 지형이 그 층에 들거나 HLOD에 포함되는지는 상관없다. 땅은 가리는 것일 뿐이다. 이 옵션들은 지형 단계(HL7)에서 함께 더하고 그 전에는 층에 칸이 없다.

**나누기.** 한 셀과 층의 소스는 다음 차례로 갈린다. UE와 같은 차례다(`ENG/Private/WorldPartition/HLOD/HLODBuilder.cpp:338-364`).

1. `hlodBatching`이 `Instances`고 인스턴스 빌더가 받는 것(인스턴스로 그리거나, 스플라인 메시처럼 그대로 옮기는 것 — 4.2절의 2) → 인스턴스 빌더. `MeshSections`고 삼각형이 있음 → 합치기 빌더(머티리얼을 굽지 않음).
2. 자기 빌더가 있는 Component → 그 빌더.
3. 나머지 → 층의 빌더.

1의 빌더는 층의 `instances`나 `merge` 설정을 쓴다. 합치기는 `bakeMaterials`만 거짓으로 본다. 층의 종류가 달라도 그 칸은 있다(2.1절).

결과 Component는 모두 같은 `HlodActor`에 든다. 1로 만든 Component에는 부른 `hlodBatching` 값을 그대로 적는다. 다음 단계가 그것을 소스로 삼을 때 같은 규칙이 다시 듣는다. 적지 않으면 단계 0에서 남긴 물이 단계 1에서 빠지고 등대가 감싸인다. 이 값은 Component의 것이라 content에도 든다.

## 4.2 인스턴스(`Instances`)

소스 메시를 그대로 쓰되 같은 것끼리 묶어 가장 낮은 LOD로 그린다. 텍스처도 머티리얼도 새로 만들지 않아 메모리가 가장 적게 늘고, 가까운 단계에 맞다.

1. `LevelMeshBatching`의 `GroupMeshes`로 묶는다. 그 코드는 지금 그 모듈의 Private에 있으므로 내놓는다(8.4절 요청 R4). 묶는 기준은 그리는 설정 전부와 `hlodBatching`이다. 먼저 HLOD에 뜻이 없는 설정을 기본값으로 바꿔 더 잘 묶이게 한다: Mobility, 충돌, navigation, overlap, 편집 전용 값(UE `FHLODISMComponentDescriptor`와 같다)과 그림자 캐시, 라이트맵 크기, LOD 강제(Rocks가 더한 것이다. 셋 다 HLOD에서는 3번이나 7.6절이 새로 정한다). 다음 둘은 옮기면 화면이 틀리므로 역시 기본값으로 바꾼다. UE는 옮긴다.
   - 숨어도 장면에 남는 설정(`castHiddenShadow`, `affectIndirectLightingWhileHidden`): 숨긴 대신이 그림자와 간접광을 계속 낸다(6.2절의 `Hidden`은 장면에 없어야 한다).
   - 가상 텍스처 설정 전부: 가상 텍스처에만 그리는 도로는 지형의 먼 모습이 가상 텍스처를 읽지 않아 사라진다. 비우면 메시로 그려진다.
2. 묶음마다 `HlodInstancedStaticMeshComponent` 하나를 만든다. 소스가 `StaticMeshComponent` 하나면 `StaticMeshComponent`다. 소스가 인스턴스 Component면 인스턴스가 하나여도 바꾸지 않는다. 정적 메시에는 인스턴스별 값과 씨앗을 둘 곳이 없다. 인스턴스별 값(custom data)은 옮긴다. 묶음의 소스가 인스턴스 Component 하나면 실제 난수 씨앗(`EffectiveRandomSeed`)을 적고 인스턴스의 차례를 지킨다. 그래야 `PerInstanceRandom`이 원래와 같다. 여럿을 합치거나 `filter`가 인스턴스를 빼면 달라질 수 있다. 합친 묶음의 씨앗은 묶음의 번호에서 정한다. 0으로 두면 실행할 때마다 달라진다. 인스턴스로 그릴 수 없는 소스(스플라인 메시, shear가 있는 것)는 묶지 않고 휨까지 그대로 가진 같은 종류의 Component 하나로 옮긴다. shear가 있으면 부모 `SceneComponent` 하나를 사이에 둔다. 행렬을 회전 · 크기 · 회전으로 나눠(SVD) 자식이 앞 회전을, 부모가 크기와 뒤 회전을 가진다. 소스가 인스턴스 Component이고 shear가 있는 인스턴스가 하나라도 있으면 인스턴스마다 Component 하나로 옮긴다. shear는 Component의 자리로만 나타낼 수 있기 때문이다. 이때 인스턴스의 번호가 모두 0이 되어 `PerInstanceRandom`은 원래와 달라진다. 빼면 원본이 내려간 뒤 그 물체가 없어진다. 1의 기본값으로 바꾸기와 아래 3, 4는 똑같이 듣는다.
3. 쓸 LOD를 강제한다. `instances.lod`가 `Lowest`면 마지막 LOD(`forcedLodModel`에 `StaticMeshMaxLods`를 적는다. 그릴 때 메시의 LOD 수로 잘리므로 메시의 LOD 수가 바뀌어도 맞다), `ByDistance`면 가시 거리에서 화면 크기로 고른 LOD다(묶음은 LOD 하나로 그리므로 가장 큰 인스턴스에 맞춘다). 기본은 `Lowest`(UE와 같다).
4. Polyte 메시는 LOD 강제 대신 클러스터 고르기에 맡긴다. `instances.allowPolyte`(기본 참)가 거짓이면 대체 메시(fallback)의 마지막 LOD로 그린다.

| 칸 | 기본 | 뜻 |
|---|---|---|
| `lod` | `Lowest` | 위 3 |
| `allowPolyte` | 참 | 위 4(UE `bDisallowNanite`의 반대) |
| `filter` | `None` | 작은 것을 뺀다: `None`, `MinExtent`, `MinArea`, `MinVolume` |
| `filterValue` | 0 | 인스턴스의 상자로 잰다. cm, cm², cm³ |

`filter`로 뺀 것은 다음 단계에도 없다. 다음 단계의 소스가 이 단계의 결과이기 때문이다(UE도 그렇다).

## 4.3 합치기(`Merge`)

소스의 삼각형을 한 메시로 모은다. draw가 줄고 삼각형 수는 그대로다.

1. 소스마다 LOD를 고른다: `ByDistance`(기본 — 가시 거리에서 그 LOD의 오차가 `pixelError` 화소를 넘지 않는 가장 낮은 것), `Specific`, `Lowest`.
2. world 변환을 적용하고 소스 상자의 중심을 메시 원점으로 삼는다. 메시의 위치는 float라 world 원점에서 멀면 떨린다. 음수 배율이면 삼각형 차례를 뒤집는다.
3. 같은 머티리얼(같은 에셋, 또는 부모와 값이 모두 같은 인스턴스)의 구간을 합친다. 결과는 Component 하나라 소스마다 다른 값을 갖지 못한다. 그리는 설정은 기본값이고(그림자는 층의 `castShadow`) overlay 머티리얼은 없다(줄이기와 감싸기도 같다). 머티리얼을 굽지 않으면 custom primitive data와 인스턴스별 값도 사라지고, 물체의 위치와 방향은 합친 메시의 것이 된다. 그 값으로 모습을 정하는 물체는 인스턴스 층이나 머티리얼을 굽는 층을 쓴다. WPO로 모양을 정하는 물체는 굽는 층에서도 틀리므로 `hlodBatching`을 `Instances`로 둔다(4.7절).
4. `bakeMaterials`면 4.5–4.6절로 머티리얼을 하나로 굽는다(masked가 섞이면 둘, 4.6.2절). 거짓(기본)이면 소스 머티리얼을 그대로 쓴다.
5. 삼각형이 메시 에셋의 한도를 넘거나 상자가 너무 넓어 위치 정밀도가 모자라면 메시를 나눈다. 나누는 기준은 소스 상자의 정해진 등분이라 결과가 결정적이다.

| 칸 | 기본 |
|---|---|
| `lodSelection`, `specificLod` | `ByDistance`, 0 |
| `pixelError` | 1 |
| `bakeMaterials` | 거짓 |
| `mergeEquivalentMaterials` | 참 |
| `cullUnderTerrain`(HL7) | 거짓 — 지형 아래에 완전히 묻힌 삼각형을 뺀다 |
| `polyte` | `Auto` — 소스 가운데 Polyte 메시가 있으면 켠다. `On`, `Off`. 켠 결과는 소스에 모양 보존(`shapePreservation`)을 켠 것이 있으면 `PreserveArea`다. 없으면 잎이 멀수록 성겨진다. 대체 메시의 목표는 4.5절의 목표 오차로 한다(`fallbackTarget`은 `RelativeError`, 값은 목표 오차를 Polyte의 기준 길이로 나눈 것). 기본값은 메시 크기에 비례해, 셀만 한 메시에서는 몇 화소씩 틀린다. 반투명 구간이 섞인 메시, Forward+, 광선은 대체 메시로 그린다 |

## 4.4 줄이기(`Simplify`)와 감싸기(`Wrap`)

### 4.4.1 줄이기

합친 메시를 `SimplifyMesh`로 줄인다. 구멍과 내부 면이 남지만 원래 모양에 충실하다.

1. 4.3절 1–2로 모은다. 완전히 가려진 내부 면은 `removeHidden`(기본 참)이면 뺀다(4.4.3절).
2. 위치가 `weldDistance` 안인 정점을 잇는다. 기본은 0이고 목표 오차의 1/4까지만 쓴다.
3. 목표 오차까지 `CrossSeams` 모드로 줄인다. `maxTriangles`(기본 0 — 없음)가 있고 그래도 넘으면 `IgnoreTopology`로 더 줄이고, 넘어선 오차를 보고에 적는다. masked 머티리얼의 삼각형과 나머지는 따로 줄인다(`maxTriangles`는 삼각형 수의 비로 나눈다). 한 삼각형에 둘이 섞이면 구멍을 남길지 정할 수 없기 때문이다(4.6.1절). 둘이 맞닿은 변은 아래의 셀 사이처럼 목표 오차 안에서 어긋난다.
4. 새 UV를 펴고(4.5절) 소스의 표면을 굽는다(4.6절).

이웃 셀의 벽과 이어지는 열린 변은 따로 줄이면 어긋난다. 어긋나는 거리는 양쪽의 목표 오차를 넘지 않으므로 가시 거리에서 두 화소까지다. 그것도 보이면 안 되는 모듈식 벽은 `lockBorders`(기본 거짓)를 켠다. 열린 변의 정점을 옮기지 않는다. 기본으로 켜지 않는 것은 열린 판이 많은 소스(울타리, 잎)가 거의 줄지 않기 때문이다. `maxTriangles` 때문에 쓰는 `IgnoreTopology`는 이 값을 보지 않으므로 둘을 함께 켜면 저장이 거부된다.

### 4.4.2 감싸기

소스를 닫힌 껍데기 하나로 바꾼다. 창문, 안쪽, 겹친 벽이 모두 사라져 가장 먼 단계에 맞다. UE Approximate Actors가 하는 일이다.

1. 소스 삼각형을 모은다. 얇은 판(`autoThicken`, 기본 참)은 두께가 `thickenRatio`(1.5) × voxel이 되게 부풀린다. `ignoreTinyParts`면 상자의 가장 긴 변이 `tinyPartRatio`(0.05) × 소스 상자의 가장 긴 변보다 작은 조각을 뺀다.
2. 정확도(`accuracy`)로 voxel 크기를 정한다. 기본은 자동이고 목표 오차(4.5절)와 같다. 축마다 `maxVoxels`(1024)를 넘으면 voxel을 키운다.
3. 빠른 winding number(삼각형 트리 + 먼 것은 근사)로 voxel 꼭짓점의 안팎을 정한다. 기준은 `windingThreshold`(0.5)다. 열린 메시와 겹친 메시도 안팎이 정해지는 것이 이 방법을 쓰는 까닭이다.
4. 틈 메우기: `fillGaps`(기본 참)면 `gapDistance`(10 cm, UE 기본과 같다)만큼 넓혔다가 다시 줄인다.
5. 바닥 막기(`baseCapping`): 땅에 놓인 열린 메시의 바닥을 막는다. 기본은 없음이다.
6. 경계를 삼각형으로 바꾼다(dual contouring. 모서리를 살린다). 
7. 가려진 면과 땅 아래(`clipUnderTerrain` — HL7)를 뺀다(4.4.3절).
8. 목표 오차까지 줄인다. `maxTriangles`(기본 0 — 없음)가 있으면 지킨다.
9. 정점을 소스의 가장 가까운 면으로 옮긴다. 옮기는 거리는 voxel 하나까지다.
10. 법선: `hardNormalAngle`(60도)보다 꺾인 모서리는 나눈다.
11. 새 UV를 펴고 소스의 표면을 굽는다.

### 4.4.3 보이지 않는 면

껍데기나 메시의 면마다 정해진 방향 묶음으로 광선을 쏴 하나라도 밖으로 나가면 보이는 면이다. 방향은 고정된 표라 결정적이다. `occludeFromBelow`(기본 참)면 아래쪽 방향은 밖으로 치지 않는다. 광선은 masked에서 잘린 점을 지나친다. 철망 안의 물체는 보이는 것이다.

가려진 것으로 판정하는 것은 자기 셀의 소스만이다. 다른 셀의 물체는 따로 오르내린다.

## 4.5 크기를 정하는 한 기준

먼 거리의 메시에서 삼각형 수와 텍스처 크기를 사람이 정하게 하면 대개 너무 크거나 작다. Rocks는 **가시 거리에서 몇 화소의 오차까지 받아들이는가** 하나로 정한다(HLD5).

기준 화면은 가로 1920 화소, 가로 시야각 90도다(UE `HLODBuilderMeshSimplify`가 쓰는 값). 화면 가운데에서 거리 d(cm)의 1 cm는

```
화소(d) = 1920 / (2 · d · tan 45°) = 960 / d
```

다. 그래서

- 목표 오차(cm) = `pixelError` / 화소(d). d = 25600이고 1 화소면 약 26.7 cm다.
- 텍스처 전체 texel 수 = Σ(면적) × 화소(d)² × `texelsPerPixel`² / 채움 비율. 정사각형이고 2의 거듭제곱으로 올리며 `minSize`(32)와 `maxSize`(2048) 사이다. `maxSize`를 넘으면 밀도를 낮추고 보고에 적는다.

스트리밍은 소스 셀의 내용 상자까지의 거리로 판정하므로 대신이 보일 때 셀 안의 모든 점은 d보다 멀다. 화면 가장자리에서는 같은 거리라도 깊이가 얕아 좌우 끝에서 1.41배, 16:9 화면의 모서리에서 1.52배로 보인다. 기준은 가운데로 잡고 이 차이는 받아들인다. 사용자가 직접 정하고 싶으면 `HlodMaterialSettings::sizing`을 `Fixed`(크기)나 `TexelDensity`(m당 texel)로 바꾼다. UE `ETextureSizingType`의 크기 하나, texel 밀도, 메시의 화면 크기와 그리기 거리는 이 셋에 대응한다. 속성마다 크기를 다르게 하는 두 방식(자동 치우침, 직접 지정)과 Simplygon 방식은 두지 않는다. 상수로 접힌 채널은 텍스처가 없어지므로 따로 줄일 것이 작다.

**UV 펴기.** 새 도구 `UnwrapMesh`(`MeshTools`)가 xatlas(MIT, 소스 하나)를 감싼다. chart 나누기와 배치가 쉬운 일이 아니고 UE도 이것을 쓴다(HLD6). 작업 스레드 없이 돌려 결과가 결정적이다. chart 사이는 `gutter`(4 texel)만큼 띄우고, 구운 뒤 빈 texel을 모두 가장 가까운 chart의 색으로 메운다. 4 texel이면 mip 2까지 이웃 chart가 섞이지 않는다. 다음 단계가 이어받는 거리는 대개 두 배(mip 1)라 넉넉하다. 가장 먼 단계는 더 작은 mip까지 쓰지만 그때는 chart 하나가 몇 화소다.

합치기에서 머티리얼을 굽는 때는 원래 UV가 겹치지 않는 메시면 그것을 배치만 하고(`LayoutLightmapUvs`), 아니면 펴기를 쓴다. `LayoutLightmapUvs`는 지금 `MeshTools`의 Private에 있다(8.4절 R8). 같은 메시와 같은 머티리얼의 인스턴스들은, 머티리얼이 인스턴스마다 달라지는 값을 읽지 않으면 atlas 자리를 함께 쓴다. 그런 값인지는 따로 늘어놓지 않고 평가기의 `BakeHlodProgram::CanShare`로 안다([Ignis 14.9.12절](../Ignis/14-Stages/14.9.12-MaterialEvaluationModule.ko.md)). 변환과 시점에 기대는 값, `PerInstance*`, world 공간 법선을 읽으면 나누지 않고, 읽는 번호의 custom primitive data가 두 인스턴스에서 다를 때도 나누지 않는다. 섞은 slab과 F90을 이은 slab은 늘 나누지 못한다. 그림은 맞고 atlas만 커지므로, 나누지 못한 인스턴스 수를 보고에 적는다.

## 4.6 머티리얼 굽기

### 4.6.1 방법

결과 텍스처의 texel마다 소스의 표면 점을 찾고, 그 점에서 소스 머티리얼을 CPU로 평가한다.

- texel마다 표본 넷을 2 × 2로 뽑아 평균을 낸다. 수는 바꿀 수 없다. 평가기가 이 넷의 차이로 소스 텍스처의 mip을 고르기 때문이다. 점마다 따로 평가하면 늘 가장 큰 mip을 읽어 먼 벽돌이 얼룩진다.
- 머티리얼의 번역과 상수 계산은 굽기의 준비 단계에서 끝낸다. Registry 소유 스레드의 일이기 때문이다. 작업 스레드는 텍스처 빌드와 평가만 한다.
- 합치기: texel이 소스 삼각형에 바로 대응한다.
- 줄이기·감싸기: 껍데기의 점에서 법선 양쪽으로 광선을 쏴 소스의 가장 가까운 면을 찾는다. 거리의 상한은 목표 오차의 4배이고, 그 안에 면이 없으면 이웃 texel로 메운다. 메운 비율이 10%를 넘으면 보고에 적는다. masked에서 잘린 점을 만나면, 줄인 masked 삼각형(카드, 철망)은 투명한 texel로 적는다. 모양이 그대로 남아 구멍도 있어야 한다. 줄인 나머지 삼각형과 감싸기는 지나쳐 계속 찾는다. 그러지 않으면 덩굴 카드가 붙은 벽에 잎 사이 모양의 구멍이 난다.

UE는 메시를 GPU로 찍거나(Approximate Actors) 머티리얼을 GPU로 그린다(MaterialBaking). Rocks는 CPU 평가기를 쓴다(HLD4): GPU 없는 명령 실행에서 돌고, 기계마다 같은 결과가 나와 key로 재사용할 수 있고, Ignis가 이미 쓰고 있다.

### 4.6.2 채널

`BakeMaterialUse`에 `Hlod`를 더한다. 얻는 값은 base color, normal, metallic, roughness, specular, emissive, opacity mask, ambient occlusion이다. 이 가운데 metallic, roughness, specular, AO는 평가기에 없어 더한다(R1). 라이트맵만을 위한 보정(Ignis의 `diffuseBoost`, `emissiveBoost`)은 적용하지 않는다. 입력은 표면 점의 UV들, 정점 색, 법선·접선, world 위치, 물체 변환, 인스턴스별 값, custom primitive data이고, 시간은 0, 카메라는 그 면을 법선 방향에서 가시 거리만큼 떨어져 본다.

결과는 텍스처 넷까지다. A의 opacity mask는 소스의 mask 값이 아니라, 표본마다 소스의 잘림 기준(`opacityMaskClipValue`)으로 자른 결과(0이나 1)의 평균이다. 기준은 머티리얼마다 다르고 결과 머티리얼은 하나이기 때문이다. 결과 머티리얼과 아래의 덮는 비율은 0.5를 기준으로 한다. Unlit인 점은 base color와 specular를 0으로 적는다. 화면에 쓰지 않던 값이다.

| 텍스처 | 채널 | 형식 |
|---|---|---|
| `BaseColor` | RGB base color, A opacity mask | sRGB |
| `Normal` | 껍데기의 접선 공간 법선 | 법선 압축 |
| `Surface` | R AO, G roughness, B metallic, A specular | 선형 |
| `Emissive` | RGB. 모든 texel이 0이면 만들지 않는다 | 선형 HDR |

한 채널이 모두 같은 값이면 텍스처 대신 머티리얼 인스턴스의 상수로 넣는다. 텍스처의 그룹은 `HierarchicalLOD`, 가상 텍스처로 바꾸지 않고, mip을 만든다. opacity mask가 있으면 mip마다 덮는 비율을 지킨다(`doScaleMipsForAlphaCoverage`). 그러지 않으면 잎이 멀수록 사라진다.

머티리얼은 엔진의 `/Engine/Hlod/M_HlodSurface`(Opaque)의 인스턴스다. 합치기와 줄이기에서 masked 소스의 삼각형은 따로 한 구간이 되어 `M_HlodSurfaceMasked`의 인스턴스를 쓴다. 텍스처는 함께 쓴다. 한 구간으로 모으면 다음 단계의 줄이기가 벽까지 masked로 본다. 층의 `material.overrideMaterial`은 두 인스턴스의 부모를 바꾼다. 같은 이름의 파라미터가 있어야 한다. 블렌드 모드(Masked 또는 Opaque), 잘림 기준, two-sided, Polyte 대체(없음)는 부모가 무엇이든 인스턴스가 덮어쓴다. 셰이딩 모델은 `DefaultLit`이다. 다른 셰이딩 모델(나뭇잎, 피부 등)은 그 색과 거칠기만 남는다.

two-sided는 소스에 하나라도 있으면 켠다. 감싸기의 결과는 닫혀 있으므로 켜지 않는다.

### 4.6.3 평가할 수 없는 머티리얼

평가기가 못 읽는 것(Custom HLSL, 장면 텍스처·깊이, 거리장, 런타임 가상 텍스처)은 다음 차례로 푼다. 굽기용 번역은 런타임 가상 텍스처를 끄므로 읽는 노드가 상수를 내고 진단 `VirtualTextureUnavailable`을 Info로만 남긴다. HLOD는 이 진단을 못 읽는 것으로 다룬다. 정점을 옮기는 데만 쓴 노드도 여기에 든다. 번역한 뒤에는 어디에 쓰였는지 알 수 없기 때문이다.

1. 머티리얼 안에 `Material.ProxyBakePassSwitch`가 있으면 HLOD 굽기는 그 `MaterialProxy` 쪽 입력을 평가한다. 지원하지 않는 노드가 그쪽에 없으면 된다.
2. 층의 `material.replacements`(머티리얼 → 대신 쓸 머티리얼)에 있으면 그것을 평가한다.
3. 둘 다 없으면 `HlodMaterialUnsupported`로 그 셀이 실패한다. 진단은 머티리얼과 노드 이름, 위의 두 방법을 알린다.

평균색 같은 것으로 조용히 바꾸지 않는다.

**반투명.** 반투명 소스는 머티리얼을 굽는 빌더에서 뺀다(`HlodSourceSkipped`). 유리를 불투명으로 칠하면 더 나쁘다. 물처럼 넓은 반투명 면은 `hlodBatching`을 `Instances`로 두면 모든 단계에 그대로 남는다(4.1절). 층이 `Instances`라 저절로 남은 반투명 면은 그 단계까지만 남고, 그 위의 굽는 단계에서 빠진다.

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

UE 기본은 normal만 켠다. Rocks는 셋 다 켠다. 같은 값이면 상수로 접히므로 켜서 드는 비용이 작다.

## 4.7 결과 메시의 설정

- LOD는 하나다. 더 먼 모습은 다음 단계가 맡는다. Polyte면 클러스터가 맡는다.
- WPO는 끈다. 물체의 위치가 합친 메시의 것이 되어 모양이 틀린다. 인스턴스 빌더는 소스의 값을 그대로 옮긴다(UE와 같다). 카메라를 향해 도는 카드처럼 WPO가 모양을 정하는 메시가 있다.
- 충돌 없음, 거리장 없음(UE는 Merge와 Simplify가 없고 Approximate는 있다. Rocks는 첫 판에서 모두 없다), 라이트맵 UV 없음, 광선 추적 자료는 만든다.
- 가까이에서 볼 일이 없으므로 메시 에셋의 편집 원본은 결과 기하 그대로이고 다시 임포트할 수 없다.
