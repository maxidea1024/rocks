# 렌더러(Renderer) 설계 — 45. 지형 설계(TNR1 — 지형 렌더 장면·정점 입력·LOD)

[목차](README.ko.md)

## 45. 지형 설계(2026-12-18, 개정 460)

[지형](../Terrain/README.ko.md) 10.3절이 보낸 요청 TNR1(17.3절)과 머티리얼 사용 대상 요청 TNR4의 사용 대상 몫을 접수한 설계다. 설계 근거는 [지형 3장](../Terrain/03-Rendering.ko.md)이다(UE 식·배치 확인 — 3.1절). 구현은 지형 세션이 한다(사용자 결정 2026-12-17 — 막힌 요청은 지형 세션이 직접 구현한다). 렌더 세션 소관 파일(Renderer·RendererShaders·RenderData·WorldIntegration)을 고치므로, 바꾸는 곳은 이 장에 모두 적고 렌더 세션에 알린다. 개정 번호 454–459는 렌더 세션의 볼륨 구름 단계(44장 VC6d)가 쓰므로 이 장은 460부터 쓴다.

### 45.1 근거(UE 5.8)

- **장면 proxy.** `FLandscapeComponentSceneProxy`(`L/Private/LandscapeRender.cpp`)가 component 하나다. 높이는 정점 셰이더가 heightmap을 읽는다(vertex texture fetch — `SH/LandscapeVertexFactory.ush:640–688`).
- **정점 버퍼.** (subsection 정점 수, subsection 수)마다 공유하는 `FLandscapeVertexBuffer`(`LandscapeRender.cpp:3260–3300`)는 LOD 0 격자 하나다: subsection(subY, subX)마다 정점(x, y)을 행 우선으로 `UByte4`(x, y, subX, subY)에 담는다.
- **index 버퍼.** `FLandscapeSharedBuffers::CreateIndexBuffers`(`:3319–3357`)가 LOD(mip)마다 **따로** index 버퍼(`IndexBuffers[Mip]`)를 만든다. LOD n의 칸 수는 `LodSubsectionSizeQuads = (SubsectionSizeVerts >> n) − 1`이고, 삼각형 둘(i00·i11·i10, i00·i01·i11)의 정점 번호는 `x + y × SubsectionSizeVerts + SubOffset`이다(`:3339–3342`). 즉 LOD n은 LOD 0 버퍼에서 xy가 0…`LodSubsectionSizeQuads`인 정점만 가리키고, 셰이더는 그 xy를 **LOD n 격자 좌표**로 읽는다. LOD·subsection별 index 범위(`IndexRanges`)를 둔다. 정점이 65535개를 넘으면 32 bit index다(`NumVertices > 65535` — `:3508`).
- **LOD.** view마다 component마다 화면 크기에서 연속 LOD를 구하고(`ComputeLODFromScreenSize`·`ComputeLODForView` — 지형 3.1절 2·3, 강제 우선순위 포함) LOD 그룹 격자의 float 버퍼(`LandscapePerComponentData`)로 올린다. view마다 그룹 시작은 `View.LandscapeIndirection[LandscapeIndex]`이다(`.ush:36–37`). 정점 셰이더가 이웃 component LOD를 읽어 경계에서 섞고(`CalcLOD`) morph한다.
- **heightmap 표본기.** 정점 단계의 높이 읽기는 point(`HeightmapTextureSampler = SF_Point`), 픽셀 단계의 법선 읽기는 같은 텍스처를 bilinear로 읽는다(`NormalmapTextureSampler = SF_Bilinear` — `LandscapeRender.cpp:2350–2352`). 텍스처가 없으면 둘 다 `GBlackTexture`다(`:2354–2360`).
- **머티리얼 조건.** 지형 정점 팩토리는 `bIsUsedWithLandscape`일 때만 컴파일한다(`LandscapeRender.cpp:3724–3729`).

### 45.2 Rocks 설계(결정 — 권장안)

#### 45.2.1 World 접점 `RenderTerrainScene`

