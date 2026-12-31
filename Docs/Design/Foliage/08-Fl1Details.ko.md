# 8. FL1 세부: 식생 타입, 저장, 표시, 쿠킹

[목차](README.ko.md)

상태: 초안. 교차 검증 전이다.

[2장](02-Placement.ko.md)의 2.1절과 2.2절을 구현할 수 있게 푼 것이다. 두 장이 다르면 이 장이 맞다.

## 8.1 이번에 만드는 것

| 단계 | 내용 |
|---|---|
| FL1a | `Foliage` 플러그인의 틀(`Foliage`, `FoliageTools`), 타깃 등록, `FoliageType`, `FoliageTypeStaticMesh`, 프로젝트 설정, 콘솔 변수 |
| FL1b | `FoliageCellActor`, `FoliageCellComponent`, 편집 자료와 그 저장 형식 |
| FL1c | `FoliageWorldSubsystem`이 자료를 인스턴스 컴포넌트로 보임, 밀도와 거리의 배율 |
| FL1d | 쿠킹, 게임에서 읽기, 스트리밍 셀의 크기 |

- `FoliageEditor` 모듈과 나머지 두 플러그인은 그 단계(FL3, FL7, FL13)에서 만든다. 빈 모듈을 먼저 두지 않는다.
- 새 에셋 메뉴와 썸네일은 FL3이다. 메뉴를 더하는 자리는 `AssetKindRegistry::RegisterCreation`이다.
- 액터 식생은 FL2, 스킨 메시 식생은 FL13이다.
- FL1에는 사람이 식생을 놓는 화면이 없다. 자료를 바꾸는 함수는 있고 시험이 부른다.

## 8.2 모듈

| 모듈 | 종류 | 공개 의존 | 하는 일 |
|---|---|---|---|
| `Foliage` | Runtime, 단계 `Default` | Core, ObjectRuntime, AssetRuntime, Mesh, Material, World, WorldIntegration | 타입, 액터, 컴포넌트, 표시, 쿠킹 결과 읽기 |
| `FoliageTools` | Developer, 단계 `Default`, `requiresEditorData` | Foliage, LevelAssetsEditor | 쿠커, 에셋의 크기 확장 |

- `Foliage` 모듈은 설정(`FoliageSettings`)과 콘솔 변수를 `RegisterSettings`에서, `FoliageWorldSubsystem`을 `Startup`에서 `WorldSubsystemCatalog`에 올린다(`TerrainModule.cpp`와 같다).
- `FoliageTools`는 `AssetTypeHookSetRegistry`와 `PluginCookProcessorRegistry`에 자기 것을 올린다.
- `EngineTests`, `EditorTests`, `Commandlet`, `RocksStrata`, `Sandbox`, `EngineModular` 타깃에 플러그인을 적는다. 두 모듈의 시험은 EngineTests가 모은다.
- 저장소의 `.rocksproject`가 식생 시험 레벨을 갖는 것은 FL3이다.

## 8.3 식생 타입

`FoliageType`(추상)에 공통 필드, `FoliageTypeStaticMesh`에 메시가 있다. 필드는 **쓰는 단계에 더한다**. 읽는 코드가 없는 필드를 먼저 두지 않는다.

