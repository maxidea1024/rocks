# 렌더러(Renderer) 설계 — 48. sparse volume texture 설계

[목차](README.ko.md)

## 48. sparse volume texture 설계(2026-12-19, 개정 497 — 장 신설·SVT1 세부, 개정 498 — SVT2 세부·형식 함수를 GraphicsTypes로, 개정 499 — SVT3 세부, 개정 500 — SVT4 세부, 개정 643 — SVT4b Sandbox GPU 대조 시험, 개정 760 — SVT5 세부: 쿠킹·VDB 가져오기, VDB는 자체 읽기 코드, 개정 761 — SVT5a 구현과 리뷰 반영: 프레임 상주 데이터를 bulk로, 크기 상한, grid 없는 프레임, 개정 762 — SVT5c 구현 반영: 프레임 순서, 기울임, 진단 번호, 개정 763 — SVT5d 세부: 상주 bulk 배치, 너겟을 만든 즉시 넣기, 서버 판정, 개정 764 — 프레임 mip 수는 볼륨 mip 수 이하)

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
  - 셰이더 include: `Engine/Shaders/Private/SparseVolumeTexture/SparseVolumeTextureCommon.rsh`. UE는 tile A·B가 sampler 하나를 함께 쓰고 Rocks는 텍스처마다 자기 sampler라(ShaderSystem 7.2절 9항) 표본 함수가 sampler 둘을 받는다(개정 514 — 호출자는 같은 desc를 묶는다).
- **D3 세션 몫.**
  - 이 세션(렌더): SVT1 데이터 모델·빌더, SVT2 GPU 자원, SVT3 스트리밍, SVT4 셰이더 표본·머티리얼 binding, SVT6 컨트롤러·보기·시각화, HV8.
  - 머티리얼 세션(개정 760 — 에셋 빌드 세션 몫에서 옮김): SVT5 쿠킹 단계(빌더 호출·bulk 기록·파생 캐시)와 VDB 가져오기(자체 읽기 코드 `VdbCodec` — 에디터·도구 전용, 런타임에 들어가지 않고 쿠킹은 임포트가 만든 원본을 읽는다, 까닭은 48.11절 1)·가져오기 창. 빌더 자체는 이 세션이 SVT1에서 먼저 만들어 시험이 쿠킹을 기다리지 않게 한다.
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
| SVT5 | 쿠킹 단계·VDB 가져오기·가져오기 창·시퀀스(48.11절 — SVT5a–SVT5e) | 머티리얼 | SVT1 |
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
- (g) 가져오기·쿠킹: VDB 파일(정적·시퀀스)을 가져와 쿠킹하고 런타임이 읽은 값이 VDB 값과 같음(형식 양자화 뒤). 프레임 수백 개인 시퀀스를 원본 하나와 정한 상주량 안의 메모리로 처리함(48.11절 9).

### 48.6 다른 문서에 미치는 것

- 47장: HV8 선행을 "48장 SVT3·SVT4"로 읽는다.
- MaterialSystem 19.4.1절 `MPQ-SparseVolumeTexture`: SVT4가 자원 종류·binding을 정한다(머티리얼 세션이 고친다).
- TextureStreaming: SVT는 그 문서의 대상 종류 밖이고 D5 규칙만 공유한다.
- Plume: SVT data interface 요청(D9).
- AssetSystem [7.1절 28](../AssetSystem/07.28-NumberedOnDemandSources.ko.md) A2m: 번호 붙은 원본·하나씩 읽기·메모리에 남기지 않는 bulk(SVT5b).
- RocksStrata 23.4절(시퀀스 에셋 이름)·23.7절(가져오기 옵션 창): SVT5e.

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
8. **CS**(`Engine/Shaders/Private/SparseVolumeTexture/UpdateSparseVolumeTexture.rsf`, 엔진 CS). 개정 514: 두 타입은 자기 파라미터 묶음만 공급받으므로 생성 선언 include를 올리기 퍼뮤테이션 define(`SPARSE_VOLUME_TEXTURE_UPLOAD_FORMAT`)으로 가른다(SkyAtmospherePass의 MSAA와 같은 방식).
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

### 48.9 SVT3 세부(개정 499)

UE 대응: StreamingManager.cpp:258–552(갱신 순서)·:896–1132(요청 합치기·대역·거르기)·:1133–1398(IO 내기·쫓아내기)·:1399–1672(준비·설치)·:1994–2117(`FTileAllocator`), StreamingInstance.cpp 전체, StreamingManager.h:49–90. SVT3는 둘로 나눈다: **SVT3a** 렌더러 스트리밍(CPU 계획·IO 경계·GPU 연결), **SVT3b** 다리 층(에셋 → 렌더러 추가·제거·요청, StreamedBulk 소스).

1. **IO 경계**(RenderData `RenderData/RenderStreamSource.h` — 개정 677부터 메시 거리장과 함께 쓴다). 렌더러는 AssetRuntime에 의존하지 않으므로 streamable 바이트 읽기를 추상 소스로 받는다(UE는 렌더 스레드가 bulk를 직접 읽는다).
   - `RenderStreamRead`(렌더러가 가진다, 완료까지 산다): `part`(프레임 index), `offset`(그 프레임 streamable 바이트 안 — 0 = 첫 streaming tile), `destination`(Span<uint8>), `complete(read, ErrorCode)`·`owner`(렌더러가 채운다), `sourceState`(소스가 쓰는 자리).
   - `RenderStreamSource`(추상, 스레드 안전): `Read(read, priority)` — 읽기 시작(`priority`는 `RenderStreamPriority`의 `Low`·`Normal`·`Critical` 가운데 하나, 즉시 실패는 그 오류이고 complete를 부르지 않는다, 성공한 읽기는 아무 스레드에서 정확히 한 번 complete — Read가 반환하기 전이어도 된다), `Cancel(read)`(최선 노력 — complete는 Cancelled 또는 원래 결과로 한 번), `OnRendererReleased()`(렌더러가 이 소스를 더 쓰지 않는다 — 제거된 뒤 진행 읽기가 모두 complete된 다음 렌더 lane에서 한 번). 소스 객체는 그때까지 산다(다리 층이 지연 해제 목록에 둔다 — StreamedBulkIo와 같은 모양).
   - 완료 통지는 짧다: 요청 칸의 원자 상태(Pending → Done·Failed·Cancelled)를 쓰고 오류 코드를 둔 뒤, 그 칸의 `ManualResetEvent`(Platform/Sync.h)를 켠다. 렌더 lane 작업을 post하지 않는다(lane 종료 순서와 무관 — Strata 진단 RenderLane Busy 참고).
   - desc 추가: `RenderSparseVolumeTextureDesc::streamSource`(RootOnly에서 streamable 바이트가 있는 프레임이 있으면 필수 — 없으면 InvalidArgument), `prefetchFrameCount`(int32, 기본 3)·`prefetchPercentageStepSize`(float, 20)·`prefetchPercentageBias`(float, 20)(UE 에셋 값 그대로). AllMips는 소스를 쓰지 않는다(null이어야 한다 — 아니면 InvalidArgument).
   - 메모리 소스 `MemoryRenderStreamSource`(Renderer 공개 — 조각마다 Span<const uint8>를 빌려 Read 안에서 복사하고 바로 complete): 시험·Sandbox·에디터 미리보기용이다.
2. **요청**(RenderData `RenderSparseVolumeTextureRequest` — `SceneChangeList::sparseVolumeTextureRequests`, 프레임 packet마다 새로).
   - `{id, instanceKey(uint32), frameRate(float), frame(float), mip(float), time(double — 게임 lane 시각 초), flags(Blocking = 1, HasFrameRate = 2)}`(UE Request_GameThread 인자 + time).
   - **결정**: UE는 instance의 Δt를 벽시계(FDateTime::Now)로 잰다. Rocks는 요청에 실린 게임 lane 시각을 쓴다(D5 — 벽시계 금지, 일시정지·시간 배율이 프레임 속도 추정에 그대로 들어간다).
   - 렌더러는 packet 적용 때(SVT 추가·제거 뒤) 요청을 스트리밍 관리자에 넣는다. 없는 id·프레임 범위 밖(⌊frame⌋ < 0 또는 ≥ 프레임 수)은 무시한다(UE와 같다). 모든 장면의 요청이 한 관리자에 모인다(SVT 표는 렌더러 전역).
