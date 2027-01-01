# Rocks 지형(Terrain) — 14. 칠 layer 머티리얼과 그 기반(TNR1c·TN5 세부)

[목차](README.ko.md)

상태: 설계 리뷰 반영(2026-12-22, 개정 106). 단계마다 착수할 때 세부를 확정한다.

## 14.1 목표와 범위

칠 layer를 섞는 지형 머티리얼(3.4절)과 구멍(3.5절)을 만든다. 이를 위해 Rocks에 없는 기반 넷을 **공용 기능**으로 먼저 둔다. 지형만 쓰는 우회로를 만들지 않는다(3.11절).

| 기반 | 지금 | 쓰는 곳 |
| --- | --- | --- |
| 런타임 머티리얼 instance를 World 컴포넌트가 그리기 | 렌더 캐시가 `AssetId`로만 찾는다(`MaterialRenderCache`). 값 테이블 `DynamicMaterialInstance`는 UI만 쓴다 | 지형 component, 메시·데칼 등 머티리얼을 갖는 모든 컴포넌트 |
| 파생 에셋(다른 에셋과 짧은 값에서 만드는 에셋) | 쿠킹·에디터 원천은 디스크 패키지만 받는다. 머티리얼 쿠킹은 패키지의 대표 에셋만 본다(`MaterialCookProcessor::Run` — `FindChild(package, "")`) | 지형 조합 머티리얼, 이후 같은 성격의 파생물 |
| 모듈이 머티리얼 노드와 lowering을 등록 | 스펙(머티리얼 19.7절)에만 있다. lowering 테이블은 컴파일러 안에 고정이다 | 지형 노드, MaterialX 등 플러그인 노드 |
| layer weight 정적 파라미터 | 정적 값 종류가 Bool·ComponentMask 둘이다(`MaterialStaticParameterKind`) | 지형 노드 |

## 14.2 UE 5.8 근거

- 조합 키: 머티리얼 경로 + 내림차순으로 정렬한 `_<layer 이름><weightmap 번호>`, 모바일이면 `M`(`L/Private/LandscapeEdit.cpp` `GetLayerAllocationKey`). 이름이 없는 layer는 뺀다.
- 조합 instance(`GetCombinationMaterial`): 부모는 지형 머티리얼이고, 구멍을 칠한 component는 구멍 머티리얼이다. 구멍이 있는데 구멍 머티리얼이 없고 지형 머티리얼이 Opaque면 Masked로 덮는다. **이 경우에만** 특수 엔진 머티리얼이면 instance를 만들지 않고 사용자에게 알린다(`:589–607`). 정적 파라미터는 (layer 이름, weightmap 번호)다.
- component instance(`UpdateMaterialInstances_Internal`): `LayerMask_<이름>`(vector — channel 하나만 1), `Weightmap<i>`, `Heightmap`.
- LOD별 머티리얼: LOD 0 덮어쓰기는 기본과 같은 모든 LOD에 적용되고, `LODIndexToMaterialIndex`는 앞 번호로 되돌아가지 않는다(`:659–790`). Rocks 3.10.1절 규칙과 같다.
- weight 번역(`HLSLMaterialTranslator.cpp:9032–9103` `StaticTerrainLayerWeight`): 이름이 같은 항목마다 `dot(Sample(Weightmap<i>, UV 3), LayerMask_<이름>)`을 더하고, 항목이 둘 이상이면 0..1로 자른다. **항목이 없으면 "layer 없음"이다.** 노드가 준 기본값은 항목이 없고 미리보기 머티리얼(`IsPreview`)일 때만 쓴다. 두 파라미터는 전역 owner를 쓴다.
- 조합의 머티리얼 resource가 스스로 지형 사용 마커를 세우고, 스켈레탈·입자·스플라인 등 다른 정점 입력은 끈다(`LandscapeRender.cpp:3926–3965`).

## 14.3 결정

| 번호 | 결정 | 버린 안과 까닭 |
| --- | --- | --- |
| TND-M1 | **조합 머티리얼은 파생 에셋이다.** id는 (생성기 이름, 부모 id, 정규형 조합 값)의 해시라 어디서 만들어도 같다. 쿠킹·셰이더 묶음·렌더 캐시·로드가 지금의 `AssetId` 길을 쓴다. 레벨과 스트리밍 셀이 조합을 공유한다 | UE처럼 레벨 하위 객체: 쿠킹·셰이더 묶음·에디터 원천의 키가 모두 에셋 단위라 네 곳에 하위 객체 길을 새로 두어야 하고, 레벨마다 같은 셰이더 데이터를 따로 싣는다. 부모 머티리얼이 모든 조합을 갖기: 한 레벨만 열어도 모든 레벨의 조합이 상주하고, 조합이 하나 늘 때마다 부모와 그 사용자가 모두 바뀐다 |
| TND-M2 | **component 값은 런타임 instance다**(저장하지 않는다). 조합 에셋을 부모로 `DynamicMaterialInstance`를 만들고 weightmap 텍스처와 channel mask를 넣는다 | 에셋 instance: weightmap은 에셋이 아닌 삽입 텍스처라(9.4절) 에셋이 가리킬 수 없다 |
| TND-M3 | `useDynamicMaterialInstance`는 값 바꾸기 API를 여는 마커로 둔다. 만드는 instance는 같다 | UE는 끄면 상수 instance를 쓴다. Rocks는 어느 쪽이든 런타임 instance라 한 단계가 준다 |
| TND-M4 | 지형 노드는 Developer 모듈 `TerrainMaterial`이 등록한다. layer weight 번역은 컴파일러의 공용 함수로 둔다 | 컴파일러에 지형 노드를 넣기: 엔진 층에는 핵심만 둔다(머티리얼 MD14) |
| TND-M5 | 구멍 규칙은 조합을 고를 때 적용하고, 렌더 값의 `holeMaterial` 칸은 없앤다 | 칸 유지: 렌더러가 그 칸이 있으면 모든 LOD에 하나만 쓰므로(`RenderTerrainTable::ChooseMaterial`) LOD별 구멍 조합을 만드는 UE와 다르다 |
| TND-M6 | 부모 머티리얼에는 `Terrain` 사용 대상을 유도하지 않는다. 직접 그려지는 것은 조합이다 | 부모에도 유도: 그리지 않는 셰이더를 컴파일한다. 조합이 하나도 없는(칠하지 않은) component도 빈 조합을 쓴다 |

UE와 다른 점은 저장 위치(TND-M1–M3)와 렌더 값 모양(TND-M5)뿐이다. 조합 키, 정적 파라미터, 섞는 식, 구멍 규칙은 같다.

## 14.4 런타임 머티리얼 instance(TNR1c)

- **등록.** `RenderSceneConnection`에 만들기·갱신·해제를 둔다. 부모는 지금의 캐시로 요청하고, 부모가 Ready가 되면 평탄화한 파라미터 테이블로 `DynamicMaterialInstance`를 만든다. 렌더 연결이 없으면(전용 서버) null handle과 성공이다.
- **머티리얼을 가리키는 값.** 메시·데칼·지형 접점이 받는 머티리얼을 `AssetId` 하나에서 "에셋 또는 런타임 instance"인 값 `SceneMaterialRef`로 넓힌다. packet은 이미 `RenderMaterialId`를 쓰므로 늘지 않는다.
- **텍스처 칸.** 만들 때 부모의 텍스처 파라미터마다 런타임 칸 하나를 예약하고, 그 뒤 수는 바꾸지 않는다(`RenderMaterialTable::Update`는 수가 다르면 거부한다). 칸에는 텍스처 에셋이나 삽입 텍스처를 넣는다.
- **값 사본.** 렌더러는 `parameters`를 빌려 읽는다(`RenderMaterialDesc.h`). `DynamicMaterialInstance`를 제자리에서 고치면 두 스레드가 같은 메모리를 읽고 쓰므로, 보내는 값은 판마다 바꾸지 않는 사본이다. 사본은 다음 판이 적용되고 GPU가 끝난 뒤 놓는다. packet이 거부되면 그 판은 보내지 않은 것으로 되돌린다.
- **수명.** instance는 자기 제거가 렌더러에서 끝날 때까지 부모 머티리얼, 텍스처, subsurface profile, SVT의 사용자다. 삽입 텍스처의 회수 판정(`IsTerrainTextureSent`)은 런타임 머티리얼이 보낸 참조까지 본다.
- **부모 Ready 전의 값.** 이름과 함께 보관했다가 Ready 때 넣는다. 없는 이름은 그때 Warning이다. Ready 뒤에는 바로 `NotFound`를 돌려준다.
- **부모가 바뀔 때.** 런타임 머티리얼의 부모는 바꾸지 않는다(UE `UMaterialInstanceDynamic`과 같다). 다른 부모가 필요하면 새로 만들어 값을 옮기고, 준비되면 컴포넌트가 가리키는 것을 바꾼다. 같은 에셋을 실행 중에 다시 읽는 길은 지금 엔진에 없다(`AssetManager`는 상주 에셋을 바꾸지 않고 `MaterialRenderCache`도 다시 풀지 않는다). 머티리얼 hot reload(MS5, 머티리얼 11.5절)가 그 길을 만들 때 런타임 머티리얼도 같은 통지로 다시 만든다. 값은 World가 이름·키로 갖고 있으므로 그대로 다시 적용된다.
- **World API.** `MeshComponent`에 UE `CreateDynamicMaterialInstance`·`SetScalarParameterValueOnMaterials`·`SetVectorParameterValueOnMaterials`에 대응하는 함수를 둔다.

### 14.4.1 TNR1c1 세부(2026-12-22, 개정 108)

이름은 런타임 머티리얼(`RuntimeMaterial`)이다(UE `UMaterialInstanceDynamic`). 값과 렌더 쪽 사본을 나눈다.

| 타입 | 자리 | 하는 일 |
| --- | --- | --- |
| `RuntimeMaterialId`, `SceneMaterialRef` | World `World/Materials/SceneMaterialRef.h` | 런타임 머티리얼 번호, "에셋 또는 런타임 머티리얼" 값. `AssetId`에서 암시로 만들 수 있어 지금 쓰는 자리는 그대로다 |
| `RuntimeMaterialStore` | WorldIntegration `Materials/` | World마다 하나. 부모 에셋, 사용자 수, 이름·키로 적은 값, 판 번호. 렌더를 모른다 |
| `RuntimeMaterialRenderCache` | WorldIntegration `Materials/` | 연결마다 하나. 부모를 잡고 `DynamicMaterialInstance`를 만들고, 보낼 값 사본과 텍스처 사용자를 관리한다. `MaterialRenderCache`와 같은 모양(`Acquire`·`Release`·`Find`) |

- **값은 연결보다 오래 산다.** 렌더 연결이 World보다 늦게 붙거나 다시 붙을 수 있다. 값이 연결에 있으면 그때 사라진다. 그래서 `RuntimeMaterialStore`는 연결이 없어도 만들기와 값 바꾸기를 받는다. 전용 서버에서도 같은 코드가 돌고, 렌더 쪽 일은 없다. 14.4의 "연결이 없으면 null handle"을 대신한다.
- **번호의 범위.** `RuntimeMaterialId`는 slot, 세대와 store 번호(프로세스 안에서 겹치지 않는다)를 갖는다. 다른 World의 번호는 그 World의 입구(`RenderMaterialScene`, 메시 component, 지형 접점)가 `NotFound`로 거부한다. 연결은 붙은 World를 모두 알아서 가리지 못한다. 어느 World도 모르는 번호면 연결이 `NotFound`를 돌려주고 기본 머티리얼로 그린다.
- **연결의 key.** `RenderSceneConnection`의 머티리얼 테이블 key를 `SceneMaterialRef`로 바꾼다. 추가·제거·사용자 수·marker 규칙은 에셋과 같은 코드를 쓴다. 프로파일과 SVT는 부모의 목록을 그대로 쓴다.
- **값 바꾸기.** `BuildFrame` 첫머리에서 store의 판 번호가 달라진 항목만 새 값 사본을 만든다. 렌더러에 이미 추가된 머티리얼이면 `SceneChangeList::materialUpdates`로 첫 packet에 싣는다. 컴포넌트는 다시 보내지 않는다.
- **값 사본의 수명.** 렌더러는 파라미터 값의 사본을 갖는다(렌더러 45.2.11, 개정 641). 렌더러가 갱신을 적용하지 못해도(메모리 부족) 놓은 값을 읽지 않는다. packet과 artifact·텍스처는 빌리므로, 받아들여진 사본은 다음 사본이 받아들여지고 그 뒤의 lane marker가 도달할 때 놓는다. marker를 걸지 못하면 다음 `Commit`에서 다시 건다. lane이 끝났을 때만 바로 놓는다. 보낸 적 없는 사본은 바로 놓는다. 거부된 packet의 사본은 보낸 적 없는 것으로 본다. 사본은 자기가 가리키는 텍스처 에셋의 사용자를 갖는다.
- **텍스처 칸.** 부모의 텍스처 파라미터마다 런타임 칸 하나를 부모 테이블 뒤에 붙인다. 값이 없는 칸은 비워 두고 파라미터는 부모 칸을 그대로 가리킨다. 값은 텍스처 에셋, 삽입 텍스처(lane handle), 없음이다. 처음에는 정한 텍스처가 모두 읽힐 때까지 추가하지 않는다(에셋 머티리얼과 같다).
  - 준비된 뒤 다른 에셋으로 바꾸면, 새 텍스처가 읽힐 때까지 그 칸만 앞 텍스처를 쓴다. 다른 값은 기다리지 않는다. 읽기나 GPU 업로드에 실패하면 Warning을 남기고 앞 텍스처를 쓴다. 올리는 중(Uploading)에도 바꾸지 않는다. 먼저 바꿨다가 업로드가 실패하면 렌더러가 머티리얼 전체를 그리지 않기 때문이다.
  - 앞 텍스처가 삽입 텍스처면 이 규칙을 쓰지 않는다. 새 에셋이 준비될 때까지, 그리고 실패하면 부모 텍스처를 그린다. 주인이 값을 바꾼 뒤 옛 텍스처를 바로 놓을 수 있기 때문이다(개정 290 — UI 렌더 타깃).
  - 셰이더가 기대하는 차원(artifact의 텍스처 종류)과 다르면 Error를 남기고 앞 텍스처를 쓴다. 삽입 텍스처는 2D다.
  - 삽입 텍스처를 회수하기 전에 저장소의 값과 렌더 사본이 아직 가리키는지 둘 다 `UsesLaneTexture`로 묻는다(14.4.2).
- **준비 전의 값.** 부모가 준비되기 전에는 이름과 종류를 확인할 수 없으므로 적어 두기만 한다. 준비될 때 없는 이름이나 다른 종류는 값마다 Warning을 한 번 남긴다. 준비된 뒤에는 `RuntimeMaterialRenderCache::Check`가 바로 `NotFound`·`TypeMismatch`를 알려 준다(TNR1c2의 World 접점이 `Set*`에서 부른다).
- **부모와 텍스처의 새 판(개정 257).** 부모 머티리얼이나 값으로 정한 텍스처를 고쳐 저장하면([RocksStrata 49장](../RocksStrata/49-AssetRefresh.ko.md)) 연결이 `NoteRefreshed`로 알리고, 다음 `Update`가 새 판으로 사본을 다시 만든다. 부모 테이블이 달라져도 텍스처 칸은 같은 파라미터(키)를 따라간다. 부모가 바뀐 런타임 머티리얼은 같은 렌더 id로 통째 교체(`materialReplaces`)하고, 텍스처만 바뀌면 값 교체(`materialUpdates`)다. 앞 사본이 옛 판의 artifact와 텍스처를 빌리므로, 렌더러가 새 사본을 받기 전에는 연결이 옛 판을 놓지 않는다. 실패했던 부모를 고치면 런타임 머티리얼도 살아나고, 그것을 기본 머티리얼로 그리던 메시 section과 지형을 다시 보낸다. 새 텍스처의 차원을 셰이더가 읽지 못하면 Warning을 남기고 부모 텍스처로 그린다.
  - **교체를 기다리는 동안의 값(개정 290).** 새 판이나 그 SVT가 준비되지 않아 교체를 이번 packet에 싣지 못하면, 바뀐 값은 렌더러에 있는 옛 판의 배치로 보낸다(`PrepareHeldValues`·`MarkHeldValuesSent`). 캐시는 렌더러가 받은 배치(부모 테이블과 텍스처 칸)를 교체가 받아들여질 때까지 남긴다. profile·SVT id는 연결이 추가·교체 때 적어 둔 것을 싣는다. 그 id의 제거는 교체를 기다린다. 그래서 삽입 텍스처를 바꾼 값이 교체 때문에 늦어지지 않는다. 새 판의 사본을 만들 메모리가 없는 동안만 다음 프레임으로 미룬다.
- **이름과 키.** 이름으로 적은 값과 키로 적은 값이 같은 파라미터를 가리키면 마지막에 적은 쪽이 이긴다.
- **메모리 부족.** 사본을 만들거나 텍스처를 잡다가 할당에 실패하면 Failed로 굳히지 않는다. Error를 한 번 남기고 앞 사본으로 그리며 프레임마다 다시 한다.
- **실패.** 부모가 Failed면 런타임 머티리얼도 Failed이고, 쓰는 쪽은 에셋이 실패했을 때처럼 엔진 기본 머티리얼로 그린다.
- **남은 것.** SVT 파라미터의 값 바꾸기는 렌더러 SVT 사용자를 실행 중에 바꾸는 규칙이 더 필요하다. 지금은 값 API가 없고 머티리얼 MS12의 후속으로 둔다.

