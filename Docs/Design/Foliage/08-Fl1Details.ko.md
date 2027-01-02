# 8. FL1 세부: 식생 타입, 저장, 표시, 쿠킹

[목차](README.ko.md)

상태: 교차 검증(독립 설계, 현재 코드 반례, UE 사실 확인)을 반영했다. 내비게이션(8.6절)과 굽기(8.9절)는 맡은 세션과 나눴다.

[2장](02-Placement.ko.md)의 2.1절과 2.2절을 구현할 수 있게 푼 것이다. 두 장이 다르면 이 장이 맞다.

## 8.1 이번에 만드는 것

| 단계 | 내용 |
|---|---|
| FL1a | `Foliage` 플러그인의 틀(`Foliage`, `FoliageTools`), 타깃 등록, `FoliageType`, `FoliageTypeStaticMesh`, 프로젝트 설정, 콘솔 변수 |
| FL1b | `FoliageCellActor`, `FoliageCellComponent`, 편집 자료와 그 저장 형식. 엔진: native 편집 데이터가 있는 액터를 prefab에 넣지 못하게 함 |
| FL1c | `FoliageWorldSubsystem`이 자료를 인스턴스 컴포넌트로 보임, 배율. 엔진: 인스턴스마다의 난수를 넘기는 길 |
| FL1d | 쿠킹, 게임에서 읽기, 스트리밍 셀의 크기. 엔진: `AssetBoundsHook`의 위임 |
| FL1e | 식생의 내비게이션(8.6절). 엔진 몫(인스턴스 메시를 navmesh에 넣기)은 Navigation 세션의 NV13이다 |

- `FoliageEditor` 모듈과 나머지 두 플러그인은 그 단계(FL3, FL7, FL13)에서 만든다. 빈 모듈을 먼저 두지 않는다.
- 새 에셋 메뉴와 썸네일은 FL3이다. 메뉴를 더하는 자리는 `AssetKindRegistry::RegisterCreation`이다.
- 액터 식생은 FL2, 스킨 메시 식생은 FL13이다.
- FL1에는 사람이 식생을 놓는 화면이 없다. 자료를 바꾸는 함수는 있고 시험이 부른다.

## 8.2 모듈

| 모듈 | 종류 | 공개 의존 | 하는 일 |
|---|---|---|---|
| `Foliage` | Runtime, 단계 `Default` | Core, ObjectRuntime, AssetRuntime, Mesh, Material, World, WorldIntegration | 타입, 액터, 컴포넌트, 표시, 쿠킹 결과 읽기 |
| `FoliageTools` | Developer, 단계 `Default`, `requiresEditorData` | Core, AssetCooker, Foliage, ObjectRuntime, World(비공개: AssetDatabase, ModuleLoader, ProductCookProcessors, TargetProfiles) | 칸 찾기와 만들기, 쿠커, 에셋의 크기 확장 |

- `Foliage` 모듈은 설정(`FoliageSettings`)과 콘솔 변수를 `RegisterSettings`에서, `FoliageWorldSubsystem`을 `Startup`에서 `WorldSubsystemCatalog`에 올린다(`TerrainModule.cpp`와 같다).
- `FoliageTools`는 `AssetTypeHookSetRegistry`와 `PluginCookProcessorRegistry`에 자기 것을 올린다.
- `EngineTests`, `EditorTests`, `Commandlet`, `RocksStrata`, `Sandbox`, `EngineModular` 타깃에 플러그인을 적는다. 두 모듈의 시험은 EngineTests가 모은다.
- 저장소의 `.rocksproject`가 식생 시험 레벨을 갖는 것은 FL3이다.

## 8.3 식생 타입

`FoliageType`(추상)에 공통 필드, `FoliageTypeStaticMesh`에 메시가 있다. 필드는 **쓰는 단계에 더한다**. 읽는 코드가 없는 필드를 먼저 두지 않는다.

| 필드 | 기본값 | 놓는 곳 |
|---|---|---|
| `mobility` | Static | 컴포넌트 |
| `startCullDistance`, `endCullDistance`(cm) | 0, 0 | `SetCullDistances`. 앞은 흐려지기 시작하는 거리(머티리얼이 PerInstanceFadeAmount를 쓸 때만), 뒤는 자르는 거리다. 뒤가 0이면 자르지 않는다 |
| `castShadow`, `castDynamicShadow`, `castContactShadow`, `affectDynamicIndirectLighting` | 켬 | 컴포넌트 |
| `castStaticShadow` | 켬 | 조명 굽기(8.9절). 컴포넌트에는 굽는 타입일 때만 켠다 |
| `affectDistanceFieldLighting`, `castShadowAsTwoSided`, `receivesDecals` | 끔 | 컴포넌트 |
| `visibleInRayTracing`, `visibleInReflectionCaptures`, `evaluateWorldPositionOffset` | 켬 | 컴포넌트 |
| `worldPositionOffsetDisableDistance` | 0 | 컴포넌트 |
| `lightingChannels`, `renderCustomDepth`, `customDepthStencilWriteMask`, `customDepthStencilValue`, `translucencySortPriority` | 컴포넌트의 기본값 | 컴포넌트 |
| `virtualTextures`, `virtualTextureCullMips`, `virtualTextureMainPass` | 없음, 0, FromVirtualTexture(UE Exclusive) | 컴포넌트 |
| `collisionProfileName`, `bodySettings`(`BodySettings`) | "NoCollision", 기본값 | 컴포넌트. UE `BodyInstance`처럼 통째로 옮긴다 |
| `navigationGeometryExport`(`NavigationGeometryExport`) | WhenCollidable | 컴포넌트. UE `CustomNavigableGeometry`. 8.6절 |
| `enableDensityScaling`, `enableCullDistanceScaling`, `enableDiscardOnLoad` | 끔 | 8.7절 |
| `mesh`(`ObjectRef<StaticMesh>`), `overrideMaterials`(`Array<ObjectRef<MaterialBase>>`) | 없음 | 컴포넌트(`FoliageTypeStaticMesh`) |

