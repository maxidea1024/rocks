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
  - 강제·terrain·"huge가 아니고 LooksLowRes" +2048
  - 보임 +1024
  - "huge가 아님"(8 MiB 미만, Lightmap·Shadowmap 제외) +512
  - 높은 우선순위 그룹 또는 200 KiB 이하 +256
  - 숨음은 마지막 렌더 시간에 따라 감소
- 남으면 이미 상주한 mip을 유지한다(사실상의 강등 hysteresis, `ES/AsyncTextureStreaming.cpp:552–589`).

**요청.**
- 텍스처당 진행 요청은 1개다(`ES/StreamingTexture.cpp:574`).
- 임시 메모리 예산은 50 MB이며 새 텍스처 전체 크기로 센다. 상한을 넘어도 방향별로 이번 목록의 첫 요청은 늘 허용한다. 진행 중인 요청이 있는지는 보지 않는다. 그러지 않으면 큰 요청이 끝나지 않기 때문이다(`ES/AsyncTextureStreaming.cpp:970–1019`).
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
