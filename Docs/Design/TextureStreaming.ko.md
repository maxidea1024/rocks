# 텍스처 스트리밍 설계

기준일: 2026-12-28, 개정 12. [엔진 구현 계획](EngineImplementationPlan.ko.md) 9.5절 "필수 Texture Streaming"을 구현 스펙으로 정한다. 계획 9.5절은 요구와 수용 시험(TX01–TX08)을 정하고, 이 문서는 구조·계산식·실행 단계·Graphics 요구·단계를 정한다. 사용자 분담 결정(2026-11-16 "이것도 니가해")에 따라 렌더 세션이 맡는다. 압축·색 보정은 에셋 세션 몫이다.

UE 근거는 UE 5.8.4(`release`, commit `f45729c0b6f097038e72b52d366a62baeca3275b`, 로컬 클론)의 현재 기본 경로다. 경로는 `Engine/Source/Runtime/` 기준이며 다음 약어를 쓴다.
- `ES/` = `Engine/Private/Streaming/`
- `EP/` = `Engine/Private/`

UE가 하위 호환으로 남긴 옛 지표 경로와 deprecated 경로는 보지 않았다. UE 이름은 근거 열과 "UE 5.8 방식" 절에만 적는다.

관계 문서:
- [렌더 기반](RenderBase/README.ko.md)("RenderBase"): 5절 렌더 lane·완료 통지, 6절 자원 수명·`RenderHandle`·`Retire`, 6.5절 텍스처 플랫폼 데이터 입력 계약, 4.4절 GX 항목, 7.4절 그래프 자원 수명, 18.1절 화면 마일스톤.
- [에셋 시스템](AssetSystem/README.ko.md): 12.4–12.5절 텍스처 설정과 LOD bias.

상태: **구현 중**. 상주 계획(TS1)의 코드와 시험이 있다(4.10절). mip 전송은 장치 쪽(TS2a)과 전송의 진행(TS2b)까지 있다(5.6절). World·렌더러 연결은 아직 없으므로, 지금 화면의 텍스처는 모두 전체 상주다.

## 1. 결정 요약

| 항목 | 결정 | 근거 |
|---|---|---|
| 두 층 | **상주 계획**(무엇을 몇 mip 상주시킬지. CPU 전용, 결정적)과 **mip 전송**(정해진 목표를 IO·업로드·교체로 실행)을 나눈다. 상주 계획은 기록 장치(fake)로 시험한다 | UE도 비동기 계산 task(`ES/AsyncTextureStreaming.cpp:1046–1104`)와 갱신 객체(`Engine/Public/RenderAssetUpdate.h:42–59`)를 나눈다. 계획 9.5절 "CPU fake" |
| 필요 mip 식 | texel 계수 × 화면 크기 ÷ AABB 표면까지 거리로 크기를 구하고 mip 수로 바꾸는 UE 식을 따른다(4.2절) | `ES/TextureInstanceView.cpp:355–433`, `ES/StreamingTexture.cpp:305–311` |
| 화면 크기 입력 | **표본 해상도** = 렌더 폭 × 2^(−텍스처 mip bias). temporal upscaler는 음수 mip bias를 걸므로 출력 해상도와 같아진다. mip bias가 없는 Native·Spatial 경로는 렌더 해상도가 된다 | UE는 출력 view 폭을 쓴다(`EP/UnrealClient.cpp:1772–1780`). Rocks는 bias가 없는 경로의 과요구를 피한다 |
| 방향 정보 | frustum을 쓰지 않는다. 전방위 거리와 "확정된 화면 그림" 신호로 보이는 것과 숨은 것을 나눈다 | UE view 입력은 위치·화면 크기·boost뿐이다(`EP/ContentStreaming.cpp:603–661`). 카메라가 돌 때 mip이 튀지 않는다 |
| 예산 | 상주 풀·pin 예약·전환 여유분·임시 peak·IO·decode staging·업로드 대역을 따로 센다. Rocks 자체 할당 회계가 기준이다 | 계획 9.5절. UE는 임시 예산 하나에 RHI 계측을 섞는다(`ES/AsyncTextureStreaming.cpp:656–684, 970–1019`) |
| 실행 전략 | 1차는 **재할당 교체** 하나다(새 mip 수의 텍스처 생성 → 공유 mip GPU 복사 → 새 mip 업로드 → 교체). 모든 backend 공통이다 | UE의 Vulkan·OpenGL 경로가 이것뿐이다(`ES/Texture2DStreamIn_IO_AsyncReallocate.cpp:11–91`, `RHI/Private/RHICommandList.cpp:2067–2125`) |
| 교체 게시 | 렌더 lane이 프레임 경계에서 바인딩 snapshot을 새 generation으로 게시한다. 그리기는 논리 handle을 들고 그래프 구성 때 snapshot으로 해석한다. descriptor를 제자리에서 덮어쓰지 않는다 | 계획 9.5절. UE는 간접 참조를 명령 순서로 바꾸고, D3D12 bindless는 새 heap을 할당한다(`D3D12RHI/Private/D3D12TextureReference.cpp:109`, `D3D12RHI/Private/D3D12BindlessDescriptors.cpp:548–550`) |
| 요청 식별 | 텍스처당 진행 중 전송 1개 + (asset revision, device generation, 요청 generation)으로 늦은 결과를 거른다 | 계획 9.5절. UE는 1개 제한만 둔다(`EP/StreamableRenderAsset.cpp:307–333`) |
| 대기 | 모든 단계는 완료 이벤트로 진행한다. sleep 폴링·시간 초과에 기대지 않는다 | UE 전역 정지는 sleep 폴링이므로(`ES/RenderAssetUpdate.cpp:75`) 따르지 않는다 |
| 대상 종류 | 1차는 2D·2DArray·Volume. Cube·CubeArray는 비스트리밍(UE와 같다) | `Engine/Classes/Engine/StreamableRenderAsset.h:92–108`, `Developer/TextureFormat/Public/Interfaces/ITextureFormat.h:49–63` |

## 2. 용어 대응

| Rocks | UE 5.8 대응 | 뜻 |
|---|---|---|
| TextureStreaming(모듈) | `Engine/Private/Streaming` | 상주 계획과 mip 전송 |
| 상주 계획 `ResidencyPlanner` | 비동기 mip 계산 task | 필요 mip·예산·요청 목록을 계산한다 |
| 사용 기록 `TextureUseRecord` | texture instance(bounds, texel factor) | 텍스처가 장면에서 쓰이는 한 곳 |
| 관찰 지점 `StreamingViewpoint` | streaming view info | 위치·표본 해상도·boost |
| 상주 꼬리 `ResidentTail` | non-streaming mips | 늘 상주하는 가장 작은 mip들 |
| 상주 고정 `ResidencyPin` | force mip levels resident | owner·목표·기한·예산 승인을 가진 고정 요청(계획 9.5절 pin) |
| mip 전송 `MipTransfer` | render asset update | 텍스처 하나의 mip 올림·내림 작업 |
| 바인딩 snapshot `TextureBindingSnapshot`(계획 9.5) | texture reference + resource state | 물리 텍스처·논리 크기·상주 구간·generation |
| 스트리밍 staging pool | 잠긴 텍스처 메모리·IO buffer | IO 목적지 겸 업로드 원천 |

## 3. UE 5.8 방식 요약

### 3.1 정책

**프레임 갱신.**
- 관리자는 매 프레임 호출된다(`EP/ContentStreaming.cpp:820–857`). 갱신은 기본 5프레임에 나눠 한다(`ES/TextureStreamingHelpers.cpp:284–287`).
- 비동기 계산 task는 stage 0에서 직전 주기의 데이터로 시작해 이후 stage와 병행한다. 끝나면 요청을 낸다(`ES/StreamingManagerTexture.cpp:2040–2056, 2104–2123`).
- task 안의 순서: view 계산 → 화면 크기 → 이상적 mip → 예산 → 요청 목록(`ES/AsyncTextureStreaming.cpp:1046–1104`).

**수요.**
- 텍스처 사용은 (bounds, texel factor, 강제 여부)다.
- texel factor = UV 밀도 ÷ 재질 sampling scale의 최대값 × 객체 scale(`EP/Materials/MaterialInterface.cpp:2479–2502`).
- UV 밀도는 삼각형별 √(면적/UV 면적)의 가중 평균이며, 위·아래 10%를 버린다(`ES/UVChannelDensity.h:36–60`).
- 정적 객체는 레벨 빌드 데이터로, 나머지는 동적 관리자로 다룬다(`ES/LevelTextureManager.cpp:149–270`).

**필요 mip 식.**
- view마다 화면 크기 = min(화면 폭, 상한) × 0.5 × boost. boost 가운데 1.5(`MaxHiddenPrimitiveViewBoost`)를 넘는 부분은 보이는 primitive에만 적용한다(`ES/AsyncTextureStreaming.cpp:86–104`).
- 사용 기록마다 크기 = texel factor × 화면 크기 ÷ AABB 표면까지 거리. HLOD 부모 거리 범위 mask가 있다(`ES/TextureInstanceView.cpp:355–433, 479–482`).
- 텍스처마다 최대값 × 0.71(`ES/StreamingTexture.h:145–149`), mip 수 = clamp(ceil(1 + log2(max(1, 크기))), 최소, 최대)(`ES/StreamingTexture.cpp:305–311`).
- 최근 0.5초 안에 화면에 그려진 것만 "보임"이다(`ES/StreamingManagerTexture.cpp:1880–1883`).
- 숨은 것은 크기 × 0.5로 한 mip 낮춘다. Terrain·강제 상주·LooksLowRes는 낮추지 않는다(`ES/StreamingTexture.cpp:364–372`).

**허용 범위.**
- 최대 = 쿠킹 mip 수 − 런타임 bias. 쿠킹은 LOD bias를 계산할 때 cinematic mip 수를 0으로 넣으므로 쿠킹 결과의 상위 mip이 곧 cinematic mip이다. 시네마틱이 아니면 런타임 bias로 `NumCinematicMipLevels`만큼 뺀다(`EP/TextureDerivedData.cpp:2969`, `EP/TextureLODSettings.cpp:262–275`, `ES/StreamingTexture.cpp:187–193`).
- 최소 = 상주 꼬리 mip 수와 그룹 스트리밍 mip 수에서 정한 값(`ES/StreamingTexture.cpp:223–246`).
  - 상주 꼬리 = max(1, 형식 mip tail, 최소 상주 수 7). 블록 압축은 4×4 규칙을 따른다(`Developer/TextureFormat/Public/Interfaces/ITextureFormat.h:157–189`, `Engine/Config/BaseEngine.ini:2037`).
- 비스트리밍: NeverStream, UI 그룹, mip 1개, 2의 거듭제곱 아님, NoMipmaps, Cube(`EP/Texture.cpp:1833–1890`).
- `MipLoadOptions`: OnlyFirstMip은 bias 적용 뒤 첫 mip만 남기고 스트리밍을 끈다. Default·AllMips는 일반 경로다(`EP/Texture2D.cpp:776–795`).

**예산.**
- 풀 크기(`ES/StreamingManagerTexture.cpp:1818–1846`)에서 다음을 뺀다: 장치 계측 할당과 계산상 상주 크기의 차이, 여유분(`ES/AsyncTextureStreaming.cpp:656–684`).
- 넘치면 유지 우선순위가 낮은 것부터 한 mip씩 깎는다(`:740–806`). 가중치(`ES/StreamingTexture.cpp:392–406`):
  - 강제·terrain·LooksLowRes +2048
  - 보임 +1024
  - "huge가 아님"(8 MiB 미만, Lightmap·Shadowmap 제외) +512
  - 높은 우선순위 그룹 또는 200 KiB 이하 +256
  - 숨음은 마지막 렌더 시간에 따라 감소
