# 10. 렌더러

## 10.1 구조

이미터는 렌더러 목록을 가진다. 렌더러는 리플렉션 객체(설정)이고, 실행 중엔 `PlumeRender` 모듈의 장면 표현(scene proxy)이 매 프레임 입자 데이터에서 그리기 항목을 만든다.

```text
PlumeRendererProperties (자산, Plume)          ← UE UNiagaraRendererProperties
  └─ PlumeSpriteRendererProperties · PlumeRibbonRendererProperties · PlumeMeshRendererProperties
     PlumeLightRendererProperties · PlumeComponentRendererProperties · PlumeDecalRendererProperties
     PlumeVolumeRendererProperties · PlumeGeometryCacheRendererProperties                  ← UE GeometryCache 플러그인의 UNiagaraGeometryCacheRendererProperties
EffectSceneProxy (PlumeRender, 컴포넌트 하나)   ← UE FNiagaraSceneProxy
  └─ PlumeRendererState (렌더러 하나)           ← UE FNiagaraRenderer 하위
```

- 게임 쪽은 프레임마다 "렌더 데이터"(CPU 입자 버퍼 참조 또는 GPU 버퍼 핸들, 렌더러별 동적 상수)를 만들어 렌더 스레드로 보낸다(UE `GenerateDynamicData`).
- 렌더러 그리기 순서는 시스템 전체 렌더러를 `sortOrderHint`로 정렬한 순서다(UE `NiagaraSystem.cpp:2455–2489`). 같은 값이면 이미터·렌더러 번호 순이다(UE 정렬은 안정 정렬이 아니다 — 10.12.1절 PU6c).
- **레이 트레이싱 instance.** UE 렌더러는 `GetDynamicRayTracingInstances`(`NIV/Public/NiagaraRenderer.h:110`)로 sprite·ribbon·mesh를 레이 트레이싱 장면에 넣는다. `PlumeRendererState`에 같은 가상 함수(`CollectRayTracingInstances`)를 지금 두고, 구현은 Renderer가 레이 트레이싱 장면(그림자·반사·GI)을 들일 때 렌더러마다 채운다. 렌더러 설정에 "레이 트레이싱에 포함" 필드를 둔다(UE와 같다).

## 10.2 공통 설정

UE `UNiagaraRendererProperties` 필드를 따른다.

| 필드 | 설명 |
|---|---|
| `enabled`·`enabledBinding` | 사용 여부, 매개변수 binding |
| `platforms` | `PlatformFilter` |
| `sortOrderHint` | 이미터 안 그리기 순서 |
| `motionVectorSetting` | `AutoDetect`·`Precise`·`Approximate`·`Disable`(UE `ENiagaraRendererMotionVectorSetting`, `NiagaraCommon.h:166`) |
| `allowInCullProxies` | cull proxy가 이 렌더러를 쓰는가 |
| `attributeBindings` | 렌더러가 읽는 입자 속성 binding(아래 렌더러별 표). binding 대상은 속성·매개변수·기본값 |
| `materialParameters` | 머티리얼 매개변수 binding: scalar·vector·texture·static bool ← 속성·매개변수·포트(렌더 타깃) |
| `visibilityTag`·`rendererVisibility` | 입자 속성 값이 같은 입자만 그림(UE `RendererVisibilityTagBinding`) |
| `debugDraw`(편집) | 편집기 디버그 그리기 |

**속성 binding 규칙.** binding은 이름(`Particles.Position`)이 아니라 **binding 객체**(이름 + 이름공간 출처 + 타입)로 저장한다. 이미터 이름이 바뀌어도 깨지지 않게 암시 이름공간은 떼어 두고, 실행 설정이 컴파일 결과 입자 layout으로 열을 찾는다(10.12.3·10.12.5절, PUD197·PUD204 — 컴파일 결과에 offset 구역을 두지 않는다). 기본값은 렌더러가 슬롯마다 가진다(FU13 `RenderSpriteAttributes` 기본값). 이전 프레임 binding(`Prev*`)은 원 binding에서 만들고, motion vector가 정밀 모드일 때 합성이 `Particles.Previous.*` 속성을 더한다(10.12.4절).