- 그림자 항목은 `castShadow`가 켜졌을 때만, `castShadowAsTwoSided`는 `castDynamicShadow`나 `castStaticShadow`도 켜졌을 때만 편집할 수 있다(`EnableIf`). UE는 `castDynamicShadow`만 본다. 굽기도 이 값을 쓰므로 넓혔다.
- **메시와 재질은 hard 참조다**(UE와 같다). 소프트로 두면 쿠킹이 따라가지 않아(`CookConfig::cookSoftReferences`의 기본은 끔) 게임에 타입만 있고 메시가 없다. 재질이 인스턴스 메시에 쓰인다는 표시도 hard 참조를 따라 정해진다. 전용 서버에도 충돌에 쓸 메시가 함께 실린다.
- 가상 텍스처와 물리 재질은 컴포넌트와 같은 타입으로 두려고 소프트 참조다. `FoliageTools`의 쿠킹 처리기가 이 에셋의 소프트 의존을 어느 프로필에서나 따라간다.

UE에 있으나 지금 넣지 않는 것:

| 필드 | 까닭 |
|---|---|
| 칠하기, 놓기, 다시 적용 | FL2에서 더한다 |
| 절차 배치 | FL5에서 더한다 |
| `includeInHlod` | HLOD(CR36)가 읽을 때 더한다 |
| `affectIndirectLightingWhileHidden` | Ignis의 IG3e4 뒤에 정한다. 숨긴 액터의 식생은 지금 굽지 않는다 |
| 라이트맵 해상도와 종류 | Ignis의 IG10(인스턴스의 표면 라이트맵) 뒤다 |
| `useAsOccluder`, `polytePixelProgrammableDistance`, 광선 추적의 WPO | 컴포넌트에 값은 있지만 렌더러가 읽지 않는다 |
| `ShadowCacheInvalidationBehavior` | 대응하는 컴포넌트 값이 없다. 가상 그림자 맵(FLD18과 같은 때)에서 정한다 |
| `ComponentClass`, 클래스로 만든 타입, 인스턴스가 피해를 받는 이벤트 | 스크립트로 식생을 다루는 단계가 없다. 필요할 때 단계로 더한다 |
| `NaniteOverrideMaterials` | UE에서도 읽는 코드가 없다 |

값이 범위를 벗어난 타입(`ValidateValues`)은 표시하지 않고 Error를 한 번 남긴다.

## 8.4 칸 액터와 편집 자료

**칸.** 언제나 격자로 나눈다. 스트리밍을 쓰지 않는 레벨도 같다. UE는 월드 파티션을 쓰지 않으면 ULevel마다 액터 하나에 모은다. Rocks가 나누는 까닭은 셋이다. 나중에 스트리밍을 켜도 바꿀 것이 없고, 자리를 칸 안의 `float`로 적어도 정밀하고, 되돌리기와 저장이 바뀐 칸만 다룬다.

- 칸 좌표는 `floor(x ÷ gridSize)`, `floor(y ÷ gridSize)`다. UE는 높이로도 나눈다. Rocks의 스트리밍 셀은 기본이 2차원이라 높이로 나눠도 같은 셀에 들어가고 액터만 는다.
- `FoliageCellActor`는 칸의 가운데(z = 0)에 놓인다. 필드는 `cell`(정수 둘)과 만들 때의 `gridSize`다.
- 칠하기가 인스턴스를 더하는 칸은 같은 Level에서 `cell`과 `gridSize`와 월드 레이어(`worldLayers`)와 `runtimeGrid`가 모두 같고 **제자리에 있는** 액터다. 여럿이면(복제, 레벨 합치기) entityGuid가 가장 작은 것이다. 없으면 새로 만든다. 저장하지 않는 액터와 prefab이 펼친 액터는 보지 않는다. 찾기와 만들기는 `FoliageTools/Cells/FoliageCellLookup.h`의 `FindFoliageCell`, `FindOrCreateFoliageCell`이다. 칠하기와 절차 배치가 함께 쓴다.
- 옮긴 칸 액터는 "제자리"가 아니다. 나무는 액터와 함께 옮겨져 보이고, 지울 수 있고, 새로 더해지지는 않는다. 옮기기를 막는 장치는 두지 않는다.
- 배치 prefab이 펼친 객체의 native 편집 데이터는 저장되지 않는다(레벨 패키지 7.3절). 그대로 두면 저장할 때 Warning만 남고 나무가 사라진다. 지형도 같다. 그래서 prefab으로 저장하거나 원형에 올릴 때 native 편집 데이터가 있는 객체를 **거절하고 이름을 말한다**(`PrefabNativeEditData.h`, FL1b에서 엔진에 넣었다).

**컴포넌트.** 루트는 선언 subobject `FoliageCellComponent`(SceneComponent, Static)다. 자료는 모두 여기에 있다.

