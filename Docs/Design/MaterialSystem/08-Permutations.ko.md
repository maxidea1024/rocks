# 머티리얼 시스템(MaterialSystem) 설계

## 8. 퍼뮤테이션

### 8.1 UE 5.8 방식

| 항목 | UE 5.8 | 근거 |
|---|---|---|
| 머티리얼 요약 | `FMaterialShaderParametersBase`: 영역·shading model 집합·블렌드 모드·품질·feature level·customized UV 수와 64+10개 비트 플래그(`bIsMasked`, `bIsUsedWith{SkeletalMesh, MorphTargets, …}`, `bMaterialMayModifyMeshPosition` 등) | `RE/Public/MaterialShared.h:1152–1271` |
| 거르기 | 머티리얼 셰이더는 셰이더 타입의 거르기만, 메시 머티리얼 셰이더는 vertex factory 거르기 AND 셰이더 거르기. pipeline은 모든 단계가 통과해야 한다 | `RE/Private/Materials/MaterialShader.cpp:1999–2002`, `RE/Private/Materials/MeshMaterialShader.cpp:178–186`(pipeline `:187–215`) |
| 레이아웃 | 모든 머티리얼 셰이더 타입×퍼뮤테이션, pipeline, 정렬된 vertex factory마다 거른 결과로 셰이더 맵 layout을 만든다 | `RE/Private/Materials/MaterialShader.cpp:3210–3310` |
| 사용 플래그 | `EMaterialUsage`. 에디터에서 처음 쓰일 때 플래그를 자동으로 켜고 패키지를 dirty로 한다(`bAutomaticallySetUsageInEditor` 기본 true). 게임에서는 "Default Material will be used in game" 경고 | `RE/Public/Materials/MaterialInterface.h:76–120`, `RE/Private/Materials/Material.cpp:1873–1983`, `RE/Public/Materials/Material.h:934` |
| 사용 플래그 거르기 예 | GPU skin vertex factory는 skeletal·morph 사용이 없으면 제외 | `RE/Private/GPUSkinVertexFactory.cpp:850–863` |
| 품질 수준 | Low·High·Medium·Epic(열거 순서). Quality Switch가 실제로 다른 입력을 가질 때만 그 수준을 "사용"으로 표시하고, 사용하지 않는 수준은 기본 리소스 하나로 공유 | `RE/Public/SceneTypes.h:129–139`, `RE/Private/Materials/MaterialCachedData.cpp:625–637`, `RE/Private/Materials/Material.cpp:2684–2720` |
| 쿠킹 품질 | 플랫폼 품질 override와 `bDiscardQualityDuringCook` | `RE/Private/Materials/MaterialInterface.cpp:374–398` |
| 노드 미리보기 | 로컬 vertex factory의 NoLightMap BasePass만 컴파일 | `ED/MaterialEditor/Private/MaterialEditor.cpp:351–376` |

### 8.2 Rocks 축

| 축 | 정하는 곳 | 줄이는 규칙 |
|---|---|---|
| 머티리얼 static 변형 | 머티리얼·인스턴스의 static 값·기본 속성(9.5절) | 결과가 같은 변형 공유(8.5절) |
| pass 셰이더 타입 × pass 퍼뮤테이션 | Renderer 스펙 14.3절 테이블·퍼뮤테이션 차원(`RendererShaders`) | `MaterialShaderTraits` 거르기(8.3절). pass 퍼뮤테이션 차원 수는 Renderer가 선언하고 상한을 둔다 |
| 정점 입력 타입 | RenderBase 10.2절 | 사용 대상(8.4절) AND 정점 입력 타입 거르기 |
| 형식 | TargetProfile `shaderFormats`(셰이더 시스템 12.3절) | 형식 기능 거르기(요구 기능·기능 등급) |
| 품질 수준 | 프로필의 쿠킹 품질 목록 | 실제로 다른 수준만(8.5절) |
| 렌더 경로 | 축이 아니다 | pass 셰이더 타입이 경로를 정한다(GBuffer는 Deferred, ForwardOpaque·DepthAux는 Forward+, Depth·ShadowDepth·Translucent 등은 공통, Renderer 14.3절). Render Path Switch는 pass job의 `#if`로 풀린다(6.3절) |

