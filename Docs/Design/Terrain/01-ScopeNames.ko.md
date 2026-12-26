# 지형 — 1. 범위·목표·이름

[목차](README.ko.md)

## 1. 범위·목표·이름

### 1.1 목표

UE 5.8 Landscape와 같은 기능의 지형을 **런타임과 에디터 모두** 갖춘다. 완료는 다음 흐름이 사람 손을 거치지 않는 시험과 실제 Strata 화면에서 함께 통과하는 것이다.

1. Strata에서 새 지형을 만든다(빈 평지 또는 16 bit 높이 파일 가져오기).
2. Sculpt·Smooth·Flatten·Ramp·Noise·Erosion 도구로 높이를 고치고, Paint 도구로 칠 layer를 칠한다. 실행 취소·다시 실행이 된다.
3. edit layer를 더하고 끄고 순서를 바꾸고 합친다(Collapse). spline으로 길을 내면 높이와 칠이 바뀐다.
4. 저장하고 다시 열어 같은 결과를 본다. 쿠킹한 게임에서 같은 모양·같은 충돌·같은 grass가 나온다.
5. 캐릭터가 지형 위를 걷고(충돌), navmesh가 지형을 따른다.

### 1.2 들이는 것

UE `Landscape` 런타임 모듈과 `LandscapeEditor` 에디터 모듈의 기능을 들인다. 경로·심볼 근거는 각 장에 있다.

- **데이터**: component 격자(quad·subsection), 16 bit 높이, 칠 layer weight, 구멍(visibility layer), edit layer(표준·spline·절차, 상한 8), 공유 속성 상속 규칙(UE `LandscapeInherited`·`LandscapeOverridable`), LOD 그룹(`LODGroupKey` — TND16).
- **렌더**: 정점 단위 연속 LOD와 morph, heightmap mip = LOD 높이, 이웃 경계 LOD 일치(같은 LOD 그룹의 다른 지형 포함), component별 스트리밍 LOD bias, weightmap 기반 지형 머티리얼과 칠 layer 조합 머티리얼 instance, 런타임 머티리얼 파라미터(UE `SetLandscapeMaterial*ParameterValue`), 지형 머티리얼 노드 8개, 그림자·custom depth·표시 거리, LOD 설정(화면 크기·분포·품질별 설정).
- **충돌**: component마다 heightfield 충돌(복잡·단순 mip, 단순·복잡 질의 구분), 칸 구멍, 칸마다 물리 머티리얼(우세 layer), 높이 질의 API, 내비게이션 입력(수집 방식 포함).
- **편집**: edit layer 병합(높이 4가지 섞기, weight 3가지 섞기와 layer 사이 weight blending 두 방식, layer마다 양자화), 법선·mip 생성, 실행 취소.
- **spline**: 제어점·segment, 높이·칠 래스터(edit layer), spline 메시, 텍스트 복사·붙이기, spline component를 지형에 적용(UE `EditorApplySpline`).
- **grass**: grass type 에셋, 머티리얼 출력에서 grass map 생성, 인스턴스 배치(격자·Halton, component 분할), 거리별 생성·폐기, 켜기·끄기(UE `SetGrassEnabled`).
- **스트리밍·쿠킹**: region(UE streaming proxy) 단위 데이터, 쿠킹 렌더 데이터·충돌 데이터·grass map, 이웃 component 가장자리 일치(UE 런타임 edge fixup 대신 쿠킹 때 맞춤 — 9.3절), 쿠킹 heightmap 저장 압축(TND17).
- **에디터**: 지형 편집 모드(Manage·Sculpt·Paint), 도구 21개(UE 22개에서 BlueprintBrush를 뺌, MoveToLevel은 Move to Region), 브러시 7종, 도구 설정 패널, edit layer 목록, 칠 layer 목록, 보기 모드(LOD·layer 사용·Layer Density·Layer Debug·Layer Contribution·Wireframe on Top), 가져오기·내보내기(PNG 16 bit·R16·R8, 기존 지형 가져오기 변환), 새 지형·크기 바꾸기·component 추가·삭제·region 옮기기, 선택 영역 mask, 영역 복사·붙이기(gizmo), 대칭(mirror), Flatten 높이 eyedropper.

### 1.3 들이지 않는 것·뒤로 미루는 것