- **자리.** World 모듈 `World/Terrain/RenderTerrainScene.h`(interface)와 `World::SetRenderTerrainScene`·`GetRenderTerrainScene`(광원 `RenderLightScene`과 같은 방식 — 24.3절 RS1b). 구현은 `WorldIntegration`의 `RenderSceneSubsystem`이다.
- **타입 경계.** World는 RenderData에 의존하지 않는다. 그래서 interface는 RenderData 값(`render::TerrainRenderDesc`·`render::TerrainTextureDesc`)을 **앞선 선언과 const 참조로만** 받는다(`RenderLightScene` 선례 — pure virtual 선언에는 정의가 필요 없다). 지형 모듈(World·RenderData 의존 — 지형 TND7)과 `WorldIntegration`(둘 다 의존)만 정의를 본다. 텍스처·component 번호는 `SlotHandle`이다(텍스처 번호는 RenderBase `RenderHandle`의 slot — `render::RenderTextureRef{slot}`과 같은 값이다, 23.4절).
- **함수**(모두 게임 스레드, 실패는 `Result`):
  - `AddTexture(const render::TerrainTextureDesc& desc, Span<const uint8> pixels) → Result<SlotHandle>`: heightmap·weightmap 삽입 텍스처를 만든다(지형 9.4절 — 텍스처 에셋이 아니다). `pixels`는 mip 0부터 꽉 찬 행으로 이은 mip 사슬 전체이고 구현이 `RenderBlob`으로 복사해 lane 생성 초기 데이터로 넘긴다(호출 뒤 호출자가 버퍼를 버려도 된다). 렌더 연결이 없으면 null handle이다(광원과 같다). 오류: 크기 불일치·mip 수 0 `InvalidArgument`, 할당·lane 오류.
  - `RemoveTexture(SlotHandle)`: lane `Retire`(그 텍스처를 쓰는 component는 먼저 제거하거나 갱신한다 — 남은 참조는 typed fallback으로 그려지고 진단을 낸다, RenderBase 6.2절).
  - `UpdateTextureRegion(SlotHandle texture, uint32 mipLevel, uint32 x, uint32 y, uint32 width, uint32 height, Span<const uint8> pixels) → Result<void>`: 편집 붓이 바꾼 사각형만 올린다(TNR2 — `RenderLane::UpdateTextureRegion`, RenderBase 6.2절 개정 85). `pixels`는 꽉 찬 행이다.
  - `AddComponent(const render::TerrainRenderDesc& desc, Span<const ObjectHandle> materials, ObjectHandle holeMaterial) → Result<SlotHandle>`: 머티리얼은 MaterialInterface 객체다. `desc.materials`는 비어 있어야 한다 — 구현이 채운다(45.2.2).
  - `UpdateComponent(SlotHandle, desc, materials, holeMaterial) → Result<void>`: 값 전체를 다시 보낸다(변환·LOD 설정·머티리얼·텍스처 참조 — 지형 component는 드물게 바뀌므로 필드별 갱신을 두지 않는다).
  - `RemoveComponent(SlotHandle)`.
- **머티리얼 → 렌더 머티리얼.** 렌더 머티리얼 캐시(`MaterialRenderCache`)는 `AssetId`로 키를 잡고 AssetManager로 요청한다(`MaterialRenderCache.h:60`). 그래서 TNR1은 **에셋인 머티리얼**(패키지의 주 객체 — `AssetId`가 있다)만 받는다. 레벨 패키지의 하위 객체(지형 조합 instance — 지형 3.4절)와 런타임 동적 instance는 `Unsupported`로 거부한다(조용히 기본 머티리얼로 바꾸지 않는다). 이 둘의 렌더 경로는 단계 TNR1c(45.3절 — 지형 TN5의 선행)가 정한다.
  - **Ready 대기.** 정적 메시와 같다(`RenderSceneSubsystem.cpp:383–430`): 구현은 머티리얼마다 캐시 요청을 걸고, 모두 Ready가 된 프레임에 `terrainAdds`(갱신이면 `terrainUpdates`)를 싣는다. 기다리는 동안 `UpdateComponent`·`RemoveComponent`가 오면 대기 중인 값을 바꾸거나 버린다. 머티리얼 로드가 실패하면 정적 메시와 같은 진단을 내고 그 자리를 엔진 기본 머티리얼로 채운다(정적 메시 규칙 — 38.4절).
  - **해제.** component가 잡은 캐시 참조는 제거 packet이 렌더 lane에서 처리된 뒤 놓는다(정적 메시와 같은 늦은 해제 — 렌더러가 아직 그 id를 그리는 동안 머티리얼이 사라지지 않는다).
