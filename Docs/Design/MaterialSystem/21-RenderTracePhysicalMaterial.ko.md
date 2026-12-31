# 머티리얼 시스템(MaterialSystem) 설계 — 21. 광선이 맞은 표면의 물리 재질

[목차](README.ko.md)

상태: RT1(표와 쿠킹, 개정 216), RT2(노드와 플러그인, 개정 217), RT3a(특성, 셰이더, 요청 형식, 개정 218), RT4(World 쪽 요청 줄, 개정 219), RT5의 모듈과 시험(개정 220), RT3b(렌더러의 그리기, 개정 221), RT5의 Sandbox 장면 SP(개정 222)는 **구현 — 빌드 전**이다. 실제 GPU 그리기는 그 장면이 처음 확인한다. 그 머티리얼은 이 플러그인을 링크한 Commandlet을 빌드한 뒤에 가져온다.

## 21.1 하려는 일

머티리얼 그래프가 정한 물리 재질을 광선 하나로 물어본다(UE RenderTrace 플러그인). 예를 들어 벽 머티리얼 하나가 눈과 돌을 정점 색으로 섞는다. 총알이 맞은 점이 눈인지 돌인지는 그래프의 계산 결과라서 충돌 데이터에 없다. 그 점을 GPU에서 1 픽셀로 그려 가장 크게 섞인 재질을 읽는다.

다른 방법과의 차이다.

| 방법 | 물리 재질을 정하는 것 | 답이 오는 때 |
|---|---|---|
| 삼각형 슬롯의 재질([물리 모듈 7.1.32절](../PhysicsModule/07e-StageDetailsPH7.ko.md)) | 머티리얼의 `physicalMaterial` | 바로 |
| 마스크([물리 모듈 14장](../PhysicsModule/14-MaterialMasks.ko.md)) | 그림의 색 | 바로 |
| 지형 물리 재질 출력([Terrain 14.6.3절](../Terrain/14-MaterialCombination.ko.md)) | 지형 머티리얼의 그래프를 미리 구운 값 | 바로 |
| 이 장 | 메시 머티리얼의 그래프를 그 자리에서 그린 값 | 몇 프레임 뒤 |

## 21.2 UE의 동작

RT는 `Engine/Plugins/Runtime/RenderTrace/Source/Private/RenderTrace.cpp`, SH는 같은 플러그인의 `Shaders/Private/PhysicalMaterialSampler.usf`, EX는 `Materials/MaterialExpressionPhysicalMaterialOutput.cpp`다.

1. **플러그인.** 기본으로 꺼져 있고 베타다. CVar `RenderTrace.Enabled`도 기본이 거짓이다.
2. **노드(EX).** 입력마다 물리 재질 하나와 float 핀 하나다. 핀 이름은 물리 재질의 이름이다. 재질이 비면 "Physical material not set.", 핀을 잇지 않으면 "Input missing." 오류다. 입력은 16개까지다.
3. **목록.** 노드가 물리 재질 목록을 `UMaterial::RenderTracePhysicalMaterialOutputs`에 복사한다. 인스턴스는 루트 머티리얼의 목록을 쓴다. 셰이더도 이 목록이 있는 머티리얼에만 컴파일한다.
4. **요청(RT).** `FRenderTraceQueue::AsyncRenderTraceComponents(컴포넌트들, 시작, 방향, delegate, 사용자 값)`다. 요청 번호를 주고, 꺼져 있거나 방향이 0이거나 목록을 가진 머티리얼이 없으면 0이다.
5. **그리기.** 시작점에서 광선 방향을 보는 2 cm × 2 cm 직교 view로 G16R16 1 × 1 대상에 그린다. 깊이 시험을 하고 cull은 없다. 메시는 LOD 0이다. `GetMeshDescription`을 구현한 proxy만 그리는데, 정적 메시 proxy(인스턴스와 스플라인 포함)뿐이다. Nanite, skeletal 메시, 지형은 그리지 않는다. 마스크는 버리고 WPO를 더한다. 준 컴포넌트만 그리고, 목록이 없는 머티리얼은 그리지 않는다(가리지도 않는다).
6. **값(SH).** 가장 큰 입력의 번호 + 1이다. 같으면 앞의 것이고, 모두 0 이하면 0이다.
7. **읽기.** readback이 끝난 tick에 delegate를 부른다. 0이면 물리 재질은 null이다.

UE의 결함 여섯은 옮기지 않는다.