**렌더러의 머티리얼 갱신 비용(TNR1c0 — 먼저 한다).** 지금은 머티리얼 하나의 값만 바뀌어도 전역 `materialRevision_`이 올라 모든 장면의 행을 다시 만들고(`Renderer::ApplyMaterialChanges`) 그림자 캐시가 모두 무효가 된다. component마다 instance를 두면 견딜 수 없다.
- revision을 **구조**(artifact, 그리기 판정)와 **값**으로 나눈다. 값만 바뀐 머티리얼은 상수 버퍼와 묶기만 갱신한다.
- 그림자는 그 머티리얼이 Masked이거나 정점을 옮길 때만 값 변화를 본다. 그런 머티리얼을 쓰는 그림자 항목만 무효로 만든다.
- 머티리얼의 GPU 자원은 slot 번호로 찾는다(지금은 선형 검색).
- weightmap 내용이 바뀌면, 고른 조합의 그림자가 머티리얼 셰이더를 쓸 때(Masked·정점 이동)만 그 component 값을 다시 보낸다. 값 교체가 행 revision을 올려 그림자 항목이 무효가 된다. 구멍을 칠하면 그림자도 뚫려야 한다. (TN5e2가 바꿈: component를 다시 보내는 대신 머티리얼에 내용의 번호를 둔다. 렌더러 개정 650.)
- 세부는 렌더러 45.2.11이다.

### 14.4.2 TNR1c2 세부(2026-12-22, 개정 109, 리뷰 반영 111)

메시 component와 지형 접점이 런타임 머티리얼을 받는다. World 쪽 창구는 하나다.

| 타입 | 자리 | 하는 일 |
| --- | --- | --- |
| `RenderMaterialScene` | World `World/Materials/RenderMaterialScene.h` | 만들기·사용자·값·읽기. 파라미터는 `Name`으로만 가리킨다. `World::SetRenderMaterialScene`으로 꽂는다(`RenderTerrainScene`과 같은 규칙) |
| `RuntimeMaterialScene` | WorldIntegration `Materials/` | 그 구현. `RenderSceneSubsystem`이 하나 갖는다. 값은 `RuntimeMaterialStore`에 적고, 이름 확인과 부모 값은 연결의 `RuntimeMaterialRenderCache`에 묻는다 |

함수 호출·레이어 scope의 파라미터는 `RuntimeMaterialStore`를 직접 쓴다(키 타입이 MaterialSchema에 있어 World가 모른다).

- **값 바꾸기.** `SetScalar`·`SetVector`·`SetDoubleVector`·`SetBool`·`SetTexture`(에셋)·`SetInsertedTexture`(지형 접점이 만든 텍스처)다. 부모가 준비된 뒤 없는 이름은 `NotFound`, 다른 종류는 `TypeMismatch`이고 값을 적지 않는다. UE는 조용히 적어 둔다.
- **없어도 되는 값.** 한 값을 여러 머티리얼에 뿌리는 쪽은 `RuntimeMaterialMissing::Ignore`로 부른다. 그 이름이 없는 머티리얼에서는 경고 없이 빠진다. `MeshComponent`의 `…OnMaterials`와 지형 값 API(TN5f)가 쓴다.
- **읽기.** `GetScalar`·`GetVector`·`GetTexture`는 바꾼 값, 없으면 부모 값이다(UE `K2_Get…ParameterValue`). 부모를 알면 실제로 그려지는 값을 읽는다: 이름과 키로 함께 적었으면 마지막 값이고, 없는 이름이나 다른 종류라 버린 값은 읽히지 않는다. 부모를 모르면 이름으로 적은 값을 그대로 읽고, 그것도 없으면 `NotReady`다.
- **부모를 아는 때.** 장면이 그 런타임 머티리얼을 아직 그리지 않아도(만든 직후의 첫 프레임) 부모 에셋이 준비됐으면 그 파라미터 테이블로 확인한다. 이름·키로 번호를 찾는 규칙은 `material::FindMaterialParameter` 하나다.
- **삽입 텍스처의 수명.** `RemoveTexture`한 텍스처는 저장소의 값과 렌더러에 간 사본이 모두 놓을 때까지 회수하지 않는다. 회수할 자리는 `AddTexture`가 미리 두어 `RemoveTexture`가 텍스처를 앞당겨 회수하는 일이 없다. 연결이 떨어지면 삽입 텍스처가 모두 사라지므로 그것을 가리키던 값도 지운다(부모 텍스처로 돌아간다). 새 연결에 다시 만든 쪽이 다시 정한다.

**`MeshComponent`.**

| 함수 | UE | 규칙 |
| --- | --- | --- |
| `SetRuntimeMaterial(slot, id)` | `SetMaterial(slot, MID)` | 사용자를 하나 잡는다. slot의 override는 런타임 머티리얼의 부모가 된다. 그래서 물리 재질은 지금의 길로 부모에서 읽는다. 여러 component가 하나를 함께 쓸 수 있다 |
| `CreateRuntimeMaterial(slot, source)` | `CreateDynamicMaterialInstance` | source가 있으면 먼저 `SetMaterial`이다. 이미 런타임 머티리얼이면 그것을 돌려준다. 아니면 지금 머티리얼(override, 메시 slot 순)을 부모로 만든다. 머티리얼이 없으면 `NotFound` |
| `SetScalarOnMaterials`·`SetVectorOnMaterials` | `Set…ParameterValueOnMaterials` | 그 이름이 있는 slot만 런타임 머티리얼로 바꾸고 값을 넣는다. 아직 준비되지 않아 모르는 slot은 만들고 "없어도 되는 값"으로 넣는다. 메시를 읽기 전이라 slot을 모르면 `NotReady` |
| `RenderMaterial(slot)` | `GetMaterial` | 런타임 머티리얼 → override → 메시 slot. 정적·skinned가 함께 쓴다(`RenderMaterialAsset` 둘을 대신한다) |

- `SetMaterial`은 그 slot의 런타임 머티리얼을 놓는다(같은 에셋이어도).
- 런타임 머티리얼을 둘 수 있는 slot은 `ComponentMaterialSlotCount`(64)까지다(`SetMaterial`과 같다). 밖이면 만들지 않고 `CapacityExceeded`다.
- `CreateRuntimeMaterial`의 source로 바꾼 override는 그 뒤에 실패해도 남는다(UE와 같다). 장면이 없어 `NotReady`일 때도 그렇다. 그래서 창 없는 도구가 연 World에서도 construction이 고른 머티리얼을 볼 수 있다.
- `…OnMaterials`는 메시 slot을 모르면 override가 있어도 `NotReady`다. slot overlay 머티리얼에는 넣지 않는다(UE는 넣는다). overlay가 런타임 머티리얼을 받는 단계에서 더한다.
- 등록된 동안만 받는다(`NotReady`). 사용자는 등록 해제 때 놓는다. 등록 해제는 component의 끝이라 새지 않는다.
- 런타임 머티리얼은 저장하지 않는다. 저장, 레벨 복제, 스크립트 재생성 뒤에는 부모 override만 남는다.
- slot이 가리키는 머티리얼이 바뀌면 Render 상태를 다시 만든다. 값만 바뀌면 아무것도 다시 보내지 않는다.
- 광원 함수, 구름, 이종 볼륨 component의 머티리얼은 아직 에셋만이다. 연결은 이미 `SceneMaterialRef`를 받으므로 그 component를 고치는 단계에서 더한다.

**지형 접점.** `RenderTerrainScene::AddComponent`·`UpdateComponent`의 머티리얼을 `SceneMaterialRef`로 바꾼다. 지형 component가 런타임 머티리얼을 만드는 것은 TN5e2다.

**마커 할당 실패.** packet은 받아들여졌는데 lane 마커를 걸지 못하면 메시·머티리얼·텍스처·값 사본을 모두 그대로 두고 다음 `Commit`에서 다시 건다(TNR1c2 전에는 메시·머티리얼·텍스처를 바로 놓았다. 렌더 lane이 아직 읽을 수 있다). lane이 멈췄을 때만 바로 놓는다.

**시험.** `MeshComponent`: 만들기·다시 만들기·`SetMaterial`로 놓기·파괴로 놓기·오류. 장면: 같은 부모 둘이 다른 값, 값만 바꾼 프레임의 인스턴스 추가 0·값 교체 1, 삽입 텍스처 회수 순서, 연결을 다시 붙이기, 지형 component가 런타임 머티리얼을 보냄. Sandbox: 머티리얼 쇼케이스를 `--showcase-focus MI_GlossyPlastic --showcase-focus-recolor`로 띄우면 빨강 인스턴스 구체가 런타임 머티리얼로 초록이 된다. 엔진 host 화면 시험이 덮지 않은 빨강과 덮은 초록을 둘 다 잰다. 두 머티리얼의 부모는 같다.

## 14.5 파생 에셋(에셋 시스템)

파생 에셋의 설계는 [에셋 시스템 24장](../AssetSystem/24-DerivedAssets.ko.md)에 있다. 레시피와 id, 저장 태그, 생성기, 색인의 가상 항목, 쿠킹, 패키지 만들기, 에디터의 저장하지 않은 레시피, 게임을 거기서 정한다. 이 절은 지형이 쓰는 생성기만 적는다.

### 14.5.1 지형 조합 생성기(TN5d1)

`TerrainMaterialCombination`(모듈 TerrainMaterial)이 생성기 `TerrainMaterial`이다. 원본은 지형 머티리얼(`MaterialBase`)이고, 값은 어느 layer가 몇 번 weightmap에 있는지다.

- **값.** `<번호>:<layer 이름>`을 쉼표로 잇는다. 예: `0:grass,1:rock`. 이름은 14.6.2절 키와 같은 규칙으로 소문자화하고, 이름 byte 순으로 둔다. 이름의 `%`, `,`, 제어 문자는 `%` 뒤 16진 두 자리로 적는다. 같은 이름이 다른 번호로 둘이면 번호 순으로 둘 다 적고(weight는 UE처럼 더해진다, 14.6.2절), 이름과 번호가 모두 같으면 하나로 줄인다. 구멍 마커 `holes`가 있으면 맨 앞 항목이다. 예: `holes,0:grass,1:hole`(14.7.1절). 같은 자리에 `polyte`가 있으면 Polyte 메시의 조합이다([16.5절](16-PolyteTerrain.ko.md)). 둘은 함께 있지 않다. 빈 목록은 빈 글이다. 칠한 layer가 없는 지형도 지형 정점 입력을 가진 조합이 필요하다.
- **항목.** 타입은 `MaterialInstance`다. 의존은 원본(Hard·Build)과, 목록이 비지 않으면 빈 weightmap 텍스처(Hard)다. 태그는 `Material.StaticVariant`다.
- **만들기.** `parent`에 원본을 넣고 `staticLayerWeights`를 채운다. `traitOverrides`에는 정점 입력 `Terrain`을 더하고 메시와 입자의 정점 입력을 모두 뺀다. Polyte 조합(16.5절)은 `Polyte`를 더하고 `Terrain`까지 뺀다. 그 뒤 `SyncMaterialInstanceReferences`를 부른다. 원본이 `MaterialBase`가 아니면 TypeMismatch다.
- 메시와 입자 정점 입력의 이름은 `MeshVertexInputNames`와 `PlumeVertexInputNames`(MaterialSchema) 한 곳에 둔다.
- 부모가 자기 layer 목록을 가진 instance여도 조합의 목록이 통째로 대신한다. 다만 빈 목록은 "부모 목록을 쓴다"는 뜻이므로, 부모에 목록이 있는데 칠한 layer가 없는 지형에서는 부모의 목록이 쓰인다. UE에서 그런 부모를 만드는 화면은 없고 Rocks도 두지 않는다.
- 지형 쪽 encoder `EncodeTerrainMaterialCombination(목록, 글)`은 Runtime `Terrain`에 둔다. 조합을 고르는 쪽(TN5e1)과 생성기가 같은 함수를 쓴다.

## 14.6 노드 등록과 layer weight(머티리얼 시스템)

- **등록 테이블 하나.** `RegisterMaterialNode(정의 묶음, lowering 테이블, module lease)`를 구현한다(머티리얼 19.7절). 내장 노드도 같은 테이블에 등록한다. 번역 키, 설정 키, 에셋 참조 수집, 쿠킹 catalog, 에디터 catalog가 모두 이 테이블을 읽는다. 지금은 `MaterialTranslationKey.cpp:198`, `MaterialCookProcessor.cpp:1232`, `MaterialGraphReferences.cpp:150`이 내장 묶음만 돌아서, 그대로 두면 외부 노드의 lowering을 고쳐도 옛 셰이더를 다시 쓴다.
- **해제.** 등록이 바뀌면 revision이 오르고 만들어 둔 catalog를 버린다. 순서는 새 번역 막기 → 준비 스레드와 쿠킹 작업 비우기 → catalog 버리기 → lease 놓기다. 모듈이 없으면 그 노드는 모르는 노드이고 속성은 보존된다.
- **공개 lowering 문맥.** 외부 노드에 필요한 연산만 공개 interface로 낸다: 입력·속성 읽기, 산술, UV, 진단, 개수가 변하는 핀(LayerBlend), Material Attributes 만들기·기본값·섞기와 ShadingModel 섞기, 고르지 않은 입력을 번역하지 않는 늦은 입력(LayerSwitch), 사용자 출력(GrassOutput·PhysicalMaterialOutput).
- **정적 값.** `MaterialStaticLayerWeight{ layerName, weightmapIndex }` 목록을 번역 입력, `MaterialInstance` 정적 override, 번역 키에 더한다. 이름이 키인 별도 목록이고, 상속은 가장 가까운 instance의 목록 전체가 이긴다. 하나라도 있으면 static 변형이고 `Material.StaticVariant` 태그도 이 목록을 센다. 정적 값은 종류마다 자기 정규형으로 키에 쓰고 모르는 종류는 오류다(지금은 Bool이 아니면 모두 mask로 쓴다).
- **이름.** layer 이름은 대소문자를 구분하지 않는다(NamePool·UE FName과 같다). 키·레시피·파라미터 id에는 같은 규칙으로 소문자화한 byte를 쓴다.
- **번역 함수** `StaticLayerWeight(이름, 미리보기 weight)`(14.6.2절)의 결과는 "식" 또는 "layer 없음"이고 14.2절 규칙을 따른다. 미리보기 마커는 번역 입력이며 키에 들어간다.
- **만들어지는 파라미터.** `Weightmap<i>`·`LayerMask_<이름>`은 전역 scope이고 owner는 정해진 상수, `parameterId`는 이름에서 정해지는 고정 Guid다. 함수 호출 경로를 섞지 않는다. 그래서 머티리얼 함수 여럿이 같은 layer를 써도 파라미터는 하나다. `Weightmap<i>`의 기본값은 전용 빈 weightmap 텍스처다(UE `WeightMapPlaceholderTexture`. 엔진 기본 흰색을 쓰면 weight가 1이 된다). `LayerMask_*`의 기본값은 (1, 0, 0, 0)이다.
- **노드별 "layer 없음".**

| 노드 | 결과 |
| --- | --- |
| `Terrain.LayerSample` | 0 |
| `Terrain.LayerWeight` | Base 입력 |
| `Terrain.LayerSwitch` | LayerNotUsed 입력 |
| `Terrain.VisibilityMask` | 1 |
| `Terrain.LayerBlend` | 그 layer를 뺀다 |

- **LayerBlend.** 높이 섞기 weight는 `clamp(lerp(-1, 1, w) + h, 0.0001, 1)`이다. 합으로 다시 나누는 것은 weight가 있는 높이 섞기 layer가 하나라도 있을 때만이다. alpha 섞기 layer는 마지막에 순서대로 얹는다. Material Attributes는 기본값과의 차이를 더한다.
- **sampler.** 공유 Clamp sampler를 쓴다(14.6.2절). GL ES는 텍스처마다 결합 sampler를 쓰므로 slot이 줄지 않는다. 넘으면 쿠킹 오류다.

### 14.6.1 TN5a 세부(2026-12-22, 개정 112, 리뷰 반영 113)

**노드 라이브러리.** `MaterialNodeLibrary`(모듈 MaterialSchema)는 프로세스에 하나다. 등록 묶음을 mutex 아래에 두고, 읽는 쪽에는 바뀌지 않는 스냅숏을 준다.

- 묶음 `MaterialNodeGroup{ name, definitions, customOutputs, lowerings, lease }`. `lowerings`는 앞선 선언만 있는 `const MaterialLoweringTable*`이다. MaterialSchema는 lowering 코드를 모르고, 정의는 MaterialCompiler에 있다(머티리얼 3.2절).
- `MaterialNodeSnapshot{ revision, groups }`은 `SharedPtr<const …>`로 돌려준다. 첫 묶음은 늘 내장 정의(`BuiltinMaterialNodeGroups`)이고 `lowerings`가 null이다. 내장 lowering은 지금의 비공개 테이블을 그대로 쓴다. 스냅숏이 lease 사본을 쥐므로, 스냅숏이 살아 있는 동안 등록한 모듈의 정의와 코드가 내려가지 않는다.
- `Current() → Result<SharedPtr<const MaterialNodeSnapshot>>`는 지금 스냅숏이다. 등록과 해제는 `revision`을 올리고 만들어 둔 스냅숏을 놓는다. 다음 `Current()`가 새로 만든다. 그래서 해제는 할당하지 않고 실패하지 않으며, 할당 실패는 다음에 읽는 쪽이 받는다. 이미 받은 스냅숏은 그대로다.
- `Subscribe(listener)`로 revision이 바뀐 것을 알린다(부르는 스레드는 등록한 스레드). 스냅숏을 오래 쥐는 쪽(쿠킹 처리기, 머티리얼 에디터)이 쉬고 있을 때 놓는 자리다. 놓지 않으면 그 모듈의 lease가 남아 로더가 내리기를 끝내지 못한다.
- 등록은 `RegisterMaterialNodes(MaterialNodeModuleDesc) → Result<MaterialNodeRegistration>`(모듈 MaterialCompiler, `MaterialNodeModule.h`)이다. 돌려준 `MaterialNodeRegistration`은 이동만 되는 RAII이고, 없어질 때 묶음을 뺀다. 모듈은 Startup에서 등록하고 Shutdown에서 놓는다.
- 등록 검사(실패면 아무것도 바뀌지 않는다):
  - 정의마다 `MaterialNodeCatalog::Register`와 같은 검사. 같은 함수를 함께 쓴다.
  - 종류 이름이 이미 있으면 AlreadyExists(대소문자를 구분하지 않는다. 내장도 포함한다).
  - 상태가 Implemented인 정의에 lowering도 사용자 출력도 없거나, 둘이 함께 있거나, 정의에 없는 종류의 lowering·사용자 출력이 있으면 InvalidArgument.
  - 사용자 출력은 아래 "사용자 출력"의 규칙을 지킨다. 어기면 InvalidArgument, 이름이 다른 묶음이나 내장 출력과 겹치면 AlreadyExists.
  - 종류 이름의 접두사가 `Material.`이면 InvalidArgument(내장 전용).
  - 같은 종류의 lowering이 둘이거나 함수가 비었거나, `eagerInputs`가 정의의 정적 입력 핀이 아니거나 `lazyInputs` 없이 있으면 InvalidArgument.