3. **스트리밍 관리자**(Renderer `Renderer/SparseVolumeTextureStreaming.h` — `SparseVolumeTextureStreaming`, 장치 없는 CPU 상태 기계, 시험은 가짜 소스로 한다).
   - SVT마다: 프레임마다 `tileSlots`(tile → slot 좌표, 0 = 없음), `streamingTiles`·`residentTiles`·`residentPages`(bit), `failedTiles`(bit — 아래 7), tile → 진행 요청 칸 대응, `mipStreamingSizes`(UE :678–691 — mip마다 모든 프레임의 최대값: 그 mip까지 참조하는 tile index 최대 + 1의 누적 offset − root 크기), instance 목록, tile 할당자, 소스.
   - 추가(`Add(row, tileTextureTiles)`): 할당자를 tile 텍스처 크기로 초기화하고 root tile을 잠근 할당으로 slot 1부터 넣는다(SVT2 배치와 같다). AllMips는 모든 tile을 잠근 할당으로 넣고 스트리밍하지 않는다(요청은 받아 instance만 갱신한다).
   - 제거(`Remove(index)`): 그 SVT의 합친 요청을 지우고 진행 읽기를 Cancel한 뒤 "비우는 중" 목록으로 옮긴다. 진행 읽기가 모두 complete되면 버퍼를 놓고 `OnRendererReleased`를 부른다(매 갱신 확인). 렌더러 종료(`RendererGpu::Close`)는 모두 Cancel한 뒤 각 칸의 event를 기다리고(완료 이벤트 — sleep 폴링 아님) 소스를 놓는다.
4. **tile 할당자**(`SparseVolumeTileAllocator` — UE FTileAllocator).
   - slot마다 (프레임, tile, 잠금, 할당됨). 잠기지 않은 slot은 열쇠 (갱신 번호 << 32) + tile 우선순위의 최소 heap에 있다. **결정**: 같은 열쇠는 slot 번호가 작은 것 먼저다(UE `FBinaryHeap`의 같은 열쇠 순서는 구현 우연이다 — 결정적으로 정한다). slot 0은 null tile로 늘 잠김이다.
   - `Allocate(update, freeThreshold, frame, tile, priority, locked, out previous)`: heap 맨 위의 마지막 요청 갱신 + freeThreshold ≥ update면 없음(이번 갱신에 요청된 slot은 다시 쓰지 않는다), 아니면 그 slot을 주고 앞 할당을 돌려준다. 잠금이면 heap에서 빼고 아니면 새 열쇠로 갱신한다. 우선순위 = 프레임 tile 수 − tile index(UE — 높은 index tile, 곧 아래 mip이 먼저 쫓겨난다).
   - `UpdateUsage(update, slot, priority)`(heap에 있을 때만 열쇠 갱신), `Free(slot)`(열쇠 0으로 맨 앞 — 잠긴 slot이면 heap에 넣는다).
5. **instance**(`SparseVolumeTextureStreamingInstance` — UE FStreamingInstance 그대로): 열쇠·평균 프레임·앞 평균·추정 프레임 속도·이번 갱신 최저 요청 mip(blocking 따로)·재생 방향·blocking. 창 판정(최단 감김 거리 ≤ `instance_window_size`), 감김 가중 평균, 프레임 속도(HasFrameRate이고 `force_estimate_frame_rate` 0이면 그 값, 아니면 |최단 감김 거리(평균, 앞 평균)| ÷ Δt), `GetPrefetchMipLevel`·`ComputeLowestMipLevelInBandwidthBudget`·`GetRequestedBandwidth`(요청 크기 `request_size_granularity` 배수로 올림)·`GetStreamingSize`(mip 사이 선형) 식이 UE와 같다. 갱신 `instance_cleanup_threshold`(최소 1)번 넘게 요청이 없으면 지운다.
6. **요청 → 합친 요청**(UE Request·AddRequest): instance를 찾거나 만들고(같은 열쇠·창 안), blocking이 아니면 재생 방향 쪽으로 min(prefetchFrameCount, 프레임 수)개 앞 프레임까지(감김) 요청한다. 거리 i의 mip 비율 = clamp(1 − |i|·step + (i ≠ 0 ? bias : 0), 0, 1)(step·bias는 % ÷ 100, step clamp [0, 1], bias clamp [−1, 1]), mip = instance의 prefetch mip, 우선순위 = blocking이면 255, 아니면 max(0, 미리 받기 수 − |i|). (SVT, 프레임) 열쇠로 mip 마스크 OR·최저 mip 소수부·mip별 우선순위 max를 합친다.
7. **갱신 순서**(`Update(params, out)` — 렌더러 프레임마다 한 번, UE BeginAsyncUpdate + EndAsyncUpdate를 한 번에):
   1) 오래된 instance 지우기, `empty_physical_tile_textures`(1회성 디버그 — root 밖 모든 tile을 내리고 진행 읽기 Cancel, 끝나면 0으로).
   2) 대역 제한(UE :923–964): 활성 instance의 요청 대역 합(blocking instance는 0)이 `bandwidth_limit` MiB/s를 넘으면 비율로 나눈 예산마다 대역 안 최저 mip(실수)을 둔다.
   3) 거르기(UE :966–1132): 합친 요청마다 위 streaming mip(mip 수 − 2)부터 요청 mip까지 page를 모은다. 요청 최저 mip·대역 최저 mip의 소수부는 그 mip page의 앞 ⌈수 × (1 − frac)⌉개다(blocking은 대역 제한 없음). 이미 streaming인 tile은 할당자에 사용을 알린다. 같은 우선순위의 연속 tile을 범위로 만들고 `request_size` KiB를 넘으면 끊는다. 범위를 (우선순위 내림, tile offset 오름)으로 정렬하고 `max_pending_requests` − 진행 수까지 자른다. **정정**: UE `TMap` 순회 순서는 정해지지 않으므로 합친 요청을 (SVT index, 프레임) 순으로 훑는다.
   4) IO 내기(UE :1133–1398): 범위의 tile마다 slot을 할당하고(실패하면 범위를 거기서 자른다), 쫓겨난 tile은 streaming·resident를 끄고 그 프레임을 갱신 대상에 넣는다. 쫓겨난 tile의 요청 범위에 streaming tile이 하나도 남지 않으면 그 읽기를 Cancel한다. 범위마다 요청 칸(고리 — `max_pending_requests`)을 잡아 범위 바이트 크기의 버퍼를 만들고 `Read(read, blocking ? Critical : Low)`를 부른다. 즉시 실패는 Warning이고 그 범위 slot을 놓는다. blocking(`force_blocking_requests` 포함) 읽기는 이 갱신 안에서 event를 기다린다.
   5) 준비 판정(UE :1399–1512): 고리의 앞에서부터 complete된 칸만(앞 칸이 진행 중이면 멈춘다 — FIFO). Cancelled·취소 표시 칸은 건너뛴다. **결정(UE와 다름 — UE는 무한 재시도)**: CorruptData(소스가 해시로 거른 손상)는 그 범위 tile을 `failedTiles`에 넣고 slot을 놓으며 Warning 한 번(SVT·프레임별) — 다시 요청하지 않는다(SVT를 다시 추가하면 풀린다). 그 밖 IO 오류는 같은 칸으로 다시 읽기를 내고(UE와 같다) 3번 실패하면 CorruptData처럼 처리한다.
   6) 설치(UE :1514–1672): 준비된 칸의 tile 중 아직 streaming인 것만 SVT별 `SparseVolumeTileUploadBatch`에 (slot 좌표, 버퍼 안 tile 바이트)로 더하고 resident로 표시한다(올리기 묶음이 바이트를 복사하므로 칸 버퍼는 바로 놓는다). null tile은 넣지 않는다(SVT2에서 올렸다).
   7) page table 갱신(UE PatchPageTable): 갱신 대상 프레임마다 `BuildSparseVolumePageTableUpdates(frame, residentTiles, tileSlots, residentPages, …)`(SVT2 함수 그대로).
   - 출력 `SparseVolumeTextureStreamingOutput`: SVT index마다 올리기 묶음 하나와 (프레임, page table 갱신 목록). 렌더러가 다음 단계로 GPU에 기록한다.