| 필드 | 저장 | 게임 |
|---|---|---|
| `types_`: `Array<SoftObjectRef<FoliageType>>` | 본문 | 실린다. 레벨 본문의 참조라 쿠킹은 hard로 다룬다 |
| `bases_`: `Array<FoliageBaseRef>` | 본문, EditorOnly | 없다 |
| 인스턴스 `blocks_`: `Array<FoliageEditBlock>` | `componentData` 행(native 편집 데이터) | 없다 |
| 쿠킹한 인스턴스(`FoliageCookedCellData`) | — | `componentData` 행 |

- 타입과 바닥은 리플렉션 필드이고 인스턴스는 그 **번호**를 적는다. 에셋을 합치거나 옮기는 도구, 쿠킹의 의존 찾기, 엔티티 번호를 바꾸는 레벨 복제가 리플렉션 필드만 고치고 행의 byte는 그대로 옮기기 때문이다. 에셋이나 액터의 번호를 인스턴스 자료에 적으면 그때 어긋난다. 절차 배치의 볼륨(FL5)과 액터 식생의 액터(FL2)도 같은 까닭으로 리플렉션 표에 두고 번호로 가리킨다.
- `FoliageBaseRef`는 바닥 컴포넌트(`component`: `SoftEntityId`, 그 `subPath`가 컴포넌트 경로다)와 **마지막으로 맞춘 월드 변환**(`worldTransform`)이다. FL4가 이 변환과 지금 변환의 차이로 옮긴다. 레벨을 열 때 어긋나 있다고 바로 고치지는 않고, 그 바닥을 다음에 옮길 때 함께 맞춘다(12.2절). UE `FFoliageInstanceBaseInfo`는 컴포넌트가 아니라 소유 액터 root의 변환을 적는다(12.8절). FL4보다 먼저 저장한 레벨에도 있어야 하므로 지금 넣는다.

**인스턴스 하나.**

| 값 | 형식 |
|---|---|
| 식생 번호 | `uint32`. 묶음 안에서 겹치지 않고 다시 쓰지 않는다 |
| 자리 | `Vector3<float>`, 컴포넌트 공간 |
| 회전, 법선에 맞추기 전의 회전 | `Quaternion<float>` 둘 |
| 크기 | `Vector3<float>` |
| `zOffset` | `float` |
| 깃발 | `uint32`: 법선에 맞춤, 임의 yaw를 쓰지 않음 |
| 바닥 번호 | `uint32`. 없으면 `0xffffffff` |

묶음(`FoliageEditBlock`)은 타입 하나의 인스턴스이고 `types_`와 순서와 수가 같다. 인스턴스는 식생 번호 순이다. 새 번호는 늘 가장 크므로 끝에 붙고, 지우면 순서를 지키며 당긴다. 그래서 번호로 찾기는 이분 탐색이고 해시가 필요 없다. 묶음마다 다음 번호를 저장한다.

에디터에서 칸 액터는 복제하지 못한다(FL4d). 바닥을 복제하면 식생이 따라 복사된다([12.7절](12-Fl4Details.ko.md)). 에셋 고르기는 기반 타입을 따라 올라가며 견주므로 `FoliageType` 필드에 파생 에셋이 모두 보인다(`AssetPicker.cpp`).

**저장 형식.** `FoliageEditDataFormat`: 마커, 판 1(볼륨의 열을 더한 13.6절에서 2), 묶음 수, 묶음마다 다음 번호와 인스턴스 수와 필드별 열. 같은 자료는 같은 byte다.

- 읽을 때 보는 것: 묶음 수가 `types_`와 같음, 번호가 오름차순이고 다음 번호보다 작음, 값이 유한함, 회전이 단위 길이, 바닥 번호가 `bases_` 안, 남는 byte 없음. 어긋나면 `CorruptData`이고 자료는 빈다(레벨은 읽기 전용으로 열린다). 새 판은 `Unsupported`다.
- 0 byte 행은 `types_`가 비었을 때만 쓴다. 인스턴스를 모두 지운 칸은 묶음과 다음 번호를 그대로 적는다. 0 byte로 쓰면 다음 번호를 잃어 지운 번호를 다시 쓰게 된다.
- 행이 없으면(hook을 부르지 않는다) 등록할 때 `types_`의 수만큼 빈 묶음을 만든다.

**바꾸는 함수.** `FoliageCellComponent`의 `AddInstances`, `RemoveInstances`(번호), `SetInstances`(번호와 새 값), `RestoreInstances`(지운 것을 옛 번호로 되살린다), `FindOrAddType`, `FindOrAddBase`, `SetBase`(바닥 한 줄을 통째로 바꾼다)이다. `FindOrAddBase`는 컴포넌트와 저장된 변환이 모두 같은 바닥에만 같은 번호를 준다(9.5절). 배열을 먼저 확보하므로 실패하면 바뀌지 않는다. 되돌리기에 담는 것은 FL2가 이 함수 위에 만든다. 액터를 지우고 되돌리는 것은 native 편집 데이터 hook으로 이미 된다.

빈 묶음은 저장할 때도 남는다. 쓰지 않는 타입과 바닥은 `FoliageCellEditData::RemoveUnused`가 한 번에 빼고 번호를 다시 매긴다. 칸의 자료를 통째로 복사하고(`CopyEditData`) 맞바꾸는(`SwapEditData`) 정리 명령만 쓴다(11.6절).