| UE | Rocks |
|---|---|
| 컴포넌트의 첫 mesh batch만 그린다. 표는 머티리얼마다 한 줄이라, 섹션이 여럿이면 첫 섹션을 여러 번 그리고 틀린 머티리얼의 목록으로 답한다(RT `AddMeshInfos_RenderThread`) | 출력이 있는 섹션을 모두 그린다 |
| 깊이 범위가 시작점 앞뒤 `WORLD_MAX`(약 8,800만 km)다. 시작점 뒤의 표면이 이긴다 | 시작점부터 `maxDistance`까지다 |
| 같은 까닭으로 float 깊이의 한 눈금이 약 5 km다. 가까운 표면들의 깊이가 같은 값이라 나중에 그린 것이 이긴다 | 깊이 범위를 그리는 물체의 경계에 맞춘다(21.6절) |
| `RayOrigin + RayDirection.Normalize()`가 bool을 더해 시작점이 (1, 1, 1) 밀린다 | 시작점 그대로다 |
| 17번째 입력을 노드에서 막지 못하고(`OutputIndex > 16`) 셰이더 컴파일이 실패한다 | 노드에서 오류다 |
| view의 시간이 0이라 시간에 따라 움직이는 WPO와 마스크가 화면과 다르다 | 그 프레임의 장면 시간이다 |

## 21.3 결정

- **MRT-1 물리 재질은 참조 표로 갖는다.** 머티리얼의 텍스처와 같은 방식이다: 머티리얼에 Hard 참조 표가 있고, 번역 결과는 출력 번호마다 그 표의 번호를 갖는다. UE처럼 루트 머티리얼에 노드의 목록을 복사하면, 노드가 든 레이어를 다른 것으로 바꾼 인스턴스에서 셰이더의 번호와 목록이 어긋난다.
- **MRT-2 노드와 요청 API는 플러그인, 그리기는 렌더러다.** 렌더러의 머티리얼 셰이더 타입은 한 표에 있고 플러그인이 더할 수 없다. 출력이 없는 머티리얼에는 셰이더를 만들지 않으므로 쓰지 않는 프로젝트에는 비용이 없다.
- **MRT-3 출력이 없는 섹션은 가리지 않는다**(UE와 같다). 답할 것이 없는 표면이고, 그리려면 모든 머티리얼에 셰이더가 하나 더 필요하다.
- **MRT-4 지금 화면에 그리는 LOD를 그린다.** UE는 LOD 0이다. 렌더러의 행은 LOD 하나만 갖고, 보이는 모습과 답이 같은 쪽이 낫다. Polyte 메시는 대체 메시(fallback)를 자기 머티리얼로 그린다. Polyte 대체 머티리얼은 쓰지 않는다. skinned 메시와 Polyte 메시까지 받는 것은 UE보다 넓다: 맞은 캐릭터의 부위 재질을 묻는 것이 이 기능의 흔한 쓰임이고, 렌더러에는 같은 그리기다.
- **MRT-5 지형은 받지 않는다.** 지형 머티리얼에는 자기 출력 노드가 있고 충돌 데이터가 바로 답한다. UE도 지형 컴포넌트는 그리지 않는다.
- **MRT-6 실패를 답으로 알린다.** 요청 하나에 결과가 꼭 하나 온다. UE는 셰이더가 없을 때 조용히 null을 준다.

## 21.4 노드와 번역

**모듈.** 플러그인 `Engine/Plugins/Runtime/RenderTrace`(기본 꺼짐)에 모듈 둘을 둔다.

| 모듈 | 형 | 내용 |
|---|---|---|
| `RenderTraceMaterial` | UncookedOnly | 노드와 lowering. `RegisterMaterialNodes`로 등록한다(지형 `TerrainMaterial`과 같다) |
| `RenderTrace` | Runtime | 요청 서브시스템(21.8절) |

**도구가 이 모듈을 시작하는 길(RT2의 선행).** 노드가 등록되지 않은 도구는 이 노드를 모르는 노드로 읽는다. 그러면 경고 하나만 남고 머티리얼이 출력 없이 쿠킹된다. 도구가 모듈을 시작하는 길은 둘이다.

- **단계로 시작.** 에디터, Sandbox, `asset-cook`은 실행 파일에 링크된 모듈을 `loadingPhase` 순서로 모두 시작한다. `asset-cook`은 셰이더 타입 등록부를 채우려고 프로젝트를 열기 전에 한다. 링크만 하면 등록된다.
- **프로젝트의 목록으로 시작.** 그 밖의 에셋 명령과 에셋 원천 세션은 에셋 타입 모듈과 프로젝트가 켠 플러그인의 모듈만 시작한다(`ProjectPluginModules`). 이 목록은 Runtime·ClientOnly·ServerOnly 모듈뿐이었다.

그래서 모듈 종류 `UncookedOnly`([BuildTargets 3.3절](../BuildTargets/03-Design/03.03-ModuleTypes.ko.md), 개정 56)를 더하고 `StartsWithProject`가 받는다. UE가 에디터 노드 모듈에 쓰라고 정한 종류다. Developer 모듈은 지금처럼 뺀다: 임포터는 호스트가 등록한다.

임포터의 기술자에 `"loadingPhase": "None"`을 적고 Developer 모듈을 모두 받는 안은 버렸다. 에디터는 `GltfImporter`와 `UsdImporter`를 단계로 시작하고, 두 모듈은 그때 자기 임포터를 `AssetImporterSetRegistry`에 올린다. `None`이면 에디터에서 glTF와 USD 가져오기가 사라진다.