머티리얼 하나의 job 수 = (static 변형, 품질 수준, pass 셰이더 타입, pass 퍼뮤테이션, 정점 입력 타입, 형식) 조합 가운데 거르기를 통과한 것마다 그 pass의 단계 수(VS·PS)를 더한 값이다.

### 8.3 머티리얼 셰이더 특성과 거르기

`MaterialShaderTraits`(MaterialSchema)는 번역 결과에서 나온다. UE에서 번역 결과로 만드는 머티리얼 셰이더 파라미터(`RE/Public/MaterialShared.h:1287–1290`)와 같은 성격이다.

| 필드 | 뜻 |
|---|---|
| domain, blendMode, twoSided | 영역·블렌드 모드(번호는 Renderer 14.2절)·양면 |
| shadingModels | 쓰는 shading model 집합(Renderer 14.2절 번호, 10.3절) |
| translucencyPass, writesVelocity, castsShadow | 투명 pass 종류·velocity 쓰기·그림자 caster(Renderer 14.5절 정적 속성) |
| castsRayTracedShadow | 광선으로 구하는 그림자를 드리우는가(RayScene 1.4절 — UE `bCastRayTracedShadows`, 버전 23). 셰이더는 읽지 않는다 |
| usesWpo, usesPreviousWpo, usesPdo, usesOpacityMask | 정점 변형·깊이 변경·마스크 |
| animatesPixelShape | opacity mask(Masked만)나 pixel depth offset이 시간이나 카메라에 따라 달라지는가(버전 28). 결과의 IR에서 닿는 값으로 정한다([VirtualShadows 9.7절](../VirtualShadows/09-CacheBuild.ko.md)). 렌더러가 그림자를 캐시에 둘 수 있는지 정할 때 읽고, 셰이더는 읽지 않는다 |
| requiredCapabilities | scene color·scene depth·GBuffer 읽기·dual source blend 등(6.4절 capability) |
| customOutputs | 이름 있는 custom 출력 목록 |
| isDefaultMaterial, isSpecialEngineMaterial | 엔진 기본 머티리얼 여부(항상 컴파일 대상) |
| quality | 번역한 품질 수준 |
| decalWrites, decalResponse | DeferredDecal이 쓰는 속성 비트(연결 출력 — Renderer 30.5절 개정 133)와 Surface 머티리얼의 DBuffer 응답(버전 4) |
| clearCoatBottomNormal | ClearCoat 아래 법선으로 번역했는가(Renderer 32.4절 RS9a2 — 버전 5) |
| irisNormal | Eye 홍채 법선으로 번역했는가(Renderer 32.10.4절 RS9b5b — UE `r.IrisNormal`, 버전 7). Eye를 내는 번역만 번역 대상 `irisNormal`(프로필 셰이더 설정)을 읽고 생성 정의 `IRIS_NORMAL`을 쓴다. 아니면 false |
| usedSceneTextures, usesDBufferLookup | 읽는 scene texture id 집합(32 bit — UE `UsedSceneTextures`)과 DBuffer 조회 여부(UE `bUsesDBufferTextureLookup`) — Renderer 28.7.1절 개정 227이 Forward+ view의 GBuffer 읽기·Deferred view의 DBuffer 조회 경고에 쓴다(버전 6) |
| lightFunctionAtlasCompatible | 광원 함수 atlas에 그릴 수 있는가(UE `bIsLightFunctionAtlasCompatible` — HLSLMaterialTranslator.cpp:1769: 결과에서 닿는 월드 위치 문맥 값·scene texture·사용자 scene texture가 없고 번역 결과 `manipulatesTexCoords`(UE `bPotentiallyManipulateTexCoords` — TextureCoordinate 노드, Coordinates를 이은 이름 있는 텍스처 parameter 표본을 번역함)가 거짓, 또는 설정 `lightFunctionAtlasCompatible`(UE `bForceCompatibleWithLightFunctionAtlas`)). LightFunction 영역만 값이 있고 다른 영역은 거짓이다. Renderer 32.14.7절 RS9e4가 광원 함수 atlas 배정·`LightFunctionAtlasPixel` 거르기에 쓴다(버전 8) |

