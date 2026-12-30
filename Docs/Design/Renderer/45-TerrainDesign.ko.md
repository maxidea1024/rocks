# 렌더러(Renderer) 설계 — 45. 지형 설계(TNR1 — 지형 렌더 장면·정점 입력·LOD)

[목차](README.ko.md)

## 45. 지형 설계(2026-12-19, 개정 460·464·467·476·478·491·600·601·640–653)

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
  - `RemoveTexture(SlotHandle)`: lane `Retire`(그 텍스처를 쓰는 component는 제거하거나 다른 텍스처로 갱신한다 — 회수 시점은 아래 "해제").
  - `UpdateTextureRegion(SlotHandle texture, uint32 mipLevel, uint32 x, uint32 y, uint32 width, uint32 height, Span<const uint8> pixels) → Result<void>`: 그 텍스처를 읽는 런타임 머티리얼은 내용의 번호가 올라 다시 간다(개정 650). 편집 붓이 바꾼 사각형만 올린다(TNR2 — `RenderLane::UpdateTextureRegion`, RenderBase 6.2절 개정 85). `pixels`는 꽉 찬 행이다.
  - `AddComponent(const render::TerrainRenderDesc& desc, Span<const SceneMaterialRef> materials) → Result<SlotHandle>`: 머티리얼은 에셋이거나 런타임 머티리얼이다(개정 641 — 아래 "머티리얼 → 렌더 머티리얼"). `desc.materials`는 무시한다 — 구현이 채운다(45.2.2). 오류: `materials`나 `desc.lodToMaterial`이 비었거나 `lodToMaterial`이 목록 밖 `InvalidArgument`, 이 World가 모르는 런타임 머티리얼 `NotFound`(`UpdateComponent`도), 지형 component 상한(`RenderIdIndexLimit`) `CapacityExceeded`, 할당.
  - `UpdateComponent(SlotHandle, desc, materials) → Result<void>`: 값 전체를 다시 보낸다(변환·LOD 설정·머티리얼·텍스처 참조 — 지형 component는 드물게 바뀌므로 필드별 갱신을 두지 않는다).
  - `RemoveComponent(SlotHandle)`.
  - `ConnectionSerial() const → uint64`(개정 601 — 지형 3.10.2절 TN4b): 지금 렌더 연결의 번호다. 연결이 없으면 0이고, `AttachConnection`이 새 연결을 붙일 때마다 전에 쓰지 않은 값이다. 연결을 떼면 삽입 텍스처 등록부가 비므로, 지형 모듈은 handle과 함께 이 번호를 기억해 다르면 텍스처를 다시 만든다.
  - 텍스처·component 함수는 `BuildFrame`과 `Commit` 사이에 부르면 Fatal이다(그 packet이 가리키는 값이 바뀐다 — 광원과 같은 규칙).
- **늦은 연결(개정 601).** `AttachConnection`이 Actor마다 앞 64개 component만 Render 상태를 다시 표시하던 제한(`RenderSceneRescanComponents`)을 없앤다. 지형 Actor 하나가 렌더·충돌 component로 128개를 넘으면 뒤쪽이 장면에 영영 들어가지 않는다. component 수만큼 배열을 잡아 모두 표시하고, 할당에 실패하면 Error를 남기고 붙지 않은 상태로 실패를 돌려준다(새 연결을 붙이기 전에 모은다). 지형만이 아니라 모든 Render 상태 component에 적용된다.
- **머티리얼 → 렌더 머티리얼.** 렌더 머티리얼 캐시(`MaterialRenderCache`)는 `AssetId`로 키를 잡고 AssetManager로 요청한다(`MaterialRenderCache.h:60`). 그래서 TNR1a 접점은 **에셋인 머티리얼**(패키지의 주 객체)의 `AssetId`만 받는다(객체 → `AssetId` 변환 API가 없어 접점이 `ObjectHandle`을 받아도 구현이 쓸 수 없다 — 2026-12-18 구현 때 바꿈). 레벨 패키지의 하위 객체(지형 조합 instance — 지형 3.4절)와 런타임 동적 instance는 `AssetId`가 없어 이 접점으로 넘길 수 없다. 지형 모듈은 그런 머티리얼을 넘기기 전에 `Unsupported`로 거부한다(조용히 기본 머티리얼로 바꾸지 않는다). 이 둘의 렌더 경로는 단계 TNR1c(45.3절 — 지형 TN5의 선행)가 정한다. 개정 641(TNR1c2)부터 런타임 머티리얼은 `SceneMaterialRef`로 넘긴다(지형 14.4.1·14.4.2). 조합은 디스크에 없는 파생 에셋이라 `AssetId`를 갖는다(지형 14.5).
  - **Ready 대기.** 정적 메시와 같다(`RenderSceneSubsystem.cpp:383–430`): 구현은 머티리얼마다 캐시 요청을 걸고, 모두 Ready가 된 프레임에 `terrainAdds`(갱신이면 `terrainUpdates`)를 싣는다. 기다리는 동안 `UpdateComponent`·`RemoveComponent`가 오면 대기 중인 값을 바꾸거나 버린다. 머티리얼 로드가 실패하면 정적 메시와 같은 Warning을 내고 그 자리를 null로 바꾼다. 렌더러는 null 자리를 엔진 기본 머티리얼로 그린다(정적 메시 규칙 — 38.4절).
  - **해제.** 렌더러에 간 값의 캐시 참조는 그 값을 바꾸거나 지우는 packet이 받아들여진 뒤 놓는다(정적 메시와 같은 늦은 해제 — 렌더러가 아직 그 id를 그리는 동안 머티리얼이 사라지지 않는다). 아직 보내지 않은 값의 참조는 제거 때 바로 놓고, 갱신 때는 새 값의 머티리얼을 잡은 뒤 놓는다(같은 머티리얼이 사용자 0을 지나 적재가 취소되지 않는다). 텍스처도 늦게 회수한다: `RemoveTexture` 뒤 받아들여진 packet마다, 렌더러에 간 산 component 값이 그 텍스처를 더는 가리키지 않으면 lane `Retire`를 건다(교체 값이 새 머티리얼을 기다리는 동안은 남긴다). 렌더 연결이 떨어지면 모두 바로 놓는다.
- **처리 시점.** 구현은 받은 일을 모아 프레임 끝 `SceneChangeList`(45.2.2)에 싣는다(광원과 같다). 텍스처 생성·사각형 갱신은 lane 작업이라 같은 프레임 packet보다 먼저 lane FIFO에 들어간다.

#### 45.2.2 렌더 값(RenderData)

- **`RenderTerrainId`**(`RenderIds.h` — 다른 장면 id와 같은 slot + generation, 게임 lane 예약).
- **`TerrainTextureDesc`**(`RenderData/RenderTerrainDesc.h`): `width`·`height`·`mipCount`(형식은 `BGRA8Unorm` 고정 — 지형 2.2절 7·9, sRGB 끔·Clamp — 지형 9.4절 TND17). 이름은 두지 않는다(RenderData 값에는 이름이 없다 — 진단은 텍스처 번호로 한다, 2026-12-18 구현 때 바꿈).
- **`TerrainRenderDesc`**(같은 헤더, 값만 — 지형 3.2절 목록):
  - 배치: `lodGroupKey`(uint64 — 같은 키의 component가 한 LOD 격자를 쓴다, 지형 TND16), `gridCoord`(LOD 그룹 격자 좌표 — UE `RenderCoord`(`LandscapeRender.cpp:731–769`): 그룹 키 0이면 `sectionBase / componentSizeQuads`, 그룹이면 그룹 첫 component 중심을 원점으로 component X·Y 축에 투영해 반올림한 값. 지형 모듈이 채운다), `sectionBase`(component 시작 칸 — 자기 지형 안 칸 좌표, UE `SectionBase`, layer UV 이동이 쓴다), 둘 다 절댓값 ≤ `TerrainMaxGridCoord`(2^24 — 레코드가 float로 정확히 싣는 정수 범위), `componentSizeQuads`·`subsectionSizeQuads`·`numSubsections`.
  - 변환: `localToWorld`(Mat4d — component 변환, 지형 scale 포함), `actorWorldPosition`, `localBounds`(`RenderLocalBounds` — GPU Scene 항목의 local bounds, UE `ULandscapeComponent::CalcLocalBounds`의 값으로 위·아래 확장 포함 — 2026-12-18 구현 때 더함), world `bounds`(위·아래 확장 포함 — UE `NegativeZBoundsExtension`·`PositiveZBoundsExtension`).
  - 텍스처: `heightmap`(`RenderTextureRef`)과 `heightmapScaleBias`(Vec4f — UE `HeightmapUVScaleBias`), `weightmapScaleBias`·`weightmapSubsectionOffset`(UE `WeightmapUVScaleBias`·`WeightmapSubsectionOffset` — 머티리얼 weightmap UV 공급, 지형 3.3절). weightmap 텍스처 자체는 component 머티리얼(instance)의 텍스처 파라미터로 묶이므로(UE `Weightmap<i>` — 지형 3.1절 6) 렌더 값에 없다.
  - 머티리얼: `materials`(`Span<const RenderMaterialId>`)와 `lodToMaterial`(LOD마다 그 목록 번호 — UE `LODIndexToMaterialIndex`). 구멍이 있는 component는 지형이 구멍을 뚫는 조합을 이 목록에 넣는다(개정 649, 지형 14.7.1절). **채우는 쪽:** 지형 모듈은 `materials`를 비워 두고(렌더 머티리얼 id를 만들 수 없다), `WorldIntegration` 구현이 45.2.1의 캐시 결과로 채운다.
  - LOD 설정(지형 3.1절 1의 결과 — 렌더러는 계산하지 않고 받는다, UE `FLandscapeRenderSystem` LOD 값과 같은 뜻): `lod0ScreenSizeSquared`, `lod1ScreenSizeSquared`, `lodOnePlusDistributionScalarSquared`, `lastLodScreenSizeSquared`, `lastLodIndex`, `forcedLod`(−1 = 없음), `lodBias`(heightmap의 첫 상주 mip — UE `ComputeLODBias` = `GetCurrentFirstMip()`(`LandscapeRender.cpp:4510–4522`)이고 UE는 프레임마다 다시 읽는다(`FetchHeightmapLODBiases` — `:1112–1123`). Rocks 지형 heightmap은 mip 사슬 전체가 늘 있는 삽입 텍스처라(45.2.1) 0이다. heightmap 스트리밍이 생기면 렌더러가 프레임마다 텍스처의 첫 상주 mip으로 채운다. 정점 셰이더가 heightmap mip에서 뺀다 — UE `LodValue − LodBias`, `.ush:673·677`. 지형 component의 `lodBias`(UE `ULandscapeComponent::LODBias`)와는 다른 값이다), `lodBlendRange`(UE `InvLODBlendRange`의 역수). 기본값은 UE 지형 기본값(`LOD0ScreenSize` 0.5, `LOD0DistributionSetting` 1.25, `LODDistributionSetting` 3, `LODBlendRange` 0.1 — `LandscapeProxy.h:546–578`)에서 나온 값(0.25, 0.16, 9, 0.1)이다.
  - 마커: `castShadow`, `renderCustomDepth`·`customDepthStencilValue`, `visibleInMainPass`, `maxDrawDistance`(0 = 끝없음). `affectDistanceFieldLighting`(기본 참)은 전역 거리장이, `affectDynamicIndirectLighting`(기본 참)은 Radia 카드와 경로 추적이, 구멍 텍스처·channel은 둘 다 읽는다(37.5s절, 개정 793·819).
  - `mipToMipMaxDeltas`(`Span<const float>` — mip 사이 최대 높이 차, LOD 오차 bounds 보정 — UE `MipToMipMaxDeltas`).
  - **Span 수명.** `materials`·`mipToMipMaxDeltas`는 호출자 메모리를 가리킨다. 구현은 packet에 실을 때 frame arena로 복사한다(정적 메시 `CopyToArena` — `RenderSceneSubsystem.cpp:37·600`).
- **`SceneChangeList`**에 종류별 목록을 더한다(데칼·국소 안개 볼륨과 같은 모양): `terrainRemoves`(id), `terrainAdds`(`RenderTerrainAdd{id, desc}`), `terrainUpdates`(`RenderTerrainUpdate{id, desc}`). 적용 순서는 제거 → 추가 → 갱신(4.2절)이고 `materialAdds` 뒤다(머티리얼 id가 먼저 있어야 한다).
- **`RenderInstanceKind::Terrain`은 두지 않는다**(17.3절 요청 2)의 변경). `RenderInstanceDesc`는 메시 id·section 머티리얼이 중심이라 지형 값과 맞지 않는다. 데칼(30장)·국소 안개처럼 렌더러 쪽 테이블 `RenderTerrainTable`이 지형 component를 갖는다. 인스턴스 종류 열거와 처리기 등록은 메시 인스턴스용으로 남는다.

#### 45.2.3 렌더러 테이블과 GPU 자원

- **`RenderTerrainTable`**(`Renderer/RenderTerrainTable.h` — `RenderDecalTable`과 같은 자리, `RenderScene::Terrains()`): component마다 값 사본(머티리얼·`lodToMaterial`·`mipToMipMaxDeltas` 배열은 테이블이 갖는다), 머티리얼 사용자 수, GPU Scene 행(아래). LOD 그룹 번호는 TNR1b가 더한다.
  - 적용(`Apply(changes, materials, gpuScene)` — `Reserve`가 먼저 자리를 잡는다): 제거 → 추가 → 갱신. 갱신은 새 머티리얼 사용자를 먼저 잡고 옛 것을 놓는다. 거부는 `ContractViolations`에 세고 Error `Render terrain {Command} ignored for terrain {Index}:{Generation}: {Reason}`을 남긴다 — 모르는 id, 이미 산 index, 새롭지 않은 generation, 값 검사(`ValidateDesc` — 유한하지 않은 값, 음수 bounds, UE가 받지 않는 subsection 배치(UE 크기 7·15·31·63·127·255 밖 — 정점 수가 2의 거듭제곱이 아니거나 7칸 미만·255칸 초과, subsection 수 1–2 밖, component ≠ subsection × 수), heightmap null, LOD 번호(`lastLodIndex` 0…최대 LOD, `forcedLod` −1 또는 `lastLodIndex` — UE가 강제 LOD를 마지막 LOD로 둔다(`:1586–1594`), `lodBias` ≥ 0), 화면 크기(UE 불변식 `lod0² > lod1² ≥ 0`·분포² > 1 — UE 나눔수 ≥ 1.01, `:1548·1559`)·blend 범위·거리, 격자 좌표·시작 칸 범위, 머티리얼 없음·`lodToMaterial` 수 ≠ LOD 수·목록 밖 번호), 살아 있지 않은 머티리얼.
  - GPU Scene 행이 모자라면 component는 테이블에 남아 기다리고(`WaitingCount`, Error 한 줄), 다음 `Apply`가 다시 잡는다. 행 값 교체가 할당 실패로 안 되면 그 행도 다음 `Apply`가 다시 올린다.
- **GPU Scene 바깥 행.** `GpuScene::Update`는 `RenderScene`의 행에만 GPU 행을 붙이고 bounds를 메시 에셋에서 가져온다(`GpuScene.h:67`). 그래서 장면 밖 테이블이 행을 잡는 API를 더한다:
  - `GpuScene::AcquireExternalRow(const GpuSceneExternalEntry& entry) → Result<uint32>`, `UpdateExternalRow(row, entry) → Result<void>`, `ReleaseExternalRow(row)`. `GpuSceneExternalEntry`는 `localToWorld`·`actorWorldPosition`·`localBounds`(`RenderLocalBounds`)다 — 항목의 bounds는 장면 행처럼 local이고(21.7절), 음수 행렬식 표시는 변환에서 구한다(2026-12-18 구현 때 바꿈 — 원안의 world bounds·flags 인자). 오류: 유한하지 않은 값·음수 bounds·놓은 행 `InvalidArgument`, 빈 행 없음 `CapacityExceeded`, 할당.
  - 장면 행 테이블(`sceneRowOf_`)에 상위 bit(`ExternalGpuSceneRowBit` = `0x8000'0000`)를 붙인 바깥 번호를 적는다. 놓은 번호는 바로 다시 쓰지만 GPU 행은 다음 `Update`가 격리하므로 옛 행과 섞이지 않는다(번호의 GPU 행이 같을 때만 산 행이다). 재동기화는 잡힌 바깥 행을 모두 다시 올린다.
  - 바깥 행은 장면 행과 같은 GPU 배열·같은 레코드 모양(local → world, bounds, 이전 변환 — 21.7절)이고, 같은 격리 규칙(놓은 행은 GPU가 다 쓴 프레임 뒤에 다시 준다)을 따른다. 그래서 머티리얼의 위치·변환 공급 함수(21.6.1절)가 그대로 맞는다.
  - 지형은 움직이지 않으므로 이전 = 현재다(갱신으로 변환이 바뀐 프레임은 teleport — 22.9절).
- **가시성.** `ComputeVisibleRows`는 `RenderScene` 행만 돈다(`SceneVisibility.cpp:25`). 지형은 테이블 전용 loop `ComputeVisibleTerrain(table, view, out)`이 같은 판정 `IsInstanceVisible(worldBounds, flags, …)`(`SceneVisibility.h:31` — frustum·`maxDrawDistance`)를 component마다 부른다. occlusion은 정적 메시와 같은 HZB 판정을 그 결과에 이어 쓴다(개정 478 정정 — HZB occlusion은 TNR1d, 45.2.9).
- **LOD 버퍼(view별 블록).** 장면 자원 `SceneResources::terrainLods`(`R32Float` typed buffer — RenderBase 10.5절 경로, 프레임마다 업로드)는 view마다 블록 하나를 둔다(개정 478 정정 — 따로 두지 않고 `terrainData` 뒤에 붙인다, 45.2.9).
  - 블록 안에서 LOD 그룹의 자리(그룹 offset)는 view와 무관하다(그룹 순서와 격자 크기는 장면 값이다). 그래서 지형 레코드에 그룹 offset·격자 최소·크기를 두고, view는 블록 시작 `terrainLodBase` 하나만 view 상수(`ViewConstants`)로 받는다. 셰이더 칸 번호 = `terrainLodBase` + 그룹 offset + 격자 칸(UE `LandscapeIndirection[LandscapeIndex] + ComponentIndex`와 같은 계산을 view 상수 하나로 줄였다). (개정 478 정정 — 블록 시작은 view 상수가 아니라 그리기 상수다. 그림자 그리기가 자기 view 블록을 읽어야 하기 때문이다, 45.2.9.)
  - 빈 격자 칸(빠진 이웃)은 −1이다. 셰이더가 그 칸을 읽으면 자기 LOD로 바꾼다(지형 9.5절 "빠진 이웃 = 자기 LOD").
  - 그림자 깊이 pass는 `View` 자리에 그림자를 낳은 주 view(view 0)의 상수를 묶는다(`RendererGpu.cpp` 그림자 view 블록 — `views[0].constants`). 그래서 그림자 깊이 그리기도 `terrainLodBase`를 그대로 읽는다(45.2.5 — 개정 476 정정: 원안의 `ShadowDepthConstants::shadowTerrainLodBase`와 매크로는 두지 않는다. View·그림자 상수는 `cbuffer`라 셰이더는 접두어 없는 이름 `terrainLodBase`로 읽는다). (개정 478 정정 — view가 둘 이상이면 view 1의 cascade가 view 0 LOD로 그려져 자기 그림자가 어긋난다. 블록 시작을 그리기 상수로 옮기고 그림자 그리기는 자기 view 블록을 읽는다, 45.2.9.)
- **지형 레코드.** `SceneResources::terrainData`(`RGBA32Float` typed — skin 레코드와 같은 방식, 38.5a절 개정 322: 정수값은 정수값 float)에 그리기 component마다 레코드 하나: heightmap scale·bias, weightmap scale·bias·subsection offset, subsection 값(`SubsectionSizeVerts`·`NumSubsections`·layer UV 이동), 격자 좌표·그룹 offset·격자 최소·크기, `lastLodIndex`·`lodBias`·`lodBlendRange`, heightmap 크기(texel·역수 — UE `HeightmapTextureSize`).
- **그리기 레코드 자리.** `MeshDrawConstants::skinRecord`를 **`vertexInputRecord`로 개명**한다(`RendererShaderParameters.h:547`, 생성 HLSL `MeshDraw.vertexInputRecord`, skin 쪽 사용처 — `SkinRecords.h`·`ClothRecords.h`·`RendererGpu.cpp`·skin 정점 입력 소스를 함께 고친다). 뜻은 "그 정점 입력의 레코드 위치"다: skinned는 skin 레코드, 지형은 지형 레코드다. 한 그리기의 정점 입력은 하나라 자리가 겹치지 않는다. 지형 정점 입력은 `texCoordCount`를 읽지 않는다(UV 채널은 45.2.8 고정 배치).
- **공유 정점·index 버퍼.** (subsection 정점 수, subsection 수)마다 하나를 렌더러 공용 자원 캐시에 둔다(UE 45.1절과 같은 배치 — 정점 `UByte4` LOD 0 격자, index는 **LOD마다 따로 버퍼**이고 LOD n은 xy가 0…`(SubsectionSizeVerts >> n) − 1`인 정점을 가리킨다). index 형식은 정점 수가 65535를 넘으면 32 bit, 아니면 16 bit다(UE `:3508`). 개정 491 정정: index는 LOD를 이은 버퍼 하나이고 LOD마다 범위다(TNR1b1 `TerrainSharedGeometry::lods`, 45.2.10).
- **heightmap 묶기(그리기마다).** 그리기마다 묶는 텍스처는 지금 머티리얼 자원뿐이다(`RendererMaterialDraw.h:54–82`, `IsMaterialResource`). 지형은 엔진 예약 이름 둘을 더한다:
  - `TerrainHeightmap`(Texture2D) — **정점 단계와 픽셀 단계 둘 다** 읽는다. 샘플러는 이름 하나 `TerrainHeightmapSampler`이고 값은 단계마다 다르다: 정점 단계 point·clamp(`SampleLevel`로 mip 지정), 픽셀 단계 법선은 bilinear·clamp(UE `SF_Bilinear`, 45.1절 — 개정 476 정정, 45.2.8).
  - `ShaderResourceMap::Build`는 바깥 자원 판정(`external`)이 참인 자원만 테이블 밖으로 뺀다(`ShaderResourceMap.cpp:316–319`). 지금 그 판정은 `IsMaterialResource`다. 그래서 TNR1b3은 바깥 자원 판정을 "머티리얼 자원 또는 `TerrainHeightmap`·`TerrainHeightmapSampler`"로 넓히고, 지형 그리기 묶기가 두 이름을 직접 채운다(정점 입력 자원 — skin의 본 버퍼와 같은 분류). 엔진 위치 전용 파이프라인(depth·그림자·Wireframe)도 정점 단계에서 heightmap을 읽으므로 같은 판정을 쓴다(개정 476 정정 — 원안은 판정 방향을 거꾸로 적었다).
  - 텍스처가 아직 Pending이거나 retire되었으면 typed fallback(검정 2D — UE `GBlackTexture`와 같다)을 묶고 진단을 한 번 낸다. 개정 491 정정: Pending·Failed 모두 검정 fallback이고 Warning은 행마다 상태가 바뀔 때 한 번이다(45.2.10).
  - GL ES의 BGRA 흉내 swizzle(`GlesDeviceFrame.cpp:332–346`)은 pass 텍스처 묶기 경로(`BindPassTexture`)를 거쳐야 적용되므로 지형 heightmap도 그 경로로 묶는다(R·G·B·A 뜻이 형식마다 같다).