- 모듈은 첫 쿠킹 pass 전에 등록을 끝낸다. 노드를 하나라도 등록하면 모든 머티리얼의 설정 키가 바뀐다. 그래서 머티리얼을 쿠킹하는 프로그램(에디터, Commandlet, `SandboxSource`)은 같은 모듈을 올려야 같은 키를 얻는다. 지형 모듈을 올리는 자리는 TN5c에서 정한다.
- 해제는 새로 시작하는 일만 막는다. 이미 스냅숏을 쥔 번역은 끝까지 옛 묶음으로 돈다. 14.6절의 "비우기"는 모듈 내리기를 시작한 쪽(ModuleLoader ML6)이 lease가 모두 돌아올 때까지 기다리는 것이다. 라이브러리는 기다리지 않는다.

**읽는 쪽.** 정의를 훑던 자리는 모두 스냅숏을 받는다. 저마다 `Current()`를 부르지 않는다.

| 자리 | 바꿈 |
| --- | --- |
| `MaterialCookCatalog` | 생성 때 스냅숏을 받아 쥔다(`Nodes()`). `Initialize`가 모든 묶음을 그 lease와 함께 두 도메인에 등록한다 |
| `MaterialTranslationKey` `WriteNodeTypes` | `desc.catalog->Nodes()` |
| `MaterialCookProcessor::WriteSettingsKey` | 이번 쿠킹 pass의 스냅숏(아래) |
| `CollectMaterialGraphReferences`, `MaterialCookSources::Gather` | 인자(문맥)에 `const MaterialNodeSnapshot&`를 더한다. 쿠킹은 catalog의 것, 에셋 hook·참조 동기화·에디터·임포터는 그 일을 시작할 때의 `Current()` 하나 |
| `MaterialTranslationInput`, 도달 판정의 입력 | `const MaterialNodeSnapshot* nodes`를 더한다. null이면 내장만 |
| 임포터(머티리얼, Unreal 교환 넷) | 임포트를 시작할 때 `Current()` |
| 머티리얼 에디터 `EnsureCatalog` | 아래 |

내장만 훑는 시험은 그대로 둔다.

**쿠킹 pass.** cookKey를 계산한 뒤 쿠킹하기 전에 등록이 바뀌면 옛 키 아래에 새 결과가 저장된다. 그래서 키 계산과 쿠킹이 같은 스냅숏을 써야 한다.

- `CookProcessor`에 `virtual Result<void> BeginPass() const noexcept`와 `virtual void EndPass() const noexcept`를 더한다(기본은 아무 일도 하지 않는다). 처리기가 색인 밖의 설정을 pass 동안 고정하는 자리다.
- `CookPassScope`(AssetCooker)가 처리기 테이블을 돌며(`CookProcessorTable`에 순회를 더한다. 기본 처리기도 포함한다) 처리기마다 한 번씩 `BeginPass`를 부르고, 없어질 때 부른 것만 역순으로 `EndPass`를 부른다. 같은 처리기를 여러 타입에 등록했어도 한 번이다. 하나라도 실패하면 pass를 시작하지 않는다. 테이블이 `const CookProcessor*`를 쥐므로 두 함수는 const이고 처리기의 고정 상태는 mutable이다(지금 `catalog_`와 같다).
- pass의 범위는 키 계산부터 그 키로 저장하는 마지막 일까지다. `CookProject`는 함수 전체다. 에디터는 `PerformEditorJob` 전체다: 쿠킹이 끝난 뒤의 `OnPrepared` 알림이 셰이더 묶음을 옛 `cookKey`로 다시 만들 수 있으므로(`MaterialEditorShaderSetRebuilder`) 알림까지 덮는다.
- 앞선 준비에서 남은 "아직 읽지 않은" 묶음 항목(`EditorSourceMaterialBundles`)에는 그 키를 만든 노드 revision을 함께 둔다. 번호는 `MaterialShaderSetRebuilder::NodeRevision`으로 읽는다. 지금 pass의 revision과 다르면 다시 만들지 않고 없는 묶음으로 보고한다. 이미 새 판으로 대체된 키와 준비에 나온 적이 없는 키도 revision을 모르므로 다시 만들지 않는다. 실행 안 테이블과 너겟에 있으면 그대로 쓴다. 다음 준비가 새 키로 쿠킹한다. 비워 둔 항목의 키가 준비에 다시 나오면(모듈을 다시 등록해 옛 키로 돌아온 경우) 그때 읽는다.
- 머티리얼 처리기는 `BeginPass`에서 `Current()`를 고정한다. 만들어 둔 catalog의 revision이 다르면 버린다. `EndPass`는 고정을 푼다. 그 사이 revision이 바뀌었으면 catalog도 버리고, 아니면 다음 pass에 다시 쓰도록 남긴다. 쉬는 동안 바뀌면 구독 알림에서 바로 버린다(처리기 mutex 아래. pass 중이면 `EndPass`가 버린다). 머티리얼 instance 처리기는 머티리얼 처리기에 넘긴다. 두 처리기가 함께 등록되므로 고정은 횟수를 센다.
- pass 밖에서 `WriteSettingsKey`, `Cook`, `BuildBundles`를 부르면 그 호출만 `Current()`를 쓴다(처리기를 직접 부르는 시험).
- 등록이 0개면 설정 키의 byte는 지금과 같다. 등록이 있으면 묶음 등록 순서와 무관하게 종류 이름 순으로 내장 뒤에 쓴다. 모듈을 올리는 순서가 달라도 재쿠킹하지 않는다.
- 에디터 소스는 등록이 바뀌어도 이미 준비한 에셋을 스스로 다시 쿠킹하지 않는다. 다음 요청이나 Refresh 때 새 키로 판정한다. 실행 중에 모듈을 올리고 내리는 기능은 ML6 몫이고, 그때 이 자리에 알림을 더한다.

**에디터 catalog.** `EnsureCatalog`는 스냅숏 revision을 함께 본다. 다르면, 열린 머티리얼 창이 없을 때 catalog와 그래프 색 테이블을 다시 만든다. 그래프 세션은 창을 닫아도 남아 옛 등록부를 가리키므로 먼저 `CloseSessions(옛 등록부)`를 부른다. 실패하면 옛 catalog를 유지하고 Error를 남긴다. 세션을 닫으면 닫힌 그래프의 실행 취소 기록도 사라진다. 등록이 바뀐 때에만 일어나므로 받아들인다. 창이 열려 있으면 그 창들이 등록부를 구독하고 있으므로 옛 catalog를 계속 쓰고 Warning을 한 번 남긴다. 모든 창이 닫힌 뒤 처음 여는 창부터 새 노드가 보인다. (TN5a4 구현) `EditorMaterial`의 내부 클래스 `MaterialEditorCatalog`가 catalog와 색 테이블을 함께 쥐고 이 규칙을 맡는다:

- 새 catalog와 색 테이블을 먼저 만들고, 그다음 옛 세션을 닫고 바꾼다. 만들기나 닫기가 실패하면 옛것이 그대로다. 옛것이 있으면 `Ensure`는 성공이라 창은 열린다.
- Warning은 등록 번호마다 한 번이다.
- 열린 창이 없을 때 등록이 바뀌면 구독 알림이 옛 세션을 닫고 catalog를 바로 놓는다. 내려가는 모듈의 lease를 쉬는 에디터가 붙잡지 않는다. 만든 스레드가 아닌 곳에서 온 알림은 다음 `Ensure`가 반영한다.

**lowering 테이블.** 공개 헤더 `MaterialCompiler/MaterialLoweringTable.h`와 `MaterialLoweringEntry.h`에 둔다.

- `MaterialLoweringFn = Result<void> (*)(MaterialLoweringContext&) noexcept`.
- `MaterialLoweringEntry{ type, fn, lazyInputs, eagerInputs }`. 뜻은 내장 테이블과 같다. `MaterialLoweringTable{ Span<const MaterialLoweringEntry> entries }`.
- 번역기는 내장 테이블을 먼저 넣고 스냅숏 묶음의 entry를 넣는다. 둘은 이름이 겹치지 않는다. 늦은 입력 계획(`lazyNodes_`)도 같은 길이다.
- 늦은 입력 노드에서 `eagerInputs`에 없는 핀은 동적 핀을 포함해 모두 늦다. `eagerInputs`는 정적 핀만 적는다.
- LayerBlend와 LayerWeight는 늦은 입력 노드다. UE는 weight가 있는 layer의 입력만 컴파일한다. 쓰지 않는 layer까지 먼저 내리면 그 텍스처가 sampler 수에 들어가 UE에서는 되는 머티리얼이 V9 오류가 된다.

**공개 문맥.** `MaterialLoweringContext`는 비공개 `LoweringContext`를 감싸는 얇은 클래스다. 번역기만 만든다. 값은 이미 공개된 `IrValueId`·`IrType`을 쓴다. NoIrValue 규칙(피연산자가 NoIrValue면 진단 없이 NoIrValue)도 같다.

| 묶음 | 함수 | 쓰는 지형 노드 |
| --- | --- | --- |
| 속성 | `Properties`, `ReadFloat`·`ReadInteger`·`ReadBool`·`ReadColor`·`ReadGuid`·`ReadAssetReference` | 전부 |
| 입력 | `Input`, `IsConnected`, `InputIsAttributes`, `DynamicPins`, `DynamicInput`, `DynamicInputConnected`, `DynamicInputIsAttributes`, `ChooseInput` | LayerWeight·LayerSwitch·LayerBlend |
| 출력 | `Output`, `OutputByName` | 전부 |
| 진단 | `Error`, `Warning`(정적 핀 키 또는 동적 핀 이름) | 전부 |
| 상수·모양 | `FloatConstant`, `FloatScalar`, `Zero`, `TypeOf`, `Convert`, `Splat`, `Swizzle`, `Append`, `Coerce` | LayerCoords·LayerBlend |
| 산술 | `Add`, `Subtract`, `Multiply`, `Divide`, `Dot`, `Min`, `Max`, `Clamp`, `Lerp`, `Select` | LayerBlend·LayerWeight·VisibilityMask |
| UV | `TextureCoordinate(index)` | LayerCoords |
| Material Attributes | `FindAttribute`, `IsAttributes`, `MakeAttributes`, `ReadAttributes`, `AttributeValue`, `AttributeDefault`, `FitAttribute` | LayerBlend·LayerWeight |
| ShadingModel | `BlendShadingModel(base, layer, weight)`(weight ≥ 0.5면 layer) | LayerBlend |

- 산술과 `TextureCoordinate`는 같은 이름의 내장 노드와 같은 함수를 쓴다. 수 종류 규칙도 그 노드의 것이다(예: Clamp는 double을 받지 않고 Lerp·Dot은 float만 받는다). `NumberRule`은 공개하지 않는다.
- `InputIsAttributes(핀)`은 입력을 내리지 않고 연결된 출력 핀의 타입만 보고 답한다(UE `IsResultMaterialAttributes`). 타입이 Any인 출력(정적 스위치, layer 섞기)은 그 노드의 Any 입력 가운데 하나라도 속성 집합이면 속성 집합이다. 재경유, 함수 호출, 비활성 노드의 통과 쌍은 따라간다. 연결이 없으면 거짓이다. 이미 내린 값에 묻는 것은 `IsAttributes(값)`이다. layer가 모두 빠진 조합에서도 LayerBlend의 결과 종류를 정할 수 있다.
- `ChooseInput(고른 핀, 고르지 않은 핀들)`은 고른 쪽만 내리고, 고르지 않은 쪽은 내장 정적 스위치와 같은 방식으로 도달 판정과 정적 대안 기록에만 넣는다(`AllStaticBranches`·`KeepStaticAlternative`). LayerSwitch가 쓴다.
- Surface 타입 속성 칸은 섞지 않는다. 내장 속성 섞기와 같다.
- **노드 없는 파라미터는 여기에 없다.** 쿠킹 파라미터 테이블은 출처의 파라미터 노드를 문서에서 찾고, 없으면 실패한다(`ParameterTable::AddOrigin`). 지형 weightmap·layer mask 파라미터는 `StaticLayerWeight` 하나가 만든다(TN5b, 14.6.2절).
- 속성 집합의 칸은 공개 타입 `MaterialAttributeEntry{ id, value }`로 준다. 비공개 `AttributeEntry`를 이 이름으로 옮기고 내장도 이것을 쓴다.
- `BlendShadingModel`은 지금 `LowerAttributes.cpp`의 `AttributeBlend` 안에 있는 식을 함수로 빼서 내장과 함께 쓴다.

**사용자 출력.** 비공개 `CustomOutputKind`·`CustomOutputInput`을 공개 `MaterialCustomOutputKind`·`MaterialCustomOutputInput`(MaterialSchema)으로 옮기고 묶음에 싣는다.

- 입력 개수가 변하는 출력을 더한다: `dynamicInputs = true`면 `inputs`는 비고, 동적 입력 핀의 순서가 출력 번호다. 폭은 `dynamicWidth`다. 연결이 없을 때의 동작은 `dynamicMissing`이 정한다: `Error`("Input missing" — UE PhysicalMaterialOutput), `Zero`(상수 0 — UE GrassOutput), `Skip`(함수를 내지 않는다). UE `GetNumOutputs`가 `Inputs.Num()`인 두 노드가 이 꼴이다.
- 출력 노드는 lowering 함수를 부르지 않는다. 속성을 검사해야 하는 출력("Physical material not set.")을 위해 `MaterialLoweringTable`에 `outputChecks{ type, fn }`를 둔다. 번역기는 그 출력을 번역하기 전에 한 번 부르고(정점 빈도여서 문맥이 둘이어도 한 번), 함수는 같은 공개 문맥으로 진단만 남긴다.
- 정의의 규칙: 노드의 입력 핀 전부를 `inputs`에 한 번씩 적는다. 빠진 핀은 이어도 조용히 버려지기 때문이다. 출력 핀은 둘 수 없다. `dynamicInputs`는 노드에 `dynamicPins`가 있는 것과 같아야 한다. 폭은 1–4다. `normalRoot`(대표 노멀 순환 검사)는 내장 출력만 쓴다.
- 상태가 PrerequisiteMissing인 등록한 출력 노드는 번역하지 않고 그 노드 위치에 PrerequisiteMissing 오류를 낸다.
- 두 노드는 `{ 에셋, 입력 }` 배열을 갖는다. 그래서 `assetReferences`가 struct 배열 필드의 원소 필드도 가리킬 수 있게 한다(`field = "types[].grass"` 꼴. 등록 검사와 참조 수집이 같은 해석 함수 `ResolveMaterialAssetReference`를 쓴다). 속성 schema에는 원소 struct의 타입 번호만 있으므로 선언이 `elementSchema`로 원소 schema를 함께 준다. 새 참조 역할은 그 에셋을 만드는 단계에서 더한다.
- 결과 slot, 출력 이름과 `defineName`, IR 위치의 동적 핀 이름은 IR 모듈이 글을 소유한다. 번역 결과가 스냅숏(모듈 메모리)보다 오래 살 수 있기 때문이다. 동적 출력은 번역 중에 `<이름><번호>`를 만들어야 하므로 정적 문자열로는 부족하다.
- 번역기는 쓴 출력을 IR 모듈의 `customOutputs`(`{ name, defineName, frequency, count }`)에 적고, 생성 코드는 전체 테이블이 아니라 이 목록을 돈다. 번역 결과의 이름 목록 `MaterialTranslation::customOutputs`는 없애고 모두 이 목록을 읽는다. 순서는 내장 테이블 순, 그다음 종류 이름 순이다. 그래서 등록이 없으면 생성되는 HLSL byte가 지금과 같다. `MaterialShaderTraitsBuilder`도 이 목록을 읽는다(정의의 `inputs`를 보면 동적 출력이 빠진다). 표면 변환이 `inputs[0]`을 읽는 자리는 내장 출력만 본다.
- 등록한 출력이 하나라도 있을 때만 목록을 IR 해시에 넣는다(Custom 함수 테이블과 같은 방식). 내장만 쓰는 머티리얼의 `irHash`는 너겟에 저장된 값과 같아야 한다.
- 등록한 출력의 정의(이름, define, 빈도, 폭, 필수 여부, 동적 규칙)는 서명으로 만들어 번역 키와 설정 키에 모두 쓴다. 출력 정의만 바뀌어도 옛 결과를 쓰지 않는다.
- 출력 이름과 `defineName`은 스냅숏 전체에서 하나여야 한다(대소문자를 구분하지 않는다). 둘 다 ASCII 식별자이고 숫자로 끝날 수 없다(`Foo`의 10번과 `Foo1`의 0번이 겹친다). 정적 출력에도 같은 규칙을 쓴다. 등록 검사다.
- 같은 출력 종류의 노드가 둘이면 내장과 같은 진단이다.
- 표면에서 유도하는 출력(`SurfaceCustomOutputs`)과 속성 집합 칸의 출력(`AttributeCustomOutputs`)은 내장 출력만 본다.