- 남으면 이미 상주한 mip을 유지한다(사실상의 강등 hysteresis, `ES/AsyncTextureStreaming.cpp:552–589`).

**요청.**
- 텍스처당 진행 요청은 1개다(`ES/StreamingTexture.cpp:574`).
- 임시 메모리 예산은 50 MB이며 새 텍스처 전체 크기로 센다. 진행 중 요청이 없으면 상한을 넘어도 방향별로 1건을 허용한다. 그러지 않으면 큰 요청이 끝나지 않기 때문이다(`ES/AsyncTextureStreaming.cpp:970–1019`).
- 내림 요청을 먼저 낸다.
- 로드 우선순위(`ES/StreamingTexture.cpp:520–536`):
  - 보임 +1024
  - 강제·높은 우선순위 +512
  - 부족 mip이 2보다 많음 +256(LooksLowRes는 1보다 많음)
- 512 px 이상이면 보이는 mip까지 먼저 요청한다(`:500–509`).

### 3.2 실행

**갱신 객체.**
- 단계마다 다음을 등록하는 상태 기계다(`Engine/Internal/Streaming/RenderAssetUpdate.inl:22–107`).
  - 성공하면 실행할 스레드·함수
  - 취소되면 실행할 스레드·함수
- 대기 계수가 0이 되면 다음 단계가 지정 스레드에 예약된다.
- 게임 쪽 상주 수는 성공 통지 뒤에 갱신한다. 취소되면 요청 수를 상주 수로 되돌린다(`EP/StreamableRenderAsset.cpp:244–281`).

**스트림인(재할당).**
1. 렌더 스레드에서 새 mip 수의 텍스처를 만든다. 새 텍스처는 CopyDest, 옛 텍스처는 CopySrc로 전이한 뒤 공유 mip을 GPU 복사한다(`ES/Texture2DUpdate.cpp:62–81`, `RHI/Private/RHICommandList.cpp:2086–2100`, `RHI/Private/RHI.cpp:2146–2186`).
2. 새 mip을 쓰기 잠금하고, 잠긴 메모리를 목적지로 bulk 묶음 IO를 낸다(`ES/Texture2DStreamIn.cpp:68–89`, `ES/Texture2DStreamIn_IO.cpp:54–152`).
3. 잠금을 풀어 업로드를 기록하고 교체한다.

**스트림인(D3D12 비동기 생성).** CPU 버퍼에 읽는다. 다른 스레드에서 새 mip만 초기 데이터로 넣어 copy queue로 생성한다. 그다음 공유 mip을 복사하고 교체한다(`ES/Texture2DStreamIn_IO_AsyncCreate.cpp:11–81`, `D3D12RHI/Private/D3D12Texture.cpp:1154–1400`). Vulkan·OpenGL은 이 경로를 지원하지 않는다.

**교체.**
- 렌더 스레드가 텍스처를 바꾸고 간접 참조를 갱신한다. 재질은 간접 참조를 묶으므로 uniform buffer를 다시 만들지 않는다(`EP/Rendering/StreamableTextureResource.cpp:244–265`, `EP/Materials/MaterialUniformExpressions.cpp:1712–1729`).
- D3D12 bindless는 descriptor를 갱신하면서 GPU가 쓰는 heap을 피해 새 heap을 할당한다(`D3D12RHI/Private/D3D12BindlessDescriptors.cpp:548–550`).
- 구 자원은 지연 삭제가 모든 queue sync point 뒤에 해제한다(`D3D12RHI/Private/D3D12RHI.cpp:319–380`).

**취소.**
- 계산 task가 대상을 정하고(`ES/AsyncTextureStreaming.cpp:958–967`) 게임 스레드가 취소를 표시한다.
- 진행 중 IO·GPU 작업이 끝난 뒤 취소 함수가 정리한다. 순서는 공급자 → 할당자다(`ES/TextureStreamIn.cpp:546–611`).

**종류.**
- 2D는 세 전략을 모두 쓴다.
- 2DArray·Volume은 CPU 버퍼 + 재할당이다(`ES/Texture2DArrayStreaming.cpp:27–109`).
- Cube·CubeArray는 스트리밍하지 않는다.
- 부분 상주(virtual)는 기본 플랫폼에서 꺼져 있다(`Core/Public/HAL/Platform.h:364–365`).

## 4. 상주 계획

### 4.1 입력

**사용 기록.** (bounds, texel 계수, 강제 여부, 사용자 handle, 소속 World)다. WorldIntegration이 렌더 컴포넌트를 등록할 때 만든다.
- texel 계수 = 메시 UV 밀도 × 객체 scale ÷ 재질 sampling scale이다.
- 메시 UV 밀도는 쿠킹 때 계산한다. 식은 UE와 같다(10% 절사 가중 평균).
- 재질 sampling scale: 머티리얼 시스템이 생기기 전에는 명시 값 칸만 두고 기본 1(UV0)을 쓴다.
- 동적 UV(애니메이션·world 좌표 UV)는 명시 scale·bias와 보수적 상한을 받는다(계획 9.5절. UE에는 없다).
- 정적·동적 구분과 레벨 빌드 데이터는 후속이다. 1차는 모든 기록을 동적으로 다룬다.

**관찰 지점.** (위치, 표본 해상도, boost)다. 렌더 경로의 view마다 하나다(계획 11.1절 ViewDesc).
- 표본 해상도 = 렌더 폭 × 2^(−텍스처 mip bias)다. temporal upscaler는 음수 mip bias로 출력 해상도 기준 표본을 고르므로 출력 폭과 같아진다. Native·Spatial 경로는 렌더 폭이다.
- boost: 기본 FOV보다 좁으면 1/clamp(FOV 비, 0.2, 1)이다(UE와 같다). 여기에 설정 boost를 곱한다. 1.5를 넘는 boost는 보이는 기록에만 적용한다(UE와 같다).
- 위치만 있는 보조 지점(시네마틱 look-ahead, 계획 9.5절)과 capture·split-screen 계수는 TS4다.

**보임 신호.**
- 렌더러가 사용 기록마다 "마지막으로 화면에 그린 프레임 번호"를 완료 통지로 돌려준다(RenderBase 5.2절).
- 상주 계획은 **프레임 F−k까지 확정된 통지**만 쓴다. k는 프레임 slot 수다. 부른 쪽은 확정된 프레임의 통지만 알리고, 계획은 확정 프레임보다 뒤의 통지를 받은 채 계산을 시작하지 않는다(`InvalidArgument`). 그래서 렌더 lane 모드와 인라인 모드의 결과가 같다(RenderBase RB1 기준).
- 판정 창은 프레임 수 설정이며, 기본은 UE 0.5초에 해당하는 프레임 수다.
- 보임 신호 기록이 들어오기 전에는 모든 기록을 보임으로 본다.

**여러 World.**
- 한 장치에는 풀이 하나다. EditorWorld·Tryout·게임 World(계획 11.1절)의 관찰 지점을 모두 합친다.
- 관찰 지점에 World별 가중치를 둔다(예: 포커스 없는 편집기 viewport는 boost 0.5). 사용 기록은 소속 World의 관찰 지점에만 대응한다.
- 가중 규칙의 세부는 TS4다.

**텍스처 메타.** RenderBase 6.5절 플랫폼 데이터 메타(mip 수, mip별 바이트 크기와 hash, 상주 꼬리 수, 차원, 형식)와 AssetSystem 12.4절 설정(4.4절)이다.

### 4.2 계산식

- 관찰 지점 v의 화면 크기: `S_v = min(sampleWidth_v, maxEffectiveScreenSize) × 0.5 × boost_v`.
- 사용 기록 i의 크기: `size_i = max_v(texel_i × S_v / max(d(v, AABB_i), 1))`. d는 AABB 표면까지 거리다. 보이는 기록의 최대값은 따로 둔다.
- 텍스처마다 다음을 구한다.
  - `size = max_i size_i × assetScale`. assetScale 기본값은 UE와 같은 0.71이고, 그룹별로 덮어쓸 수 있다.
  - `mips(size) = clamp(ceil(1 + log2(max(1, size))), minMips, maxMips)`.
  - 이상적 mip = max(보이는 기록의 mips, 숨은 기록의 mips(size × 0.5)). Terrain·pin·"저해상도로 보임"(요구가 최대 해상도의 2배 이상)인 텍스처는 숨은 축소를 하지 않는다(UE와 같다).
  - pin(4.6절)은 목표 mip이다.
- `ceil(log2(x))`는 부동소수 지수 비트로 정확히 구한다(Core `PlatformMath`). 호스트 사이 결과가 같다.
- 정렬 키(예산 축소·로드 순서)는 늘 텍스처 id를 마지막 키로 넣은 전순서다. 동점에서 호스트·스레드마다 순서가 달라지지 않는다.

### 4.3 허용 범위와 비스트리밍

**최대.** `maxMips` = 쿠킹 mip 수 − 런타임 bias(설정 전역 bias + 예산 bias + 비시네마틱 감산)이다.
- 쿠킹 때 정한 LOD bias·최대 크기는 이미 잘렸으므로 다시 더하지 않는다.
- 시네마틱 mip: 쿠킹 편향에 시네마틱 mip을 넣지 않는다. 쿠킹 결과의 상위 mip이 시네마틱 mip이다. 시네마틱 pin이 아닐 때 런타임 bias로 `NumCinematicMipLevels`만큼 뺀다(UE와 같다, AssetSystem 개정 12의 12.5.1절).
  - 예: 원본 1024, 쿠킹 LOD bias 2, `NumCinematicMipLevels` 1이면 쿠킹 상위 mip은 256이고, 평소 최대는 128, 시네마틱 pin일 때 256이다.
  - 버린 안: "min(`NumCinematicMipLevels`, 쿠킹 LOD bias)개를 남겨 둔다"(개정 4–6). 같은 예에서 512·256·512가 되어 UE와 달라서 버렸다.

**최소.** `minMips` = max(상주 꼬리 mip 수(메타), 그룹 스트리밍 mip 수에서 정한 하한)이다.

**선택 mip(AssetSystem 21.1절 7–9).** 쿠킹 mip 수 N 중 위 mip O개(`TextureStreamingMeta::numOptionalMips`)는 패키지의 선택 payload(선택 sidecar `.rbso`)에 있다.
- 패키지 선택 payload 가용 상태(`Package::OptionalPayload()`)가 Available이 아니면(None·Unchecked·Absent·Corrupt) `maxMips` ≤ N − O다. 필수 mip(N − O개)이 아직 다 상주하지 않았을 때도 N − O를 넘겨 요청하지 않는다(UE `Streaming/StreamingTexture.cpp:222–232`, 필수 mip 수는 `TextureDerivedData.cpp:2702–2727` `GetNumNonOptionalMips`). Available이고 필수 mip이 다 상주한 뒤에만 선택 mip을 요청한다.
- 처음 업로드(상주 상태를 만드는 변환 `MakePlatformTextureSource`)는 위 mip O개를 늘 건너뛴다. 물리 텍스처의 맨 위는 mip O이고, 크기는 mip O 크기다. 선택 entry는 읽지 않는다(Optional entry의 `Package::BulkBytes`는 Unsupported다).
- 논리 크기(5.3절 `logicalExtent`·`logicalMipCount`)는 mip 0 크기와 N이다(메타 `sizeX`·`numMips` — 처음 업로드 결과의 크기가 아니다). 설치 상태에 따라 셰이더 크기 질의가 바뀌지 않는다. 그래서 선택 mip이 없는 텍스처의 `residentBaseMip`은 O 이상이다. `TextureRenderInfo`는 논리 크기·mip 수와 물리 맨 위 mip(`baseMip` = O)을 따로 둔다.
- 선택 mip은 스트리밍 텍스처에만 있다(이 절 아래 비스트리밍 조건 — 2의 거듭제곱 아님 등 — 이면 O = 0). 그래서 mip O는 2의 거듭제곱이고, 블록 압축이면 아래 상주 꼬리 규칙(스트리밍 mip ≥ 블록 4×4)으로 블록 배수다. 쿠킹(AssetSystem OP3)이 이를 보장하고, 어기면 RenderBase `CheckCookedTexture`가 `CorruptData`(`BlockAlignment`)로 거부한다.
- 검증: O > 스트리밍 mip 수(N − 상주 꼬리 수)면 쿠킹 데이터 손상(`CorruptData`)이다. O = 스트리밍 mip 수는 정상이다(`optionalMaxLodSize` 0 — 스트리밍 mip 전부가 선택). 그때 처음 업로드는 상주 꼬리만 만든다. UE `GetNumNonOptionalMips`는 전부 선택이면 1을 돌려준다(하나는 필수). Rocks는 상주 꼬리 ≥ 1이 그 몫이라 결과가 같다.