#### 45.2.4 정점 입력 타입 `Terrain`

- **이름.** 머티리얼 사용 대상 이름과 같은 `Terrain`(MaterialSchema `TerrainVertexInputName` — 21.5절 이름 규칙, 정점 입력 id = 이름 해시). TNR4의 사용 대상 몫이다(머티리얼 8.4절).
- **소스.** `/Engine/Private/VertexInput/TerrainVertexInput.rsh`(등록 소스 — 정적 메시와 같은 `VERTEX_INPUT_POSITION_ONLY`·`VERTEX_INPUT_MATERIAL_PASS` 갈래와 계약 함수 다섯 — 21.5절)와 `TerrainVertexFetch.rsh`(속성·LOD·높이 읽기).
- **location.** 0 = `UByte4`(x, y, subX, subY — `GraphicsTypes/VertexFormat.h`에 있다). 위치 전용 갈래도 같다.
- **LOD 식(UE 그대로 — 지형 3.1절 4, `.ush:47–75`·`:121–152`·`:640–688`).**
  - section LOD = min(view LOD 버퍼 값 + view LOD bias, `lastLodIndex`)(`GetSectionLod` — `:43–55`). view LOD bias는 UE `View.FarShadowStaticMeshLODBias`(먼 그림자 cascade 전용)다. Rocks 그림자에는 far cascade가 없으므로(`ShadowSetup.cpp:226`) 0이다 — 생기면 view 상수로 더한다. component `lodBias`는 여기 들어가지 않는다(아래 heightmap mip).
  - 그리는 LOD = floor(section LOD), `LodValues` = (그 LOD, 0, q, 1/q), q = `(SubsectionSizeVerts >> 그 LOD) − 1`(`GetLodValues` — `:63–75`).
  - 정점 xy는 그리는 LOD 격자 좌표다(45.1절 index 버퍼). component 정규화 좌표 = (xy × 1/q + subsection 번호) / NumSubsections이고, LB = max(|2x − 1|, |2y − 1|)를 `lodBlendRange`로 좁힌 값으로 자기 LOD와 가장 가까운 이웃 LOD(경계 값 = max(자기, 이웃))를 섞는다(`CalcLOD` — `:98–152`). 격자 밖 이웃 좌표는 clamp한다.
  - LodValue = floor(섞은 LOD), MorphAlpha = frac. 정점 좌표를 LodValue 격자로 내리고(A = floor(xy × 2^−(LodValue − 그리는 LOD))) 다음 LOD 격자 좌표(B = floor(A × 0.5))를 구한 뒤, 둘을 LOD 0 칸 단위로 되돌린다: CoordTranslate = (V × 2^−LodValue − 1, max(V × 0.5 × 2^−LodValue, 2) − 1) × (1 / `subsectionSizeQuads`)(V = subsection 정점 수), 현재 = A / CoordTranslate.x, 다음 = B / CoordTranslate.y(`.ush:660–669`). heightmap mip `LodValue − lodBias`와 `LodValue + 1 − lodBias`에서 높이·법선을 읽어 MorphAlpha로 위치·높이·법선을 섞는다(`:670–686`).
- **높이·법선 복원.** heightmap BGRA8: 높이 = R·G 16 bit, 법선 X·Y = 2 × byte / 255 − 1, Z = √(1 − x² − y²)(지형 2.2절 7 — UE `LandscapeDataAccess.h:40–71`와 같은 식). local 높이 = (h − 32768) × `LANDSCAPE_ZSCALE`(1/128 — 지형 2.2절)이다.
- **머티리얼 값.** local 위치(component 공간), tangent 기저는 UE `CalcTangentBasisFromWorldNormal`(`LandscapeVertexFactory.ush:381–390`): T = normalize(N.z, 0, −N.x), B = cross(N, T), 행 [T, B, N]이고 world로는 scale을 뺀 local → world 3×3을 곱한다(`LocalToWorldNoScaling` — `:515`). 픽셀 단계는 heightmap을 bilinear로 다시 읽어 픽셀마다 법선을 만든다(`VertexFactoryGetPerPixelTangentBasis` — `:392–403`). 정점 색 흰색, UV 0 = 지형 layer 좌표 `LayerTexCoord` = local xy + layer UV 이동(`SubsectionSizeVertsLayerUVPan.zw`) + subsection 번호 × subsection 크기(`:369` — 머티리얼 customized UV 0이 있으면 그 값 `:734`), 머티리얼 weightmap UV(`weightmapScaleBias`·subsection offset — 지형 머티리얼 노드가 읽는다, 노드는 지형 TN5).
- **이전 위치.** `GetVertexInputPreviousLocalPosition`은 현재 local 위치다(지형은 정적이고 velocity pass에 넣지 않는다 — 45.2.6).
- **셰이더 타입 거르기.** 머티리얼 pass·엔진 위치 전용 pass(depth·그림자)의 "메시 정점 입력"에 `Terrain`을 더한다. 머티리얼 쪽은 사용 대상에 `Terrain`이 있는 머티리얼만 그 퍼뮤테이션을 갖는다(엔진 기본 머티리얼은 모든 머티리얼 정점 입력 — 21.4절). 머티리얼 velocity(53.5절)는 `Terrain` 정점 입력이 스스로 거른다. 정점 입력이 거르는 타입은 엔진 기본 머티리얼의 완결 검사도 세지 않는다.

#### 45.2.5 LOD 계산(렌더 lane)

- **자리.** view 구성 뒤, 그리기 항목 모으기 전. view마다 지형 component마다 지형 3.1절 2·3 식 그대로다.
  - 화면 반경² s: 새 함수 `ComputeBoundsScreenRadiusSquared(boundsOrigin, sphereRadius, viewOrigin, projection)`(Renderer — UE `SceneManagement.cpp:933–943`을 그대로 옮긴다). 거리² = |origin − viewOrigin|² × `projection[2][3]`(정사영이면 그 항이 0이라 원근 축소를 무시한다), 화면 배율 = max(0.5 × `projection[0][0]`, 0.5 × `projection[1][1]`), s = (배율 × 반경)² / max(1, 거리²). Rocks 행렬 규칙이 UE와 같으므로(좌표·행렬 UE 5.8과 동일) 첨자도 같다. 정적 메시 LOD는 이 함수로 바꾸지 않는다(이 장 범위 밖).
  - 강제 우선순위(뒤가 이긴다 — 지형 3.1절 3): component `forcedLod` → 렌더러 설정 `terrain.forced_lod`(CVar, −1 = 없음 — UE render system `ForcedLODOverride`, 지형 3.8절) → view 강제 LOD(`ViewDesc::forcedLod`, −1 = 없음 — UE `GetViewLodOverride`) → 충돌 보기(지형 편집 보기 모드 — TNR5 때 더한다). 결과는 `lastLodIndex`로 자른다.
  - `ViewDesc::forcedLod`는 새 필드다. 채우는 쪽은 `WorldIntegration`이다: `render.force_lod`(UE `r.ForceLOD` — `WorldIntegrationSettings.cpp:28`, 지금 정적 메시 LOD 동기화가 읽는다)의 값을 view마다 넣는다. Renderer는 WorldIntegration CVar를 읽지 않는다.
  - 연속 LOD는 `ComputeLODFromScreenSize`(지형 3.1절 2). UE는 화면 반경²을 LOD 배율²로 나눈다(`ViewLODDistanceFactor × r.StaticMeshLODDistanceScale`). Rocks에는 둘 다 없어 배율은 1이다(45.2.7).
- **업로드.** view 블록의 LOD 그룹 격자 칸에 그 component LOD(float)를 쓴다. component 수가 많으면 Task로 나눈다(`terrain.async_lod_computation` — UE `r.LandscapeUseAsyncTasksForLODComputation`) — 결과가 칸마다 독립이라 순서와 무관하다.
- **그리기 LOD.** component마다 floor(section LOD) 하나로 subsection 전부를 그리기 하나로 그린다(그 LOD의 index 버퍼 전체). 이음매는 정점 셰이더가 맞춘다(45.2.4).
- **그림자 view.** UE는 LOD를 view family의 주 view마다 계산한다(`LandscapeRender.cpp:1233` — 모든 view가 모인 뒤 한 번, 스테레오는 왼쪽 눈 — `GetLODView`, `Engine/Private/SceneManagement.cpp:1014`). 그림자 깊이 view는 LOD를 따로 계산하지 않는다. Rocks도 그림자 깊이 그리기는 그 그림자를 낳은 주 view의 블록(`terrainLodBase` — 그림자 pass의 `View`가 그 view 상수다, 45.2.3)을 읽는다(주 view와 같은 높이 — 자기 그림자 어긋남이 없다). 그림자 캐시는 지형 LOD가 바뀌면 그 component의 캐시를 무효화해야 한다(UE `LandscapeRender.cpp:1078–1091` — 정적 지형이라도 LOD가 바뀌면 그림자 기하가 바뀐다, TNR1b3). (개정 478 정정 — 그림자 그리기의 LOD는 그 그림자 view의 주 view 블록이다(cascade·VoxelSun은 자기 view, local 광원은 view 0 — UE `FindViewForShadow`, `ShadowDepthRendering.cpp:1361–1398`). 캐시 무효화 근거도 45.2.9로 고친다: UE `:1078–1091`은 VSM 전용 높이 오차 판정이다.)

#### 45.2.6 그리기

- **pass.** depth prepass·base(Forward+ 불투명·Deferred GBuffer)·그림자 깊이·custom depth가 지형 그리기를 받는다(개정 478 정정 — Rocks에는 custom depth pass가 아직 없다. `SceneSupply`는 장면 값 공급만 한다. pass가 생기면 TNR1d가 지형을 넣는다). 그림자 깊이는 `castShadow`이고 `terrain.allow_shadows`(UE `r.AllowLandscapeShadows` — `bShadowRelevance`, `LandscapeRender.cpp:2148`, 지형 3.8절)일 때만이다. 투명 머티리얼은 다른 메시와 같이 투명 pass로 간다(정렬은 bounds 중심). (개정 478 정정 — 투명·물·Volume 지형 머티리얼은 TNR1d까지 그리지 않는다(Error 한 번), 45.2.9.)
- **velocity.** UE 지형의 velocity relevance는 `VelocityIncludeStationaryPrimitives(플랫폼)`(OpenXR motion vector를 직접 그리는 플랫폼만 참 — `RenderCore/Private/RenderUtils.cpp:1827–1831`)이거나 `DrawsVelocity()`(움직인 primitive)일 때다(`LandscapeRender.cpp:2147`). Rocks는 지형을 velocity pass에 넣지 않는다(결정 — 지형은 정적이고 카메라 움직임은 깊이 재투영으로 얻는다. Rocks에 OpenXR motion vector 경로가 생기면 그때 UE처럼 넣는다).
- **그리기 항목.** component마다 머티리얼 = `materials[lodToMaterial[LOD]]`(구멍이 있으면 Masked — 픽셀 `clip`은 머티리얼 opacity mask). 정적 메시와 같은 그리기 묶기(머티리얼 상수·텍스처, `MeshDrawConstants`)에 지형 레코드 위치(`vertexInputRecord`)·heightmap(45.2.3)을 더 묶는다. LOD 버퍼·지형 레코드 버퍼는 pass 단위 장면 자원이다. 그리기 하나에 component 하나다(UE도 component마다 그린다 — GPU culling `LANDSCAPE_TILE`은 후속).
- **머티리얼 없음.** `Terrain` 사용 대상이 없는 머티리얼로 그리면 엔진 기본 머티리얼로 그리고 Warning을 한 번 낸다(조용한 대체 금지 — 38.4절과 같다).

#### 45.2.7 TNR1b1 세부 — CPU 계산과 자원 자료(2026-12-18, 개정 467)

그리기 없이 단위 시험으로 닫는 몫이다. 셰이더·GPU 자원은 TNR1b2·TNR1b3이 이 값을 그대로 쓴다.

- **`Renderer/TerrainLod.h`**(새):
  - `float ComputeBoundsScreenRadiusSquared(const Vec3d& boundsOrigin, double sphereRadius, const Vec3d& viewOrigin, const Mat4d& viewToClip)` — UE `SceneManagement.cpp:933–943` 그대로(45.2.5). 거리²는 double로 구하고 float로 바꾼다(UE `FVector::DistSquared`는 double, 결과 float).
  - `float ComputeTerrainLodFromScreenSize(const TerrainRenderDesc& desc, float screenSizeSquared)` — UE `ComputeLODFromScreenSize`(`LandscapeRender.cpp:575–590`) 그대로. 식의 0 나눗셈·log(1)은 desc 검사가 막는다(UE 불변식 `lod0² > lod1²`·분포² > 1 — UE는 나눔수를 1.01 이상으로 잘라 늘 지킨다).
  - `struct TerrainLodOverrides { int32 system = −1; int32 view = −1; }`와 `float ComputeTerrainLodForView(const TerrainRenderDesc& desc, const Vec3d& viewOrigin, const Mat4d& viewToClip, TerrainLodOverrides overrides)` — UE `ComputeLODForView`(`:4479–4507`): 강제 값은 component → system → view 순으로 뒤가 이기고 `lastLodIndex`로 자른다. 강제가 없으면 world `bounds`(origin·반경)의 화면 반경²으로 연속 LOD를 구한다. UE의 LOD 배율(`ViewLODDistanceFactor × r.StaticMeshLODDistanceScale`)은 Rocks에 둘 다 없어 1이다(생기면 여기서 나눈다 — 지형 desc의 LOD 화면 크기도 같은 배율로 나눈다, 지형 3.1절 1). 결과는 0 이상이다.
- **LOD 그룹 격자**(`RenderTerrainTable`): 같은 `lodGroupKey`의 component가 한 격자를 쓴다(UE `FLandscapeRenderSystem` — `LandscapeKey`마다 `Min`·`Size`). 그룹은 키 오름차순이고, 그룹 격자는 그 component들의 `gridCoord` 최소·최대 사각형, 그룹 offset은 앞 그룹 칸 수의 합이다. 칸 번호 = offset + (y − min.y) × size.x + (x − min.x). 추가·제거·키·격자 좌표가 바뀐 `Apply` 끝에 다시 만든다. 같은 그룹의 같은 격자 좌표에 둘이 오면 뒤에 온 것(행 번호가 큰 것)을 그리지 않고 Error를 겹치는 동안 한 번 남긴다(행 마커 — 칸을 얻으면 지운다. UE는 같은 칸에 둘을 두지 않는다 — check). 그룹 폭·높이나 누적 칸 수가 `TerrainMaxLodCells`(2^24)를 넘는 그룹은 그리지 않고 Error다. 공개: `LodGroups()`(키·min·size·offset), `LodCellCount()`, `LodCell(row)`(그 행의 칸, 그리지 않으면 `NoTerrainLodCell`).
- **view LOD 블록 채우기.** `void FillTerrainLodBlock(const RenderTerrainTable& table, const Vec3d& viewOrigin, const Mat4d& viewToClip, TerrainLodOverrides overrides, Span<float> block)` — block 크기 = `LodCellCount()`, 빈 칸 −1, 칸마다 `ComputeTerrainLodForView`.
- **지형 레코드**(`Engine/Shaders/Shared/TerrainRecordLayout.h` — `GpuSceneLayout.h`처럼 C++·셰이더 공용 상수, float4 8개, 정수값은 정수값 float):
  - 0 `heightmapScaleBias`(UE `HeightmapUVScaleBias`), 1 `weightmapScaleBias`(UE `WeightmapUVScaleBias`).
  - 2 (heightmap subsection offset u·v, `weightmapSubsectionOffset.x`, `subsectionSizeQuads`) — UE `SubsectionOffsetParams`(`LandscapeRender.cpp:2330–2335`). heightmap subsection offset = `subsectionSizeVerts / heightmap 폭·높이`(UE `HeightmapSubsectionOffsetU·V`)다.
  - 3 (`subsectionSizeVerts`, 1 / `subsectionSizeQuads`, layer UV 이동 x·y) — UE `SubsectionSizeVertsLayerUVPan`(`:2324–2329`). layer UV 이동 = `sectionBase`(UE `SectionBase`).
  - 4 (`numSubsections`, `lastLodIndex`, `lodBias`, 1 / max(0.01, `lodBlendRange`)) — UE `NumSubsections`·`LastLOD`·`InvLODBlendRange`(`:1400`).
  - 5 (그룹 offset, 그룹 min x·y, 그룹 size x), 6 (그룹 size y, `gridCoord` x·y, `weightmapSubsectionOffset.y`) — UE `LandscapeContinuousLODParameters` `Min`·`Size`와 `ComponentBaseX·Y`.
  - 7 (heightmap 폭, 높이, 1 / 폭, 1 / 높이) — UE `HeightmapTextureSize`. 폭·높이는 1 이상으로 쓴다(UE `:1486–1487·2344–2348`, 2의 heightmap subsection offset도 같다). UE는 subsection offset에 에셋 크기를, `HeightmapTextureSize`에 상주 resource 크기를 쓴다 — Rocks 삽입 텍스처는 둘이 같아 하나로 받는다(스트리밍이 생기면 나눈다).
  - `PackTerrainRecord(const TerrainRenderDesc& desc, const TerrainLodGroup& group, uint32 heightmapWidth, uint32 heightmapHeight, shader::ShaderFloat4* out)`. heightmap 크기는 텍스처 테이블에서 TNR1b3이 넘긴다. (개정 478 정정 — 렌더러에는 텍스처 테이블이 없다. heightmap 크기는 `TerrainRenderDesc::heightmapSize`로 오고, 레코드 끝에 GPU 행 칸이 붙는다, 45.2.9.)
- **공유 기하**(`Renderer/TerrainSharedGeometry.h`): `BuildTerrainSharedGeometry(subsectionSizeQuads, numSubsections, out)` — 정점은 UE 순서(subY → subX → y → x, `UByte4`(x, y, subX, subY) — `:3260–3300`), LOD n index는 xy 0…`(SubsectionSizeVerts >> n) − 1` 격자의 사각형마다 (i00, i11, i10), (i00, i01, i11)(`:3308–3372`, winding UE 그대로), LOD 수 = `TerrainMaxLod + 1`. subsection 배치 상수(`TerrainMin·MaxSubsectionSizeQuads` 7·255, `TerrainMaxSubsections` 2)는 이 헤더에 두고 `RenderTerrainTable` 검사와 함께 쓴다(7칸 미만은 거부). 시작에 `out`을 모두 비운다(`lods` 포함). index 형식은 `TerrainUses32BitIndices(정점 수)` = 정점 수 > 65535(`:3507`). LOD n index 수 = `NumSubsections² × ((SubsectionSizeVerts >> n) − 1)² × 6`.

#### 45.2.8 TNR1b2 세부 — 정점 입력 `Terrain`·개명·LOD 블록 시작(2026-12-18, 개정 476)

셰이더 소스·셰이더 파라미터·셰이더 타입 거르기의 몫이다. GPU 버퍼 업로드·묶기·그리기는 TNR1b3이다. 컴파일 시험으로 닫는다.

- **개명.** `MeshDrawConstants::skinRecord` → `vertexInputRecord`(45.2.3). C++ 사용처(`RendererGpu.cpp`의 그리기 값 둘)와 skin 셰이더(`SkinnedMeshSkinning.rsh` — `MeshDraw.vertexInputRecord`)를 함께 고친다. `SkinRecordOf`·`NoSkinRecord` 등 skin 레코드 자체 이름은 그대로다(자리 이름만 바뀐다).
- **셰이더 파라미터.**
  - `SceneResources`에 `terrainData`(`ShaderBuffer<ShaderFloat4>` — 지형 레코드, 45.2.7)·`terrainLods`(`ShaderBuffer<float>` — view LOD 블록들)를 더한다(개정 478 정정 — `terrainLods`는 지우고 LOD 블록을 `terrainData` 뒤에 붙인다, 45.2.9). HLSL 이름 `sceneResources_terrainData`·`sceneResources_terrainLods`. 값 채우기·`MeshPassBindingNames` slot은 TNR1b3이다(그 전에는 지형 그리기가 없고, 쓰지 않는 셰이더는 선언이 빠진다).
  - `ViewConstants::terrainLodBase`(uint — 이 view 블록의 시작 원소, `viewMode` 뒤 빈 칸이라 벡터 수가 늘지 않는다)를 더한다. 채우기는 TNR1b3이다(그 전에는 0). 그림자 깊이 pass는 `View`에 주 view 상수를 묶으므로 따로 값을 두지 않는다(45.2.3). (개정 478 정정 — 지운다. 블록 시작은 그리기 상수다, 45.2.9.)
  - 셰이더는 `cbuffer` 멤버 이름 그대로 `terrainLodBase`를 읽는다(View 상수는 접두어가 없다 — `viewMode`와 같다).