## 10.3 Sprite

UE `UNiagaraSpriteRendererProperties` 필드 전부를 같은 의미로 둔다.
- 머티리얼(+ User 매개변수 binding), 원천 모드(입자·이미터 — 이미터 모드는 입자 하나를 이미터 속성으로 그림).
- 정렬 `Alignment`{Unaligned, VelocityAligned, CustomAlignment, Automatic}, 방향 `Facing`{FaceCamera, FaceCameraPlane, CustomFacingVector, FaceCameraPosition, FaceCameraDistanceBlend, Automatic}, 방향 혼합 거리 min·max. 기본값은 둘 다 **Automatic**이다: binding(`SpriteAlignment`·`SpriteFacing`)이 유효하면 Custom, 아니면 Unaligned·FaceCamera로 고른다(`NI/Public/NiagaraSpriteRendererProperties.h:17–47·180·187`). 화소 범위 모드도 Automatic 값이 있다(프로젝트 설정·머티리얼로 판정).
- 정렬 모드(없음·view 깊이·view 거리·custom 값), 반투명일 때만 정렬, 정렬 정밀도(기본·낮음 half·높음 float), GPU 반투명 지연.
- SubUV: `subImageSize`, `subImageBlend`(프레임 사이 섞기), SubUV index binding.
- **cutout**: 머티리얼 opacity 마스크(또는 지정 텍스처)에서 4·8 정점 외곽을 쿠킹 때 계산해 overdraw를 줄인다(UE `bUseMaterialCutoutTexture`·`AlphaThreshold`·꼭짓점 수). SubUV 프레임마다 외곽을 따로 굽는다.
- 화소 범위 모드(`PixelCoverageMode`): 작은 sprite가 사라지지 않게 크기·불투명도 보정(UE 5.x 기능).
- `pivotInUVSpace`, `macroUVRadius`, VR에서 HMD roll 제거, 카메라 거리 컬링 min·max, 그림자 투사, hit proxy 포함.
- binding: Position·Color·Velocity·SpriteRotation·SpriteSize·SpriteFacing·SpriteAlignment·SubImageIndex·DynamicMaterial(0–3)·CameraOffset·UVScale·PivotOffset·MaterialRandom·CustomSorting·NormalizedAge·VisibilityTag + 이전 프레임 판.

## 10.4 Ribbon

- 리본 묶음: `RibbonId`로 입자를 리본 여럿에 나누고, `RibbonLinkOrder`(없으면 영속 ID 순)로 잇는다.
- 모양 `Shape`{Plane, MultiPlane, Tube, Custom}, 다면 수·tube 나눔·custom 꼭짓점, 방향 `Facing`{Screen, Custom, CustomSideVector}, 그리기 방향(앞→뒤·뒤→앞).
- tessellation: 모드(자동·custom·끔), 곡선 장력, 계수, 각도, 화면 공간 tessellation, 폭 분할 수.
- UV: UV0·UV1 설정 각각 — 분배 모드(늘이기·타일 거리·타일 길이·…), 앞·뒤 가장자리 모드, offset·scale, 입자별 U override·V 범위 override.
- 최대 리본 수, 정확한 형상, 머티리얼 뒷면 컬링, 형상 법선, **GPU 초기화**(리본 정점 생성을 compute로 — UE `NiagaraRibbonCompute`), 그림자, hit proxy.
- binding: Position·Color·Velocity·NormalizedAge·RibbonTwist·RibbonWidth·RibbonFacing·RibbonId·RibbonLinkOrder·MaterialRandom·DynamicMaterial(0–3)·RibbonUVDistance·U0/V0/U1/V1 override + 이전 프레임 판.
- GPU 이미터 리본은 리본 정점 생성(정렬·연결·tessellation)을 GPU에서 한다. CPU 이미터는 CPU에서 만들거나 GPU 초기화를 켜면 GPU로 넘긴다.