| 필드 | 기본값 | 놓는 곳 |
|---|---|---|
| `mobility` | Static | 컴포넌트 |
| `cullDistance`(정수 구간, cm) | 0–0 | `SetCullDistances`. 끝이 0이면 자르지 않는다 |
| `castShadow`, `castDynamicShadow`, `castStaticShadow`, `castContactShadow`, `affectDynamicIndirectLighting` | 켬 | 컴포넌트 |
| `affectDistanceFieldLighting`, `castShadowAsTwoSided`, `receivesDecals`, `useAsOccluder` | 끔 | 컴포넌트 |
| `visibleInRayTracing`, `visibleInReflections`, `evaluateWorldPositionOffset` | 켬 | 컴포넌트. 마지막 값은 광선 추적의 WPO에도 쓴다(UE와 같다) |
| `worldPositionOffsetDisableDistance`, `polytePixelProgrammableDistance` | 0 | 컴포넌트 |
| `lightingChannels`, `renderCustomDepth`, `customDepthStencilWriteMask`, `customDepthStencilValue`, `translucencySortPriority` | 컴포넌트의 기본값 | 컴포넌트 |
| `virtualTextures`, `virtualTextureCullMips`, `virtualTextureMainPass` | 없음, 0, Exclusive | 컴포넌트 |
| `collisionProfileName` | "NoCollision" | 컴포넌트 |
| `physicalMaterialOverride` | 없음 | 컴포넌트 |
| `enableDensityScaling`, `enableCullDistanceScaling`, `enableDiscardOnLoad` | 끔 | 8.6절 |
| `mesh`, `overrideMaterials`(`FoliageTypeStaticMesh`) | 없음 | 컴포넌트 |

UE에 있으나 지금 넣지 않는 것:

| 필드 | 까닭 |
|---|---|
| 칠하기, 놓기, 다시 적용 | FL2에서 더한다 |
| 절차 배치 | FL5에서 더한다 |
| `includeInHlod` | HLOD(CR36)가 읽을 때 더한다 |
| 라이트맵 해상도와 종류 | 표시하는 액터를 저장하지 않으므로(8.5절) 굽기의 결과를 붙일 곳이 없다. 식생은 볼륨 라이트맵과 동적 조명을 받는다. 굽기에 식생을 넣는 것은 Ignis와 따로 정한다 |
| `ShadowCacheInvalidationBehavior` | 대응하는 컴포넌트 값이 없다. 가상 그림자 맵(FLD18과 같은 때)에서 정한다 |
| `BodyInstance`의 나머지 | 인스턴스의 몸은 움직이지 않으므로 질량, 감쇠, 잠금이 쓰이지 않는다. 채널마다의 반응은 프로젝트의 충돌 프로필로 만든다 |
| `CustomNavigableGeometry` | 내비게이션이 인스턴스 메시를 읽는 방법이 하나뿐이다. 충돌이 켜진 타입만 내비게이션에 들어간다 |

값이 범위를 벗어난 타입(`ValidateValues`)은 표시하지 않고 Error를 한 번 남긴다.

## 8.4 칸 액터와 편집 자료

**칸.** 언제나 격자로 나눈다. 스트리밍을 쓰지 않는 레벨도 같다. UE는 스트리밍을 쓰지 않으면 액터 하나에 모은다. Rocks가 나누는 까닭은 셋이다. 나중에 스트리밍을 켜도 바꿀 것이 없고, 자리를 칸 안의 `float`로 적어도 정밀하고, 지우기의 되돌리기가 칸 하나만 담는다.

- 칸 좌표는 `floor(x ÷ gridSize)`, `floor(y ÷ gridSize)`다. 높이로는 나누지 않는다.
- `FoliageCellActor`는 칸의 가운데(z = 0)에 놓인다. 필드는 `cell`(정수 둘)과 만들 때의 `gridSize`다. 옮길 수 없다.
- 같은 칸의 액터가 둘일 수 있다(복제, 레벨 합치기). 둘 다 표시한다. 칠하기는 `gridSize`가 설정과 같은 것 가운데 entityGuid가 작은 쪽에 더한다.

**컴포넌트.** 루트는 선언 subobject `FoliageCellComponent`(SceneComponent, Static)다. 자료는 모두 여기에 있다.

| 필드 | 저장 | 게임 |
|---|---|---|
| `types_`: `Array<SoftObjectRef<FoliageType>>` | 본문 | 실린다 |
| `bases_`: `Array<FoliageBaseRef>`(`SoftEntityId`, 컴포넌트 경로) | 본문, EditorOnly | 없다 |
| 인스턴스(`FoliageCellEditData`) | `componentData` 행(native 편집 데이터) | 없다 |
| 쿠킹한 인스턴스(`FoliageCookedCellData`) | — | `componentData` 행 |