- **heightmap 자원 이름(45.2.3 정정).** `Texture2D TerrainHeightmap`과 샘플러 **하나** `TerrainHeightmapSampler`를 소스에 직접 선언한다(엔진 예약 이름 — `IsMaterialResource` 거짓). 샘플러 값은 단계마다 묶기가 정한다: 정점 단계 point·clamp(UE `HeightmapTextureSampler`), 픽셀 단계 bilinear·clamp(UE `NormalmapTextureSampler` — 45.1절). 45.2.3의 `TerrainNormalmapSampler`는 두지 않는다(단계마다 샘플러는 하나만 쓰므로 이름 하나에 단계별 값을 묶으면 UE와 같은 값이 된다. GL ES도 texture unit을 단계마다 따로 잡고 단계·location마다 묶어 문제가 없다 — `ShaderGlesBindings.cpp`·`GlesDeviceBuffers.cpp`). heightmap은 선형(sRGB 끔) 비압축 BGRA8이다(45.2.1 — 지형 TND17).
- **`TerrainVertexFetch.rsh`(속성·LOD·높이).** 머티리얼 소스를 include하지 않는다(위치 전용 엔진 타입도 쓴다). 위치 전용 pass가 부르는 `VertexInputAttributes`·`GetVertexInputLocalPosition`·`GetVertexInputPreviousLocalPosition`을 이 파일이 준다(`PositionOnlyDepth.rsf`·`ShadowDepthPositionOnly.rsf`·`WireframePass.rsf`).
  - 정점 속성: `uint4 position : ATTRIBUTE0`(UByte4 — x, y, subX, subY). 위치 전용 갈래도 같다.
  - 레코드 읽기: `TerrainRecordLoad(i)` = `sceneResources_terrainData.Load(MeshDraw.vertexInputRecord + i)`, 자리 번호는 `Shared/TerrainRecordLayout.h`(C++와 같은 상수).
  - LOD(UE `LandscapeVertexFactory.ush:20–150` 그대로): 칸 번호 = `terrainLodBase` + 그룹 offset + (gridY − minY) × sizeX + (gridX − minX). 칸 값이 음수(빈 칸)면 자기 LOD로 읽는다(지형 9.5절 — UE는 0을 쓰고 `max`로 같은 결과). section LOD = min(칸 값 + 0, `lastLodIndex`)(UE `FarShadowStaticMeshLODBias`는 Rocks에 없어 0 — 45.2.4). 이웃은 자기 격자 좌표 + 가까운 변 방향을 그룹 격자 안으로 clamp해 읽고, 경계 LOD = max(자기, 이웃)이다.
  - 정점 위치(UE `GetVertexFactoryIntermediates` `:639–688` 그대로): 그리는 LOD(floor(section LOD))의 `LodValues`, `CalcLOD`, LodValue·MorphAlpha, 두 LOD 격자 좌표와 CoordTranslate로 LOD 0 칸 단위로 되돌리기(45.2.4), heightmap `SampleLevel`(mip `LodValue − lodBias`, `LodValue + 1 − lodBias`, UV = 좌표 × heightmap scale + bias + 0.5 × scale + subsection × subsection offset), 높이 복원 `(R × 255 × 256 + G × 255 − 32768) / 128`(UE `DecodePackedHeight` — `Common.ush:2312–2328`), 법선 xy = lerp(B·A) × 2 − 1, z = √max(1 − x² − y², 0). local 위치 = lerp(현재·다음) + subsection × `subsectionSizeQuads`(UE `GetLocalPosition` `:329–332`).
  - 이전 위치 = 현재 위치(45.2.4).
  - 좌표 함수(UE `GetLandscapeTexCoords` `:365–379`): layer = local xy(subsection 더하기 전) + layer UV 이동 + subsection × `subsectionSizeQuads`, weightmap = local xy × weightmap scale + bias + subsection × weightmap subsection offset, heightmap = local xy × heightmap scale + bias + 0.5 × scale + subsection × heightmap subsection offset.
  - tangent 기저(UE `CalcTangentBasisFromWorldNormal` `:381–389`): T = normalize(N.z, 0, −N.x), B = cross(N, T), 행 [T, B, N]. world로는 `GpuSceneLocalToWorldNoScale`(scale을 뺀 local → world)를 곱한다(UE `LocalToWorldNoScaling`). 부호는 1이다(UE `UnMirrored = 1`·`TwoSidedSign = 1` — 픽셀의 양면 부호도 머티리얼과 상관없이 1, `:515–524`).
- **`TerrainVertexInput.rsh`(계약 함수 다섯 — 정적 메시와 같은 이름·인자).**
  - UV 채널(UE `GetMaterialVertexParameters` `:537–606` 그대로): 0 = layer xy, 1 = (layer x, local z) — XZ, 2 = (layer y, local z) — YZ, 3 = weightmap, 4 = 0(lightmap — Ignis가 지형 lightmap을 맡을 때 채운다), 5 = heightmap, 6·7 = 0.
  - 정점 색 흰색(1, 1, 1, 1), 정점 법선 = N(world), tangent = T(world), `tangentToWorld` = [T, B, N](world).
  - 출력 배치(정적 메시와 같은 이름 — pass가 `translatedWorldPosition`·`tangentToWorld0.w`·`instanceIndex`를 읽는다): `SV_Position`, TEXCOORD0 위치, 1 = (정점 T, pass 값 w — 반투명·물 pass가 w에 정점 구름 그림자를 쓴다), 4 인스턴스, 5 WPO 전 위치(WPO일 때), 6 = (UV 0, UV 1)(머티리얼 CustomizedUv 수 ≥ 1), 7 = UV 2(수 ≥ 3), 8 = (weightmap, heightmap) UV(늘 — 픽셀 기저가 heightmap UV를 읽고 masked depth·그림자 PS도 법선을 계산한다), 10–15 사용자 보간. 정점 색·정점 N은 보내지 않는다(흰색 고정, 픽셀 기저를 다시 만든다). UV 0–2는 머티리얼 CustomizedUv 결과(UE `VertexFactoryGetInterpolantsVSToPS` `:714–773` — 머티리얼이 고치지 않으면 정점 값)이고, 3·5는 CustomizedUv와 상관없이 weightmap·heightmap 값이다(UE `GetMaterialPixelParameters` `:468–531`).
  - 픽셀 기저(UE `VertexFactoryGetPerPixelTangentBasis` `:392–403`): heightmap UV로 `TerrainHeightmap`을 bilinear `Sample`해 B·A로 법선을 만들고 위 식으로 local 기저를 만든 뒤 scale을 뺀 local → world를 곱한다(거울 변환에서도 B를 다시 뒤집지 않는다 — UE와 같다). 픽셀 문맥의 `vertexNormal`·`vertexTangent`도 이 기저의 N·T다(UE `VertexNormal()` = `TangentToWorld[2]` — `HLSLMaterialTranslator.cpp:11749–11756`, 지형은 픽셀 기저 `:512–515`).
  - 사용자 보간 상한은 정적 메시와 같다(6 — UE 지형은 사용자 보간을 받지 않지만 Rocks는 같은 출력 칸을 쓴다, 넘으면 `#error`).
- **셰이더 타입 거르기.** `IsDrawnVertexInput` = 메시 넷 ∪ `Terrain`. 머티리얼 pass 타입 전부(`MaterialPassShouldCompile` — depth·Forward+ 불투명·GBuffer·그림자·반투명·distortion·SingleLayerWater·볼륨 voxel화·Wireframe 머티리얼 — UE `FLandscapeVertexFactory::ShouldCompilePermutation`도 pass를 가리지 않고 지형 사용 머티리얼이면 컴파일한다)와 엔진 메시 타입 중 위치 전용 depth·그림자 위치 전용 둘·Wireframe 둘은 `IsDrawnVertexInput`, velocity 위치 전용 둘은 메시 넷만(45.2.6 — 지형은 velocity pass에 없다). 머티리얼 쪽은 사용 대상(`Terrain`)이 있는 머티리얼만 그 조합을 쿠킹한다(TNR4a).
- **등록.** `RendererVertexInputTypes()` 끝에 `Terrain`(`/Engine/Private/VertexInput/TerrainVertexInput.rsh`, 엔진 소유)을 더한다(정점 입력 id = 이름 해시 — 머티리얼 사용 대상 `TerrainVertexInputName`과 같다).
- **시험.** 등록(다섯째 정점 입력 = `Terrain`, id = 이름 해시), 거르기(머티리얼 pass·위치 전용 depth·그림자·Wireframe은 `Terrain`을 받고 velocity는 받지 않는다), 엔진 조합 수(그리는 엔진 메시 타입 다섯 × 정점 입력 다섯 + velocity 둘 × 넷), 컴파일(`RendererShaders_CompilesMeshPassTypes`가 첫째 정점 입력에 더해 `Terrain`으로도 머티리얼 pass 타입·엔진 메시 타입을 형식 넷 모두 경고 없이 컴파일한다), 엔진 셰이더 행렬(`EngineShaderCompileMatrixTests` — 등록만으로 `Terrain` 조합이 들어간다).

#### 45.2.9 TNR1b3 세부 — 프레임 자료·GPU 자원·그리기(2026-12-18, 개정 478)

두 단계로 나눈다. TNR1b3a는 렌더 lane CPU 몫이다(설정·heightmap 크기·가시성·LOD 블록·머티리얼 고르기·그리기 목록·그림자 caster·캐시 서명·버퍼 내용)와 그 자료 배치에 맞춘 셰이더 읽기다. 단위 시험과 셰이더 컴파일 시험으로 닫는다. TNR1b3b는 GPU 몫이다(버퍼 올리기·공유 기하·heightmap 묶기·셰이더 열기·pass마다 그리기 기록). 렌더러 시험과 TNR1b4 화면으로 닫는다.

- **장면 자원 하나(45.2.3·45.2.8 정정).** 메시 pass의 이름 붙은 버퍼 view slot은 8개다(개정 491에서 16 — 45.2.10, `graphics::MaxPipelineNamedSlots` = `MaxDrawBufferViews`). 지금 7개를 쓴다(`RendererMaterialDraw.cpp` — instance 자료·instance index·광원 둘·skin·morph·천). 두 개를 더하려면 상한을 올려야 하는데 모든 backend가 영향을 받고, GL ES는 typed buffer가 텍스처 유닛을 차지한다. 그래서 `terrainLods`를 두지 않고 `terrainData` 하나에 LOD 블록과 레코드를 함께 담는다(`TerrainDataSlot = 7`). 개정 491 정정: 상한을 16으로 올리고(TNR1b3b0) slot 7은 렌더 HV6b 몫이라 지형은 slot 8이다(45.2.10).
  - `terrainData`(RGBA32Float typed) = [LOD 영역: view 블록을 view 순서로 잇고 float 넷을 원소 하나에 담는다] + [그리는 행의 레코드(`TerrainRecordFloat4Count`씩, 행 오름차순)]. LOD 영역의 남는 칸은 −1이다.
  - 구현 정정(TNR1b3a): 레코드는 "그리는 행"이 아니라 살아 있고 GPU 행과 LOD 칸이 있는 행마다 둔다(view·그림자 목록과 무관하게 정해져 행 → 레코드 시작이 프레임 안에서 하나다 — `TerrainFrame::recordOfRow`).
  - view v의 블록 시작(float 번호) = v × `table.LodCellCount()`다. 레코드 시작(float4 번호) = LOD 영역 원소 수 + 그리는 행 순번 × `TerrainRecordFloat4Count`다.
  - `SceneResources::terrainLods`·HLSL `sceneResources_terrainLods`와 `ViewConstants::terrainLodBase`는 지운다.
- **지형 그리기는 instance 목록을 쓰지 않는다.** depth prepass와 base pass는 `InstanceIndicesSlot`에 GPU 간추리기가 쓴 목록(`list.listRead`)을 묶는다(`RendererGpu.cpp` depth·base 기록). 그 목록은 view 범위만 채우므로 범위 밖에 붙인 항목은 값이 정해지지 않는다. 그래서:
  - 레코드에 GPU Scene 행 칸을 더한다(`TerrainRecordInstanceFloat4` = 8 — x = GPU 행의 아래 16 bit, y = 위 16 bit(둘 다 정수값 float — `TerrainRecordGpuRowHighShift` = 16·`TerrainRecordGpuRowLowMask` = `0xFFFF`), zw = 0). `TerrainRecordFloat4Count` = 9다. 지형 정점 입력은 instance를 `uint(x) | (uint(y) << 16)`으로 읽는다. 행의 bit를 float 하나에 그대로 실으면(`asfloat`) 2^23 아래 행이 모두 subnormal이라 flush-to-zero GPU(GL ES highp·lavapipe)에서 0이 되고, 정수값 float 하나는 2^24를 넘는 행에서 정확하지 않다.
  - `MeshDrawConstants::instanceListOffset`은 정점 입력 `Terrain`에서는 "이 그리기가 읽을 LOD 블록 시작(float 번호)"이다(`vertexInputRecord`처럼 뜻을 정점 입력이 정한다 — 지형은 instance 목록을 읽지 않는다). 셰이더 칸 값 = `terrainData.Load(i >> 2)[i & 3]`, i = 블록 시작 + 그룹 offset + 격자 칸.
  - 지형 그리기는 늘 직접 그리기다(instance 1). 메시 그리기를 indirect로 바꾸는 단계(`makeIndirect`) 뒤에 붙인다. depth는 P1 prepass에만 그린다(HZB occluder에 들어가고 두 번 그리지 않는다). prepass를 끄면 base pass가 깊이를 쓴다(메시와 같다).
- **heightmap 크기(45.2.2·45.2.7 정정).** 렌더러 CPU에는 텍스처 테이블이 없다(크기를 아는 곳은 텍스처를 만든 쪽이다 — rect light가 `rectSourceTextureSize`를 싣는 것과 같다). `TerrainRenderDesc::heightmapSize`(`IntVec2` — mip 0 텍셀 크기)를 더한다. `WorldIntegration`이 삽입 텍스처 등록부에서 채운다(등록부에 없는 heightmap은 `SetTerrainValues`가 `InvalidArgument`로 거부한다 — 공급자 값은 무시한다). `ValidateDesc`는 0을 거부한다.
- **heightmap 내용 revision.** `TerrainRenderDesc::heightmapRevision`(uint32)을 더한다. `WorldIntegration`이 삽입 텍스처 사각형 갱신(TNR2)마다 그 텍스처의 revision을 올리고, 그 텍스처를 쓰는 살아 있는 지형 항목을 갱신으로 다시 보낸다(같은 텍스처를 여러 component가 쓴다). 그림자 캐시 서명이 읽는다(아래).
- **마커(UE 동등).** `TerrainRenderDesc::receivesDecals`·`castContactShadow`(기본 참 — UE primitive 기본 decal 수신, 지형 proxy `bCastContactShadow`)를 더한다. base 그리기의 스텐실 기준 값과 contact shadow 그리기 flag가 읽는다(메시 묶음과 같은 값).
- **설정.** CVar 넷을 Renderer(`RendererSettings.cpp`)에 둔다(이름은 지형 3.8절 테이블): `terrain.forced_lod`(int, −1…7, 기본 −1 — 7은 `TerrainMaxLodCount − 1`), `terrain.allow_shadows`(0·1, 기본 1), `terrain.async_lod_computation`(0·1, 기본 1), `terrain.render_polyte`(0·1, 기본 1 — 개정 902, 지형 16.6절).
  - 렌더 lane은 설정을 읽지 않는다(41.6c절). 게임 lane이 `TerrainRenderSettingsFromCVars()`로 `TerrainRenderSettings{forcedLod, allowShadows, asyncLodComputation, renderPolyte}`을 만들어 `SceneFrameSettings::terrain`(엔진 lane)과 Sandbox `ScreenPacket::terrain`에 싣는다. 렌더 lane이 `RendererLaneScenes::SetTerrainSettings` → `Renderer::SetTerrainSettings`로 넘긴다(`maxAnisotropy`와 같은 길).
  - `Renderer`의 기본값은 CVar 기본값과 같다(−1·참·참). 지금 `SceneFrameSettings`를 채우는 곳은 `SceneLaneSelfTest`뿐이고 `MaterialSceneSelfTest`는 setter를 직접 부른다. Strata RS14 호스트가 생기면 같은 값을 채워야 한다(그 호스트의 할 일 목록에 넣는다).
  - `ViewDesc::forcedLod`(int32, 기본 −1)를 더한다. `RenderSceneConnection`이 view 칸에 시간을 채우는 자리에서 `render.force_lod` 값을 채운다(공급 함수가 덮어쓸 수 있다 — 45.2.5). `CheckView`가 −1 미만을 거부한다(그 view를 그리지 않고 Error). `RenderView::forcedLod`로 옮긴다. capture view(반사·sky)는 −1이다.
  - 구현 정정(TNR1b3a): UE `r.ForceLOD`처럼 음수는 모두 끔이라 연결이 −1로 바꿔 채운다(`render.force_lod`에는 범위가 없다). CVar는 설정 문맥이 묶인 스레드에서만 읽으므로, 설정 문맥 없이 장면을 만드는 호스트(시험·도구)는 −1이다(`DevelopmentShaderProvider`와 같은 판정).
- **가시성.** `ComputeVisibleTerrain(table, view, out)`(SceneVisibility): 살아 있고 GPU 행이 있는 행(구현 정정 — LOD 칸도 있어야 한다: 같은 칸의 뒤 행·칸 상한을 넘은 그룹은 그리지 않는다)마다 `IsInstanceVisible(desc.bounds, desc.visibleInMainPass ? RenderInstanceVisible : 0, desc.maxDrawDistance, view)`이고, 결과는 행 오름차순이다. 행 수가 `VisibilityMinBatchRows`를 넘으면 `ComputeVisibleRows`와 같은 방식으로 ParallelFor로 나눈다.
  - HZB occlusion은 TNR1d다(45.2.3 정정 — 정적 메시의 HZB 판정은 GPU 간추리기가 view 묶음 범위 안에서 하고, 지형은 그 밖의 직접 그리기다). 그 전까지 지형은 frustum·거리만 거른다.
- **LOD 블록.** view마다(`RenderViewResult` 순서 — capture view 포함) 블록 하나(`table.LodCellCount()` 칸)를 채운다. 강제 값은 {system: `terrain.forced_lod`, view: `view.forcedLod`}다.
  - 새 함수 `FillTerrainLodRows(table, viewOrigin, viewToClip, overrides, rowBegin, rowEnd, block)`가 행 범위의 칸만 쓴다. `FillTerrainLodBlock`은 빈 칸 −1을 채운 뒤 전체 범위로 이 함수를 부른다. `terrain.async_lod_computation`이 켜졌고 테이블 행 수가 `TerrainLodMinBatchRows`(64) 이상이면 행 범위를 ParallelFor로 나눈다(칸이 행마다 독립이라 결과가 같다). UE `r.LandscapeUseAsyncTasksForLODComputation`은 render thread와 겹치는 async task다(`LandscapeRender.cpp:1235–1301`). Rocks는 같은 프레임 안 나눔으로 대응한다(렌더 lane이 LOD를 바로 쓴다).
  - 행이 없으면 LOD 영역이 없다.
  - 그리는 LOD = floor(min(칸 값, `lastLodIndex`))다. 셰이더 `TerrainSectionLod`와 같은 식이다(`ComputeTerrainLodForView`는 강제 값이 아니면 `lastLodIndex`로 자르지 않는다).
- **머티리얼 고르기.** 행·LOD마다 own은 `materials[lodToMaterial[LOD]]`다(개정 649가 따로 두던 구멍 머티리얼 칸을 없앰). 고르기는 메시 section과 같은 `ChooseSectionMaterial(own, engineDefault, hasContext)`다(23.6절): Own → own, EngineDefault → 엔진 기본(Warning), Wait → 이번 프레임 그리지 않음(Info), MissingDefault → 그리지 않음(Error). 부르기 전에 영역을 거른다(`RebuildDrawItems`와 같다): Volume 영역은 그리지 않고(TNR1d — Error 한 번), 그 밖의 표면이 아닌 영역(decal 등)은 엔진 기본이다. null 머티리얼은 엔진 기본이다(45.2.1).
  - 로그는 행·머티리얼 목록 번호마다 선택이 바뀔 때 한 번이다(테이블 행이 직전 선택을 갖는다 — 갱신으로 목록이 바뀌면 처음부터). 구현 정정(TNR1b3a): 머티리얼 목록이 같은 갱신은 선택을 남긴다. heightmap 사각형 갱신이 같은 텍스처를 쓰는 component를 모두 값 교체로 다시 보내므로, 남기지 않으면 칠할 때마다 대체·대기 로그가 다시 나온다. add는 늘 처음부터다.
  - 고른 머티리얼이 투명·물이면 TNR1d까지 그리지 않는다(머티리얼마다 Error 한 번 — 조용히 빼지 않는다).
- **그리기 항목.** `TerrainDrawItem{row, lod, material, pass, cull}`이다. pass 판정은 메시 section과 같다(`RenderScene::RebuildDrawItems`): depth = `DepthPassVertexNeeded` ? MaterialDepth : PositionDepth(material은 MaterialDepth일 때만), base = BasePass, 그림자 = `ShadowDepthMaterialNeeded` ? ShadowMaterial : ShadowDepth, Wireframe = 메시 `WireframeItem`과 같은 판정. cull은 양면 머티리얼이면 None, local → world 행렬식이 음수면 Front, 아니면 Back이다.
  - view 목록 `RenderViewResult::terrainDraws`: 보이는 행 순서로 depth·base 항목(Wireframe view는 Wireframe 항목만 — 메시와 같다). velocity는 없다(45.2.6).
- **그림자.** caster는 `castShadow` ∧ `terrain.allow_shadows` ∧ `ShadowCasterOverlaps(setup, bounds.origin, bounds.sphereRadius)`다(숨은 caster도 — 메시처럼 Visible은 보지 않는다). 목록은 `ShadowFrame::terrainDraws`, 범위는 `ShadowViewBatches::terrainOffset`·`terrainCount`다.
  - LOD 블록은 그 그림자 view의 주 view 것이다: cascade는 `setup.viewIndex`, local 광원(spot·point 면)은 view 0(UE `FindViewForShadow`가 처음 관련 view를 고른다 — `ShadowDepthRendering.cpp:1361–1398`). caster의 그리는 LOD와 서명도 같은 블록에서 구한다. VoxelSun 그림자만 다르다: 주 view가 아니라 그 voxel 단계의 LOD 블록을 쓴다(45.2.12절 d3).
  - 지형은 정적 caster다. 나누는 view(local, 캐시 켠 CSM — `RendererShadows.cpp` split)에서는 정적 몫이라 캐시 Refresh pass에만 그리고 Reuse면 그리지 않는다. 나누지 않는 view(캐시 끈 CSM)에서는 매 프레임 그린다.
  - 구현: `ShadowViewBatches::terrainLodBlock`이 그 caster의 LOD 블록 번호다(개정 646 전 이름은 `terrainLodView`)(GPU 기록이 블록 시작 = view × `LodCellCount`로 쓴다). 머티리얼 Wait로 뺀 caster는 서명에 넣지 않는다(준비되면 서명이 바뀌어 다시 그린다).
  - 그림자 캐시 서명: 나누는 view마다 지형 caster를 `ShadowStaticCaster{TerrainShadowCasterRowBit | 행, shapeFrame}`으로 그 view 정적 서명 끝에 붙인다(`TerrainShadowCasterRowBit = 0x8000'0000` — 캐시는 서명을 같음으로만 비교하고 행 번호로 장면을 색인하지 않는다, `RendererShadowCache.cpp`). shapeFrame = (행 값 revision << 40) | (heightmap 내용 revision << 8) | 그리는 LOD다. 행 값 revision은 테이블이 추가·갱신마다 올린다(제거·재추가에도 0으로 돌아가지 않는다 — 테이블 전체 counter).
  - 이 서명은 Rocks 결정이다. UE `LandscapeRender.cpp:1078–1091`·`ShouldInvalidateShadows`(`:4566–4610`)는 VSM 전용이고 `MipToMipMaxDeltas` 높이 오차가 문턱을 넘을 때 무효화한다. Rocks에는 VSM이 없고 캐시 그림자(43.5c절)는 UE 일반 캐시 그림자 맵처럼 같은 서명이면 재사용한다. 그리는 LOD(floor)가 바뀌면 다시 그리고 같은 LOD 안의 morph 변화는 다시 그리지 않는다(UE 일반 캐시 그림자는 지형 LOD로 무효화하지 않는다).
  - heightmap이 Ready가 아닌 채(fallback)로 정적 몫을 그린 캐시는 TNR1b3b가 다음 프레임에 다시 그리게 표시한다(fallback 높이가 굳지 않게).
- **capture view.** 반사·sky capture view에서 지형 그리기를 건너뛰면(머티리얼 Wait, heightmap Pending, 상한 초과) 메시와 같은 마커(`captureDrawsPending`)를 세워 그 capture를 다시 찍는다(지형 없는 cube가 굳지 않게).
  - 구현(TNR1b3a): CPU 몫은 `RenderViewResult::terrainWaiting`(머티리얼 Wait로 뺀 행 수)이다. 마커를 세우는 일은 TNR1b3b 기록이다(heightmap Pending·`overLimit`과 함께).
