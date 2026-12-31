# 1. 범위, 이름, 플러그인

[목차](README.ko.md)

## 1.1 완성되면 할 수 있는 일

1. 식물 그래프를 열어 씨앗, 성장, 줄기 메시, 잎을 노드로 잇고 나무를 키운다.
2. 내보내기 노드가 스킨 메시, 스켈레톤, 바람 자료를 만든다. 가지와 잎은 조립 메시의 부품이라 한 번만 저장된다.
3. 식생 모드에서 그 나무를 지형 위에 칠한다. 또는 볼륨을 놓고 규칙으로 숲을 채운다.
4. 바람 컴포넌트를 놓으면 숲 전체가 흔들린다. voxel로 바뀐 먼 나무도 흔들림이 보이는 거리까지는 흔들린다.

## 1.2 넣는 것과 넣지 않는 것

| 기능 | UE | Rocks |
|---|---|---|
| 식생 타입, 칠하기, 고르기, 채우기, 다시 적용 | `Foliage`, `FoliageEdit` | 넣는다(2장, 6장) |
| 절차 배치(씨앗이 퍼지는 모의) | `ProceduralFoliageSpawner`, `ProceduralFoliageVolume` | 넣는다(2.5절). UE는 설정에서 켜는 실험 기능이다 |
| 액터 식생 | `FoliageType_Actor` | 넣는다(2.1절) |
| 닿으면 휘는 식생 | `InteractiveFoliageActor` | 넣는다(2.6절) |
| 나무 생성 그래프 | `ProceduralVegetationEditor` | 넣는다(3장, 4장) |
| 본 바람 | `DynamicWind` | 넣는다(5장) |
| 풀 자동 배치 | `LandscapeGrassType` | 이미 있다([지형 6.8절](../Terrain/06-Grass.ko.md)) |
| SpeedTree 파일 임포트 | `SpeedTreeImporter` | 넣지 않는다. 머티리얼 노드는 이미 있다 |
| PCG 그래프로 뿌리기 | `PCG` 플러그인 | 이 문서 밖이다. UE의 식물 그래프는 PCG 위에 있지만 Rocks는 자기 노드 그래프 위에 만든다(FLD1) |
| 폐기 표시된 노드 | Importer, Preset Loader | 넣지 않는다 |
| 개발용 노드 | Growth Data Diff, Json Importer, Mock Tree Importer, Recompute Growth Data Attributes | 넣지 않는다. 시험은 C++로 한다 |
| UE 예제 콘텐츠 | 플러그인 `Content/SampleAssets` | **복사하지 않는다.** 저장소에 넣을 수 있는 자체 예제를 만든다(FLD12) |

## 1.3 이름

| Rocks | UE | 뜻 |
|---|---|---|
| `FoliageType` | `UFoliageType` | 무엇을 어떻게 뿌릴지. 아래 셋의 부모 |
| `FoliageTypeStaticMesh` | `UFoliageType_InstancedStaticMesh` | 정적 메시 식생 |
| `FoliageTypeSkinnedMesh` | 없음 | 스킨 메시 식생. 바람에 흔들리는 나무(FLD3) |
| `FoliageTypeActor` | `UFoliageType_Actor` | 액터 식생 |
| `FoliageCellActor` | `AInstancedFoliageActor` | 격자 한 칸의 식생을 가진 액터 |
| `FoliageInstancedStaticMeshComponent` | `UFoliageInstancedStaticMeshComponent` | 이름은 컴포넌트 카탈로그 8.4절이 정했다 |
| `FoliageSpawner` | `UProceduralFoliageSpawner` | 절차 배치 규칙 에셋 |
| `FoliageVolume`, `FoliageBlockingVolume` | `AProceduralFoliageVolume`, `AProceduralFoliageBlockingVolume` | 뿌릴 곳과 막을 곳 |
| `InteractiveFoliageComponent` | `UInteractiveFoliageComponent` | 닿으면 휘는 식생 |
| `PlantGraph` | `UProceduralVegetation` | 나무 하나를 만드는 그래프 에셋 |
| `PlantGraphInstance` | `UProceduralVegetationInstance` | 그래프의 값만 바꾼 변형 |
| `PlantSkeleton` | `UPVData`의 `FManagedArrayCollection` | 노드 사이를 흐르는 자료(3.2절) |
| `PlantGrowthPreset`, `PlantProfile` | `UProceduralVegetationGrowerPreset`, `UProceduralVegetationPlantProfileDataAsset` | 성장 값 묶음, 줄기 단면 |
| `PlantWindPreset` | `UPVWindSettings` | 바람 묶음별 값 |
| `SkinnedInstancePoseSource` | `UTransformProviderData` | 스킨 메시 인스턴스에 자세를 주는 추상 에셋. 엔진에 둔다 |
| `FoliageWindData` | `UDynamicWindData`와 `UDynamicWindSkeletalData` | 나무 한 종류의 바람 자료. 위 에셋의 파생이다 |
| `WindSourceComponent` | `UWindDirectionalSourceComponent` | 이름은 카탈로그 3장이 정했다. 5.3절에서 쓰임을 넓힌다 |
| `InstancedSkinnedMeshComponent` | `UInstancedSkinnedMeshComponent` | 스킨 메시 하나, 인스턴스 여럿 |