## 10.5 Mesh

- 메시 목록(메시마다 정적 메시·scale·회전·pivot offset·LOD), 메시 선택 binding(`MeshIndex`), 메시 배열 매개변수 binding.
- 머티리얼 override(메시 머티리얼 대신 쓰기, User 매개변수 binding).
- 방향 `Facing`{Default, Velocity, CameraPosition, CameraPlane}, 잠금 축(공간: 시뮬레이션·세계·로컬).
- 정렬·정렬 정밀도·GPU 반투명 지연, frustum 컬링, 카메라 거리 컬링, 메시 경계 배율.
- **메시 flipbook**: 접미 번호 메시 여럿을 프레임으로 쓴다(`FirstFlipbookFrame`·접미 형식·자릿수·프레임 수).
- SubUV(`subImageSize`·blend).
- binding: Position·Color·Velocity·MeshOrientation·Scale·SubImageIndex·DynamicMaterial(0–3)·MaterialRandom·CustomSorting·NormalizedAge·CameraOffset·VisibilityTag·MeshIndex + 이전 프레임 판.
- 그리기: 메시 섹션마다 인스턴스 그리기. 입자 데이터를 인스턴스 데이터로 정점 입력이 읽는다(Renderer GPU 인스턴스 경로와 같은 간접 draw). Polyte(가상 형상)가 생기면 Polyte 메시 렌더 경로는 그때 정한다(UE `NiagaraNanite` 대응 — 후속).

## 10.6 Light

- 입자마다 점광원. 원천 모드, 역제곱 감쇠, 반투명 영향, 밝기에 alpha 곱, 반경 배율, 기본 지수, specular·diffuse 배율, 색 더하기, 노출 역보정 섞기.
- UE `bAllowMegaLights`·`bMegaLightsCastShadows`는 UE MegaLights(많은 광원 그림자) 경로다. Rocks에 같은 기능이 생기기 전까지는 **계약만**(필드를 두고 켜면 "이 플랫폼에서 미지원" 경고) — PUR4.
- binding: LightRenderingEnabled·LightExponent·Position·Color·Radius·VolumetricScattering·VisibilityTag·SpecularScale·DiffuseScale.
- 광원은 Renderer light grid에 "단순 광원"(그림자 없음) 목록으로 들어간다. 광원 수 상한은 Renderer 단순 광원 상한을 따르고, 넘으면 버리면서 세어 디버그 HUD에 보인다.

## 10.7 Component·Decal·Volume

- **Component**: 입자마다 컴포넌트 하나를 풀에서 꺼내 속성 binding으로 필드 값을 넣는다(UE: 템플릿 컴포넌트 + 속성 binding + 수 상한 + ID 기준 배정 + 첫 프레임 생성 + 새로 얻은 것만 활성 + 시각화). Rocks는 리플렉션 필드 경로로 값을 넣는다. 게임 스레드 비용이 크므로 상한이 있고 기본 15다(UE `ComponentCountLimit(15)`, `NI/Private/NiagaraComponentRendererProperties.cpp:180`). 경고 문턱을 넘는 상한을 고르면 편집기 경고를 낸다(UE와 같다).
- **Decal**: 입자마다 deferred decal. 머티리얼, 화면 크기 fade, binding Position·Orientation·Size·Fade·SortOrder·Color·Visible. Renderer decal 경로(30.5절)를 쓴다.
- **Volume**: 입자마다 볼륨 렌더(heterogeneous volume). step 계수, 조명 다운샘플, 그림자 step·bias, binding Position·Rotation·Scale·VolumeResolutionMaxAxis·VolumeWorldSpaceSize. Renderer 40장 A25가 이종 볼륨(HV)을 별도 설계 장으로 다루기로 정했으므로(40.1.4절·나눔 표) 그 HV 장 위에 얹는다. PUR5는 HV 설계 장에 입자 볼륨 입력(입자마다 볼륨·binding 셋)을 넣어 달라는 요청이다.
- **GeometryCache**: 입자마다 geometry cache(정점 애니메이션 캐시) 하나를 그린다. UE `UNiagaraGeometryCacheRendererProperties`(GeometryCache 플러그인 `NiagaraGeometryCacheRendererProperties.h`): cache 목록·배열 binding, 컴포넌트 수 상한, 머티리얼 override, binding Position·Rotation·Scale·Enabled·ArrayIndex·Time·RendererVisibility. Rocks에 geometry cache 자산이 아직 없다 — 자산이 생기면 들인다(PUO9). 기본 자산 5개는 25장 `DefaultAssets/GeometryCache`.