**유도 규칙(MS3c — `MakeMaterialShaderTraits`).** domain·blendMode·twoSided는 번역 입력의 기본 속성 그대로다. isSky는 Surface 영역의 `isSky`다(판 15). alwaysEvaluatesWpo는 WPO를 쓰는 머티리얼의 `alwaysEvaluateWorldPositionOffset`이다(판 16). responsiveAntialiasing은 반투명 블렌드일 때만 기본 속성 그대로다(판 17). hasPixelAnimation은 Surface 영역의 Opaque·Masked일 때만 기본 속성 그대로다(판 18). usesTemporalResponsiveness와 usesMotionVectorOffset은 `TemporalResponsivenessOutput`·`MotionVectorWorldOffsetOutput` 결과가 있을 때, velocityFromDepth는 writesVelocity인 반투명일 때 `translucencyVelocityFromDepth`다(판 19). composesTransmittance는 번역 결과가 색 투과 합성을 쓰는가다(생성 원문의 `MATERIAL_COMPOSES_TRANSMITTANCE`와 같다 — 판 21, LayeredSurface 10.3절). quality는 번역이 품질 칸을 읽었을 때(`consultedTarget`의 Quality)만 번역 대상 품질이고 아니면 None이다 — 품질을 읽지 않은 번역은 수준마다 같은 결과라 셰이더 집합 id도 같아야 한다(8.5절 공유). shadingModels·customOutputs는 번역 결과 그대로(customOutputs는 결과가 있는 출력 이름, 6.11절 테이블 순서). translucencyPass는 반투명 블렌드 모드(Translucent 이상)일 때만 `translucency.pass`, 아니면 기본값이다. writesVelocity는 불투명·Masked면 메시 위치를 바꿀 수 있거나(UE `MaterialMayModifyMeshPosition` — WPO·PDO·first person 출력, displacement는 Rocks가 아직 lowering하지 않는다) temporal 반응성·motion vector offset 출력이 있거나 `hasPixelAnimation`, 반투명이면 `outputTranslucentVelocity`다. castsRayTracedShadow는 Surface 영역의 `castRayTracedShadows`이고 다른 영역은 참이다(판 24). castsShadow는 UE `ShouldCastDynamicShadows`다: shading model이 SingleLayerWater 하나뿐이면 false, 아니면 불투명·Masked이거나 반투명 전용 블렌드(Translucent·TranslucentColoredTransmittance — UE `IsTranslucentOnlyBlendMode`)이면서 `castDynamicShadowAsMasked`다(Additive·Modulate·AlphaComposite·AlphaHoldout은 false). usesWpo·usesPreviousWpo·usesPdo는 그 결과가 있고 상수 0이 아닐 때(생성 원문의 `MATERIAL_USES_*` 정의와 같은 판정 — 7.3절), usesOpacityMask는 Masked일 때다(생성 원문과 같다). requiredCapabilities는 정점 문맥(Vertex·VertexPrevious·정점 custom 출력)과 픽셀 문맥(그 밖 진입점)의 문맥 기능 합집합 둘과 번역이 기록한 최소 기능 등급이다. isDefaultMaterial·isSpecialEngineMaterial은 `engineDefaultMaterial`이다. decalWrites는 DeferredDecal 영역일 때 번역 결과의 연결 속성(Renderer 30.5절 개정 133 — UE `ComputeDecalBlendDesc`)이고 아니면 0, decalResponse는 Surface 영역일 때 기본 속성 `decalResponse`이고 아니면 None이다. usedSceneTextures는 결과에서 닿는(IR 모듈에 남은 — DCE 뒤) 문맥 값으로 정한다: SceneTextureLookup의 상수 id(32 미만만 — 사용자 scene texture는 UE처럼 넣지 않는다, `SetIsSceneTextureUsed` MaterialShared.h:932–938), SceneColorAt은 SceneColor(0 — UE `SceneColor` HT:8377), SceneDepthAt·SphericalParticleOpacity는 SceneDepth(1 — UE `bUsesSceneDepth` HT:1803, SceneDepth·DepthFade·SphericalParticleOpacity). UE는 컴파일한 식에서만 마커를 세우므로(결과에서 닿는 식만 컴파일) 닿는 값 기준과 같다. SceneTextureViewSize(크기만)는 세지 않는다(UE도 `UseSceneTextureId`를 lookup에서만 부른다 — HT:8182). id가 상수가 아니면 계약 위반(InvalidArgument)이다(번역이 늘 상수로 만든다). usesDBufferLookup은 닿는 DBufferTextureLookup이 있는가다(UE `SetIsDBufferTextureLookupUsed` HT:8408 — decal 응답으로 세우는 `UsedDBufferTextures`와 따로). **정규 바이트**(little-endian): 형식 버전 u32, domain·blendMode·translucencyPass·quality·최소 등급 u8, 불 값 9개 u8(twoSided·writesVelocity·castsShadow·usesWpo·usesPreviousWpo·usesPdo·usesOpacityMask·isDefaultMaterial·usesDistortion — 버전 3), shadingModels u32, 정점·픽셀 기능 u32 둘, 표면 저장 배치(버전 2 — 6.11절 LS-G3: 종류·분류·closure 수·화소당 uint u8 넷, 기능 u16, 단순화 u8 — closure 0·범위 밖 종류·분류·기능 비트는 손상), decalWrites·decalResponse u8 둘(버전 4 — 범위 밖 비트·값은 손상), clearCoatBottomNormal u8(버전 5), irisNormal u8(버전 7 — byte 40), usedSceneTextures u32·usesDBufferLookup u8(버전 6 — 1 넘는 불 값은 손상), custom 출력 수 u32와 이름마다 길이 u32 + UTF-8. surface는 번역 결과 `surfaceLayout` 그대로다.