- **`TerrainFrame`(Renderer — `Renderer::Terrain()`).** 모든 view·그림자 목록 뒤에 만든다. 행마다 레코드 시작(그리지 않는 행은 `NoTerrainRecord`), `data`(float4 — LOD 영역 + 레코드), view마다 블록 시작을 갖는다. 레코드는 `PackTerrainRecord(desc, group, gpuRow, out)`다(heightmap 크기는 desc 값).
  - 원소 수가 장치 typed buffer 상한(`texelBufferElements` — `RendererLaneScenes`가 장치 caps로 새 setter `SetMaxTypedBufferElements`에 넘긴다)을 넘으면 그 프레임 지형을 그리지 않는다(Error 한 번 — 결정 R18).
  - 구현 정정(TNR1b3a): setter 이름은 `Renderer::SetMaxTerrainDataElements`다(지형 자료 버퍼 몫임을 이름에 둔다 — 시작 값은 `DefaultMaxInstanceIndices`). 넘으면 `TerrainFrame::overLimit`을 세우고 `data`와 레코드를 비운다(view·그림자 목록은 남는다 — TNR1b3b 기록이 `overLimit`이면 지형 그리기를 건너뛰고 capture view는 다시 찍는다). Error는 넘는 동안 한 번이다.
- **셰이더(TNR1b3a에서 고친다).** `TerrainVertexFetch.rsh`의 LOD 읽기를 `terrainData`(블록 시작 = `MeshDraw.instanceListOffset`)로, `TerrainVertexInput.rsh`의 instance 읽기를 레코드 GPU 행으로 바꾼다.
  - 위치 전용 pass(`PositionOnlyDepth.rsf`·`ShadowDepthPositionOnly.rsf`·`WireframePass.rsf`)는 instance를 `GpuSceneInstanceIndex(instanceId)`로 직접 구한다. 정점 입력 계약에 `GetVertexInputInstanceIndex(instanceId)`를 더해 그 pass들이 부르게 한다: 메시 정점 입력 넷(`StaticMeshVertexFetch.rsh`)은 `GpuSceneInstanceIndex(instanceId)`, 지형은 레코드 GPU 행이다. 머티리얼 정점 입력의 중간값(`VertexInputGetIntermediates`)도 이 함수를 쓴다(velocity pass는 지형을 받지 않지만 같은 계약을 부른다). `RendererShaderParameters.h`에서 `terrainLods`·`terrainLodBase`를 지우고 `instanceListOffset` 주석에 지형 뜻을 적는다.
- **GPU(TNR1b3b).**
  - 올리기: `terrainData`를 프레임마다 그래프 버퍼로 올린다(skin 자료와 같은 길 — 비면 0 원소 하나). 메시 pass마다 `TerrainDataSlot` SRV 접근을 선언한다(skin 자료를 선언하는 곳 모두).
  - 공유 기하: (subsection 칸 수, subsection 수)마다 정점 버퍼 하나와 LOD index를 이은 index 버퍼 하나를 `RendererGpu`가 첫 사용 때 만든다(`BuildTerrainSharedGeometry` — LOD마다 시작·수, index 형식은 45.2.3). 장치 수명이고 `Close`가 놓는다.
  - 바깥 자원 판정: `IsMeshPassExternalResource` = `IsMaterialResource` ∨ 이름 `TerrainHeightmap`·`TerrainHeightmapSampler`. `OpenMaterialPass`와 엔진 pass `OpenPass` 둘 다 쓴다. 자리는 pass 셰이더마다 단계별로 찾는다(`TerrainBindingSlots` — 없으면 none).
  - 묶기: `DrawBatch`에 heightmap 그래프 텍스처와 자리를 더한다. `ExecuteMeshPass`가 머티리얼 다음에 단계마다 텍스처·샘플러를 묶는다(정점 point·clamp, 픽셀 bilinear·clamp). heightmap은 그래프로 import하고(`ImportTextureOnce`) pass 접근에 SRV를 선언한다. Pending·Failed면 검정 2D fallback을 묶고 행마다 상태가 바뀔 때 Warning 한 번이다(45.2.3).
  - 셰이더: 엔진 위치 전용 `Terrain` 셋(depth·그림자·Wireframe — skinned와 같은 `PassShaders` 묶음, 없으면 Error 한 번·지형 위치 전용 그리기 없음). 머티리얼은 `MaterialGpu::terrain`이다(묶음이 `Terrain` pass를 모두 가질 때만 — skinned와 같다. 없으면 엔진 기본 + Warning 한 번, 45.2.6). 정점 배치는 location 0 `UByte4` stride 4 하나다.
  - 기록: `recordTerrainDraws(pass, items, block 시작, accesses, …)`가 `DrawBatch`를 만든다. 붙이는 자리: depth P1(위치·머티리얼 — indirect 변환 뒤), base Forward+·GBuffer(indirect 변환 뒤 — Deferred view에서 GBuffer가 거부하는 머티리얼은 메시처럼 depth에서도 뺀다), 그림자(나누는 view는 캐시 Refresh, 나누지 않는 view는 매 프레임), Wireframe. `vertexInputRecord` = 레코드 시작, `instanceListOffset` = 블록 시작, index 범위 = 그 LOD 범위, `texCoordCount` = 0, 스텐실 기준 값·contact shadow flag = desc 마커다.
- **시험(TNR1b3a).** 설정 기본·범위·packet 전달, heightmap 크기·revision 채우기(등록부에 없는 heightmap 거부, 사각형 갱신 → 갱신 재전송), `ViewDesc::forcedLod` 채우기·검사, 가시성(frustum·거리·mainPass 끔·GPU 행 없음), LOD 블록(view마다·강제 우선순위·async 켬·끔 같은 결과·그리는 LOD 자르기), 머티리얼 고르기(own·null·대기·기본 없음·hole·Volume·투명 거부·로그 한 번), pass 판정, 그림자 caster(allow_shadows·castShadow·겹침·cascade view 블록·local view 0·VoxelSun 없음), 캐시 서명(LOD·값·heightmap revision 바뀜), 버퍼 배치(LOD 영역·남는 칸 −1·블록 시작·레코드 시작·GPU 행 bit·typed 상한), 셰이더 컴파일(형식 넷).
- **시험(TNR1b3b).** 셰이더 열기·바깥 자원 판정(지형 이름이 지도에 없음), 공유 기하 캐시(같은 키 재사용·LOD 범위), 그리기 기록(pass마다 지형 그리기 수·record·블록 시작·LOD index 범위·직접 그리기), heightmap fallback·캐시 다시 그림, capture 다시 찍기. 화면은 TNR1b4다.

#### 45.2.10 TNR1b3b 세부 — 나눔과 slot 상한(2026-12-19, 개정 491)

45.2.9의 GPU 몫을 셋으로 나눈다. 앞 둘은 장치 없는 시험(RecordingDevice·순수 판정)으로 닫고, 그리기 기록은 TNR1b4 화면과 같은 Sandbox 장면으로 닫는다(그리기 기록은 실제 장치 그래프에서만 볼 수 있다 — skinned RS12a와 같은 길).

- **slot 정정.** 45.2.9 "장면 자원 하나"의 `TerrainDataSlot = 7`을 고친다. 렌더 HV6b(이질 볼륨 그림자 AVSM — 렌더 로컬, 아직 push 전)가 메시 pass slot 7(`HeterogeneousVolumeShadowAvsmSlot`)을 쓴다. 지형은 slot 8이다(`TerrainDataSlot = 8`). `terrainData` 하나에 LOD 블록과 레코드를 함께 담는 결정은 그대로다(slot 수를 아끼는 몫이 아니라도 레코드와 블록을 한 버퍼에서 읽는 편이 접근 선언·묶기가 하나다).
- **TNR1b3b0 — 이름 붙은 slot 상한 16(Graphics 기반 보강).**
  - `graphics::MaxPipelineNamedSlots`(`ShaderCode.h`)와 `graphics::MaxDrawBufferViews`(`DeviceTypes.h` — static_assert로 같다)를 8에서 16으로 올린다(개정 815에서 24). 읽기 이름(`PipelineBindingNames::bufferViews`)과 쓰기 이름(`writableBuffers`·`writableTextures`)이 같은 상수를 쓴다.
  - 하드웨어 위치는 그대로 셰이더 layout이 정한다. 그래서 장치 상한과는 관계가 없다(실제로 쓰는 수만 장치 상한에 닿는다). 백엔드마다 확인한 것:
    - D3D11: SRV·UAV를 셰이더 위치마다 하나씩 묶는다(`CSSetUnorderedAccessViews(location, 1, …)`). 풀 때는 `MaxBoundUnorderedViews`를 쓴다. 상한 16은 장치 UAV 8(feature level 11_0)과 무관하다.
    - D3D12: `srvBindings`·`uavBindings`·`sources`가 셰이더 사용 수만큼 descriptor를 채운다(배열 크기만 커진다).
    - Vulkan·GL ES·Metal: slot은 기록 배열 번호이고 binding·texture unit·buffer index는 셰이더 layout 위치다(GL ES typed buffer의 텍스처 unit은 셰이더가 실제로 읽는 수만 쓴다).
  - 고치는 곳: 두 상수와 주석, 상한 8을 전제한 문구(RenderBase 4장 그리기 묶기 문단, 렌더러 38.5a절 slot 문단, 이 장 45.2.9). `DrawBufferSlots::usedMask`·`writeTextures`는 uint32 bit라 16까지 된다. `PipelineSlots` 묶음 상한(`ShaderBindings.h` — 2 × (텍스처 + 샘플러 + 2 × 버퍼 view))은 식이 상수를 따른다.
  - `ShaderBindings.h`의 `MaxPipelineSlotBindings` 주석(구조화 view 4 + 쓰기 4 — 이미 틀린 값)도 고친다.
  - 시험: Graphics `BufferViewTests`(slot 15까지 받고 16은 거부), `ShaderBindingsTests`(이름 테이블 slot 15·14의 이름이 layout 위치로 풀림), RenderBase `ShaderResourceMap`(slot 15 이름), `PipelineCache`(`bufferViews[15]`만 다른 두 요청은 다른 파이프라인). 장치 경로는 Sandbox 기존 self-test가 그대로 지나야 한다(형식 넷 — Metal은 빌드하지 못해 확인하지 않는다).
- **TNR1b3b1 — 자원 열기.**
  - 장면 자원: `TerrainDataSlot = 8`, `MeshPassBindingNames`에 `sceneResources_terrainData`를 더한다. `AddScenePasses`가 skin 자료 다음에 `Renderer::Terrain().data`를 그래프 버퍼(`TerrainData`, RGBA32Float typed view)로 올린다. 비었거나 `overLimit`이면 0 float4 하나다(skin 자료와 같다). `parameters->sceneResources.terrainData`에 둔다. skin 자료를 SRV로 선언하는 접근 모두에 같이 선언한다: `RendererGpu.cpp`의 그림자 캐시 정적·그림자 atlas·VoxelConeTracing 재질 voxel화·depth·base·Wireframe·velocity·물·투명·굴절(capture view는 depth·base와 같은 자리), 볼륨 구름 둘(`RendererVolumetricCloud.cpp`)·볼륨 안개 voxel화(`RendererVolumetricFogVoxelize.cpp`). 지형을 그리는 곳은 depth·base·그림자·Wireframe뿐이고 나머지는 선언만 한다(같은 장면 자원 묶음을 쓰는 pass가 빠짐없이 같은 목록을 두게 — 지도는 셰이더가 읽는 이름만 묶으므로 선언만으로는 비용이 없다). Vulkan 프레임 descriptor pool은 set마다 texel buffer 2개를 평균으로 잡고 모자라면 두 배 크기의 다음 pool로 넘어간다(`VulkanBindings.cpp` `AllocateFrameSet`). 지형 set(instance 자료·지형 자료)은 skinned(instance·skin·morph)보다 많지 않다.
  - 공유 기하 GPU 캐시: `TerrainGeometryCache::Find(device, handles, subsectionSizeQuads, numSubsections, retired) → Result<const TerrainGeometryGpu*>`(`RendererGpu`의 `terrainGeometry_` — 리뷰 정정: 감싸는 `TerrainGeometryFor`는 두지 않는다). 항목은 (칸 수, subsection 수) 키, 정점 버퍼·index 버퍼 렌더 handle, index 형식, LOD 범위(`TerrainSharedGeometry::lods`)다. 첫 요청 때 `BuildTerrainSharedGeometry`로 만들어 `device.CreateBuffer`(Vertex·Index)와 `handles.Reserve`·`BindBuffer`로 올린다(기본 정점 stream `DefaultStream`과 같은 길). 실패한 키는 실패로 남기고 Error 한 번이다(다시 만들지 않는다 — 크기는 UE 크기 여섯·subsection 둘이라 자료가 작고, 장치 버퍼 실패가 반복되면 매 프레임 Error·재시도가 되므로 장치를 다시 열 때(`Close`가 캐시를 비운다)까지 그 크기 지형을 그리지 않는다). 크기 값 오류(`BuildTerrainSharedGeometry`의 `InvalidArgument`)는 항목을 남기지 않는다(장치·handle이 낸 `InvalidArgument`는 실패 항목이다 — 리뷰 정정). 만들다 만 handle(정점 버퍼 뒤 index 버퍼 실패)은 회수 목록으로 넘긴다(`Find`가 회수 목록을 받는다 — `DefaultStream`과 같다). 장치 수명이고 `Close`가 handle을 회수 목록에 넘긴다. 독립 클래스 `TerrainGeometryCache`(Renderer 공개 — RecordingDevice로 시험)이고 `RendererGpu`가 하나를 갖는다.
  - 바깥 자원 판정: 머티리얼 pass는 `IsMeshPassExternalResource(resource)` = `IsMaterialResource` ∨ `IsTerrainHeightmapResource`(이름 `TerrainHeightmap`·`TerrainHeightmapSampler` — RendererMaterialDraw)로 지도를 만든다(`OpenMaterialPass`). 엔진 `OpenPass`는 `IsTerrainHeightmapResource`만 쓴다(지금은 판정이 없다 — 지형 위치 전용 셰이더가 heightmap을 읽으므로 더한다. 머티리얼 이름까지 바깥으로 보면 엔진 셰이더가 실수로 머티리얼 자원을 읽을 때 지도 오류 대신 묶이지 않은 채 지나간다).
  - 묶기 자리: `TerrainBindingSlots{texture[2], sampler[2]}`(단계 정점·픽셀, 없으면 `NoMaterialBindingSlot`)를 `PassShaders`와 `MaterialPassShaders`에 둔다. `graphics::FindTextureSlot`·`FindSamplerSlot`으로 찾는다.
  - 엔진 셰이더: 지형 위치 전용 셋(depth·그림자·Wireframe)을 `OpenEngineShaders`에서 `TerrainVertexInputName`으로 연다(`depthTerrainShaders_`·`shadowTerrainShaders_`·`wireframeTerrainShaders_`, 열림 표시 `terrainPositionOpen_`·`wireframeTerrainOpen_`). 엔진 집합에 없으면(옛 쿠킹) 그리기 때 Error 한 번이다(skinned와 같다).
  - 머티리얼: `MaterialGpu::terrain`(`UniquePtr<MaterialGpu>`)과 `terrainFallbackReported`다. 묶음이 `Terrain` pass를 모두 가질 때만 연다(`MaterialBundlePasses(…, TerrainVertexInputName.hash, …)` — skinned와 같은 규칙). 없으면 그리기 때 엔진 기본 머티리얼로 대체하고 Warning 한 번이다(45.2.6).
  - 정점 배치: `BuildTerrainVertexLayout(MaterialVertexLayout&)`(`TerrainSharedGeometry.h`) — location 0(위치), `UByte4`(셰이더 `uint4`), stride 4(`TerrainVertexStride`), stream 하나다. 위치 전용 파이프라인은 `VertexInputPositionPipelineFor`를 그대로 쓴다(배치·셰이더를 받는 같은 모양 — 실패 로그의 정점 입력 이름만 인자로 받는다).
  - 시험: 판정(`TerrainHeightmap`·`TerrainHeightmapSampler`는 둘 다 바깥, 머티리얼 이름은 머티리얼 판정만 바깥, 장면 자원 이름은 지도), `FindTerrainBindingSlots`(단계마다 자리·없으면 마커), 정점 배치 값, 공유 기하 캐시(RecordingDevice — 같은 키 재사용·다른 키 새로 만듦·LOD 범위·16·32 bit index·크기 오류는 항목 없음·만들기 실패 한 번·`Release` 회수), `MeshPassBindingNames` slot 8 이름. 셰이더 열기는 Sandbox(엔진·Project 집합이 있는 장치 경로)에서 TNR1b3b2와 같이 본다.
- **TNR1b3b2 — 그리기 기록.**
  - `DrawBatch`에 heightmap 그래프 텍스처와 `TerrainBindingSlots`를 더한다. `ExecuteMeshPass`가 머티리얼 다음에 단계마다 텍스처·샘플러를 묶는다(정점 point·clamp, 픽셀 bilinear·clamp — UE `LandscapeRender.cpp:2350–2352`). 샘플러 값은 기록이 끝날 때까지 장치에 남고 자기 샘플러 자리는 묶인 값이 텍스처 desc 샘플러보다 앞이므로(D3D11·Vulkan·GL ES 같은 구조), 지형 그리기 뒤 그 샘플러 자리를 `SetSampler(…, nullptr)`로 푼다(다음 머티리얼 그리기의 같은 자리 자기 샘플러가 지형 point·clamp를 쓰지 않게).
  - heightmap은 `ImportTextureOnce`로 그래프에 들이고 pass 접근에 SRV로 선언한다. 텍스처 상태가 Pending·Failed면 검정 fallback을 묶는다: 프레임마다 한 번 그래프 1×1 RGBA8 텍스처를 만들어 0으로 올린다(`CreateVolumetricCloudShadowBlackTexture`와 같은 길 — 그래프 텍스처는 써야 읽을 수 있다). 행마다 상태가 바뀔 때 Warning 한 번이다. 결과는 UE `GBlackTexture`와 같다(높이 (0 − 32768)/128 = −256 cm, 법선 (−1, −1, 0) 정규화 — 평면). Pending 동안 이 평면이 P1 depth와 HZB에 들어가 한 프레임 잘못 가릴 수 있다(UE와 같다).
  - `recordTerrainDraws(pass, items, blockStart, accesses, …)`가 지형 그리기 항목(`TerrainDrawItem`)에서 `DrawBatch`를 만든다: 공유 기하(행의 subsection 칸 수·수 — 정점·index 버퍼는 `ImportBufferOnce`로 들이고 `VertexOrIndex`로 선언한다), index 범위 = 그 LOD 범위(arena `RenderMeshSection` 하나 — firstIndex·indexCount, skinned 그리기와 같다), `vertexInputRecord` = 레코드 시작, `instanceOffset`(MeshDraw `instanceListOffset`) = 블록 시작, instance 1, `texCoordCount` = 0, 스텐실 기준 값·contact shadow flag = desc 마커다. 머티리얼 pass는 `MaterialGpu::terrain`의 셰이더, 위치 전용은 엔진 지형 셋이다.
  - 붙이는 자리: depth P1(위치·머티리얼 — indirect 변환 뒤에 직접 그리기로 덧붙인다), base Forward+·GBuffer(indirect 변환 뒤 — Deferred view에서 GBuffer가 거부하는 머티리얼은 메시처럼 depth에서도 뺀다), 그림자(블록 시작 = `terrainLodView` × `LodCellCount`), Wireframe. 그림자 view는 메시 정적 몫과 같이 그 view의 이번 프레임 캐시 모드를 따른다(나누기 여부가 아니다 — `RendererGpu.cpp`의 `cacheMode`): Refresh면 캐시 정적 pass, Reuse면 그리지 않음, Uncached(나누지 않는 view, 나누는 view라도 예산 초과·투영 비호환 첫 프레임·종류 꺼짐)면 atlas pass다.
  - `TerrainFrame::overLimit`이거나 레코드가 없는 행은 그리지 않는다.
  - 캐시 완전성: `ShadowCacheEntry::complete`(새 칸)를 둔다. Refresh 정적 pass가 서명에 든 지형 caster를 하나라도 제대로 그리지 못하면(heightmap Pending fallback, `overLimit`·레코드 없음, 공유 기하 실패, 지형 셰이더 없음, 기록 실패) `ExportShadowCacheEntry`가 값을 쓴 **뒤** `complete = false`로 둔다. 캐시 계획은 `complete`가 거짓인 항목을 재사용하지 않는다(서명이 같아도 Refresh — 상한이 풀리거나 텍스처가 준비되면 지형이 들어간다). heightmap Failed(영구)는 fallback이 매 프레임 같으므로 완전으로 본다(매 프레임 Refresh하지 않는다). 메시 Pending도 같은 구멍이 있지만 이 단계는 지형만 표시한다(메시는 렌더 세션에 알린다).
  - capture view는 머티리얼 Wait(`terrainWaiting`)·heightmap Pending·`overLimit`이면 `captureDrawsPending`을 세운다.
  - 진단: `RendererGpu::LastFrameTerrainDraws()`가 마지막 프레임에 기록한 지형 그리기 목록(`TerrainDrawRecord{pass, row, record, blockStart, firstIndex, indexCount, fallbackHeightmap}` — pass는 depth·base·그림자 atlas·그림자 캐시 정적·Wireframe)을 준다(`LastFrameShadowCacheModes()`와 같은 진단 접근자).
  - 시험: Sandbox 지형 장면(TNR1b4와 같은 장면)에서 진단 목록으로 pass마다 지형 그리기 수·record·블록 시작·LOD index 범위를 본다. heightmap Pending은 시험이 heightmap handle을 예약만 하고 N 프레임 뒤에 잇는 gate로 만든다(시간에 기대지 않는다): Pending 프레임은 fallback 표시와 캐시 다음 프레임 Refresh(`LastFrameShadowCacheModes()`), capture 다시 찍기, 잇은 뒤 프레임은 fallback 없음·Reuse다. 나누는 view의 Uncached 프레임(예산 0)에 지형이 atlas pass에 들어가는지, 지형 다음 머티리얼 그리기의 샘플러(지형 뒤 정적 머티리얼 메시가 같은 화면 해시)를 본다. `overLimit`(`SetMaxTerrainDataElements`를 작게) 뒤 상한을 풀면 캐시가 회복되는지 본다. 형식 넷의 이미지 해시는 TNR1b4다.
  - **구현 세부(2026-12-20, 개정 600 — 위 줄을 고치거나 채운다).**
    - 파일: `DrawBatch`와 상태 도우미(`WithReceiveDecalStencil`·`ShadowDepthState`·`RasterFor`)를 `RendererGpu.cpp` 익명 namespace에서 비공개 헤더 `RendererMeshDraw.h`로 옮긴다(지형 기록 파일이 같은 그리기 묶음을 만든다 — 큰 소스 나누기). 지형 그리기 기록·묶기는 새 파일 `RendererTerrainGpu.cpp`다. `DrawBatch`에 `terrainSlots`(`const TerrainBindingSlots*`, 없으면 null)와 `terrainHeightmap`(그래프 텍스처)을 더한다.
    - 머티리얼 묶기 공유: 메시 머티리얼 그리기의 머티리얼 묶기 몫(텍스처·샘플러·상수·파이프라인 상태)을 `RendererGpu::BuildMaterialDraw` 멤버로 꺼내 메시와 지형이 같이 쓴다(같은 규칙을 두 벌 두지 않는다).
    - 묶기 풀기: 지형 그리기 뒤 단계마다 `ClearTexture`와 `SetSampler(…, nullptr)`를 둘 다 한다(샘플러만 풀면 다음 그리기가 같은 자리 텍스처를 다시 묶지 않을 때 지형 heightmap이 남는다).
    - 진단 기록: `TerrainDrawRecord{pass, shadowCache, row, record, blockStart, firstIndex, indexCount, fallbackHeightmap}`(공개 `TerrainDrawRecord.h`)이고 pass는 따로 enum을 두지 않고 `MeshPass`(depth·base·그림자·Wireframe)와 `shadowCache`(그림자 캐시 정적 pass면 참)로 나타낸다.
    - pass 묶음: `TerrainPassGroup{Depth, Base, Shadow, Wireframe, LightmapDensity}`(마지막은 개정 813 — Ignis 14.19.3절)과 `TerrainDrawRequest`(묶음·항목·블록 시작·sample 수·GBuffer 여부·P1 여부·그림자 캐시 여부), 결과 `TerrainDrawOutcome{incomplete, pending}`이다. `incomplete`는 캐시 완전성, `pending`은 capture 다시 찍기에 쓴다.
    - 캐시 완전성: `ShadowCacheQuery::entryComplete`(새 칸)를 둔다. `PrepareShadowCache`가 항목의 `complete`를 넘기고 `ChooseShadowCacheMode`는 `entryComplete`가 거짓이면 Reuse 대신 Refresh다. 새 Refresh 항목의 `complete`는 `ExportShadowCacheEntry(…, view, complete)`가 정한다(인자를 더한다).
    - GBuffer 판정: `ViewNeedsGBufferD`·`ViewShadingModelMask`가 지형 base 항목도 본다(인자 `Span<const TerrainDrawItem>` 더함 — 지형만 Subsurface 등을 쓰면 GBuffer D를 빠뜨리지 않게).
    - 머티리얼 대체: 지형 머티리얼이 `Terrain` pass를 갖지 않으면 엔진 기본 머티리얼(`M_DefaultSurface` — 모든 정점 입력으로 쿠킹된다)로 그리고 Warning 한 번이다. 엔진 기본 머티리얼도 `Terrain` pass가 없으면(옛 쿠킹) Error 한 번·그리지 않는다.
    - heightmap 상태 보고: 행마다 마지막 상태를 `SceneBuffers::terrainHeightmapReports`(장면 자원 수명 — 행 번호 재사용은 상태가 바뀐 것으로 본다)에 두고 Ready가 아닌 상태로 바뀔 때 Warning 한 번이다.
    - 기록 실패: 공유 기하·파이프라인·MSAA 불일치 등 기록 실패는 행·단계(`TerrainRecordStep`)마다 이어지는 동안 Error 한 번이고, 그 단계가 실패하지 않은 프레임이 있으면 다시 낸다(`TerrainRecordFailure` — 다른 행·pass의 성공으로는 풀리지 않는다). 위치 전용 셰이더가 없다는 Error는 depth·그림자와 Wireframe을 따로 한 번씩 낸다.
    - system texture 선언: 지형을 기록한 pass는 메시 기록이 없어도 머티리얼 system texture(Perlin 둘) 읽기를 선언한다(메시 Wireframe 셰이더가 없는 Wireframe view).
    - Sandbox 장면: 지형 머티리얼 없이 엔진 기본 머티리얼로 그린다(쿠킹된 TestContent를 다시 만들지 않는다). heightmap은 절차 BGRA8(mip 포함)을 `handles.Reserve`·`BindTexture`로 올린다.
    - 시험 정정: Sandbox 장면 TR(`MaterialSceneTerrain.h` — 2×2 component, subsection 7칸 둘, view 셋 Forward+·Deferred·Wireframe, 그림자 directional, 캐시 켬·끔 run)이 프레임 여섯으로 본다: 상한 초과 둘(그리기 없음·캐시 Refresh), 상한 풀고 heightmap Pending 둘(fallback·Refresh·캐시 정적 pass에 지형), heightmap 이음(fallback 없음), 변경 없음(Reuse·그림자 지형 그리기 없음). 그리기 값은 행·record·LOD index 범위·블록 시작(view 번호 × LOD 칸 수)이고 진단 기록에 `lod`를 더한다. 두 run 화면이 같고(heightmap 이은 뒤) 지형 픽셀 하한이 있다. 샘플러 풀기는 화면 해시 대신 RecordingDevice 단위 시험(`Renderer_TerrainHeightmapUnbindClearsSlots` — 텍스처 자리 비움·샘플러 지움·마커 자리 건드리지 않음)으로 본다(화면 비교는 지형 그림자·조명이 메시 픽셀을 바꿔 원인을 가르지 못한다). capture 다시 찍기는 메시와 같은 `captureDrawsPending` 길이라 Sandbox에서 따로 보지 않는다.
    - 남은 몫: UE `ALandscapeProxy::bHoldout`(46장 holdout)에 대응하는 `TerrainRenderDesc` 칸이 없다 — 지형 그리기의 `alphaHoldout`은 거짓이다(TNR1d에 더한다).