## 10.8 머티리얼 계약

- 머티리얼은 사용 대상(`VertexInputUsage`)에 `PlumeSprite`·`PlumeRibbon`·`PlumeMesh`(+ decal·volume은 기존 영역)를 가져야 한다(UE `bUsedWithNiagaraSprites`·`bUsedWithNiagaraRibbons`·`bUsedWithNiagaraMeshParticles`). 없을 때 편집기는 자동으로 켜거나 머티리얼을 dirty로 만들지 않고 진단과 "사용 대상에 추가" 명령만 낸다(MaterialSystem 8.4절 편집기 보조, 결정 MD6 — UE는 자동으로 켠다). 실행 중 없으면 렌더러가 불투명 입자는 기본 머티리얼로 그리고 반투명 입자는 그리지 않으며, 머티리얼·모양마다 Warning을 한 번 낸다(조용한 대체 금지 — 10.19.3절, PUD444). 시스템 패키지가 Hard로 참조하는 머티리얼은 쿠킹이 사용 대상을 유도한다(PU6d1).
- 쿠킹 유도는 메시와 같다: 머티리얼을 Hard로 참조하는 효과 자산은 렌더러 종류마다 패키지 태그 `VertexInputType`(`PlumeSprite`·`PlumeRibbon`·`PlumeMesh`)을 낸다(MaterialSystem 12.8절 MS3g). 쿠커는 이 태그로 필요한 정점 입력 셰이더만 만든다.
- 정점 입력 타입 셋(`PlumeSpriteVertexInput`·`PlumeRibbonVertexInput`·`PlumeMeshVertexInput`)이 머티리얼 문맥의 particle 공급 값을 채운다. 공급 기능은 `Particle` 하나이고 정점 입력 타입은 `MATERIAL_SUPPLY_PARTICLE` 칸을 채운다. 공급하지 않는 칸은 UE 기본값이다(MaterialSystem 6.9절 문맥 값 표 — PUR2 확인 결과 아래 값이 모두 있다: ParticleColor·ParticlePosition·ParticleRadius·ParticleSize·ParticleSpriteRotation·ParticleSubUv·ParticleRelativeTime·ParticleRandom·ParticleDirection·ParticleSpeed·ParticleMotionBlurFade·DynamicParameter 0–3·ParticleMacroUV·SphericalParticleOpacity 등). 값과 입자 속성 binding 대응은 UE 정점 팩터리(`NIV/Public/Niagara*VertexFactory.h`, `NISH/Private/Niagara*VertexFactory.ush`)와 같다.
- 머티리얼 매개변수 binding(10.2절)은 동적 머티리얼 인스턴스를 만들지 않고 렌더러 상수로 넣는다. 묶음마다 {`RenderMaterialDesc::parameters` 순 번호, Vec4f 값, 텍스처} 목록을 넘기고 렌더러가 상수를 다시 평가한다(Renderer 53.13절, 결정 FUD32).
- static bool binding은 셰이더 순열을 바꾸므로 실행 중에 넘기지 않는다. binding 원천은 Plume static 값(컴파일 때 상수)만 허용하고, 쿠킹 때 그 값으로 머티리얼 인스턴스를 정해 렌더러 머티리얼로 쓴다. 입자 속성이나 실행 중 매개변수에 묶으면 컴파일 오류다(조용히 무시하지 않는다).

## 10.9 정렬·반투명