- **처리 시점.** 구현은 받은 일을 모아 프레임 끝 `SceneChangeList`(45.2.2)에 싣는다(광원과 같다). 텍스처 생성·사각형 갱신은 lane 작업이라 같은 프레임 packet보다 먼저 lane FIFO에 들어간다.

#### 45.2.2 렌더 값(RenderData)

- **`RenderTerrainId`**(`RenderIds.h` — 다른 장면 id와 같은 slot + generation, 게임 lane 예약).
- **`TerrainTextureDesc`**(`RenderData/RenderTerrainDesc.h`): `width`·`height`·`mipCount`·형식(`Bgra8Unorm` 고정 — 지형 2.2절 7·9, sRGB 끔·Clamp — 지형 9.4절 TND17)과 이름(진단).
- **`TerrainRenderDesc`**(같은 헤더, 값만 — 지형 3.2절 목록):
  - 배치: `lodGroupKey`(uint64 — 같은 키의 component가 한 LOD 격자를 쓴다, 지형 TND16), `gridCoord`(LOD 그룹 격자 좌표 = sectionBase / componentSizeQuads), `componentSizeQuads`·`subsectionSizeQuads`·`numSubsections`.
  - 변환: `localToWorld`(Mat4d — component 변환, 지형 scale 포함), `actorWorldPosition`, world `bounds`(위·아래 확장 포함 — UE `NegativeZBoundsExtension`·`PositiveZBoundsExtension`).
  - 텍스처: `heightmap`(`RenderTextureRef`)과 `heightmapScaleBias`(Vec4f — UE `HeightmapUVScaleBias`), `weightmapScaleBias`·`weightmapSubsectionOffset`(UE `WeightmapUVScaleBias`·`WeightmapSubsectionOffset` — 머티리얼 weightmap UV 공급, 지형 3.3절). weightmap 텍스처 자체는 component 머티리얼(instance)의 텍스처 파라미터로 묶이므로(UE `Weightmap<i>` — 지형 3.1절 6) 렌더 값에 없다.
  - 머티리얼: `materials`(`Span<const RenderMaterialId>`)와 `lodToMaterial`(LOD마다 그 목록 번호 — UE `LODIndexToMaterialIndex`), `holeMaterial`(없으면 null — 구멍 있는 component만 준다, 지형 3.5절). **채우는 쪽:** 지형 모듈은 `materials`·`holeMaterial`을 비워 두고(렌더 머티리얼 id를 만들 수 없다), `WorldIntegration` 구현이 45.2.1의 캐시 결과로 채운다.
  - LOD 설정(지형 3.1절 1의 결과 — 렌더러는 계산하지 않고 받는다, UE `FLandscapeRenderSystem` LOD 값과 같은 뜻): `lod0ScreenSizeSquared`, `lod1ScreenSizeSquared`, `lodOnePlusDistributionScalarSquared`, `lastLodScreenSizeSquared`, `lastLodIndex`, `forcedLod`(−1 = 없음), `lodBias`(component heightmap mip bias — 스트리밍으로 빠진 앞 mip 수, 스트리밍 전에는 0. 정점 셰이더가 heightmap mip에서 뺀다 — UE `LodValue − LodBias`, `.ush:673·677`), `lodBlendRange`(UE `InvLODBlendRange`의 역수).
  - 마커: `castShadow`, `renderCustomDepth`·`customDepthStencilValue`, `visibleInMainPass`, `maxDrawDistance`(0 = 끝없음). `affectDistanceFieldLighting`은 두지 않는다(Rocks 거리장 없음).
  - `mipToMipMaxDeltas`(`Span<const float>` — mip 사이 최대 높이 차, LOD 오차 bounds 보정 — UE `MipToMipMaxDeltas`).
  - **Span 수명.** `materials`·`mipToMipMaxDeltas`는 호출자 메모리를 가리킨다. 구현은 packet에 실을 때 frame arena로 복사한다(정적 메시 `CopyToArena` — `RenderSceneSubsystem.cpp:37·600`).