#### 45.2.11 TNR1c0 세부 — 머티리얼 바뀜 나누기(2026-12-22, 개정 640)

지형 component마다 런타임 머티리얼 instance를 두면(지형 14.4) 값 갱신이 잦고 머티리얼이 수천 개다. 값 하나가 바뀔 때 드는 일을 그 머티리얼 몫으로 줄인다. 지형만의 길이 아니라 모든 머티리얼에 적용한다.

- **번호 셋(`RenderMaterial`).**
  - `revision`: 무엇이든 바뀌면 오른다. GPU 상수와 텍스처 묶기의 기준이다. 텍스처 목록이 같아도 파라미터가 가리키는 번호가 바뀌면 오른다(slot마다 고른 번호 `textureReferences`를 비교한다).
  - `structureRevision`: artifact·판정·렌더 상태가 바뀔 때만 오른다. 셰이더를 다시 여는 기준이다. 판정 문맥을 다시 걸면 판정이 같아도 오른다(셰이더 집합이 바뀌었을 수 있다).
  - `shadowRevision`: 그림자 깊이가 달라질 수 있는 변화의 번호다. 구조가 바뀌거나 `ShadowDepthMaterialNeeded`인 머티리얼(마스크·WPO 등)의 값이 바뀌면 테이블 전체 counter에서 새 번호를 받는다. 그래서 다른 머티리얼로 바꿔 골라도 번호가 겹치지 않는다.
- **장면이 보는 목록.** `Changed()`에는 장면이 할 일이 있는 머티리얼만 있다. `ChangeOf(id)`가 `Structure`면 쓰는 행의 그리기 항목을 다시 만들고, `ShadowValues`면 행의 `RenderScene::MaterialRevision`만 올린다. 행마다 바뀐 목록을 도는 대신 번호로 바로 찾는다. `RebuildRowsUsing`은 `ApplyMaterialChanges`로 바꾸었다.
- **그림자 캐시.** 렌더러 전역 머티리얼 revision을 없앴다. `ShadowStaticCaster`가 caster마다 `materialRevision`을 갖는다(메시는 행의 `MaterialRevision`, 지형은 그리는 머티리얼의 `shadowRevision`. 머티리얼 셰이더로 그리는 지형은 엔진 기본으로 바뀔 수 있어 엔진 기본 번호와 견줘 큰 쪽). 목록은 지금처럼 정확히 비교한다. 그 머티리얼로 그린 caster가 든 항목만 다시 그린다. 버퍼가 아직 올라오지 않았거나 자리를 잡지 못해 뺀 메시가 있으면 항목을 불완전으로 두어 다음 프레임에 다시 굽는다(지형과 같은 규칙). 전에는 전역 번호가 자주 올라 이 빠짐이 가려졌다. 셰이더 없음·Failed처럼 되풀이해도 같은 것은 넣지 않는다.
- **GPU 자원.** `RendererGpu`는 머티리얼을 slot 번호로 찾는다. 구조가 같고 준비가 끝난 머티리얼은 상수 버퍼와 텍스처·SVT 묶기만 바꾼다. 옛 상수 버퍼는 `RetiringMaterial`에 두었다가 프레임이 넘어간 뒤 놓는다(장면 여럿이 한 그래프를 쓸 때 앞 장면이 가리킨다). 준비에 실패한 머티리얼은 다음 revision에서 처음부터 다시 만든다. "revision마다 한 번"이던 진단은 머티리얼을 새로 만들 때마다 한 번이다. 그리기 기록 실패(텍스처 가져오기 등)만 값이 바뀔 때도 다시 알린다. 놓을 목록의 자리를 잡지 못하면 revision을 적지 않고 다음 프레임에 다시 한다.
- **검증.** 쿠킹 데이터 전체 검증은 추가 뒤 한 번이다. 값 갱신은 파라미터 순서만 다시 본다. 파라미터 수가 다른 갱신은 `InvalidArgument`다.
- **값의 주인(개정 641).** `RenderMaterialTable`이 파라미터 테이블의 사본을 갖는다. 추가와 갱신에 넘긴 값은 적용이 끝나면 놓아도 된다. 전에는 빌린 채라, 갱신 도중 할당에 실패하면 행이 옛 테이블을 계속 가리키고 보낸 쪽은 받아들여진 줄 알고 그것을 놓았다. 판정 문맥을 다시 걸 때 그 메모리를 읽는다. 순서와 키가 같은 갱신은 수만 제자리에 옮겨 할당하지 않는다. artifact와 셰이더 형식은 부모 에셋이 살아 있는 동안 그대로 빌린다.
- **weightmap 내용(지형 14.4의 `weightmapRevision` 대신).** 칸을 더하지 않는다. 지형 값 교체는 행 revision을 올려 그림자 서명을 바꾼다(가상 텍스처의 편집만 실은 교체는 올리지 않는다 — VirtualTexture 8.3절). 그래서 WorldIntegration이 weightmap을 고칠 때, 고른 조합이 `ShadowDepthMaterialNeeded`인 component만 값을 다시 보내면 된다(TN5e2). 불투명 조합은 보내지 않아 그림자 캐시가 남는다.

### 45.2.12 TNR1d 세부 — 가림·투명·물·볼륨·voxel(2026-12-22, 개정 642, 리뷰 반영 643)

지형만의 그리기 길을 새로 만들지 않는다. 메시가 쓰는 목록·간추리기·pass에 지형 항목을 넣는다. 세 단계로 나눈다: d1(HZB 가림·holdout), d2(투명·굴절·물·Volume 영역), d3(VoxelConeTracing·VoxelSun 그림자).

**공통(d2의 첫 항목): `InstanceBatch`의 지형 변형.** d1에는 필요 없다.

- `InstanceBatch`에 `terrainRow`(기본 `NoTerrainRow`), `terrainLod`, `terrainLodBlock`(LOD 블록 번호)을 더한다. `terrainRow`가 있으면 `mesh`·`section`·`skinRow`를 읽지 않는다. 셰이더는 `instanceOffset`부터 LOD 칸을 읽으므로 지형 그리기의 `instanceOffset`은 `offset`이 아니라 `terrainLodBlock`에서 나온다. Volume 묶음만 예외로 `offset`이 실제 목록 자리다(값은 GPU Scene 행).
- `RendererGpu::recordMaterialDraws`는 지형 묶음을 `RecordTerrainDraw`로 넘기고, 결과를 메시 그리기와 같은 배열에 순서대로 넣는다. `TerrainDrawOutcome`(기다림·불완전)은 부른 쪽에 돌려준다. capture view는 투명·물·굴절에서도 이 값으로 다시 찍기를 표시한다.
- pass마다의 색 대상·블렌드·깊이·표본 수는 함수 하나(`SetMaterialPassState`)로 꺼내 메시와 `TerrainMaterialPipelineFor`가 같이 쓴다(지금은 두 곳에 같은 규칙이 있다). 표본 수 검사에서 빼는 pass도 같다(ShadowMaterial·VoxelMaterial).
- 셰이더 고르기(`MaterialGpu` → `MaterialPassShaders`)도 함수 하나로 꺼낸다.

**d1 — HZB 가림.** UE는 `ULandscapeComponent`마다 가림을 판정한다(proxy가 component마다 하나). Rocks 지형 행은 GPU Scene 바깥 행을 이미 갖고 있고, 그 항목에 local bounds와 현재·이전 변환이 있다. 그래서 27.4절 간추리기의 후보로 그대로 넣는다. 셰이더는 바꾸지 않는다.

- **후보.** view 후보 목록은 `visibleRows` 다음에 `visibleTerrain`을 잇는다. 후보 번호는 `visibleRows 수 + 지형 목록 안 번호`이고 값은 GPU Scene 행이다. 후보 수, 후보 행 배열, 마커 버퍼, 가림을 끈 경로의 "모두 1" 마커가 모두 이 합을 쓴다. 그 view에서 base 항목이 고른 머티리얼이 WPO를 쓰면 늘 보임 비트를 켠다(27.3절과 같은 규칙. 머티리얼은 LOD마다 다를 수 있고 위치 전용 depth 항목에는 머티리얼이 없다).
- **항목.** 지형 그리기 항목(depth·base)마다 `InstanceIndices`에 항목 하나를 붙인다. 값은 GPU Scene 행이고, depth 항목은 `InstanceCandidateDepthGroup`, base 항목은 `InstanceCandidateFinalGroup`이다. velocity 묶음 바로 뒤, 투명 묶음 앞이라 view 범위가 이어진다. `TerrainDrawItem::listEntry`가 그 자리를 갖는다. `NoTerrainListEntry`는 "간추리지 않고 직접 그린다"는 뜻 하나로만 쓴다(그림자·Wireframe). 간추리기는 항목마다 묶음 시작을 읽으므로 지형 항목도 `starts[listEntry − begin] = listEntry`를 채우고 `begin`·`end`에 든다.
- **목록 상한.** `maxInstanceIndices`를 넘으면 그 component의 depth와 base 항목을 함께 `terrainDraws`에서 빼고 메시와 같은 수로 센다(기존 Error). 하나만 빼면 깊이만 있거나 깊이 없이 그려진다.
- **간접 그리기.** `DrawBatch::listEntry`를 더한다. 인자 template의 묶음 시작은 지형이면 `listEntry`이고 메시는 지금처럼 `instanceOffset`이다. 지형의 `instanceOffset`은 LOD 블록 시작이라 목록 자리로 쓸 수 없다. instance 수는 0 또는 1이 된다.
- **P1·P2.** 지형 depth는 P1과 P2에 모두 간접으로 기록한다. 지금은 P1에만 직접 그린다. 1차에서 보인 지형은 P1에서 HZB occluder가 되고, 가려졌다가 2차에서 보인 지형은 P2가 그린다. base는 F를 읽는다.
- **범위 검사.** view 항목 범위의 계약 검사(항목 수 = 묶음 수 합)에 지형 항목을 더한다.
- **진단.** `TerrainDrawRecord`에 `listEntry`와 가림 단계(직접·P1·P2·F)를 더한다. culling 마커 읽기는 기존 `RendererSceneOutput::cullingFlags`를 쓴다. 지형 그리기의 간접 인자 `instanceCount`를 단계별로 되읽는 시험용 출력을 더한다. 지형은 instance 목록을 읽지 않아서, 인자가 틀려도 깊이 판정이 가려 주어 그림에는 나타나지 않는다.

**d1 — holdout.** `TerrainRenderDesc::holdout`(UE `ALandscapeProxy::bHoldout` — `LandscapeProxy.h:819`)을 더한다. `DrawBatch::alphaHoldout`은 d1에서 base, d2에서 투명·물 pass까지 이 값이다(메시와 같은 pass). 지형 공유 속성 `holdout`(기본 거짓)은 이미 component까지 간다. 렌더 값에 싣는 것만 남았다. 켜는 조건(`ViewFlagPrimitiveAlphaHoldout`)은 46.5절 그대로다.

**d2 — 투명·굴절·물.**

- **고르기.** `ChooseMaterial`은 투명·물·Volume 머티리얼을 더는 거부하지 않는다. `TerrainMaterialPick`을 받은 쪽이 traits로 나눈다. 메시의 항목 만들기(`RenderScene`)와 같은 테이블이다.
- **`Terrain` 셰이더가 없는 머티리얼.** 고르기 단계에서 엔진 기본 머티리얼로 바꾼다(UE도 proxy를 만들 때 사용 대상을 보고 기본 머티리얼 전체로 바꾼다). 엔진 기본은 불투명이므로 depth·base 항목이 생긴다. 지금처럼 그리기 단계에서 셰이더만 바꾸면 투명·물 pass에는 엔진 기본의 셰이더가 없어 아무것도 그려지지 않는다. 판정은 머티리얼 문맥의 묶음 상태 hook에 `Terrain` 정점 입력을 더해 읽는다. Warning은 고르기의 "엔진 기본으로 그린다" 하나로 모으고, `TerrainPassesOf`의 대체는 엔진 기본에도 셰이더가 없을 때의 Error만 남긴다.
- **`Terrain` 셰이더만 있는 머티리얼(개정 659).** 지형 조합 머티리얼(지형 14.6절)은 메시 정점 입력을 빼고 쿠킹한다. 그래서 머티리얼 판정은 `StaticMesh`(`meshReady`)와 `Terrain`(`terrainReady`)을 따로 보고, 하나라도 완결이면 그릴 수 있다. 쓰는 쪽이 자기 정점 입력을 확인한다: 지형은 위 규칙이고, 메시 section은 `meshReady`가 거짓이면 엔진 기본으로 바꾸고 이유 `NoMeshShaders`로 Warning을 한 번 낸다. `RendererGpu`는 `meshReady`일 때만 정적 메시 pass를 연다. 엔진 기본 머티리얼은 메시의 대체라 `StaticMesh`가 있어야 한다. 스켈레탈 메시 셰이더만 있는 머티리얼은 지금처럼 불완전이다. `Polyte` 셰이더만 있는 머티리얼(지형 16.5절, 개정 901)도 그릴 수 있다. `RenderInstancePolyteOnly` 행만 그것으로 그리고, 셰이더가 없으면 이유는 `NoPolyteShaders`다.

| 머티리얼 | view 항목 | 그림자 항목 |
|---|---|---|
| 불투명·마스크 | depth, base | 있음 |
| 투명 | Translucent, 굴절이면 Distortion도 | 없음 |
| SingleLayerWater | SingleLayerWater | 있음 |
| Volume 영역 | VolumetricFogVoxelize | 없음 |

- **정렬.** 투명·굴절·물은 `AppendTranslucentBatches`가 메시와 지형을 한 목록에 섞어 정렬한다. 순서는 UE 정렬 키와 같다: `translucencySortPriority` 오름차순 → 거리 내림차순 → 메시 먼저 → 행·항목. 거리는 world bounds 중심까지다. 지형 값은 `TerrainRenderDesc::translucencySortPriority`이고 지형 모듈은 −1을 보낸다(UE `ULandscapeComponent` 생성자, `Landscape.cpp:347`). 우선순위가 첫 키라서 지형은 거리와 무관하게 우선순위 0인 투명 전부보다 먼저 그려진다. UE도 같다. 메시 component에도 이 속성이 있지만(`PrimitiveComponent::TranslucencySortPriority`) 메시 렌더 값(`RenderInstanceDesc`)이 아직 싣지 않아 메시는 0이다. 메시 렌더 값에 실으면 같은 비교 함수에 값만 넣는다.
- **소비하는 pass.** 표준 투명·깊이 없는 투명·holdout 투명·`TranslucentVolume`·`TranslucencyVolumeMark`·Distortion·물(Forward+·GBuffer)은 모두 이 목록을 읽으므로 `recordMaterialDraws`의 지형 갈래 하나로 모두 그린다. 볼륨 방식 셰이더가 없는 Deferred view의 Error도 메시와 같은 조건이다.
- **LOD.** view의 LOD 블록을 그대로 쓴다. 이웃과의 morph도 불투명과 같다.
- **간추리지 않는다.** 투명·물은 메시처럼 후보 그룹 0이다.
- **Volume 영역.** UE는 어떤 정점 팩토리든 primitive의 local bounds 상자를 사각형으로 voxel화한다(`VolumetricFogVoxelization.cpp:656` — 원래 메시를 `GQuadMeshVertexFactory`로 바꾼다). Rocks의 pass도 GPU Scene 행만 읽는다. 그래서 지형 행마다 `volumetricFogVoxelizeBatches`에 묶음 하나(값은 GPU Scene 행)를 붙이면 끝이고 셰이더는 같다.
- **반투명 볼륨 그림자.** `BuildTranslucentShadows`가 `visibleTerrain`도 돈다. 조건은 메시와 같다: component의 `castVolumetricTranslucentShadow`(기본 거짓)와 투명 항목. `TerrainRenderDesc`에 같은 이름의 값을 싣고, `TranslucentShadowSetup`은 instance 행 대신 지형 행을 가질 수 있다(UE `LandscapeRender.cpp:2023`).
- **Wireframe.** 투명·물도 불투명과 같은 규칙으로 그린다(메시 `WireframeItem`). Volume은 그리지 않는다.
- **용어 정정.** "투명 지형은 Error 한 번"(45.2.9절)은 d2부터 없어진다.

**d3 — VoxelConeTracing.** UE에는 대응이 없다(UE는 Lumen heightfield). CRYENGINE SVOTI는 지형을 voxel화한다. 36장의 메시 voxel화와 같은 결과를 heightmap에서 만든다. 세 조각으로 나눈다: d3a(높이 묶음 자료와 component별 내용 번호), d3b(voxel LOD·LOD 블록·점유·바뀜 추적), d3c(불투명도 compute·재질 묶음·VoxelSun).

