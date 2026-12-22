# Rocks 지형(Terrain) — 14. 칠 layer 머티리얼과 그 기반(TNR1c·TN5 세부)

[목차](README.ko.md)

상태: 초안(2026-12-22, 개정 105 — 리뷰 전). 구현 전에 단계마다 세부를 확정한다.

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
- 조합 instance: 부모 = 지형 머티리얼(구멍을 칠한 component는 구멍 머티리얼, 없으면 지형 머티리얼이고 Opaque면 Masked로 덮는다), 정적 파라미터 = (layer 이름, weightmap 번호)(`GetCombinationMaterial`). 특수 엔진 머티리얼이면 Masked로 덮지 못하고 instance를 만들지 않는다.
- component instance: `LayerMask_<이름>`(vector — channel 하나만 1), `Weightmap<i>`, `Heightmap`(`UpdateMaterialInstances_Internal`).
- weight 번역: 정적 목록에서 이름이 같은 항목마다 `dot(Sample(Weightmap<i>, UV 3), LayerMask_<이름>)`을 더한다. 항목이 없으면 노드가 준 기본값이다. sampler는 지형 weightmap 전용 공유 sampler다(`HLSLMaterialTranslator.cpp:9032` `StaticTerrainLayerWeight`).
- 노드 식은 `L/Private/Materials/MaterialExpressionLandscape*.cpp`를 그대로 따른다. LayerBlend는 weight·높이 섞기를 먼저 모으고(높이 섞기가 하나라도 있으면 합으로 다시 나눈다) alpha 섞기를 마지막에 순서대로 얹는다.

## 14.3 결정

| 번호 | 결정 | 버린 안과 까닭 |
| --- | --- | --- |
| TND-M1 | **조합 머티리얼은 파생 에셋이다.** id는 (생성기 이름, 부모 id, 정규형 조합 값)의 해시라 어디서 만들어도 같다. 쿠킹·셰이더 묶음·렌더 캐시·로드가 지금의 `AssetId` 길을 그대로 쓴다. 레벨과 스트리밍 셀이 조합을 공유한다 | UE처럼 레벨 하위 객체: Rocks 쿠킹·셰이더 묶음·에디터 원천의 키가 모두 에셋 단위라 네 곳에 하위 객체 길을 새로 두어야 하고, 레벨마다 같은 셰이더 데이터를 따로 싣는다. 부모 머티리얼이 모든 조합을 갖기: 한 레벨만 열어도 모든 레벨의 조합이 상주하고, 조합이 하나 늘 때마다 부모와 그 사용자가 모두 바뀐다 |
| TND-M2 | **component 값은 런타임 instance다**(저장하지 않는다). 조합 에셋을 부모로 `DynamicMaterialInstance`를 만들고 weightmap 텍스처와 channel mask를 넣는다 | 에셋 instance: weightmap은 에셋이 아닌 삽입 텍스처라(9.4절) 에셋이 가리킬 수 없다 |
| TND-M3 | `useDynamicMaterialInstance`는 값 바꾸기 API를 여는 마커로 둔다. 만드는 instance는 같다 | UE는 끄면 상수 instance를 쓴다. Rocks는 어느 쪽이든 런타임 instance라 한 단계가 준다 |
| TND-M4 | 지형 노드는 Developer 모듈 `TerrainMaterial`이 등록한다. layer weight 번역은 컴파일러의 공용 함수로 둔다 | 컴파일러에 지형 노드를 넣기: 엔진 층에는 핵심만 둔다(머티리얼 MD14) |

UE와 다른 점은 TND-M1–M3의 저장 위치뿐이다. 조합 키, 정적 파라미터, 섞는 식, 구멍 규칙은 같다.

## 14.4 런타임 머티리얼 instance(TNR1c)