pass 셰이더 타입의 거르기 함수 서명은 `bool ShouldCompile(const MaterialShaderTraits&, VertexInputTypeId, PermutationId, FormatId)`이다. 정점 입력 타입의 거르기는 `bool ShouldCompile(const MaterialShaderTraits&, FormatId)`이다. 두 거르기는 결정적이어야 한다(등록 순서·실행 순서와 무관한 순수 함수). 셰이더 시스템 P14의 "형식·퍼뮤테이션 거르기 함수"에 머티리얼 인자를 더한 것이다(16절 MSR5). pass 셰이더 타입이 custom 출력을 요구하면 그 출력이 없는 머티리얼은 거른다.
- 사용 대상(정점 입력 타입 집합)은 특성에 넣지 않는다. 원문과 무관한 쿠킹 입력이라 job 목록만 바꾼다(8.4절).
- 쿠커가 두 거르기를 장치 없이 실행해야 하므로 pass 셰이더 타입은 `RendererShaders`(Renderer 3.2절)에, 정점 입력 타입 선언은 장치 없는 모듈(16절 MRB8)에 있어야 한다.

### 8.4 사용 대상(정점 입력 타입)

UE는 에디터에서 사용 플래그를 자동으로 켜고 패키지를 dirty로 만든다. 게임에서 빠진 플래그는 기본 머티리얼로 대체된다(8.1절). Rocks는 다음과 같이 한다(결정 MD6).
- **선언.** `Material.usage`에 정점 입력 타입 집합을 저장한다. 새 머티리얼의 기본값은 엔진 기본 정점 입력과 static mesh 정점 입력이다(메시 정점 입력 타입은 메시 단계에서 정한다).
  - 메시 에셋 스펙의 요구(MeshAnimationAssets MR4, 2026-11-20): 메시 정점 입력 타입은 정적 메시용과 skinned 메시용 둘이다(stream 집합은 RenderBase 10.4절 끝 "메시 에셋 요구"). 이름은 RenderBase RB5가 정하고 이 집합에 등록한다. skinned 메시 정점 입력은 morph 적용 여부를 정점 입력 타입의 특성으로 갖는다(UE `bUsedWithMorphTargets`에 대응 — morph 변화량은 정점 stream이 아니라 렌더러가 적용하므로 머티리얼 원문은 바뀌지 않고 job 목록만 바뀐다). 쿠킹 유도는 스킨 메시의 morph target 유무로 한다.