8. **GPU 연결**(`RendererSparseVolumeTexture.cpp`). `PrepareSparseVolumeTextures`가 렌더러 프레임마다 한 번(같은 렌더러 프레임 번호면 건너뜀 — 여러 장면 그래프): SVT2 자원 준비(만들기·import) 뒤 `Update`를 부르고, 출력이 있는 SVT마다 tile 올리기 dispatch(속성마다)·page table 갱신 dispatch(프레임·mip마다)를 기록한다(SVT2 CS 그대로). 만들기 실패·unavailable SVT는 스트리밍에서 뺀다(Remove).
9. **CVar**(UE 이름은 48.1 9). `render.sparse_volume_texture.streaming.force_blocking_requests`(0)·`.empty_physical_tile_textures`(0, 1회성)·`.max_pending_requests`(8192, Boot)·`.request_size`(KiB, −1 = 제한 없음)·`.bandwidth_limit`(MiB/s, 512, 0 = 끔)·`.instance_cleanup_threshold`(5)·`.instance_window_size`(5.0)·`.force_estimate_frame_rate`(0)·`.request_size_granularity`(byte, 131072). 게임 lane이 읽어 `SceneFrameSettings`로 넘긴다(SVT2 CVar와 같은 길). 두지 않는 것: `AsyncThread`(설치는 렌더 lane에서 — 복사는 올리기 묶음이 한다), `AsyncCompute`(graphics queue만), `LogVerbosity`(Log 범주 verbosity로), `PrintMemoryStats`·`RequestMipBias`(SVT6 시각화·최적 mip), `UseReservedResources`·`ReservedResourcesMemoryLimit`(D7), DDC 둘(D6).
10. **SVT3b 다리 층**(WorldIntegration `Textures/SparseVolumeTextureRenderCache.h` — TextureRenderCache와 같은 모양).
    - `Acquire(assetId)`·`Release(assetId)`·`Find(assetId)` → RenderSparseVolumeTextureId. 첫 Acquire가 에셋을 요청하고, 패키지가 공개되면 프레임마다 Texture `ValidateSparseVolumeTextureFrame`을 통과시킨 뒤 desc(root는 rootData, mips·배열은 에셋 배열 span)와 소스를 만들어 추가를 packet에 넣는다. 마지막 Release가 제거를 넣는다.
    - `StreamedBulkRenderStreamSource`: 프레임마다 `AssetManager::OpenStreamedBulk(lease, frame.streamableMips)`를 열어 두고 Read를 `StreamedBulk::Read`(블록 해시 검증 — 손상은 CorruptData)로 옮긴다. 렌더러의 OnRendererReleased가 온 뒤 lease를 놓는다.
    - 게임 쪽 요청 API: `RenderSceneSubsystem::RequestSparseVolumeTexture(assetId, instanceKey, frameRate, frame, mip, flags)`가 그 프레임 packet 요청 목록에 (id, …, 게임 시각)을 더한다(UE Request_GameThread). 소비자(HV8·SVT6 컨트롤러)가 부른다.
11. **시험.**
    - Renderer 단위(가짜 소스 — complete를 시험이 명시로 낸다, sleep 없음): 할당자(초기 순서·null slot·잠금·LRU — 오래된 갱신 먼저·같은 갱신이면 아래 mip 먼저·같은 갱신 재사용 금지·Free 맨 앞·가득 참), instance(창·감김 거리·감김 평균·프레임 속도 추정·방향·blocking·지우기), 미리 받기 mip 비율 식(UE 값), 대역 제한(예산 mip 소수부 식), 거르기(소수 page 수·우선순위 범위·request_size 끊기·max_pending 자르기·정렬), IO 내기·쫓아내기(용량 넘침 → 오래된 tile이 쫓겨나고 page table이 부모를 가리킴, 범위 전체가 쫓겨나면 Cancel), FIFO 준비(뒤 칸이 먼저 끝나도 앞 칸까지 기다림), 실패(CorruptData → failedTiles·Warning 한 번, IO 오류 재시도 3번), blocking(같은 갱신에 resident — 소스가 Read 안에서 complete), 제거 중 진행 읽기(complete 뒤에 OnRendererReleased), 48.5 (d) 전부.
    - WorldIntegration 단위(SVT3b): 메모리 패키지 SVT 에셋 → Acquire → 추가 packet(배열 span·소스) → Release → 제거, StreamedBulk 소스의 손상 블록 → CorruptData.
    - Sandbox GPU(묶음 끝): RootOnly SVT(메모리 소스)에 mip 0 요청 → 정해진 갱신 수 뒤 page table·tile 텍스처 readback이 CPU 기대값과 같음, 용량을 줄인 SVT에서 프레임을 바꿔 요청 → 쫓겨난 page가 부모 tile을 가리킴.
12. **구현 정정(SVT3a).**
    - 관리자 API는 행 수명과 GPU 수명을 나눈다: `Track(row)`(표에 넣은 뒤 — 소스를 받는다)·`Untrack(index)`(표에서 빼기 전 — 3의 제거), `Activate(index, tileTextureTiles, out)`(GPU 자원을 만들 때 — 3의 추가)·`Deactivate(index, revision)`(GPU 자원을 놓을 때 — revision이 지금 행과 다르면 무동작). 만들기 실패·unavailable SVT는 Track된 채 비활성이고, 비활성 SVT의 요청은 instance만 갱신하고 거르기에서 빠진다(8의 Remove 대신).
    - 출력은 SVT마다 `SparseVolumeTextureGpuUpdate`(Finish한 올리기 묶음, page table 갱신 word 쌍, (프레임, mip, 첫 쌍, 쌍 수) dispatch 목록)다. SVT2 만들기도 `Activate` 출력을 같은 기록 함수(`RecordSparseVolumeTextureGpuUpdate`)로 넣는다.
    - 소스 수명: `ApplyFrame`이 SVT 추가를 처리하기 전에 실패하면 남은 추가의 소스를 그 자리에서 놓는다. 표 추가나 Track이 거부되면 바로 놓는다. 관리자 소멸(렌더러 소멸 — `RendererGpu::Close`가 아니다)이 진행 읽기를 Cancel하고 complete를 기다린 뒤 모든 소스를 놓는다.
    - 완료 통지 순서: 오류를 두고 event를 켠 뒤 `completed`를 마지막으로 발행한다(Signal은 잠금을 푼 뒤에도 event를 건드린다). 렌더 lane은 `completed`를 본 뒤에야 칸을 다시 쓰고, 기다릴 때는 event 뒤 `completed`를 spin으로 확인한다. Cancel은 렌더 lane이 complete를 보기 전까지 오므로 complete와 겹치거나 뒤에 올 수 있다(소스는 무동작으로 받는다).
    - `empty_physical_tile_textures`는 렌더 lane이 CVar를 되돌릴 수 없으므로 0 → 1로 바뀐 다음 갱신에서 한 번이다(다시 하려면 0으로 뒀다가 1). 설정은 `SparseVolumeTextureStreamingSettings`(가벼운 헤더) 하나로 `SceneFrameSettings`에 싣는다. SVT2의 `render.sparse_volume_texture`도 이제 등록 목록에 있다(빠져 있었다).
    - SVT가 없거나 꺼졌거나 CS가 없어도 `PrepareSparseVolumeTextures`가 갱신을 부른다(제거한 SVT의 소스를 진행 읽기가 끝나면 놓는다).
    - 설치는 그 읽기를 기다리는 tile(진행 칸 = 이 칸)만 하고, 할당 실패로 설치하지 못한 tile은 놓는다(다음 요청이 다시 낸다).
13. **구현 정정(SVT3b).**
    - 캐시(`SparseVolumeTextureRenderCache`)는 에셋 배열을 빌리지 않고 캐시 사본(mips·page 배열·tile offset·voxel 수·root 바이트)을 만든다 — 에셋 객체 포인터는 `AssetManager::With` 밖에서 쥐지 않는다. 사본과 desc는 그 항목의 마지막 Release까지 산다. 검증은 프레임마다 `ValidateSparseVolumeTextureFrame`에 더해 프레임 header 형식이 에셋 값과 같고 프레임 mip 수가 에셋 mip 수 이하여야 한다(아니면 CorruptData — Failed와 Warning. 48.11절 4의 프레임 mip 수). 소스는 root 밖 바이트가 있는 프레임이 있을 때만 만든다.
    - 소스(`StreamedBulkRenderStreamSource`) 수명은 공유 계수다: 캐시가 하나를 쥐고, 연결이 추가를 packet에 실을 때마다(BuildFrame 성공 직전 — 제출 전) `RenderSceneResources::NoteSparseVolumeTextureAddSent`로 하나를 더하고, 그 packet이 거부되면(`Commit(false)`) `NoteSparseVolumeTextureAddUnsent`로 되돌린다. 렌더러는 받은 추가마다 `OnRendererReleased`를 한 번 부르고 그게 참조 하나를 놓는다. 렌더 lane이 받았지만 렌더러에 적용하지 못한 packet(lane이 열리지 않음·그래프 없는 프레임 — `ApplyFrame`을 부르지 않음)의 추가도 `RendererLaneScenes::FinishFrame`이 `ReleaseUnappliedStreamSources`로 한 번 놓는다(개정 513 — 그 packet의 다른 변경처럼 SVT 추가도 렌더러에 닿지 않는다, 처리기가 그 프레임을 Error로 남긴다). 마지막 참조가 소스를 파괴한다(렌더 lane이어도 된다). 같은 에셋을 놓는 중에 다시 쓰면(Retiring 중 Use) 한 소스가 렌더러 행 둘에 쓰이므로 계수가 필요하다. 호스트 종료 순서상 렌더러가 캐시보다 오래 살 수 있다(Sandbox ScreenHost).
    - (개정 678) 한 그래프가 장면 여럿을 기록하면, 첫 장면이 만든 자원의 handle은 그래프가 끝날 때까지 Pending이다. 자원을 만든 렌더러 프레임을 `SparseVolumeTextureGpuEntry::createdFrame`에 두고 같은 프레임의 다음 장면은 다시 만들지 않고 그 그래프 자원을 쓴다.
    - lease는 캐시 항목의 마지막 Release(제거 packet이 받아들여지고 lane 표지가 도달한 뒤)·Shutdown에서 놓는다(10의 "OnRendererReleased 뒤"를 고친다 — StreamedBulk는 lease와 무관하게 sidecar를 쥔다). 같은 때 소스의 `Detach`가 StreamedBulk를 놓는다(AssetManager 파괴 전에 놓아야 한다 — 진행 중 Read가 쓰는 동안이면 그 Read가 끝날 때). 그 뒤 Read는 ShuttingDown 즉시 실패다.
    - 읽기마다 기록(손잡이·pin 수)을 두고 StreamedBulk callback 안에서 손잡이를 파괴한다(손잡이가 AssetManager Shutdown 뒤까지 남지 않게). Read·Cancel은 손잡이를 쓰는 동안 pin을 쥐고 소스 mutex 밖에서 StreamedBulk를 부른다(callback이 그 자리에서 돌 수 있다).
    - 1의 `Cancel` 계약을 고친다: 아직 IO를 내지 않은 읽기면 complete가 Cancel 안에서 올 수 있다(StreamedBulk 제출 전 취소의 worker 제출 실패 경로). 렌더러 관리자는 완료 칸만 쓰므로 그대로 받는다.
    - 연결: `RenderSceneConnection::UseSparseVolumeTexture(asset)`(id·사용자 수)·`UnuseSparseVolumeTexture`가 메시와 같은 규칙이다(추가는 첫 packet, 제거는 마지막 packet·월드가 없으면 관리용 packet, 받아들여진 뒤 표지가 도달하면 자원 Release, 보낸 적 없으면 바로 놓기).
    - 요청: `RequestSparseVolumeTexture`는 연결에 사용자가 있는 SVT만 받는다(없으면 NotFound, null·유한하지 않은 값 InvalidArgument). id는 BuildChanges가 찾고 추가가 렌더러에 갔거나 그 packet에 실린 것만 싣는다(아니면 그 프레임 요청을 버린다). 요청은 Commit에서 받아들여짐과 무관하게 지운다. 시각은 그 World의 `GameClock::GameTimeSeconds`다.