**모듈이 없을 때.** 지금 규칙 그대로다: 속성 byte를 보존하고, 살아 있으면 V12 쿠킹 오류다. 에셋 hook이 모르는 노드를 만나면 그 노드의 에셋 참조를 알 수 없으므로 저장 때 Warning을 낸다(의존이 빠진 채 저장되는 것을 숨기지 않는다). 모르는 노드가 하나라도 있으면 참조 동기화(`SyncMaterialReferences`)는 참조를 더하기만 하고 지우지 않는다. 지우면 모듈 없이 저장한 것만으로 그 노드가 쓰던 텍스처 의존이 사라진다. 모듈이 있을 때 다시 저장하면 정확한 목록이 된다. `Graph.Reroute`처럼 NodeGraph가 정의한 공용 종류는 모르는 노드가 아니다. (TN5a4 구현) 판정은 `FindUnknownMaterialNodes`(Material) 하나다. Warning은 저장하는 에셋마다 하나이고 에셋, 노드 수, 처음 나온 노드와 종류를 적는다. 동기화는 머티리얼 그래프뿐 아니라 모은 함수와 레이어 그래프도 보며, 새 참조를 목록 끝에 붙인다. 레이어 instance의 `SyncMaterialInstanceReferences`도 같다. 출력 노드는 읽는 노드가 없어서 살아 있는지를 간선으로 알 수 없고, 종류를 모르면 값 노드와 구별되지 않는다. 그래서 번역은 켜져 있는데 읽는 노드가 없는 모르는 노드마다 Warning(UnknownNode)을 낸다. 오류로 하면 쓰지 않고 남겨 둔 값 노드까지 쿠킹을 막는다.

**시험.** 시험 노드 다섯 개(`Test.WeightedBlend` 변하는 핀·속성 집합·늦은 입력, `Test.Choose` 늦은 입력, `Test.Checker` UV와 상수, `Test.WeightsOutput` 동적 사용자 출력, `Test.GlowOutput` 정적 사용자 출력)와 등록 도우미를 헤더 하나(`MaterialCompiler/Tests/MaterialNodeTestSupport.h`)에 둔다. 에디터 시험은 다른 실행 파일이라 따로 컴파일하는 소스를 두지 않는다. 키·쿠킹·에디터 시험은 다른 모듈의 시험 지원 헤더처럼 상대 경로로 include한다.

| 항목 | 단언 |
| --- | --- |
| 등록 | 이름 충돌·`Material.` 접두사·짝 없는 lowering·숫자로 끝나는 출력 이름이 각각 실패하고 revision이 그대로. 성공하면 revision +1, 해제하면 다시 +1. 해제는 할당 실패 allocator에서도 성공 |
| 스냅숏 | 세는 lease를 쓴다. 해제한 뒤에도 옛 스냅숏으로 번역이 됨. 마지막 사본이 없어질 때 lease 0. 그때 시험이 정의 메모리를 덮어쓰고, 그 전에 만든 번역 결과(slot·출력 이름·진단 위치)를 읽어도 값이 맞음 |
| 번역 | 네 노드의 IR과 생성 HLSL. 동적 출력 12개 가운데 하나를 연결하지 않아도 번호가 밀리지 않고 `dynamicMissing` 셋이 각각 맞음 |
| 늦은 입력 | `Test.Choose`에서 고르지 않은 쪽의 오류 노드가 진단되지 않고, 고르는 쪽을 바꾸면 같은 노드가 진단됨. 쓰지 않는 layer의 텍스처가 sampler 수에 들어가지 않음 |
| 속성 섞기 | 한쪽에만 있는 칸은 기본값과 섞임. ShadingModel은 문턱으로 고름. layer가 모두 없는 조합도 속성 집합을 냄 |
| 키 | `loweringVersion`을 올리거나 출력 정의만 바꾸면 그 노드를 쓰는 머티리얼의 번역 키와 모든 머티리얼의 설정 키가 바뀜. 등록이 없으면 두 키가 고정값과 같음. 이름의 역순으로 등록한 묶음 둘과 정순으로 등록한 묶음 둘의 키가 같음 |
| 쿠킹 pass | 등록한 노드를 쓰는 머티리얼을 처리기의 pass 안에서 쿠킹한다(`CookProject`와 에디터 소스가 pass를 여는 범위는 순서를 적는 시험 처리기로 본다). pass 도중(에디터는 `OnPrepared` 안의 묶음 다시 만들기 앞 포함)에 등록을 바꿔도 키와 결과가 옛 스냅숏. 다음 pass는 새것. `BeginPass` 하나가 실패하면 앞의 것만 `EndPass`. 같은 처리기를 두 타입에 등록해도 한 번 |
| 놓기 | 쉬는 처리기와 창이 없는 에디터가 revision 알림에서 lease를 놓음. pass 중이면 `EndPass`에서 놓음 |
| 참조 | 등록한 노드의 `assetReferences`(배열 원소 포함)가 에셋 의존과 쿠킹 입력에 나옴. 모듈 없이 저장하면 Warning이 나고 그 노드가 쓰던 참조가 남음 |
| 내장 불변 | 기존 머티리얼 시험의 golden이 바뀌지 않음. 내장 사용자 출력을 쓰는 머티리얼의 `irHash`가 고정값과 같음 |
| 에디터 | 창을 열었다 닫은 뒤 등록하면 다음 창의 팔레트에 새 노드. 창이 열린 동안에는 옛 catalog |

**나누기.** TN5a1 라이브러리·스냅숏·읽는 쪽·쿠킹 pass → TN5a2 공개 문맥·lowering 테이블 → TN5a3 사용자 출력 → TN5a4 에디터 catalog와 저장 Warning. 리뷰는 TN5a 전체에 한 번이다.

### 14.5.2 layer 미리보기 생성기(TN8d3)

`TerrainLayerPreview`(모듈 TerrainMaterial)가 생성기 `TerrainLayerPreview`다. 칠 layer 하나의 썸네일이 쓴다(8.10.5절). 게임과 쿠킹은 쓰지 않는다: 어느 패키지도 이 레시피를 선언하지 않는다.

- **값.** layer 이름 하나다. 소문자로 접은 글이고 escape하지 않는다. 빈 글이나 접지 않은 글은 InvalidArgument다. 쓰는 쪽은 `EncodeTerrainLayerPreview`로 만든다.
- **항목과 만들기.** 14.5.1절과 같고 셋이 다르다. `staticLayerWeights`는 `{이름, FullLayerWeight}` 하나다. 정점 입력은 `StaticMesh`를 더하고 나머지 메시 정점 입력과 `Terrain`을 뺀다. 구멍은 뚫지 않는다.

### 14.6.2 TN5b 세부(2026-12-22, 개정 119)

**정적 값.** `StaticLayerWeightOverride{ Name layerName; uint32 weightmapIndex }`(ROCKS_STRUCT, 모듈 MaterialSchema)를 두고 `MaterialInstance`에 `Array<StaticLayerWeightOverride> staticLayerWeights`를 더한다. 다른 정적 override처럼 `ParameterKey`를 갖지 않는다. 노드의 id가 아니라 layer 이름이 키이기 때문이다. 머티리얼 함수 instance에는 두지 않는다(UE도 머티리얼 instance에만 있다).

- 하나라도 있으면 static 변형이다. `HasMaterialStaticVariantOverrides`가 세므로 `Material.StaticVariant` 태그, 쿠킹 판정, 런타임 경고가 함께 따라온다.
- 상속: 잎에서 루트로 올라가며 목록이 비지 않은 첫 instance의 목록 전체를 쓴다. 이름마다 합치지 않는다. 자식이 조합의 일부만 바꾸면 부모의 weightmap 번호와 섞여 없는 텍스처를 읽기 때문이다.
- 번역 입력은 `MaterialStaticLayerWeight{ String layerName, uint32 weightmapIndex }`(모듈 MaterialCompiler)이고 `MaterialStaticVariantInputs::layerWeights`에 정규형으로 담는다. 정규형은 이름을 ASCII 소문자로 접고 (이름 byte, 번호) 순으로 세운 뒤 같은 항목을 하나로 줄인 것이다. 만드는 함수는 `NormalizeStaticLayerWeights` 하나이고 순서와 대소문자가 다른 목록은 같은 byte가 된다.
- 이름이 비었으면 쿠킹 오류다(InvalidArgument, 에셋과 항목 번호를 적은 Error).
- 같은 이름이 번호를 달리해 여러 번 나오는 것은 오류가 아니다. UE처럼 더한 뒤 0–1로 자른다.
- `KeepChangedStatics`는 이 목록을 거르지 않는다. 노드 기본값이라는 것이 없다.

**키.** 번역 키는 레이어 스택 다음에 `preview`, 항목 수, 항목마다 (접은 이름, 번호)를 쓴다. 비지 않으면 빈 weightmap 텍스처의 사실(텍스처 위치 목록과 같은 칸)도 쓴다. 이 텍스처를 가리키는 노드가 없어서 텍스처 위치 목록에 나오지 않기 때문이다. `MaterialTranslationKeyLayoutVersion`을 올린다. 정적 파라미터 값은 종류마다 `switch`로 자기 정규형을 쓰고, 모르는 종류는 Error와 InvalidArgument다.

**번역 함수.** 공개 문맥에 하나를 더한다.

`Result<bool> StaticLayerWeight(StringView layerName, Optional<float> previewWeight, IrValueId& out)`

- 참이면 `out`이 weight(Float 스칼라)다. 거짓이면 이 변형에 그 layer가 없다. 오류를 진단했으면 참이고 `out`은 NoIrValue다. 그래야 부르는 노드가 "layer 없음" 결과로 조용히 넘어가지 않는다.
- 목록에서 이름이 같은 항목(대소문자를 구분하지 않는다)마다 `dot(Weightmap<i> 샘플, LayerMask_<이름>)`을 더한다. 둘 이상이면 0–1로 자른다.
- 맞는 항목이 없고 `MaterialTranslationInput::preview`가 참이며 `previewWeight`가 있으면 그 상수다. 그 밖은 "없음"이다. UE의 순서(목록 먼저, 미리보기 다음)와 같다.
- 샘플은 텍스처 좌표 3(지형 정점 입력의 weightmap UV), sampler 종류 Masks, 공유 Clamp sampler, view mip bias 있음, 정점 문맥의 mip 0이다. sampler 종류와 텍스처 압축 설정의 대조(V10)는 하지 않는다. UE도 이 샘플은 검사하지 않고, 실제로 꽂히는 것은 런타임 weightmap이다.
- 도달 판정 모드(`allStaticBranches`)에서 맞는 항목이 없으면 상수가 아닌 값(텍스처 좌표 3의 한 성분)이다. 다른 조합에서는 그 layer가 있을 수 있으므로 섞는 노드의 입력을 모두 닿는 것으로 본다. 상수를 주면 접기가 `lerp(Base, Layer, 1)`에서 Base를 지워 그쪽 입력을 놓친다. 이 판정은 IR을 셰이더로 쓰지 않으므로 값 자체에는 뜻이 없다. 미리보기 weight가 있어도 같다.
- 번호가 `FullLayerWeight`(uint32의 가장 큰 값)인 항목은 텍스처를 읽지 않고 상수 1이다(TN8d3). 도달 판정 모드에서는 없는 layer와 같이 상수가 아닌 값이다.
- 이름이 빈 노드는 오류다(InvalidProperty).
- `preview`를 켜는 쪽은 머티리얼 에디터 미리보기(ME2)다. 쿠킹은 늘 거짓이다.

**sampler.** 새 공유 sampler를 만들지 않는다(14.6절의 초안을 바꾼다). UE `LandscapeWeightmapSampler`는 AnisotropicPoint 필터, Clamp, view mip bias다(`SceneRendering.cpp:1871–1890`). Rocks의 공유 Clamp sampler가 이미 같은 필터와 주소 방식이고 bias는 셰이더가 준다. 그래서 `IrSamplerSource::SharedClamp`를 그대로 쓴다.

**만들어지는 파라미터.** `StaticLayerWeightParameters.h`(MaterialSchema)가 이름과 키의 유일한 정의다. 번역기와 지형 런타임(TN5e2)이 같은 함수를 쓴다.

| 항목 | weightmap | layer mask |
| --- | --- | --- |
| 이름 | `Weightmap<i>` | `LayerMask_<접은 이름>` |
| 종류 | 텍스처(2D) | 벡터 |
| 기본값 | 빈 weightmap 텍스처 | (1, 0, 0, 0) |
| `ParameterKey` | owner = `GeneratedMaterialParameterOwner`, scope = Global, 호출 경로 없음 | 같음 |
| `parameterId` | 이름 byte의 BLAKE3 앞 128 bit | 같음 |

Polyte 조합에는 벡터 `TerrainWeightmapUvScaleBias`가 하나 더 있다. 이름이 같은 정적 스위치를 켠 instance만 만들고, 기본값은 (1, 1, 0, 0)이다(16.5절).

- `GeneratedMaterialParameterOwner`는 고정 AssetId 상수다. 이 id를 가진 에셋은 없다.
- IR 정체(`IrParameter::id`, 파라미터 텍스처의 `IrTexture::id`)도 같은 Guid다. 함수 호출 경로를 섞지 않으므로 함수 여럿이 같은 layer를 써도 파라미터와 텍스처 slot은 하나다.
- 노드가 없으므로 `IrParameterOrigin`에 `generated`와 그때만 쓰는 `type`, `defaults[4]`, `texture`를 더한다. `ParameterTable::AddOrigin`은 `generated`면 문서를 찾지 않고 이 값으로 항목을 만든다. 번역 너겟에도 쓰고 `MaterialTranslationValueVersion`을 올린다. 읽을 때 owner, scope, 빈 호출 경로, 종류별로 쓰지 않는 칸이 비었는지를 검사하고 어긋나면 CorruptData다.
- **이름 충돌.** 그래프의 파라미터 이름이 만들어진 이름과 같으면(대소문자를 구분하지 않는다) 쿠킹 오류 ParameterConflict다. UE는 이름이 키라 둘이 하나로 합쳐진다. Rocks는 키가 달라 이름으로 찾을 때 어느 쪽인지 정해지지 않으므로 숨기지 않는다. 목록이 비면 만들어지는 이름이 없으므로 막지 않는다.

**빈 weightmap.** 엔진 에셋 `/Engine/Materials/T_EmptyWeightmap`(4×4, 네 채널 모두 0, 선형, 압축 없음, mip 없음)을 더한다. id 상수 `EmptyWeightmapTextureId`는 MaterialSchema에 두고 `Engine/Config/EngineContent.json5`의 필수 항목에 넣는다. 원본은 `Engine/SourceArt/Materials/T_EmptyWeightmap.png`다. 시험 `MaterialCook_EngineEmptyWeightmapAsset`이 id, 원본, 설정, 픽셀, 필수 항목을 대조한다. 다시 가져오는 명령은 `asset-import /Engine/Materials/T_EmptyWeightmap Engine/SourceArt/Materials/T_EmptyWeightmap.png --srgb=false --compressionNone=true --mipGenSettings=NoMipmaps --neverStream=true --asset-id=5c1e0b0f-7d5a-4a36-9a41-c2f36be07d18`이다.

- 유효 목록이 비지 않은 변형은 `Gather`가 이 텍스처를 추가 참조로 연다. 그래서 텍스처 사실, 번역 의존 대조, artifact의 텍스처 번호가 노드 참조와 같은 길을 탄다.
- 번호 공간에 들어가려면 instance가 하드 참조를 쥐어야 한다. `SyncMaterialInstanceReferences`는 레이어 스택을 덮는 instance와 함께 `staticLayerWeights`가 있는 instance도 다룬다. 조상의 테이블에 없는 것만 `layerTextures`에 넣는다. 목록을 물려받기만 하는 자식은 부모의 테이블을 쓴다.
- 목록을 비우면 다음 동기화가 참조를 지운다.
- 부모의 목록을 비우거나 채우면 자기 목록을 가진 자식의 `layerTextures`도 낡는다(조상 테이블에 있던 것이 사라지거나 생긴다). 쿠킹은 조상부터 테이블을 다시 만들어 번호를 매기므로 틀린 번호로 읽지 않는다(MaterialSystem 12.8절 개정 184). 저장된 테이블은 자식을 다시 동기화할 때 맞는다. 조합은 파생 에셋이라 부모가 바뀌면 다시 만들며 동기화한다(TN5d1).
- 빈 weightmap을 열 수 없으면 동기화는 Error를 남기고 NotFound로 실패한다. 참조가 빠진 채 저장하지 않는다. 쿠킹은 번역의 InvalidProperty 진단이 같은 에셋을 이름으로 알린다.
- 저장하지 않고 만들어진 instance(파생 에셋)도 같은 함수를 부른다(TN5d1).

**GL ES.** 결합 sampler라 weightmap마다 텍스처 slot을 하나 쓴다. 한도를 넘으면 기존 검사의 쿠킹 오류다(`MaterialCook_TextureBudgetPerFormat`과 같은 길). 한도는 셰이더 하나에 16장이다. 다른 텍스처를 하나 쓰는 StaticMesh 머티리얼은 weightmap 15장까지 컴파일된다(2026-12-23 측정, `MaterialCook_LayerWeightGlesTextureSlots`). 엔진 텍스처를 쓰는 pass가 더해지면 이 수가 줄고 시험이 실패한다.

**Unreal 교환.** UE instance의 `TerrainLayerWeightParameters`는 지금처럼 UnsupportedSetting 경고로 남긴다. 이 값은 UE가 레벨 안에서 만드는 조합 instance에만 있고, Rocks는 레시피에서 조합을 다시 만든다(TN5d).

**시험.**

| 항목 | 단언 |
| --- | --- |
| 정규형 | 순서와 대소문자가 다른 목록 넷이 같은 결과. 같은 항목은 하나, 같은 이름의 다른 번호는 둘 |
| 번역 | 항목 하나면 dot 하나, 둘이면 합과 0–1 자르기. 목록에 없으면 "없음", 미리보기면 상수. 미리보기여도 목록이 먼저. 빈 이름은 진단. 정점 문맥은 mip 0 |
| 파라미터 | 함수 둘이 대소문자만 다른 같은 layer를 쓰면 mask 파라미터 하나, 같은 번호면 텍스처 하나. 키가 `StaticLayerWeightParameters.h`의 함수와 같음 |
| 키 | 조합마다 다르고, 대소문자와 순서만 다르면 같음. `preview`가 다르면 다름. 빈 weightmap의 사실이 바뀌면 다름. 모르는 정적 종류는 InvalidArgument |
| 상속 | 부모의 목록을 자식이 물려받음. 자식 목록이 있으면 부모 항목은 하나도 남지 않음 |
| 너겟 | 만들어진 출처의 왕복. 손상된 owner·종류·쓰지 않는 칸은 CorruptData |
| 쿠킹 | 형식 넷(D3D12·Vulkan·D3D11·GL ES)이 컴파일됨. 쿠킹한 테이블에 두 파라미터와 기본값이 있음. 예약된 이름과 겹치면 ParameterConflict. 저장된 참조가 빠져도 다시 만든 테이블로 쿠킹됨 |
| 참조 | 목록을 넣고 동기화하면 `layerTextures`에 빈 weightmap 하나, 비우면 0. 자식은 0 |
| GL ES | weightmap을 하나씩 늘려 처음 실패하는 수를 재고 그 수를 고정. 실패는 예산 오류 |