- **`SceneChangeList`**에 종류별 목록을 더한다(데칼·국소 안개 볼륨과 같은 모양): `terrainRemoves`(id), `terrainAdds`(`RenderTerrainAdd{id, desc}`), `terrainUpdates`(`RenderTerrainUpdate{id, desc}`). 적용 순서는 제거 → 추가 → 갱신(4.2절)이고 `materialAdds` 뒤다(머티리얼 id가 먼저 있어야 한다).
- **`RenderInstanceKind::Terrain`은 두지 않는다**(17.3절 요청 2)의 변경). `RenderInstanceDesc`는 메시 id·section 머티리얼이 중심이라 지형 값과 맞지 않는다. 데칼(30장)·국소 안개처럼 렌더러 쪽 테이블 `RenderTerrainTable`이 지형 component를 갖는다. 인스턴스 종류 열거와 처리기 등록은 메시 인스턴스용으로 남는다.

#### 45.2.3 렌더러 테이블과 GPU 자원

- **`RenderTerrainTable`**(Renderer Private — `RenderDecalTable`과 같은 SoA): component마다 값, 텍스처 handle, 머티리얼, LOD 그룹 번호, GPU Scene 행(아래).
- **GPU Scene 바깥 행.** `GpuScene::Update`는 `RenderScene`의 행에만 GPU 행을 붙이고 bounds를 메시 에셋에서 가져온다(`GpuScene.h:67`). 그래서 장면 밖 테이블이 행을 잡는 API를 더한다:
  - `GpuScene::AcquireExternalRow(const Mat4d& localToWorld, const BoxSphereBounds<double>& worldBounds, uint32 flags) → Result<uint32>`, `UpdateExternalRow(row, localToWorld, worldBounds, flags)`, `ReleaseExternalRow(row)`.
  - 바깥 행은 장면 행과 같은 GPU 배열·같은 레코드 모양(local → world, bounds, 이전 변환 — 21.7절)이고, 같은 격리 규칙(놓은 행은 GPU가 다 쓴 프레임 뒤에 다시 준다)을 따른다. 그래서 머티리얼의 위치·변환 공급 함수(21.6.1절)가 그대로 맞는다.
  - 지형은 움직이지 않으므로 이전 = 현재다(갱신으로 변환이 바뀐 프레임은 teleport — 22.9절).
- **가시성.** `ComputeVisibleRows`는 `RenderScene` 행만 돈다(`SceneVisibility.cpp:25`). 지형은 테이블 전용 loop `ComputeVisibleTerrain(table, view, out)`이 같은 판정 `IsInstanceVisible(worldBounds, flags, …)`(`SceneVisibility.h:31` — frustum·`maxDrawDistance`)를 component마다 부른다. occlusion은 정적 메시와 같은 HZB 판정을 그 결과에 이어 쓴다.
- **LOD 버퍼(view별 블록).** 장면 자원 `SceneResources::terrainLods`(`R32Float` typed buffer — RenderBase 10.5절 경로, 프레임마다 업로드)는 view마다 블록 하나를 둔다.
  - 블록 안에서 LOD 그룹의 자리(그룹 offset)는 view와 무관하다(그룹 순서와 격자 크기는 장면 값이다). 그래서 지형 레코드에 그룹 offset·격자 최소·크기를 두고, view는 블록 시작 `terrainLodBase` 하나만 view 상수(`ViewConstants`)로 받는다. 셰이더 칸 번호 = `terrainLodBase` + 그룹 offset + 격자 칸(UE `LandscapeIndirection[LandscapeIndex] + ComponentIndex`와 같은 계산을 view 상수 하나로 줄였다).
  - 빈 격자 칸(빠진 이웃)은 −1이다. 셰이더가 그 칸을 읽으면 자기 LOD로 바꾼다(지형 9.5절 "빠진 이웃 = 자기 LOD").
  - 그림자 깊이 pass는 그림자 view마다 `ShadowDepthConstants`를 묶는다(26.6절). 그래서 같은 값 `shadowTerrainLodBase`를 그 블록에도 두고, 그림자를 낳은 주 view의 `terrainLodBase`를 넣는다(45.2.5). `TerrainVertexFetch.rsh`는 매크로 `TERRAIN_LOD_BASE`로 읽고, 그림자 깊이 엔트리(`ShadowDepthMaterial.rsf`·`ShadowDepthPositionOnly.rsf`)가 그 매크로를 `shadowTerrainLodBase`로 정한다(나머지 pass는 `View.terrainLodBase`).