도구 실행 파일이 모듈을 링크해야 한다. `Commandlet`, `RocksStrata`, `SandboxSource`, 시험 타깃 `EngineTests`와 `EngineModular`가 `RenderTrace` 플러그인을 참조한다. 게임 타깃 `Sandbox`는 Runtime 모듈이 생기는 RT5에서 참조한다. 시험 콘텐츠 프로젝트도 이 플러그인을 켠다. 링크하지 않은 도구는 지금처럼 `NotLinked` 경고를 낸다.

이 노드가 등록되지 않은 도구에서는 공통 규칙대로 Warning이다("Node type … is not registered"). 출력이 없는 머티리얼로 쿠킹되고, 요청은 `Unsupported`로 끝난다. UE도 클래스가 없는 노드를 로드 경고와 함께 버린다. 단계로 시작하는 도구에서는 프로젝트가 플러그인을 켜지 않아도 노드가 등록된다. 그 프로젝트의 게임에는 `RenderTrace` Runtime 모듈이 없으므로 요청할 수 없고, 남는 것은 쓰지 않는 출력뿐이다.

**노드 `RenderTrace.PhysicalMaterialOutput`.** 화면 이름은 "Physical Material Output", 메뉴 범주는 "Render Trace"다.

```cpp
ROCKS_STRUCT()
struct RenderTracePhysicalMaterialInput {
    ROCKS_PROPERTY() Guid id {};   // 핀 키 M_<id>
    ROCKS_PROPERTY(Edit, Category = "Physical Material")
    material::MaterialAssetReference physicalMaterial;   // 역할 PhysicalMaterial
};
```

- 속성은 `inputs` 배열 하나다. 핀은 배열 순서의 float 동적 핀이고, 표시 이름은 `Input 1`부터 세는 번호다. UE는 물리 재질의 이름을 쓰지만, 핀 계산은 에셋을 읽지 않는다(지형 출력 노드와 같다). 에디터는 그 자리에 물리 재질의 이름을 보인다(MaterialEditor 7.7절).
- 오류: 재질 없음 "Physical material not set.", 없는 에셋이나 다른 클래스 "Physical material is missing or is not a PhysicalMaterial asset"(`MaterialSourceProvider::HasPhysicalMaterial` — 번역 키에도 든다), 연결 없음 "Input missing"(공통 `MaterialCustomOutputMissing::Error`), 17번째 입력.
- 추가 출력 이름은 `RenderTracePhysicalMaterial`, 정의 이름은 `RENDER_TRACE_PHYSICAL_MATERIAL`이다. 지형 출력 이름 `PhysicalMaterial`과 달라야 한다: 그 이름은 지형 셰이더를 켠다(`usesTerrainGrass`).
- 함수 안에 있어도 출력이다(6.12절의 공통 규칙). UE는 함수 안의 노드가 목록을 채우지 못해 아무 일도 하지 않는다. 노드가 둘이면 공통 오류("The material can contain only one …")다.

**출력마다의 물리 재질.** `MaterialCustomOutputKind`에 `Span`이 아닌 이름 하나 `assetField`를 더한다. 값은 참조 선언(`MaterialAssetReferenceField`)의 경로 `inputs[].physicalMaterial`이고, 동적 출력 i의 에셋은 배열 원소 i의 참조다. 번역은 이 에셋 id를 번호 순으로 `MaterialTranslation::physicalMaterialOutputs`에 담는다. 등록 검사: 동적 출력이 아니거나, 노드에 그 참조 선언이 없거나, 역할이 `PhysicalMaterial`이 아니면 등록 실패다. 머티리얼의 목록은 하나이므로 `assetField`를 둔 종류도 하나다: 둘째 종류는 등록 실패다(같은 묶음이면 `InvalidArgument`, 다른 묶음이면 `AlreadyExists`). 동적 핀의 수가 배열 원소의 수와 다르면 번호가 어긋나므로 번역이 오류를 낸다("Physical material output must have one input per element"). 지형 출력은 이 값을 두지 않는다(충돌 쿠킹이 노드를 직접 읽는다).

## 21.5 에셋과 쿠킹