- **voxel LOD.** clipmap 단계와 LOD 그룹마다 지형 LOD를 하나로 정한다: `clamp(floor(log2(voxel 한 변 / 지형 칸 한 변)), 0, 마지막 LOD)`. 칸 한 변은 그룹 첫 행 변환의 x·y scale 가운데 작은 값이고, 마지막 LOD는 그룹 안 최솟값이다. component 강제 LOD는 보지 않는다. 카메라에 따라 바뀌지 않으므로 brick을 다시 만들 이유가 생기지 않는다.
- **LOD 블록.** voxel 단계마다 LOD 블록 하나를 둔다(VoxelConeTracing을 요청한 view가 있을 때만). 그림자가 블록을 읽으므로 `Renderer::BuildTerrainVoxelLods`가 `BuildViews` 뒤, `BuildShadows` 앞에서 계산해 갖는다. 블록 번호는 view 수 + 단계이고, `ShadowViewBatches::terrainLodView`는 블록 번호(`terrainLodBlock`)로 바꾼다. 한 그룹의 값이 모두 같은 정수라 morph도 이웃 사이 어긋남도 없다. 그룹이 다른 지형 사이는 화면에서도 이어 주지 않는다.
- **블록 상한.** voxel 블록까지 넣으면 버퍼 상한을 넘고 빼면 들어가는 프레임은 처음부터 voxel 블록을 만들지 않는다. 그 프레임의 지형은 voxel에서 빠지고 VoxelSun에도 그리지 않으며, 넘는 동안 Error를 한 번 남긴다. 화면 지형은 그대로 그린다. 상한 안으로 돌아오면 새로 들어온 행과 같이 dirty가 된다.
- **점유.** 지형은 component 상자가 아니라 표면이 지나는 페이지만 점유한다. 상자로 점유하면 가파른 component 하나가 단계 0의 512페이지를 거의 다 차지해 정적 brick 384개를 쓰고, 거친 단계와 메시가 brick을 받지 못한다.
  - `TerrainRenderDesc::heightBlocks`를 더한다. component를 한 변 8칸 묶음으로 나누고 묶음마다 local 최소·최대 높이를 둔다(가장자리 정점 포함, 배치는 `RenderData/TerrainHeightBlocks.h`). `TerrainRenderData::ComputeHeightBlocks`가 `localBox`·`mipToMipMaxDeltas`와 같은 자리에서 mip 사슬로 계산해 `TerrainHeightmapSlot::heightBlocks`에 두고, Tryout 복제에도 싣는다. 편집하면 바뀐 component의 묶음을 모두 다시 계산한다(그 component의 mip 사슬과 LOD 오차를 이미 통째로 다시 만든다). component는 묶음 수가 맞지 않는 자리를 거부한다. `TerrainRenderDesc`에서 비어 있으면 component 상자 전체를 표면으로 본다. 이것이 d3의 선행이다(d3a).
  - 묶음마다 world 상자를 만들고 그 상자가 지나는 페이지를 단계마다 점유로 표시한다(`AppendTerrainVoxelBounds`·`MarkTerrainVoxelPages`). 단계마다 LOD와 넣는 행이 다르므로 clipmap은 메시 상자와 따로 단계별 페이지 표시를 받는다. 창이나 지형 행이 바뀐 단계만 다시 만든다.
  - 거친 LOD의 표면은 자기 묶음의 최소·최대 안에 있지 않다. LOD L의 정점 높이는 LOD 0 texel 2^L개 구간의 평균이고, 정점 자리는 subsection에 맞춰 늘어나 그 구간과 최대 2^L − 1칸 어긋난다. 그래서 한 점의 높이는 그 점에서 2^(L+1) − 1칸 안의 texel만으로 정해진다. 상자의 높이 범위는 그 거리까지의 이웃 묶음을 합친 것이다(LOD 0은 자기 묶음만). 평균과 정수 반올림은 범위를 넘지 않으므로 여유 값이 필요 없고 `mipToMipMaxDeltas`도 쓰지 않는다. LOD ≥ 4는 묶음 2^L ÷ 8개를 한 상자로 합친다.
- **불투명도.** 새 엔진 compute `VoxelizeTerrainOpacityCompute`(`VoxelConeTracing/VoxelizeTerrain.rsf`)가 heightmap을 읽어 칸마다 삼각형 둘을 voxel화한다. 삼각형과 상자의 겹침 판정은 `Voxelize.rsf`의 함수를 공용 파일(`VoxelTriangle.rsh`)로 꺼내 같이 쓴다. 높이 복원 식도 정점 경로와 한 파일(`VertexInput/TerrainHeight.rsh`)이다. 칸의 대각선과 정점 texel은 공유 기하·`ComputeTerrainVertex`와 같다. 셰이더는 heightmap mip 하나를 정수 좌표 `Load`로 읽는다. 정점 단계의 `lodValue − mipBias` point 읽기와 같은 texel이어야 하고, GL ES의 BGRA 채널 순서도 정점 경로와 같은 함수로 푼다. CPU가 페이지 상자를 component local로 되돌려 겹치는 칸 범위만 보낸다(subsection마다 dispatch 하나). 칸 범위가 비면 dispatch가 없다.
  - 이 셰이더가 없는 오래된 쿠킹이면 메시 voxel은 그대로 만들고 지형은 VoxelSun까지 함께 뺀다. 이유는 Error로 한 번 남긴다. 그림자만 남기면 voxel에 없는 지형이 바닥을 어둡게 하기 때문이다. 주 화면에서 숨겼지만 그림자를 드리우는 지형과 물 지형은 다르다: voxel에는 없어도 VoxelSun에 그린다. 화면 그림자와 맞추는 것이고 메시도 같다.
- **구멍·마스크.** 불투명도 compute는 머티리얼을 평가하지 않는다. 마스크 메시와 같이 뚫린 자리도 막힌 voxel이 된다. 동굴 입구 같은 큰 구멍은 간접광이 막히는 제한이 있다.
- **재질.** 겹친 지형 행을 `BuildVoxelMaterialBatches`가 지형 묶음으로 붙이고 `MeshPass::VoxelMaterial`(이미 `Terrain`으로 컴파일된다)이 그린다. LOD 블록은 그 갱신의 단계 것이다. 지금 코드는 메시 번호가 하나도 없으면 재질 pass를 통째로 건너뛰므로(`voxelIndices` 검사), 조건을 "묶음이 있으면"으로 바꾸고 번호가 없으면 한 칸짜리 버퍼를 묶는다.
- **바뀜 추적.** `VoxelConeTracingViewState`에 지형 행 상태(`TerrainVoxelRow`)를 둔다. voxel 결과를 바꾸는 값만 비교한다: 변환, 배치, heightmap 참조와 내용 번호, 단계마다 고른 LOD·머티리얼과 그 구조·값 번호, 넣는 단계인지. 행 revision은 그림자 설정처럼 voxel과 무관한 값에도 오르므로 쓰지 않는다. 달라지면 바뀐 단계에서만 옛 상자와 새 상자를 dirty로 둔다(머티리얼만 바뀌면 그 머티리얼을 쓰는 단계뿐이다). 지형은 늘 정적 층이다.
  - **값만 바뀐 머티리얼.** 젖음처럼 프레임마다 값이 변하는 머티리얼은 지형 페이지 전부를 매 프레임 dirty로 만들어, 가까운 페이지가 예산(기본 8개)을 독차지하고 먼 페이지는 한 번도 만들어지지 않는다. 그래서 값 번호만 다른 단계는 따로 적는다(`TerrainVoxelChange::staleLevels` — 표면은 그대로라 그림자를 다시 그리지 않는다). 페이지는 똑같이 dirty로 둔다: 갱신 순서(36.7.3절 VC8c)가 아직 만들지 않은 페이지에 예산의 절반을 먼저 주고 나머지는 기다린 시간 순이라, 먼 페이지도 차례가 온다(개정 807).
  - **내용 번호.** `heightmapRevision`의 뜻을 "이 component가 읽는 texel이 바뀐 번호"로 좁힌다. WorldIntegration의 사각형 갱신은 갱신 사각형이 그 component의 heightmap 영역(scale·bias와 크기로 정한다)과 겹치는 것만 올리고 다시 보낸다. 거친 mip의 사각형은 그 mip에서 겹침을 본다. 같은 영역을 읽는 값 교체는 번호를 지키고, 새 component와 영역이 바뀐 component는 텍스처 번호에서 시작한다. 그림자 캐시도 덜 버린다.
  - **weightmap.** 칠하기로 바뀐 재질 색은 TN5e2가 같은 방식의 `weightmapRevision`을 더할 때 이 비교에 넣는다.
- **heightmap이 준비되지 않은 행.** 점유에서 뺀다. 넣어 두고 dirty로 되돌리면 가까운 페이지가 매 프레임 갱신 예산을 먹는다. 준비되면 새로 들어온 행과 같이 dirty가 된다. VoxelSun에도 그리지 않는다. 준비되는 순간에는 장면 패킷이 없으므로 이 전환이 태양 radiance를 모든 단계에서 다시 주입하게 한다.
- **넣는 행.** 살아 있고 보이며(`visibleInMainPass`), GPU Scene 행·LOD 격자 칸·레코드가 있고, 그 단계 LOD의 머티리얼(`lodToMaterial`)이 불투명·마스크인 행이다. 단계마다 판정한다. 고르기가 "기다림"이면 화면에도 그리지 않으므로 그 단계에서 뺀다. 기다림이 끝나면 새로 들어온 행과 같이 dirty가 된다.
- **VoxelSun 그림자.** `AddShadowTerrain`이 `ShadowViewKind::VoxelSun`을 받는다. LOD 블록은 그 그림자 view의 단계(`setup.index`)의 voxel 블록이다. 캐시하지 않는다(메시와 같다).
- **brick이 모자랄 때.** 기본 설정의 정적 brick은 384개다. 평지는 네 단계에 256페이지면 되지만, 기울기 평균 31도인 산맥은 표면이 지나는 페이지만 약 400개라 상자를 조여도 넘친다(2026-12-22 계산). 지금 `VoxelClipmap::TakeUpdates`는 brick이 없는 페이지를 만나면 그 프레임을 멈춰서, brick이 있는 뒤쪽 페이지까지 갱신되지 못하고 늦게 들어온 가까운 페이지가 먼 페이지에 밀린다. 규칙을 둘로 바꾼다.
  - 순서(단계, 카메라 페이지까지의 거리)가 가장 뒤인 brick 보유 페이지가 후보보다 뒤면 그 brick을 후보에게 옮긴다. 빼앗긴 페이지는 dirty가 되고 그 단계는 바뀐 단계로 센다. 순서가 정해져 있으므로 되풀이해 빼앗지 않는다.
  - 옮길 brick이 없으면 brick 없는 페이지만 건너뛰고 나머지를 계속 갱신한다.
  - 결과로 가장 넓은 단계의 바깥 페이지부터 빠진다. 큰 산맥 장면은 `render.voxel_gi.brick_pool`을 256으로 올린다.

**넣지 않는 것.** custom depth는 Rocks에 pass가 없다(생길 때 그 pass가 지형을 넣는다). 편집 picking과 선택 외곽선(49장)의 지형은 TNR1e로 나눈다: 결과가 인스턴스 id라 지형 id를 담는 결과 형식이 먼저다. 편집 도구(지형 TN6)의 선행이다.

**완료 기준.**

- d1:
  - 단위 시험 — 후보·항목 배치(메시 뒤, 범위 이어짐, 그룹 비트, WPO 비트), 지형 항목의 `starts`, 상한 초과(depth·base가 함께 빠짐). 간접 template의 묶음 시작은 Sandbox의 `instanceCount`로 본다(시작이 틀리면 수가 달라진다).
  - Sandbox — 벽 뒤 지형 component와 산 뒤 지형 component의 P1·P2·F `instanceCount`가 둘째 프레임부터 모두 0이고, 가리던 것을 치운 프레임은 P1 0·P2 1·F 1이다. 가림을 끈 실행과 깊이·장면 색이 bit로 같다(heightmap이 준비된 뒤의 프레임만. 준비 전 대체 평면은 bounds 밖에 놓인다).
  - holdout은 46.5절 기준이다: 지원·전파를 켜면 지형 안쪽 픽셀이 정확히 (0, 0, 0, 1)이고 지형 밖은 byte가 같다. 둘 중 하나라도 끄면 holdout이 없는 그림과 byte가 같다.
  - 장면 TR의 depth 기록 수 단언은 P1만 세도록 바꾼다(P2 기록이 늘어난다).
- d2:
  - 단위 시험 — 네 종류의 항목 테이블, 섞은 정렬(우선순위·거리·동률), 그림자 유무, `Terrain` 셰이더가 없는 투명 머티리얼이 엔진 기본의 depth·base 항목으로 바뀜, 반투명 볼륨 그림자 항목.
  - Sandbox — 우선순위 0인 지형이 투명 메시 둘 사이에 거리 순으로 그려짐, 우선순위 −1이면 카메라에 더 가까워도 먼저 그려짐(두 경우 모두 순서를 바꾸면 색이 달라지는 배치), 물 지형의 두 경로, Volume 지형이 안개에 더해짐, 투명·물 지형의 holdout(46.7·46.8절 기준).
- d3:
  - 단위 시험 — LOD 고르기(그룹마다 하나), 칸 범위, CPU 참조 voxel화(같은 칸을 메시 삼각형으로 만든 `ComputeVoxelizeReference`)와 같은 집합, 상자가 모든 LOD의 표면을 담음, 바뀜 추적(부분 갱신은 그 사각형과 겹치는 component만 dirty, 그림자 설정 변경은 dirty 0), 블록 상한 초과에서 화면 지형 유지.
  - 단위 시험 — 가파른 component가 점유하는 페이지 수 ≤ 표면이 지나는 페이지 수의 2배. brick이 모자라면 가까운 페이지가 모두 brick을 갖고 먼 페이지만 빠지며, brick이 있는 페이지의 갱신은 멈추지 않는다.
  - Sandbox(네 backend) — GPU voxel = CPU 참조, 메시가 하나도 없는 장면에서 지형 voxel의 재질 색, 지형이 다른 물체에 주는 voxel 태양 그림자. 재질 pass의 GPU 시간을 재서 기록한다.
- 세 단계 모두 기존 self-test 결과가 그대로다(d1에서 바꾸는 TR 단언 하나는 예외).

### 45.2.13 TNR1e 세부 — 편집 picking·선택 외곽선(2026-12-23, 개정 652)

49장의 hit proxy·선택 깊이 pass에 지형을 넣는다. 지형 전용 pass나 셰이더는 만들지 않는다. 지형 component는 GPU Scene 행을 이미 갖고 있고, 두 pass의 엔진 셰이더와 머티리얼 셰이더도 이미 `Terrain` 정점 입력으로 쿠킹된다. 빠진 것은 항목, 결과의 id, 선택 표시, 게임 쪽 찾기다.

**UE.** 지형은 다른 primitive와 같은 pass로 그려진다. 지형 전용 처리는 하나뿐이다: layer가 있는 마스크 머티리얼은 지형 사용 셰이더에 hit proxy 셰이더를 반드시 넣는다(`LandscapeRender.cpp:4042`). 외곽선의 고유 id는 UE `GetStencilValue`(`SceneHitProxyRendering.cpp:1112–1186`)를 따른다: 직접 고른 컴포넌트는 컴포넌트마다 하나, 소유 Actor가 골라진 컴포넌트는 Actor마다 하나다. 그래서 지형 Actor를 고르면 component 격자가 아니라 지형 둘레에만 외곽선이 생긴다.

**결과 형식 3.**

- 모음 CS가 읽는 "GPU Scene 행 → id" 버퍼에 지형 행도 채운다. 지형 행의 index에는 `EditorPickTerrainMarker`(bit 31)를 더한다. 셰이더는 그대로이고 형식 번호만 오른다.
- 해석은 요소 generation을 먼저 본다. 요소가 아니고 index의 bit 31이 서 있으면 지형이다.
- 지금 형식은 4다. 메시 섹션 번호 texel이 더해졌고, 지형 항목에서는 0이다(49.10절 5).
- `EditorPickResult::terrains`(`Array<RenderTerrainId>`)를 더한다. 규칙은 `elements`와 같다: 점은 `instances`와 같은 칸 수의 지도(비었으면 지형 없음), 사각형은 중복 없는 집합이다. 한 칸에 둘 이상이 차 있으면 `EncodeEditorPickResult`가 거부한다.

**항목.** `AppendTerrainEditorBatches`가 보이는 지형 행마다 `InstanceBatch` 하나를 만든다(`terrainRow`·LOD·LOD 블록). 머티리얼은 화면이 고른 것과 같다(`ChooseMaterial` — 기다리는 행은 화면에도 없으므로 뺀다).

| 머티리얼 | 묶음 |
|---|---|
| 불투명·마스크·물 | `HitProxy` |
| 투명 | `HitProxyTranslucent`(view가 허용할 때만 — 49.4절) |
| Volume 영역 | 없음(메시와 같다) |

- `HitProxyMaterialNeeded`인 머티리얼은 머티리얼 셰이더로 그린다. 구멍을 뚫은 지형은 구멍 뒤의 물체가 골라진다. 나머지는 엔진 셰이더다.
- 선택 깊이는 선택 표시가 있는 행만, cull 없이 그린다(메시와 같다).
- LOD 블록은 그 view의 것이다. 편집 view 상수는 jitter가 없을 뿐 같은 카메라라 화면과 같은 모양이다. 화면이 Polyte로 그리는 component도 heightmap으로 그린다(Terrain 16.6절).
- `RecordTerrainDraw`는 `HitProxy`·`HitProxyTranslucent`·`EditorSelection`의 엔진 셰이더를 고르고 표본 수를 1로 둔다. `Terrain`용 엔진 셰이더가 없으면(옛 쿠킹) 기존 "위치 전용 셰이더 없음" Error와 같은 규칙으로 한 번 알린다.

**선택 표시와 외곽선 묶음.** 지금 고유 id는 GPU Scene 행이라 인스턴스마다 다르다(49.7절 2). 지형에서는 component마다 줄이 생긴다. UE 규칙으로 고치고 메시에도 같이 적용한다.

- 게임 쪽이 묶음마다 번호(0–27)를 정한다. `EditorSelectionOutlineIds`(WorldIntegration)가 묶음마다 사용자 수를 세고, 선택이 바뀐 packet을 만들 때 번호를 한꺼번에 정한다. 이미 가진 번호는 지키고, 새 묶음은 가장 적게 쓰는 번호를 받으며, 빈 번호가 남으면 겹친 묶음을 그리로 옮긴다. 선택이 하나씩 바뀌는 도중에 정하지 않는 이유는 곧 빌 번호를 몰라서다. 그러면 묶음이 28개 이하여도 겹친 채 남는다. 28개까지는 겹치지 않고, 그 뒤에는 UE처럼 겹친다.
- 묶음은 `EditorSelectionMark`가 정한다. `Selected`·`Subdued`는 소유 Actor, 새 값 `SelectedComponent`(컴포넌트를 직접 고름 — UE `IsIndividuallySelected`)는 컴포넌트 자신이다. 레벨 편집기는 직접 고른 컴포넌트에 이 값을 준다. 프리미티브가 아닌 컴포넌트(소리·광원 등)도 고른 동안 자기 선을 그리려고 표시를 받지만(RocksStrata 42.9절 5), 외곽선이 없으므로 번호를 쓰지 않는다.
- 번호는 인스턴스 표시 비트로 간다: `RenderInstanceEditorOutlineShift`(21)부터 5 bit. GPU Scene 표시에는 bit 16–20으로 싣는다. 새 갱신 통로가 필요 없다. 셰이더와 `EditorSelectionCode`는 행 대신 이 번호로 코드를 만든다(선택 = 번호 + 4, 하위 선택 = 32 + 번호).
- 지형은 `TerrainRenderDesc::editorFlags`(같은 세 가지 비트)로 받고, 선택만 바뀌면 `SceneChangeList::terrainEditorFlagUpdates`로 보낸다. 값 교체(`terrainUpdates`)로 보내지 않는 이유는 행 revision이다. revision이 오르면 그림자 캐시가 버려져, 지형을 고를 때마다 그림자를 다시 그린다.
- 집기와 외곽선은 Polyte 메시가 대신 그리는 component도 heightmap으로 그린다(`RenderViewResult::editorTerrain`). 메시 하나에는 component가 여럿이라 어느 component인지 가릴 수 없다. `RenderInstancePolyteOnly` 행은 둘에 들어가지 않는다(지형 16.6절).

**게임 쪽.**

- `RenderTerrainScene::AddComponent`가 component handle을 받는다. 선택 표시를 찾고 결과를 돌려줄 때 쓴다.
- `RenderSceneSubsystem::FindTerrainComponent(RenderTerrainId)`: `FindComponent`와 같은 규칙이다(generation이 맞고 추가가 받아들여진 것만).
- `SetEditorSelection`은 지형 component에도 그대로 쓴다.
- 레벨 편집기 `LevelViewportPicking`은 점과 사각형에서 `terrains`도 본다. 누르면 그 component를 가진 Actor(`Terrain` 또는 `TerrainRegion`)가 골라진다.

**넣지 않는 것.** 편집 모드의 붓 표시·보기 모드·선택 region 색(TNR5)과, 지형 편집 모드에서 선택 외곽선을 끄는 규칙(TN6).

**완료 기준.**

- 단위 시험 — 결과 형식 3 왕복(점에 세 종류가 섞임, 사각형 집합, 형식 2 거부, 한 칸에 둘), 행 → id 버퍼의 지형 칸, 지형 묶음 테이블(마스크·불투명·물·투명 허용과 끔·Volume·기다림, 선택 행만), 선택 코드가 번호를 따름, GPU Scene 비트. 선택만 바뀐 갱신은 행 revision과 그림자 서명을 바꾸지 않는다.
- WorldIntegration — 번호 나누기(같은 Actor의 두 component는 같은 번호, 직접 고른 component는 다른 번호, 놓은 번호 재사용, 29번째 묶음), 지형 표시가 추가와 갱신에 실림, 받아들여지지 않은 packet 뒤 다시 보냄, `FindTerrainComponent`.
- 편집기 — 지형 칸을 누르면 소유 Actor가 골라짐, 사각형, 직접 고른 컴포넌트의 표시 값.
- Sandbox(네 backend) — component 2×2인 지형: 점이 그 component id와 깊이를 준다. 구멍 자리에서는 뒤 물체가 나온다. 지형을 고르면 외곽선이 둘레에만 있고 component 경계에는 없다.

### 45.2.14 TNR5 세부 — 편집 표시(2026-12-23, 개정 653)

지형 편집 모드가 지형 표면에 그리는 것(붓, 선택 region, mask, 보기 모드)을 위한 렌더러 기능이다. 17.3절의 요청은 "view 상수로 붓과 mask를 받아 지형을 다시 그린다"였다. UE를 확인하고 바꾼다.

**UE.** `FLandscapeComponentSceneProxy::GetDynamicMeshElements`(`LandscapeRender.cpp:2643–2958`)가 하는 일은 두 가지뿐이다.

- **바탕 바꾸기.** 보기 모드 Layer Debug, Layer Density, Layer Usage, LOD는 component를 원래 머티리얼 대신 다른 머티리얼로 그린다(`:2645–2741`). LOD는 LOD마다 색이 다르다.
- **덧그리기.** 나머지는 원래 머티리얼로 그린 뒤 같은 메시를 다른 머티리얼로 한 번씩 더 그린다: Wireframe on Top(`:2743` — wireframe 채우기), Layer Contribution(`:2766`), 바뀐 영역(`:2830`), 선택 region(`:2875`), 선택 component(`:2890`), mask(`:2904–2931`), 붓(`:2935`), gizmo 영역(`:2946`). 뒤의 다섯은 편집 모드가 켜져 있고 scene capture가 아닐 때만 그린다(`:2870`).

붓의 원과 감쇠, mask 색은 모두 머티리얼 안의 식이다. 렌더러는 그 뜻을 모른다.