타입의 에셋이 지워지면 `types_`의 원소는 번호를 그대로 갖고 읽기만 실패한다. 비어 있는 원소, 읽지 못한 원소, 값이 틀린 원소를 같게 다룬다. 표시하지 않고, 묶음은 그대로 두고, Warning을 한 번 남긴다. 다른 타입으로 바꾸면 그대로 살아난다.

## 8.5 표시

`FoliageWorldSubsystem`이 등록된 `FoliageCellComponent`마다 인스턴스 컴포넌트를 만든다. 편집 World, Tryout, 게임이 같은 길이다. 다른 것은 자료가 편집 자료인지 쿠킹한 것인지뿐이다.

- 인스턴스 컴포넌트는 저장하지 않는 `FoliageDisplayActor`(`SpawnParams::transient`)에 둔다. 칸 액터와 같은 Level에 하나씩 만든다. 칸 액터에 두면 저장과 되돌리기와 Inspector에 섞인다. 지형 grass와 같다(`TerrainGrassActor`). 목록에 나오지 않고 고를 수 없다.
- 표시 액터를 칸 컴포넌트에 **붙이지 않는다**. 칸을 지울 때 편집기가 붙은 자식을 떼는 기록을 남겨, 되돌리면 이미 없는 자식을 찾는다(`StructuralEdits.cpp`). 칸의 월드 변환에 만들고, 칸이 옮겨지거나 숨거나 보이게 되면 Tick에서 따라간다.
- `FoliageInstancedStaticMeshComponent`는 묶음마다 하나 이상이다. 하나에 `min(65,536, RenderSceneSubsystem::MaxSceneInstances())`개까지 담는다. 장면의 한도를 넘으면 들어가지 못한 컴포넌트가 통째로 그려지지 않고 렌더러가 "GPU Scene is full" Error를 남긴다. 그래서 따로 세지 않는다.
- 충돌 질의의 결과에서 칸과 인스턴스를 찾는 함수를 준다: `FoliageWorldSubsystem::FindInstance(component, index)`가 칸 컴포넌트, 묶음, 묶음 안의 번호, 식생 번호(편집 자료일 때)를 준다. 거꾸로는 `FindDisplayed(칸, 묶음, 식생 번호)`다. 편집 자료의 표시는 인스턴스마다 식생 번호를 함께 갖는다. 그래서 칸을 고친 뒤 다음 Tick 전에 물어도 맞는 식생을 주고, 이미 없앤 식생이면 비어 있다.

**인스턴스의 난수.** 머티리얼의 PerInstanceRandom은 지금 `seed와 배열의 번호`로 정해진다. seed가 0이면 액터의 entityId에서 얻는데, 저장하지 않는 액터는 만들 때마다 새 번호라 칸을 다시 읽을 때마다 색이 바뀐다. seed를 고정해도 순서에 걸린다. 쿠킹은 순서를 바꾸고(8.8절), 하나를 지우면 뒤의 모든 나무가 바뀐다.

그래서 인스턴스마다 `variation`(`uint16`)을 둔다. `칸 좌표, 타입 에셋 번호, 식생 번호`의 해시다. 칸 액터가 아닌 곳에 둔 컴포넌트는 칸 좌표를 0으로 본다. 편집 World에서는 그때 구하고, 쿠킹 결과에는 저장한다. 난수와 밀도 순위(8.7절)가 모두 여기서 나온다. 순위는 `variation`의 아래 8 bit이고, 난수는 `variation`을 한 번 더 섞은 값이다. 그대로 쓰면 밀도를 줄일 때 남는 나무의 색이 한쪽으로 몰린다.

엔진에 더하는 것: `InstancedStaticMeshInstances`에 인스턴스마다의 난수 배열(선택)을 넣는다. 있으면 `seed와 번호` 대신 쓴다. 저장하지 않는 값이고 컴포넌트의 다른 사용자는 그대로다.

**차례.**

1. 칸 컴포넌트가 등록되면 식생이 있는 묶음의 타입 에셋을 `ComponentAssetLoader`로 요청한다(slot = 묶음 번호). 빈 묶음의 타입은 식생이 생길 때 요청한다. 그래서 쿠킹이 비운 묶음의 타입은 읽지 않고, 없는 에셋이어도 알리지 않는다.
2. 준비되면 값을 `FoliageTypeValues`로 옮긴다. 같은 에셋의 칸들은 공유 값(`AddShared`)을 나눠 쓴다. 에셋이 다시 저장되면 같은 통지로 새 값을 받아 그 묶음의 컴포넌트를 새로 만든다. 새 판을 읽지 못하면 앞의 값으로 계속 보인다. 액터를 놓는 타입(9.9절)이면 그릴 것이 없으므로 여기서 끝난다.
3. World의 Tick에서 준비된 묶음을 만든다. 편집 World에서도 Tick을 받는다(`TickInEditor`, 일이 남았으면 `WantsEditorFrame`).
   - 게임과 Tryout에서 **충돌이 있는 묶음은 한도 없이 바로** 만든다. 캐릭터가 아직 없는 나무를 지나가지 않게 하기 위해서다.
   - 나머지는 한 프레임에 `foliage.max_instances_per_frame`(기본 65,536)개까지다. 묶음 하나는 넘어도 한 번에 만든다. 시간이 아니라 수로 자르므로 결과가 컴퓨터의 속도에 따라 달라지지 않는다.
   - 묶음을 만들지 못하면 Error를 한 번 남기고 그 묶음을 비운다. 자료나 타입이나 배율이 바뀔 때까지 다시 하지 않는다.
   - `World::IsLoadSettled`가 이 일을 기다린다(`World::AddLoadQuery`). 한 자리의 셀만 묻는 `IsStreamingCompleted`는 모르므로 그것을 쓰는 쪽은 `FoliageWorldSubsystem::HasPendingInstances()`를 함께 본다.