- **지형 레코드.** `SceneResources::terrainData`(`RGBA32Float` typed — skin 레코드와 같은 방식, 38.5a절 개정 322: 정수값은 정수값 float)에 그리기 component마다 레코드 하나: heightmap scale·bias, weightmap scale·bias·subsection offset, subsection 값(`SubsectionSizeVerts`·`NumSubsections`·layer UV 이동), 격자 좌표·그룹 offset·격자 최소·크기, `lastLodIndex`·`lodBias`·`lodBlendRange`, heightmap 크기(texel·역수 — UE `HeightmapTextureSize`).
- **그리기 레코드 자리.** `MeshDrawConstants::skinRecord`를 **`vertexInputRecord`로 개명**한다(`RendererShaderParameters.h:547`, 생성 HLSL `MeshDraw.vertexInputRecord`, skin 쪽 사용처 — `SkinRecords.h`·`ClothRecords.h`·`RendererGpu.cpp`·skin 정점 입력 소스를 함께 고친다). 뜻은 "그 정점 입력의 레코드 위치"다: skinned는 skin 레코드, 지형은 지형 레코드다. 한 그리기의 정점 입력은 하나라 자리가 겹치지 않는다. 지형 그리기의 `texCoordCount`는 1이다(0이면 UV 0 = `LayerTexCoord`가 clamp된다).
- **공유 정점·index 버퍼.** (subsection 정점 수, subsection 수)마다 하나를 렌더러 공용 자원 캐시에 둔다(UE 45.1절과 같은 배치 — 정점 `UByte4` LOD 0 격자, index는 **LOD마다 따로 버퍼**이고 LOD n은 xy가 0…`(SubsectionSizeVerts >> n) − 1`인 정점을 가리킨다). index 형식은 정점 수가 65535를 넘으면 32 bit, 아니면 16 bit다(UE `:3508`).
- **heightmap 묶기(그리기마다).** 그리기마다 묶는 텍스처는 지금 머티리얼 자원뿐이다(`RendererMaterialDraw.h:54–82`, `IsMaterialResource`). 지형은 엔진 예약 이름 둘을 더한다:
  - `TerrainHeightmap`(Texture2D) — **정점 단계와 픽셀 단계 둘 다** 읽는다. 정점 단계는 `TerrainHeightmapSampler`(point·clamp, `SampleLevel`로 mip 지정), 픽셀 단계 법선은 `TerrainNormalmapSampler`(bilinear·clamp — UE `SF_Bilinear`, 45.1절)다.
  - 두 이름은 `IsMaterialResource`가 거짓이라 머티리얼 자원 맵(`ShaderResourceMap`)에서 빠지고, 지형 그리기 묶기가 직접 채운다(정점 입력 자원 — skin의 본 버퍼와 같은 분류).
  - 텍스처가 아직 Pending이거나 retire되었으면 typed fallback(검정 2D — UE `GBlackTexture`와 같다)을 묶고 진단을 한 번 낸다.
  - GL ES의 BGRA 흉내 swizzle(`GlesDeviceFrame.cpp:332–346`)은 pass 텍스처 묶기 경로(`BindPassTexture`)를 거쳐야 적용되므로 지형 heightmap도 그 경로로 묶는다(R·G·B·A 뜻이 형식마다 같다).

#### 45.2.4 정점 입력 타입 `Terrain`