- 반투명 렌더러는 Renderer 반투명 pass(28장)의 그리기 항목이다. 효과 하나가 primitive 하나로 정렬되고(우선순위·거리 offset — 4.2절 렌더 override), 효과 안에서는 입자 정렬이다.
- CPU 정렬: 렌더러가 view마다 렌더 lane에서 정렬한다(Renderer 53.13절 FU13, 결정 FUD31). view 목록은 렌더 lane만 알기 때문이다. Plume은 정렬 방식·정렬 속성 offset·반투명일 때만 여부를 묶음에 넣는다. 입자 컬링(visibility tag int32 값, 카메라 거리 min·max)도 같은 단계에서 렌더러가 한다(UE `SortAndCullIndices`, `NI/Private/NiagaraRenderer.cpp:882`). Plume은 컬링 켬·tag offset·값·거리 범위를 넘긴다. 입자 값은 float·int32·half 블록을 그대로 넘기고, 블록마다 stride를 따로 준다(5.6절).
- GPU 정렬: 정렬 키 생성 셰이더 + 공용 정렬(A21). CPU 이미터도 입자 수가 문턱을 넘으면 GPU 정렬로 넘길 수 있다. 문턱은 CVar `plume.GpuSorting.CpuToGpuThreshold`이고 기본 −1(끔)이다(UE `Niagara.GPUSorting.CPUToGPUThreshold`, `NIV/Private/NiagaraSortingGPU.cpp:13`). 메시 GPU 컬링 문턱도 같은 방식이다.
- 불투명 렌더러는 정렬하지 않는다(`sortOnlyWhenTranslucent`).

## 10.10 motion vector·upscaler

- 정밀 모드: 이전 프레임 위치·회전·크기 속성으로 정점 이전 위치를 계산. 근사 모드: 속도 × Δt.
- 반투명 입자는 머티리얼 `outputTranslucentVelocity`일 때만 velocity를 쓴다(MaterialSystem 8장 traits).
- reactive·transparency mask: 반투명 입자는 upscaler reactive mask에 기록(EIP 21절, Renderer 11장 연결점).

## 10.11 기준 영상

렌더러마다 장면 셋(정지·카메라 이동·많은 입자)을 Forward+·Deferred 두 경로 × D3D12·Vulkan·D3D11·GLES에서 찍어 기준 영상과 비교한다(22.3절). UE 5.8 같은 효과 캡처와 육안 대조도 한다(사람 확인이 아니라 내가 스냅샷으로 직접 — 메모리 "Self-verify visual checks").

## 세부 절

- [10.12 PU6 Sprite 렌더러 — 세부 단계와 PU6a 렌더러 자산·binding](10-Renderers/10.12-Pu6SpriteRenderer.ko.md)
- [10.13 PU6b cutout 굽기](10-Renderers/10.13-Pu6bCutoutBake.ko.md)
- [10.14 PU7 Ribbon·Mesh·Light 렌더러 — 세부 단계와 PU7a 렌더러 자산·binding](10-Renderers/10.14-Pu7RibbonMeshLight.ko.md)
- [10.15 PU7b Ribbon CPU 정점 자료](10-Renderers/10.15-Pu7bRibbonVertexData.ko.md)
- [10.16 PU7c Light 모으기](10-Renderers/10.16-Pu7cLightGather.ko.md)
- [10.17 PU7d Mesh 준비](10-Renderers/10.17-Pu7dMeshPrep.ko.md)
- [10.18 PU6c 렌더 데이터](10-Renderers/10.18-Pu6cRenderData.ko.md)
- [10.19 PU6d 머티리얼 계약](10-Renderers/10.19-Pu6dMaterialContract.ko.md)
- [10.20 PU6e 클라이언트 대상 연결과 Sandbox Sprite 장면](10-Renderers/10.20-Pu6eSandboxScene.ko.md)
- [10.21 PU7e 렌더 연결 — Ribbon·Mesh·Light](10-Renderers/10.21-Pu7eRenderConnection.ko.md)
- [10.22 불 장면(Sandbox plume-fire)](10-Renderers/10.22-FireShowcase.ko.md)