| 항목 | 처리 | 이유 |
|---|---|---|
| edit layer 없는 옛 지형, XYOffset·Retopologize 도구 | 들이지 않는다 | UE 5.7에서 폐기(`L/Public/LandscapeDataAccess.h:16`, `L/Classes/Landscape.h:215`) |
| `ULandscapeMeshCollisionComponent` | 들이지 않는다 | UE 5.7 폐기(컴포넌트 카탈로그 8장 테이블) |
| 런타임 edge fixup(`ULandscapeHeightmapTextureEdgeFixup`·`FLandscapeGroup`·`landscape.PatchStreamingMipEdges`) | 들이지 않는다 | 쿠킹 때 맞춘다(TND15 — 9.3절) |
| 정적 조명 lightmap(`LandscapeLight.cpp`, `StaticLightingResolution`, `bCastStaticShadow`) | 들이지 않는다 | Rocks 정적 조명 굽기 계획이 생길 때 그 문서가 정한다(렌더러 RS7 `StaticLighting::Baked` 표본) |
| Nanite 지형(`ULandscapeNaniteComponent`) | 후속 TN15 | Polyte 선행(카탈로그 8장) |
| runtime virtual texture 그리기 | 후속 TN15 | 렌더러에 RVT가 없다 |
| ray tracing 지형 형상 | 후속 | 렌더러 RS11 `RayScene` 뒤 |
| Blueprint brush(`ALandscapeBlueprintBrushBase`)·Blueprint 사용자 도구(`LE/Private/LandscapeEdModeBPCustomTools.cpp`) | 후속 TN15에서 Sparks 스크립트 brush·사용자 도구로 | Rocks에는 Blueprint가 없다. 같은 자리(절차 edit layer)는 5장이 먼저 마련한다 |
| LandscapePatch 플러그인(`Engine/Plugins/Editor/LandscapePatch` — 메시에 붙는 patch edit layer) | TN15a–TN15d(15장) | 절차 edit layer 위에 선다 |
| GPU 물리 머티리얼 출력(`LandscapePhysicalMaterial.cpp`), `bBakeMaterialPositionOffsetIntoCollision` | TN15e([4.7절](04-MaterialCollision.ko.md)) | 우세 layer 방식(4.3절)이 먼저 |
| 머티리얼 위치 오프셋을 충돌에 굽기(`bBakeMaterialPositionOffsetIntoCollision` — `L/Classes/LandscapeProxy.h:868`) | 후속 TN15 | GPU 머티리얼 읽기(TNR10)와 같은 경로를 쓴다 |
| render target으로 그리기·가져오기·내보내기(`ALandscape::RenderHeightmap`·`RenderWeightmap(s)` — `L/Classes/Landscape.h:355–381`, `LandscapeProxy.h:1259·1575–1586`) | 후속 TN15 | Rocks에 render target 에셋이 생길 때. 같은 데이터는 파일 가져오기·내보내기(8.8절)로 다룬다 |
| distance field·간접 조명 영향·holdout 마커(`bAffectDistanceFieldLighting`·`bAffectDynamicIndirectLighting`·`bHoldout` — `LandscapeProxy.h:751–782·818`), component `bUseAsOccluder` | 렌더러 기능이 생길 때 | 렌더러에 그 기능이 생기면 공유 속성과 `TerrainRenderDesc` 마커를 함께 더한다(VSM 묶음과 같은 규칙 — 2.5절) |
| foliage 칠 도구 | 범위 밖 | UE도 Foliage 모듈(별개 편집 모드)이다. 식생 문서가 정한다 |
| 모바일 weightmap 배열(`MobileWeightmapTextureArray`) | 렌더 단계에서 판단 | GL ES 경로가 텍스처 수 상한에 걸리면 그때 넣는다(3.7절) |
| 게임 쪽 칠 layer weight 질의 | 들이지 않는다 | UE `GetLayerWeightAtLocation`도 에디터 전용이다(`L/Classes/LandscapeComponent.h:1116–1285` `WITH_EDITOR`). 4.4절 |

### 1.4 이름

Rocks 이름은 Terrain이다(2026-12-15 사용자 결정). UE 이름은 이 테이블과 근거 열에만 쓴다.