### 48.10 SVT4 세부(개정 500)

UE 대응: S/SparseVolumeTexture/SparseVolumeTextureCommon.ush 전체, HLSLMaterialTranslator.cpp:15906–16167(lowering), MaterialUniformExpressions.cpp:627–633·815–845(uniform 배치)·1491–1510(packed 값)·1912–1945(텍스처·샘플러 묶기). SVT4는 둘로 나눈다: **SVT4a** include·머티리얼 binding 계약·렌더러 묶기, **SVT4b** 표본 대조 CS(48.5 (c) — Sandbox GPU 시험은 묶음 끝).

1. **include**(`Engine/Shaders/Private/SparseVolumeTexture/SparseVolumeTextureCommon.rsh`, UE 함수를 Rocks 이름으로 하나씩).
   - 상수 `SparseVolumeTextureTileSize` 16·`…TileBorder` 1·`…PaddedTileSize` 18, 주소 모드 `SparseVolumeTextureAddressClamp` 0·`…Wrap` 1·`…Mirror` 2(UE `SVTADDRESSMODE_*` 값 그대로 — lowering이 상수로 넣는다).
   - `SPARSE_VOLUME_TEXTURE_SOFTWARE_LINEAR_MIP_FILTERING`(기본 1 — UE와 같다). 0이면 mip 계산에 `InterleavedGradientNoise(svPosition, frameIndexMod8)`(Math/ScreenNoise.rsh)를 더하고 두 번째 mip 표본은 0, 보간은 첫 표본이다(UE 확률 mip 경로).
   - `SparseVolumeTextureApplyAddressMode(v, mode)`·float3 판: Wrap = frac, Mirror = 1 − |frac(v/2)·2 − 1|, Clamp = clamp(v, 0, 1 − 1/65536).
   - `SparseVolumeTextureUniforms`{`volumePageResolution`·`pageTableOffset`·`tileDataTexelSize`(float3), `frameIndex`·`highestMipLevel`(int)}와 `SparseVolumeTextureUnpackUniforms(packed0, packed1)`(48.8절 9 배치 — UE 그대로).
   - `SparseVolumeTextureCalculateMipLevel(uniforms, uvwDdx, uvwDdy, mipBias, svPositionXY, frameIndexMod8)`: 0.5·log2(max(|ddx·res|², |ddy·res|², 1e-8)) + bias + 잡음, 0 아래는 0(res = page 해상도 × 16). UE는 frame을 View에서 읽는다 — Rocks include는 view를 모르므로 인자로 받는다(머티리얼 문맥의 `stateFrameIndexMod8`).
   - `SparseVolumeTextureGetVoxelCoord(pageTable, uniforms, pageTableCoord, mip)`·`SparseVolumeTextureSamplePageTable(pageTable, uniforms, uvw, addressU, addressV, addressW, mip)`(→ tile 텍스처 uvw)·`SparseVolumeTextureLoadPageTable(pageTable, uniforms, texel, mip)`(→ 정수 voxel 좌표, 범위 밖 mip은 null tile)·`SparseVolumeTextureSamplePhysicalTileData(tileA, tileB, sampler, voxelUvw, attribute)`(SampleLevel 0, 속성 0·1 밖은 0)·`…SecondMipWrapper` 둘·`SparseVolumeTextureCombineMipSamples(lower, upper, frac)` — 식은 UE와 같다(page table 항목의 실제 mip이 요청 mip보다 높으면 좌표를 2^(차이)로 나눠 부모 tile을 읽는다).
   - 편의 함수 `SparseVolumeTextureSample(pageTable, tileA, tileB, sampler, uniforms, uvw, addressU, addressV, addressW, mip, attribute)`: floor·ceil 두 mip 표본과 frac 보간(UE lowering이 펼치는 순서 그대로 — 소비 셰이더·표본 대조 CS가 쓴다. 머티리얼 lowering은 UE처럼 조각 함수를 부르거나 이 함수를 부른다).
2. **머티리얼 binding 계약**(MaterialSchema — 머티리얼 세션 lowering과 렌더러가 같은 상수를 쓴다).
   - `MaterialTextureKind::SparseVolumeTexture` = 7(텍스처 slot 종류 — UE `MCT_SparseVolumeTexture`). 검증(`MaterialArtifactValidation`)이 받는다. 이 slot은 `sampler`(샘플러 출처)를 쓰지 않는다 — tile 샘플러는 늘 bilinear·clamp다(UE `TStaticSamplerState<SF_Bilinear, AM_Clamp×3>`, 주소 모드는 셰이더 상수 — 공유 샘플러는 비등방이라 쓰지 않는다).
   - 이름(`MaterialBindingNames.h` — 텍스처 slot 번호 k를 같이 쓴다): page table `MaterialTexture<k>`(`Texture3D<uint>`), tile `MaterialTexture<k>TileA`·`MaterialTexture<k>TileB`(`Texture3D<float4>`), tile 샘플러 `MaterialTexture<k>TileASampler`·`MaterialTexture<k>TileBSampler`(개정 598 — ShaderSystem 7.2절 9항: 텍스처마다 짝 샘플러 하나, 한 샘플러를 두 텍스처가 쓰면 오류), packed uniform 상수 블록 `MaterialTexture<k>Uniforms`(`uint4 MaterialTexture<k>Packed0`·`…Packed1`). UE는 packed 값을 머티리얼 uniform buffer에 두지만 Rocks 머티리얼 상수 블록은 머티리얼 행마다 한 번 만들고 SVT 프레임은 그리기마다 고르므로(48.7절 3 — 프레임은 소비자가 준다) slot마다 작은 상수 블록을 둔다. 이름 함수 `MaterialTextureName(k, suffix, out)` overload(접미 없는 판은 그대로).
   - slot의 `texture`·SVT 파라미터 기본값 번호는 `Material::referencedSparseVolumeTextures`(머티리얼 세션이 더한다 — `ObjectRefArray<SparseVolumeTexture>`, UE ReferencedTextures의 SVT 몫) 번호 공간이다. `MaterialTextureReference`가 그 번호를 낸다(종류만 다르다).
   - lowering(머티리얼 세션 — MaterialSystem 19.4.1절 `MPQ-SparseVolumeTexture`): Object·ObjectParameter는 slot, Sample은 UE 15906–16167 순서(미분 방식·MipLevel·MipBias → `SparseVolumeTextureCalculateMipLevel` → floor·ceil 두 page table 표본·tile 표본 → `SparseVolumeTextureCombineMipSamples`)로 include 함수를 부르고 주소 모드는 컴파일 때 에셋 값(UE `SSM_FromTextureAsset`, 그 밖 Wrap·Clamp 규칙)을 상수로 넣는다. 좌표 기본값(로컬 bounds 정규화)도 UE 그대로다.