1. **표.** `Material::renderTracePhysicalMaterials`(지금은 빈 자리와 TODO)를 지우고 `ObjectRefArray<PhysicalMaterial> referencedPhysicalMaterials`를 둔다. `MaterialInstance`에는 `layerPhysicalMaterials`를 둔다(레이어 스택을 덮은 인스턴스의 몫 — `layerTextures`와 같다). 값이 있던 에셋은 쿠킹이 막혀 있었으므로 옮길 데이터가 없다.
2. **채우기.** `SyncMaterialReferences`의 표가 여덟이 된다. 역할 `PhysicalMaterial`의 참조를 (역할, AssetId) 순으로 한 번씩 담는다. 지형 머티리얼의 물리 재질도 함께 든다: 역할로만 고르는 규칙이 단순하고, 그 재질은 충돌 데이터가 어차피 로드한다. 역할의 의존은 Build에서 Hard로 바뀐다.
3. **번역 결과.** `MaterialArtifact`에 `Array<uint32> physicalMaterialOutputs`를 더한다. 칸 i는 출력 i의 표 번호다. 쿠킹은 번역이 준 에셋이 표에 있는지 대조한다(없으면 텍스처와 같은 오류). 쿠킹 대상(형식, 품질)마다의 artifact가 모두 같은 목록이어야 하고 다르면 쿠킹이 실패한다: 읽는 쪽이 첫 artifact의 목록을 쓴다. `ValidateMaterialArtifact`는 칸이 16개를 넘으면 `CorruptData`를 준다. 번호의 범위는 번호를 푸는 `MaterialRenderCache`가 보고, 표의 크기 이상이면 머티리얼이 `CorruptData`로 실패한다. 구조 검사를 부르는 렌더러와 UI는 이 번호를 읽지 않고 표도 갖고 있지 않아서다.
4. **읽기.** `ResolveMaterialReferenceTables`가 물리 재질 표도 푼다. 번호 공간은 다른 표와 같다: 루트의 표 뒤에 인스턴스 사슬의 표를 차례로 잇는다. `MaterialRenderInfo`에 `Span<const AssetId> physicalMaterialOutputs`(출력 번호 순)를 더한다.
5. **선행.** `MaterialPrerequisiteCheck`에서 이 항목을 뺀다. 이 선행을 내는 곳이 더 없으므로 `MPQ-PhysicalMaterial`도 지운다(enum, 이름 표, 19.4.1절의 행). 뒤의 값은 하나씩 당긴다: 이 값은 저장하지 않고 진단과 에셋에는 이름이나 진단 코드만 남는다.
6. **키.** 물리 재질의 내용은 번역에 들지 않는다(지금과 같다). 그 에셋이 있는지는 번역 키에 든다(없으면 21.4절의 오류다). Hard 의존이라 물리 재질을 바꾸면 머티리얼의 cookKey가 바뀌고 셰이더는 캐시에서 다시 쓴다(`physicalMaterial`과 같다).
7. **버전.** 번역 결과와 번역 너겟에 값이 생기므로 `MaterialArtifact` 형식, 번역 너겟, 처리기 버전을 올린다. 21.6절의 특성 때문에 `MaterialShaderTraitsVersion`도 오른다. 모든 머티리얼을 다시 쿠킹하는 변경이라 같은 값을 올리는 다른 묶음과 함께 넣는다. 번호: 번역 값 10(칸 16개, 물리 재질은 15번), 너겟 0x15, 키 배치 14, 머티리얼 처리기 6, 인스턴스 처리기 7. 키에는 종류의 `assetField`도 든다. 지형 grass 재질의 해시는 새 참조 테이블을 빼고 센다.

## 21.6 렌더러

**특성.** `MaterialShaderTraits::usesSurfaceMaterialTrace`: Surface 영역이고 `RenderTracePhysicalMaterial` 출력이 있다.

**셰이더.** `/Engine/Private/BasePass/SurfaceMaterialTracePass.rsf`의 `SurfaceMaterialTraceVertex`와 `SurfaceMaterialTracePixel`이다. 특성이 참인 머티리얼에만, 그 머티리얼의 메시 정점 입력마다 컴파일한다(지형, 입자, Polyte 입력은 뺀다). 다른 pass와 달리 엔진 기본 머티리얼에도 없다: 기본 머티리얼이 다른 머티리얼을 대신해 답하지 않는다. 모든 backend에 있다. UE는 SM5 이상이지만 이 pass가 쓰는 기능은 GLES에도 있다.

- 정점: `MeshPassMaterialVertex`(hit proxy pass와 같다 — skin, 스플라인, 인스턴스, WPO).
- 픽셀: 마스크면 버린다. 출력 0–15 가운데 가장 큰 것의 번호 + 1을 고른다. 식은 지형(`EvaluateTerrainPhysicalMaterial`)과 같다: 같으면 앞의 번호이고 0 이하와 NaN은 고르지 않는다. PDO는 쓰지 않는다(UE와 같다).
- 출력은 RGBA8Unorm이다: R·G = 그리기 번호의 하위·상위 byte, B = 출력 번호 + 1, A = 255. 맞은 것이 없으면 지운 값 0이다. UE의 G16R16 대신 이 형식을 쓰는 까닭은 GLES에서 16 bit unorm 대상이 확장이라서다.

**요청.** `RenderData/RenderSurfaceMaterialTrace.h`다.

```cpp
// 그릴 섹션 하나다. 답의 그리기 번호는 요청의 draws 안 자리다.
struct RenderSurfaceTraceDraw {
    RenderInstanceId instance;
    uint32 section = 0;
};

struct RenderSurfaceMaterialTraceRequest {
    uint32 request = 0;          // 부르는 쪽의 번호다. lane 하나에서 겹치지 않는다.
    Vec3d start;                 // 월드 cm
    Vec3d direction;             // 단위 벡터
    double maxDistance = 0.0;    // cm, 0보다 크다
    Span<const RenderSurfaceTraceDraw> draws;   // 1–65536개
    float time = 0.0f;           // 머티리얼이 읽는 장면의 시간(초, ViewDesc와 같다)
    float realTime = 0.0f;
    float deltaTime = 0.0f;
    float realDeltaTime = 0.0f;  // 시간 배율을 빼고 잰 프레임 간격
};
```