### 14.6.3 TN5c 세부(2026-12-22, 개정 122)

**모듈.** `TerrainMaterial`(Developer, `Engine/Source/Developer/TerrainMaterial`)이 노드 8개의 속성, 정의, lowering을 갖는다. 의존은 MaterialCompiler, MaterialSchema, Terrain(구멍 layer 이름)이다. 런타임은 이 모듈을 링크하지 않는다. 쿠킹한 머티리얼에는 그래프가 없다.

- 모듈 객체가 Startup에서 `RegisterMaterialNodes`를 부르고 Shutdown에서 등록을 놓는다. 등록이 실패하면 Startup도 실패한다.
- 올리는 자리는 `AssetTypeModules`(AssetDatabase) 하나다. 노드 속성도 에셋에 저장되는 타입이라 이 목록의 뜻에 맞고, 명령 실행 파일, 에디터 셸, Sandbox의 에디터 에셋 소스가 모두 이 목록으로 타입 세션을 연다. 세션은 첫 쿠킹 pass보다 먼저 열리므로 세 프로그램의 설정 키가 같다. 링크는 `ProductAssetHooks`의 의존으로 따라온다. Strata는 `StrataRuntimeModules`에도 넣어 그래프 편집기의 catalog가 처음부터 노드를 갖게 한다.

**이름.** 종류 이름은 `Landscape.*`에서 `Terrain.*`으로 바꾼다. 런타임 기능 모듈의 이름을 접두사로 쓴다. 노드 카탈로그의 모듈 칸은 `TerrainMaterial`이다. 저장된 콘텐츠에 `Landscape.*` 노드가 없음을 저장소 전체 검색으로 확인했다. 구현된 적이 없는 이름이라 옛 이름 읽기는 두지 않는다.

**속성.** 모두 UE 기본값이다.

| 노드 | 속성 |
| --- | --- |
| `Terrain.LayerBlend` | `layers[]`: `id`, `layerName`, `blendType`(WeightBlend·AlphaBlend·HeightBlend), `previewWeight` 0, `constLayerInput` (0,0,0), `constHeightInput` 0 |
| `Terrain.LayerWeight` | `parameterName`, `previewWeight` 0, `constBase` (0,0,0) |
| `Terrain.LayerSample` | `parameterName`, `previewWeight` 0 |
| `Terrain.LayerSwitch` | `parameterName`, `previewUsed` 참 |
| `Terrain.VisibilityMask` | 없음. layer 이름은 `EngineTerrainHoleLayerName` |
| `Terrain.LayerCoords` | `mappingType`(Auto·XY·XZ·YZ), `customUvType`(None·CustomUv0–2·WeightmapUv), `mappingScale` 0, `mappingRotation` 0, `mappingPanU` 0, `mappingPanV` 0 |
| `Terrain.GrassOutput` | `grassTypes[]`: `id`, `name`. 새 노드는 `Grass` 하나 |
| `Terrain.PhysicalMaterialOutput` | `inputs[]`: `id`, `physicalMaterial` |

- grass 에셋 필드 `grassType`은 TN11a가 더했다(6.8.1절). 비면 원소마다 `InvalidProperty` Warning "Grass type not set."이다.
- 물리 재질 에셋은 있으므로 참조 역할 `PhysicalMaterial`을 지금 더한다. 번역은 이 에셋의 내용을 읽지 않아 번역 키에는 역할과 AssetId만 들어간다. 쿠킹 입력을 모을 때 PhysicalMaterial이 아닌 에셋이면 Warning을 남긴다.

**핀.** UE는 입력을 배열 원소 안에 두어 layer 이름을 바꾸거나 순서를 옮겨도 연결이 따라온다. Rocks의 연결은 핀 키를 가리키므로 원소의 `id`로 키를 만든다: `L_<id>`(layer), `H_<id>`(height), `G_<id>`(grass), `M_<id>`(물리 재질). 표시 이름은 UE와 같다("Layer Grass", "Height Grass", grass 이름).

- 물리 재질 핀의 표시 이름은 UE에서 에셋 이름이다. 동적 핀 계산은 에셋을 읽지 않으므로 "Input <번호>"로 표시한다. 에디터가 에셋 이름을 보여 주는 일은 속성 편집(ME2)과 함께한다.
- 핀 순서는 배열 순서이고 height 핀은 자기 layer 바로 뒤다. height 핀은 HeightBlend에만 있다.
- `id`가 겹치거나 비면 핀을 계산할 수 없다. 그래프 진단이 그 노드를 가리킨다. 이름이 같은 layer 둘은 오류가 아니다(UE와 같다).
- 원소를 더하거나 복제할 때 새 `id`를 주는 것, grass 이름을 유일하게 만드는 것(UE `ValidateInputName`: 비면 "Input", 겹치면 번호)은 속성을 고치는 쪽의 일이다. 지금 노드 속성을 고치는 화면이 없으므로 ME2 요구 사항으로 적는다(머티리얼 에디터 4장).
- 새 노드의 `Grass` 원소를 만들기 위해 `NodePropertyWriter`에 struct 배열 쓰기를, 노드 정의에 새 노드 속성 hook `newProperties`를 더한다. `WriteNewNodeProperties`가 `ids`가 있을 때 부른다.

**LayerBlend.** 핀 타입은 layer가 Any, height가 Float1이다. UE의 두 단계를 그대로 따른다.

1. AlphaBlend가 아닌 layer마다 weight를 얻는다. 미리보기 weight는 0보다 클 때만 넘긴다. HeightBlend의 weight는 `clamp(lerp(-1, 1, w) + height, 0.0001, 1)`이고, 하나라도 있으면 weight의 합으로 나눈다.
2. 숫자면 0에서 시작해 `Σ layer * w`(나눌 때는 `layer * ((1 / 합) * w)`)를 더한다.
3. AlphaBlend layer를 배열 순서로 `lerp(결과, layer, w)`한다.

- 연결이 없는 layer는 `constLayerInput`(float3), 연결이 없는 height는 `constHeightInput`이다.
- 없는 layer의 layer 입력과 height 입력은 번역하지 않는다. UE는 없는 layer의 height도 번역하지만 결과에는 쓰지 않는다. Rocks는 쓰지 않는 텍스처를 셰이더에 남기지 않는다.
- 없는 layer만 있으면 결과는 0(숫자) 또는 빈 속성 집합이다.
- **속성 집합.** 연결된 layer 입력 가운데 하나라도 속성 집합이면 결과도 속성 집합이다. 이어진 핀의 타입만 보고 정하므로 layer가 모두 없는 조합에서도 종류가 같다. 속성마다 `기본값 + Σ (layer − 기본값) * w`를 쓰고, 나누기와 AlphaBlend는 숫자와 같다. 있는 layer가 모두 이어져 있으면 아무도 설정하지 않은 속성은 설정하지 않은 채로 둔다. 모든 차이가 0이라 값은 같고 IR이 작다.
- UE에는 0에서 시작하는 옛 식이 있고 `landscape.UseLegacyLayerBlendMaterialExpressionBehavior`의 기본값이 그쪽이다. UE 도움말이 이 식을 옳지 않다고 적는다(Specular의 기본값은 0.5인데 0과 섞인다). Rocks에는 옛 콘텐츠가 없으므로 옳은 식만 둔다. weight의 합이 1인 곳에서는 두 식이 같다.
- 연결이 없는 layer는 속성마다 `constLayerInput`의 앞 성분이다. 넷째 성분은 0이다. 있는 layer 가운데 하나라도 연결이 없으면 아무도 설정하지 않은 엔진 속성에도 이 상수가 섞인다(UE와 같다). 상수가 기본값과 같은 속성은 설정하지 않은 채로 둔다. custom 출력을 내는 속성은 어느 입력이 설정했을 때만 섞는다. UE도 입력 사슬에 그 속성을 설정한 노드가 있을 때만 그 출력을 만든다.
- ShadingModel은 DefaultLit에서 시작해 `BlendShadingModel`로 고른다. Surface 타입 속성은 섞지 않는다(내장 속성 섞기와 같다).
- 오류 문구는 UE와 같다. "Height input (<이름>) does not accept MaterialAttributes", "Cannot mix MaterialAttributes and non MaterialAttributes nodes". 없는 layer의 연결도 검사한다.

**나머지 노드.** `w`는 `StaticLayerWeight`의 결과다.

| 노드 | 있을 때 | 없을 때 | 미리보기 weight |
| --- | --- | --- | --- |
| LayerWeight | `Base + Layer * w` | Base | `previewWeight` |
| LayerSample | `w` | 0 | `previewWeight` |
| LayerSwitch | LayerUsed | LayerNotUsed | `previewUsed`면 1, 아니면 없음 |
| VisibilityMask | `1 − w` | 1 | 0 |

- LayerWeight의 Base는 연결, `constBase`(숫자), 속성 기본값(속성 집합) 순이다. Layer가 연결되지 않으면 Base다. UE 도움말의 "Ignored if not specified"를 따른다. 속성 집합은 한쪽이라도 설정한 속성을 `Base 값 + Layer 값 * w`로 섞는다. 설정하지 않은 쪽은 기본값이다. 어느 쪽도 설정하지 않은 속성은 UE 식이면 `기본값 * (1 + w)`가 되지만, 쓰는 사람이 건드리지 않은 속성이 바뀌는 것이라 설정하지 않은 채로 둔다. ShadingModel은 `BlendShadingModel`이다.
- LayerSwitch는 `ChooseInput`으로 고른 쪽만 번역한다. 고른 쪽의 연결이 없으면 UE처럼 오류다.
- LayerWeight와 LayerSwitch도 속성 집합과 숫자를 섞으면 LayerBlend와 같은 오류다.
- LayerBlend, LayerWeight, LayerSwitch는 늦은 입력 노드다.

**LayerCoords.** `customUvType`이 None이 아니면 텍스처 좌표 0, 1, 2, 3(WeightmapUv)을 그대로 낸다. None이면 Auto·XY는 좌표 0, XZ는 좌표 1, YZ는 (좌표 0의 y, 좌표 1의 y)를 `(dot(uv, (cos·s, sin·s)), dot(uv, (−sin·s, cos·s))) + pan`으로 바꾼다. `s`는 `1 / mappingScale`이고 0이면 1이다. 지형 정점 입력의 좌표 배치(0 = layer XY, 1 = XZ, 2 = YZ, 3 = weightmap)는 이미 UE와 같다. sin·cos는 `DeterministicMath`로 계산해 어느 기계에서 쿠킹해도 같은 상수가 된다.

**출력 둘.** 동적 사용자 출력이다(14.6.1절).

| 노드 | 이름 | 폭 | 연결 없음 | 최대 수 |
| --- | --- | --- | --- | --- |
| GrassOutput | `GrassWeight` / `GRASS_WEIGHT` | 1 | 0 | 32 |
| PhysicalMaterialOutput | `PhysicalMaterial` / `PHYSICAL_MATERIAL` | 1 | "Input missing" 오류 | 16 |

- `outputChecks`가 최대 수(넘으면 `BudgetExceeded` 오류)와 물리 재질이 빈 원소("Physical material not set.")를 검사한다.
- 두 출력은 grass map을 그리는 pass가 읽는다(6.8.2절과 [4.7절](04-MaterialCollision.ko.md)).

**구현에서 정한 것(TN5c1, 개정 123).**

- 이어 붙인 핀 표시 이름은 `PinList::AddWithName`이 갖는다(NodeGraph 개정 41). 노드 속성 byte를 가리킬 수 없는 이름의 수명을 목록이 책임진다.
- LayerBlend의 ShadingModel은 나누기 전 weight로 고른다(UE와 같다). 속성 집합에서 연결이 없는 layer는 ShadingModel에 영향이 없다: 상수는 shading model이 아니다.
- LayerWeight는 Layer가 연결됐을 때만 weight를 읽는다. 쓰지 않는 weightmap을 셰이더에 남기지 않는다.
- LayerCoords의 회전은 `CosPi(각도 / 180)`, `SinPi(각도 / 180)`로 계산한다. 90도의 상수에 오차가 없다.
- 읽는 곳이 없다는 Warning의 코드는 `PrerequisiteMissing`이다.
- 물리 재질 참조는 Hard다. 참조 동기화가 머티리얼의 `referencedPhysicalMaterials`에 담는다(MaterialSystem 21.5절). 처음에는 Build 의존이었다.

**Unreal 교환(TN5c2).** 노드 8개가 교환의 번역 대상이 된다. 일반 칸은 이름 규칙으로 옮겨지고, 다음은 새 규칙이다.

- `Layers`·`GrassTypes`·`Inputs` 배열은 원소의 일반 칸만 옮긴다. 원소 안의 입력(`LayerInput`, `HeightInput`, `Input`)은 덤프에 없고 연결 목록이 따로 옮긴다. 원소 `id`는 에셋 경로, 노드 이름, 원소 번호의 해시다. 다시 가져와도 같다.
- 입력은 번호로 맞춘다. 두 쪽의 순서가 같고 이름은 겹칠 수 있다. 수가 다르면 손상된 묶음이다. 자세한 규칙은 UnrealExchange 8.7절 15번에 있다.
- 구멍 layer의 UE 이름은 `__LANDSCAPE_VISIBILITY__`이고 Rocks는 `Hole`이다. VisibilityMask는 이름 속성이 없어 저절로 맞는다. 다른 노드의 layer 이름이 `__LANDSCAPE_VISIBILITY__`면 `Hole`로 바꾼다.
- `GrassType`은 `grassType` 참조로 옮긴다(TN11a). 에셋은 TN11f의 임포터가 함께 옮긴다([UnrealExchange 24장](../UnrealExchange/24-GrassType.ko.md)). 대상 에셋이 이번 임포트에 없으면 물리 재질과 같은 UnsupportedSetting 경고다.

**나누기.** TN5c1 모듈, 노드, 이름, 올리는 자리, 에디터 표시 → TN5c2 Unreal 교환. 리뷰는 둘 다 끝나고 한 번이다.

**시험.**

| 항목 | 단언 |
| --- | --- |
| 정의 | 8개가 등록되고 카탈로그 JSON·Unreal 클래스 테이블과 이름이 같음. 해제하면 모르는 노드가 됨 |
| 핀 | layer 순서, HeightBlend에만 height 핀, 표시 이름. layer 이름을 바꿔도 연결이 남음. 겹친 `id`는 진단 |
| LayerBlend | 노드마다 내장 노드로 만든 같은 식과 `irHash`가 같음: WeightBlend 둘, HeightBlend 섞임(나누기), AlphaBlend가 앞에 있어도 마지막에 섞임, 연결 없는 layer와 height의 상수, 없는 layer, 모두 없음, 미리보기 |
| LayerBlend 속성 집합 | 한 layer만 설정한 Specular가 0.5에서 섞임, 아무도 설정하지 않은 속성은 결과에 없음, ShadingModel 고르기, 모두 없는 조합도 속성 집합, 오류 둘 |
| LayerWeight·Sample·Switch·VisibilityMask | 있을 때·없을 때·미리보기를 내장 식과 대조. Switch는 고르지 않은 쪽의 오류 노드를 진단하지 않음 |
| LayerCoords | 종류 넷과 사용자 UV 넷, 회전 90도와 scale 0·2, pan |
| 출력 | 번호와 연결 없음, 최대 수 초과, 물리 재질이 빈 원소, 소비자 없음 Warning |
| 새 노드 | 메뉴로 만든 GrassOutput에 `Grass` 원소 하나와 비지 않은 `id` |
| 쿠킹 | 지형 머티리얼(LayerBlend 셋, VisibilityMask)이 형식 넷에서 컴파일됨. 물리 재질 참조가 에셋 의존에 나옴 |
| 교환 | UE 덤프의 8개 노드가 속성·연결까지 옮겨지고 번역됨. 같은 이름의 layer 둘도 연결이 섞이지 않음. 다시 가져오면 같은 byte |

## 14.7 지형 쪽(TN5)

- **조합 고르기.** 병합이 끝나 `weightmapLayerAllocations`, 머티리얼, 구멍 여부가 바뀌면 조합을 다시 고른다. LOD 머티리얼마다 조합 하나다. 이름이 빈 칠 layer는 뺀다. 구멍 layer는 정해진 이름이 있으므로 조합에 들어간다.
- **사용 대상.** 생성기는 조합의 `traitOverrides`에 정점 입력 `Terrain`을 더하고 다른 정점 입력을 뺀다. 지금의 유도는 참조자를 보므로 파생 에셋에는 붙지 않는다(`MaterialUsageDerivation.cpp:80`).
- **바꾸는 순간.** 새 조합이 그릴 수 있게 될 때까지 component는 옛 조합과 **옛 weightmap 배치**로 그리고, 둘을 한 번에 바꾼다. 하나만 바꾸면 옛 조합이 새 채널을 읽어 다른 layer가 보인다. 실패하면 Error와 엔진 기본 머티리얼이다.
- **weightmap**은 heightmap과 같은 삽입 텍스처다. 붓으로 바꾼 사각형만 올린다.
- **구멍.** `terrainHoleMaterial`·`overrideHoleMaterial`을 더한다. 특수 엔진 머티리얼이라 Masked로 덮지 못하면 UE처럼 사용자에게 알린다.
- **값 API.** `SetTerrainMaterialScalarParameterValue`·`…Vector…`·`…Texture…`가 그 proxy의 모든 component instance에 넣는다. 나중에 만들어지는 component에도 같은 값을 넣는다.
- **태그.** 지형은 `TerrainMaterial` 태그 대신 쓰는 조합의 레시피를 낸다(TND-M6).
- 물리 머티리얼 출력의 소비는 TN15e, grass 출력의 소비는 TN11이다. 두 노드의 정의·속성·핀은 여기서 등록한다.