4. 등록이 풀리면 요청을 거두고 표시 액터를 지운다. Level이 내려갈 때는 표시 액터도 함께 사라진다.

편집 자료가 바뀐 것은 통지로 알리지 않는다. 칸 컴포넌트가 묶음마다 바뀐 횟수(`BlockRevision`)를 세고, 표시하는 쪽이 Tick마다 견주어 바뀐 묶음만 인스턴스를 다시 놓는다. 등록이 풀렸다 다시 되거나 되돌리기가 자료를 통째로 바꿔도 따로 챙길 것이 없다. 인스턴스마다 고치는 빠른 길은 FL2가 획을 보여 줄 때 더한다.

**게임에서 나무 없애기.** `FoliageWorldSubsystem::RemoveInstance(component, index)`가 인스턴스를 없애고 칸 컴포넌트에 "없앤 것"으로 적는다. 배율을 바꿔 다시 만들어도 돌아오지 않는다. 칸이 내려갔다 올라오면 돌아온다. UE도 같다. 저장 게임에 남기는 것은 게임의 일이다. 편집 World에서는 거절한다.

저장하지 않은 타입 편집을 바로 보이는 것은 FL3이다(지형의 `TerrainGrassTypeSource`와 같은 길).

## 8.6 내비게이션

인스턴스 메시를 navmesh에 넣는 일은 식생만의 문제가 아니므로 엔진이 한다([내비게이션 13장](../Navigation/13-InstancedMeshes.ko.md), NV13). 식생은 타입의 값을 컴포넌트에 옮기기만 한다(FL1e).

- 등록된 컴포넌트에 `SetInstances`로 새 묶음을 넣으면 같은 번호끼리 견줘 변환이 달라진 자리의 타일만 다시 만든다. 그래서 편집 자료가 바뀐 묶음을 다시 만들 때 인스턴스의 순서를 지킨다(식생 번호 순, 8.4절). 하나를 지우면 뒤가 모두 당겨지므로, 지우기에는 인스턴스 하나를 지우는 함수를 쓴다.
- 들어가는 조건은 UE와 같다. 질의 충돌이 켜졌고 Pawn이나 Vehicle을 막아야 한다. 타입의 `navigationGeometryExport`(`WhenCollidable` 기본, `Always`, `Never`. UE `CustomNavigableGeometry`)로 바꾼다. 이 값을 `PrimitiveComponent::SetNavigationGeometryExport`에 그대로 옮긴다.
- `Always`인 식생은 충돌이 없어도 게임의 결과(길)를 바꾼다. 그래서 충돌이 있는 식생과 같이 다룬다: 밀도 배율을 따르지 않고, 게임에서 한도 없이 바로 만들고, 전용 서버의 쿠킹에 남긴다. UE는 이런 식생도 줄이고, 편집기에서 지은 navmesh에는 그대로 둔다.
- 갱신 방식이 `DynamicModifiersOnly`인 게임에서는, 식생의 컴포넌트가 레벨을 편입한 다음 Tick에 생겨 고정된 형상에 들지 못한다. 이것은 엔진이 푼다([내비게이션 14장](../Navigation/README.ko.md), NV14): 저장할 때 편집 World에 있던 인스턴스 메시를 tile의 중간 결과에 함께 저장하므로, 다시 지은 tile에도 남는다. 식생이 지킬 것은 하나다. navmesh를 짓고 저장하는 동안 편집 World에 식생의 인스턴스 메시가 있어야 한다. NV14 전에는 다시 짓는 tile에서 식생이 빠진다. 우회하는 코드를 넣지 않는다.

## 8.7 배율

| 콘솔 변수 | 기본 | 하는 일 |
|---|---|---|
| `foliage.density_scale` | 1(0–1) | `enableDensityScaling`인 타입의 인스턴스를 줄인다 |
| `foliage.cull_distance_scale` | 1(0–1) | `enableCullDistanceScaling`인 타입의 자르는 거리 둘에 곱하고 정수로 버린다 |
| `foliage.discard_on_load` | 끔 | 켜면 `enableDiscardOnLoad`인 타입을 충돌까지 통째로 만들지 않는다. 게임 World에서만 듣고, 바꾸면 그 뒤에 읽는 칸부터 듣는다 |
| `foliage.max_instances_per_frame` | 65,536 | 8.5절 |
| `foliage.off_ground_threshold` | 5 cm(0.1–10,000) | 식생 모드의 Invalid가 바닥에서 떨어졌다고 보는 거리(11.5절) |

품질 묶음 `quality.foliage`(0–3)가 `foliage.density_scale`을 0, 0.4, 0.8, 1로 둔다. UE `FoliageQuality`의 0–3과 같다. UE에서는 grass의 밀도도 이 묶음에 있지만 Rocks는 `quality.terrain`이 갖는다. 자르는 거리에는 전체 품질의 `render.view_distance_scale`도 곱해진다. 렌더러가 모든 인스턴스 메시에 이미 하므로 여기서는 하지 않는다.