**상주 꼬리 기본값.** RenderBase 6.5절이 이 문서로 넘긴 결정이다.
- max(1, 형식 mip tail 수, 최소 상주 mip 수 7)다.
- 블록 압축 형식은 스트리밍 mip의 가장 작은 것이 블록 4×4 이상이 되도록 늘린다(UE와 같다).
- 쿠킹이 메타에 기록한다.

**비스트리밍(전체 상주)** 대상:
- NeverStream, UI 그룹, mip 1개, NoMipmaps
- Cube·CubeArray
- 2의 거듭제곱이 아닌 크기(1차, UE와 같다)
- `MipLoadOptions` = OnlyFirstMip(첫 mip 하나만 쿠킹)
- Availability = CPU(GPU에는 placeholder만 있다)
- "전체 상주 전용" 표시(5.3절)

### 4.4 텍스처 설정 입력(AssetSystem 12.4절)

| 설정 | 쓰임 |
|---|---|
| `LODGroup` | 그룹 표 조회. 그룹 의미: Skybox 강제 상주, UI 비스트리밍, Terrain 축소 제외, Lightmap·Shadowmap 크기 계수, Character 계열 높은 우선순위 |
| `NeverStream` | 비스트리밍 |
| 전역 강제 상주 | 영구 pin(4.6절) |
| `NumCinematicMipLevels` | 시네마틱 pin이 아닐 때 쿠킹 상위 mip에서 이만큼 뺀다(4.3절) |
| `MipGenSettings`(NoMipmaps)·크기 | 비스트리밍 판정 |
| `MipLoadOptions` | Default·AllMips는 일반 스트리밍. OnlyFirstMip은 비스트리밍 단일 mip(UE와 같다, AssetSystem 12.4.1절과 일치) |
| `VirtualTextureStreaming` | 이 체계 대상에서 제외(가상 텍스처는 후속) |
| `Availability` | CPU면 비스트리밍 |
| 그룹 `NumStreamedMips`·`HighPriorityLoad`·품질 등급별 최대 크기 | 하한·우선순위·품질 상한 |

### 4.5 예산

계획 9.5절대로 각 항목을 따로 센다. 단위는 Rocks 자체 할당 회계다. RenderBase 6절 자원 소유자가 장치 할당 크기 조회(GX1)로 기록한다. 장치 계측과 계산값을 섞지 않는다. sampler LOD clamp는 메모리 회수로 세지 않는다(계획 9.5절).

| 항목 | 내용 |
|---|---|
| 상주 풀 | 스트리밍 텍스처의 상주 mip 합. 비스트리밍 텍스처는 별도 고정분으로 세고 풀에서 미리 뺀다. 상주 꼬리는 텍스처의 크기에 든다(4.10절). pin 텍스처의 mip은 pin 예약에서만 센다(두 번 세지 않음) |
| pin 예약 | 승인된 pin의 목표 mip 합(4.6절) |
| 전환 여유분 | 일반 승인이 쓰지 못하는 예약분. 예산이 가득 차도 축소 전환(새 작은 텍스처 생성)이 진행되게 한다 |
| 임시 peak | 진행 중 전환의 구+신 동시 할당 바이트. 새 전환은 할당 직전에 승인받고, 넘으면 다음 프레임으로 미룬다 |
| IO·decode staging | staging pool과 압축 해제 버퍼 사용량(5.4절) |
| 업로드 대역 | 프레임당 업로드 바이트 상한 |

**큰 전환의 기아 방지.** 상한보다 큰 전환이 필요한 텍스처는 그 텍스처의 최대 mip을 상한 안까지 낮추고 진단에 표시한다. 상주 꼬리보다 작은 상한은 설정 오류다. 상주 계획은 전환 뒤의 전체 크기로 세고(4.10절), 구+신을 함께 세는 승인은 전송 쪽의 몫이다(TS3). UE의 "방향별 1건 예외"처럼 상한을 넘기지 않는다(TX03 상한 준수).

**배분.**
1. 이상적 mip 합이 (상주 풀 − pin 예약)을 넘으면 유지 우선순위 오름차순으로 한 mip씩 깎는다. 가중치 구성은 3.1절 UE와 같다. 숨음 감소는 마지막으로 그린 뒤 지난 프레임 수로 센다. 깎을 수 없는 것(pin·Terrain)은 목록에서 뺀다.
2. 예산이 남으면 이미 상주한 mip은 내리지 않는다(강등 hysteresis).
3. 유효 예산은 줄 때는 즉시 줄이고, 늘 때는 증가분이 (임시 peak 상한 + 여유분)보다 커야 늘린다(UE와 같다).
4. 텍스처별 최대 해상도 예산 bias(UE per-texture bias)는 TS4다.

**포화와 실패.**
- **전환 여유분도 쓸 수 없을 때**(축소할 새 텍스처조차 만들 수 없음): 그 텍스처의 바인딩 snapshot을 이미 상주한 typed builtin(RenderBase 11.1절)으로 바꾼다. 구 backing은 기록·fence가 끝난 뒤 해제하고, 상주 꼬리를 다시 만든다(계획 9.5절). 진단에 사유를 남긴다.
- **예산이 강제로 줄어 pin 예약보다 작아질 때**: 승인된 pin을 우선순위 낮은 것부터 철회하고 owner에게 실패를 통지한다. 조용히 품질을 낮추지 않는다.
- **장치 할당 실패**(새 텍스처 생성 실패): 그 전송을 오류로 끝내고 현재 상주를 유지한다. 올림이면 실패 상한(4.7절)을, 내림이면 내림 실패(4.10절)를 기록한다.

### 4.6 pin

- pin은 (owner, 텍스처, 목표 mip, 기한(프레임 번호 또는 무기한), 이유)다. 승인할 때 pin 예약에 목표 크기를 더한다. 예약이 넘치면 승인이 실패하고, 호출자는 명시 품질 조정이나 실패를 고른다(계획 9.5절).
- 영구 pin: 전역 강제 상주 설정, Skybox 그룹. 기한 pin: 시네마틱·capture 준비.
- 상주 꼬리는 pin 없이 늘 상주한다. 꼬리를 올리지 못하면(IO·hash 실패) 그 텍스처는 typed builtin fallback을 표시하고 오류를 보존한다. 이 상태는 `TargetReady`와 구분한다.
- 시네마틱 look-ahead(TS4):
  - 다음 shot의 관찰 지점을 미리 등록하고, 필요한 텍스처를 기한 pin으로 요청한다.
  - 준비 gate는 요구 mip의 GPU 상주(교체 게시)까지 기다리고, timeout을 품질 충족으로 보고하지 않는다.
  - 출력 job에 실제 상주 mip을 기록한다(계획 9.5절).

### 4.7 요청 목록

- 텍스처당 진행 중 전송은 1개다. 진행 중 전송이 목표와 어긋나면 취소한다(UE 조건과 같다).
  - 목표보다 2 mip 이상 더 올리려 할 때
  - 필요한 상주 mip을 내리려 할 때
- 내림 전송을 먼저 낸다.
- 올림 순서는 로드 우선순위 내림차순이다. 가중치는 3.1절 UE와 같다. 같으면 텍스처 id 순이다.
- 프레임당 새 전송 수·업로드 바이트는 4.5절 상한 안이다.
- **실패 상한.** IO 실패·hash 불일치·할당 실패가 난 mip 구간은 텍스처별 상한으로 기록한다. 그 구간은 다시 요청하지 않는다. 상한은 다음 셋으로만 풀린다(무한 재시도 금지).
  - asset revision 교체
  - device 재생성
  - 명시 재시도 명령
- 보이는 mip까지 먼저 올리는 분할 요청은 TS4다.

### 4.8 실행 주기와 결정성

- 상주 계획은 렌더 lane이 아니라 게임 쪽 작업(CP2 ParallelFor)으로 돈다.
- **주기 snapshot.** 계산 주기(기본 N = 5프레임, 설정)의 시작에 사용 기록·관찰 지점·확정 보임 신호를 고정한다.
  - 주기 중에 추가된 기록은 다음 주기에 넣는다.
  - 삭제된 기록은 즉시 목록에서 빼고, 그 기록이 기여한 결과는 이번 주기 결과에서 무시한다.
  - 주기 중에 기록이 더해진 텍스처는 그 주기에 진행 중인 목표(없으면 상주 mip)보다 낮게 정하지 않는다. 컴포넌트를 다시 등록하면 기록이 "빼고 더하기"로 바뀌는데, 새 기록은 다음 주기에야 계산되기 때문이다. 예산이 모자랄 때 깎는 것은 그대로다.
- 결과(요청 목록)는 프레임 packet으로 렌더 lane에 넘긴다.
- **결정성 계약**: "같은 고정 입력 snapshot이면 한 프레임 계산과 N프레임 분할 계산의 결과가 같고, 호스트 사이에도 같다". 입력이 주기 중에 바뀌는 경우는 이 계약 밖이다. 시험은 고정 snapshot으로 단언한다.

### 4.9 메시 LOD(결정 T9)

2026-11-20 권장안으로 확정했다(사용자 지시 "MA2 전 결정 사항들도 권장안대로"). 메시 에셋 스펙의 요구 MR3([메시·스켈레톤·애니메이션 에셋](MeshAnimationAssets/05-StaticMesh.ko.md) 5.3·6.3절)을 받는다. 구조는 UE 5.8과 같다.
- **UE 5.8.** 텍스처와 메시가 같은 스트리밍 관리자를 쓴다(`FRenderAssetStreamingManager`가 `UStreamableRenderAsset`을 다룬다 — `Engine/Classes/Engine/StreamableRenderAsset.h:405`). 메시 풀은 기본으로 텍스처 풀과 공유한다(`r.Streaming.PoolSizeForMeshes` 기본 −1 = 공유 — `Engine/Private/Streaming/TextureStreamingHelpers.cpp:125–129`). 메시마다 플랫폼별 스트리밍 LOD 수 상한이 있고(`NumStreamedLODs`, `Engine/Classes/Engine/StaticMesh.h:708`), 메시 LOD 그룹이 기본값(`DefaultMaxNumStreamedLODs`)과 지원 여부(`bSupportLODStreaming`)를 준다(`Engine/Public/StaticMeshResources.h:58`). 켜고 끄는 설정은 `r.MeshStreaming`이다.