- `RendererFramePacket::surfaceMaterialTraces`에 싣는다. 결과는 `ReadbackReady` 통지 하나이고 tag는 `[표지 16 bit | 오류 16 bit | request 32 bit]`다(55.7절과 같은 모양, 표지만 다르다).
- `DecodeSurfaceMaterialTrace(4 byte)`는 `{hit, draw, output}`을 준다. `output`은 번호 + 1이다. byte 수가 4가 아니거나 A가 0도 255도 아니거나 번호가 16을 넘거나 A가 0인데 다른 값이 있으면 `CorruptData`다.

**그리기.** 장면 자원을 올린 뒤, view pass 앞이다. view가 없는 장면도 그린다.

- view: 시작점에서 `direction`을 보는 직교 view다. 화면은 1 × 1 픽셀이고 2 cm × 2 cm다(UE와 같다 — 텍스처 mip이 이 크기로 정해진다). 깊이 범위는 `draws`의 행 경계를 광선 방향에 투영한 구간과 0–`maxDistance`를 앞뒤로 1 cm씩 늘린 뒤 겹치는 곳이다. 광선에 수직인 판은 구간의 길이가 0이고, 물리 trace가 맞은 점을 시작점으로 주면 표면이 구간의 끝에 놓이기 때문이다. 그래서 시작점 뒤 1 cm 안의 표면은 답이 될 수 있다. 행 경계에는 켜진 WPO의 최대 변위가 이미 들어 있다(53.5절). 변위 한도가 없는 WPO의 행은 경계를 믿을 수 없으므로 0–`maxDistance` 전체를 쓴다. 겹치는 곳이 없으면 아무것도 그리지 않고 맞은 것이 없다고 답한다(이때는 메시와 머티리얼의 준비를 보지 않는다). view의 위치는 시작점이 아니라 깊이 범위의 가까운 끝이다: 셰이더 좌표의 정밀도가 광선 길이와 무관해진다. 비교는 렌더러의 깊이 규약을 따른다. 위 벡터는 (0, 0, 1)이고 방향과 나란하면 (0, 1, 0)이다. 시간은 요청이 가져온 장면 시간이다(view가 없는 장면에도 시간이 있다). 이전 프레임의 시간은 `time`에서 `deltaTime`을, `realTime`에서 `realDeltaTime`을 뺀 값이다.
- 요청마다 1 × 1 색 대상과 깊이 하나, pass 하나, readback 하나다. 광선이 픽셀 가운데를 지난다.
- 그리기: `draws`마다 그 행이 지금 갖는 메시의 그 섹션 하나다. 행의 메시는 보통 경로가 그리는 메시이고, Polyte 메시의 행도 대체 메시를 늘 갖는다(Polyte 3.5절). 섹션 번호는 언제나 이 메시의 것이다. 인스턴스 묶음은 모든 인스턴스를 그린다. cull은 없다(음수 배율도 같다). `MeshPass`에는 값을 더하지 않는다: 그리기 목록, 정렬, 묶기에 들지 않는다. 그리기 번호는 hit proxy의 섹션 번호와 같은 자리(`MeshDraw.drawFlags`의 상위 bit)에 싣는다.
- 메시가 끈 섹션(`SectionDisabledByMesh`)과 숨긴 섹션은 화면에도 없으므로 건너뛴다. 오류가 아니다.
- skin 레코드는 살아 있는 모든 skinned 행에 있으므로(38.5a절) 화면 밖의 물체도 지금 자세로 그린다.

**실패.** 하나라도 그릴 수 없으면 요청 전체가 실패다. 일부만 그리면 뒤의 표면이 답이 될 수 있다.

| 상황 | 오류 |
|---|---|
| `draws`가 비었거나 상한을 넘는다 | `InvalidArgument` |
| 행이나 섹션이 없다, 입자의 행이다 | `NotFound` |
| 메시, 머티리얼, 텍스처, 셰이더를 아직 읽는다 | `NotReady` |
| 머티리얼에 이 출력이 없다(`usesSurfaceMaterialTrace`가 거짓) | `Unsupported` |
| 셰이더가 없다(옛 쿠킹, 켜지 않은 메시 입력), 머티리얼이 그릴 수 없는 것이다, 바인딩 실패 | `DependencyFailed` |
| 그 밖의 장치 오류 | 그 오류 |

텍스처는 지금 상주한 mip으로 읽는다. 지형 grass map과 달리 저장하는 값이 아니고, 답이 화면과 같으면 된다.

## 21.7 World 쪽

`RenderSceneSubsystem`이 요청을 받는다. 지형 grass map의 요청과 같은 순서(기다림 → 실음 → 보냄 → 끝남)로 다룬다. 상태 전이는 같으므로 요청 줄은 template `ReadbackRequestQueue<Entry>` 하나고, 둘이 항목 형(`TerrainGrassMapEntry`, `SurfaceMaterialTraceEntry`)만 달리해 함께 쓴다.