### 14.7.1 TN5e1 세부(2026-12-23, 개정 129, 리뷰 반영 130)

이 단계는 **무엇을 쓸지**만 정한다. 조합을 렌더로 보내는 것은 TN5e2다.

**layer 이름.** `TerrainWeightmapAllocation`에 `layerName`을 더한다. 병합이 배치를 쓸 때 layer info의 이름을 함께 쓴다. 조합의 키는 이름인데 layer info는 soft 참조라, 레벨 저장과 게임이 이름을 알려면 그 에셋을 열어야 하기 때문이다. `targetLayers`에서 거꾸로 찾지 않는다. 목록에서 뺀 layer도 칠이 남아 있으면 배치에 있고, UE도 그때 layer info의 이름을 쓴다.

- 이름은 `TerrainPaintLayerBlend::layerName`으로 온다(`MakePaintLayerBlend`가 채운다).
- 배치를 다시 만드는 조건에 이름을 더한다. layer info의 이름이 바뀌면 다음 weight 병합이 배치를 다시 쓴다.
- 같은 proxy의 다른 component가 칠한 layer info를 읽지 못해도 배치는 쓴다. 그 layer는 배치에 이미 적힌 이름을 지키고 Warning을 한 번 남긴다. 이름은 처리 한 번에 layer info마다 한 번만 읽는다.
- layer info 에셋이 바뀌면 그것을 쓰는 지형의 weight 병합을 예약한다. 쓰는지는 칠 layer 목록과 component의 배치를 함께 본다. 목록에서 빼고 칠만 남은 layer도 이름이 조합의 키이기 때문이다.
- 레벨이 닫힌 동안 이름이 바뀌었을 수 있으므로, 레벨을 열 때 배치의 이름을 layer info와 비교한다. 다르면 weight 병합을 예약한다. 이름을 적기 전의 도구로 저장한 레벨도 이 길로 이름을 얻는다. 레벨을 열지 않고 쿠킹하면 저장된 이름을 그대로 쓴다. 쿠킹 때의 검사는 TN12가 더한다.
- 한 component의 배치에 이름이 같은 layer info가 둘이면 그 component의 배치가 바뀔 때 Warning이다. 채널 mask 파라미터가 이름마다 하나라 한쪽 채널만 읽는다(UE도 같다).

**구멍 머티리얼.** `TerrainProxy::terrainHoleMaterial`(공유 속성, 덮어쓰기 가능)과 `TerrainComponent::overrideHoleMaterial`을 더한다. component 값, proxy 값 순으로 찾고 region이 비워 두어도 주인 값으로 넘어가지 않는다(UE `GetLandscapeHoleMaterial`, `Landscape.cpp:1192`·`:5381`).

**고르기** `TerrainCombinations`(Runtime Terrain, `Render/`). 입력은 component와 proxy의 머티리얼 필드와 배치이고, 출력은 원본 머티리얼 목록, LOD마다의 번호, 조합 값 글 하나다. 상태가 없어 같은 필드에서 늘 같은 결과가 나온다. 레벨 태그와 렌더(TN5e2)가 같은 함수를 쓴다.

1. LOD 수는 subsection 크기가 허락하는 전부다(UE `CeilLogTwo(SubsectionSizeQuads + 1)`). 품질 설정이나 `maxLodLevel`로 줄이지 않는다. 줄이면 저장한 태그가 저장한 컴퓨터의 설정에 따라 달라진다.
2. LOD별 원본은 3.10.1절 규칙(`TerrainLodMaterials`)이다.
3. 배치에 구멍 layer가 있으면 구멍 component다(UE `ComponentHasVisibilityPainted`). 구멍 머티리얼이 있으면 모든 LOD의 원본이 그것 하나다. 없으면 값에 `holes` 마커를 넣는다.
4. 이름이 빈 배치는 뺀다. 구멍 layer는 이름이 있어 들어간다.
5. 원본이 null이면 조합이 없다. 엔진 기본 머티리얼을 그대로 그린다. UE는 기본 머티리얼로도 조합을 만들지만 layer 노드가 없어 그림이 같다. 구멍은 UE처럼 보이지 않는다.

| UE 입력(구멍 칠함, 구멍 머티리얼, 원본의 blend) | UE 결과 | Rocks |
| --- | --- | --- |
| 아니오, -, - | 원본 | 원본, 마커 없음 |
| 예, 있음, - | 구멍 머티리얼 | 구멍 머티리얼, 마커 없음 |
| 예, 없음, Opaque | 원본을 Masked로 덮음 | 원본, 마커. 생성기가 Masked로 덮음 |
| 예, 없음, 그 밖 | 원본 | 원본, 마커. 생성기가 덮지 않음 |
| 예, 없음, Opaque인 엔진 기본 머티리얼 | instance 없음, 사용자에게 알림 | 원본, 마커. 생성기가 덮지 않고 Warning |

- 원본이 Opaque인지는 머티리얼을 열어야 안다. 고르는 쪽은 id만 알므로 판단을 생성기가 한다. 원본의 blend mode를 바꾸면 조합의 키가 바뀌어(원본이 Hard·Build 의존) 다시 만들어진다. blend mode는 부모 사슬을 따라 정해진 값으로 본다.
- 사용자에게 알리는 화면은 TN5f2가 더한다(14.7.4절).

**태그.** 지형 태그 hook은 component마다 쓰는 조합의 레시피를 낸다(`LevelNodeTagSink::AddDerivedAsset`). 원본 머티리얼은 그 함수가 레벨의 Hard 의존으로 적는다. proxy의 hook은 없앤다. component가 쓰지 않는 머티리얼은 그려지지 않으므로 조합을 만들지 않는다. 원본 머티리얼 자신은 proxy와 component의 필드가 참조하므로 쓰지 않아도 레벨과 함께 실린다.

- 태그 키 `TerrainMaterial`(`TerrainMaterialTagKey`)과 그 유도(TNR4a)는 없앤다(TND-M6). 지형 정점 입력은 생성기가 조합에만 더한다. 엔진 기본 머티리얼은 모든 정점 입력을 컴파일하므로 그대로다.
- 원본 머티리얼 자신은 선언한 정점 입력과 메시가 쓰는 정점 입력만 컴파일한다. 지형은 원본의 파라미터 테이블만 쓴다.

**렌더 값의 `holeMaterial`을 없앤다**(TND-M5). `TerrainRenderDesc`, `RenderTerrainScene`의 `AddComponent`·`UpdateComponent`, 그 구현과 렌더러 테이블에서 뺀다. 머티리얼 고르기는 `materials[lodToMaterial[LOD]]` 하나다(렌더러 45.2.9절 개정 649).

**시험.**

| 항목 | 단언 |
| --- | --- |
| 고르기 | 위 표의 앞 네 줄, LOD 덮어쓰기와 구멍의 조합, 빈 이름 빼기, 배치 순서가 달라도 같은 레시피, 같은 필드에서 두 번 고르면 같은 id, null 원본, 할당 실패 |
| 값 글 | 마커의 자리, 마커만 있는 값, 같은 이름의 다른 번호, 마커가 앞이 아니거나 둘이면 거부 |
| 생성기 | 마커와 원본 Opaque면 Masked, 원본이 Masked·Translucent면 덮지 않음, 부모 instance가 blend mode를 덮은 원본, 엔진 기본 머티리얼은 Warning |
| 병합 | 배치의 이름이 섞기 값의 이름과 같음, 이름만 바뀌면 배치를 다시 씀, 같은 이름 둘이면 Warning |
| 태그 | component마다 조합의 레시피와 원본 Hard 의존, 같은 조합은 하나, 저장하고 다시 열어 저장해도 같음, 배치를 되돌리면 같은 태그 |
| 이름 맞추기 | 읽지 못하는 layer가 이웃에 있어도 배치를 씀, 레벨을 열 때 바뀐 이름·빈 이름을 다시 적음, 목록에 없는 layer의 변경도 예약, undo·redo로 같은 레시피 |
| 공유 속성 | `terrainHoleMaterial`이 region에 복사되고 덮어쓸 수 있음 |

### 14.7.2 TN5e2 세부(2026-12-23, 개정 131)

칠한 weight를 GPU 텍스처로 올리고, component마다 조합 머티리얼의 런타임 instance를 붙인다. 이 단계부터 지형은 원본 머티리얼이 아니라 조합을 그린다.

**텍스처 객체.** `TerrainHeightmap`을 `TerrainRenderTexture`로 바꾼다. mip 사슬, 렌더 텍스처, 쓰는 수의 규칙(3.10.2절)이 weightmap에도 그대로 맞기 때문이다. weightmap 한 장의 크기는 component 하나(`TerrainComponentTexels::ComponentTexels`)이고 mip 수는 heightmap과 같다(2.4절 규칙 5).

**weightmap 묶음** `TerrainWeightmaps`. component가 `SharedPtr<const TerrainWeightmaps>`로 든다. 만든 뒤 바뀌지 않는다.

- `allocations`: 이 텍스처들을 만들 때의 배치 사본. `textures`: component 자기 텍스처 목록(배치의 `textureIndex`가 가리킨다).
- 그릴 때는 필드가 아니라 이 묶음의 배치만 읽는다. undo나 병합이 필드를 먼저 바꿔도, 텍스처를 다시 만들 때까지 옛 배치와 옛 텍스처가 함께 그려진다. 새 배치로 옛 텍스처를 읽는 순간이 없다.
- 텍스처의 내용은 바뀔 수 있다(아래 "내용만 갱신"). 바뀌지 않는 것은 배치와 텍스처 목록이다.
- 묶음이 null이면 아직 만들지 않은 것이고 layer 없이 그린다. 칠한 layer가 없는 component는 빈 묶음이다.

**넣는 API.**

- `TerrainProxy::SetRenderData(assignments)`: heightmap 자리와 weightmap 묶음을 component마다 한 번에 바꾼다(`SetHeightmaps`를 대신한다). component는 한 번만 다시 보낸다.
- `TerrainProxy::SetWeightmaps(assignments)`: weightmap 묶음만 바꾼다. 둘 다 모두 검사한 뒤 바꾸므로 오류면 아무것도 바뀌지 않는다.
- 검사: 배치의 `textureIndex`가 목록 안, `channel` 0–3, 텍스처의 크기와 mip 수가 component와 맞음.

**component instance.** component가 보낸 상태(`TerrainRenderState`)에 보낸 묶음과 instance 목록을 더한다. instance 하나는 조합 id(부모), 저장하지 않은 레시피의 사용(`DerivedAssetUse`), 런타임 머티리얼 id다.

1. 묶음의 배치로 `TerrainCombinations`를 고른다. 그릴 LOD는 앞의 `lastLodIndex + 1`개이고, 그 LOD들이 쓰는 원본까지만 instance를 만든다.
2. 조합마다 `DerivedRecipes()->Acquire`로 부모를 얻는다. 쿠킹한 게임이나 에셋 관리자가 없는 World는 `DerivedAssetId`로 id만 셈한다.
3. 부모의 런타임 머티리얼을 만들고 값을 넣는다(UE `UpdateMaterialInstances_Internal`, `LandscapeEdit.cpp:659–790`): layer마다 `LayerMask_<이름>`(그 채널만 1), 텍스처마다 `Weightmap<번호>`, 그리고 `Heightmap`. 머티리얼에 없는 이름은 조용히 뺀다.
4. `desc.weightmapScaleBias`와 `weightmapSubsectionOffset`을 채운다. S = `numSubsections` · (`subsectionSizeQuads` + 1)일 때 (1/S, 1/S, 0.5/S, 0.5/S)와 (`subsectionSizeQuads` + 1)/S다(UE `LandscapeEdit.cpp:3420`).
5. 원본이 null이면 instance 없이 엔진 기본 머티리얼이다. 조합을 얻지 못하면(생성기가 값을 거부함 등) Error를 남기고 그 자리만 엔진 기본 머티리얼로 그린다. 다음 보내기가 다시 해 본다. 머티리얼 접점이 없는데 조합이 있으면 보내기 실패다(3.10.2절 실패 규칙).

**다시 쓰기.** 같은 연결, 같은 묶음, 같은 heightmap 텍스처, 같은 부모 목록이면 instance를 모두 다시 쓴다. transform이나 그림자 값만 바뀐 보내기는 런타임 머티리얼을 만들지 않는다. setter가 Render 상태를 다시 만들게 해도 같다(3.10.2절). 하나라도 다르면 모두 새로 만든다.

**바꾸는 순간.** 순서는 새 텍스처 잡기, 새 instance 만들기, `UpdateComponent`, 옛 instance와 옛 텍스처 놓기다. 렌더 연결은 새 머티리얼이 준비될 때까지 옛 값으로 그리고, 보낸 머티리얼의 사용자를 스스로 잡는다(렌더러 45.2.1절). 그래서 칠하는 동안 기본 머티리얼이 보이지 않는다. 중간에 실패하면 새로 만든 것만 되돌린다.

**텍스처 나누기** `TerrainWeightmapSharing`(TerrainTools). 배치 필드는 component 자기 번호만 알려 준다. 여러 component가 채널이 겹치지 않으면 한 텍스처를 나눈다. 병합이 텍스처를 나누도록 채널을 정했기 때문이다(2.4절 규칙 6).

- component를 행 우선으로 돌며 자기 텍스처마다 쓰는 채널 집합을 구한다. 같은 proxy의 열린 텍스처 가운데 채널이 겹치지 않는 것에 넣는다. 가장 많이 찬 것을 고르고, 없으면 새 텍스처다. 찬 채널 수가 같으면 채널 집합의 값이 작은 쪽, 그것도 같으면 마지막으로 채운 텍스처다.
- 병합 배치와 장수가 같다. 병합은 텍스처를 채널 0부터 이어 채우므로 텍스처마다 채널 0을 쓰는 집합이 하나씩 있다. 채널 a부터 쓰는 집합을 넣을 때는 a개가 찬 텍스처가 늘 있고, 위 규칙은 그런 텍스처를 고른다.
- 같은 배치에서는 늘 같은 결과다. 저장하지 않는다. UE는 `WeightmapTextures`를 저장하지만 Rocks의 텍스처는 병합 결과에서 만드는 값이다.
- 배치가 잘못된 component(채널 겹침, 번호 틈, 범위 밖)는 Error를 남기고 빈 묶음을 받아 layer 없이 그린다. 나머지는 이어서 만든다.
- 배치에 있는데 병합 결과에 없는 layer의 채널은 0이다.

**weight 예약.** 지형마다 weight를 다시 올릴 component 집합을 더한다. `NotifyMergedDataChanged`의 Weightmap 종류가 건다. 처리(`TerrainWorldRenderData::Process`)는 다음 가운데 하나다.

| 상태 | 처리 |
| --- | --- |
| proxy 전체 예약이 있음, 또는 heightmap 자리가 없음 | proxy 전체 만들기(heightmap과 weightmap) |
| 필드의 배치가 묶음의 배치와 다름, 또는 묶음이 없음 | proxy의 weightmap만 다시 만들기 |
| 배치가 같음 | 내용만 갱신 |

- **weightmap만 다시 만들기.** 배치가 그대로인 component끼리만 쓰는 텍스처는 그 객체를 다시 쓴다(weight가 바뀐 component가 있으면 내용만 갱신한다). 그 텍스처에 빈 채널이 있어도 다른 component를 넣지 않는다. 다음 전체 만들기가 다시 모은다. 나머지는 새 텍스처에 만든다. 옛 조합이 읽는 채널에 새 layer의 weight를 덮어쓰지 않으려는 것이다. 묶음이 그대로인 component는 다시 보내지 않는다. 한 번에 배치가 바뀐 component와 weight만 바뀐 component가 섞여 있으면, 앞의 것과 그 이웃만 새 텍스처를 받고 뒤의 것은 내용만 갱신한다.
- **옛 텍스처의 회수.** 큰 지형을 전체로 다시 만들면 weightmap이 component 수만큼 한꺼번에 회수를 기다린다. World 접점은 packet마다 쓰는 heightmap을 한 번만 모으고, 런타임 머티리얼 값은 텍스처마다 쓰는 수를 센다. 회수 검사는 대기 수와 component 수의 합에 비례한다.
- **내용만 갱신.** 바뀐 component의 채널만 mip 0에 쓰고, mip을 다시 만들어 텍스처 전체를 한 번 올린다. 같은 텍스처를 쓰는 component가 여럿 바뀌어도 한 번이다. component는 다시 보내지 않는다. 올리기에 실패하면 예약을 되돌린다. 바뀐 사각형만 올리는 규칙은 14.7.3절이다.
- 끄는 동안(`deferFieldWrites`) 병합은 배치가 바뀌는 weight를 통째로 미룬다. 필드와 병합 결과가 늘 짝이 맞으므로 여기서 따로 볼 것이 없다. 처음 칠하는 layer가 끄는 동안 보이게 하는 것은 칠 도구(TN8)의 몫이다.

**텍스처 내용의 revision**(렌더러 개정 650). 런타임 머티리얼이 읽는 삽입 텍스처의 내용이 바뀌면 그 머티리얼의 `textureContentRevision`을 올린다. 렌더러는 이것을 텍스처 교체처럼 다룬다. Masked와 정점 이동 머티리얼은 캐시된 그림자를 다시 그리고, 간접광 voxel은 그 component를 다시 넣는다. Opaque 머티리얼의 그림자는 그대로다.

**Tryout.** 복제 형식의 판을 3으로 올린다. weightmap 텍스처를 heightmap과 같은 목록에 쓰고, 자리마다 배치(layer info, 이름 글, 텍스처, 채널)를 쓴다. 읽을 때는 이름 pool이 없으므로 이름은 글로 들고 있다가 component가 등록될 때 넣는다.