3. **RenderData.**
   - `RenderMaterialDesc::sparseVolumeTextures`(Span<const RenderSparseVolumeTextureId> — `referencedSparseVolumeTextures` 순, null = 없음)·`referencedSparseVolumeTextureCount`. `RenderMaterialUpdate::sparseVolumeTextures`도 같은 규칙(수는 추가 때와 같다). null이 아닌 id는 같은 packet까지 추가된 SVT여야 한다(SVT 추가가 머티리얼 추가 앞 — 48.8절 2). 아니면 그 머티리얼 추가·갱신 실패다(subsurface profile과 같은 규칙).
   - 다리 층(머티리얼 render cache)이 SVT 참조를 `RenderSceneConnection::UseSparseVolumeTexture`로 쓴다(머티리얼 Use가 SVT Use를 함께 쥔다) — `referencedSparseVolumeTextures`가 생길 때 머티리얼 세션 lowering과 같이 붙인다. 그 전에는 빈 span이다.
4. **렌더러 묶기**(SVT4a).
   - 머티리얼 GPU 행: slot마다 SVT 여부와 id(`sparseVolumeTextures` — SVT slot이 없으면 비어 있음). SVT slot은 텍스처 handle이 없다("a texture slot has no texture" 판정에서 뺀다). null id는 허용(아래 없음 binding).
   - `MaterialPassShaders::sparseVolumeSlots`: (slot, 단계)마다 tile A·tile B·tile A 샘플러·tile B 샘플러·상수 블록 자리(page table은 `textureSlots`의 `MaterialTexture<k>` 자리). `OpenMaterialPass`·`OpenMaterialComputePass`가 찾는다.
   - 공용 함수 `AppendMaterialSparseVolumeBindings`(RendererMaterialDraw): SVT slot마다 `FindSparseVolumeTextureBinding(id, frame)`으로 page table·tile A·B를 텍스처 binding에 더하고, packed 두 값으로 그래프 상수(`CreateConstants` 32 byte)를 만들어 SVT binding(`MaterialSparseVolumeBinding` — 단계·샘플러 자리 둘·상수 자리·상수)에 더한다. `BindMaterial`이 두 샘플러(모두 bilinear·clamp)와 상수 블록을 묶는다. 텍스처 binding 배열 크기는 slot × 단계 × 3이다.
   - 없음 binding(id null·SVT 없음·만들지 않음·프레임 범위 밖·꺼짐 — UE GBlackUintVolumeTexture·GBlackVolumeTexture·packed 0): 그래프마다 한 번 만드는 1×1×1 `R32Uint` 0 page table·검정 3D tile·0 상수다. 표본 값은 0이다. **정정**: D8·48.8절 4의 "binding 없음을 fallback 값으로"를 "0으로"로 고친다(UE와 같다 — fallback 값은 tile 텍스처 null slot에만 있다). 만들지 않은 이유는 SVT2 Warning(한 번)이 이미 알린다.
   - 프레임: 메시·decal·광원 함수·볼륨 구름·볼륨 안개 voxel 등 일반 pass는 프레임 0이다. HV pass는 HV desc의 프레임이다(HV8 — 그 전에는 0). 머티리얼 묶기 자리 일곱(메시 pass·decal·HV 둘·HV voxel grid·광원 함수 atlas·볼륨 구름)이 공용 함수를 부른다.
5. **표본 대조 CS**(SVT4b — `SparseVolumeTexture/SparseVolumeTextureSample.rsf`, 엔진 CS `SparseVolumeTextureSampleCompute` 64 thread).
   - 입력 raw buffer: 표본마다 (uvw, mip) float4. 출력 raw buffer: 표본마다 A·B float4 둘. root 상수: packed 두 값·(주소 U·V·W, 표본 수).
   - include의 `SparseVolumeTextureSample`(두 mip 보간 포함)을 그대로 부른다 — include 컴파일 확인과 48.5 (c)의 GPU 쪽이다. SVT6 보기·시각화 디버그도 쓴다.
   - 기록 함수 `RecordSparseVolumeTextureSample(graph, cache, binding, addressModes, samples, count, output)`(RendererGpu 공개 — Sandbox 시험용).
6. **시험.**
   - MaterialSchema: 이름 함수(접미 넷·번호 자리수), 종류 7 검증 통과·8 거부.
   - Renderer 단위: 머티리얼 추가의 SVT 수 불일치·없는 id → 실패, null id 허용, 갱신 수 규칙. `MaterialPassShaders` 자리 찾기는 셰이더가 있어야 하므로 Sandbox.
   - 셰이더 타입 수 +1(SVT4b CS — RendererShaderTypesTests).
   - Sandbox GPU(48.5 (c)·48.8절 10, `Programs/Sandbox/Private/SparseVolumeTextureSelfTest.cpp` — 개정 643): 무늬 볼륨 셋(R16Float + RGBA8Unorm, RGB10A2Unorm·page table offset (4, 0, 0), BGRA8Unorm + R16Float — 주소 모드 조합은 서로 다르다)을 AllMips·RootOnly로 추가해 아래를 본다.
     - page table: 있는 page는 상주 tile의 mip과 slot, 없는 page는 0. 그 slot의 tile 텍스처 18³ voxel은 원본과 바이트가 같다(BGRA8은 RGBA8 순서).
     - 표본 6,144개(범위 밖 uvw 포함): voxel 중심·정수 mip은 그 voxel과 1e-4 안. 소수 mip은 아래 mip voxel 중심이 위 mip에서 가중 1/4·3/4인 자리라서 두 CPU 표본의 lerp와 2e-3 안(형식 변환 오차). RootOnly의 아래 mip은 root tile 보간과 1/64 안(하드웨어 보간 가중이 축마다 8 bit다).
     - 없음 binding·모르는 id·프레임 범위 밖: binding이 없고 표본은 0.
     - 참조 볼륨은 시험이 직접 만든다. 쿠킹 빌더(`TextureTools`)는 editor data가 필요해 Game 타깃 Sandbox에 링크되지 않는다. 빌더와 CPU `Load`가 같은지는 TextureTools 단위 시험이 본다. mip마다 무늬가 달라 mip을 잘못 고른 표본도 드러난다.
     - 장치가 tile 형식을 쓰지 못하면(GLES 3.1의 RGB10A2) 그 볼륨만 NOT RUN이다.

### 48.11 SVT5 세부(개정 765)

UE 대응: `Ed/`(SparseVolumeTextureFactory.cpp, SparseVolumeTextureOpenVDBUtility.cpp, OpenVDBGridAdapter.h), SparseVolumeTexture.cpp:1278–1465(프레임 더하기), SparseVolumeTextureData.cpp(원본 데이터).

1. **결정: OpenVDB 라이브러리를 들이지 않고 VDB 읽기 코드를 쓴다**(48.3절 D3의 앞 결정을 바꾼다).
   - UE가 라이브러리에서 쓰는 것은 "grid 목록, active 값 훑기, 배경값, 변환, 이름, active 범위"뿐이다. 이를 위해 OpenVDB·Boost·TBB·Blosc 넷을 들이고, 그 모듈만 C++ 예외와 RTTI를 켜야 하며, 예외가 모듈 경계를 넘지 않게 막아야 한다. UE도 Windows·Linux에서만 가져오기를 지원한다.
   - 파일 형식은 고정돼 있고(5-4-3 트리, 압축 셋) 필요한 압축 풀기(zlib·LZ4)는 Compression 모듈에 있다. 자체 코드면 모든 호스트에서 같은 결과가 나온다.
   - 정확성은 공식 라이브러리(OpenVDB 13.0.0)가 쓴 파일과 그 라이브러리가 읽은 값을 고정 자료로 두고 대조한다. 라이브러리는 고정 자료를 만들 때만 쓰고 저장소에 넣지 않는다.
2. **단계.**

   | 단계 | 내용 |
   |---|---|
   | SVT5a | `VdbCodec` 모듈 — VDB 읽기와 고정 자료 대조 |
   | SVT5b | AssetDatabase·AssetRuntime — 번호 붙은 파일 찾기, 원본 하나씩 읽기, 원본 수 상한, 메모리에 남기지 않는 bulk(AssetSystem 7.1절 28 A2m) |
   | SVT5c | 에디터 원본(`sourceFrames`)·가져오기 옵션·임포터 둘 |
   | SVT5d | 쿠킹 처리기·너겟·제품 등록, 가져오기부터 렌더 캐시까지 끝단 시험 |
   | SVT5e | 가져오기 옵션 창(Strata와 나눔), 번호를 뺀 에셋 이름 |