Rocks 규칙:
- **같은 상주 계획.** 메시는 이 문서의 상주 계획·전송·예산을 그대로 쓴다. 기록 대상이 `StreamableRenderAsset`이므로 텍스처와 메시가 같은 표에 든다(9절 표의 handle은 이미 이 기반 클래스에 있다 — AssetSystem 12.1절). "mip"에 해당하는 단위가 메시에서는 LOD다. LOD 0이 가장 자세하고, 상주는 낮은 쪽(덜 자세한 LOD)부터 채운다.
- **스트리밍 단위와 묶음.** LOD 하나가 덩어리 하나다. 그 LOD의 정점 stream·index·skinned 영향·morph 목록 bulk를 한 덩어리로 이어 둔다. 정렬(4 KiB)·덩어리 hash 메타는 텍스처 mip 덩어리와 같은 규칙이다(RenderBase 6.5절 입력 계약, 4.3절 상주 꼬리). 쿠킹이 메타에 기록한다.
- **상주 LOD(최소).** 스트리밍하는 LOD 수 = min(메시의 플랫폼별 `numStreamedLods`(없으면 LOD 그룹 기본값), 쿠킹 LOD 수 − 1)이다. 나머지 낮은 LOD들은 늘 상주한다. 적어도 가장 낮은 LOD 하나는 늘 상주한다. 그룹이 스트리밍을 지원하지 않거나 메시 스트리밍 설정이 꺼져 있으면 전체 상주다.
- **요청 LOD.** 텍스처의 화면 크기 입력(4.1·4.2절, 관찰 지점·확정 보임 신호)으로 메시 bounds의 투영 화면 크기를 구하고, LOD별 `screenSize` 문턱과 비교해 원하는 LOD를 정한다. 렌더러의 LOD 선택식과 같은 식을 쓴다(같은 함수를 공유한다). 내림은 텍스처와 같은 hysteresis로 늦춘다. 최소 LOD(`minLod`, 플랫폼별)보다 자세한 LOD는 요청하지 않는다.
- **예산.** 기본은 텍스처와 같은 상주 풀이다(UE 기본과 같다). 메시 전용 풀 크기 설정(음수 = 공유, 기본 −1)을 두어 나눌 수 있게 한다. 나누면 메시 상주분은 메시 풀에서만 센다. 이름은 CVar 규칙(CVarSystem)을 따라 TS5에서 정한다.
- **전송.** 텍스처처럼 전체 재할당이 아니라 LOD별 장치 버퍼를 따로 만들고 버린다. 메시는 LOD마다 별도 정점·index 버퍼라서 그렇다(UE도 LOD별 버퍼다). 올림은 새 LOD 버퍼 생성 → 업로드 → 프레임 경계 snapshot에서 그리기 대상 LOD 하한 변경(결정 T7)이다. 내림은 하한 변경 → fence 뒤 버퍼 반납이다. 렌더러는 상주 하한보다 자세한 LOD를 고르지 않는다.
- **비스트리밍.** 그룹이 지원하지 않음, LOD 1개, 메시 스트리밍 꺼짐, CPU 접근이 필요한 메시(충돌 쿠킹용 CPU 사본 등은 쿠킹 데이터가 따로 가진다).
- **단계.** 메시 LOD 스트리밍은 TS5다(10절). 그 전까지 메시는 전체 상주다.

### 4.10 TS1 구현

모듈 `TextureStreaming`(namespace `rocks::streaming`)의 `ResidencyPlanner` 하나가 4절을 계산한다. 장치, World, 에셋 객체를 모른다. 텍스처는 값(`StreamingTextureDesc`)으로 받는다. 쿠킹 메타(`TexturePlatformData`)와 저장 설정을 그 값으로 바꾸는 함수는 따로 둔다(`MakeStreamingTextureDesc`).

**표와 주기.**
- 텍스처와 사용 기록은 generation이 있는 핸들로 가리킨다. 같은 번호를 다시 써도 옛 핸들은 듣지 않는다.
- 계산은 `Begin(입력)` → `Advance()` 되풀이 → 결과 읽기 순서다. `Advance` 한 번이 전체의 1/N을 계산하고, 마지막 호출이 예산과 요청 목록을 만든다.
- 주기 중의 변경은 "다음 값"에 쓰고 `Begin`이 옮긴다. 바뀐 것만 옮긴다. 삭제는 바로 듣는다: 지운 기록의 기여는 이번 주기에도 세지 않고, 지운 텍스처는 요청 목록에 없다.
- 다음 `Begin`은 진행 중이던 계산과 앞 주기의 요청 목록을 버린다. 그래서 요청은 다음 `Begin` 전에 처리한다.
- 결과에 쓰는 메모리는 등록과 `Begin`에서만 할당한다. 시작한 계산은 실패하지 않는다. scheduler를 주면 `ParallelFor`가 helper의 작은 메모리를 계획의 allocator에서 빌린다. 이 할당이 실패하면 부른 스레드가 모두 계산하므로 결과는 같다. 그때 계획의 allocator는 여러 스레드의 해제를 지원해야 한다.
- 기록의 크기를 구한 조각은 바로 텍스처의 최대값에 모은다. 그래서 마지막 조각에 기록 전체를 훑는 일이 몰리지 않는다. 이미 모은 기록을 주기 중에 지우면 그 텍스처의 기록만 마지막 조각에서 다시 모은다. 텍스처마다 기록의 목록을 이어 둔다.
- 그린 프레임만 바뀐 기록은 그 값만 옮긴다. 보이는 기록은 매 프레임 바뀌기 때문이다.
- 결과를 만들 때 텍스처의 지금 값(상주·진행 중인 목표·mip 수·revision)이 `Begin` 때와 다르면 그 텍스처의 요청과 취소를 내지 않는다. 다음 주기가 새 값으로 정한다. 요청에는 revision이 있어서, 받은 뒤에 텍스처가 바뀐 것도 받는 쪽이 알 수 있다.
- 다시 가져와 mip 수가 바뀐 텍스처는 `ReplaceTexture`로 바꾼다. 핸들과 기록은 그대로 둔다.
- 모든 호출은 한 스레드에서 한다. `Advance`만 안에서 worker를 쓴다.

**사용 기록의 종류.** UE는 texel factor의 부호와 특별한 값으로 뜻을 나눈다. Rocks는 종류를 따로 적는다.

| `StreamingUseKind` | 뜻 | UE |
|---|---|---|
| `Distance` | 크기 = 계수 × 화면 크기 ÷ 거리 | 양수 texel factor |
| `FixedSize` | 거리와 상관없이 계수가 곧 크기(texel)다. 지형 heightmap이 쓴다 | 음수 texel factor |
| `FullMips` | 관찰 지점이 하나라도 있으면 모든 mip | `FLT_MAX` |

**요구 크기를 모르는 텍스처.** 후처리 머티리얼, 데칼, UI처럼 기록을 만들지 않는 쓰임이 있다. 요구 크기가 0인데 최근에 그려진 텍스처는 UE처럼 다룬다. 마지막으로 그린 지 짧은 창(`unknownVisibleFrames`, 5초) 안이면 보이는 최대 크기를, 긴 창(`unknownKeepFrames`, 90초) 안이면 숨은 최대 크기를 요구한다. 그보다 오래되면 최소 mip이다.
- 기록이 있어도 관찰 지점이 없으면 요구 크기가 0이다. 로딩 화면이나 최소화로 잠깐 view가 없을 때 이 규칙이 mip을 지킨다(UE와 같다).
- 그린 신호가 아직 연결되지 않은 렌더러(`drawnFramesKnown` 거짓)에서는 기록이 없는 텍스처를 모두 보이는 것으로 본다. 그래서 기록이 빠진 쓰임도 흐려지지 않는다. 기록이 있는 텍스처는 관찰 지점이 생길 때까지 최소 mip이다. 시작할 때 모든 텍스처를 끝까지 올리지 않기 위해서다.
- 마지막 기록을 지운 직후의 그린 신호는 그 기록의 것일 수 있으므로, 지운 뒤 짧은 창이 지나고도 그려진 것만 센다(UE와 같다). 지운 때는 확정 프레임과 그 텍스처를 마지막으로 그린 프레임 가운데 뒤의 것이다. 계획이 오래 쉬었다가 지워도 옛 확정 프레임을 쓰지 않는다.

**프레임으로 세는 시간.** 창은 모두 프레임 수다(기본은 초당 60프레임으로 바꾼 값이다). 확정된 그린 프레임 번호만 쓴다(4.1절).

**식.** 4.2절 그대로다. 순서는 이렇다.
1. 관찰 지점마다 화면 크기와, 보이는 것에만 곱하는 나머지 boost를 구한다.
2. 기록마다 (숨은 것까지의 최대 크기, 보이는 것의 최대 크기)를 구한다. 기록끼리 상관이 없으므로 `ParallelFor`로 나눈다.
3. 텍스처마다 기록의 최대값을 모은다. 이 크기가 허용 최대 크기의 (assetScale × 2)배 이상이면 "저해상도로 보임"이다. 그 뒤에 assetScale을 곱한다. 문턱에도 assetScale이 드는 것은 UE와 같다.
4. 보이는 mip, 숨은 mip, 숨은 축소로 이미 양보한 mip 수를 정한다. 이상적 mip은 앞의 둘 가운데 큰 값이다.

**크기.** 텍스처 desc가 mip 수별 누적 바이트(가장 작은 mip부터)를 갖는다. 장치 할당 크기는 TS2가 GX1로 채운다. 그전에는 쿠킹 mip 바이트의 합이다.

**예산 배분.** 3.1절 UE 식과 가중치 그대로다. 우선순위가 같으면 텍스처 번호가 큰 것이 먼저다(UE와 같다). 유효 예산은 `상주 풀 − 비스트리밍 고정분 − 여유분`이다. 줄 때는 바로 줄고, 늘 때는 증가분이 (임시 peak 상한 + 여유분)보다 클 때만 는다. 첫 계산과, 풀·여유분·임시 상한 설정을 바꾼 뒤에는 바로 새 값을 쓴다. 그러지 않으면 (임시 상한 + 여유분)보다 작은 풀은 끝내 쓰이지 않고, 사용자가 풀을 조금 늘려도 듣지 않는다(UE는 이 두 경우에도 기다린다). 상주 꼬리는 UE처럼 텍스처의 크기에 들어 있으므로 풀에서 미리 빼지 않는다. 깎는 바퀴는 예산 안에 들거나 더 깎을 것이 없을 때까지 돈다. UE는 한 바퀴에서 바이트가 줄지 않으면 멈추는데, 숨은 축소로 이미 양보한 텍스처만 남은 바퀴에서 예산을 넘긴 채 끝날 수 있다. 지형과 HierarchicalLOD 그룹은 깎지 않는다. `forceResident`는 UE처럼 가장 늦게 깎는다. 예산 승인이 있는 고정은 TS3의 pin이다.

**요청 목록.** 내림과 올림을 따로 담는다. 각각 로드 우선순위의 내림차순이다. 임시 바이트는 전환 뒤의 텍스처 전체 크기로 센다. 상한에 들지 않는 전환을 만나면 그 방향은 거기서 멈춘다. 뒤의 작은 것을 먼저 보내면 큰 전환이 자리를 얻지 못하기 때문이다. 진행 중인 전송이 끝나면 다음 주기에 나간다. 내림의 자리는 진행 중인 올림도 빼고 세므로, 올림이 끊이지 않으면 큰 내림이 자리를 얻지 못한다. 그래서 막힌 첫 내림의 크기만큼을 새 올림의 자리에서 미리 뺀다. 진행 중이던 올림이 끝나면 그 내림이 나간다. UE는 방향마다 첫 전환을 상한과 상관없이 내보내 이 일을 막지만, Rocks는 상한을 넘기지 않는다. 임시 상한보다 큰 전환이 끝내 나가지 못하는 일을 막으려고, 허용 최대 mip을 "크기 ≤ 임시 상한"인 가장 큰 mip으로 낮추고 이유(`TemporaryLimit`)를 남긴다. 상주 꼬리가 이 상한보다 크면 그 텍스처의 등록이 실패하고(`CapacityExceeded`), 부른 쪽은 전체를 상주시킨다. 등록된 상주 꼬리보다 작은 상한으로 바꾸는 설정도 실패한다.