"Procedural Vegetation Editor"와 "Dynamic Wind"는 UE의 기능 이름이다. Rocks 화면에는 "Plant Graph"와 "Wind"로 쓴다.

## 1.4 플러그인과 엔진의 경계

식생은 `Engine/Plugins` 아래 플러그인 셋이다. 형식과 규칙은 [빌드 타깃 3.9절](../BuildTargets/03-Design/03.09-EnginePlugins.ko.md)을 따른다.

| 플러그인 | 모듈(종류) | 기본 | 기대는 플러그인 |
|---|---|---|---|
| `Runtime/Foliage` | `Foliage`(Runtime): 식생 타입, 칸 액터, 컴포넌트, 접촉 반응<br>`FoliageTools`(Developer): 칠하기의 자리 고르기, 절차 배치 모의<br>`FoliageEditor`(Editor): 식생 모드 | 켬 | 없음 |
| `Runtime/FoliageWind` | `FoliageWind`(Runtime): 바람 자료, GPU 계산, 셰이더<br>`FoliageWindTools`(Developer): 쿠킹, 상자 계산<br>`FoliageWindEditor`(Editor): 바람 자료 편집 칸 | 끔 | 없음 |
| `Editor/PlantGraph` | `PlantGraph`(Runtime): 그래프 에셋. 내용은 EditorOnly다<br>`PlantGraphTools`(Developer): 노드, 성장, 메시, 내보내기<br>`PlantGraphEditor`(Editor): 그래프 편집기 | 끔 | `FoliageWind` |

- 셋으로 나눈 까닭: 배치만 쓰는 게임이 나무 생성기와 바람을 싣지 않는다.
- `Foliage`는 바람과 나무 생성기를 모른다. 나무는 엔진의 추상 에셋 `SkinnedInstancePoseSource`로 자세를 받는다. 그래서 `Foliage`와 `FoliageWind`는 서로 기대지 않는다.
- `PlantGraph`의 에셋 모듈이 Runtime인 까닭: 에셋 도구는 켠 플러그인의 Runtime 모듈에서만 에셋 타입을 찾는다(`ProjectPluginModules`).
- Editor 모듈 셋은 단계가 `PostEngineInit`이다. 기본 단계로 두면 셸보다 먼저 시작해 셸을 찾지 못하고 에디터가 뜨지 않는다(`TerrainEditor.Build.cs`와 같은 까닭).
- 기본값은 Game 타깃에만 듣는다. Program 타깃은 이름을 적은 플러그인만 켠다(BD34). `RocksStrata`, `Commandlet`, 시험 타깃, `Sandbox`가 셋을 모두 적는다. `Commandlet`에 빠지면 식생이 있는 레벨의 쿠킹이 `NotFound`로 실패한다.
- 새 프로젝트 틀에는 FL0d가 끝난 뒤에 `Foliage`를 적는다. 그 전에 적으면 설치 SDK로 만드는 Game과 Server가 "모르는 플러그인"으로 깨진다(`GamePlanning.cs`).

**엔진 코드에 넣는 것.** 식생 말고도 쓸 곳이 있는 것만 넣는다. 엔진 모듈은 플러그인을 알 수 없으므로(BD39), 플러그인이 등록하는 자리를 엔진이 준다.

| 엔진에 넣는 것 | 자리 | 식생 말고 쓰는 곳 |
|---|---|---|
| `InstancedSkinnedMeshComponent` | WorldIntegration, Renderer | 군중, HLOD(CM19) |
| `SkinnedInstancePoseSource`와 렌더러의 자세 제공자 등록부 | WorldIntegration(에셋), RenderData(값), Renderer(등록부) | 애니메이션 bank |
| 조립 메시(PY15) | Polyte | 건물, 울타리 |
| `WindSourceComponent`와 월드의 바람 값 | WorldIntegration | 천, 머티리얼, SpeedTree |
| 지형 높이 변경 통지 | Terrain | 길찾기, 스플라인 |
| 플러그인 기반의 빈칸(1.5절) | 여러 곳 | 모든 플러그인 |

UE와의 차이: UE는 배치(`Foliage`, `FoliageEdit`)를 엔진 모듈로 두고, 나무 생성기와 바람만 플러그인으로 둔다. 자세 제공자의 기반(`UTransformProviderData`)이 엔진에 있고 바람이 플러그인에서 등록하는 것은 UE와 같다.

**플러그인을 끄면.** 식생이 조용히 사라지지는 않는다. 모르는 타입의 액터가 있는 레벨은 지금 이렇게 된다(레벨 패키지 LP9).

| 자리 | 동작 | 근거 |
|---|---|---|
| 에디터 | 그 액터를 빼고 열되 **레벨 전체가 읽기 전용**이다 | `LevelEditing.cpp` 1250행, 1320행 |
| 쿠킹 | 실패한다 | `LevelRecode.cpp` 322행(건너뛰기를 켜지 않음) |
| 게임 | 액터를 빼고 경고만 남긴다 | `LevelLoader.cpp` 1894행 |