**결정: UE처럼 머티리얼로 한다.** 렌더러는 component마다 "바탕 머티리얼"과 "덧그릴 머티리얼 목록"만 받는다. 이유는 셋이다. 런타임 머티리얼(45.2.11절)이 파라미터와 삽입 텍스처를 이미 다룬다. 붓이나 보기 모드를 더할 때 렌더러와 셰이더를 고치지 않는다. 프로젝트나 플러그인의 도구도 같은 길을 쓴다. 전용 view 상수, 전용 pass, 전용 셰이더는 만들지 않는다.

**값.** RenderData `TerrainEditorDisplay.h`다.

- `RenderTerrainEditorDisplayUpdate{id, baseMaterials, overlays}`: component 하나의 편집 표시 전체를 바꾼다. 둘 다 비면 표시를 없앤다.
- `baseMaterials`(`Span<const RenderMaterialId>`): LOD n은 `min(n, 수 − 1)`번을 쓴다. 비면 원래 머티리얼이다. LOD 보기 모드는 LOD마다 하나를 넣고, 나머지는 하나만 넣는다.
- `overlays`(`Span<const TerrainEditorOverlay>`): `{material, wireframe}`의 목록이고 이 순서로 그린다.
- `SceneChangeList::terrainEditorDisplayUpdates`로 싣고, 지형의 추가와 값 교체 뒤에 적용한다. 행 revision을 올리지 않는다. 표시가 바뀌어도 그림자 캐시와 voxel은 그대로다.

**그리기.** `ViewDesc::editorView`인 view만 표시를 본다. 게임 view, 장면 capture, 반사 capture는 원래 모습이다.

- 바탕: `AppendTerrainViewDraws`가 원래 머티리얼 대신 `baseMaterials`의 것을 고른다. 표면이고 불투명 또는 마스크이며 그릴 준비가 된 머티리얼만 받는다. 아니면 원래 머티리얼로 그리고 Error를 한 번 남긴다(표시가 바뀌면 다시). 텍스처나 셰이더 컴파일을 기다리는 동안은 알리지 않고, 컴파일 실패는 머티리얼 테이블이 알린다. 그림자(볼륨 반투명 그림자 포함), voxel, hit proxy, 선택 깊이는 늘 원래 머티리얼이다.
- 덧그리기: 행의 다른 항목 뒤에 `Translucent` 항목을 차례로 붙인다(`TerrainDrawItem::wireframe`). 투명 묶음 정렬은 같은 행의 항목 순서를 지키므로 목록 순서대로 그려진다. 단, 머티리얼의 투명 pass(`TranslucencyPass`)가 다르면 pass 순서가 먼저다. 편집 표시의 머티리얼은 모두 `BeforeDepthOfField`로 만든다. 투명 머티리얼만 받는다. 아니면 빼고 Error를 한 번 남긴다.
- 원래 머티리얼이 Volume이거나 기다리는 행에도 덧그리기는 그린다. 붓은 지형이 준비되기 전에도 보여야 한다.
- `wireframe`인 덧그리기는 채우기만 wireframe인 파이프라인이다. 장치에 `wireframeFill`이 없으면(OpenGL ES) 그 덧그리기만 빼고 Warning을 한 번 남긴다. 이웃한 삼각형이 같은 모서리를 저마다 그리므로 wireframe 머티리얼은 opacity 1로 만든다. 더 옅은 선은 농도가 고르지 않다.
- Wireframe view: 바탕은 view의 wireframe 그대로이고 덧그리기는 그린다(UE도 덧그리는 메시에는 보기 모드를 적용하지 않는다).
- 표시가 있는 행의 정점 자리는 원래 머티리얼과 같다. 단, 원래 머티리얼이 정점을 옮기면(WPO) 덧그리기는 옮기기 전 자리다. UE와 같다.

**게임 쪽.** `RenderTerrainScene::SetEditorDisplay(component, baseMaterials, overlays)`를 더한다. 머티리얼은 `SceneMaterialRef`(에셋 또는 런타임)다.

- 새 표시의 머티리얼이 모두 준비된 프레임에 보낸다. 그때까지는 앞의 표시가 남는다. 준비하지 못한 덧그리기는 표시에서 뺀다. 바탕은 하나라도 준비하지 못하면 목록을 모두 비운다. 하나만 빼면 뒤의 LOD가 다른 LOD의 머티리얼로 그려진다. 둘 다 Warning을 남긴다. 엔진 기본 머티리얼로 바꾸면 지형을 덮으므로 바꾸지 않는다.
- component의 추가가 렌더러에 가지 않았으면 추가와 같은 packet이나 그 뒤에 보낸다.
- 렌더러가 할당에 실패하면 앞 표시도 없앤다. packet은 받아들여졌으므로 보낸 쪽은 앞 표시의 머티리얼을 이미 놓았다.
- 받아들여지지 않은 packet의 표시는 다시 보낸다. 런타임 머티리얼은 표시를 바꾸거나 component를 뺄 때까지 부르는 쪽이 잡고, 그려지는 동안은 구현이 잡는다(`UpdateComponent`와 같은 규칙).
- 지형 모듈 `TerrainComponent::SetEditorDisplay`가 값을 기억하고, Render 상태를 다시 만들거나 연결이 바뀌면 다시 보낸다. 저장하지 않는다(EditorOnly이고 transient다).
- 붓이 움직일 때는 머티리얼 파라미터만 바꾼다. 붓에 걸린 component가 달라질 때만 표시를 다시 보낸다.

**넣지 않는 것.** 붓과 보기 모드의 머티리얼, 어떤 표시를 언제 켜는지(지형 TN6a의 `TerrainWorldDisplay`, 지형 7.8절). 충돌 보기의 강제 LOD(물리 디버그 보기와 함께). 선·원·상자는 기존 simple element 묶음이다.

**완료 기준.**

- 단위 — 바탕 바꾸기(LOD별 번호, 하나일 때, 투명·Volume·준비 안 됨 거부), 덧그리기 순서와 거부, wireframe 능력, editor view가 아닌 view와 그림자는 그대로, 표시만 바뀐 갱신이 행 revision과 그림자 서명을 바꾸지 않음, 지형 제거와 표시가 한 packet에 있음, 머티리얼 사용자 수(표시를 바꾸거나 지형을 빼면 놓는다).
- WorldIntegration — 준비될 때까지 앞 표시 유지, 실패한 머티리얼 빼기, 추가 전에 준 표시, 거부된 packet 뒤 다시 보냄, 런타임 머티리얼을 바로 놓아도 안전함.
- Sandbox(네 backend) — 장면 TE: 바탕을 바꾼 지형이 그 색이고 그림자는 그대로다. 덧그리기 둘의 섞인 색이 순서를 따른다. wireframe 덧그리기의 선이 표면에 보인다(OpenGL ES는 없음). 같은 장면의 게임 view에는 아무것도 없다. Wireframe 보기의 편집 view에서는 바탕을 바꿔도 선이 그대로이고 덧그리기는 보인다.

### 45.3 나눔

| 단계 | 내용 | 선행 |
|---|---|---|
| TNR1a | RenderData 값(`RenderTerrainId`·`TerrainTextureDesc`·`TerrainRenderDesc`·`SceneChangeList` 목록), World `RenderTerrainScene`·World 접근자, `WorldIntegration` 구현(삽입 텍스처 생성·사각형 갱신·component 추가·갱신·제거, 에셋 머티리얼 Ready 대기·늦은 해제, arena 복사), 렌더러 `RenderTerrainTable` 적용(제거 → 추가 → 갱신, 거부 규칙), `GpuScene` 바깥 행 API | TNR2 |
| TNR1b1 | CPU 계산과 자원 자료(45.2.7): `ComputeBoundsScreenRadiusSquared`·`ComputeTerrainLodFromScreenSize`·`ComputeTerrainLodForView`(강제 우선순위), LOD 그룹 격자(`RenderTerrainTable`), view LOD 블록 채우기, 지형 레코드 배치(`TerrainRecordLayout.h`)·`PackTerrainRecord`, 공유 정점·LOD별 index 자료·index 형식 | TNR1a |
| TNR1b2 | 정점 입력 `Terrain`(소스 `TerrainVertexInput.rsh`·`TerrainVertexFetch.rsh` — 45.2.4, 등록·셰이더 타입 거르기), `skinRecord` → `vertexInputRecord` 개명, 장면 자원 `terrainData`·`terrainLods` 선언, `ViewConstants::terrainLodBase`(그림자 pass는 주 view `View`를 읽는다 — 개정 476), 형식 넷 셰이더 컴파일 시험 | TNR1b1 |
| TNR1b3a | 프레임 자료(45.2.9): heightmap 크기·내용 revision·마커, 설정 셋·`ViewDesc::forcedLod`, `ComputeVisibleTerrain`, view LOD 블록(`FillTerrainLodRows` — async), 머티리얼 고르기, 그리기 항목, 그림자 caster(그림자 view의 블록)·캐시 서명, `TerrainFrame` 버퍼 배치(LOD 영역 + 레코드, 레코드에 GPU 행), 셰이더 읽기 고침(`terrainLods`·`terrainLodBase` 지움) | TNR1b2 |
| TNR1b3b0 | 이름 붙은 slot 상한 8 → 16(Graphics `MaxPipelineNamedSlots`·`MaxDrawBufferViews` — 45.2.10) | TNR1b3a |
| TNR1b3b1 | 자원 열기(45.2.10): `terrainData` 올리기·접근 선언(slot 8), 공유 기하 GPU 캐시, 바깥 자원 판정·묶기 자리, 엔진 위치 전용·머티리얼 `Terrain` 셰이더 열기, 정점 배치 | TNR1b3b0 |
| TNR1b3b2 | 그리기 기록(45.2.10): heightmap 묶기·fallback, pass마다 지형 그리기, 그림자 캐시 다시 그림, capture 다시 찍기 | TNR1b3b1 |
| TNR1b4 | 화면 확인: Sandbox 지형 장면과 형식 넷 이미지 해시, LOD 이음매(45.4 처음 두 줄 — 지형 TN4 완료 기준과 같다) | TNR1b3b, 지형 TN4 |
| TNR4a | 머티리얼 사용 대상 `Terrain`의 쿠킹 유도(지형 전용 패키지 태그 `TerrainMaterial` — 머티리얼 8.4절·12.8절) — 끝(머티리얼 세션 f06f36464). 지형 TN5e1이 없앰: 조합 머티리얼이 스스로 `Terrain`을 갖는다(머티리얼 개정 158) | TNR1b |
| TNR1c0 | 머티리얼 바뀜 나누기(45.2.11): 구조·값·그림자 번호, caster마다 머티리얼 번호, GPU 자원 slot 찾기와 값만 바꾸기 | TNR1b |
| TNR1c | 레벨 패키지 하위 객체 머티리얼(지형 조합 instance)·런타임 동적 instance의 렌더 머티리얼 경로(`AssetId` 없는 머티리얼 — 45.2.1) | TNR1a, 지형 TN5 스펙 |
| TNR1d1 | HZB 가림, holdout(45.2.12) | TNR1b3, TNR1c0 |
| TNR1d2 | 공통 묶음 변형, 투명·굴절·물·Volume 영역 지형, 반투명 볼륨 그림자(45.2.12) | TNR1d1(차례만) |
| TNR1d3 | 지형 모듈의 묶음 최소·최대 높이, VoxelConeTracing voxel화·VoxelSun 그림자(45.2.12) | TNR1d2 |
| TNR1e | 편집 picking·선택 외곽선(49장)의 지형: 결과에 지형 id, hit proxy·선택 깊이 항목, 외곽선을 소유 Actor마다 묶기(45.2.13절) | TNR1d2, 지형 TN6 전에 |
| TNR5 | 편집 표시: editor view에서 component의 바탕 머티리얼 바꾸기와 덧그리기 목록(45.2.14절) | TNR1e, 지형 TN6 전에 |

### 45.4 완료 기준

- 형식 넷(D3D12·D3D11·OpenGL ES·Vulkan software)에서 Sandbox 지형 장면(절차 heightmap 2×2 component, subsection 2, 기울기와 봉우리)의 깊이·장면 색이 같은 입력이면 같은 이미지 해시(지형 TN4 완료 기준)이고, 공허 방지(지형 픽셀 하한).
- LOD 이음매: 이웃 component가 LOD 0(화면 크기로 고름)과 강제 LOD 2일 때(LOD 0을 강제하면 마지막 LOD도 0이라 이웃에 맞추지 않는다 — UE와 같다) 경계 정점 위치가 양쪽이 같다(깊이 buffer 경계 틈 픽셀 0 — 배경 색이 지형 경계에서 보이지 않는다).
- 단위: LOD 식(지형 3.1절 2·3 — 강제 우선순위·자르기), 화면 반경²(원근·정사영 — UE 식 값), 격자 업로드(빠진 이웃 −1, view 블록 시작), `RenderTerrainTable` 적용·거부(모르는 id, 텍스처 null, 머티리얼 목록 밖 `lodToMaterial`, 살아 있지 않은 머티리얼, UE가 받지 않는 subsection 배치), 바깥 GPU Scene 행(잡기·갱신·놓기·격리·재동기화·용량), 공유 index 수(UE 식 `NumSubsections² × ((SubsectionSizeVerts >> mip) − 1)² × 6`)와 index 형식 경계(정점 65535·65536).
- 머티리얼 쿠킹이 지형이 쓰는 머티리얼만 `Terrain` 퍼뮤테이션을 만들고(같은 레벨이 참조하는 다른 머티리얼은 만들지 않는다), 없는 머티리얼로 그리면 기본 머티리얼 + Warning 한 번.

### 45.5 구현 기록

- **TNR1a(2026-12-18, 개정 464).** 45.2.1–45.2.3대로 구현했다. 설계와 다르게 한 곳 넷은 그 절에 적었다: 접점의 머티리얼은 `AssetId`, `TerrainTextureDesc`에 이름 없음, `TerrainRenderDesc::localBounds` 더함, GPU Scene 바깥 행 API는 항목 하나(`GpuSceneExternalEntry`)를 받는다.
  - 파일: RenderData `RenderTerrainDesc.h`(새)·`RenderIds.h`·`SceneChangeList.h`, Renderer `RenderTerrainTable.h/.cpp`(새)·`GpuScene.h/.cpp`·`RenderScene.h/.cpp`·`Renderer.cpp`(장면 변경 판정과 적용 한 줄 — 국소 안개 볼륨 뒤), World `World/Terrain/RenderTerrainScene.h`(새)·`World.h/.cpp`, WorldIntegration `RenderSceneConnection.h/.cpp`(lane 텍스처 생성 `CreateLaneTexture`·사각형 갱신 `UpdateLaneTextureRegion`·회수 `RetireLaneTexture`)·`RenderSceneSubsystem.h/.cpp`·`RenderSceneTerrain.cpp`(새).
  - 시험: `RenderTerrainTableTests.cpp`(적용·거부 14종·GPU 행 대기, 바깥 행 수명 — 잡기·갱신·두 번 놓기·번호 재사용·격리 해제 표시·재동기화·값 검사·용량), `RenderSceneTerrainTests.cpp`(World 접점이 subsystem, 텍스처 크기·사각형 검사, 머티리얼 Loading 대기 → Ready 추가, 값 교체·제거의 거부 뒤 재전송, 재추가 generation).
- **TNR1b1(2026-12-18, 개정 467).** 45.2.7대로 구현했다. 새 파일: Renderer `TerrainLod.h/.cpp`(`ComputeBoundsScreenRadiusSquared`·`ComputeTerrainLodFromScreenSize`·`ComputeTerrainLodForView`·`FillTerrainLodBlock`, 빈 칸 `TerrainMissingLod` = −1), `TerrainRecord.h/.cpp`(`PackTerrainRecord`), `TerrainSharedGeometry.h/.cpp`(`BuildTerrainSharedGeometry`·`TerrainMaxLodIndex`·`TerrainUses32BitIndices`), `Shaders/Shared/TerrainRecordLayout.h`. `RenderTerrainTable`은 LOD 그룹(`LodGroups`·`LodCellCount`·`LodCell`·`LodGroupOf`)을 `Apply` 끝에 다시 만든다(추가·제거·키·격자 좌표가 바뀐 때). 그룹 칸 수 상한 `TerrainMaxLodCells`(2^24)을 넘는 그룹은 그리지 않고 Error다(격자 좌표가 지나치게 흩어진 값). 할당 실패면 그룹을 비우고 다음 `Apply`가 다시 만든다.
  - 리뷰 반영: desc에 `sectionBase`를 따로 두었다(`gridCoord`는 UE `RenderCoord` — 그룹에서는 sectionBase / 크기가 아니다, layer UV 이동은 `sectionBase`). 격자 좌표·시작 칸 ±2^24 검사, 그룹 폭·높이 상한 검사(곱 넘침 방지). LOD 설정 검사를 UE 불변식으로 좁혔다(`lod0² > lod1²`, 분포² > 1, 강제 LOD = 마지막 LOD) — desc 기본값을 UE 기본값으로 바꿨다. 레코드 1 / max(0.01, blend 범위)·heightmap 크기 1 이상(UE clamp). 같은 칸 Error는 겹치는 동안 한 번. 배치 상수를 `TerrainSharedGeometry.h`로 모았다(`TerrainUses32BitIndices`는 `NumericLimits<uint16>::Max()`). `BuildTerrainSharedGeometry`가 7칸 미만을 거부하고 `lods`를 비운다.
  - 시험: `TerrainLodTests.cpp`(화면 반경² 원근·정사영·거리 1 미만, 연속 LOD 세 구간, 강제 우선순위·component 강제 아래 view 자르기, 레코드 배치·UE clamp, 공유 기하 — 정점 순서·LOD별 index 수·첫 사각형 winding·형식 경계·잘못된 배치·실패 뒤 빈 출력), `Renderer_TerrainTableRejects`(마지막 LOD와 다른 강제 LOD, LOD0² = LOD1², 분포² = 1, ±2^24 밖 격자 좌표·시작 칸 추가), `RenderTerrainTableTests.cpp` `Renderer_TerrainTableLodGroups`(그룹 순서·격자·offset, 같은 칸 거부, view 블록, 제거·격자 좌표 교체 뒤 다시 만들기).
- **TNR1b2(2026-12-18, 개정 476).** 45.2.8대로 구현했다(스펙 리뷰 반영 — 그림자 pass는 `View`가 주 view 상수라 `shadowTerrainLodBase`·매크로를 두지 않음, morph 좌표 되돌리기 CoordTranslate를 적음, 픽셀 정점 법선·tangent는 픽셀 기저, 바깥 자원 판정 방향 정정, `lodBias` 뜻·갱신 주기, 머티리얼 pass 목록, 그림자 캐시 무효화는 TNR1b3). 새 파일: `Shaders/Private/VertexInput/TerrainVertexFetch.rsh`(정점 속성·레코드·LOD·높이·UV·기저)·`TerrainVertexInput.rsh`(계약 함수 다섯·출력 배치). 고친 파일: `RendererShaderParameters.h`(`vertexInputRecord` 개명, `SceneResources::terrainData`·`terrainLods`, `ViewConstants::terrainLodBase`), `RendererShaderTypes.h/.cpp`(`TerrainVertexInputName`, `IsDrawnVertexInput`·`DrawnVertexInputOnly`, velocity 전용 거르기, 정점 입력 등록), `RendererGpu.cpp`(그리기 값 개명), `SkinnedMeshSkinning.rsh`, `GpuSceneRead.rsh`(이전 actor 위치 `GpuScenePreviousActorRelative`를 정적 메시 소스에서 옮겨 공용 — `MatrixMath.rsh` include), `StaticMeshVertexInput.rsh`.
  - 시험: `RendererShaders_RegistersTypesAndEnumeratesEngineTypes`(다섯째 정점 입력 `Terrain`, 엔진 조합 수 = 그리는 엔진 메시 타입 다섯 × 다섯 + velocity 둘 × 넷, velocity에 `Terrain` 없음, 그림자·Wireframe은 받음), `RendererShaders_MaterialFilterTable`(`Terrain` = `StaticMesh`), `RendererShaders_CompilesMeshPassTypes`(정점 입력 축 타입을 `Terrain`으로도 형식 넷 컴파일).
- **TNR1b3a(2026-12-18, 개정 478).** 45.2.9의 CPU 몫과 셰이더 읽기를 구현했다. 설계와 다르게 한 곳은 그 절에 "구현 정정"으로 적었다(레코드는 GPU 행·LOD 칸이 있는 행마다, 가시성에 LOD 칸 조건, setter `SetMaxTerrainDataElements`, 연결의 `render.force_lod` 음수 → −1·설정 문맥 없으면 −1, capture 다시 찍기의 CPU 몫 `terrainWaiting`, 그림자 `terrainLodView`). 리뷰 반영: 레코드 GPU 행을 정수값 float 둘로 싣는다(bit를 그대로 실으면 subnormal), 목록이 같은 갱신은 머티리얼 선택 기억을 남긴다, heightmap 갱신 재전송도 대기 프레임을 처음부터 센다(WorldIntegration). `terrain.*` CVar를 위해 `RegisterRendererSettings`가 콘솔 영역 `terrain`을 먼저 등록한다(이미 있으면 그대로).
  - 파일: RenderData `RenderTerrainDesc.h`(`heightmapSize`·`heightmapRevision`·`receivesDecals`·`castContactShadow`)·`ViewDesc.h`(`forcedLod`), Renderer `TerrainRenderSettings.h`(새)·`TerrainMaterialPick.h`(새)·`TerrainDrawItem.h`(새)·`TerrainDraws.h/.cpp`(새 — `AppendTerrainViewDraws`·`AppendTerrainShadowDraws`·`TerrainShadowShapeFrame`·`TerrainShadowCasterRowBit`)·`TerrainFrame.h/.cpp`(새 — `BuildTerrainFrame`·`NoTerrainRecord`)·`RendererTerrain.cpp`(새 — `AddViewTerrain`·`AddShadowTerrain`·`BuildTerrain`)·`RenderTerrainTable.h/.cpp`(`ChooseMaterial`·`Revision`·`NegativeDeterminant`, heightmap 크기 검사)·`TerrainLod.h/.cpp`(`FillTerrainLodRows`·`FillTerrainLodBlockParallel`·`TerrainDrawLod`·`TerrainLodMinBatchRows`)·`TerrainRecord.h/.cpp`(GPU 행 칸)·`SceneVisibility.h/.cpp`(`ComputeVisibleTerrain`)·`Renderer.h/.cpp`(view·그림자 결과 칸, `Terrain()`, `SetTerrainSettings`·`SetMaxTerrainDataElements`)·`RendererShadows.cpp`·`RendererSettings.h/.cpp`(CVar 셋·`TerrainRenderSettingsFromCVars`)·`RendererLaneScenes.h/.cpp`·`SceneFramePacket.h`·`SceneLaneRenderer.cpp`·`RenderView.h/.cpp`, RendererShaders `RendererShaderParameters.h`(`terrainLods`·`terrainLodBase` 지움, `instanceListOffset` 지형 뜻), 셰이더 `TerrainRecordLayout.h`(`TerrainRecordInstanceFloat4` = 8, 수 9)·`TerrainVertexFetch.rsh`(LOD 블록은 `terrainData`의 `instanceListOffset`부터, `GetVertexInputInstanceIndex`)·`TerrainVertexInput.rsh`·`StaticMeshVertexFetch.rsh`·`StaticMeshVertexInput.rsh`·`PositionOnlyDepth.rsf`·`ShadowDepthPositionOnly.rsf`·`WireframePass.rsf`·`VelocityPass.rsf`, WorldIntegration `RenderSceneTerrain.cpp`(등록부 크기·revision, 사각형 갱신 재전송, 등록부에 없는 heightmap 거부)·`RenderSceneConnection.cpp`(view 강제 LOD), Sandbox `ScreenRenderer.h/.cpp`·`ScreenHost.cpp`(설정 전달).
  - 시험: `TerrainDrawsTests.cpp`(머티리얼 고르기 — own·null·기본 없음 Error 한 번·구멍·Volume·투명 머티리얼마다 Error 한 번·Wait Info 한 번, heightmap 크기 거부·revision counter, LOD 행 범위·나눔 같은 결과·그리는 LOD 자르기, 가시성 — 뒤·mainPass 끔·거리·GPU 행 없음, view 그리기 — 위치·머티리얼 depth·양면·음수 행렬식·Wait 수·Wireframe, 그림자 caster — castShadow·겹침·숨은 행·마스크·서명·나누지 않는 view·값 교체 서명, 프레임 배치 — LOD 영역·남는 칸·레코드 시작·GPU 행 bit·상한·view 없음, view 강제 LOD 검사, Renderer 통합 — view·cascade caster·프레임·allow_shadows 끔·forced_lod), `TerrainLodTests.cpp`(레코드 GPU 행 bit 2^24 넘는 값, 크기 desc 값), `RendererSettingsTests.cpp`(지형 CVar 기본·값·범위), `RenderSceneTerrainTests.cpp`(등록부 크기·공급자 값 무시, 사각형 갱신 → 같은 텍스처 component만 revision 1로 재전송, 값 교체의 revision, 지운·null heightmap 거부).