| UE 5.8 | Rocks | 비고 |
|---|---|---|
| 모듈 `Landscape` | 모듈 `Terrain` | 런타임 |
| 모듈 `LandscapeEditor` | 모듈 `TerrainEditor` | Editor 그룹 |
| (없음 — 런타임 모듈에 섞임) | 모듈 `TerrainTools` | Developer 그룹: 병합·편집 데이터·도구 계산·가져오기·내보내기 형식·쿠킹 변환(TND2) |
| 머티리얼 식 8개(`L/Classes/Materials/`) | 모듈 `TerrainMaterial`(Developer) 노드 `Terrain.*` | 머티리얼 19.7절 등록(접두 규칙 예외 — 10.4절) |
| `ALandscapeProxy` | `TerrainProxy`(추상 Actor) | 공유 속성·component 목록 |
| `ALandscape` | `Terrain`(Actor) | 지형 하나의 주인: edit layer 목록, 공유 속성 원본 |
| `ALandscapeStreamingProxy` | `TerrainRegion`(Actor) | 격자 한 칸의 component를 갖는다 |
| `ULandscapeInfo` | `TerrainInfo` | 같은 지형 GUID의 proxy·component 색인(World 안, 저장 안 함) |
| `ULandscapeComponent` | `TerrainComponent` | 렌더 단위 |
| `ULandscapeHeightfieldCollisionComponent` | `TerrainCollisionComponent` | 카탈로그 CD18 |
| `ULandscapeSplinesComponent` | `TerrainSplinesComponent` | |
| `ULandscapeSplineControlPoint`·`ULandscapeSplineSegment` | `TerrainSplinePoint`·`TerrainSplineSegment` | |
| `ALandscapeSplineActor`·`ILandscapeSplineInterface` | `TerrainSplineActor`·`TerrainSplineOwner` | World Partition 지형의 spline(6.1절 5) |
| `ALandscapeSplineMeshesActor` | `TerrainSplineMeshesActor` | 만든 spline 메시(8.13.5절) |
| `UControlPointMeshComponent` | `ControlPointMeshComponent` | 일반 이름(카탈로그 그대로) |
| `ULandscapeMeshProxyComponent` | `TerrainMeshProxyComponent` | HLOD(CM19) |
| `ULandscapeLayerInfoObject` | `TerrainLayerInfo`(에셋) | 칠 layer 정의 |
| `ULandscapeGrassType` | `TerrainGrassType`(에셋) | |
| `UGrassInstancedStaticMeshComponent` | `GrassInstancedStaticMeshComponent` | 카탈로그 그대로(ISM 상속) |
| `ULandscapeEditLayerBase` | `TerrainEditLayer`(추상) | |
| `ULandscapeEditLayer` | `TerrainStandardLayer` | 도구로 고치는 표준 layer |
| `ULandscapeEditLayerSplines` | `TerrainSplineLayer` | |
| `ULandscapeEditLayerProcedural` | `TerrainProceduralLayer`(추상) | |
| `ULandscapePatchEditLayer`, `ULandscapePatchComponent` | `TerrainPatchLayer`, `TerrainPatchComponent` | 15장 |
| `ULandscapeCircleHeightPatch`, `ULandscapeTexturePatch` | `TerrainCircleHeightPatch`, `TerrainTexturePatch` | 15장 |
| `FLandscapeEditDataInterface` | `TerrainEditData` | 편집 읽기·쓰기 접점(TerrainTools) |
| `FChange`(지형 편집 기록) | `TerrainRectChangeStep` | Strata `StructuralStep` 구현(5.7절) |
| `ULandscapeSubsystem` | `TerrainWorldSubsystem` | |
| `ULandscapeSettings` | `TerrainSettings` | 프로젝트 설정 |
| `FLandscapeRenderSystem`·`FLandscapeComponentSceneProxy` | 렌더러 인스턴스 종류 `Terrain`와 그 처리기 | 렌더 4.2절 규칙(가상 proxy 대신 종류별 처리기) |
| `FLandscapeVertexFactory` | 정점 입력 타입 `TerrainVertexInput` | RenderBase 10장 |
| `FLandscapeComponentGrassData` | `TerrainGrassMap` | |
| `LODGroupKey` | `lodGroupKey` | 여러 지형을 한 LOD 격자로 묶는다(TND16) |
| `ULandscapeHeightmapTextureEdgeFixup`·`FLandscapeGroup` | (들이지 않음 — TND15) | 쿠킹 때 가장자리를 맞춘다(9.3절) |
| `FEdModeLandscape` | `TerrainEditMode` | |
| `ULandscapeEditorObject` | `TerrainToolSettings` | |
| `ALandscapeGizmoActiveActor` | `TerrainRegionGizmo` | 복사·붙이기 영역 |
| target layer(칠 대상 layer) | 칠 layer | weight를 갖는 layer. edit layer와 다르다 |
| visibility layer | 구멍 layer | |

용어:
- **quad**: 높이 표본 네 개가 이루는 칸. 크기는 지형 scale X·Y(기본 100 cm).
- **subsection**: component 안의 LOD 단위. 한 변 quad 수 = `subsectionSizeQuads`(7·15·31·63·127·255).
- **component**: subsection 1×1 또는 2×2. 렌더·충돌·저장 단위.
- **region**: component 여러 개를 묶은 스트리밍 단위(UE streaming proxy).
- **edit layer**: 높이·weight를 따로 담고 위에서 아래로 섞는 편집 층.
- **칠 layer**: 머티리얼이 섞는 표면 종류(흙·풀·바위). weight 0–1.

### 1.5 경로 약어와 기준

- UE 5.8.4 원본(로컬 클론 `C:\github\UnrealEngine`, `release`, commit `f45729c0b6f0`). `L/` = `Engine/Source/Runtime/Landscape/`, `LE/` = `Engine/Source/Editor/LandscapeEditor/`, `SH/` = `Engine/Shaders/Private/`.
- Rocks 코드 기준 `origin/feature/engine-runtime` `c55349891`(2026-12-15).
- 좌표·단위·회전은 UE와 같다(cm, Z 위, 왼손 — [UE 좌표 결정](../EngineImplementationPlan.ko.md)). 지형 격자 X·Y는 Actor 로컬 X·Y다.