식생 액터 하나 때문에 레벨을 고칠 수 없게 되므로 둘을 더한다(FL0e). 알림에 어느 플러그인이 없는지 적고, 건너뛴 액터를 명시로 지우는 명령을 둔다. 쿠킹하는 도구에는 켜져 있고 게임에는 꺼진 플러그인의 액터는 쿠킹 오류로 막는다.

## 1.5 플러그인 기반의 빈칸

플러그인 틀은 있다. 기술자, 모듈 종류, 콘텐츠 마운트(`/<플러그인>`), 임포터 등록, 에디터 모드 등록(`LevelEditorModuleApi::Modes`), 에셋 편집기 등록(`ShellExtensions::RegisterAssetEditor`)을 플러그인이 쓸 수 있다. 트렁크 `2b08639a50`에서 찾은 빈칸은 다섯이고 엔진에 채운다(FL0).

| 단계 | 빈칸 | 지금 | 할 일 | 필요한 곳 |
|---|---|---|---|---|
| FL0a | 셸 뒤에 싣는 플러그인 모듈 | `StrataModules.cpp`에 이름이 박혀 있다(`{"EditorAgent"}`). 보통 단계의 모듈은 이미 저절로 시작한다 | 켠 플러그인의 `PostEngineInit` 모듈을 기술자에서 모아 기능 모듈 뒤에 싣는다. 셰이더 고정(`Freeze`)보다 앞이다 | FL3 |
| FL0b | 에셋 hook과 쿠킹 처리기 | `RegisterProductTypeHooks`와 `RegisterProductCookProcessors`가 엔진 모듈을 하나씩 부른다 | 임포터의 `AssetImporterSetRegistry`와 같은 모양의 등록부를 둔다 | FL1 |
| FL0c | 플러그인 셰이더 | `/Plugin/<이름>` 경로와 소속 `EnginePlugin`은 있다. 폴더를 거는 코드는 Sandbox와 시험에만 있고, 쿠킹이 타입을 모으는 모듈은 셋으로 박혀 있다(`ModuleShaderCookRegistrySource.cpp`) | 켠 플러그인의 `Shaders`를 개발용 컴파일과 쿠킹이 건다. 쿠킹은 링크된 모듈이 아니라 **그 프로젝트가 켠** 플러그인의 타입만 굽는다 | FL13 |
| FL0d | 설치 SDK로 만드는 Game과 Server | 게임 빌드가 프로젝트의 `Plugins`만 찾는다(`InstalledSdk.cs`). SDK의 두 변형은 엔진 플러그인을 싣지 않는다(BD41) | 엔진 플러그인의 Runtime 모듈을 두 변형에 싣고 프로젝트가 켤 수 있게 한다 | 식생을 게임으로 출시하기 전 |
| FL0e | 플러그인이 없는 레벨 | 1.4절 끝 | 알림, 정리 명령, 쿠킹 대조 | FL1 |

FL0d가 가장 크다. 이것이 없으면 식생은 소스 트리에서 만든 게임에만 들어간다. 빌드 타깃 문서를 맡은 세션과 설계를 정한다.

## 1.6 지금 있는 기능과 빈칸

트렁크 `2b08639a50`에서 확인했다.

| 기반 | 상태 | 식생이 쓰는 곳 |
|---|---|---|
| `InstancedStaticMeshComponent`(물리, 렌더 포함) | 있다([엔진 런타임 43장](../EngineRuntime/43-InstancedStaticMesh.ko.md)) | 배치 |
| 인스턴스 묶음 렌더링과 Polyte 연결 | 있다([렌더러 55장](../Renderer/55-InstancedMeshDesign.ko.md)). 지금은 컴포넌트의 모든 인스턴스가 같은 LOD다(55.6절). 인스턴스 LOD는 지형 세션의 다음 묶음에 있다 | 배치. Polyte가 아닌 나무는 인스턴스 LOD가 있어야 쓸 만하다 |
| 지형 높이 변경 통지 | 지형 6.7절의 설계만 있다. 코드에서 `OnHeightsChanged`를 찾지 못했다 | 배치 |
| 에디터 모드 틀 | 있다(`EditorViewport/Modes`) | 식생 모드 |
| 노드 그래프와 그래프 편집 화면 | 있다. 텍스처 그래프가 같은 길로 만들어졌다 | 식물 그래프 |
| Polyte voxel | 있다. 장면 검사와 측정이 남았다([10장](../Polyte/10-Voxel.ko.md)) | 먼 나무 |
| Polyte 스킨 메시 | 있다([8장](../Polyte/08-Skinned.ko.md)) | 바람 |
| **조립 메시** | **설계만 있다**(PY15, [11장](../Polyte/11-Assembly.ko.md)) | 내보내기 |
| **스킨 메시 인스턴스** | **이름만 있다**(카탈로그 CM11). 코드가 없다 | 바람 부는 숲 |
| **본 바람** | **없다** | 바람 |
| HLOD | 없다(CR36) | 아주 먼 숲. 이 문서의 선행이 아니다 |