- 밀도 순위가 `배율 × 256`보다 작은 인스턴스만 남는다. 배율이 1이면 모두 남는다.
- 밀도와 거리의 배율은 편집 World에도 듣는다(UE와 같다). 식생 모드가 켜진 동안에는 밀도 배율을 멈춘다. 칠하는 사람은 모든 인스턴스를 봐야 하기 때문이다. 멈추는 함수는 FL1c에, 부르는 곳은 FL3에 둔다.
- 바꾸면 영향받는 묶음을 다시 만든다.

UE와 다른 점:

| UE | Rocks | 까닭 |
|---|---|---|
| 충돌이 있거나 길찾기에 늘 드는 타입도 줄인다. 줄인 나무의 충돌은 보이지 않게 남고, 배율이 0이면 충돌도 없어진다 | 그런 타입은 줄이지 않는다 | 서버와 클라이언트의 충돌이 품질 설정에 따라 달라지면 안 된다 |
| 남길 인스턴스를 배열 순서대로 뽑은 난수로 고른다 | 인스턴스마다의 순위로 고른다 | 하나를 지워도 다른 나무가 나타나거나 사라지지 않는다 |
| 편집 World는 값을 바꿀 때만 줄이고, 레벨을 열 때는 줄이지 않는다 | 열 때도 같다 | 같은 설정이 같은 화면을 준다 |
| 거리 배율이 0이면 끝 거리도 0이 되어 "자르지 않음"이 된다 | 0이 아니던 거리는 1보다 작아지지 않는다 | 분명한 결함이다 |
| 쿠킹한 게임에서는 거리 배율을 바꿔도 레벨을 다시 읽어야 듣는다 | 바로 듣는다 | 옵션 화면에서 바로 보여야 한다 |

## 8.8 쿠킹과 게임

`FoliageCellDataCooker`가 `FoliageCellComponent`의 행을 쿠킹한다.

1. 편집 자료를 푼다.
2. 묶음마다 정한다. 타입이 프로젝트의 색인에 없거나 식생 타입이 아니면 비운다. 그래픽이 없는 프로필(전용 서버)에서 충돌이 없는 타입은 비운다. `navigationGeometryExport`가 `Always`면 남긴다. 비운 묶음도 자리는 남긴다. `types_`와 번호를 맞추기 위해서다.
   - 타입 에셋은 서버 프로필에서만 연다. 그래픽이 있는 프로필은 타입의 값을 보지 않는다. 서버 프로필에서 색인에 있는 타입을 열지 못하면 쿠킹 오류다.
   - "충돌이 없다"는 프로젝트의 충돌 profile 표 없이 알 수 있는 것만이다(`IsCollisionSurelyOff`): 이름이 `NoCollision`이거나, `Custom`인데 값이 꺼져 있다. 다른 이름은 표가 정하므로 남긴다.
   - 빠진 타입은 `ReportCooked`가 타입마다 Warning과 쿠킹 진단(`MissingDependency`)으로 알린다. 행 너겟이 적중해 쿠킹하지 않을 때도 알린다. 심은 것이 없는 타입은 알리지 않는다.
3. 자리의 Morton 순서로 정렬한다. 같으면 식생 번호 순이다.
4. `FoliageCookedCellData`로 쓴다: 마커, 판, 묶음마다 인스턴스 수, 인스턴스마다 자리(`Vec3f`), 회전(`int16` 넷), 크기(`Vec3f`), `variation`(`uint16`). 34 byte다.

남은 묶음이 모두 비면 행을 내지 않고, 행이 없으면 모든 묶음이 빈 것이다. 없는 타입 때문에 빈 묶음이 있으면 모두 비어도 행을 낸다(알리려면 행이 있어야 한다). 행이 있는데 묶음 수가 `types_`와 다르거나 값이 어긋나면 `CorruptData`이고 레벨 로드가 실패한다.

키에 넣는 것: 형식의 판(`WriteLevelKey`), 칸의 번호와 타입 에셋마다의 지문(`WriteComponentKey`), 구워 넣는 레벨의 모든 의존의 지문(`WriteEmbeddedLevelKey`; 레벨은 본문의 소프트 참조를 Hard로 적으므로 종류를 가리지 않는다). 칸의 번호는 인스턴스의 난수를 정한다. 쿠킹은 본문을 World가 아닌 임시 Registry에 풀므로 번호는 노드의 outer에서 읽는다. 쿠커는 메시를 열지 않는다.

에디터 소스(`EditorAssetSource`)로 실행하는 Tryout은 편집 자료를 복제한다. 본문은 쿠킹처럼 다시 쓰여 편집 전용인 바닥, Actor, 볼륨의 표가 가지 않으므로, 인스턴스의 바닥과 볼륨 번호는 없음으로 쓴다(`FoliageEditTables::Left`). Tryout에는 그것을 고치는 도구가 없어 쓸 곳도 없다.

**스트리밍 셀의 크기.** 표시 액터는 저장하지 않으므로 칸 액터의 크기는 `FoliageCellComponent`가 답한다. 인스턴스마다 메시의 상자를 옮겨 합친 상자다. 저장은 늘 `TryBoundsFromAssets`로 묻는다. 메시를 읽었는지에 따라 행이 달라지지 않게 한다. 크기를 모르는 타입의 식생은 자리만 넣고, 아는 타입이 하나도 없으면 답하지 않는다.