- **이름.** 머티리얼 사용 대상 이름과 같은 `Terrain`(MaterialSchema `TerrainVertexInputName` — 21.5절 이름 규칙, 정점 입력 id = 이름 해시). TNR4의 사용 대상 몫이다(머티리얼 8.4절).
- **소스.** `/Engine/Private/VertexInput/TerrainVertexInput.rsh`(등록 소스 — 정적 메시와 같은 `VERTEX_INPUT_POSITION_ONLY`·`VERTEX_INPUT_MATERIAL_PASS` 갈래와 계약 함수 다섯 — 21.5절)와 `TerrainVertexFetch.rsh`(속성·LOD·높이 읽기).
- **location.** 0 = `UByte4`(x, y, subX, subY — `GraphicsTypes/VertexFormat.h`에 있다). 위치 전용 갈래도 같다.
- **LOD 식(UE 그대로 — 지형 3.1절 4, `.ush:47–75`·`:121–152`·`:640–688`).**
  - section LOD = min(view LOD 버퍼 값 + view LOD bias, `lastLodIndex`)(`GetSectionLod` — `:43–55`). view LOD bias는 UE `View.FarShadowStaticMeshLODBias`(먼 그림자 cascade 전용)다. Rocks 그림자에는 far cascade가 없으므로(`ShadowSetup.cpp:226`) 0이다 — 생기면 view 상수로 더한다. component `lodBias`는 여기 들어가지 않는다(아래 heightmap mip).
  - 그리는 LOD = floor(section LOD), `LodValues` = (그 LOD, 0, q, 1/q), q = `(SubsectionSizeVerts >> 그 LOD) − 1`(`GetLodValues` — `:63–75`).
  - 정점 xy는 그리는 LOD 격자 좌표다(45.1절 index 버퍼). component 정규화 좌표 = (xy × 1/q + subsection 번호) / NumSubsections이고, LB = max(|2x − 1|, |2y − 1|)를 `lodBlendRange`로 좁힌 값으로 자기 LOD와 가장 가까운 이웃 LOD(경계 값 = max(자기, 이웃))를 섞는다(`CalcLOD` — `:98–152`). 격자 밖 이웃 좌표는 clamp한다.
  - LodValue = floor(섞은 LOD), MorphAlpha = frac. 정점 좌표를 LodValue 격자로 내리고(floor(xy × 2^−(LodValue − 그리는 LOD))) 다음 LOD 격자 좌표(그 값의 floor(× 0.5))를 구해, heightmap mip `LodValue − lodBias`와 `LodValue + 1 − lodBias`에서 높이·법선을 읽어 MorphAlpha로 위치·높이·법선을 섞는다(`:643–688`).
- **높이·법선 복원.** heightmap BGRA8: 높이 = R·G 16 bit, 법선 X·Y = 2 × byte / 255 − 1, Z = √(1 − x² − y²)(지형 2.2절 7 — UE `LandscapeDataAccess.h:40–71`와 같은 식). local 높이 = (h − 32768) × `LANDSCAPE_ZSCALE`(1/128 — 지형 2.2절)이다.
- **머티리얼 값.** local 위치(component 공간), tangent 기저는 UE `CalcTangentBasisFromWorldNormal`(`LandscapeVertexFactory.ush:381–390`): T = normalize(N.z, 0, −N.x), B = cross(N, T), 행 [T, B, N]이고 world로는 scale을 뺀 local → world 3×3을 곱한다(`LocalToWorldNoScaling` — `:515`). 픽셀 단계는 heightmap을 bilinear로 다시 읽어 픽셀마다 법선을 만든다(`VertexFactoryGetPerPixelTangentBasis` — `:392–403`). 정점 색 흰색, UV 0 = 지형 layer 좌표 `LayerTexCoord` = local xy + layer UV 이동(`SubsectionSizeVertsLayerUVPan.zw`) + subsection 번호 × subsection 크기(`:369` — 머티리얼 customized UV 0이 있으면 그 값 `:734`), 머티리얼 weightmap UV(`weightmapScaleBias`·subsection offset — 지형 머티리얼 노드가 읽는다, 노드는 지형 TN5).
- **이전 위치.** `GetVertexInputPreviousLocalPosition`은 현재 local 위치다(지형은 정적이고 velocity pass에 넣지 않는다 — 45.2.6).
- **셰이더 타입 거르기.** 머티리얼 pass·엔진 위치 전용 pass(depth·그림자)의 "메시 정점 입력"에 `Terrain`을 더한다. 머티리얼 쪽은 사용 대상에 `Terrain`이 있는 머티리얼만 그 퍼뮤테이션을 갖는다(엔진 기본 머티리얼은 모든 머티리얼 정점 입력 — 21.4절).

#### 45.2.5 LOD 계산(렌더 lane)