3. **SVT5a `VdbCodec`**(Developer, Core·Compression만 의존).
   - `VdbFile::Open(allocator, bytes)`: 헤더(magic·판·grid offset 있음·uuid)·파일 메타데이터·grid 목록을 읽는다. byte는 빌린다. 판 222–225를 받는다. 222 미만은 Unsupported다(라이브러리도 거부한다). 225보다 새로우면 읽고 `IsNewerVersion()`이 참이다(라이브러리는 경고만 한다).
   - `VdbGridInfo`: `name`·`typeName`·`valueType`(Half·Float·Double)·`componentCount`(1–4)·`background`(성분마다 float)·`transform`(행렬 4×4 double — 행 벡터 규칙, UE와 같은 순서)·`supported`. grid는 파일에 4096개까지 받는다(넘으면 CapacityExceeded). 이름이 아닌 고유 이름의 꼬리(`\x1e`+번호)는 뗀다. 트리가 5-4-3이 아니거나 값 타입이 셋 밖(bool·정수·문자열·점)이거나 변환이 절두체이거나 모르는 종류이거나 트리의 버퍼가 하나가 아니거나 모르는 압축 bit가 있으면 `supported`가 거짓이다. 목록에는 남고 읽기는 Unsupported다. UE는 절두체 변환을 선형 근사(`getAffineMap`)로 조용히 들여 오는데, 모양이 틀린 볼륨이 되므로 받지 않는다.
   - `ReadGrid(index, VdbGrid& out)`: active leaf(원점·512 bit mask), active voxel의 값(leaf마다 voxel 번호 순서로 이어짐), active tile(원점·변 길이 8·128·4096·값), active 범위 [min, max). 비활성 voxel에 저장된 값은 주지 않고 건너뛴다(표본에 쓰이지 않는다). active tile이 없는 안쪽 노드의 값은 압축을 풀지 않는다. 값은 모두 float로 바꾼다(UE `GetOpenVDBValueComponent`). `ReadBounds(index)`는 값을 풀지 않고 mask로 범위만 낸다. leaf의 값 부분은 보지 않으므로 그 부분의 손상은 `ReadGrid`에서만 나온다.
   - 압축: 없음·ZIP·Blosc(LZ4·LZ4HC, shuffle 있음·없음, 저장 그대로)와 ACTIVE_MASK 메타데이터 일곱. 압축해도 줄지 않은 덩어리는 크기를 음수로 적고 원본을 그대로 담는다(라이브러리의 ZIP·Blosc 공통 — 뒤집은 크기가 기대 크기와 다르면 CorruptData). Blosc 블록은 typesize가 16 이하이고 블록이 typesize × 128 이상이며 "나누지 않음" 표시가 없고 끝의 모자란 블록이 아니면 typesize 개 조각으로 나뉜다(c-blosc 1.x). 라이브러리는 typesize 4·블록 하나로만 쓰지만 다른 도구의 파일을 위해 모두 받는다. half로 저장한 float·double·벡터. 다른 Blosc codec은 Unsupported다(라이브러리는 LZ4만 쓴다).
   - 인스턴스 grid(다른 grid의 트리를 같이 쓴다)는 부모의 트리와 자기 변환으로 읽는다. grid offset이 없는 파일(스트림으로 쓴 것)은 앞에서부터 차례로 읽으므로, 트리의 끝을 알 수 없는 grid(모르는 값 타입·변환·압축 bit, 버퍼가 하나가 아닌 트리)가 앞에 있으면 그 뒤는 Unsupported다. 절두체 grid는 끝을 알 수 있어 뒤를 막지 않는다.
   - 손상(CorruptData): 범위 밖 offset, 남은 byte로 담을 수 없는 개수, 풀린 크기 불일치, 두 번 적힌 value mask의 차이, 4096 배수가 아닌 root 원점, 같은 자리를 두 번 채운 tile·child, 오름차순이 아닌 root child(라이브러리는 언제나 원점 순서로 쓴다. 다른 순서면 값의 순서를 알 수 없다), 안쪽 노드의 같은 자리가 child이면서 active인 mask. 뒤의 둘과, 버퍼가 하나가 아닌 트리·모르는 압축 bit를 읽지 않는 것은 라이브러리와 일부러 다르다. 라이브러리는 경고만 하거나 무시하고 읽는데, 그런 파일은 값이 틀릴 수 있다. 좌표가 int32 끝에 닿으면 CapacityExceeded다. 개수로 잡는 메모리는 남은 파일 byte로 먼저 확인하고, 압축을 푸는 메모리는 노드 하나(최대 1 MiB)다. 따라서 결과 크기는 파일에 적힌 mask 수에 비례한다.
4. **원본 데이터**(Texture 모듈, EditorOnly).
   - `SparseVolumeTextureSourceFrame`: `aabbMin`·`aabbMax`(볼륨 기준 voxel), `transform`(Transform3d), `bulk`(BulkDataRef). 형식·fallback은 에셋 값(`formatA`·`formatB`·`fallbackA`·`fallbackB`)을 같이 쓴다(UE도 모든 프레임이 같아야 한다).
   - `SparseVolumeTexture::sourceFrames`(EditorOnly 배열). `frames`는 쿠킹만 채우고 에디터 패키지에서는 비어 있다(텍스처의 플랫폼 데이터와 같다).
   - **프레임 상주 데이터는 bulk로 둔다**(SVT1의 배치를 고친다). 지금 `frames`는 header·topology·streaming·root tile을 객체 필드로 담는데, 객체가 들어가는 패키지 섹션은 64 MiB까지다(`PackageMaxSectionBytes`). 프레임마다 page 하나에 12 byte, tile 하나에 6 byte, root tile 최대 약 180 KB라서 수백 프레임이면 넘는다. `frames`의 원소를 `SparseVolumeTextureFrame`(`header`·`transform`·`resident` BulkDataRef·`streamableMips` BulkDataRef)으로 바꾸고, 나머지는 프레임마다 패키지 안 bulk(`resident` — topology·streaming·root tile의 고정 little-endian 배치) 하나로 둔다. `SparseVolumeTextureFrameData`는 풀린 값의 타입으로 남되 저장하지 않으므로 리플렉션을 뗀다(`transform`·`streamableMips` 칸은 `SparseVolumeTextureFrame`으로 옮긴다). 쓰기와 풀기는 Texture 모듈의 `EncodeSparseVolumeTextureFrame`·`DecodeSparseVolumeTextureFrame`이고 렌더 캐시가 패키지 bulk를 읽어 자기 저장소에 푼다. 손상이면 CorruptData다.
   - `resident` 배치(판 1): 판·mip 수·page 수 n·tile 수 t·첫 streaming tile·root byte 수(모두 u32), mip마다 page 시작·수(u32 둘), page 좌표 n, tile 번호 n, 부모 번호 n, tile 데이터 시작 t + 1(모두 u32), tile마다 속성 A voxel 수(u16), root tile byte. streamable byte 수는 `streamableMips.rawBytes`에서 온다. 풀기는 크기를 64비트로 먼저 맞춰 보고(틀린 개수로 메모리를 잡지 않는다) 끝에서 `ValidateSparseVolumeTextureFrame`을 지난다.
   - bulk 배치(TextureTools `EncodeSparseVolumeTextureSource`·`DecodeSparseVolumeTextureSource`): 판 u32, page 수 u32, page table 선형 번호 u32 배열(오름차순), 그 순서로 속성 A의 tile 16³ voxel byte 전부, 속성 B의 것 전부. 테두리는 빌더가 채우므로 담지 않는다. 풀 때 크기·번호 오름차순·범위가 맞지 않거나 page가 프레임 AABB 밖이면 CorruptData다(page table은 2의 거듭제곱으로 올린 크기라 AABB 밖 자리가 있다). 한 프레임의 voxel byte는 4 GiB까지다(`SparseVolumeTextureSourceMaxBytes` — 압축 tile 위치가 u32라 쿠킹한 프레임도 그 크기까지다).
   - `DescribeSparseVolumeTextureSource(sourceFrames)` → 볼륨 해상도(모든 프레임 `aabbMax`의 최대)·mip 수(합집합 AABB의 전체 사슬). 임포터가 에셋 칸을 채우고 쿠킹이 다시 계산해 쓴다.
   - **프레임 mip 수**(개정 764): 프레임의 mip 수는 맞춘 page table 크기의 전체 사슬이라 볼륨 mip 수보다 적을 수 있다(원점 가까이의 작은 프레임, 빈 프레임은 1. UE도 같다 — `FResources::NumMipLevels`는 프레임마다, `USparseVolumeTexture::NumMipLevels`는 볼륨 전체다). 임포터가 볼륨 최소를 0으로 옮기므로 넘지는 않고, 넘는 프레임은 쿠킹이 InvalidSource로 거부한다. 볼륨 전체의 값이 필요한 곳(최적 streaming mip의 상한)은 첫 프레임의 mip 수가 아니라 `SparseVolumeTextureRenderInfo::mipCount`를 쓴다. 첫 프레임이 빈 시퀀스에서 첫 프레임의 값을 쓰면 언제나 mip 0을 요청하기 때문이다.