칸이 아는 것은 메시가 아니라 타입이다. 그래서 플러그인이 식생 타입에 `AssetBoundsHook`을 건다(`FoliageTypeHooks`). 답은 타입이 가리키는 메시의 크기다. 메시는 Hard 의존이라 타입의 패키지를 열 때 함께 열려 있다. 크기를 구하는 일은 `MeshTools`의 `ReadStaticMeshSourceBounds`가 하고, 정적 메시의 hook과 같은 값이다. 엔진의 hook에는 새 함수를 더하지 않는다.

이 크기는 **레벨을 저장한 때**의 것이다. 더 큰 메시로 바꾸면 레벨을 다시 저장할 때까지 옛 크기로 셀을 고른다. 정적 메시 액터도 같다(월드 스트리밍 2.5절).

칸의 크기와 스트리밍 셀의 크기가 같으면 가장자리의 나무가 셀 밖으로 삐져나온다. 삐져나온 길이가 셀 크기의 1/4보다 짧으면 그 셀에 남는다(월드 스트리밍 3.3절). 기본값에서는 32 m다. 스트리밍 격자의 `origin`을 0이 아니게 두면 칸이 셀 둘에 걸쳐 한 단계 위로 올라간다. `gridSize`의 설명에 적는다.

## 8.9 굽기

Ignis는 저장하지 않는 액터를 굽지 않는다(`ExtractWorld.cpp`). 카메라에 따라 있고 없는 grass 때문이다. 식생은 저장한 자료에서 늘 똑같이 만들어지므로 그 까닭이 맞지 않는다. 그대로 두면 나무가 구운 그림자와 간접광에서 빠진다. UE는 Static 식생에 인스턴스마다 표면 라이트맵을 굽는다.

- 차례는 나무가 가리고 볼륨 라이트맵을 받는 것(FL15의 앞부분)이 먼저, 인스턴스마다의 표면 라이트맵(Ignis IG10)이 나중이다. 저장되는 인스턴스 메시도 앞의 상태다. 앞부분의 설계는 Ignis 14.8.11절이다.
- 표시 컴포넌트의 `castStaticShadow`는 빛을 가리도록 굽는 타입에서만 켠다(`FoliageTypeValues::OccludesBakedLight`). `FoliageWorldSubsystem`은 인스턴스를 놓을 때마다 칸, 타입, 조각의 번호를 `BakedInstanceOrigin`으로 적는다. 렌더 장면이 그것으로 구운 자료의 항목을 찾고, 없으면 이동 물체의 그림자로 그린다. 칠한 뒤에는 묶음이 한 Tick 동안 그대로일 때 자리의 해시를 적는다. 규칙은 Ignis 14.8.12절이다.

`FoliageTools`의 `FoliageInstanceSource`가 저장한 식생을 굽기에 낸다. 모듈이 `LevelAssetsEditor`의 등록부(`SavedInstanceSourceRegistry`)에 `FoliageCellComponent`의 소스로 올린다. Ignis는 식생을 모르고, 게임에 들어가는 `Foliage`는 Ignis를 모른다.

- 표시 컴포넌트가 아니라 **저장한 자료**에서 값을 낸다. 표시 컴포넌트를 쓰면 품질 설정의 밀도 배율이 결과에 구워지고, 아직 읽지 못한 것이 빠진다.
- 묶음은 (타입, 메시 조각, 조각의 변환)마다 하나이고, 인스턴스의 번호는 식생 번호다. 메시가 빈 조각은 묶음이 없지만 번호는 차지한다. 결과의 키에 묶음의 자리는 쓰지 않는다. 정리(11.6절)가 자리를 바꾼다.
- 타입을 읽는 일은 화면과 한 벌이다. `FoliageInstanceLook::Read`가 `FoliageTypeValues`의 답을 공개한다. 식생의 자리에 조각을 놓는 식도 하나다(`FoliagePlacedInstance::ToTransform`, `FoliageMeshPiece::Place`).
- 타입은 에디터 패키지에서 읽으므로 저장하지 않은 편집도 들어간다. 저장하지 않은 충돌 설정도 밀도 배율을 따르는지를 바꾼다.
- **묶음은 빼지 않고 깃발로 알린다.** 굽는 것은 Static이고, `castShadow`와 `castStaticShadow`가 켜져 있고, 게임이 없애지 않는 타입이다. 밀도 배율을 실제로 따르는 타입(`FoliageTypeValues::ScalesDensity`)과 `enableDiscardOnLoad`인 타입은 굽지 않는다. 구우면 나무 없는 그늘이 남는다. UE에는 없는 규칙이다.
- 볼륨 라이트맵의 벽돌은 그림자를 드리우는 것 둘레에서 잘게 나뉜다. 풀처럼 작은 타입은 `castStaticShadow`를 끄면 굽기에서 빠진다.
- 메시가 없거나 값이 틀리거나 열지 못하는 타입은 Warning을 남기고 그 타입만 뺀다. Actor를 놓는 타입은 묶음이 없다. 놓은 Actor가 저장되어 있다.

인스턴스 100만 개의 추출 시간, 장면 파일의 크기, 워커의 메모리는 아직 재지 않았다(Ignis 14.8.11절의 측정표).

## 8.10 시험