- **TNR1b3b2(2026-12-20, 개정 600).** 45.2.10절 구현 세부대로 구현했다. 새 파일: Renderer `RendererMeshDraw.h`(메시와 지형이 같이 쓰는 그리기 묶음), `RendererTerrainGpu.cpp`(묶기·그리기 기록), `TerrainDrawRecord.h`·`TerrainRecordFailure.h`. 시험: `TerrainGpuTests.cpp`, `ShadowSetupTests.cpp`(완전하지 않은 캐시 항목은 Refresh), Sandbox 장면 TR(`MaterialSceneTerrain.h/.cpp`).
- **연결 번호와 늦은 연결(2026-12-22, 개정 601).** `RenderTerrainScene::ConnectionSerial`을 더하고, `AttachConnection`이 Actor마다 앞 64개 component만 다시 표시하던 제한을 없앴다(45.2.1). 모든 Render 상태 component에 적용된다. 시험: `RenderSceneTerrainTests.cpp`.
- **TNR1b4(2026-12-22, 지형 개정 103).** Sandbox 장면 TW(`Programs/Sandbox/EditorSource` — 편집 데이터가 있는 `SandboxSource` 타깃)가 World에서 만든 지형을 그린다. 같은 값을 렌더러에 직접 넣은 지형과 깊이가 byte까지 같은지, LOD 0(화면 크기로 고름)과 강제 LOD 2 경계에 틈이 없는지, LOD 그룹을 나누면 같은 자리에 틈이 보이는지(틈 시험이 실제로 틈을 잡는지) 본다. 절차 지형은 장면 TR과 나눠 쓴다(`MaterialSceneTerrainContent.h`).
- **TNR1c0(2026-12-22, 개정 640).** 45.2.11대로 구현했다(빌드·시험 전). 시험: `RenderMaterialTests.cpp`(값과 구조 나누기, 파라미터 번호·수만 바꾸기, 문맥·칸 재사용), `TerrainDrawsTests.cpp`(마스크 머티리얼 값만 바꾸면 그 caster만 서명이 바뀜, 엔진 기본 교체), `ShadowSetupTests.cpp`. Sandbox 머티리얼 장면은 텍스처 교체 프레임에서 새로 만든 머티리얼 0, 값만 바꾼 머티리얼 1인지 본다(`RendererGpu::MaterialBuildCount`·`MaterialValueUpdateCount`).
- **TNR1c1·c2(2026-12-22, 개정 641).** 런타임 머티리얼(지형 14.4.1·14.4.2)을 메시 component와 지형 접점이 받는다. 렌더러 쪽 바뀜은 파라미터 값의 사본이다(45.2.11). 빌드·시험 전이다. 시험: `RenderMaterialTests.cpp`(`RenderMaterial_ParameterValuesAreCopied`), `RuntimeMaterialSceneTests.cpp`, `MeshRuntimeMaterialTests.cpp`, `RuntimeMaterialRenderCacheTests.cpp`.
- **TNR1d1(2026-12-22, 개정 643).** 45.2.12절 d1대로 구현했다(빌드·시험 전). 지형 항목과 후보는 `AppendTerrainCullEntries`(`TerrainDraws.h/.cpp`)가 메시 velocity 묶음 바로 뒤에 붙이고, `RendererGpu`는 메시와 같은 간추리기·간접 인자에 넣는다. 가림 단계는 `TerrainDrawPhase.h`(직접·P1·P2·F)다. 되읽기 출력은 `RendererSceneOutput::depthIndirectArgs`·`baseIndirectArgs`이고, 그리기마다의 인자 번호는 `TerrainDrawRecord::indirectArg`다. holdout은 `TerrainRenderDesc::holdout` → `DrawBatch::alphaHoldout`이다. 리뷰 반영: 항목 범위와 묶음 시작을 `InstanceCullLists.h`의 순수 함수로 꺼내 단위 시험으로 본다(시작이 틀려도 간접 인자의 수는 맞아 화면 시험으로는 잡지 못한다). D24 장치의 깊이 비교는 깊이 bit만 본다.
  - 시험: `TerrainDrawsTests.cpp`(`Renderer_TerrainCullEntries` — 메시 항목·후보 뒤 자리, 그룹 비트, WPO 비트, 기다리는 행, 상한 초과. `Renderer_TerrainFrameIntegration` — 이어진 자리와 행 값), Sandbox 장면 TO(`MaterialSceneTerrainOcclusion.h/.cpp` — 벽 뒤·산 뒤 지형의 단계별 instance 수, 가림을 끈 run과 깊이·장면 색 비교, holdout 다섯 조합). 장면 TR의 깊이 수 단언은 P1과 P2를 따로 센다.
- **TNR1d2(2026-12-22, 개정 644).** 45.2.12절 d2대로 구현했다(빌드·시험 전).
  - 메시와 지형이 같이 쓰는 것: pass의 파이프라인 상태(`RendererMaterialPassState.h/.cpp`)와 셰이더 고르기(`RendererGpu::ChooseMaterialPassShaders`, `RendererMaterialPassShaders.cpp`), 투명 정렬(`AppendTranslucentBatches`가 `TerrainBatchSource`를 받는다), `recordMaterialDraws`의 지형 갈래.
  - `Terrain` 셰이더가 없는 머티리얼: `RenderMaterialTable`의 `bundleState` hook이 정점 입력을 받고, 결과를 `RenderMaterial::terrainReady`에 둔다. Surface가 아닌 영역은 참이다(Volume pass는 정점 입력을 쓰지 않는다). `RenderTerrainTable::ChooseMaterial`이 거짓인 머티리얼을 엔진 기본으로 바꾸고 이유 `NoTerrainShaders`로 Warning을 한 번 낸다.
  - 항목: `AppendTerrainViewDraws`가 투명·굴절·물·Volume 항목을 `batched`에 따로 내고, `AppendTerrainVolumeBatches`가 Volume 묶음을 만든다. 결과는 `RenderViewResult::terrainBatchDraws`다.
  - 반투명 볼륨 그림자: `TranslucentShadowSetup::terrainRow`. GPU 자료의 마지막 행은 (atlas, 광원 행, 인스턴스 또는 지형 행, GPU Scene 행)이다. 깊이 pass(52.12절 TLV6c2)는 `terrainRow`가 있으면 그림자를 처음 만든 view의 LOD로 지형 항목 하나를 그린다(`FindTerrainTranslucentItem`). self-shadow(TLV6c3)는 GPU Scene 행으로 찾으므로 지형도 메시와 같은 길이다(2026-12-24, 574 병합 때 이음).
  - 시험: `TerrainDrawsTests.cpp`(`Renderer_TerrainBatchedDraws` — 네 종류의 항목·그림자·Wireframe·Volume 묶음과 상한, `Renderer_TerrainMaterialWithoutTerrainShaders`), `TerrainTranslucentTests.cpp`(새 — Renderer 프레임의 메시와 섞은 순서 넷, 볼륨 반투명 그림자), `TranslucentShadowsTests.cpp`(마지막 행), `TerrainRenderSendTests.cpp`(우선순위 −1과 편집).
  - Sandbox: 장면 TB(`MaterialSceneTerrainBlend.h/.cpp` — 판 열둘. 한 층만 그린 판에서 섞인 색을 계산해 순서를 본다. 투명·IOR 굴절·물 지형의 holdout), 장면 VV의 지형 판(local bounds가 같은 상자인 지형이 메시 상자와 같은 그림). 시험 머티리얼 `M_Translucent`·`M_RefractionIor`·`M_Water`의 사용 대상에 `Terrain`을 더했다(TestContent를 다시 쿠킹해야 한다).
  - 리뷰 반영(2026-12-22): 반투명 볼륨 그림자 시험의 화면을 512로 키웠다(64에서는 그림자가 최소 해상도 아래라 빠진다). 장면 TB의 굴절 holdout은 AfterDepthOfField 묶음만 지난다. BeforeDepthOfField를 따로 합치는 길은 메시 장면 TH와 마찬가지로 시험하지 않는다.
  - 시험 정정(2026-12-26, 지형 개정 279): 장면 TB가 층마다 색과 알파의 투과를 따로 셈한다. holdout을 지원하는 view의 알파는 holdout 누적(46.7절 HO4)이 정하고 AlphaComposite는 그 누적을 바꾸지 않는데, 앞 시험은 알파에도 메시의 opacity를 곱해 옳은 그림을 실패로 셌다.
- **TNR1d3a(2026-12-22, 개정 645).** 45.2.12절 d3의 자료 몫을 구현했다(빌드·시험 전). 높이 묶음 배치 `RenderData/TerrainHeightBlocks.h`, 계산 `TerrainRenderData::ComputeHeightBlocks`, 보관 `TerrainHeightmapSlot::heightBlocks`(Tryout 복제 형식 2), 전달 `TerrainRenderDesc::heightBlocks`. `heightmapRevision`은 자기 영역이 바뀐 component만 오른다(`RenderSceneTerrain.cpp`). 시험: `TerrainRenderDataTests.cpp`(`TerrainTools_HeightBlocksMatchVertices`), `TerrainWorldRenderDataTests.cpp`, `TerrainTryoutCopyTests.cpp`, `TerrainRenderSendTests.cpp`, `RenderTerrainTableTests.cpp`, `RenderSceneTerrainTests.cpp`(`WorldIntegration_RenderSceneTerrainHeightmapAreas`).
- **TNR1d3b(2026-12-22, 개정 646).** 45.2.12절 d3의 LOD 블록·점유·바뀜 추적을 구현했다(빌드·시험 전). 이 단계만으로는 지형 페이지가 빈 voxel이다(불투명도·재질·VoxelSun은 d3c).
  - 새 파일: Renderer `TerrainVoxels.h/.cpp`(`TerrainVoxelLod`·`FillTerrainVoxelLods`·`AppendTerrainVoxelBounds`·`MarkTerrainVoxelPages`), `TerrainVoxelTracker.h/.cpp`(view마다의 행 상태와 단계별 점유), `TerrainVoxelRow.h`, `TerrainVoxelChange.h`.
  - `VoxelClipmap`(36.7.3절): `Update`가 상자 목록과 함께 창 페이지마다의 점유(`windowPages`)를 받는다. 정적 층만 점유하고 `InWindowPages`가 페이지마다 알려 준다. 페이지 비용에는 겹친 칸의 삼각형을 더하고, 겹친 칸이 없으면 비어 있는 페이지라 brick을 쓰지 않는다.
  - `Renderer`: `BuildTerrainVoxelLods`(view 뒤, 그림자 앞), `TerrainVoxelLods`, `TerrainVoxelLodBlock`. `TerrainFrameElementCount`가 상한 판정과 `BuildTerrainFrame`에 같은 식을 쓴다.
  - 시험: `TerrainVoxelsTests.cpp`(새), `VoxelConeTracingTests.cpp`(`VoxelConeTracing_BrickMovesToNearerPages`·`VoxelConeTracing_BrickShortageKeepsUpdating`·`VoxelConeTracing_StalePagesTakeTurns`).
- **TNR1d3c(2026-12-22, 개정 647).** 45.2.12절 d3의 불투명도 compute·재질 묶음·VoxelSun을 구현했다(빌드·시험 전. 셰이더는 D3D12와 D3D11 컴파일만 확인했다).
  - 셰이더: `VoxelConeTracing/VoxelizeTerrain.rsf`(그룹 8 × 8, 스레드마다 LOD 칸 하나), `VoxelTriangle.rsh`, `VertexInput/TerrainHeight.rsh`. 파라미터는 `VoxelizeTerrainConstants`(루트 상수 112 byte)·`VoxelizeTerrainParameters`다.
  - Renderer: `AppendTerrainVoxelPatches`(`TerrainVoxels.h`)가 페이지와 겹치는 칸 범위 `TerrainVoxelPatch`를 subsection마다 하나씩 만들고, `TerrainVoxelsGpu.h/.cpp`의 `AddVoxelizeTerrainPass`가 조각마다 dispatch한다. pass 순서는 brick 비우기, 지형, 메시다.
  - 태양 재주입: 준비된 행이 바뀌거나 지형 voxel이 dirty가 되면 `terrainShadowChanged`가 모든 단계의 태양 radiance를 다시 주입하게 한다.
  - 시험: `TerrainVoxelPatchTests.cpp`(조각의 voxel이 정점 셰이더가 그리는 메시의 voxel과 같음, 칸 범위와 mip, VoxelSun의 voxel LOD 블록).
  - Sandbox: 장면 TX(`MaterialSceneTerrainVoxel.h/.cpp`). 지형만 있는 run은 세 단계의 opacity를 CPU 참조와 비교하고 재질 색과 법선을 본다. 바닥이 있는 run은 heightmap이 준비되기 전, 준비된 뒤, 지형 그림자를 끈 뒤의 바닥 radiance를 비교한다. 시험 머티리얼 `M_LitConstant`의 사용 대상에 `Terrain`을 더했다(TestContent를 다시 쿠킹해야 한다). 재질 pass의 GPU 시간은 빌드한 뒤 재서 적는다. 값이 프레임마다 변하는 지형 머티리얼은 다시 만들 페이지가 매 프레임 생겨 그 단계와 더 가까운 단계의 태양 radiance를 다시 주입하므로, 그 경우의 GPU 시간도 함께 잰다.
- **TNR5(2026-12-23, 개정 654).** 45.2.14절대로 구현했다(문법 검사만 함, 빌드 전).
  - 표시는 렌더러 `RenderTerrainEditorDisplays`가 행마다 갖고, 게임 쪽에서는 `TerrainEditorDisplaySender`가 준비된 표시만 보낸다. 준비를 기다리는 표시는 `RenderSceneSubsystem`의 로드 대기 수에 들어간다.
  - 머티리얼 pass의 채우기 방식은 `MaterialPassStateDesc::wireframe`이 정한다. Wireframe view와 wireframe 덧그리기가 같은 값을 쓴다.
  - 장면 TE는 view 넷(편집 Forward+, 편집 Deferred, 게임, Wireframe 보기의 편집 view)으로 판 열 개를 그린다. 그림자가 그대로인지는 벽에 드리운 그림자 픽셀로 보고, 그림자를 끈 판으로 그 픽셀이 실제 그림자인지 확인한다. 이 장면을 위해 `M_UnlitConstant`와 `M_AlphaComposite`에 `Terrain` 사용을 더했다. 지형을 카메라 앞에 세우는 배치는 장면 TB와 함께 쓰도록 `PlaceTerrainSceneUpright`로 옮겼다.
  - 시험 정정(2026-12-26, 지형 개정 279): 장면 TE의 지형은 LOD를 하나만 갖는다(`lastLodIndex` 0, `forcedLod` 0). 앞 시험은 `lastLodIndex` 2에 강제 LOD 0을 주어 렌더러가 지형을 받지 않았다.
  - 기다리는 표시(2026-12-23, 개정 656): `RenderViewResult::terrainDisplaysWaiting`은 보이는 행의 편집 표시 가운데 머티리얼을 기다려 그리지 못한 수다(`CountWaitingTerrainDisplays`). 화면을 남기는 쪽이 표시가 다 보이는지 안다. capture view를 다시 찍는 판정에는 쓰지 않는다.
  - 리뷰 반영(2026-12-23, 개정 655): 볼륨 반투명 그림자의 시전 지형을 그리기 항목이 아니라 원래 머티리얼로 고른다(투명 덧그리기가 불투명 지형을 시전자로 만들던 것). LOD별 바탕 가운데 하나가 실패하면 목록을 모두 비운다. 컴파일을 기다리는 머티리얼은 알리지 않는다. 렌더러가 표시를 할당하지 못하면 앞 표시도 없앤다. 장면 TE의 wireframe 판은 모서리가 겹친 픽셀과 가장자리 밖으로 나간 선을 받아들인다.
  - 남은 것: 지형 기록이 heightmap 접근을 한 번만 선언하려고 앞의 목록을 처음부터 찾는다(`RecordTerrainDraw`의 `declared`). heightmap이 다른 component 1,000개에 덧그리기가 둘씩 있으면 비교가 프레임마다 약 300만 번이다. TN6a에서 전체 mask 표시로 재고, 0.5 ms를 넘으면 표시 배열로 바꾼다.
- **TNR1e(2026-12-23, 개정 652).** 45.2.13절대로 구현했다(문법 검사만 함, 빌드 전).
  - 렌더러: `AppendTerrainEditorBatches`(`TerrainDraws.h/.cpp`), `RenderTerrainTable`의 `editorFlags`(행 revision을 올리지 않는다), GPU Scene 표시 bit 4–8의 외곽선 번호, `EditorPickPlan`의 지형 행 id. 결과 형식은 3이다.
  - 게임 쪽: `EditorSelectionOutlineIds.h/.cpp`(새), `RenderSceneSubsystem`이 메시·편집 요소·지형에 같은 번호표를 쓴다. 레벨 편집기는 `EditorPickResult::terrains`를 component로 바꾸고, 직접 고른 component에 `SelectedComponent`를 준다.
  - 시험: `EditorPick_CarriesTerrains`, `Renderer_TerrainEditorBatches`, `Renderer_TerrainEditorFlagsKeepRevision`, `WorldIntegration_EditorSelectionOutlineIds`, `WorldIntegration_RenderSceneEditorSelectionGroupsByActor`, `WorldIntegration_RenderSceneTerrainEditorSelection`, `LevelViewportPicking_PicksTerrain`.
  - Sandbox: 장면 TP(`MaterialSceneTerrainPick.h/.cpp`). 세운 2 × 2 지형 뒤에 벽 메시를 두고 component 하나는 구멍이 있는 `M_Masked`로 그린다. 픽셀마다 기대하는 id는 장면 깊이에서 구한다. 점·사각형 picking, 한 묶음일 때 이음매에 선이 없음, 묶음을 나누면 이음매에 선이 생김을 본다. `M_Masked`의 사용 대상에 `Terrain`을 더했다(TestContent를 다시 가져와 쿠킹해야 한다).
- **지형 그리기 기록의 접근자(2026-12-23, 개정 651).** 지형 TN5f3이다. 엔진 호스트의 장면이 그림자 캐시에 지형을 다시 그렸는지 볼 수 있도록 `RendererLaneScenes::LastFrameTerrainDraws`가 `RendererGpu`의 기록을 그대로 돌려준다. 그리는 방식은 바뀌지 않는다.
- **삽입 텍스처 내용의 번호(2026-12-23, 개정 650).** 지형 TN5e2다. 지형에 칠하면 weightmap의 id는 그대로이고 내용만 바뀐다. 그래서 `RenderMaterialDesc`와 `RenderMaterialUpdate`에 `textureContentRevision`을 더했다. 갱신에서 값이 다르면 `RenderMaterialTable`은 텍스처를 교체한 것과 같이 다룬다.
  - 값 revision이 오르고, 그림자에 영향을 주는 머티리얼(Masked, 정점 이동)은 `shadowRevision`도 오른다. 간접광 voxel은 그 component를 다시 넣는다. Opaque의 그림자 캐시는 그대로다.
  - 올리는 쪽은 WorldIntegration이다. `RenderSceneConnection::UpdateLaneTextureRegion`이 `RuntimeMaterialRenderCache::NoteLaneTextureContent`를 부르고, 다음 `Update`가 그 텍스처를 읽는 런타임 머티리얼만 다시 보낸다. 한 프레임에 여러 번 올려도 한 번이다.
  - 시험: `RenderMaterial_TextureContentRevision`, `WorldIntegration_RuntimeMaterialCacheTextures`, `WorldIntegration_RenderSceneRuntimeMaterialTextureContent`(문법 검사만 함, 빌드 전).
- **렌더 값 `holeMaterial` 없앰(2026-12-23, 개정 649).** 지형 TND-M5다. `TerrainRenderDesc`, `RenderTerrainScene`, `RenderTerrainTable`에서 칸을 뺐다. 구멍 규칙은 지형이 조합을 고를 때 적용하므로(지형 14.7.1절) 렌더러는 LOD마다 목록에서 하나를 고르기만 한다. LOD별로 다른 구멍 조합도 그릴 수 있다. 시험 `Renderer_TerrainMaterialChoice`는 Masked 머티리얼을 목록으로 넘긴다.
- **TNR1d3 리뷰 반영(2026-12-22, 개정 648).** 엔진·셰이더 결함은 없었다.
  - `TerrainVoxelLod`가 칸과 voxel 크기의 반올림 차이(상대 1e-9)를 같은 크기로 본다. 돌린 지형이 한 단계 고운 LOD를 고르지 않는다.
  - Sandbox 장면 이름을 TV에서 TX로 바꿨다(TV는 52장의 장면이 이미 쓴다). 지형만 있는 run은 네 component가 heightmap 하나를 나눠 읽고 높이 묶음을 채운다. 재질 색 비율의 하한은 0.4다(계산값이 약 0.50이라 0.5로 두면 장치마다 갈린다).
- **`Terrain` 셰이더만 있는 머티리얼(2026-12-24, 개정 659).** 산맥 장면의 첫 실행에서 찾은 결함이다. 머티리얼 판정이 `StaticMesh` 셰이더를 늘 요구해, 메시 정점 입력을 뺀 지형 조합 머티리얼이 모두 `Incomplete`로 떨어지고 지형이 엔진 기본 머티리얼로 그려졌다. 45.2.12절의 규칙대로 고쳤다. 시험: `RenderMaterial_TerrainOnlyShaders`, `Renderer_TerrainDrawsTerrainOnlyMaterial`.