**취소.** 진행 중인 전송은 두 경우에 취소한다. 목표보다 2 mip 이상 더 올리거나(목표 + 1까지는 둔다), 필요한 상주 mip을 내릴 때다. 모자라게 올리는 것은 끝난 뒤 다시 올린다. UE도 기본 설정(`r.Streaming.LowResHandlingMode` 0)에서는 그렇다.

**실패 상한.** `ReportFailure(텍스처, mip 수)`는 그 mip 수부터 올리지 않는다(허용 최대 = mip 수 − 1, 상주 꼬리 아래로는 내리지 않는다). 그룹 하한보다는 낮아질 수 있다. 하한을 지키면 실패한 mip을 끝없이 다시 요구하기 때문이다. desc의 revision이 바뀌거나 `ClearFailures`를 부르면 풀린다.

**내림의 실패.** 작은 텍스처를 할당하지 못해 내림이 실패할 수 있다. 같은 `ReportFailure`로 알린다. mip 수가 지금 상주보다 작으면 내림이다. 그 mip 수 이상으로 내리는 요청은 다시 내지 않는다. 같은 메모리가 또 필요하기 때문이다. 더 작은 목표로 내리는 것은 된다. 올림의 실패 상한과 같은 때에 풀리고, 상주 mip 수가 바뀌어도(전송이 성공함) 풀린다. 풀이 계속 넘치는 텍스처를 강제로 비우는 것은 TS3의 포화 처리다(4.5절).

**진단.** 텍스처마다 이상적·예산·상주·요청 mip, 최대를 낮춘 이유(실패, 선택 mip 없음, 임시 상한, bias), 예산으로 깎인 mip 수를 읽는다. 풀은 요구·배분·상주·유효 예산 바이트와 텍스처·기록 수를 읽는다.

**비용.** 최적화 빌드, worker 6개로 쟀다. 다른 빌드와 함께 돌던 때라 어림값이다. 기록의 20%가 매 프레임 그려지는 경우다.

| 기록 / 텍스처 | 예산 | 그린 신호 | `Begin` | 조각 하나 | 마지막 조각 |
|---|---|---|---|---|---|
| 1만 / 200 | 넉넉함 | 0.01 ms | 0.01 ms | 0.06 ms | 0.06 ms |
| 100만 / 2만 | 넉넉함 | 3.2 ms | 4.4 ms | 6.3 ms | 8.2 ms |
| 100만 / 2만 | 모자람(25,816 mip을 깎음) | 3.9 ms | 4.7 ms | 8.0 ms | 15–22 ms |

100만 기록이면 조각 하나도 게임 lane이 한 프레임에 낼 수 있는 시간이 아니다. 그래서 TS2는 `Begin`과 `Advance`를 게임 lane이 아니라 worker 작업에서 부른다(UE도 이 계산을 비동기 작업으로 한다). 그 작업이 도는 동안의 변경은 모아 두었다가 작업 사이에 넣는다.

**TS1에 넣지 않는 것.** pin의 승인과 철회(TS3), World별 가중치와 보이는 mip 먼저 올리기(TS4), CVar와 World·렌더러 연결(TS2), 품질 등급과 메모리 등급의 해석(TS2)이다. 등급은 `mipBias`로 받는다. 품질 등급 Low의 대체 값(`optionalMaxLodSize`)이 쿠킹 메타에 없으므로, TS2가 메타에 그 칸을 더한 뒤 해석한다. 전역 강제 상주와 Skybox는 `forceResident`로 이미 다룬다.

## 5. mip 전송

### 5.1 단계

텍스처 하나의 전송은 다음 단계를 거친다.
- 진행은 완료 이벤트로만 한다: 읽기마다의 완료 callback과 렌더 lane 작업의 완료다. 둘 다 전송에 표시만 하고, 다음 단계는 게임 lane이 프레임마다 부르는 `Update`가 낸다(5.6절). fence를 기다리는 단계는 없다. 같은 queue의 제출 순서가 업로드를 그리기보다 앞에 두고, staging과 옛 텍스처의 회수는 pool과 `Retire`가 fence로 한다.

| 단계 | 실행하는 곳 | 올림 | 내림 |
|---|---|---|---|
| 1 승인 | 게임 lane | 임시 peak·staging·업로드 예산 승인. 실패하면 다음 프레임으로 미룬다 | 임시 peak 승인 |
| 2 읽기 | 게임 lane이 내고 IO가 채운다 | staging을 확보하고, 올릴 mip마다 소스(`StreamedBulk`)에 읽기를 낸다. 소스는 검증한 byte를 staging에 쓴다(5.4절) | 없음 |
| 3 검증 | IO 완료 worker | `StreamedBulk`가 덮는 sidecar 블록의 해시로 검증한다. 다르면 `CorruptData`로 끝낸다(TX01) | 없음 |
| 4 할당 | 렌더 lane | 새 mip 수의 장치 텍스처를 만든다. 읽기가 모두 끝난 뒤라 구+신이 함께 있는 시간이 짧고, 취소된 전송은 장치 자원을 만들지 않는다 | 새 작은 텍스처를 만든다 |
| 5 기록 | 렌더 lane(4와 같은 작업) | 공유 mip을 옛 텍스처에서 새 텍스처로 GPU 복사하고, 새 mip을 staging에서 올린다. 둘 다 업로드 기록에 쌓여 다음 프레임보다 먼저 실행된다 | 공유 mip GPU 복사 |
| 6 게시 | 렌더 lane(4와 같은 작업) | 렌더 handle이 가리키는 장치 텍스처를 바꾸고 옛 텍스처를 `Retire`한다. lane 작업은 프레임과 프레임 사이에 돌므로 프레임 경계의 게시다 | 같다 |
| 7 정리 | 렌더 lane | staging을 놓고(pool이 업로드 fence 뒤에 다시 쓴다), 완료를 통지한다(상주 mip 수) | 완료 통지 |

- **resident 선언.** 기록은 같은 graphics queue 순서로 그래프보다 먼저 제출된다. 그 뒤에 게시하므로 이후의 그리기는 업로드된 mip을 본다. 그래서 "IO 완료만으로 resident 선언 금지"(계획 9.5절)를 지킨다. copy queue를 쓰는 후속 전략은 cross-queue fence 완료 이벤트 뒤에 게시한다.
- **게임 쪽 상주 수.** 완료 통지를 받은 뒤 갱신한다. 취소되면 요청 수를 상주 수로 되돌린다(UE와 같은 두 사본 방식).

### 5.2 취소와 세대

- 요청 식별은 (asset revision, device generation, 요청 generation)이다.
- **취소는 표시만 한다.** 진행 중 IO·GPU 작업이 완료 이벤트(성공이든 오류든)를 보낸 뒤, 그 단계의 취소 처리가 자원을 정리한다. 정리 순서는 IO 목적지(staging)를 쓰는 쪽이 먼저, 할당 쪽이 나중이다(UE와 같다).
- **늦은 결과.** IO 완료나 업로드 완료가 오면 식별자를 현재 요청과 대조한다. 다르면 게시하지 않고 정리만 한다. 제출된 업로드는 취소만으로 staging을 돌려주지 않고 fence 완료(또는 장치 손실 오류 완료)까지 보존한다(계획 9.5절).
- **부분 성공.** 계획상 취소(목표 변경)에만 허용한다. asset revision과 device generation이 그대로이고 업로드 기록이 이미 제출되었으면, 게시를 끝내고 완료로 보고한다. 장치 텍스처와 게임 쪽 상태를 맞추기 위해서다(UE와 같은 판단). revision이나 device가 바뀐 취소는 절대 게시하지 않는다(TX04 stale 게시 0).
- **asset revision 교체(재임포트).** 진행 중 전송을 모두 취소한다. 공유 mip을 GPU 복사하지 않는다(내용이 다르다). 새 메타의 상주 꼬리로 새 자원을 만들고, 바인딩 snapshot을 그 자원으로 게시한 뒤 다시 계획한다.
- **장치 손실.** GX7이 기다리는 쪽을 오류 완료로 깨운다. 진행 중 전송은 오류 완료로 정리 단계까지 진행한다.
  - 예산 회계(임시 peak·staging)를 0으로 되돌린다.
  - 게임 쪽 상주 수를 상주 꼬리로 되돌린다.
  - 새 장치에서 상주 꼬리부터 다시 만든다(RenderBase 6.2절 장치 재생성).
  - 승인된 pin은 새 장치에서 다시 승인한다. 실패하면 owner에게 통지한다.

### 5.3 바인딩 snapshot과 셰이더 쪽 규칙

**snapshot.**
- 렌더 lane은 텍스처마다 `{물리 텍스처, logicalExtent, logicalMipCount, residentBaseMip, residentMipCount, generation}`을 프레임 경계에서 게시한다(계획 9.5절).
- 프레임 packet과 재질·파라미터 묶음은 논리 handle(`RenderHandle`)만 든다. 그래프를 구성할 때 그 프레임의 snapshot으로 물리 텍스처를 찾아 import한다(RenderBase 7.4절).
- 게시 전에 구성된 그래프는 구 텍스처의 lease를 이미 잡고 있으므로, `Retire`가 그 그래프를 깨지 않는다.

**descriptor.**
- descriptor를 제자리에서 덮어쓰지 않는다. 프레임 slot이 2–3개라 이전 프레임이 아직 GPU에서 읽고 있기 때문이다.
- 비-bindless 바인딩(지금 규약)은 기록 때 snapshot의 물리 텍스처로 descriptor table·set을 만든다. 그래서 교체가 따로 필요 없다.
- 후속 bindless에서는 게시마다 새 descriptor index를 쓰고 옛 index는 GX7 fence 뒤에 회수한다. UE D3D12도 GPU가 쓰는 heap을 바꾸지 않는다.

**크기·mip 질의.**
- 셰이더의 텍스처 크기 질의와 재질의 텍스처 크기 입력은 논리 크기를 쓴다. 논리 크기는 텍스처마다 바뀌지 않는 값이라 파라미터 묶음의 상수로 둔다. 교체 때 상수 블록을 다시 쓰지 않는다.
- 명시 LOD 표본과 정수 `Load`는 셰이더 helper를 거친다.
  - helper는 `residentBaseMip = log2(논리 폭 ÷ textureSize(t, 0).x)`를 셰이더에서 계산한다. 논리 mip을 상주 구간으로 clamp한 뒤 물리 mip(= 논리 − residentBaseMip)으로 바꾼다.
  - `textureSize`는 모든 형식(HLSL `GetDimensions`, ESSL 3.x `textureSize`)에 있다. GLES uniform 에뮬레이션 수도 늘지 않는다.
- helper 없이 쓰는 명시 LOD·`Load`가 스트리밍 텍스처에 쓰이면 셰이더 컴파일 때 진단한다. 그런 텍스처는 "전체 상주 전용"으로 표시해 비스트리밍으로 돌린다. UE가 이 변환을 하는지는 확인하지 못했다(미확인).
- 도함수 기반 표본은 하드웨어가 상주 mip 안에서 고르므로 변환이 필요 없다.
- 모든 표본에 일률 sampling bias를 걸지 않는다(계획 9.5절).

### 5.4 staging pool과 IO