타입과 바닥은 리플렉션 필드이고 인스턴스는 그 **번호**를 적는다. 에셋을 합치거나 옮기는 도구, 이름 바꾸기, 쿠킹의 의존 찾기, 엔티티 번호를 바꾸는 복제가 리플렉션 필드만 고치기 때문이다. 인스턴스 자료에 에셋이나 액터의 번호를 직접 적으면 그때 어긋난다.

**인스턴스 하나.**

| 값 | 형식 |
|---|---|
| 식생 번호 | `uint32`. 묶음 안에서 겹치지 않고 다시 쓰지 않는다 |
| 자리 | `Vec3f`, 컴포넌트 공간 |
| 회전, 법선에 맞추기 전의 회전 | `Quatf` 둘 |
| 크기 | `Vec3f` |
| `zOffset` | `float` |
| 깃발 | `uint32`: 법선에 맞춤, 임의 yaw를 쓰지 않음 |
| 바닥 번호 | `uint32`. 없으면 `0xffffffff` |

묶음(`FoliageEditBlock`)은 타입 하나의 인스턴스이고 `types_`와 순서와 수가 같다. 인스턴스는 식생 번호 순이다. 새 번호는 늘 가장 크므로 끝에 붙고, 지우면 순서를 지키며 당긴다. 그래서 번호로 찾기는 이분 탐색이고 해시가 필요 없다. 묶음마다 다음 번호를 저장한다.

**저장 형식.** `FoliageEditDataFormat`: 마커, 판 1, 묶음 수, 묶음마다 다음 번호와 인스턴스 수와 필드별 열. 같은 자료는 같은 byte다. 읽을 때 보는 것: 묶음 수가 `types_`와 같음, 번호가 오름차순이고 다음 번호보다 작음, 값이 유한함, 회전이 단위 길이, 바닥 번호가 `bases_` 안, 남는 byte 없음. 어긋나면 `CorruptData`이고 자료는 빈다(레벨은 읽기 전용으로 열린다). 새 판은 `Unsupported`다. 빈 자료의 행은 0 byte다.

**바꾸는 함수.** `FoliageCellComponent`의 `AddInstances`, `RemoveInstances`(번호), `SetInstances`(번호와 새 값), `FindOrAddType`, `FindOrAddBase`다. 배열을 먼저 확보하므로 실패하면 바뀌지 않는다. 되돌리기에 담는 것은 FL2가 이 함수 위에 만든다. 액터를 지우고 되돌리는 것은 native 편집 데이터 hook으로 이미 된다.

타입을 지우는 함수는 두지 않는다. 비어 있는 묶음은 저장할 때도 남는다. `RemoveUnusedTypes`가 끝에서부터가 아니라 한 번에 번호를 다시 매기고, FL2의 되돌리기 단계 안에서만 부른다.

타입의 에셋이 지워지면 `types_`의 원소가 비고 묶음은 남는다. 표시하지 않고 Warning을 한 번 남긴다. 다른 타입으로 바꾸면 그대로 살아난다.

## 8.5 표시

`FoliageWorldSubsystem`이 등록된 `FoliageCellComponent`마다 인스턴스 컴포넌트를 만든다. 편집 World, Tryout, 게임이 같은 길이다. 다른 것은 자료가 편집 자료인지 쿠킹한 것인지뿐이다.

- 인스턴스 컴포넌트는 저장하지 않는 `FoliageDisplayActor`(`SpawnParams::transient`)에 둔다. 칸 액터와 같은 Level에 하나씩 만들고 칸 컴포넌트에 붙인다. 칸 액터에 두면 저장과 되돌리기와 Inspector에 섞인다. 지형 grass가 같은 까닭으로 이렇게 한다(`TerrainGrassActor`). 목록에 나오지 않고 고를 수 없다.
- `FoliageInstancedStaticMeshComponent`는 묶음마다 하나 이상이다. 인스턴스가 65,536개를 넘으면 나눈다.
- 충돌 질의의 결과에서 칸 액터와 인스턴스를 찾는 함수를 준다: `FoliageWorldSubsystem::FindInstance(component, index)`가 칸 컴포넌트, 묶음, 식생 번호(편집 자료일 때)를 준다.