- **정점 입력 이름(개정 60, 메시 rocks-33과 정함).** `StaticMesh`(정적 메시), `SkinnedMesh`(skinned 메시 — 늘), `SkinnedMeshMorph`(morph target이 있는 skinned 메시 — `SkinnedMesh`와 함께, UE `bUsedWithMorphTargets`·morph 쪽 GPU skin vertex factory). MaterialSchema `StaticMeshVertexInputName`·`SkinnedMeshVertexInputName`·`SkinnedMeshMorphVertexInputName`이고, 메시는 쓰는 이름마다 패키지 태그 `VertexInputType`을 낸다(12.8절 MS3g). 렌더러는 같은 이름으로 정점 입력 타입을 등록한다(RenderBase 10.2절 — 등록 전인 이름도 Record에 담기고 셰이더 컴파일은 등록된 타입만 짝짓는다).
- **쿠킹 유도.** 쿠커는 AssetIndex의 역방향 Hard 의존으로 이 머티리얼(과 그 인스턴스)을 쓰는 메시 에셋 전체의 정점 입력 타입을 모아 선언과 합친다. 쿠킹 대상 집합이 아니라 프로젝트 전체에서 모으므로, 부분 쿠킹과 전체 쿠킹의 결과가 같다.
  - 유도한 집합은 머티리얼 cookKey의 지역 입력이다. 메시가 새로 생기거나 바뀌면 cookKey가 달라져 부분 쿠킹 대상에 든다(AssetSystem 10절 "cookKey가 달라진 항목", 16절 MAS5).
  - 번역 키·번역 결과에는 넣지 않는다. 원문은 사용 대상과 무관하고, 사용 대상은 job 목록만 바꾼다.