- 스트리밍 staging pool은 프레임 업로드 ring(GX8)과 따로 둔다. 2K BC3 텍스처의 mip 하나가 수 MB이므로 프레임 ring에 맞지 않는다.
- 할당 대상은 IO 목적지로 직접 쓸 수 있는 CPU 가시 메모리다. RenderBase 6.5절의 4 KiB 정렬과 맞물려, 압축도 검증도 없는 덩어리는 staging에 바로 읽을 수 있다. 지금의 `StreamedBulk`는 그렇게 하지 않는다: 해시를 블록 단위로 확인하려고 요청 범위를 덮는 블록들을 자기 scratch 메모리에 읽고, 확인한 뒤 staging에 복사한다. 그래서 읽는 동안 같은 크기의 CPU 메모리가 하나 더 든다. 패키지 압축이 있으면 CPU 버퍼(decode staging 예산)에 읽고, Core 압축 모듈이 staging에 해제한다.
- OpenGL ES는 staging이 CPU 메모리다.
  - 업로드는 `glTexSubImage*`, 블록 압축은 `glCompressedTexSubImage*`다.
  - client 메모리 업로드는 호출이 반환되면 staging을 다시 써도 된다.
  - 업로드를 pixel buffer object로 바꾸면 그 staging은 fence 뒤에 회수한다.
- staging에서 텍스처로 가는 복사는 바로 하는 것이 기본이다. 배치가 장치 규칙에 맞지 않으면 프레임 업로드 ring에 옮겨 올린다. ring이 가득 차 있으면 앞 업로드의 fence를 기다릴 수 있다.
  - D3D12: 행의 byte 수가 256의 배수이고 slice마다의 시작이 512 byte 정렬이면 바로 복사한다. RGBA8은 폭 64, BC7·BC3은 폭 64, BC1은 폭 128부터다. 그보다 작은 mip은 ring을 거치지만 작다.
  - Vulkan: 시작이 texel 블록 크기의 정렬이면 바로 복사한다. 전송은 512 byte 정렬로 놓으므로 블록 크기가 2의 거듭제곱인 형식은 늘 그렇다(3채널 형식만 ring을 거칠 수 있다).
- 회수는 업로드 fence 완료 뒤다. 크기 상한은 4.5절 IO·decode staging 예산이다.
- IO 우선순위는 로드 우선순위(4.7절)로 정한다. 비동기 파일 읽기는 Core `Platform/AsyncFile.h`와 `Task/AsyncIoEvent.h`를 쓴다(중복 구현 금지). 덩어리가 패키지 안인지 별도 파일인지는 AssetSystem A1이 정한다.
- IO·hash 실패는 그 전송을 오류로 끝낸다. 그 텍스처는 현재 상주 상태를 유지하고 실패 상한(4.7절)에 기록한다. 상주 꼬리 실패는 4.6절 fallback이다.
- 선택 mip 읽기(`AssetManager::OpenStreamedBulk`의 Optional entry)의 오류는 둘로 나눈다(AssetSystem 21.1절 5).
  - `NotFound`(가용 상태 Absent — IO 없음)는 "선택 mip 없음"이다. 오류로 세지 않고 실패 상한에도 넣지 않는다. 4.3절 규칙으로 `maxMips`가 N − O로 내려가 다시 요청하지 않는다.
  - `CorruptData`(가용 상태 Corrupt, 또는 열기 검증 실패)는 실패 상한(4.7절)에 그 구간을 기록한다. 진단에 `(optional mip)`을 붙인다.

### 5.5 종류별

- 2D: 재할당 전략 그대로다.
- 2DArray: 같은 단계다. 한 mip 덩어리가 모든 slice를 담고(RenderBase 6.5절 mip-major), 업로드는 slice별 subresource 기록이다.
- Volume: 같은 단계다. mip 하나가 subresource 하나(전체 depth)다.
- Cube·CubeArray: 1차는 비스트리밍이다. 6.5절 배치는 스트리밍할 수 있는 형태이므로 후속에서 다시 본다(결정 T5).

### 5.6 TS2 구현

TS2는 다섯 단계로 나눈다. 앞의 것이 뒤의 것의 기반이다.

| 단계 | 내용 |
|---|---|
| TS2a | 장치: `Device::CopyTextureMips`(GX4). 렌더 handle: `RenderHandleTable::ExchangeTexture`. 쿠킹 텍스처를 일부 mip만으로 만들기 |
| TS2b | 전송 하나의 진행(`MipTransferQueue`): 읽기, 취소, 세대, 실패, 렌더 lane 작업, 완료 통지 |
| TS2c | World 연결(WorldIntegration): 텍스처 캐시와 상주 계획의 등록, 사용 기록, 관찰 지점, worker 작업, 선택 mip, 품질 등급, CVar |
| TS2d | 셰이더: 명시 LOD 변환, "전체 상주 전용" 표시. 렌더러의 그린 신호 |
| TS2e | 화면 시험(mip별 색 텍스처의 올림·내림 픽셀 대조)과 측정 |

**`CopyTextureMips`.** `CopyTextureMips(대상, 대상 첫 mip, 원본, 원본 첫 mip, mip 수)`는 mip 구간을 모든 slice·깊이 면과 함께 복사한다.
- 프레임 기록이 아니라 업로드 기록에 쌓는다. `UploadTextureFromStaging`과 같은 목록이라 부른 순서대로 실행되고, 다음 제출보다 앞선다. 그래서 프레임 밖(렌더 lane의 자원 작업)에서 부를 수 있고, 상태는 업로드처럼 제출한 상태에서 바꿨다가 되돌린다.
- 두 텍스처는 차원·형식·slice 수가 같고, 짝이 되는 mip의 크기가 같아야 한다. view, MSAA, 여러 plane, 렌더 타깃과 깊이 타깃은 받지 않는다. 같은 텍스처끼리의 복사도 받지 않는다.
- 색과 블록 압축 형식만 받는다. 깊이 형식의 텍스처는 스트리밍하지 않는다.
- OpenGL ES는 3.2의 `glCopyImageSubData`를 mip마다 부른다. 압축 형식도 된다.

**내용을 나중에 채우는 텍스처(`TextureDesc::deferredContents`).** 지금의 `CreateTexture`는 Sampled 텍스처에 초기 픽셀 전체를 요구한다. 전송은 공유 mip을 GPU에서 복사하므로 그 픽셀이 CPU에 없다.
- 이 칸이 참이면 초기 픽셀 없이 만든다. 픽셀을 함께 주면 `InvalidArgument`다. 렌더 타깃·깊이·Storage 텍스처는 원래 초기 픽셀이 없으므로 이 칸의 영향을 받지 않는다.
- 만든 뒤의 상태는 셰이더 읽기다. 초기 픽셀로 만든 텍스처와 같으므로 그 뒤의 전이와 import 선언이 달라지지 않는다.
- 올리거나 복사하지 않은 mip의 내용은 정해지지 않는다. 전송은 새 텍스처의 모든 mip을 채운 뒤에 게시한다.
- 용도 비트(`TextureUsage`)가 아니라 따로 둔 칸인 까닭: 장치 자원의 용도가 아니라 만드는 방법이다. view 규칙과 상태 추적은 용도만 본다.

**`ExchangeTexture`.** Ready인 handle이 가리키는 장치 텍스처를 바꾸고 옛 것을 돌려준다. 옛 것의 `Retire`는 부른 쪽이 한다.
- handle 값은 바뀌지 않는다. 그래서 프레임 packet, 머티리얼의 텍스처 표, UI 등록을 다시 만들지 않는다. 그리는 쪽은 프레임마다 handle로 장치 텍스처를 찾는다.
- lease가 남아 있으면 `Busy`다. 렌더 그래프는 프레임 작업이 끝날 때 lease를 놓으므로, 프레임 사이의 작업에서는 lease가 없다. 전송은 장치 텍스처를 만들기 전에 lease를 먼저 보고, 있으면 실패로 끝내지 않고 다음 lane 작업에서 다시 한다.
- Retire 대행자(`RenderRetireSink`)가 있는 handle은 `InvalidArgument`다. 그 장치 자원의 소유자가 따로 있다.

**`MipTransferQueue`(TS2b).** 전송 하나를 `Begin`으로 시작하고 결과를 `Update`로 받는다. 모든 함수는 게임 lane에서 부른다.

| 단계 | 넘어가는 때 | 하는 일 |
|---|---|---|
| 읽는 중 | `Begin` | 새 mip들을 staging 하나에 512 byte 정렬로 잇고, mip마다 읽기를 하나 낸다. 내림은 읽기가 없어 바로 다음 단계다 |
| 넘길 차례 | 마지막 읽기의 완료 callback | 표시만 한다 |
| lane | `Update` | 렌더 lane 작업을 낸다. 오류나 취소가 있으면 내지 않고 끝낸다 |
| 끝남 | lane 작업(또는 `Update`) | 다음 `Update`가 결과를 한 번 준다 |

- **렌더 lane 작업을 callback이 아니라 `Update`가 내는 까닭.** Inline 모드의 lane은 작업을 낸 스레드에서 돈다. IO worker가 내면 장치를 소유하지 않은 스레드가 장치를 부른다. 읽기가 끝난 뒤 다음 프레임까지 기다리지만, 게시는 어차피 프레임 사이에 한다.
- **읽는 곳.** `RenderStreamSource`로 읽는다. 조각 번호는 전체 사슬의 mip 번호다. 그래서 이 모듈은 에셋 런타임을 부르지 않고, 시험은 메모리로 읽는다. 실제 소스는 World 연결(TS2c)이 `StreamedBulk`로 만든다. 큐는 결과를 줄 때 `OnRendererReleased`를 한 번 부른다. `Begin`이 실패하면 부르지 않는다.
- **읽기 실패.** 첫 오류를 결과로 준다. 남은 읽기는 취소를 요청하고, 모두 끝난 뒤에 staging을 놓는다. `Read`가 바로 돌려준 실패도 같은 길로 온다. 그래서 부른 쪽은 읽기 오류를 한 곳에서만 다룬다.
- **staging이 모자람.** `Begin`이 `CapacityExceeded`이고 아무것도 시작하지 않는다. 다음 프레임에 다시 부른다. 새 mip이 예산 전체보다 크면 기다려도 자리가 나지 않으므로 `InvalidArgument`다. 부른 쪽은 이것을 계획에 실패로 알려(`ReportFailure`) 같은 요청이 매 프레임 되풀이되지 않게 한다.
- **블록 압축의 크기.** 새 텍스처의 가장 큰 mip은 폭과 높이가 블록 크기의 배수여야 한다(D3D의 규칙이다). 아니면 `Begin`이 `InvalidArgument`다. 정사각 2의 거듭제곱 텍스처는 4×4까지 줄일 수 있다. TS2c는 등록할 때 그런 mip을 상주 하한 아래로 넣는다.
- **취소.** 읽는 중이면 읽기가 끝난 뒤에, 넘길 차례면 다음 `Update`에서 끝난다. lane 작업은 시작할 때 취소 표시를 한 번 본다. 그 뒤의 취소는 성공으로 끝난다(5.2절의 부분 성공). 취소한 전송은 장치 텍스처를 만들지 않는다.
- **lease.** 옛 텍스처의 lease가 남아 있으면 장치 텍스처를 만들지 않고 "넘길 차례"로 되돌린다. 다음 `Update`가 다시 낸다. lane에서 바로 다시 내면 lease가 풀릴 때까지 lane이 헛돈다.
- **게시하지 못한 전송.** 텍스처가 회수되었거나 장치가 실패하면 만든 텍스처를 놓고 오류를 준다. 회수는 늘 `StaleHandle`이다. `NotFound`는 소스에 그 mip이 없다는 뜻으로만 쓴다(5.4절의 선택 mip). handle은 옛 텍스처를 그대로 가리키고, 결과의 상주 수는 시작할 때의 값이다.
- **세대.** 큐는 asset revision을 모른다. 판이 바뀌면 캐시가 새 handle을 만들므로, 옛 handle의 전송이 새 판의 텍스처를 바꿀 수 없다. 옛 handle은 회수되고 그 전송은 오류로 끝난다.
- **끝내기.** `CancelAll`, `WaitForReads`, `Update`, lane의 `Drain`, `Update`의 순서다. 결과를 받지 않은 전송이 남은 채 큐를 없애면 `Fatal`이다. IO가 staging에 쓰고 있을 수 있기 때문이다.