**없애는 것.** "구멍을 아직 그리지 않는다"는 안내(`TakeUndrawnHolesNotice`)를 없앤다. 구멍을 칠한 component는 이제 구멍이 뚫리는 조합으로 그린다. 구멍과 충돌이 맞는지, 그림자도 뚫리는지는 TN5f3이 확인한다.

**시험.**

| 항목 | 단언 |
| --- | --- |
| 보내기 | 조합 id가 부모, `LayerMask_`와 `Weightmap`과 `Heightmap` 값, 같은 값이면 instance를 다시 만들지 않음, null 원본은 엔진 기본, 조합 실패는 Error와 엔진 기본, 접점 없음은 실패 |
| 바꾸는 순간 | 새 값을 받은 뒤 옛 instance와 텍스처를 놓음, `RemoveComponent`가 불리지 않음, 실패하면 새로 만든 것만 되돌림 |
| 수명 | 숨기기, 해제, 연결 끊김과 다시 연결 뒤 남은 런타임 머티리얼과 텍스처가 0 |
| 배치와 필드 | 필드의 배치만 바꾸고 다시 보내도 옛 묶음의 조합 |
| 나누기 | 채널이 겹치지 않는 component끼리 나눔, 병합 배치의 텍스처 수와 같음, 순서와 상관없이 같은 결과, 잘못된 배치 |
| 갱신 | 내용만 갱신한 텍스처가 전체 만들기와 같은 byte, 배치가 바뀌면 그 component와 텍스처를 나누던 이웃만 새 텍스처, 나머지는 객체가 그대로임 |
| 내용 revision | 머티리얼 테이블: 값이 오르면 revision이 오르고 Masked만 그림자 revision이 오름. 런타임 머티리얼 사본: 읽는 머티리얼만 다시 보냄 |
| Tryout | 텍스처 byte, 나눈 모양, 배치와 이름이 같음, 손상된 입력 거부 |
| 할당 실패 | 만들기와 보내기의 모든 할당 자리에서 앞 상태 유지, 새는 사용 0 |
| 편집기 | 새 layer를 칠하면 텍스처를 더하고 `RemoveComponent`가 불리지 않음, 같은 layer를 더 칠하면 바뀐 mip만 올림, 올리기 실패 뒤 다음 처리가 이어 감 |

### 14.7.3 TN5e3 세부(2026-12-23, 개정 132)

**LOD별 머티리얼은 TN5e2가 끝냈다.** 조합을 고를 때 LOD마다의 원본과 번호가 함께 나오고(14.7.1절), component는 그릴 LOD가 쓰는 조합까지만 instance를 만들어 `lodToMaterial`과 함께 보낸다. 시험은 `Terrain_RenderSendMaterialPerLod`다. 이 단계에 남은 것은 부분 갱신이다.

**바뀐 사각형만 올린다.** `TerrainRenderTexture::UpdateRegion`은 component 영역의 새 mip 사슬을 받는다. 이것을 가진 사슬과 비교해, mip마다 달라진 texel을 감싸는 사각형만 `UpdateTextureRegion`으로 올린다. heightmap과 weightmap이 같은 길을 쓴다.

- 사각형을 부르는 쪽이 알려 주지 않는다. 병합은 component 단위로 결과를 내고, 정규화 때문에 붓이 닿지 않은 layer의 weight도 바뀐다. 알려 준 사각형이 틀리면 화면이 조용히 낡지만, 비교한 사각형은 틀릴 수 없다. 비교는 이미 메모리에 있는 사슬끼리라 mip을 만드는 비용보다 작다. UE는 편집 접점이 사각형을 모으고(`FLandscapeTextureDataInfo::AddMipUpdateRegion`), GPU 병합은 component와 mip 전체를 복사한다.
- 달라진 것이 없으면 렌더 장면을 부르지 않는다. 텍스처 내용의 번호(렌더러 개정 650)도 오르지 않아, 다시 병합했지만 값이 같은 이웃은 그림자와 voxel을 다시 그리지 않는다.
- 올리지 못한 사각형은 텍스처가 mip마다 기억한다. CPU 사슬은 이미 새 값이라 다음 비교에서는 같아 보이기 때문이다. 다음 `UpdateRegion`이 새로 달라진 사각형과 합쳐 올린다. 렌더 연결이 바뀌면 새 렌더 텍스처가 사슬 전체를 받으므로 버린다.
- mip은 component 영역 전체를 다시 만든다. 만드는 함수가 전체 만들기와 같아 결과가 늘 같다. 사각형만 만드는 것은 붓 비용을 잰 뒤 판단한다(3.10.3절).

**시험.**

| 항목 | 단언 |
| --- | --- |
| 사각형 | 달라진 texel을 감싸는 사각형만 올림, 같은 값이면 부르지 않음, 텍스처 폭 전체와 일부 |
| 실패 | 올리지 못한 mip부터 이어 올림, 다른 영역의 갱신도 남은 사각형을 올림, 연결이 바뀌면 사슬 전체 |
| 무작위 | 아무 texel이나 바꾸고 아무 mip이나 실패해도, 성공한 갱신 뒤 렌더 쪽 내용이 CPU 사슬과 같은 byte |
| 편집기 | 붓 뒤 렌더 쪽 heightmap과 weightmap이 CPU 사슬과 같음. 부분 갱신 = 전체 만들기는 TN4c와 TN5e2 시험이 본다 |

### 14.7.4 TN5f 세부(2026-12-23, 개정 133)

셋으로 나눈다. 칠 layer 썸네일은 TN8로 옮긴다(7.9.7절). 썸네일을 보여 줄 화면(TargetLayers 패널)이 TN8에 생기고, 머티리얼 미리보기 그림을 만드는 기능은 아직 Strata에 없다(Strata 에셋 미리보기 단계의 몫). UE도 썸네일용 조합(`CreateLandscapeLayerThumbnailMIC`, `LandscapeUtils.cpp:524`)을 칠 도구 패널만 쓴다.

| 단계 | 내용 |
| --- | --- |
| TN5f1 | `useDynamicMaterialInstance`와 머티리얼 값 API |
| TN5f2 | 구멍을 칠했지만 뚫리지 않는 지형을 에디터가 알림 |
| TN5f3 | 구멍 장면: 픽셀 = 충돌 구멍, 캐시된 그림자도 뚫림 |

**TN5f1 — 값 API.** UE `SetLandscapeMaterial…ParameterValue`(`LandscapeBlueprintSupport.cpp:47–97`)에 대응한다.

| 이름 | 자리 | UE |
| --- | --- | --- |
| `useDynamicMaterialInstance`(기본 끔) | `TerrainProxy` 공유 속성, 덮어쓰기 가능 | `bUseDynamicMaterialInstance`(`LandscapeProxy.h:945`) |
| `SetTerrainMaterialScalarParameterValue`·`…Vector…`·`…Texture…` | `TerrainProxy` | 같은 이름의 `SetLandscapeMaterial…` |
| `ClearTerrainMaterialParameterValues` | `TerrainProxy` | 없음(UE는 MID를 다시 만들어야 되돌아간다) |
| `RuntimeMaterial(index)` | `TerrainComponent` | `GetMaterialInstanceDynamic(InIndex)`(`Landscape.cpp:405`) |

- **대상.** 그 proxy의 component만이다(UE와 같다). region은 따로 부른다. 그 이름이 없거나 종류가 다른 머티리얼은 건너뛴다(`RuntimeMaterialMissing::Ignore`).
- **끔.** 마커가 꺼져 있으면 값을 받지 않고 `Unsupported`다. UE는 아무 말 없이 무시한다.
- **값의 자리.** proxy가 이름마다 값 하나를 갖는다. 같은 이름을 다시 주면 종류가 달라도 바꾼다. 저장하지 않고, undo에 기록하지 않고, Tryout 복제에 넣지 않는다(UE MID와 같다). UE는 값을 MID에만 두어 나중에 만든 component(다시 등록, 새 조합)가 값을 잃는다. Rocks는 instance를 만들 때마다 다시 넣는다.
- **순서.** component 값(`Heightmap`, `Weightmap<i>`, `LayerMask_<이름>`) 다음에 넣는다. 그 이름을 주면 그림이 틀어지지만 막지 않는다(UE와 같다).
- **번호.** proxy는 값이 바뀔 때마다 번호를 올린다. component의 보낸 상태는 넣은 번호를 적는다. 이미 그리는 component에는 바뀐 값 하나만 넣고 번호를 맞춘다. 넣지 못했으면 번호가 어긋난 채로 두고 다시 보낸다. 다시 보내기는 번호가 다르면 instance를 새로 만든다. 이름의 종류가 바뀌면 그리고 있는 instance에 넣지 않고 바로 새로 만든다(머티리얼이 새 종류를 받지 않으면 앞 값이 남는다). 같은 값을 다시 주어도 번호가 어긋난 component는 다시 보낸다. 마커가 꺼져 있으면 번호를 0으로 본다. 그래서 마커를 켜고 끄는 것과 값 지우기도 같은 길로 처리된다.
- **실패.** 값 목록에 넣지 못하면 아무것도 바뀌지 않는다. 목록에 넣은 뒤에는 성공이다. 어느 component가 그 값을 받지 못하면 위 규칙대로 다시 보내고, 그것도 실패하면 보내기의 Error가 남고 그 component가 빠진다. 값을 프레임마다 주어도 같은 오류는 한 번만 남는다. 다른 까닭으로 다시 보내거나 렌더 연결이 바뀌면 또 남긴다(개정 135). 빠진 component는 다음 값 주기(같은 값 포함)가 다시 보낸다.
- **`RuntimeMaterial(index)`.** 원본 머티리얼 목록의 번호다. 마커가 꺼졌거나 그리지 않거나 번호가 밖이면 null이다. 받은 번호에 직접 넣은 값은 조합이나 텍스처가 바뀌면 사라진다. 남아야 할 값은 proxy에 준다.

**TN5f2 — 뚫리지 않는 구멍의 알림.** 구멍을 칠했는데 구멍 머티리얼이 없고 지형 머티리얼이 엔진 기본(비어 있음 포함)이거나 그것을 부모로 하는 Opaque 머티리얼이면 구멍이 보이지 않는다(14.7.1절 테이블의 마지막 줄). UE는 조합을 만들 때 알림 하나를 5초 띄운다(`LandscapeEdit.cpp:589–607`).

- **판단.** 생성기가 쓰는 판단을 `ResolveTerrainHoleMasking`(`TerrainMaterial/TerrainMaterialHoles.h`)으로 떼어 생성기와 에디터가 함께 쓴다. 원본이 null이면 머티리얼을 열지 않고 보이지 않는 것으로 본다. 에디터는 편집 중인 패키지에서 원본을 읽는다. LOD마다 머티리얼이 다르면 하나만 막혀도 보이지 않는 것으로 본다. 읽지 못한 머티리얼은 막힌 것으로 보지 않고 Warning을 한 번 남긴다. 조합을 만들지 못한 component도 그것만 건너뛰고 Warning을 한 번 남긴다. 모은 뒤 사라진 component는 조용히 건너뛴다. 보지 못한 동안에는 앞에서 알린 상태를 그대로 둔다. 할당 실패만 그 검사 전체의 실패다(개정 135).
- **때.** 렌더 자료를 처리한 뒤와, 지형 proxy나 component를 편집·취소·undo한 뒤의 Tick이다. 머티리얼 에셋이 바뀐 알림(`packagesChanged`) 뒤에도 본다. 끄는 동안과 Transaction이 열린 동안에는 보지 않고 닫힌 뒤에 본다. Transaction과 알림을 모두 거치지 않고 필드를 바꾼 코드는 다음 렌더 자료 처리 때 보인다.
- **한 번.** 보이지 않는 구멍이 새로 생긴 component가 있을 때만 알린다. component가 그 상태에서 벗어나면 잊는다. 알림이 떠 있는 동안에는 하나만 둔다(UE `ExistingNotification`). 셸이 알림을 받지 못하면 그 알림은 버린다.
- **나누기.** 상태와 판단은 `TerrainEditorHoleCheck`(UI를 모른다)가 갖고, 알림은 모듈이 셸의 `EditorNotifications`로 띄운다. 문구는 UE와 같은 뜻이다: "Assign a regular, non-engine material to the terrain to see holes created with the visibility tool."

**TN5f3 — 구멍 장면.** SandboxSource 전용 쇼케이스 `--showcase terrain-holes`다. 엔진 호스트의 실제 World, 에디터 에셋 소스, 파생 조합, 공개 지형 API만 쓴다. 장면 전용 렌더 길은 없다. 산맥 장면(TN5g)이 같은 자리에 선다.

- **장면.** 바닥 메시 50 cm 위에 떠 있는 평평한 지형(component 3×2, 15 quad), 바로 위의 해. 하늘빛은 두지 않고 노출은 범위 없는 후처리 볼륨으로 고정한다. 카메라는 위에서 수직으로 본다. 지형 머티리얼 `M_TerrainHoles`는 Opaque이고 `Terrain.VisibilityMask`를 opacity mask에 잇는다. 구멍 머티리얼을 주지 않아 생성기의 Masked 덮기까지 지난다. 구멍은 component 경계를 넘는 원 하나다.
- **순서.** 한 실행에서 세 단계를 지난다: 구멍 없는 지형, 구멍을 칠한 지형(`TerrainWorldEdit`의 weight 쓰기 → 병합 → 렌더 자료), 지형을 숨긴 바닥. 단계마다 그 단계가 쓰는 머티리얼의 셰이더 공급이 가라앉은 프레임을 기다리고(`MaterialShowcaseSupply`), 거기서 정한 수만큼 더 그린 뒤 한 장을 남긴다. 구멍을 칠하는 프레임도 미리 정하지 않는다.
- **픽셀 = 충돌.** 칸 가운데를 지나는 카메라 광선으로 `LineTraceFirst`를 한다. 지형이 맞으면 지형 칸, 아니면 구멍 칸이다. 네 정점의 구멍 weight가 모두 문턱 위이거나 모두 아래인 칸만 본다. 충돌은 칸 단위이고 렌더는 픽셀 단위라 경계 칸은 원래 다르다(3.5절). 이 칸들에서는 충돌이 칠한 weight와도 맞아야 한다.
- **판정.** 색을 어림하지 않고 세 장을 견준다. 구멍 칸의 픽셀은 셋째 장(바닥만)과 같고 첫 장과 다르다. 지형 칸의 픽셀은 첫 장과 같고 셋째 장과 다르다. 그림자가 낡으면 구멍 칸이 셋째 장보다 어둡다. 구멍으로 보이는 바닥 자리에서 해 쪽 광선이 지형에 막히는 칸은 원래 그늘이라 뺀다.
- **그림자 캐시.** 해의 그림자는 `render.shadow.csm_caching`을 켜야 캐시된다. 프레임마다 지형을 그림자 캐시와 atlas에 그린 수를 센다(`RendererGpu::LastFrameTerrainDraws`). 첫 장의 프레임에는 둘 다 0이고(캐시를 복사했다) 그 앞에는 캐시에 그린 적이 있어야 한다. 구멍을 칠한 뒤 캐시에 다시 그려야 한다.
- **결과.** 하나라도 어긋나면 실행이 Error와 실패 코드로 끝난다. 본 칸이 구멍과 지형 각각 정한 수보다 적어도 실패다. `--capture`가 없으면 구멍까지만 그리고 창을 열어 둔다.
- **자리.** 호스트는 `SourceShowcase`(맵 채우기, 프레임 끝 처리, 판정)만 안다. 구현은 `Programs/Sandbox/EditorSource`에 있고 TN5g도 이것을 구현한다.

**시험.**

| 항목 | 단언 |
| --- | --- |
| 값 API | 마커가 꺼지면 `Unsupported`, 켜면 모든 component의 모든 instance, 새로 등록한 component와 새 조합에도 적용, 같은 이름의 새 값, 종류를 바꾸면 앞 종류의 값이 남지 않음, 빠져 있던 component에 같은 값, 지우기, 마커 끄고 켜기, 값만 바꾸면 instance를 다시 만들지 않음, 넣기 실패와 다시 보내기 실패 뒤 다음 값 주기가 맞춤 |
| 공유 속성 | `useDynamicMaterialInstance`의 주인 → region 복사와 덮어쓰기 |
| 알림 | null 머티리얼, 엔진 기본의 자식 instance, Masked 자식은 알리지 않음, 구멍 머티리얼을 주면 잊음, 다시 생기면 다시 알림, 끄는 동안 보지 않음, 취소와 proxy 편집 뒤에 봄, 렌더 자료를 처리하면 봄, 볼 수 없는 component 하나가 다른 알림을 막지 않음 |
| 장면 | 구멍 칸과 지형 칸의 픽셀 = 충돌 질의, 구멍 아래 바닥의 밝기 |

### 14.7.5 TN5g 세부(2026-12-23, 개정 137)

3.11절의 산맥 장면으로 TN5를 마친다. 장면에 필요한데 시스템에 없는 것은 먼저 시스템에 넣는다(TN5g1). 장면 코드에는 입력 값(높이, weight), 배치, 카메라만 남는다.

| 단계 | 내용 | 자리 |
| --- | --- | --- |
| TN5g1 | 에디터 패키지에서 칠 layer와 충돌 값을 읽는 소스 | `TerrainTools` |
| TN5g2 | 텍스처, layer info, 물리 재질, 산맥 머티리얼 에셋 | `Programs/Sandbox/TestContentTerrain`(12.1.1절) |
| TN5g3 | 높이와 weight 만들기 | `Programs/Sandbox/EditorSource` |
| TN5g4 | 장면 `--showcase terrain-mountain`과 그림 확인 | `Programs/Sandbox/EditorSource` |