**차례.**

1. 칸 컴포넌트가 등록되면 `types_`의 에셋을 `ComponentAssetLoader`로 요청한다(slot = 묶음 번호).
2. 준비되면 값을 `FoliageTypeValues`로 옮긴다. 같은 에셋의 칸들은 공유 값(`AddShared`)을 나눠 쓴다. 에셋이 다시 저장되면 같은 통지로 새 값을 받아 컴포넌트를 고친다.
3. World의 Tick에서 준비된 묶음을 만든다. 한 프레임에 만드는 인스턴스 수는 `foliage.max_instances_per_frame`(기본 65,536)까지다. 묶음 하나는 넘어도 한 번에 만든다. 시간이 아니라 수로 자르므로 결과가 컴퓨터의 속도에 따라 달라지지 않는다. 이 일을 워커로 옮길지는 FL1이 끝난 뒤 재고 정한다.
4. 등록이 풀리면 요청을 거두고 표시 액터를 지운다. Level이 내려갈 때는 표시 액터도 함께 사라진다.

편집 자료가 바뀌면 컴포넌트는 바뀐 묶음만 다시 만든다. 인스턴스마다 고치는 빠른 길은 FL2가 획을 보여 줄 때 더한다.

저장하지 않은 타입 편집을 바로 보이는 것은 FL3이다(지형의 `TerrainGrassTypeSource`와 같은 길).

## 8.6 배율

| 콘솔 변수 | 기본 | 하는 일 |
|---|---|---|
| `foliage.density_scale` | 1(0–1) | `enableDensityScaling`인 타입의 인스턴스를 줄인다 |
| `foliage.cull_distance_scale` | 1(0–) | `enableCullDistanceScaling`인 타입의 `cullDistance`에 곱한다 |
| `foliage.discard_on_load` | 끔 | 켜면 `enableDiscardOnLoad`인 타입을 게임에서 만들지 않는다 |
| `foliage.max_instances_per_frame` | 65,536 | 8.5절 |

품질 묶음 `quality.foliage`(0–3)가 `foliage.density_scale`을 0, 0.4, 0.8, 1로 둔다. UE `FoliageQuality`와 같다. UE에서는 grass의 밀도도 이 묶음에 있지만 Rocks는 `quality.terrain`이 갖는다.

- 밀도 순위는 `칸 좌표, 식생 번호, 타입 에셋 번호`의 해시 한 byte다. 순위가 `배율 × 256`보다 작은 인스턴스만 남는다. 배율이 1이면 모두 남는다.
- 충돌이 있는 타입은 줄이지 않는다. 쿠킹이 Warning을 남긴다.
- 배율은 편집 World에는 듣지 않는다(UE도 편집 중에는 듣지 않는다). Tryout과 게임에서만 듣고, 바꾸면 그 타입의 묶음을 다시 만든다.

## 8.7 쿠킹과 게임

`FoliageCellDataCooker`가 `FoliageCellComponent`의 행을 쿠킹한다.

1. 편집 자료를 풀고 `types_`의 에셋을 연다.
2. 묶음마다 정한다. 타입이 비었으면 비운다(Warning). 그래픽이 없는 프로필(전용 서버)에서 충돌이 없는 타입은 비운다. 비운 묶음도 자리는 남긴다. `types_`와 번호를 맞추기 위해서다.
3. 자리의 Morton 순서로 정렬한다. 같으면 식생 번호 순이다.
4. `FoliageCookedCellData`로 쓴다: 마커, 판, 묶음마다 인스턴스 수와 깃발, 인스턴스마다 자리(`Vec3f`), 회전(`int16` 넷), 크기(`Vec3f`), 순위(밀도 배율이 듣는 타입만 1 byte).