**장치 텍스처를 worker에서 만들지 않는 까닭.** UE는 장치가 지원하면 비동기로 만든다. `concurrentResourceCreation`인 장치에서는 여기서도 할 수 있지만, OpenGL ES는 할 수 없어 경로가 둘이 된다. 먼저 렌더 lane에서 만들고, TS2e에서 그 시간을 잰다. 한 프레임에 0.5 ms를 넘으면 worker로 옮긴다.

**장치 할당 크기(GX1).** TS3으로 옮긴다. 예산을 강제하는 단계에서만 쓴다. TS2의 계획은 쿠킹 mip의 byte 합을 쓴다.

**읽을 수 없는 텍스처.** 스트리밍 mip이 sidecar가 아니라 패키지 안에 있으면(`OpenStreamedBulk`가 `Unsupported`) 전체를 상주시킨다. 저장하지 않은 편집 중의 텍스처와 메모리로 만든 텍스처가 그렇다.

## 6. Graphics 요구(RenderBase 4.4절에 더할 것)

| GX | 요구 | UE 대응 |
|---|---|---|
| GX1(TS3) | 장치 할당 크기 조회(텍스처 desc → 정렬 포함 바이트), 능력 표시(다른 스레드 자원 생성, 부분 상주) | RHI 메모리 통계, `GRHISupportsAsyncTextureCreation` |
| GX4 | mip 구간 복사(원본 mip a → 대상 mip b, 모든 slice·face, mip마다 한 호출). OpenGL ES는 `glCopyImageSubData`(OpenGL ES 3.2 core, mip 지정·압축 형식 호환 복사 지원) | `CopySharedMips`(`RHI/Private/RHI.cpp:2146–2186`) |
| GX5 | 복사 원본·대상과 SRV 사이 전이 | 재할당 시 CopySrc·CopyDest 전이(`RHI/Private/RHICommandList.cpp:2086–2100`) |
| GX8 | 스트리밍 staging pool(프레임 ring과 별도, IO 목적지 가능, fence 뒤 회수) | 잠긴 텍스처 메모리·upload allocator |
| GX7 | 텍스처·descriptor·staging의 모든 queue fence 뒤 회수, 장치 손실 시 오류 완료(이미 계획됨) | 지연 삭제 queue |
| 후속 | 부분 초기화 생성(copy queue 비동기 생성용), 다른 스레드 생성·cross-queue 대기, bindless descriptor index 버전, 부분 상주(reserved/sparse) 자원 | D3D12 비동기 생성, bindless heap, virtual 텍스처 |

## 7. 계획 9.5절 요구 대조

| 9.5절 요구 | 이 문서 | UE와의 차이 |
|---|---|---|
| UV density·material scale·bounds·view 거리/투영·render resolution으로 desired mip | 4.1–4.2절. 표본 해상도(결정 T1), 투영은 FOV boost로만 | UE는 출력 폭 |
| 동적 UV의 명시 scale/bias·보수적 상한 | 4.1절 | UE에는 없다 |
| editor/game/capture/split-screen 수요의 priority·hysteresis | 4.1절 여러 World, 4.5절 hysteresis. capture·split-screen·World 가중 세부는 TS4 | UE capture 등록 경로는 미확인 |
| GPU 상주·pin·IO/decode staging·upload·temporary peak 각각 제한 | 4.5절 | UE는 임시 예산 하나 |
| sampler LOD clamp를 메모리 회수로 집계하지 않음 | 4.5절 | — |
| reduced-mip allocation 교체 | 5.1절 재할당 교체 | 같다 |
| minLOD/SRV·descriptor snapshot을 frame 경계에서 갱신 | 5.3절 | UE는 명령 순서 |
| IO 완료만으로 resident 선언 금지 | 5.1절 | 같은 방향 |
| 요청 generation·취소·늦은 결과 대조·staging 보존 | 5.2절 | UE는 세대 번호 없음 |
| lease·fence 뒤 회수 | 5.1절 7단계, GX7 | 같다 |
| 최소 tail pin, 실패 fallback, `TargetReady` 구분 | 4.6절 | UE는 fallback 없음 |
| 시네마틱 look-ahead·GPU 준비 대기·job에 실제 residency 기록 | 4.6절(TS4) | UE는 preroll 위치·기한 강제 |
| binding snapshot 논리 크기·명시 LOD·Load 변환 | 5.3절 | UE 변환 미확인 |
| 포화 시 전환 여유분·builtin 교체·무한 retry 금지 | 4.5절 포화와 실패, 4.7절 실패 상한 | UE는 1건 예외 |
| 디버그(desired/budgeted/resident·UV 오류·대기·evict 사유·peak·fallback) | 8절 | UE에는 evict 사유·fallback·peak 표시가 없다 |

## 8. 진단

- 텍스처별: 이상적·예산·상주 mip, 진행 중 전송 단계, 마지막 evict 사유(예산·숨음·취소·포화), 실패 상한, pin owner, fallback 여부.
- 풀별: 상주·고정분·pin 예약·전환 여유분·임시 peak 최대값·IO·decode staging·업로드 바이트.
- 사용 기록별: texel 계수, 거리, 화면 크기 기여.
- 진단 보기(TS4): UV 밀도 정확도, 요구 해상도 시각화.
- 명령: 텍스처 목록, 한 텍스처 추적, 일시 정지, 강제 내림, 실패 상한 해제(명시 재시도), stress 모드.
  - stress 모드는 seed를 둔 결정적 순서 주입이다. IO 완료·fence 완료 gate의 순서를 바꾸고 취소를 끼워 넣는다. 시간 지연을 쓰지 않는다.

## 9. 모듈과 의존

- `TextureStreaming`(Engine/Source/Runtime)은 상주 계획(CPU 전용, 장치 없음)과 mip 전송(RenderBase 위)을 담는다.
- 의존은 RenderBase(렌더 lane, handle, 장치), RenderData(읽는 소스의 계약), Texture(텍스처 메타·설정), Task, Core다. 에셋 파일을 읽는 소스는 WorldIntegration이 만들어 넘긴다.
- World에 의존하지 않는다. 사용 기록은 WorldIntegration이 넣는다.
- 상주 계획은 장치 없이 시험한다. 사용 기록·관찰 지점·메타를 넣고 요청 목록을 단언한다.
- **실행 중 스트리밍 상태의 위치.** 자산 객체(AssetSystem 12.1절의 `StreamableRenderAsset`)에는 게임 lane만 읽고 쓰는 값만 transient로 둔다. 스트리밍 표 handle 하나(UE `StreamingIndex`에 해당)가 그것이다.
  - 다음 상태는 이 모듈의 표에 둔다: 상주 mip 수(렌더 lane이 교체를 게시할 때 바뀐다), 진행 중 전송과 요청 세대(5.2절), 갱신 대기, 강제 상주·시네마틱 mip 사용 같은 실행 중 판정, mip 변경 통지 구독. 렌더 lane이 바꾸는 값을 게임 lane 객체에 직접 쓰지 않기 위해서다(RenderBase 5절 lane 소유).
  - 게임 쪽이 상주 mip 수를 읽어야 하면 sync 지점에서 표의 값을 복사한 snapshot으로 읽는다. 저장 설정(NeverStream·전 mip 강제 상주·NumCinematicMipLevels)은 자산 필드이고, 상주 계획이 메타로 읽는다(4.4절).

## 10. 단계와 완료 기준

착수는 화면 마일스톤 뒤다. 시험은 sleep 없이 IO·fence 완료를 gate로 막아 순서를 만들고 결정적으로 단언한다.

| 단계 | 내용 | 선행 | 완료 기준(계획 TX) |
|---|---|---|---|
| TS1 | 상주 계획(4절 1차 범위: 사용 기록·관찰 지점·확정 보임 신호·식·허용 범위·비스트리밍·예산 배분·hysteresis·요청 목록·실패 상한), 진단 통계 | 화면 마일스톤, A5 메타 | TX02: 다중 지점·이동·해상도·UV 변경·비정방형 텍스처·크기 기반 UV의 이상적 mip 기준값. 고정 snapshot에서 한 프레임 계산과 N프레임 분할 계산의 결과 동일, 호스트 사이 같은 결과, 정렬 전순서 |
| TS2 | mip 전송(재할당, 2D·2DArray·Volume), staging pool, hash 검증, 바인딩 snapshot·논리 handle 해석, 셰이더 helper | TS1, GX4(TS2a), 이미 있는 GX5·GX7·GX8, `StreamedBulkIo`(시험은 완료를 gate로 막는 구현을 끼운다) | 단계 나누기는 5.6절. TX01(손상 mip의 `CorruptData`), TX04(IO·업로드 취소·revision·device 교체의 stale 게시 0, 부분 성공 조건), TX05(늦은 제출·작은 staging에서 fence 전 재사용 0), mip별 색 텍스처로 올림·내림 픽셀 대조(D3D12·Vulkan·GLES 미리보기), 명시 LOD·Load 변환 시험, 게시 전후 그래프 import lease |
| TS3 | 예산 항목 분리, 임시 peak 승인·상한 검증, 전환 여유분, pin 승인·철회, 포화 시 builtin 교체, 장치 할당 실패, fallback·`TargetReady` 구분, 장치 손실 복구 | TS2 | TX03(pin·요청 포화에서 상주·임시 peak 준수, 예산 강제 감소 뒤 진척·pin 철회 통지), TX06(cold·누락·폭주에서 fallback 유지, `TargetReady` 오표시 0), TX08(이동·언로드 누수 0, mip 진동·IO·CPU·GPU 비용 계측) |
| TS4 | 시네마틱 look-ahead·기한 pin·준비 gate·job residency 기록, capture·split-screen·World 가중, 보이는 mip 먼저 분할 요청, 텍스처별 예산 bias, 진단 보기 | TS3 | TX07(Forward+·Deferred·upscale·컷씬·offscreen 준비 gate 회귀) |
| TS5 | 메시 LOD 스트리밍(4.9절): LOD 덩어리 메타·상주 LOD·요청 LOD·LOD별 버퍼 생성·반납·메시 전용 풀 설정 | TS3, 메시 에셋 MA2(정적)·MA5(skinned), Renderer RS0 | 텍스처와 같은 시험 틀: IO 완료 gate, 상주 하한보다 자세한 LOD를 그리지 않음, 풀 공유·분리 두 경우의 예산 회계, 결정성 |
| TS-OP | 선택 mip(4.3절): 처음 업로드가 위 mip O개를 건너뜀(완료 2026-12-02), 가용 상태에 따른 `maxMips` 상한과 선택 mip 올림·`NotFound`/`CorruptData` 구분(5.4절)은 TS2 때 | AssetSystem OP1·OP2 | 처음 업로드: O = 0은 그대로, O = 1은 mip 1 크기로 바뀌고 선택 entry를 읽지 않음, O > 스트리밍 수는 `CorruptData`(PlatformTextureSourceTests). TS2 때: Absent에서 `maxMips` = N − O·재요청 0, Corrupt에서 실패 상한 기록 |
| 후속 | copy queue 비동기 생성, Cube·CubeArray 스트리밍, 레벨 정적 빌드 데이터, bindless descriptor 버전, 부분 상주, 가상 텍스처 | — | — |