- **등록.** `RenderSceneConnection`에 `CreateRuntimeMaterial(AssetId parent)` → `RuntimeMaterialHandle`, `UpdateRuntimeMaterial(handle, 값, 런타임 텍스처)`, `ReleaseRuntimeMaterial(handle)`을 둔다. 부모는 지금의 캐시로 요청하고, 부모가 Ready가 되면 평탄화한 파라미터 테이블로 `DynamicMaterialInstance`를 만든다.
- **머티리얼을 가리키는 값.** 메시·데칼·지형 접점이 받는 머티리얼을 `AssetId` 하나에서 "에셋 또는 런타임 instance"인 값 `SceneMaterialRef`로 넓힌다. 기존 호출은 에셋을 넣은 값이라 결과가 같다.
- **런타임 텍스처.** 부모 테이블 뒤에 칸을 붙인다(머티리얼 9.6절). 칸에는 텍스처 에셋이나 삽입 텍스처(`RenderHandle`)를 넣는다. 삽입 텍스처는 그것을 가리키는 값이 렌더러에서 빠진 뒤에 회수한다(45.2.1절 늦은 회수와 같은 규칙).
- **값 갱신.** 값만 바뀌면 렌더러의 머티리얼 상수만 바꾼다. 셰이더 컴파일도, 컴포넌트를 다시 보내는 일도 없다. `Version()`이 바뀐 것만 프레임 끝에 한 번 보낸다.
- **부모가 바뀔 때.** 다시 불러온 부모의 파라미터 테이블이 달라지면 `ParameterKey`로 값을 옮긴다(머티리얼 9.6절 layout이 바뀔 때).
- **오류.** 부모 로드 실패는 Warning과 엔진 기본 머티리얼이다(지금 규칙). 없는 파라미터 이름은 그 함수가 `NotFound`를 돌려준다. 조용히 무시하지 않는다.
- **World API.** `MeshComponent`에 UE `CreateDynamicMaterialInstance`·`SetScalarParameterValueOnMaterials`·`SetVectorParameterValueOnMaterials`에 대응하는 함수를 둔다. 지형만 되는 길이 아님을 메시 시험으로 확인한다.

## 14.5 파생 에셋(에셋 시스템)

- **레시피** `DerivedAssetRecipe{ generator(Name), source(AssetId), value(정규형 byte) }`. `DerivedAssetId(recipe)`는 콘텐츠 해시(BLAKE3) 앞 128 bit로 만든 `AssetId`다. 디스크 에셋과 id가 겹치면 오류로 멈춘다.
- **생성기** `DerivedAssetGenerator`는 Developer 모듈이 등록한다. 레시피에서 편집용 패키지를 메모리에 만든다. 파일은 쓰지 않는다. 결과는 레시피와 원본에만 기댄다.
- **선언.** 패키지는 자기가 쓰는 레시피를 저장 태그로 낸다. 레벨은 노드 태그 hook(3.10.4절)을 쓴다.
- **쿠킹.** 대상 폐포를 만들 때 태그의 레시피를 풀어 파생 에셋을 대상에 넣고, 레벨에서 파생 에셋으로 가는 Hard 의존을 매니페스트에 적는다. 파생 에셋의 cookKey에는 레시피, 생성기 판, 원본 의존이 들어간다. 쓰이지 않는 조합은 쿠킹되지 않는다.
- **에디터.** 저장하지 않은 편집도 바로 그려야 한다. 그래서 살아 있는 World가 레시피를 에디터 원천에 등록하고 그 id를 요청한다. 원천은 디스크 패키지와 같은 길로 쿠킹해 넘긴다. 참조가 없어진 레시피는 원천이 거둔다.
- **게임.** 쿠킹한 게임은 매니페스트에 있는 id만 쓴다. 없으면 Error와 엔진 기본 머티리얼이다.

## 14.6 노드 등록과 layer weight(머티리얼 시스템)

- **등록 API.** `RegisterMaterialNode(정의 묶음, lowering 테이블, module lease)`를 구현한다(머티리얼 19.7절). 등록한 정의와 lowering 판은 번역 키에 들어간다. 모듈이 내려가면 그 노드는 모르는 노드가 되고 속성은 보존된다.
- **공개 lowering 문맥.** 지금 `LoweringContext`는 컴파일러 비공개다. 외부 노드에 필요한 연산(입력·속성 읽기, 산술, UV, 텍스처·vector 파라미터, 진단)만 공개 interface로 낸다.
- **정적 값.** `MaterialStaticLayerWeight{ layerName, weightmapIndex }` 목록을 번역 입력, `MaterialInstance`의 정적 override, 번역 키에 더한다. 이름은 Name이 아니라 문자열 byte로 키에 쓴다. 하나라도 있으면 static 변형이다.
- **번역 함수** `LowerStaticLayerWeight(이름, 기본값)`은 14.2절 식을 낸다. 만드는 파라미터 `Weightmap<i>`·`LayerMask_<이름>`의 `parameterId`는 이름에서 정해지는 고정 Guid다. 그래서 여러 노드가 같은 layer를 써도 파라미터는 하나다.
- **머티리얼 미리보기.** 정적 목록이 비면 노드의 미리보기 weight를 쓴다(UE `PreviewWeight`와 같다).