- **자리.** view 구성 뒤, 그리기 항목 모으기 전. view마다 지형 component마다 지형 3.1절 2·3 식 그대로다.
  - 화면 반경² s: 새 함수 `ComputeBoundsScreenRadiusSquared(boundsOrigin, sphereRadius, viewOrigin, projection)`(Renderer — UE `SceneManagement.cpp:933–943`을 그대로 옮긴다). 거리² = |origin − viewOrigin|² × `projection[2][3]`(정사영이면 그 항이 0이라 원근 축소를 무시한다), 화면 배율 = max(0.5 × `projection[0][0]`, 0.5 × `projection[1][1]`), s = (배율 × 반경)² / max(1, 거리²). Rocks 행렬 규칙이 UE와 같으므로(좌표·행렬 UE 5.8과 동일) 첨자도 같다. 정적 메시 LOD는 이 함수로 바꾸지 않는다(이 장 범위 밖).
  - 강제 우선순위(뒤가 이긴다 — 지형 3.1절 3): component `forcedLod` → 렌더러 설정 `terrain.forced_lod`(CVar, −1 = 없음 — UE render system `ForcedLODOverride`, 지형 3.8절) → view 강제 LOD(`ViewDesc::forcedLod`, −1 = 없음 — UE `GetViewLodOverride`) → 충돌 보기(지형 편집 보기 모드 — TNR5 때 더한다). 결과는 `lastLodIndex`로 자른다.
  - `ViewDesc::forcedLod`는 새 필드다. 채우는 쪽은 `WorldIntegration`이다: `render.force_lod`(UE `r.ForceLOD` — `WorldIntegrationSettings.cpp:28`, 지금 정적 메시 LOD 동기화가 읽는다)의 값을 view마다 넣는다. Renderer는 WorldIntegration CVar를 읽지 않는다.
  - 연속 LOD는 `ComputeLODFromScreenSize`(지형 3.1절 2).
- **업로드.** view 블록의 LOD 그룹 격자 칸에 그 component LOD(float)를 쓴다. component 수가 많으면 Task로 나눈다(`terrain.async_lod_computation` — UE `r.LandscapeUseAsyncTasksForLODComputation`) — 결과가 칸마다 독립이라 순서와 무관하다.
- **그리기 LOD.** component마다 floor(section LOD) 하나로 subsection 전부를 그리기 하나로 그린다(그 LOD의 index 버퍼 전체). 이음매는 정점 셰이더가 맞춘다(45.2.4).
- **그림자 view.** UE는 LOD를 view family의 주 view마다 계산한다(`LandscapeRender.cpp:1233` — 모든 view가 모인 뒤 한 번, 스테레오는 왼쪽 눈 — `GetLODView`, `Engine/Private/SceneManagement.cpp:1014`). 그림자 깊이 view는 LOD를 따로 계산하지 않는다. Rocks도 그림자 깊이 그리기는 그 그림자를 낳은 주 view의 블록(`terrainLodBase`)을 읽는다(주 view와 같은 높이 — 자기 그림자 어긋남이 없다).

#### 45.2.6 그리기

- **pass.** depth prepass·base(Forward+ 불투명·Deferred GBuffer)·그림자 깊이·custom depth가 지형 그리기를 받는다. 그림자 깊이는 `castShadow`이고 `terrain.allow_shadows`(UE `r.AllowLandscapeShadows` — `bShadowRelevance`, `LandscapeRender.cpp:2148`, 지형 3.8절)일 때만이다. 투명 머티리얼은 다른 메시와 같이 투명 pass로 간다(정렬은 bounds 중심).
- **velocity.** UE 지형의 velocity relevance는 `VelocityIncludeStationaryPrimitives(플랫폼)`(OpenXR motion vector를 직접 그리는 플랫폼만 참 — `RenderCore/Private/RenderUtils.cpp:1827–1831`)이거나 `DrawsVelocity()`(움직인 primitive)일 때다(`LandscapeRender.cpp:2147`). Rocks는 지형을 velocity pass에 넣지 않는다(결정 — 지형은 정적이고 카메라 움직임은 깊이 재투영으로 얻는다. Rocks에 OpenXR motion vector 경로가 생기면 그때 UE처럼 넣는다).
- **그리기 항목.** component마다 머티리얼 = `materials[lodToMaterial[LOD]]`, 구멍이 있으면 `holeMaterial`(Masked — 픽셀 `clip`은 머티리얼 opacity mask). 정적 메시와 같은 그리기 묶기(머티리얼 상수·텍스처, `MeshDrawConstants`)에 지형 레코드 위치(`vertexInputRecord`)·heightmap(45.2.3)을 더 묶는다. LOD 버퍼·지형 레코드 버퍼는 pass 단위 장면 자원이다. 그리기 하나에 component 하나다(UE도 component마다 그린다 — GPU culling `LANDSCAPE_TILE`은 후속).
- **머티리얼 없음.** `Terrain` 사용 대상이 없는 머티리얼로 그리면 엔진 기본 머티리얼로 그리고 Warning을 한 번 낸다(조용한 대체 금지 — 38.4절과 같다).