## 11. 결정 사항

2026-11-19 T1–T8을 권장안대로 확정했다(사용자 지시 "결정사항들은 권장안대로 하면됨"). T9는 그때 보류였고 2026-11-20 권장안으로 확정했다(사용자 지시 "MA2 전 결정 사항들도 권장안대로", 4.9절).

| ID | 결정 | 내용 | 상태 |
|---|---|---|---|
| T1 | 화면 크기 입력 | 표본 해상도 = 렌더 폭 × 2^(−텍스처 mip bias). temporal upscale은 출력 해상도, Native·Spatial은 렌더 해상도와 같아진다. 계획 9.5절 문구를 개정한다 | 확정(2026-11-19) |
| T2 | 방향 정보 | 전방위 거리 + 확정 보임 신호(UE와 같다) | 확정(2026-11-19) |
| T3 | 보임 신호를 화면 마일스톤 렌더 기반에 넣을지 | 넣는다. 렌더러가 사용 기록별 마지막 그린 프레임을 완료 통지로 돌려준다 | 확정(2026-11-19) |
| T4 | 재질 sampling scale 공급 | 머티리얼 시스템 전에는 명시 값 + 기본 1. 머티리얼 컴파일러가 생기면 셰이더 빌드 결과로 공급(셰이더 시스템 후속 항목) | 확정(2026-11-19) |
| T5 | Cube·CubeArray·2의 거듭제곱이 아닌 크기의 스트리밍 | 1차는 UE처럼 비스트리밍, 후속에서 다시 본다 | 확정(2026-11-19) |
| T6 | 명시 LOD·`Load` 처리 | 셰이더 helper(`textureSize`로 상주 base 계산) + helper 없는 사용은 진단하고 전체 상주로 돌린다(5.3절) | 확정(2026-11-19) |
| T7 | 교체 게시 단위 | 프레임 경계 snapshot(계획 9.5절, 결정성). 지연이 한 프레임 늘어난다 | 확정(2026-11-19) |
| T8 | 상주 꼬리 기본값 | max(1, 형식 mip tail, 7) + 블록 4×4 규칙(UE와 같다) | 확정(2026-11-19) |
| T9 | 메시 LOD 스트리밍과 풀 공유 | 같은 상주 계획·전송·예산을 쓰고 LOD가 스트리밍 단위(LOD당 덩어리 하나), 스트리밍 LOD 수는 메시별 플랫폼 값·LOD 그룹 기본값, 가장 낮은 LOD는 늘 상주, 요청 LOD는 렌더러 LOD 선택식과 같은 식, 예산은 기본 공유 + 메시 전용 풀 크기 설정(음수 = 공유), LOD별 버퍼 생성·반납(4.9절, UE 5.8과 같다) | 확정(2026-11-20) |

## 12. 다른 문서 개정

| 문서 | 위치 | 개정 | 상태 |
|---|---|---|---|
| EngineImplementationPlan | 9.5절 | "render resolution"을 표본 해상도로(T1), 이 문서 참조 | 반영(계획 개정 1.14) |
| RenderBase | 4.4절 GX1·GX4·GX5·GX7·GX8 | 6절 요구를 더한다 | GX 구현 때 함께(TS2) |
| RenderBase | 6.5절 상주 꼬리 기본값, 메타 hash | 4.3절 값으로 확정(T8), 덩어리 hash를 메타에 넣는다 | 반영됨(6.5절에 기본값 7·덩어리 hash가 이미 있다) |
| RenderBase | 5.2절 완료 통지 | 보임 신호(T3)와 전송 완료 통지 | 반영(렌더 기반 개정 25) |
| AssetSystem | A5 플랫폼 데이터 메타, 12.5절 LOD bias | 덩어리 hash, 상주 꼬리 계산 규칙(4.3절), 시네마틱 mip을 쿠킹 편향에 넣지 않는 규칙(4.3절), 메시 UV 밀도(메시 에셋 단계) | 반영(AssetSystem 개정 12, 12.1절 `TexturePlatformData`·12.5.1절, 2026-11-20). 메시 UV 밀도는 메시 에셋 스펙에 반영(MeshAnimationAssets 4.3절 `MeshUvDensity`, 2026-11-20) |
| ShaderSystem | 셰이더 helper | 스트리밍 텍스처의 명시 LOD·Load 변환 helper와 진단(T6) | 반영(셰이더 시스템 개정 20, 5.2절) |

## 13. 개정 이력

- 개정 11(2026-12-28): TS2b의 구현을 적었다(5.6절 `MipTransferQueue`). 렌더 lane 작업을 읽기 완료 callback이 아니라 게임 lane의 `Update`가 내도록 5.1절을 고치고, 읽기를 `RenderStreamSource`로 받게 해 AssetRuntime 의존을 뺐다(9절).
- 개정 10(2026-12-28): TS2의 구현 설계를 적었다(5.6절). 읽기를 끝낸 뒤에 장치 텍스처를 만들도록 순서를 바꾸고(5.1절), mip 구간 복사를 업로드 기록에 쌓는 `CopyTextureMips`로, 바인딩 snapshot을 handle이 가리키는 장치 텍스처의 교체(`ExchangeTexture`)로 정했다. mip 검증은 `StreamedBulk`의 블록 해시가 한다. 장치 할당 크기 조회(GX1)는 TS3으로 옮겼다.
- 개정 9(2026-12-28): TS1을 시작하며 구현 설계를 적었다(4.10절). 사용 기록의 종류 셋, 기록이 없는 텍스처의 규칙(UE의 unknown reference), 주기의 snapshot 방식, 임시 상한으로 최대 mip을 낮추는 규칙, 실패 상한의 API를 정했다. 취소 조건에서 "너무 적게 올릴 때"를 뺐다(4.7절 — UE의 기본 설정이 취소하지 않는다). 품질·메모리 등급의 해석은 TS2로 옮겼다. 상주 꼬리는 풀에서 미리 빼지 않고 텍스처의 크기로 센다(UE와 같다). 코드 리뷰를 반영했다: 확정 전의 그린 신호를 받지 않음, 주기 중에 바꾼 기록과 상주 값의 처리, 막힌 내림의 자리 예약, 내림의 실패, 관찰 지점이 없을 때 최근에 그린 것을 지킴, 기록 모으기를 조각마다 나눔.
- 개정 1(2026-11-16): 초안이다. UE 5.8.4 텍스처 스트리밍 조사 두 갈래를 종합했다.
  - 정책: 수요·식·허용 범위·예산·요청
  - 실행: 갱신 상태 기계·IO·재할당·교체·취소·RHI 요구
  - 사용자 분담 결정에 따라 렌더 세션 문서다.
- 개정 2(2026-11-16): 리뷰 1건(UE 근거 약 50곳 대조, 차단 2·중요 12·사소 다수)을 반영했다.
  - 차단:
    - 부분 성공을 같은 revision·device의 계획상 취소로 한정했다. revision 교체 때는 공유 mip을 복사하지 않는다(5.2절).
    - descriptor를 제자리에서 덮어쓰지 않는다. 논리 handle을 그래프 구성 때 snapshot으로 해석하고, bindless는 index를 버전으로 관리한다(5.3절).
  - 중요:
    - 셰이더 helper 입력: 논리 크기는 불변 상수, 상주 base는 `textureSize`로 계산한다.
    - 시네마틱 mip 쿠킹 규칙을 정했다.
    - `MipLoadOptions` 해석을 바로잡았다.
    - 큰 전환의 기아 방지: 상한 검증과 예산 bias를 두었다.
    - 포화 시 builtin 교체, pin 철회, pin 이중 집계 제거, 장치 할당 실패를 정했다.
    - 실패 상한을 두어 무한 재시도를 막았다.
    - hash 검증 단계(TX01)를 더했다.
    - 장치 손실 복구를 정했다.
    - 전이(GX5)와 제출 순서, 게시 전후 그래프 lease를 정했다.
    - 주기 snapshot·확정 보임 신호·정렬 전순서로 결정성 계약을 한정했다.
    - 여러 World(editor·Tryout) 수요를 넣었다.
  - 사소:
    - 표본 해상도(T1 UpscaleMode 조건).
    - `ceil(log2)`를 지수 비트로 계산한다.
    - stress 모드를 seed 순서 주입으로 바꿨다.
    - GLES 압축 업로드와 PBO를 구분했다. Core 압축 모듈을 쓴다고 명시했다.
    - TS2 선행에서 GX2를 빼고 GX5를 넣었다.
    - 누락된 9.5절 요구를 더했다: sampler clamp 비집계, job residency, decode staging, 비정방형 시험.
    - Volume의 subresource를 정정했다.
    - 절 참조를 정정했다.
  - 사실 정정:
    - sleep 폴링 경로(`ES/RenderAssetUpdate.cpp:75`)
    - UnrealClient 줄
    - 유지·로드 우선순위 가중치의 정확한 조건
    - 비동기 task 시점
    - 숨은 축소 예외·범위 mask·보임 전용 boost
    - D3D12 bindless의 새 heap 할당
- 개정 3(2026-11-17): 9절에 실행 중 스트리밍 상태의 위치를 적었다. 자산 객체에는 표 handle만 두고, 상주 mip 수·전송·요청 세대·갱신 대기·통지는 이 모듈의 표에 둔다(AssetSystem 개정 8의 `StreamableRenderAsset` 도입에 맞춤).
- 개정 4(2026-11-19): 11절 결정 T1–T8을 권장안대로 확정했다(T9는 보류). 12절 다른 문서 개정에 상태 열을 두고 계획 9.5절(표본 해상도, 개정 1.14)·렌더 기반 5.2절(보임 신호·전송 완료 통지)·셰이더 시스템 5.2절(명시 LOD·`Load` helper와 진단)을 반영했다. 렌더 기반 6.5절은 이미 반영돼 있었고, AssetSystem A5 메타 요구는 에셋 세션에 전달한다.
- 개정 5(2026-11-20): 메시 에셋 스펙(MeshAnimationAssets 개정 2)의 요구 MR3을 11절 T9에 적었다(메시 LOD를 스트리밍 단위로, 정할 것 세 가지, MA2 전에 정함). 12절 AssetSystem 행의 메시 UV 밀도를 메시 스펙 4.3절로 연결했다.
- 개정 7(2026-11-20): 4.3절 시네마틱 mip 규칙을 UE 5.8과 맞췄다. 쿠킹 편향에 시네마틱 mip을 넣지 않고(쿠킹 상위 mip이 시네마틱 mip), 시네마틱 pin이 아닐 때 런타임 bias로 `NumCinematicMipLevels`만큼 뺀다. 에셋 세션이 AssetSystem 개정 12에 A5 요구를 반영하면서 지적했다. 12절 AssetSystem 행을 반영 완료로 바꿨다.
- 개정 8(2026-12-02): 선택 mip을 넣었다(AssetSystem 21.1절 9번 렌더 개정 요청). 4.3절 선택 mip 규칙(가용 상태가 Available이 아니면 `maxMips` ≤ N − O, 처음 업로드는 위 mip O개를 건너뜀, 논리 크기는 mip 0, O > 스트리밍 수는 손상), 5.4절 `NotFound`·`CorruptData` 구분, 10절 TS-OP 행을 더하고 후속에서 optional mip을 뺐다.
- 개정 6(2026-11-20): T9를 권장안으로 확정했다(사용자 지시 "MA2 전 결정 사항들도 권장안대로"). 4.9절 메시 LOD(UE 5.8 근거, 같은 상주 계획·LOD 덩어리·상주 LOD·요청 LOD·예산 공유와 메시 전용 풀 설정·LOD별 버퍼 전송), 10절 TS5를 더했다.