- **Plume 사용 대상(개정 127 — Plume PUR2).** 이름은 `PlumeSprite`·`PlumeRibbon`·`PlumeMesh`다(UE `bUsedWithNiagaraSprites`·`bUsedWithNiagaraRibbons`·`bUsedWithNiagaraMeshParticles` — `RE/Public/Materials/Material.h:751–759`). 정점 입력 타입과 이름 상수는 렌더러가 등록한다(개정 168·168 — Renderer 53.13절: `PlumeSpriteVertexInputName`은 FU13a, `PlumeRibbonVertexInputName`은 FU13b, `PlumeMeshVertexInputName`은 FU13c). 쿠킹 유도는 메시와 같은 길이다: 머티리얼을 Hard로 참조하는 Plume 에셋이 렌더러 종류마다 패키지 태그 `VertexInputType`을 낸다(12.8절 MS3g). 에디터는 아래 "에디터 보조"대로 자동으로 켜지 않고 진단과 명령을 낸다(UE의 자동 켜기·dirty와 다르다 — 결정 MD6). 쿠킹·실행 중 빠졌으면 기본 머티리얼 + 오류 진단이다(11.3절). Plume 10.8절의 "편집기에서 자동으로 켜고"는 이 규칙으로 고친다.
- **지형 사용 대상(개정 143 — 지형 TNR4 접수, 렌더러 45장).** 이름은 `Terrain`이다(UE `bIsUsedWithLandscape` — `RE/Public/MaterialShared.h:1219`, 지형 정점 팩토리는 이 마커나 special engine material일 때만 컴파일 — `Landscape/Private/LandscapeRender.cpp:3728`). MaterialSchema `TerrainVertexInputName`이고 렌더러가 같은 이름으로 정점 입력 타입을 등록한다(렌더러 45.2.4절 — 단계 TNR1b). 쿠킹 유도는 없다(개정 158 — TNR4a의 `TerrainMaterial` 태그를 없앰). 지형은 원본 머티리얼을 그대로 그리지 않고 조합 머티리얼(지형 14.5절의 파생 에셋)을 그리며, 생성기가 조합에 `Terrain`을 더하고 메시 정점 입력을 뺀다. 그래서 원본은 지형 셰이더를 컴파일하지 않는다. 머티리얼에 `Terrain`을 직접 선언하는 것은 그대로 된다. 에디터는 Plume처럼 자동으로 켜지 않고 진단과 명령을 낸다(결정 MD6). 쿠킹·실행 중 빠졌으면 기본 머티리얼 + 오류 진단이다(11.3절). 처음 요청 기록: 지형 10.3절(2026-12-17).
- **스플라인 메시 사용 대상(개정 179 — 렌더러 56.8절).** 이름은 `SplineMesh`이고 상수는 MaterialSchema `SplineMeshVertexInputName`이다(UE `bUsedWithSplineMeshes` — `RE/Public/Materials/Material.h:786`). 메시 에셋은 자기가 휘어 그려질지 모르므로 놓은 쪽이 태그를 낸다. 레벨은 `VertexInputAsset.SplineMesh`에 메시와 바꾼 머티리얼의 id를 하나씩 싣는다. 머티리얼은 자기(또는 자기 인스턴스)의 id이거나 자기를 쓰는 메시의 id일 때만 이 입력을 더한다. 스플라인 메시가 든 prefab은 `MeshVertexInputType`에 `SplineMesh`를 싣고, 그 prefab이 참조하는 메시와 머티리얼 전부가 더한다. 레벨에 놓은 prefab이 바꾼 값과 실행 중 할당은 선언이 필요하다. 지형 조합 머티리얼은 메시 정점 입력을 뺄 때 이것도 뺀다.
- **Render target 사용 대상(개정 185).** 이름은 `RenderTargetQuad`이고 상수는 MaterialSchema `RenderTargetQuadVertexInputName`이다. 머티리얼을 render target에 그리는 사각형([Render target 텍스처](../RenderTargetTexture/README.ko.md) 7.3절)만 쓴다. 그리는 코드만 아는 용도라 유도하지 않고, Surface 머티리얼에 직접 선언한다. UserInterface 머티리얼은 이미 쿠킹한 UI 셰이더로 그리므로 선언하지 않는다. 이 이름은 `StaticMesh`를 더하는 규칙(개정 126)에 들지 않는다. 지형 조합 머티리얼은 이것도 뺀다.
- **스킨 사용 대상의 기본 입력(개정 126).** 최종 정점 입력 목록(선언 + 유도 + 변형 override)에 `SkinnedMesh`·`SkinnedMeshMorph`·`SkinnedMeshCloth`나 `PlumeSprite`(개정 168)·`PlumeRibbon`·`PlumeMesh`(개정 169), `SplineMesh`(개정 179)가 있고 `StaticMesh`가 없으면 쿠커가 Record에 `StaticMesh`를 더한다. UE 5.8은 skeletal mesh 사용 머티리얼이면 `bUsedWithStaticMesh`가 꺼져 있어도 local vertex factory를 컴파일한다(GPU skin cache passthrough — `RE/Private/LocalVertexFactory.cpp:316–320`). Rocks 렌더러는 스킨 pass를 열기 전에 `StaticMesh` 기본 pass의 완전성을 검사한다(`RendererGpu` bundleState). 변형이 `StaticMesh`를 빼도 스킨 입력이 남으면 다시 들어간다(UE와 같다 — 판정은 최종 사용 플래그로 한다). 선언·유도·변형 override는 이미 cookKey 입력이라 키는 그대로이고, 처리 규칙이 바뀌어 처리기 버전 Guid를 올린다(Material 2, 인스턴스 4). 유도 목록(`DeriveMaterialVertexInputs`)은 참조자 태그 그대로다. 렌더 breakwater 78c593929(유도 목록에 더함)를 이 자리로 옮겨 반입했다 — 유도에 더하면 스킨만 선언하고 참조자가 없는 머티리얼과 변형 제거를 놓친다.
- **실행 중 할당.** 코드가 실행 중에 머티리얼을 다른 정점 입력 타입 메시에 붙이는 경우는 쿠커가 알 수 없으므로 선언이 필요하다. 빠졌으면 기본 머티리얼 + 진단이다(11.3절).
- **에디터 보조.** 에디터에서 처음 쓰는 조합이 생기면 머티리얼을 자동으로 바꾸지 않고, "사용 대상에 추가" 진단과 명령을 낸다. 에셋을 사용자 동의 없이 dirty로 만들지 않는다.

