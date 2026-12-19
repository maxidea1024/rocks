# 렌더러(Renderer) 설계 — 48. sparse volume texture 설계

[목차](README.ko.md)

## 48. sparse volume texture 설계(2026-12-19, 개정 497 — 장 신설·SVT1 세부, 개정 498 — SVT2 세부·형식 함수를 GraphicsTypes로)

UE sparse volume texture(SVT)를 들인다. 47.2절(HV 결정)이 "SVT는 별도 설계 장으로 둔다(쿠킹·가져오기는 에셋 빌드 세션 몫을 그 장이 나눈다)"고 정했다. 이 장은 범위·결정·단계를 정한다. 단계마다 세부(식·시험)는 구현 전에 덧붙인다(40·44·47장과 같다). HV의 SVT 소비(HV8)는 47장에 남고, 이 장의 SVT1–SVT6 뒤에 온다.

- 경로 약어: **E/** = `Engine/Source/Runtime/Engine`, **R/** = `Engine/Source/Runtime/Renderer/Private`, **S/** = `Engine/Shaders/Private`, **Ed/** = `Engine/Source/Editor/SparseVolumeTexture`(UE 5.8 로컬 클론).
- Rocks 이름과 UE 이름의 대응은 48.2절 테이블에만 둔다.

### 48.1 UE 구조

1. **에셋 계층**(E/Classes/SparseVolumeTexture/SparseVolumeTexture.h).
   - `USparseVolumeTexture`(추상 — 해상도·프레임 수·mip 수·프레임 변환·속성 형식 둘·fallback 값 둘·주소 모드 셋), `UStreamableSparseVolumeTexture`(프레임 배열 `Frames`·`StreamingPoolSizeFactor` 3·`NumberOfPrefetchFrames` 3·`PrefetchPercentageStepSize` 20·`PrefetchPercentageBias` 20), 그 아래 `UStaticSparseVolumeTexture`(프레임 1)·`UAnimatedSparseVolumeTexture`(프레임 N, 미리보기 프레임).
   - `USparseVolumeTextureFrame`: 프레임 하나(Owner·FrameIndex·Transform·`FResources`·render 자원). 머티리얼 파라미터에는 프레임 객체가 들어간다(재생 중인 컴포넌트가 매 tick 바꿔 넣는다).
   - 텍스처 계층(`UTexture`) 밖의 `UObject`다. 주소 모드 기본은 Wrap이다.
2. **데이터 모델**(같은 헤더 :14–180).
   - tile 16³ voxel, 테두리 1(주소 모드로 채운 이웃 voxel), 덧댄 tile 18³. tile 하나가 page 하나다.
   - `FHeader`: 가상 해상도·AABB(voxel), page table 해상도·AABB(page, mip 0은 2의 거듭제곱으로 올림), 속성 형식 A·B(`PF_Unknown`이면 없음), fallback 값 A·B.
   - `FPageTopology`: mip마다 (page 시작, page 수), page마다 page table 좌표(11|11|10 bit)·tile index·부모 page index. 맨 위 mip은 page 1개(root)다.
   - `FTileStreamingMetaData`: tile마다 데이터 offset(prefix sum N+1)·A voxel 수. root tile(맨 위 mip)은 항상 상주하고 `RootData`에, 나머지 mip은 `StreamableMipLevels` bulk에 둔다.
   - tile 압축: 덧댄 tile의 voxel마다 occupancy bit(fallback과 같으면 0)와 0이 아닌 voxel만 차례로 담는다(`CompressTiles`).
   - 지원 형식(SparseVolumeTextureUtility.cpp:178–199): R8·G8·R8G8·R8G8B8A8·B8G8R8A8·R16F·G16R16F·FloatRGBA·R32_FLOAT·G32R32F·A32B32G32R32F·A2B10G10R10·FloatR11G11B10.
3. **빌드**(E/Private/SparseVolumeTexture/SparseVolumeTextureData.cpp).
   - 입력은 voxel 방문자(`ITextureDataProvider` — 좌표·속성·성분·값) 또는 dense 배열(`CreateFromDense`)이다. voxel 값이 fallback과 다르면(양자화한 바이트 비교) 그 page를 할당한다(:70, :246–252).
   - mip(:438–575): page table 해상도가 1이 될 때까지. 아래 mip의 2×2×2 page 중 하나라도 할당됐으면 할당하고, voxel은 아래 mip 8개의 평균(fallback 포함 `Load`)이다.
   - 테두리(:576): 이웃 voxel을 주소 모드(Clamp·Wrap·Mirror)로 읽어 채운다.
   - 파생 데이터(`FDerivedTextureData`): 모든 mip의 page를 한 줄로(mip 순서), tile을 한 줄로, root tile을 0번에 둔다. 애니메이션은 모든 프레임이 같은 전역 mip 수(`UpdatePageTableFromGlobalNumMipLevels`)를 쓴다.
4. **GPU 자원**(SparseVolumeTextureStreamingManager.cpp:618–835, SparseVolumeTextureTileDataTexture.cpp).
   - page table: 프레임마다 `R32_UINT` 3D 텍스처(mip 포함), 0으로 지운다. 항목 = 물리 tile 좌표 x|y<<8|z<<16 | 그 tile의 실제 mip<<24다. 0은 null tile(fallback 값)이다.
   - tile 데이터 텍스처: SVT 하나에 A·B 3D 텍스처 한 쌍(프레임이 공유). 용량 = root tile 수 + ⌈clamp(`StreamingPoolSizeFactor`, 1, 프레임 수) × 프레임 최대 tile 수⌉(최소 1). tile 단위 해상도는 용량을 담는 가장 작은 정육면체에서 Z·Y·X 순으로 줄인다(`GetVolumeResolutionInTiles`). 좌표는 축마다 8 bit다. 0번 slot은 null tile이다.
   - 올리기 CS(S/SparseVolumeTexture/UpdateSparseVolumeTexture.usf): tile당 group 64, occupancy bit prefix sum으로 압축 voxel을 풀어 덧댄 tile에 쓰고 빈 voxel은 fallback이다. page table 고치기 CS는 (좌표 11|11|10, 값) 목록을 쓴다.
5. **스트리밍**(`UE::SVT::IStreamingManager` — ISparseVolumeTextureStreamingManager.h, StreamingManager.cpp, StreamingInstance.cpp).
   - 요청: (SVT, instance 키, 프레임 속도, 프레임(실수), mip(실수), 플래그 Blocking·HasFrameRate). instance는 재생 맥락 하나(컴포넌트 등)이고 `InstanceCleanupThreshold` 5번 갱신 동안 요청이 없으면 지운다.
   - 미리 받기(:303–321): 재생 중이면 앞뒤 `NumberOfPrefetchFrames` 프레임도 요청하고, 거리 i마다 mip 비율 = clamp(1 − |i|·step + (i≠0 ? bias : 0), 0, 1)이다. blocking이면 미리 받기를 하지 않는다.
   - 대역 제한(:923–964): instance마다 요청 대역(프레임 속도 × mip별 크기)을 합해 `BandwidthLimit`(512 MiB/s)를 넘으면 같은 비율로 줄이고, 줄인 대역에 맞는 가장 낮은 mip(실수)을 instance에 둔다. blocking 요청은 대역에서 빼고 제한도 받지 않는다.
   - 거르기(:966–1132): 위 mip부터 요청 mip까지 page를 모아 tile 범위(연속 index, `RequestSize` 상한)로 만든다. 실수 mip의 소수부는 그 mip page의 앞쪽 일부(⌈수 × (1 − frac)⌉)만 받는다.
   - tile 할당(`FTileAllocator` — StreamingManager.h:49–90): slot마다 (프레임, tile index, 잠금)과 우선순위 heap이다. 오래 안 쓴 slot부터 다시 쓰고(갱신 번호 + 여유), root tile은 잠근다. 쫓겨난 tile의 page는 page table에서 부모 tile로 되돌린다.
   - 설치·page table 고치기(:1399–1825): IO가 끝난 요청만 올리기 CS로 올리고 page table을 고친다. 비동기 갱신(`BeginAsyncUpdate`·`EndAsyncUpdate`)이 렌더 그래프 안에서 돈다.
6. **셰이더 표본**(S/SparseVolumeTexture/SparseVolumeTextureCommon.ush).
   - uniform 두 `uint4`: Packed0 = page 해상도 xyz(float bit)·page table offset(11|11|10), Packed1 = tile 데이터 texel 크기 xyz(float bit)·프레임 index(16)|상주 최고 mip(16).
   - 주소 모드: Wrap = frac, Mirror = 삼각파, Clamp = [0, 1 − 1/65536].
   - mip 계산: voxel 단위 미분 길이의 log2 + bias(소프트웨어 선형 mip 필터가 기본이라 noise 0).
   - page table 읽기: mip을 [0, 상주 최고]로 자르고, 항목의 실제 mip이 요청 mip보다 높으면(아직 안 온 tile) 좌표를 2^(차이)로 나눠 부모 tile을 읽는다. 물리 좌표 = tile 좌표 × 18 + frac × 16 + 1.
   - 두 mip 표본의 선형 보간(`SPARSE_VOLUME_TEXTURE_SOFTWARE_LINEAR_MIP_FILTERING` 1).
7. **머티리얼**(E/Public/Materials/MaterialExpressionSparseVolumeTexture*.h, MaterialExpressions.cpp:22212–, HLSLMaterialTranslator.cpp:15906–16040).
   - 노드 넷(Object·ObjectParameter·Sample·SampleParameter). Sample 출력은 `Attributes A`·`Attributes B`(float4 둘)다.
   - 좌표 기본값 = (로컬 위치 − 로컬 bounds 최소) ÷ bounds 크기. mip은 MipLevel·MipBias·Derivative 방식이고 기본은 `ConstMipValue`다.
   - 머티리얼 uniform에 SVT마다 packed uniform 두 칸과 page table·tile A·B 텍스처 자리가 생긴다.
8. **소비자.**
   - HV 컴포넌트(E/Private/Components/HeterogeneousVolumeComponent.cpp:640–700): 머티리얼의 첫 SVT 파라미터를 찾아 매 tick `Frame += Δt × FrameRate`(재생 중), 반복이면 [Start, End]로 감고 아니면 자른다. `GetOptimalStreamingMipLevel`로 mip을 구해 요청하고 프레임 객체를 MID 파라미터에 넣는다. 해상도·프레임 변환이 바뀌면 render 상태를 고친다.
   - 최적 mip(SparseVolumeTexture.cpp:985–1017): view마다 픽셀 폭 = 1 ÷ (화면 크기 × 0.5), 거리 = max(1, |view − 중심| − 반폭의 길이), 덮는 픽셀 = 2·최대 반폭 ÷ (거리 × 픽셀 폭), mip = clamp(log2(최소 해상도 ÷ 덮는 픽셀) + bias + `RequestMipBias`, 0, mip 수 − 1), view 중 최소다.
   - `UAnimatedSparseVolumeTextureController`(Time·재생·FrameRate 24·MipLevel·blocking — 두 프레임 보간 받기), SVT 보기 컴포넌트(R/SparseVolumeTexture/SparseVolumeTextureViewer*)·스트리밍 시각화(SparseVolumeTextureStreamingVisualize), Niagara SVT data interface.
9. **CVar**: `r.SparseVolumeTexture`, `….Streaming.ForceBlockingRequests`·`AsyncThread`·`EmptyPhysicalTileTextures`·`PrintMemoryStats`·`LogVerbosity`·`MaxPendingRequests`·`RequestSize`·`BandwidthLimit`·`InstanceCleanupThreshold`·`RequestMipBias`·`AsyncCompute`·`UseReservedResources`·`ReservedResourcesMemoryLimit`·`InstanceWindowSize`·`ForceEstimateFrameRate`·`RequestSizeGranularity`, `RemoteDDCBehavior`·`DDCChunkSize`.
10. **가져오기**(Ed/ — OpenVDB, 에디터 전용).
    - OpenVDB 파일(또는 번호 붙은 시퀀스)의 grid를 고르고 속성 A·B의 성분 넷마다 (grid, 성분)을 대응시킨다. 속성 형식은 Unorm8·Float16·Float32 중 하나다(`OpenVDBImportOptions.h`).
    - 시퀀스는 animated, 하나는 static SVT가 된다. grid 변환이 프레임 변환이 된다. Interchange 경로(SVT factory·pipeline)도 같은 결과를 만든다.

### 48.2 대응

| Rocks | UE |
|---|---|
| `SparseVolumeTexture`(추상)·`StaticSparseVolumeTexture`·`AnimatedSparseVolumeTexture` | `USparseVolumeTexture`·`UStreamableSparseVolumeTexture`·`UStaticSparseVolumeTexture`·`UAnimatedSparseVolumeTexture` |
| `SparseVolumeTextureFrame` | `USparseVolumeTextureFrame` |
| `SparseVolumeTextureHeader`·`…PageTopology`·`…TileStreamingInfo`·`…FrameData` | `UE::SVT::FHeader`·`FPageTopology`·`FTileStreamingMetaData`·`FResources` |
| `SparseVolumeTextureBuilder`(TextureTools) | `UE::SVT::FTextureData`·`FDerivedTextureData` |
| `SparseVolumeTextureStreaming`(Renderer) | `UE::SVT::FStreamingManager` |
| `SparseVolumeTextureController` | `UAnimatedSparseVolumeTextureController` |
| `SparseVolumeTextureViewerComponent` | `USparseVolumeTextureViewerComponent` |
| `SparseVolumeTextureCommon.rsh` | `SparseVolumeTextureCommon.ush` |

### 48.3 Rocks 결정(권장안)

- **D1 범위.** UE SVT 전체(에셋 셋·빌드·tile 압축·GPU page table·스트리밍·대역 제한·미리 받기·셰이더 표본·머티리얼 노드 넷·컨트롤러·보기 컴포넌트·시각화·OpenVDB 가져오기)를 들인다. 축소하지 않는다.
- **D2 모듈.**
  - 에셋 객체와 쿠킹 데이터 타입: Texture 모듈(`Texture/SparseVolumeTexture.h`). Texture 계층 밖의 에셋 객체다(UE와 같다).
  - 빌더(provider·dense → page·mip·테두리·파생·tile 압축): Developer/TextureTools. 쿠커와 시험이 함께 쓴다.
  - GPU 자원·스트리밍·올리기 CS·page table 고치기: Renderer. UE는 RHI 때문에 Engine에 두지만 Rocks는 GPU 자원을 렌더러가 가진다.
  - 셰이더 include: `Engine/Shaders/Private/SparseVolumeTexture/SparseVolumeTextureCommon.rsh`.
- **D3 세션 몫.**
  - 이 세션(렌더): SVT1 데이터 모델·빌더, SVT2 GPU 자원, SVT3 스트리밍, SVT4 셰이더 표본·머티리얼 binding, SVT6 컨트롤러·보기·시각화, HV8.
  - 에셋 빌드 세션: SVT5 쿠킹 단계(빌더 호출·bulk 기록·파생 캐시)와 OpenVDB 가져오기(외부 lib OpenVDB를 ThirdParty에 — 에디터·쿠커 전용, 런타임에 들어가지 않음)·가져오기 창. 빌더 자체는 이 세션이 SVT1에서 먼저 만들어 시험이 쿠킹을 기다리지 않게 한다.
  - 머티리얼 세션: `MPQ-SparseVolumeTexture` 풀기 — 노드 넷 lowering(SVT4가 정한 include 함수·uniform 자리를 부른다). SVT4 세부가 정해지면 알린다.
- **D4 형식 값.** tile 16·테두리 1·덧댄 18, page table 항목 bit 배치, packed uniform 배치, 지원 형식 목록을 UE와 같게 둔다. 쿠킹 데이터에 형식 판(version)을 둔다.
- **D5 스트리밍은 텍스처 스트리밍과 따로.** UE처럼 SVT 전용 관리자를 둔다(tile 단위·프레임 단위라 mip 교체 전략과 다르다). 대신 TextureStreaming 문서의 규칙을 따른다.
  - 계획 층(요청 모으기·미리 받기·대역·거르기·tile 할당)은 CPU 전용·결정적이고 가짜 IO로 시험한다.
  - IO·올리기는 완료 이벤트로 진행한다(sleep 폴링·시간 초과 금지).
  - 대역 계산의 시간은 요청에 실린 프레임 속도와 갱신마다 명시로 받은 Δt만 쓴다(벽시계를 읽지 않는다).
- **D6 IO.** root tile은 프레임 데이터에 함께 싣고(로드 때 상주), 나머지 mip은 에셋 bulk payload로 둔다. 읽기는 AssetRuntime의 비동기 bulk 읽기를 쓴다. UE의 DDC chunk 스트리밍(에디터)은 Rocks 파생 캐시가 쿠킹 결과를 주므로 따로 두지 않는다.
- **D7 reserved resource.** `UseReservedResources`(tiled 3D 텍스처)는 장치 기능이 있을 때만 켜는 선택지다. 1차는 일반 3D 텍스처이고, 기능 질의가 생기면 같은 단계에 붙인다(조용한 대체 금지 — 켜려 했는데 기능이 없으면 Warning 한 번).
- **D8 backend.** D3D11·D3D12·Vulkan·GL ES 3.2가 같은 경로다. 3D UAV 쓰기·`R32_UINT` 3D 표본이 필요하고, 없는 장치에서는 SVT를 `r.SparseVolumeTexture` 0처럼 끄고 머티리얼은 fallback 값을 낸다(Warning 한 번).
- **D9 소비자 순서.** HV8(47장) → 컨트롤러·보기 컴포넌트(SVT6) → Plume SVT data interface(Plume 후속 — Plume 스펙에 요청으로 남긴다).

### 48.4 단계

| 단계 | 내용 | 몫 | 선행 |
|---|---|---|---|
| SVT1 | 데이터 타입·직렬화(Texture), 빌더: provider·dense 입력, fallback 판정, page 할당, mip, 테두리(주소 모드 셋), 파생 데이터, tile 압축·풀기, CPU `Load` | 렌더 | — |
| SVT2 | GPU 자원: 프레임별 page table(mip 포함)·SVT별 tile 데이터 A·B·null tile·root tile 올리기, 올리기 CS·page table 고치기 CS | 렌더 | SVT1 |
| SVT3 | 스트리밍: 요청·instance·미리 받기·대역 제한·거르기·tile 할당(LRU·잠금)·쫓아낼 때 부모 되돌리기·IO 완료 설치·blocking·CVar | 렌더 | SVT2 |
| SVT4 | 셰이더 표본 include(주소 모드·mip 계산·page table 읽기·두 mip 보간)와 머티리얼 binding 자리(packed uniform 둘·텍스처 셋), 머티리얼 세션에 lowering 알림 | 렌더(+머티리얼) | SVT2 |
| SVT5 | 쿠킹 단계·OpenVDB 가져오기·가져오기 창·시퀀스 | 에셋 빌드 | SVT1 |
| SVT6 | 컨트롤러(재생·두 프레임 보간 받기)·최적 mip 식·보기 컴포넌트·스트리밍 시각화 | 렌더 | SVT3·SVT4 |
| HV8 | 47.3절 HV8 | 렌더 | SVT3·SVT4 |

SVT5가 늦어도 SVT1 빌더로 만든 시험 SVT로 SVT2–SVT4·HV8을 진행한다.

### 48.5 완료 기준

- (a) 빌더: dense 입력 → mip 0 `Load`가 원본 voxel과 바이트 같음. fallback과 같은 page는 할당되지 않음. mip k의 voxel = mip k−1 8개 평균. 테두리가 주소 모드 셋 모두에서 이웃 voxel과 같음. 압축·풀기 왕복이 무손실.
- (b) 직렬화 왕복이 같음, 형식 판이 다르면 CorruptData.
- (c) GPU: root만 상주일 때와 모든 mip 상주일 때, GPU 표본 readback이 CPU `Load`(mip 고정·점 필터)와 같음(4 backend).
- (d) 스트리밍(가짜 IO): 요청 mip이 정해진 갱신 수 안에 상주, 용량 넘으면 오래 안 쓴 tile부터 쫓겨나고 page table이 부모를 가리킴, 대역 제한이 mip을 올림, blocking 요청은 같은 프레임에 상주, 미리 받기 비율 식이 UE와 같음.
- (e) 머티리얼: SVT Sample 노드가 컴파일되고 결과가 CPU 표본과 같음(머티리얼 세션 lowering 뒤).
- (f) HV: 47.4절 (e).

### 48.6 다른 문서에 미치는 것

- 47장: HV8 선행을 "48장 SVT3·SVT4"로 읽는다.
- MaterialSystem 19.4.1절 `MPQ-SparseVolumeTexture`: SVT4가 자원 종류·binding을 정한다(머티리얼 세션이 고친다).
- TextureStreaming: SVT는 그 문서의 대상 종류 밖이고 D5 규칙만 공유한다.
- Plume: SVT data interface 요청(D9).

### 48.7 SVT1 세부(개정 497)

1. **상수·voxel 함수**(Texture 모듈 `Texture/SparseVolumeTextureData.h`).
   - `SparseVolumeTileSize` 16, `SparseVolumeTileBorder` 1, `SparseVolumeTilePaddedSize` 18, `SparseVolumeVoxelsPerPaddedTile` 5832, `SparseVolumeOccupancyWordsPerPaddedTile` 183(⌈5832/32⌉), `SparseVolumeMaxPageTableDim` 2048, `SparseVolumeMaxResourceBytes` 2 GiB(UE SparseVolumeTextureUtility.h:14–19).
   - 형식 대응(UE → Rocks): R8·G8 → `R8Unorm`, R8G8 → `RG8Unorm`, R8G8B8A8 → `RGBA8Unorm`, B8G8R8A8 → `BGRA8Unorm`, R16F → `R16Float`, G16R16F → `RG16Float`, FloatRGBA → `RGBA16Float`, R32_FLOAT → `R32Float`, G32R32F → `RG32Float`, A32B32G32R32F → `RGBA32Float`, A2B10G10R10 → `RGB10A2Unorm`, FloatR11G11B10 → `RG11B10Ufloat`. `IsSparseVolumeTextureFormat`는 이것과 `Unknown`(속성 없음)만 참이다.
   - `ReadSparseVolumeVoxel`·`WriteSparseVolumeVoxel`(성분 하나 또는 전부): UE 양자화 그대로다(unorm은 clamp 뒤 × 최대값 버림, half는 `Float16::FromFloat`, RG11B10은 half bit를 잘라 넣음). **정정**: 묶음 형식(RGB10A2·RG11B10)은 쓰기 전에 그 성분 bit를 지운다(UE는 OR만 해서 fallback으로 채운 voxel을 덮어쓸 때 bit가 섞인다 — Utility.cpp:150–166).
   - `PackSparseVolumePageCoord`(11|11|10)·`PackSparseVolumeTileCoord`(8|8|8)와 풀기.
2. **쿠킹 데이터**(같은 헤더, 리플렉션 struct — 저장 형식).
   - `SparseVolumeTextureHeader`: `virtualResolution`·`virtualAabbMin`·`virtualAabbMax`·`pageTableResolution`·`pageTableAabbMin`·`pageTableAabbMax`(IntVec3), `formatA`·`formatB`(PixelFormat 번호 uint8 — TexturePlatformData와 같다), `fallbackA`·`fallbackB`(Vec4).
     - `MakeSparseVolumeTextureHeader`(UE FHeader 생성자 — page AABB는 voxel AABB ÷ 16 올림, 해상도는 축마다 2의 거듭제곱으로 올림), `AlignSparseVolumeTextureHeader(header, globalMipCount)`(UE UpdatePageTableFromGlobalNumMipLevels — 최소를 2^(mip 수 − 1) 배수로 내림), `ValidateSparseVolumeTextureHeader`(형식·page table 축 ≤ 2048·크기 ≤ 2 GiB, 아니면 InvalidArgument), `SparseVolumeTextureMipCount(aabbMin, aabbMax)`.
   - `SparseVolumeTextureMipPages`(pageOffset·pageCount), `SparseVolumeTexturePageTopology`(mips·pageCoords·tileIndices·parentIndices — root의 부모는 `SparseVolumeNoParent` 0xFFFFFFFF).
   - `SparseVolumeTextureTileStreaming`(tileDataOffsets N+1·voxelCountsA·firstStreamingTile)와 `SparseVolumeTextureTileLayout(streaming, tile, bytesA, bytesB)`(UE GetTileInfo — occupancy A·B, voxel A·B의 offset·크기·수, streaming tile의 offset은 root 크기를 뺀 값).
   - `SparseVolumeTextureFrameData`: header·mipCount·topology·streaming·`rootData`(Array<uint8>)·`streamableMips`(BulkDataRef)·`streamableBytes`(uint64)·`transform`(Transform3d — UE 프레임 FTransform). `ValidateSparseVolumeTextureFrame`이 배열 길이·offset 단조·root page 규칙(맨 위 mip page ≤ 1, offset 0, tile 0)·page tile index 범위를 보고, 어긋나면 CorruptData다.
3. **에셋 클래스**(`Texture/SparseVolumeTexture.h`).
   - `SparseVolumeTexture`(추상, Asset 파생): `volumeResolution`·`mipCount`·`formatA`·`formatB`·`fallbackA`·`fallbackB`·`addressX`·`addressY`·`addressZ`(TextureAddress, 기본 Wrap — Border는 빌드가 InvalidArgument)·`streamingPoolSizeFactor` 3·`prefetchFrameCount` 3·`prefetchPercentageStepSize` 20·`prefetchPercentageBias` 20·`frames`(Array<SparseVolumeTextureFrameData>). UE 기본값 그대로다.
   - `StaticSparseVolumeTexture`(프레임 1)·`AnimatedSparseVolumeTexture`(EditorOnly `previewFrameIndex`) — 구체 클래스.
   - **UE와 다른 점**: 프레임 객체(`USparseVolumeTextureFrame`)를 두지 않고 프레임은 에셋 안의 struct 배열이다. 머티리얼 파라미터는 SVT 에셋을 가리키고, 소비자가 (에셋, 프레임 index)를 렌더러에 준다(HV8·SVT6). 48.2절 대응표의 프레임 행은 "`SparseVolumeTextureFrameData`(에셋 안 struct)"로 읽는다. 에디터 원본(가져온 voxel)·`bLocalDDCOnly`·가져오기 데이터는 SVT5가 더한다.
4. **빌더**(TextureTools `TextureTools/SparseVolumeTextureBuild.h`).
   - `SparseVolumeTextureSource`(UE FTextureData — header·양자화 fallback 둘·mip별 dense page table·덧댄 tile 데이터 A·B·tile 수)와 `SparseVolumeTextureCreateInfo`(voxel AABB·형식 둘·fallback 둘).
   - `CreateSparseVolumeTextureSource(createInfo, provider)`: provider는 (좌표, 속성, 성분, 값)을 두 번 방문한다(UE IteratePhysicalSource). 값이 fallback 성분과 다르면 그 page를 할당하고(선형 필터용 3×3 확장은 UE 기본 0이라 하지 않는다), tile을 fallback으로 채운 뒤 voxel을 쓴다.
   - `CreateSparseVolumeTextureSourceFromDense(createInfo, a, b)`: voxel AABB 크기의 dense 배열(x가 가장 빠름, 형식 바이트)에서 fallback과 바이트가 다른 page를 할당한다(UE CreateFromDense).
   - `LoadSparseVolumeTextureVoxel(source, coord, mip, attribute, addressing)`(UE Load — 주소 모드를 mip 해상도로 적용, 없는 page는 양자화 fallback).
   - `BuildSparseVolumeTextureFrame(source, addressing, globalMipCount, out frame, out streamable)`: page AABB 맞춤 → mip 0 테두리 → mip(위 2×2×2 page 중 할당된 것이 있으면 할당, voxel = 아래 mip 8개 평균, 테두리) → 파생(위 mip부터 page를 한 줄로, 같은 tile 바이트는 하나로 합침 — UE CityHash 대신 SipHash 후 바이트 비교로 충돌까지 거른다) → topology → tile 압축(root 0번 tile은 `rootData`, 나머지는 streamable 바이트).
   - `DecompressSparseVolumeTextureTile(frame, root, streamable, tile, attribute, out padded)`: 압축 tile 하나를 덧댄 18³ voxel 바이트로 푼다(올리기 CS의 CPU 거울 — SVT2 대조 기준).
5. **시험.**
   - Texture: 형식 표·voxel 읽기/쓰기 왕복(형식 13개, 묶음 형식 덮어쓰기)·좌표 묶음·header 식(AABB 올림·맞춤·mip 수·검증 오류)·tile layout·frame 검증(CorruptData 경우별)·등록 형태와 기본값.
   - TextureTools: 48.5절 (a) 전부(dense·provider 같은 결과, mip 0 바이트 같음, fallback page 미할당, mip 평균, 테두리 주소 모드 셋, 같은 tile 합침과 충돌 아님, 압축·풀기 왕복, root·streamable 나눔).

### 48.8 SVT2 세부(개정 498)

UE 대응: StreamingManager.cpp:618–835(추가·root 올리기)·:1680–1825(page table 항목), SparseVolumeTextureTileDataTexture.cpp(용량·해상도), UpdateSparseVolumeTexture.usf, SparseVolumeTexture.cpp:870(packed uniform).

1. **형식 함수를 GraphicsTypes로**(SVT1 정리). 렌더러는 Texture 모듈에 의존하지 않으므로(RenderData의 중립 desc만 받는다) 반사가 없는 형식 지식을 `GraphicsTypes/SparseVolumeTextureFormat.h`로 옮겨 쿠커·빌더·렌더러가 같이 쓴다: 상수, `IsSparseVolumeTextureFormat`·`SparseVolumeVoxelBytes`·`Read/WriteSparseVolumeVoxel`, 좌표 묶기·풀기, tile layout(`SparseVolumeTileLayoutOf(tileDataOffsets, voxelCountsA, firstStreamingTile, tile, bytesA, bytesB)` — span 인자), `SparseVolumeRootTileBytes(tileDataOffsets, firstStreamingTile)`, `SparseVolumeTileCount(tileDataOffsets)`. Texture 헤더는 반사 struct와 그것을 받는 얇은 overload만 남는다. 시험도 GraphicsTypes로 옮긴다.
2. **RenderData**(`RenderData/RenderSparseVolumeTextureDesc.h`, id는 `RenderIds.h`).
   - `RenderSparseVolumeTextureId`(slot + generation — 렌더러 전역 표, 장면들이 같이 쓴다. 머티리얼 id와 같은 규칙).
   - `RenderSparseVolumeTextureFrameDesc`: `pageTableResolution`·`pageTableAabbMin`(IntVec3), `mipCount`, `mips`(Span<const RenderSparseVolumeMipPages{pageOffset, pageCount}>), `pageCoords`·`tileIndices`·`parentIndices`·`tileDataOffsets`(Span<const uint32>), `voxelCountsA`(Span<const uint16>), `firstStreamingTile`, `rootData`(Span<const uint8>), `streamable`(Span<const uint8> — `AllMips`일 때만, 아래).
   - `RenderSparseVolumeTextureDesc`: `volumeResolution`(IntVec3 — 프레임 AABB 합집합, packed uniform용), `formatA`·`formatB`(PixelFormat), `fallbackA`·`fallbackB`(Vec4 — 양자화 전 값, 렌더러가 양자화한다), `streamingPoolSizeFactor`(float), `residency`(`RootOnly` 기본 — UE와 같다, `AllMips` — 모든 tile을 추가 때 올린다: 시험·에디터 미리보기, SVT3 전까지 유일한 전체 상주 경로), `frames`(Span).
   - `SceneChangeList`: `sparseVolumeTextureAdds`(머티리얼 추가 앞 — 머티리얼이 같은 packet의 SVT를 가리킬 수 있다)·`sparseVolumeTextureRemoves`(머티리얼 제거 뒤). 값 교체는 없다(UE도 다시 만든다 — 제거 + 추가). span은 packet arena이고 렌더러가 복사한다.
3. **검사.** 렌더러는 메모리 안전에 필요한 것만 본다(쿠킹 데이터 전체 검증은 다리 층이 Texture `ValidateSparseVolumeTextureFrame`으로 먼저 한다): 형식이 SVT 형식이고 둘 중 하나는 있음, 배열 길이, mip 범위가 연속이고 맨 위 mip page ≤ 1(있으면 page 0·tile 0), page의 tile·부모 index 범위, tileDataOffsets 단조·마지막 offset = root 크기 + streamable 크기, rootData 크기 = root tile 크기, `AllMips`면 streamable 크기 = 마지막 offset − root 크기, page table 축 ≤ 2048, mip 수 1..12. 어긋나면 그 SVT를 만들지 않고 Warning 한 번(id별), binding 조회는 없음이다.
4. **형식·장치 능력.**
   - tile 텍스처 형식은 속성 형식과 같고 `BGRA8Unorm`만 `RGBA8Unorm`이다(SPIR-V image 형식에 bgra8이 없다 — 올리기 CS가 풀어 쓰므로 표본 값은 같다).
   - tile 텍스처는 `Texture3D | Filterable | StorageWrite`, page table(`R32Uint`)은 `Texture3D | StorageWrite`가 필요하다(`device.GetPixelFormatCaps`). 없으면 그 SVT를 만들지 않고 Warning 한 번이다(D8 — 조용한 대체 없음, 소비자는 binding 없음을 fallback 값으로 처리한다 — SVT4).
   - 올리기 CS 쓰기 형식 퍼뮤테이션 `SPARSE_VOLUME_TEXTURE_UPLOAD_FORMAT` 11개(r8·rg8·rgba8·r16f·rg16f·rgba16f·r32f·rg32f·rgba32f·rgb10a2·r11g11b10f — `ROCKS_IMAGE_FORMAT` DXC 철자). GLES는 core image 형식(rgba8·rgba16f·rgba32f·r32f)만 컴파일한다(나머지 형식은 GLES 장치가 StorageWrite를 내지 않는다).
   - CVar `r.SparseVolumeTexture`(기본 1, 0이면 추가를 받아 두기만 하고 GPU 자원을 만들지 않는다 — binding 없음).
5. **tile 풀**(Renderer `Renderer/SparseVolumeTextureGpu.h` — CPU 함수는 시험 가능하게 공개).
   - `SparseVolumeTileCapacity(rootTiles, maxFrameTiles, frameCount, poolSizeFactor)` = max(1, root 수 + ⌈(프레임 ≤ 1이면 1, 아니면 clamp(f, 1, 프레임 수)) × 프레임 최대 tile 수⌉)(UE :707–708). `AllMips`는 1 + 모든 프레임 tile 합이다(null tile + 전부).
   - `SparseVolumeTileTextureResolution(capacity, maxVoxelBytes)`: UE `GetVolumeResolutionInTiles`(가장 작은 정육면체 → Z·Y·X 순 줄이기)이고, 축 × 18 > 2048이거나 크기 > 2 GiB면 UE `GetLargestPossibleVolumeResolutionInTiles`로 줄이고 Warning이다. `AllMips`가 줄어들면 담을 수 없으므로 그 SVT를 만들지 않는다(Warning). reserved resource(D7)는 SVT3 뒤 선택지다.
   - slot 번호 = x + y·rx + z·rx·ry, tile 좌표 묶음 8|8|8. slot 0은 null tile이다. SVT2 배치: slot 0 null, 그 뒤 프레임 순 root tile, `AllMips`면 그 뒤 프레임 순·tile 순. SVT3가 LRU 할당자로 바꾸되 이 초기 배치는 유지한다.
6. **page table**(프레임마다).
   - `R32Uint` Texture3D, 크기 max(1, pageTableResolution), mip 수 = 프레임 mip 수. 만들 때 모든 mip을 0으로 지운다(`ClearWritableCompute` r32ui 3D).
   - 항목 = tile slot 좌표(8|8|8) | mip << 24, 0 = null tile(fallback). 빌더가 할당하지 않은 page는 topology에 없으므로 늘 0이다.
   - `BuildSparseVolumePageTableUpdates(frame, residentTiles, tileSlots, residentPages(in/out), out updates)`(UE :1680–1825 그대로): 새 상주 page = (부모 없음 또는 부모 상주) 그리고 tile 상주. 갱신 대상 = 상주가 바뀐 page + 그 자손 중 상주 아닌 page. 항목: 상주면 자기 slot | 자기 mip << 24, 아니면 가장 가까운 상주 조상 slot | 그 조상 mip << 24. 결과는 mip별 (page table 좌표 11|11|10, 항목) 목록이다(위 mip부터).
7. **올리기 묶음**(`SparseVolumeTileUploadBatch` — CPU 묶기, 시험 가능).
   - tile마다 대상 slot 좌표(8|8|8). 속성마다 occupancy word(tile당 183, 묶음 끝에 0 word 하나 — CS가 마지막 64 voxel에서 word 183을 읽는다, UE는 다음 tile·버퍼 밖을 읽는다), tile 데이터 시작 voxel index, voxel 바이트(속성 형식 그대로 이어 붙이고 끝을 4 byte로 채움).
   - null tile은 occupancy 0·voxel 0개 tile로 첫 묶음 맨 앞에 넣는다(UE와 같다).
   - 버퍼는 모두 raw(ByteAddressBuffer)다. UE는 voxel을 typed buffer(`Buffer<float4>`)로 읽지만 GLES·Vulkan의 texel buffer 형식이 RGB10A2·RG11B10·BGRA8 등을 보장하지 않으므로 CS가 속성 형식 번호로 바이트를 푼다(1·2 byte voxel은 담은 word를 읽어 자른다). 푼 값은 `ReadSparseVolumeVoxel`과 같다.
8. **CS**(`Engine/Shaders/Private/SparseVolumeTexture/UpdateSparseVolumeTexture.rsf`, 엔진 CS).
   - `SparseVolumeTextureUploadTilesCompute`(64 thread, group당 tile 하나, group 수 = min(tile 수, 65535)이고 넘으면 group이 tile을 건너 돈다): UE `CopyToTileDataTexture`와 같은 occupancy prefix sum. 속성마다 dispatch 하나(UE는 A·B 마스크 퍼뮤테이션으로 한 번 — 형식 퍼뮤테이션 곱을 피한다). 빈 voxel은 **양자화한 fallback**을 쓴다(정정 — UE는 양자화 전 값을 unorm 텍스처에 써서 하드웨어 반올림이 CPU `Load`의 버림과 다르다).
   - `SparseVolumeTexturePageTableUpdateCompute`(64 thread): (좌표, 항목) 목록을 page table mip 하나의 RWTexture3D<uint>에 쓴다(mip마다 dispatch 하나).
9. **표와 실행.**
   - `RenderSparseVolumeTextureTable`(렌더러 전역, `RendererGpu`가 가진다): 추가는 검사·자원 계획(용량·해상도·root 배치·page table 갱신)을 CPU에서 하고 GPU 일을 대기열에 둔다. 다음 장면 그래프 맨 앞(view pass 앞)의 SVT 갱신 pass가 page table 지우기 → tile 올리기 → page table 갱신 순으로 기록한다(UE BeginAsyncUpdate 자리, 1차는 graphics queue).
   - 제거는 텍스처를 GPU 완료 뒤 Retire한다(다른 장치 자원과 같은 지연 해제).
   - binding 조회 `FindSparseVolumeTextureBinding(id, frameIndex)` → `{pageTable, tileA, tileB(TextureHandle — 없는 속성은 내장 검정 3D 텍스처), packed0, packed1(UintVec4)}`. packed 값은 UE `GetPackedUniforms`(page 해상도 = volumeResolution ÷ 16의 float bit·page table offset 11|11|10, tile texel 크기 float bit·프레임 index(16)|(mip 수 − 1)(16))다. 첫 GPU 갱신이 기록되기 전·프레임 범위 밖·만들지 않은 SVT는 없음이다.
10. **시험.**
    - GraphicsTypes: 옮긴 형식 시험(SVT1 것)과 span layout.
    - Renderer 단위: 용량 식(정적·애니메이션·f clamp·최소 1·AllMips), tile 텍스처 해상도(UE 예·줄이기 순서·2 GiB·2048 한도), slot 좌표, page table 갱신(RootOnly — 모든 page가 root를 가리키고 mip bit가 root mip, AllMips — 자기 slot, tile 하나를 내렸다 올림 — 바뀐 page와 자손만 갱신), 올리기 묶음(null tile 맨 앞·offset·끝 0 word·4 byte 채움), packed 값, 검사 실패 경우별, 장치 능력 없음 Warning.
    - Sandbox GPU(묶음 끝): 빌더로 만든 SVT 둘(RootOnly·AllMips, 형식 R16Float + RGBA8Unorm, BGRA8·RGB10A2 하나씩)을 추가하고 page table mip 전부와 tile 텍스처를 readback해 CPU 기대값(`DecompressSparseVolumeTextureTile`·`BuildSparseVolumePageTableUpdates`)과 바이트 비교한다. GPU 표본 대조(48.5 (c))는 SVT4 include가 생긴 뒤다.
11. **구현 정정**(SVT2 구현 때 확정 — 위 항목보다 우선).
    - 헤더: CPU 계획 함수(용량·해상도·slot·page table 갱신·올리기 묶음·packed 값)는 `Renderer/SparseVolumeTexturePool.h`, GPU 항목·binding·셰이더 열기는 `Renderer/SparseVolumeTextureGpu.h`, 표는 `Renderer/RenderSparseVolumeTextureTable.h`다.
    - 표는 `Renderer`가 가진다(머티리얼 표 옆 — 적용 순서가 머티리얼과 묶인다). `RendererGpu`는 표 행의 revision으로 GPU 항목(tile 텍스처·page table)을 만들고 지운다.
    - 프레임 desc에 `mipCount` 필드는 없다(`mips` 길이가 mip 수다).
    - page table 지우기는 기존 `ClearWritableTexture`(r32ui 3D)를 mip마다 부른다(따로 CS를 두지 않는다).
    - CVar 이름은 `render.sparse_volume_texture`(Rocks CVar 규칙 — UE `r.SparseVolumeTexture`)다. 게임 lane이 읽어 `SceneFrameSettings`로 넘기고 `RendererLaneScenes::SetSparseVolumeTexturesEnabled` → `Renderer::SetSparseVolumeTexturesEnabled`로 간다. 0이면 기존 GPU 항목도 지운다.
    - tile 텍스처는 `TextureUsage::Storage`(표본 + 쓰기)다. 장치 3D 텍스처 한도(`Caps().limits.textureSize3D`)도 본다: tile 텍스처 voxel 크기나 page table 크기가 넘으면 그 SVT를 만들지 않고 Warning이다.
    - GPU 갱신은 장면 pass 기록 때(`AddScenePasses`의 instance culling 준비 뒤, 장면 버퍼 앞) `PrepareSparseVolumeTextures`가 한다: 바뀌었거나 지워진 항목 해제 → 있는 항목 import → 새 항목 만들기(지우기 → 올리기 → page table 갱신 → export). import가 실패하면(장치 자원이 사라짐) Warning 뒤 다시 만든다.