5. **옵션**(`Texture/SparseVolumeTextureImportOptions.h` — 임포터 둘이 같이 쓴다).
   - `SparseVolumeImportFormat`: Unorm8·Float16·Float32(기본 Float16).
   - `SparseVolumeAttributeImport`: `format`과 `x`·`y`·`z`·`w`(String — 이 성분에 넣을 소스 이름, 빈 값이면 없음). `SparseVolumeTextureImportOptions`: `attributesA`·`attributesB`.
   - **소스 이름**: 성분 하나면 `<grid>`, 여럿이면 `<grid>.X`·`.Y`·`.Z`·`.W`다. 이름이 없거나 이름이 UTF-8이 아닌 grid의 `<grid>`는 `[<파일 안 grid 번호>]`다. 이렇게 만든 이름이 앞의 소스와 같으면(같은 이름의 grid 둘, 또는 스칼라 `vel.X`와 벡터 `vel`) 겹치지 않을 때까지 `[1]`, `[2]`…를 붙인다. 지원하지 않는 grid는 이름 목록과 겹침 계산에 들어가지 않는다. 옵션의 이름은 대소문자까지 같아야 한다(자동 배정의 `density`만 UE처럼 무시한다). UE는 재임포트 때 옵션을 버리고 기본 배정을 다시 계산하지만, Rocks는 기록한 이름으로 같은 데이터를 고른다.
   - **자동**: 여덟 칸이 모두 비면 UE 기본 배정이다(형식 칸도 자동 — 준 값은 쓰지 않는다). `density`(대소문자 무시)가 있고 다른 성분이 4개 이하이며 3개가 아니면 density → A.x Unorm8, 나머지 → B Float16. 아니면 파일 순서로 A.x부터 B.w까지 Float16이고 여덟을 넘는 성분은 버린다(`IgnoredSourceChannels` 경고, detail = 버린 수 — UE는 알리지 않는다).
   - 없는 이름은 InvalidImportOption이다(detail = 칸 번호 — A.x가 0, B.w가 7). 로그에 옵션 이름과 고를 수 있는 이름을 적는다. 지원하는 grid가 없으면 `UnsupportedSourceFormat`이다.
   - 형식: 속성마다 마지막으로 채운 칸까지가 성분 수이고 3은 4로 올린다. Unorm8 → R8·RG8·RGBA8, Float16 → R16F·RG16F·RGBA16F, Float32 → R32F·RG32F·RGBA32F. 채운 칸이 없으면 그 속성은 없다.
6. **임포터**(TextureTools).
   - 출력 타입은 임포터마다 하나이므로 둘이다. `sparse_volume`(확장자 `vdb`, 출력 `StaticSparseVolumeTexture`)과 `sparse_volume_sequence`(확장자 없음, 출력 `AnimatedSparseVolumeTexture`).
   - 둘 다 `inspectsSource`·`findsNumberedFiles`·`readsSourcesOnDemand`를 켜고 `maxSourceBytes`는 16 GiB다. `maxSources`는 정적 1, 시퀀스 8192다.
   - `sparse_volume_sequence`의 `Inspect`: `numberedFiles` 가운데 주 원본이 아닌 것을 역할 `frame:<번호 아홉 자리>`로 더한다. 재임포트도 같은 길이라 늘고 준 파일이 반영된다. 파일이 하나면 프레임 하나짜리 시퀀스다(`--importer=`로 고른 경우).
   - `sparse_volume`의 `Inspect`: 고른 파일과 이어지는 번호의 파일이 둘 이상이고 임포터를 바꿀 수 있으면 `sparse_volume_sequence`를 고르고 나머지 파일을 같은 역할로 더한다(UE 기본값 — 파일이 둘 이상이면 시퀀스). `--importer=sparse_volume`이면 그 파일 하나만 정적 에셋으로 가져온다.
   - **시퀀스 범위**: 고른 파일을 포함하는 빈틈없는 번호 구간이다. UE는 가장 작은 번호부터 첫 빈틈까지를 잡아서, 빈틈 뒤의 파일을 고르면 고르지 않은 파일들이 들어오고 고른 파일은 빠진다. 프레임 순서는 번호 순이다. 문맥은 고른 파일(주 원본)을 맨 앞에, 나머지를 번호 순으로 주므로 임포터가 고른 파일을 제 번호 자리에 넣는다. 실패 진단의 detail은 프레임 번호가 아니라 문맥의 원본 번호다.
   - **읽기 두 번**: (1) 프레임마다 grid 목록과 범위만 읽어 볼륨 범위(모든 프레임·쓰는 grid의 active 범위 합집합)를 구하고, (2) 프레임마다 다시 읽어 원본을 만든다. 파일은 하나씩만 메모리에 있다(A2m). 2단계에서 함께 있는 것은 파일 하나, 푼 grid 하나씩(`VdbGrid`), 그 프레임의 page 저장소, 부호화한 원본 하나다. 프레임마다 진행을 알리고 취소를 받는다.
   - **크기 상한**: 볼륨 범위는 64비트로 계산한다. `ValidateSparseVolumeTextureHeader`(page table 축 2048, 2 GiB)를 1단계 끝에서 보고, 넘으면 InvalidSource / CapacityExceeded로 끝낸다. 로그에 볼륨 크기를 적는다. 멀리 떨어진 voxel 하나 때문인 경우가 많으므로 범위를 정한 grid 이름과 파일도 적는다. 진단이 가리키는 파일은 고른 파일의 범위에서 더 먼 끝을 정한 것이다.
   - voxel 좌표 = grid 좌표 − 볼륨 최소. 프레임 AABB = 그 프레임 grid 범위의 합집합 − 볼륨 최소. fallback 성분 = 그 grid의 배경값, 쓰지 않는 성분은 0.
   - active tile은 상자 안의 모든 voxel로 방문한다. 한 프레임의 active voxel 수가 2^32를 넘으면 CapacityExceeded다(최상위 tile 하나가 4096³이라 상한 없이는 끝나지 않는다). 흩어진 voxel은 하나마다 16³ page를 만들므로 프레임의 voxel byte가 4 GiB를 넘어도 CapacityExceeded다.
   - **빈 프레임**(active voxel 없음)은 시뮬레이션 첫 프레임에 흔하다. AABB [0,1)³에 page 없는 프레임으로 둔다(표본은 fallback). 볼륨 범위에는 넣지 않는다. 시뮬레이션 앞부분처럼 파일에 grid가 하나도 없는 프레임도 빈 프레임이다(UE는 실패한다). grid가 있는데 읽을 수 있는 것이 없거나(UnsupportedSourceFormat) 쓰는 소스가 빠진 프레임은 빈 프레임으로 보지 않고 실패한다. 데이터가 있는데 조용히 비우지 않기 위해서다. grid가 없는 프레임은 변환이 없으므로 grid가 있는 첫 프레임의 변환을 쓴다(그보다 앞의 프레임도). 모든 프레임이 비면 `InvalidSource`다(UE는 1³ 볼륨을 만든다 — 보이는 것이 없는 에셋은 원본을 잘못 고른 것이다).
   - **변환**: grid 변환 행렬을 `Transform3d`로 나눈다. 볼륨 최소만큼 옮긴 것을 되돌리려고 `translation = 변환(볼륨 최소)`로 둔다. **정정**: UE는 최소 × 크기만 더해 회전이 있는 grid가 어긋난다. 한 프레임의 grid 변환이 서로 다르거나(값이 조금이라도 다르면 — UE는 허용 오차를 둔다) 행렬에 기울임이 있으면 로그 Warning을 남기고, UE처럼 마지막 grid(칸 순서)의 변환을 쓴다. 기울임은 버린다: 축마다 길이와 첫 축의 방향을 남기고 나머지 축을 앞 축에 수직으로 세운다. 부피가 없는(축이 겹치거나 0인) 변환은 InvalidSource다.
   - 소스 이름과 fallback은 grid가 있는 첫 프레임으로 정한다. 그 밖의 grid가 있는 프레임은 쓰는 소스 이름이 모두 있어야 하고 fallback이 같아야 한다. 어긋나면 `InvalidSource`이고 로그에 파일과 까닭을 적는다.
   - 새 에셋의 주소 모드는 축 셋 다 Clamp다(UE `BeginInitialize` — 클래스 기본값은 Wrap 그대로). 재임포트는 주소 모드·스트리밍 설정을 그대로 두고 데이터 칸만 다시 쓴다(다른 Rocks 임포터와 같은 보존 규칙이다. UE는 객체를 새로 만드는 것으로 보이나 실행해 확인하지는 않았다). `previewFrameIndex`가 프레임 수를 넘으면 마지막 프레임으로 줄인다.