## 14.7 지형 쪽(TN5)

- `TerrainComponent`는 병합이 끝나 `weightmapLayerAllocations`가 바뀌면 조합을 다시 고른다. LOD마다 다른 머티리얼은 머티리얼마다 조합 하나다(3.10.1절 LOD 머티리얼 번호).
- weightmap은 heightmap과 같은 삽입 텍스처다. 붓으로 바꾼 사각형만 올린다.
- 구멍: `terrainHoleMaterial`·`overrideHoleMaterial`을 더하고 14.2절 규칙으로 조합을 고른다. 렌더러의 `holeMaterial` 칸을 채운다.
- 값 API: `SetTerrainMaterialScalarParameterValue`·`…Vector…`·`…Texture…`가 그 proxy의 모든 component instance에 넣는다. 나중에 만들어지는 component에도 같은 값을 넣는다.
- `TerrainLayerInfo`가 없거나 이름이 빈 칠 layer는 조합에서 뺀다(UE와 같다).
- 태그: 지형은 `TerrainMaterial` 태그에 더해 쓰는 조합의 레시피를 낸다.
- 물리 머티리얼 출력 노드는 TN15, grass 출력의 소비는 TN11이다. 두 노드의 정의·속성·핀은 여기서 등록하고, 소비자가 없는 동안 쿠킹 Warning을 낸다.

## 14.8 단계

순서대로 하고 단계마다 시험과 리뷰를 둔다.

| 단계 | 내용 | 완료 조건 |
| --- | --- | --- |
| TNR1c1 | 런타임 머티리얼 instance 등록·갱신·해제, `SceneMaterialRef`, 렌더러 상수 갱신 | 단위: 값 갱신, 늦은 회수, 부모 교체, 실패. 같은 부모의 instance 둘이 다른 색으로 그려짐 |
| TNR1c2 | `MeshComponent`·지형 접점 연결, World API | 메시와 지형이 같은 길을 씀. 값만 바꾸면 컴파일 0·컴포넌트 재전송 0 |
| TNR1d | 후속 그리기(렌더러 45.3절 표) | 렌더러 45장 기준 |
| TN5a | 노드·lowering 등록 API, 공개 lowering 문맥 | 시험 모듈의 노드 등록·번역·해제, 키 변화 |
| TN5b | layer weight 정적 값과 번역 함수 | 형식 넷 컴파일, 조합마다 다른 키, UE 식 대조 |
| TN5c | 파생 에셋: 레시피·생성기·쿠킹 | 같은 레시피는 같은 id와 byte, 쓰는 조합만 쿠킹, 의존 바뀌면 다시 쿠킹 |
| TN5d | 파생 에셋의 에디터 원천 | 저장하지 않은 칠이 바로 그려짐, 안 쓰는 레시피 회수 |
| TN5e | `TerrainMaterial` 노드 8개와 이름 바꿈(10.4절) | 노드마다 UE 식 대조, 옛 이름 문서 읽기 |
| TN5f | component 조합·weightmap 올리기·부분 갱신·LOD별 머티리얼 | 칠·undo·다시 열기·Tryout·쿠킹 게임에서 같은 화면 |
| TN5g | 구멍 렌더, 값 API, 칠 layer 썸네일 | 구멍 픽셀과 충돌 구멍이 맞음. 값 API가 새 component에도 적용됨 |
| TN5h | 산맥 장면으로 최종 확인 | 3.11절 |

## 14.9 확인할 것

리뷰와 단계별 세부에서 정한다.

1. 쿠커가 색인에 없는 대상을 받는 자리(대상 폐포, cookKey, 매니페스트 항목)와 증분 쿠킹에서 사라진 조합을 지우는 규칙.
2. 에디터 원천의 준비 스레드가 레시피 테이블을 읽는 동기화.
3. `SceneMaterialRef`로 넓힐 때 render packet과 상한에 드는 비용.
4. GL ES 픽셀 셰이더 텍스처 slot 수(3.7절)와 weightmap 텍스처 배열이 필요한 시점.
5. 공유 sampler: weightmap 전용 sampler를 지금의 `MaterialSamplerSource`에 더하는 방식.