```cpp
struct SceneSurfaceMaterialTrace {
    Span<const ObjectHandle> components;
    Vec3d start;
    Vec3d direction;                       // 단위가 아니어도 된다
    double maxDistance = HalfWorldMax;     // cm(WorldSettingsValues.h)
};

struct SceneSurfaceMaterialTraceResult {
    uint32 request = 0;
    ErrorCode error = ErrorCode::None;
    // 출력이 있는 표면에 맞았다. 거짓이면 아래는 모두 비어 있다.
    bool hit = false;
    // 가장 큰 출력의 물리 재질이다. 모든 출력이 0 이하면 null이다.
    AssetId physicalMaterial;
    ObjectHandle component;
    uint32 section = 0;
};

Result<uint32> RequestSurfaceMaterialTrace(const SceneSurfaceMaterialTrace& wanted) noexcept;
void CancelSurfaceMaterialTrace(uint32 request) noexcept;
bool TakeSurfaceMaterialTrace(SceneSurfaceMaterialTraceResult& out) noexcept;
```

1. **받을 때.** 컴포넌트 목록을 복사한다. 렌더 연결이 없으면 `NotFound`(전용 서버도 이쪽이다), 방향의 길이가 0이거나 유한하지 않은 값, 0 이하의 거리, 빈 목록이면 `InvalidArgument`다.
2. **실을 때(`BuildFrame`).** 컴포넌트마다 지금 렌더러가 갖고 있거나 이번 packet에 실린 인스턴스를 찾고, 섹션마다 머티리얼의 `physicalMaterialOutputs`가 비지 않은 것만 `draws`에 넣는다. 머티리얼은 컴포넌트가 아니라 장면 연결의 기록(`Primitive::materials`, 섹션 순)에서 읽고, 목록은 렌더러에 보낸 desc를 낸 그 `MaterialRenderInfo`의 것이다. 렌더러가 그리는 것과 같은 판이다. 그리기마다 (컴포넌트, 섹션, 물리 재질 목록)을 요청에 복사해 둔다. 답이 오기 전에 LOD나 머티리얼이 바뀌어도 그릴 때의 값으로 푼다.
   - 새 모습을 기다리느라 앞 인스턴스를 아직 그리고 있으면 그 앞 인스턴스와 그 머티리얼로 답한다. 화면에 보이는 것이 그것이다.
   - 렌더 장면에 없는 컴포넌트(숨김, 메시가 아님, 지형, 없어짐)와 메시를 끝내 준비하지 못한 컴포넌트는 건너뛴다(UE도 proxy가 없으면 건너뛴다).
   - 편집기나 런타임 메시가 숨긴 섹션은 넣지 않는다.
   - 아직 로드하는 메시나 머티리얼이 있거나, 머티리얼의 새 판이 아직 렌더러로 가지 않았으면 `NotReady`로 끝낸다. 출력이 없는 머티리얼의 새 판에는 출력이 있을 수 있으므로, 새 판은 출력이 없는 머티리얼에서도 확인한다.
   - 출력이 있는 머티리얼은 텍스처와 셰이더도 준비돼 있어야 한다. 다만 텍스처는 화면처럼 지금 상주한 mip이면 되고, 올라오는 mip을 기다리지도 요구하지도 않는다(`MissingMips::Ignore`).
   - 준비에 실패한 머티리얼이나 저장한 새 판을 준비하지 못한 머티리얼이 있으면 `DependencyFailed`다. 화면에는 엔진 기본 머티리얼이 보이지만, 그 표면의 답은 알 수 없다.
   - 그릴 것이 하나도 없으면 `Unsupported`로 끝낸다. UE는 요청 때 0을 준다.
   - 그리기가 65,536개를 넘으면 `CapacityExceeded`다.
3. **받은 뒤.** 그리기 번호로 물리 재질을 찾는다. 그리기나 출력의 번호가 요청에 없으면 `CorruptData`다. 연결이 끝나거나 통지를 잃으면 `NotReady`, 장치를 잃으면 `Destroyed`로 끝낸다. 장치를 잃을 때 끝나지 않은 지형 grass map 요청은 `NotReady`로 끝낸다. 전에는 답 없이 남았고, 지형 에디터는 `Destroyed`를 지형이 사라진 것으로 읽는다. 취소한 요청의 결과는 버린다.

## 21.8 플러그인 API

```cpp
// 사용 예:
//   auto* traces = world.GetSubsystem<RenderTraceSubsystem>();
//   auto request = traces->TraceComponents(
//       {.components = Span<const ObjectHandle>(&hit.component, 1),
//        .start = hit.traceStart, .direction = hit.traceEnd - hit.traceStart},
//       RenderTraceDelegate::CreateLambda([](const RenderTraceResult& result) { ... }));
class RenderTraceSubsystem final : public WorldSubsystem {
public:
    static bool IsEnabled() noexcept;
    Result<uint32> TraceComponents(const SceneSurfaceMaterialTrace& wanted,
                                   RenderTraceDelegate onDone) noexcept;
    void Cancel(uint32 request) noexcept;
};
```