**TN5g1 — `TerrainPackageLayers`.** 병합은 칠 layer의 섞기 값과 충돌 값을 `TerrainPaintLayerSource`·`TerrainCollisionSource`로 묻는다. 지금 이것을 에셋으로 답하는 것은 편집 World(`TerrainEditorPaintLayers`·`TerrainEditorCollisionSource`)뿐이다. 편집 World 없이 지형을 만드는 commandlet, 자동화, 절차 생성은 저마다 테이블을 지어야 했다(구멍 장면도 그랬다). `TerrainPackageLayers`는 에디터 패키지 집합(`EditorPackageSet`) 하나로 두 물음에 답한다.

- 물을 때 layer info 패키지를 열고(열린 패키지면 찾기만 한다) 대표 에셋을 읽는다. 물리 재질도 같은 길이다. 값을 기억하지 않는다.
- **`AssetManager`로 답하지 않는 까닭.** 에셋 관리자는 쿠킹한 패키지를 읽는다. `minimumCollisionRelevanceWeight`는 에디터 전용 필드라 쿠킹하면 빠지고, 충돌이 조용히 0으로 만들어진다. 병합은 에디터 데이터 빌드의 일이므로 에디터 패키지를 읽는 것이 맞다.
- **이름 pool.** 패키지 집합의 이름 pool과 World의 pool은 다를 수 있다. 섞기 값의 layer 이름은 component의 배치 필드에 적히므로 World의 pool에 다시 넣어 준다.
- 에셋을 읽는 부분은 편집 World의 소스와 같다. `TerrainLayerReading`(TerrainTools)으로 떼어 둘이 함께 쓴다.
- `EditorAssetSourceProject`는 자기 패키지 집합을 `Packages()`로 준다. SandboxSource의 장면이 이것을 쓴다.

**TN5g2 — 콘텐츠.** 원본은 `Sources/Terrain`, 에디터 패키지는 `/Game/Terrain`이다. 출처, 라이선스, md5는 그 폴더의 `README.md`에 적는다. 모두 Poly Haven의 CC0이다.

| layer | 원본 | 실제 크기 | 섞기 |
| --- | --- | --- | --- |
| `Grass` | `forrest_ground_01` | 2 m | HeightBlend |
| `Scree` | `rocky_trail` | 2 m | HeightBlend, 세 평면 투영 |
| `Rock` | `marble_cliff_02` | 6.8 m | HeightBlend, 세 평면 투영 |
| `Snow` | `snow_02` | 2 m | HeightBlend |

- layer마다 1024² 두 장으로 묶는다. `_BH`는 RGB 색(sRGB)과 A 높이, `_NRA`는 RG 법선 XY(+V 방향이 초록), B 거칠기, A 가림이다. `_NRA`는 선형으로 가져온다. 묶는 스크립트는 `pack_textures.py`이고 같은 원본에 같은 픽셀을 낸다. 받은 원본은 저장소에 넣지 않고 URL과 md5만 적는다(스크립트가 받아서 확인한다). 머티리얼 소스와 가져오기 명령은 `make_terrain.py`가 만든다. 그래프를 짓는 도구는 쇼케이스 생성기의 것을 함께 쓴다.
- 높이는 layer마다 가장 낮은 값과 높은 값(1과 99 백분위)을 0과 1로 편다. 그래야 `HeightBlend`가 layer 사이에서 고르게 겨룬다.
- 법선에서 평균 기울기를 뺀다. 원본 둘(`forrest_ground_01`, `snow_02`)은 평균 법선이 한쪽으로 기울어 있어, 그대로 쓰면 넓은 땅 전체가 기운 것처럼 밝아진다.
- layer info 넷은 섞기 방식이 `FinalWeightBlending`이다. 물리 재질은 layer마다 하나이고 마찰만 다르다(눈 0.2, 자갈 0.6, 풀 0.7, 바위 0.8).
- 머티리얼 `M_TerrainMountain`: `Material.MakeAttributes` 넷을 `Terrain.LayerBlend` 하나가 섞고 출력 노드의 Attributes로 나간다. 법선은 world 공간이다(`traits.tangentSpaceNormal` 끔). 투영마다 텍스처의 축이 world의 축과 같으므로, 지형 법선 N에 텍스처 법선 t를 `normalize(N + t.x · U축 + t.y · V축)`으로 더한다.
- **절벽.** `Rock`과 `Scree`는 `Terrain.LayerCoords` XZ와 YZ, 위를 보는 면은 XY로 읽고 |N|의 거듭제곱으로 섞는다. XY로만 읽으면 가파른 면에서 늘어난다(자갈도 40° 가까운 비탈에 쌓인다). 완만한 곳에만 있는 풀과 눈은 XY 하나다. 옆에서 투영하는 좌표는 높이를 지형 local 단위로 읽으므로(UE와 같다) 지형의 X, Y, Z scale이 같아야 텍스처가 찌그러지지 않는다. 장면은 셋 다 400이다(높이 범위 ±1024 m, 한 단계 3.1 cm).
- **먼 거리.** 같은 텍스처를 가까운 크기와 그 열 배쯤의 크기로 읽고 카메라 거리로 넘어간다. 색에는 수백 m 주기의 큰 무늬(같은 텍스처의 높이 채널)를 곱한다. 두 크기의 비는 정수가 아니게 해서 무늬가 겹치지 않는다.
- 텍스처 크기(m), 지형 칸의 크기, 거리, 색 보정(색조, 채도), 거칠기, 법선 세기는 파라미터다. 다른 지형은 머티리얼 instance로 바꿔 쓴다. sampler는 모두 공유 Wrap이다.

**TN5g3 — 높이와 weight.** `MountainTerrain::Build(desc)`는 World를 모르는 순수 계산이다. 같은 실행 파일에서 같은 입력(seed, 크기, 격자 단계)이면 byte가 같다(한 스레드로 푼다).

1. 성긴 격자(127²)에서 시작해 두 배씩(127 → 253 → 505 → 1009) 올라간다. 단계마다 융기와 하천 침식을 푼다: ∂z/∂t = U − K · A^m · S + D · ∇²z. A는 물이 모이는 넓이이고, 아래쪽부터 음해법으로 푼다. 마지막 항은 비탈의 흙이 흘러내려 고르게 되는 정도다. 물길은 정점마다 이웃 하나로만 이어지므로, 이 항이 없으면 가파른 비탈에서 이웃한 물길이 번갈아 높아져 한 칸짜리 격자 무늬가 남는다. 웅덩이는 우선순위 큐로 채워 물길이 늘 가장자리까지 이어진다.
2. 경사가 한계(곳마다 다르다)를 넘으면 무너뜨린다. 능선이 칼날처럼 서지 않고 비탈이 고르게 진다.
3. 침식이 끝나면 바위의 잔 기복을 경사진 곳에만 더하고, 비탈 아래에 흙을 쌓는다.
4. weight는 높이, 경사, 쌓인 흙, 물이 모이는 넓이로 정한다. 가파르면 바위, 쌓인 흙이 두꺼우면 자갈, 높고 완만하면 눈, 나머지가 풀이다. 네 값의 합은 255다.

**TN5g4 — 장면.** 구멍 장면(14.7.4절)과 같은 `SourceShowcase`다. 두 장면이 함께 쓰는 것(해, 고정 노출, component의 조합 머티리얼 모으기, 병합과 렌더 자료 처리)은 `TerrainShowcaseSupport`로 떼어 구멍 장면도 쓴다. 구멍 장면의 테이블 소스는 `TerrainPackageLayers`로 바꾼다.

- **지형.** component 8×8, subsection 63칸 둘(정점 1009²), scale이 셋 다 400 cm라 한 변 4032 m다. `CreateTerrain`에 높이를 주고, `TerrainWorldEdit::WriteWeights`로 layer마다 weight를 쓴 뒤 병합한다.
- **병합 확인.** 병합한 weight가 넣은 값과 정점마다 1 안에서 같고, 이웃한 component가 함께 가진 정점의 높이, 법선, weight가 같은지 본다(`TerrainMergedGrid`). 다르면 맵이 열리지 않는다. 그래야 화면의 어긋남을 그리기의 잘못으로 볼 수 있다.
- **조명.** 낮은 해(고도 27°, 전경의 시선에서 옆으로 65°), 하늘 대기, 실시간 하늘빛, 높이 안개. 해의 그림자 거리는 지형 전체다. 노출은 고정한다.
- **카메라.** 셋: 전경(능선 전체와 하늘), 중간(layer 경계가 보이는 비탈), 가까이(사람 눈높이의 지면). `MountainViewFinder`가 높이와 weight에서 자리를 정하므로 seed를 바꿔도 장면이 선다. 후보마다 성긴 화면 격자로 광선을 쏘아 layer, 하늘, 햇빛이 드는 곳, 화면을 가린 곳, 지형 밖이 차지하는 비율로 점수를 매긴다. 전경의 후보는 가장 높은 곳을 바라보는 둘레의 자리이고, 중간과 가까이의 후보는 여러 layer가 고르게 만나는 자리다.
- **틈 찾기.** 화면 셋을 찍은 뒤, 지형과 카메라를 모두 감싸는 자홍 unlit 상자(`M_TerrainGap`, 양면, 한 변은 지형의 1.5배)를 두고 같은 카메라에서 한 번씩 더 찍는다. 지형 아래에 까는 판으로는 눈높이보다 위에 난 틈을 찾지 못한다(수평이거나 위를 보는 광선은 판에 닿지 않는다). 상자가 번져 보이지 않게 이때만 bloom을 끈다.
- **크기.** 창 크기를 정하는 호스트 옵션 `--window-size WxH`를 더한다(기본 1280×720). 이 장면은 1920×1080 이상으로 찍는다.
- **화면.** 카메라를 바꾸고 셰이더 공급이 가라앉은 뒤 240프레임을 더 그리고 남긴다. 전경은 `--capture`의 이름이고, 나머지는 그 이름 뒤에 말을 붙인다: `_Middle`, `_Ground`, `_OverviewLayers`, `_MiddleLayers`, `_GroundLayers`, 틈을 찾는 화면은 `_OverviewGaps`, `_MiddleGaps`, `_GroundGaps`. 찍기 전에 카메라가 고른 자리에 있는지 확인한다.
- **weight 그림.** 같은 카메라에서 3픽셀 격자마다 `LineTraceFirst`로 지형 자리를 찾고, 그 자리의 weight 넷을 정한 색으로 칠한 그림을 PNG로 남긴다. 병합 결과(`TerrainMergedData`)에서 읽으므로 화면과 따로 얻은 값이다.
- **자동 판정.** 전경에서 네 layer가 저마다 지형의 2%보다 많다. 한 layer의 weight가 240 이상인 칸의 화면 색을 layer마다 평균하면, 어느 두 layer든 평균이 8/255보다 벌어진다(두 layer가 150칸 넘게 보이는 모든 화면에서, 그런 화면이 하나는 있어야 한다). 상자로 감싸고 찍은 화면에서, 지형이 있어야 할 자리(윤곽에서 두 칸 넘게 떨어진 곳)에 자홍 픽셀이 없다. 하늘 자리는 99% 넘게 자홍이어야 하고, 세 화면을 더해 그런 픽셀이 5000개는 있어야 한다(상자가 비치면 알아볼 수 있다는 증거다). 화면마다 지형이 40%보다 많다. 하나라도 어긋나면 실행이 실패 코드로 끝난다.
- **눈으로 확인.** 자동 판정은 그림이 그럴듯한지 모른다. 그림 셋과 weight 그림 셋을 직접 열어 3.11절의 완료 판정을 확인하고 사용자에게 보인다.

**시험.**

| 항목 | 단언 |
| --- | --- |
| layer 패키지 소스 | 섞기 값과 충돌 값이 에셋과 같음(에디터 전용 최소 weight 포함), 다른 pool의 이름을 World의 pool로, 물리 재질이 있음과 없음, 색인에 없는 id, 다른 클래스, 범위 밖 값, 실패하면 out을 바꾸지 않음 |
| 병합까지 | 이 소스로 만든 병합 결과가 테이블 소스로 만든 것과 같은 byte |
| 높이와 weight(장면을 만들 때 확인) | 같은 seed는 같은 byte(작은 산맥을 두 번 만든다), weight 합 255, 모든 자리가 유한, 네 layer가 모두 있음 |
| 산맥 장면 | 위 병합 확인과 자동 판정. 실행 명령은 12.1절 |
| 콘텐츠(장면이 확인) | layer info의 이름이 장면이 아는 이름과 같음, 조합 머티리얼이 모두 쿠킹되고 셰이더가 공급됨, layer마다 제 색으로 보임(머티리얼의 layer 이름이 맞는다는 뜻이다) |

## 14.8 단계

순서대로 하고 단계마다 시험과 리뷰를 둔다.

| 단계 | 내용 | 완료 조건 |
| --- | --- | --- |
| TNR1c0 | 렌더러 머티리얼 revision 나누기, GPU 자원 slot 찾기 | 값만 바꾸면 그림자 캐시가 유지됨(Masked·정점 이동 머티리얼은 그 항목만 다시). instance 1024개에서 하나를 바꾼 프레임의 CPU 시간과 만든 GPU 자원 수 기록 |
| TNR1c1 | 런타임 머티리얼 instance, `SceneMaterialRef`, 값 사본·수명 | 단위: 갱신, packet 거부, 늦은 회수, 부모 실패, 연결 없음·늦은 연결·다시 연결, 준비 전 값, 텍스처 칸 |
| TNR1c2 | `MeshComponent`·지형 접점 연결, World API | 메시와 지형이 같은 길을 씀. 같은 부모의 instance 둘이 다른 색. 값만 바꾸면 컴파일 0·컴포넌트 재전송 0 |
| TNR1d1–d3 | HZB 가림·holdout, 투명·물·Volume, VoxelConeTracing(렌더러 45.2.12) | 렌더러 45.2.12 |
| TN5a1–a4 | 노드 라이브러리와 쿠킹 pass, 공개 lowering 문맥, 사용자 출력, 에디터 catalog(14.6.1절) | 변하는 핀·Material Attributes·늦은 입력·사용자 출력을 쓰는 시험 노드. lowering 판을 올리면 키가 바뀜. 모듈 내리기 |
| TN5b | layer weight 정적 값과 번역 함수, 노드 없는 파라미터, 빈 weightmap(14.6.2절) | 형식 넷 컴파일, 조합마다 다른 키, 대소문자만 다른 이름은 같은 키, 함수 둘에서 같은 layer, GL ES slot 측정 |
| TN5c1 | `TerrainMaterial` 모듈과 노드 8개, 이름 바꿈(10.4절, 14.6.3절) | 노드마다 UE 식 대조("layer 없음"과 미리보기 포함), 세 프로그램의 설정 키가 같음 |
| TN5c2 | 노드 8개의 Unreal 교환(14.6.3절) | UE 덤프의 속성과 연결이 옮겨짐, 다시 가져오면 같은 byte |
| TN5d1 | 파생 에셋: 레시피·생성기·가상 색인 항목·키·전체 쿠킹 | 같은 레시피는 같은 id와 byte. 쓰는 조합만 쿠킹. 원본이나 생성기 판이 바뀌면 다시 쿠킹 |
| TN5d2 | 부분 쿠킹, 사라진 조합, 묶음 복제, 게임 로드 | 기존 조합이 있는 부분 쿠킹, 부모 없음·NeverCook 오류, 복제한 레벨이 복제한 머티리얼의 조합을 씀 |
| TN5d3 | 에디터 소스 | 저장하지 않은 레시피 쿠킹, 다시 켰을 때 재쿠킹 0, World 둘이 같은 레시피를 쓰다 하나만 닫기 |
| TN5e1 | 조합 고르기(구멍 규칙 포함), 사용 대상, 태그 | 고르기 테이블 UE 대조, undo·redo로 같은 id, 저장·다시 열기로 같은 id |
| TN5e2 | weightmap 올리기, component instance, 바꾸는 순간 | 14.7.2절 시험. 칠하는 동안 기본 머티리얼이 보이지 않음. Tryout과 편집 World가 같은 화면(쿠킹 게임과 스트리밍 셀은 TN12) |
| TN5e3 | LOD별 머티리얼, 부분 갱신 | 부분 갱신 = 전체 만들기(byte 비교) |
| TN5f1 | 머티리얼 값 API(14.7.4절) | 값이 새 component와 새 조합에도 적용됨 |
| TN5f2 | 뚫리지 않는 구멍의 에디터 알림 | 14.7.4절 시험 |
| TN5f3 | 구멍 장면 | 구멍 픽셀과 충돌 구멍이 맞음. 그림자가 캐시된 상태에서 구멍을 칠하면 그림자도 뚫림 |
| TN5g1 | 에디터 패키지로 답하는 layer 소스(14.7.5절) | 테이블 소스와 같은 병합 결과 |
| TN5g2 | 산맥 콘텐츠 | 진단 없이 쿠킹됨 |
| TN5g3 | 높이와 weight 만들기 | 같은 seed는 같은 byte |
| TN5g4 | 산맥 장면으로 최종 확인 | 3.11절 |

## 14.9 단계 세부에서 확인할 것

1. (확인함 — 에셋 시스템 24.6절) 메모리에 만든 패키지는 dirty가 아니어서 쿠킹의 "저장하지 않은 패키지" 검사에 걸리지 않는다.
2. (확인함 — 14.6.1) 쿠킹 파라미터 테이블은 노드 없는 파라미터를 받지 않는다. 받게 하는 설계는 TN5b에서 한다: 출처에 타입·기본값·이름, `AddOrigin`, 너겟 형식, 기본 텍스처(빈 weightmap)의 고정 참조.
3. (확인함 — 14.6.1) 머티리얼 에디터는 `MaterialEditorRegistration::EnsureCatalog`에서 자기 catalog를 만든다.
4. (확인함 — 14.4) 에셋을 다시 불러온 것이 `MaterialRenderCache`에 닿는 길은 없다. MS5 몫이다.
5. (확인함 — 14.6.3) LayerCoords·GrassOutput·PhysicalMaterialOutput의 UE 식 대조(TN5c).
6. 함께 고칠 문서: 머티리얼 8.4절·12.8절(사용 대상), 9.3절(정적 종류), 19장(노드 테이블), 에셋 시스템 10장·22장(가상 항목), 렌더러 45장(`holeMaterial`, revision). 그 단계의 스펙 커밋에서 고친다.