### 8.5 증가 억제와 보고

- **품질 수준.** 쿠킹 품질 목록은 프로필이 정한다(기본은 하나). 그래프에 Quality Switch가 없거나 그 수준의 입력이 기본 입력과 같으면 그 수준은 기본 번역을 공유한다(UE와 같은 판정, `RE/Private/Materials/MaterialCachedData.cpp:625–637`). 공유는 결과로 정한다: 번역 키에는 품질이 늘 들어가고, 품질 칸을 읽지 않은 번역(`consultedTarget`)은 같은 실행에서 다른 수준이 재사용하며, 결과가 같으면 셰이더 집합 id가 같아 artifact·셰이더가 하나다(12.8절).
- **static 변형 공유.** (루트 머티리얼, 사슬 전체를 합쳐 정규화한 static 값, 합친 기본 속성 override)가 같으면 같은 변형이다. 중간 인스턴스가 달라도 이 셋이 같으면 번역 키가 같다(12.2절). 번역 결과가 같은 서로 다른 조합은 셰이더 집합 id가 같아(8.6절) 셰이더를 한 번만 담는다.
- **dynamic 파라미터는 퍼뮤테이션을 만들지 않는다**(계획 14.1절). Dynamic Bool 파라미터는 셰이더 분기로 낸다. UE도 static bool의 `DynamicBranch`를 uniform 분기로 컴파일한다(`RE/Public/Materials/MaterialExpressionStaticBoolParameter.h:22, 31–32`, `RE/Private/Materials/HLSLMaterialTranslator.cpp:8925–8945`).
- **보고.** 쿠커는 머티리얼마다 축별 수와 job 수, 프로필 전체 합계를 보고한다(계획 14.1절 "증가량을 cooker가 보고" — 이전 쿠킹 대비 증감은 두 쿠킹 보고서의 stat 비교로 본다, 12.8절 MS3e). 머티리얼당 job 수가 프로필의 경고 상한(`materialShaderJobWarning`)을 넘으면 경고, 오류 상한(`materialShaderJobError`)을 넘으면 쿠킹 오류다(둘 다 0이면 꺼짐 — 프로젝트 프로필 파일이 칸별로 덮으므로 프로젝트 설정이기도 하다, 개정 54).
- **편집 중.** 에디터 미리보기는 호스트 형식 하나·정점 입력 하나·미리보기 pass만 컴파일한다(11.4절).

### 8.6 조회 키

머티리얼 셰이더의 런타임 조회 키는 `(셰이더 타입, 정점 입력 타입, 머티리얼 셰이더 집합 id, 퍼뮤테이션 ID, 단계)`다.
- 셰이더 시스템 12.2절 키 + RenderBase SX4(정점 입력 타입) + SX5(묶음 id)에 해당한다.
- 머티리얼 셰이더 집합 id = SHA-256(셰이더 집합 형식 버전, 생성 원문(길이 앞붙임), layout 서명, `MaterialShaderTraits` 정규 바이트)이다. layout 서명은 셰이더가 보는 상수 블록 모양(float4 수와 멤버마다 칸 종류·float4 번호·첫 성분·성분 수)의 SHA-256이다 — IR 값 번호·프로그램 명령 번호는 셰이더 코드와 무관하므로 넣지 않는다. 번역 결과 **내용**의 hash다. 번역 너겟 키에는 툴체인 지문이 들어가 도구 빌드(툴체인)마다 다르므로(셰이더 시스템 10절) 키로 id를 만들면 쿠킹 패키지가 호스트마다 달라진다. 내용 hash는 호스트와 무관하고, 결과가 같은 서로 다른 번역 입력은 같은 id가 된다.
- 엔진 전역 셰이더는 묶음 id 0이다(RenderBase SX5).