- `RenderTraceResult`는 `SceneSurfaceMaterialTraceResult`에 물리 재질의 `surfaceType`을 더한 값이다(`HitResult`와 같은 두 값). UE의 사용자 값(`int64`)은 두지 않는다: 람다가 잡으면 된다.
- 결과는 서브시스템의 tick에서 온다. `TraceComponents` 안에서 부르지 않는다. 멈춘 World에서는 다시 움직일 때 온다. delegate 안에서 다시 요청하거나 취소해도 된다.
- `TraceComponents`의 오류: CVar가 꺼졌으면 `Unsupported`, 묶지 않은 delegate는 `InvalidArgument`, 렌더 연결이 없는 World(전용 서버)와 끝난 World는 `NotFound`, 그 밖은 21.7절 요청의 오류 그대로다. 실패한 요청의 delegate는 부르지 않는다.
- CVar `render_trace.enabled`(기본 거짓 — UE와 같다). 거짓이면 `Unsupported`이고, World마다 처음 한 번 CVar의 이름을 담은 Warning을 남긴다.
- World가 끝나면 남은 요청을 취소하고 delegate를 부르지 않는다. 에디터 World에서는 돌지 않는다(UE와 같다). Tryout World에서는 돈다.
- 물리 재질의 값(마찰, 표면 종류)은 `AssetId`로 읽는다. 머티리얼의 Hard 참조라 메시가 있는 동안 로드돼 있다. 답이 오기 전에 메시가 사라져 재질이 내려갔으면 Warning을 남기고 기본 표면 종류로 답한다. `physicalMaterial`의 id는 그대로 둔다. 답은 맞고 표면 종류만 모르기 때문이다.
- 요청 줄(21.7절)의 답은 꺼내는 쪽이 하나다. 이 서브시스템이 있는 World에서 `RenderSceneSubsystem::TakeSurfaceMaterialTrace`를 직접 부르면 안 된다.

## 21.9 에디터와 교환

- 노드는 등록만으로 머티리얼 에디터의 팔레트와 디테일에 나온다(지형 노드와 같다). 제목 모양은 이미 `MaterialEditorVisuals.cpp`에 있다. 표 필드는 도구가 채우므로 화면에 내지 않는다.
- UnrealExchange: `UMaterialExpressionPhysicalMaterialOutput`의 `Inputs`를 지형 물리 재질 출력과 같은 규칙(`KeyRuleKind::PinElements`)으로 옮긴다. 플러그인을 끈 프로젝트에서는 지금처럼 플러그인 노드 진단이다. 설정 행 `RenderTracePhysicalMaterialOutputs`는 노드에서 다시 만드는 값이므로 `Unsupported`에서 `Ignore`로 바꾼다([UnrealExchange 19.3절](../UnrealExchange/19-PhysicalMaterial.ko.md) 2).

## 21.10 단계

| 단계 | 내용 | 맡는 곳 |
|---|---|---|
| RT1 | 21.4절의 `assetField`, 21.5절의 표와 쿠킹, 선행 지우기 | 머티리얼 |
| RT2 | 모듈 종류 `UncookedOnly`와 도구가 그 모듈을 시작하기, 플러그인과 `RenderTraceMaterial`(노드, 안정 id), UnrealExchange, 노드 목록의 상태 | 머티리얼 |
| RT3a | 21.6절의 특성(`MaterialShaderTraitsVersion` 27), 셰이더, RenderData 형식 | 머티리얼 |
| RT3b | 21.6절의 그리기 | 머티리얼(Rendering과 순서 조율 — [Renderer 17장](../Renderer/17-Stages.ko.md)에 행 추가) |
| RT4 | 21.7절: 요청 줄 template, `RenderSceneSubsystem` | 머티리얼 |
| RT5 | `RenderTrace` 모듈, Sandbox 장면 | 머티리얼 |

RT1은 모든 머티리얼을 다시 쿠킹하므로 RT3a의 특성과 같은 묶음에 넣는다. RT4는 요청 형식만 있으면 되므로 RT3b보다 먼저 해도 된다. RT1–RT5를 한 묶음으로 올려도 된다. RT4와 RT5를 RT3b 없이 올리면 안 된다: 요청에 답이 오지 않는다.

## 21.11 시험