7. **쿠킹 처리기**(TextureTools `SparseVolumeTextureCookProcessor` — `SparseVolumeTexture`에 등록, 파생 둘에 쓰인다).
   - 프레임마다 너겟 하나(bucket `texture`)다. 키 = 공통 머리 + 빌더 판 + 원본 bulk hash·크기 + AABB + 형식·fallback + 볼륨 해상도·mip 수 + 주소 모드 셋. 값 0 = 상주 데이터(`resident` bulk의 byte), 값 1 = streamable byte. 적중은 배치·`ValidateSparseVolumeTextureFrame`(mip 수가 header의 page table 전체 사슬과 같은지 포함 — 개정 765)을 지나고 mip 수가 볼륨 mip 수 이하여야 하고 아니면 거부하고 다시 만든다. 변환은 키에 넣지 않고 원본에서 채운다. header는 너겟에 넣지 않고 원본의 AABB·형식과 mip 수로 다시 만든다(빌더와 같은 함수). 만든 프레임은 그 자리에서 너겟에 넣는다(쓰기가 실패해도 너겟 내용은 맞는 값이고, 취소된 긴 시퀀스 쿠킹이 이어서 된다).
   - 주소 모드 Border는 InvalidSetting, 원본 없는 에셋은 InvalidSource다.
   - streamable bulk는 sidecar 배치다(스트리밍 읽기 — 48.9절 IO). 0 byte면 ref를 비운다. sidecar 출력이 없는 쿠킹이면 텍스처처럼 패키지 안으로 들어가는데, 런타임 스트리밍은 패키지 안 bulk를 열지 못한다(`OpenStreamedBulk` Unsupported). 렌더링하는 제품은 모두 sidecar를 내므로 그런 쿠킹은 도구·시험뿐이다. 렌더링하지 않는 전용 서버 프로필(`graphicsBackends`가 빈 프로필 — 정적 메시 쿠킹과 같은 판정)은 두 bulk를 모두 비우고 header·변환만 쓴다. 원본도 읽지 않는다.
   - **메모리**: 원본 bulk는 메모리에 남기지 않는 읽기(`ReadTransientBulk` — A2m 5절)로 프레임마다 읽는다. 시퀀스의 streamable 합이 클 수 있으므로 프레임을 만든 뒤 byte를 모두 쥐지 않는다. 상주 데이터와 streamable의 합이 `SparseVolumeCookResidentBytes`(512 MiB)를 넘으면 넘은 bulk는 hash·크기만 남기고(상주 bulk를 먼저 쥔다 — 모자라면 뒤 프레임의 streamable부터 놓는다. writer가 상주 bulk를 모두 쓴 뒤 streamable을 쓰므로 둘 다 놓은 프레임은 너겟이 없을 때 두 번 다시 만든다 — 개정 765), writer가 그 bulk를 읽을 때 너겟에서 다시 읽거나 다시 만든다(writer는 bulk를 하나씩 읽는다). 너겟에서 읽은 byte의 hash가 다르면 다시 만들고, 다시 만든 byte의 hash도 다르면 쓰기가 CorruptPackage로 실패한다. 프레임은 차례로 만든다(한 번에 원본 하나·빌더 작업 메모리 하나).
   - 에디터 객체의 `frames`·데이터 칸은 쓰기 동안만 바꾸고 성공·실패 모두 되돌린다(텍스처 처리기와 같다).
8. **가져오기 창**(SVT5e, 개정 765). 창은 임포터 공용이고(Rocks Strata 23.10절) VDB 임포터는 내용을 답한다(AssetSystem 7.1절 29). 배치와 문구는 UE 창(`SOpenVDBImportWindow`)과 같다.
   - `sparse_volume`은 짝 `sparse_volume_sequence`를 적는다. 둘 다 `previewsOptions`·`reportsProgress`가 참이다.
   - 묶음은 Attributes A·B이고, 묶음마다 형식 칸 하나(32bit float·16bit float·8bit unorm)와 R·G·B·A 칸 넷(`attributesA.x`–`w`)이다. 성분 칸의 후보는 `<None>`과 소스 이름들이고 `<파일 안 grid 번호>. <이름>`으로 보인다.
   - 처음 값은 자동 배정의 결과다(5항). 자동 배정은 채운 칸이 없는 속성의 형식을 정하지 않으므로 그 칸은 Float16으로 보인다(UE 기본값). 여덟을 넘는 소스는 후보에는 있다.
   - 표(Source File Grid Info)는 파일의 모든 grid다: Index, Name, Type, Dimensions. 읽을 수 없는 grid도 보이고 형식 칸은 파일의 트리 타입 이름이다(왜 후보에 없는지 안다). 크기는 `ReadBounds`가 준 active 범위의 세 변이고, 읽지 못하면 `-`다.
   - 열지 못한 파일은 창 없이 임포트 실패로 알린다(까닭은 로그 — 임포트와 같은 문구).
   - 창에서 고른 값은 여덟 이름과 두 형식을 모두 옵션으로 적는다. 자동으로 고른 것과 같은 값이라도 적으므로, 원본에 grid가 늘어도 재임포트가 같은 데이터를 고른다. 명령 도구는 지금처럼 `--attributesA.x=…`이거나 자동이다.
   - 시퀀스 에셋의 이름은 파일 이름에서 끝 번호와 그 앞의 `_`·쓸 수 없는 글자를 뺀 것이다(UE `GetVDBSequenceBaseFileName`). Asset Browser가 이름을 정하는 자리(23.4절 2)에 더한다.
   - 한 시퀀스의 파일 여럿을 끌어 놓으면 파일마다 같은 시퀀스 에셋이 생긴다. 끌어 놓은 묶음에서 이미 다른 파일의 시퀀스에 프레임으로 들어간 파일은 따로 가져오지 않는다.
9. **시험.**
   - SVT5a: 공식 라이브러리로 만든 고정 자료(`Tools/VdbGolden` — 압축 셋 × mask 압축 켬·끔, 값 타입 아홉, half로 저장, 메타데이터 일곱이 모두 나오는 값 배치, active tile 세 단계, 음수 좌표, 배경값 0 아님, 인스턴스, 이름 겹침·없음, 변환 종류마다, grid offset 없는 스트림, 지원하지 않는 grid 섞임, grid 없음)를 라이브러리가 읽은 값과 voxel마다 대조하고 `ReadBounds`가 `ReadGrid`의 범위와 같다. 라이브러리는 225로만 쓰므로 판 222·223·224·226은 판 byte를 바꿔 본다(그 판에 없는 half grid·Blosc가 없는 파일로). Blosc의 여러 블록·조각 나눔은 시험이 직접 만든 frame으로 본다. 규칙마다 하나씩 어긴 작은 파일, 자르기와 byte 바꾸기, 할당 실패마다 오류로 끝나고 메모리를 남기지 않는다.
   - SVT5b: AssetSystem 7.1절 28.
   - SVT5c: 자동 배정(density 있음·없음, 다른 성분 0·3·4·5·9개), 소스 이름 규칙, 형식 표, 원본 부호화 왕복·손상, 정적·시퀀스 임포트 값이 VDB 값과 같음(형식 양자화 뒤), 볼륨 범위·프레임 AABB·변환(회전 포함), 빈 프레임·grid 없는 프레임·모두 빈 시퀀스, 볼륨 크기 상한·좌표 넘침, 이름 겹침, 취소, `--importer=sparse_volume_sequence`와 파일 하나, 열린 채 재임포트, 재임포트가 설정을 남기고 프레임을 늘리고 줄임, 옵션 오류, 같은 입력 두 번이면 패키지 byte가 같음, 할당 실패마다 기존 에셋 보존.
   - SVT5d: 쿠킹 결과가 빌더 직접 호출과 같음, 너겟 적중·거부·검증, 주소 모드가 키를 바꿈, 상주 상한을 넘는 시퀀스가 넘지 않는 쿠킹과 같은 byte, 원본 읽기가 메모리를 쌓지 않음, 상주 데이터 합이 64 MiB를 넘는 시퀀스의 쿠킹과 로드, 상주 bulk의 왕복·손상, 전용 서버 프로필, 열린 채 재임포트 뒤 쿠킹, 쿠킹 뒤 에디터 객체 그대로, 런타임 로드 → `SparseVolumeTextureRenderCache`가 Ready이고 프레임 데이터가 같음. 제품 임포터·처리기 묶음에 등록됨.
   - SVT5e: VDB 임포터 둘의 미리 보기(후보 이름·처음 값이 자동 배정과 같음, density 있음·없음, 겹친 이름, 읽을 수 없는 grid가 표에 있음, 빈 파일은 다음 파일로), 고른 값이 임포트와 기록에 들어감. 이름 규칙·묶음 끌어 놓기·창은 Rocks Strata 23.10절.