### 45.3 나눔

| 단계 | 내용 | 선행 |
|---|---|---|
| TNR1a | RenderData 값(`RenderTerrainId`·`TerrainTextureDesc`·`TerrainRenderDesc`·`SceneChangeList` 목록), World `RenderTerrainScene`·World 접근자, `WorldIntegration` 구현(삽입 텍스처 생성·사각형 갱신·component 추가·갱신·제거, 에셋 머티리얼 Ready 대기·늦은 해제, arena 복사), 렌더러 `RenderTerrainTable` 적용(제거 → 추가 → 갱신, 거부 규칙), `GpuScene` 바깥 행 API | TNR2 |
| TNR1b | 정점 입력 `Terrain`(소스·location·계약 함수·셰이더 타입 거르기), MaterialSchema `TerrainVertexInputName`, `skinRecord` → `vertexInputRecord` 개명, 공유 정점·LOD별 index 버퍼, 지형 레코드·view별 LOD 블록 장면 자원·`ViewConstants::terrainLodBase`·`ShadowDepthConstants::shadowTerrainLodBase`, `ViewDesc::forcedLod`, `ComputeBoundsScreenRadiusSquared`, view별 LOD 계산(강제 우선순위)·업로드, `ComputeVisibleTerrain`, heightmap 그리기 묶기, 그리기 항목(depth·base·그림자·custom depth) | TNR1a |
| TNR4a | 머티리얼 사용 대상 `Terrain`의 쿠킹 유도(지형 전용 패키지 태그 `TerrainMaterial` — 머티리얼 8.4절·12.8절) | TNR1b |
| TNR1c | 레벨 패키지 하위 객체 머티리얼(지형 조합 instance)·런타임 동적 instance의 렌더 머티리얼 경로(`AssetId` 없는 머티리얼 — 45.2.1) | TNR1a, 지형 TN5 스펙 |

### 45.4 완료 기준

- 형식 넷(D3D12·D3D11·OpenGL ES·Vulkan software)에서 Sandbox 지형 장면(절차 heightmap 2×2 component, subsection 2, 기울기와 봉우리)의 깊이·장면 색이 같은 입력이면 같은 이미지 해시(지형 TN4 완료 기준)이고, 공허 방지(지형 픽셀 하한).
- LOD 이음매: 이웃 component가 LOD 0과 LOD 2인 강제 설정에서 경계 정점 위치가 양쪽이 같다(깊이 buffer 경계 틈 픽셀 0 — 배경 색이 지형 경계에서 보이지 않는다).
- 단위: LOD 식(지형 3.1절 2·3 — 강제 우선순위·자르기), 화면 반경²(원근·정사영 — UE 식 값), 격자 업로드(빠진 이웃 −1, view 블록 시작), `RenderTerrainTable` 적용·거부(모르는 id, 텍스처 null, 머티리얼 목록 밖 `lodToMaterial`, 에셋이 아닌 머티리얼 `Unsupported`), 바깥 GPU Scene 행(잡기·갱신·놓기·격리), 공유 index 수(UE 식 `NumSubsections² × ((SubsectionSizeVerts >> mip) − 1)² × 6`)와 index 형식 경계(정점 65535·65536).
- 머티리얼 쿠킹이 지형이 쓰는 머티리얼만 `Terrain` 퍼뮤테이션을 만들고(같은 레벨이 참조하는 다른 머티리얼은 만들지 않는다), 없는 머티리얼로 그리면 기본 머티리얼 + Warning 한 번.

### 45.5 구현 기록

(단계마다 적는다.)