| 단계 | 시험 |
|---|---|
| FL1a | 플러그인을 켜면 타입과 Subsystem과 쿠커가 있고 끄면 없음, 타입의 기본값, 틀린 값, 쿠킹 왕복, 메시와 재질이 게임 패키지에 실림(전용 서버 포함) |
| FL1b | 자료를 바꾸는 함수와 번호 규칙, 할당 실패 때 그대로임, 저장 형식의 왕복과 같은 byte, 손상된 입력(잘림, 순서, 번호, 유한하지 않은 값, 남는 byte), 인스턴스를 모두 지운 칸이 번호를 다시 쓰지 않음, 행이 없는 칸, 레벨 저장과 열기, 지우고 되돌릴 때 쓰는 데이터 왕복(에디터의 되돌리기는 FL3의 시험이 본다), Tryout 복제, 다른 레벨의 바닥, 레벨 복제 뒤 바닥이 사본을 가리킴, prefab에 넣기가 거절됨 |
| FL1c | 묶음마다 컴포넌트의 수와 값, 65,536개 경계, 타입이 늦게 준비됨, 준비되기 전에 등록이 풀림, 타입을 다시 저장함, 지워진 타입, 표시 액터가 저장되지 않음, 칸을 지우고 되돌려도 경고가 없음, 옮긴 칸, 충돌 있는 묶음이 한도와 상관없이 먼저 생김, 배율마다 남는 인스턴스와 하나를 지웠을 때 나머지(남는 것과 난수)가 그대로임, 없앤 나무가 배율을 바꿔도 돌아오지 않음, 배율이 충돌 있는 타입에 듣지 않음 |
| FL1d | 편집과 쿠킹의 인스턴스와 난수가 같음, 서버 프로필, 빈 타입, 빈 칸, 키가 따르는 것(타입의 수정)과 따르지 않는 것, 게임 패키지에 편집 자료가 없음, 스트리밍 셀에 칸이 하나씩 들어감, 메시를 바꾸고 다시 저장하면 크기가 따름, 손상된 행 |
| FL1e | 나무마다 navmesh에 구멍이 남, 하나를 지우면 그 자리만 다시 만듦, 막지 않는 타입은 들어가지 않음 |

플러그인을 끈 프로젝트의 레벨은 BS15의 시험이 다른 타입으로 이미 본다. 식생의 레벨로 한 번 더 본다.

첫 전체 시험에서 나온 결함과 그것을 잡는 시험이다. "처음부터"는 고치기 전의 첫 실행에서 실패했다는 뜻이고, "새로"는 첫 실행이 놓쳐 더한 것이다. 처음 여섯은 고친 것을 하나씩 되돌려 그 시험이 실패하는 것을 확인했다.

| 결함 | 잡는 시험 | 언제 |
|---|---|---|
| 지우기로 한 칸이 정리 전까지 목록에 남음 | `FoliageTools_DestroyedCellsAreGoneAtOnce` | 새로 |
| 지우기로 한 칸을 새 식생의 칸으로 고름 | `FoliageTools_CellChoiceSkipsMovedAndPicksSmallestEntity` | 처음부터 |
| 지우기로 한 Actor를 식생으로 넣음 | `FoliageTools_IncludePicksExactClassAndMakesCells`에 더한 검사 | 새로 |
| Tryout으로 옮긴 칸에 없는 바닥 표의 번호가 남음 | `FoliageTools_CellIsCopiedToTryout` | 처음부터 |
| 구워 넣는 레벨의 키가 식생 타입을 따르지 않음 | `FoliageTools_CookKeyFollowsTypes` | 처음부터 |
| 타입을 읽는 동안 표시가 한 Tick 먼저 그만둠 | `Foliage_DisplayReadsNoTypeOfEmptyBlock` 등 아홉 | 처음부터 |
| 편집기가 연 레벨(주 Level)에 칠할 수 없음 | `FoliageEditor_PlantsGoToTheOpenLevel`(새로), `FoliageEditor_ModePaintsFromTheViewport` 등 | 처음부터 |
| 팔레트가 저장되지 않는 영구 Level에 생김 | `FoliageEditor_OpeningAStaleLevelChangesNothing` | 처음부터 |
| 타입의 클래스를 바꿔도 놓인 Actor를 다시 만들지 못함(에셋의 접근 범위 안에서 World를 고침) | `FoliageEditor_EditingTheClassRenewsActors` 등 여섯 | 처음부터 |
| 지운 뒤에도 Remove 단추가 켜져 있음 | `FoliageEditor_PanelCommandsFollowTheSelection` | 처음부터 |
| 쓰지 않는 물리 값이 세부 정보에 보임 | `FoliageEditor_AssetWindowSortsTheDetails`, `FoliageEditor_DetailsShowReapplyChecks` | 처음부터 |

## 8.11 정하지 못한 것

- 레벨을 저장할 때 식생 메시의 원본을 읽는 시간. FL1의 빌드가 끝나면 잰다. 크면 이미 읽은 메시의 상자를 쓴다. 그러면 LOD 0을 줄이는 메시만 저장한 때에 따라 행이 조금 달라진다(월드 스트리밍 2.5.1절).
- 묶음을 만드는 일을 워커로 옮길지. FL1c가 끝나면 재고 정한다.
- 쿠킹한 자료를 컴포넌트를 만든 뒤에도 들고 있다. 배율이 듣지 않는 타입은 놓아도 되는지 FL1c에서 잰다.
- UE의 `foliage.MaxEndCullDistance`, `foliage.LODDistanceScale`. 쓰는 곳이 생기면 더한다.