1. **노드(RT2).** 핀이 배열 순서대로 나오고 이름을 바꿔도 연결이 남는다. 재질 없음, 연결 없음, 17개, 노드 둘은 각각 오류다. 16개는 된다. 함수 안의 노드도 출력이 된다. 노드가 등록되지 않은 세션에서는 Warning이고 출력이 없다. 프로젝트가 켠 플러그인의 UncookedOnly 모듈을 에셋 세션이 시작하고, Developer 모듈(임포터)은 시작하지 않는다.
2. **등록(RT1).** `assetField`가 동적 출력이 아닌 곳, 없는 참조, 다른 역할에 있으면 등록 실패다. `assetField`를 둔 둘째 종류도 실패다.
3. **표와 쿠킹(RT1).** 같은 재질을 두 입력에 준 머티리얼은 표에 하나, 출력에 둘이다. 이 노드를 담은 함수 둘을 품질 switch의 두 입력에 이으면 "노드 둘" 오류다(번역은 switch의 값과 관계없이 함수를 모두 펼친다). 노드가 든 레이어를 다른 재질의 레이어로 바꾼 인스턴스는 자기 목록을 갖는다. 레이어를 덮은 인스턴스는 사슬을 이은 표로 푼다. 물리 재질을 바꾸면 cookKey가 바뀌고 셰이더는 다시 컴파일하지 않는다. 지형 머티리얼의 `physicalMaterialOutputs`는 비어 있다. 모르는 노드가 있으면 표에 있던 참조가 남는다.
4. **특성(RT3a).** 이 출력만 있고 WPO가 없는 머티리얼은 `usesSurfaceMaterialTrace`가 참이고 `usesTerrainGrass`는 거짓이다(WPO가 있으면 둘째도 참이다). 지형 출력은 반대다. 셰이더 묶음에 이 pass가 특성이 참일 때만 있다.
5. **형식(RT3a).** tag와 4 byte의 왕복, 다른 tag와 섞이지 않음, 깨진 byte의 `CorruptData`.
6. **요청 줄(RT4, 장치 없음).** 결과가 꼭 하나, 취소, 연결 끝, 잃은 통지, 실은 뒤에 LOD나 머티리얼이 바뀜(그릴 때의 목록으로 답함), 숨긴 컴포넌트, 그릴 것 없음, 잘못된 인자. 지형 grass map의 시험은 template로 옮긴 뒤에도 그대로 통과한다.
7. **view(RT3b, 장치 없음).** 경계가 광선 방향에서 차지하는 구간, 앞뒤 1 cm와 겹치지 않는 구간, 광선에 수직인 판, reversed-Z의 깊이 순서, 축의 방향, 위나 아래를 보는 광선. World 쪽은 요청이 장면의 시간을 가져가는지 본다.
8. **장치(RT5, Sandbox self-test 장면 SP).** 렌더러에 요청을 바로 넣고, 답을 CPU로 아는 광선만 쓴다. 코드는 `Programs/Sandbox/Private/MaterialSceneSurfaceTrace.cpp`, 머티리얼은 `Programs/Sandbox/TestContent/Sources/SurfaceTrace/make_surface_trace.py`가 만든다(`/Game/SurfaceTrace`).
   - 월드 자리로 값을 정한 출력 셋: 자리마다 가장 큰 출력, 같은 값이면 앞의 출력, 모두 0 이하면 출력 없음. 텍스처의 R, G, B를 읽는 출력 셋.
   - 섹션 둘과 머티리얼 둘인 메시: 둘째 섹션에 맞으면 둘째 머티리얼의 답(UE의 첫째 결함). 요청하지 않은 섹션은 답이 아니다.
   - 시작점보다 2 cm 뒤의 판은 답이 아니다. 표면 위에 놓은 시작점과 끝점은 맞는다. `maxDistance`보다 2 cm 먼 판은 아니다. 1 cm 떨어진 두 물체는 목록의 순서와 관계없이 가까운 쪽이다. 100 km 떨어진 곳에서도 같다.
   - 마스크의 구멍은 지나간다. 뒷면과 비스듬한 광선도 맞는다. 음수 배율도 맞다.
   - 시간으로 움직이는 WPO(메시의 상자는 광선 밖이다. 요청의 시간이 다르면 답도 다르다), skinned 메시의 자세, 스플라인, 인스턴스 묶음의 두 자리와 빈 자리, 숨긴 섹션.
   - 오류: 그릴 것이 없으면 `InvalidArgument`, 없는 인스턴스나 섹션은 `NotFound`, 출력이 없는 머티리얼은 `Unsupported`, 정점 버퍼나 텍스처가 아직 없으면 `NotReady`. 광선이 상자에 닿지 않으면 메시를 기다리지 않고 맞지 않음이다.
   - 프레임 셋: view가 없는 첫 프레임, 첫 칸만 보는 view 둘이 있는 프레임(다른 칸의 물체는 화면 밖이다), 다시 view가 없는 프레임. 텍스처를 잇기 전의 `NotReady`만 다르고 답은 모두 같다.
   - 보지 않는 것: 정점 색으로 섞은 출력, Polyte 메시(대체 메시로 그리므로 정적 메시와 같은 길이다). 출력이 없는 앞 판을 요청에서 빼는 것은 6번이 본다.
9. **서브시스템(RT5).** CVar가 꺼진 요청, delegate 안에서의 요청과 취소, World가 끝날 때 부르지 않음, 전용 서버의 오류.

## 21.12 측정

한 프레임에 요청 1, 16, 128개일 때의 CPU 기록 시간과 GPU 시간을 잰다. UE처럼 요청마다 대상과 readback이 하나다. 16개가 CPU 0.2 ms를 넘으면 한 프레임의 요청을 텍스처 하나의 픽셀들로 묶어 readback을 하나로 줄인다. 요청과 답의 형식은 바뀌지 않는다.