인스턴스가 하나도 없으면 행을 내지 않는다. 묶음 수가 `types_`와 다르거나 값이 어긋나면 읽을 때 `CorruptData`이고 레벨 로드가 실패한다.

키에 넣는 것: 형식의 판(`WriteLevelKey`), 타입 에셋마다의 지문(`WriteComponentKey`), 구워 넣는 레벨이 의존하는 타입의 지문(`WriteEmbeddedLevelKey`). 쿠커는 메시를 열지 않으므로 메시의 지문은 넣지 않는다.

에디터 소스(`EditorAssetSource`)로 실행하는 Tryout은 편집 자료를 그대로 복제한다.

**스트리밍 셀의 크기.** 표시 액터는 저장하지 않으므로 칸 액터의 크기는 `FoliageCellComponent`가 답한다. 인스턴스마다 메시의 상자를 옮겨 합친 상자다. 저장할 때 메시를 아직 읽지 않았으면 `TryBoundsFromAssets`로 묻는데, 칸이 아는 것은 메시가 아니라 타입이다. 그래서 엔진의 `AssetBoundsHook`에 "이 에셋의 크기는 저 에셋의 크기다"를 답하는 함수를 더한다. `AssetBoundsReader`가 한 단계만 따라간다. UE는 타입에 메시의 크기를 복사해 두는데(`MeshBounds`), 메시를 다시 가져오면 낡는다.

칸의 크기와 스트리밍 셀의 크기가 같으면 가장자리의 나무가 셀 밖으로 삐져나온다. 삐져나온 길이가 셀 크기의 1/4보다 짧으면 그 셀에 남는다(월드 스트리밍 3.4절). 기본값에서는 32 m다.

## 8.8 시험

| 단계 | 시험 |
|---|---|
| FL1a | 플러그인을 켜면 타입과 Subsystem과 쿠커가 있고 끄면 없음, 타입의 기본값, 틀린 값, 쿠킹 왕복 |
| FL1b | 자료를 바꾸는 함수와 번호 규칙, 할당 실패 때 그대로임, 저장 형식의 왕복과 같은 byte, 손상된 입력(잘림, 순서, 번호, 유한하지 않은 값, 남는 byte), 레벨 저장과 열기, 액터를 지우고 되돌리기, Tryout 복제, 다른 레벨의 바닥 |
| FL1c | 묶음마다 컴포넌트의 수와 값, 65,536개 경계, 타입이 늦게 준비됨, 준비되기 전에 등록이 풀림, 타입을 다시 저장함, 표시 액터가 저장되지 않음, 배율마다 남는 인스턴스와 하나를 지웠을 때 나머지가 그대로임, 배율이 충돌 있는 타입과 편집 World에 듣지 않음 |
| FL1d | 편집과 쿠킹의 인스턴스가 같음, 서버 프로필, 빈 타입, 키가 따르는 것(타입의 수정)과 따르지 않는 것, 게임 패키지에 편집 자료가 없음, 스트리밍 셀에 칸이 하나씩 들어감, 크기가 메시를 따름, 손상된 행 |

플러그인을 끈 프로젝트의 레벨은 BS15의 시험이 다른 타입으로 이미 본다. 식생의 레벨로 한 번 더 본다.

## 8.9 정하지 못한 것

- 워커로 옮길지(8.5절 3).
- 쿠킹한 자료를 컴포넌트를 만든 뒤에도 들고 있다. 인스턴스마다 약 33 byte다. 배율이 듣지 않는 타입은 놓아도 되는지 FL1c에서 잰다.
- 장면 전체의 인스턴스 한도(2,097,152)를 넘을 때 렌더러가 어떻게 하는지 확인하고 알리는 자리를 정한다.
