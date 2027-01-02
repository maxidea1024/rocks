## 6. 장치 자원 수명

### 6.1 UE 5.8 방식

- 렌더 쪽 자원 기반 객체가 장치 자원 초기화·해제 가상 함수와 초기화·해제·갱신 함수를 가진다(`RC/Public/RenderResource.h:36, 83–108`). 초기화 상태로 소멸하면 Fatal이다(`RC/Private/RenderResource.cpp:247–256`).
- 게임 스레드는 자원 포인터를 캡처한 명령으로 초기화·갱신·해제를 넣는다(`:290–390`).
- 전역 자원은 단계 목록에 올렸다가 RHI 준비 뒤 일괄 초기화한다(`:121–140`, 호출 예 `D3D12RHI/Private/Windows/WindowsD3D12Device.cpp:2029`). 장치 재생성 때는 목록 전체를 해제하고(`:113–118`), 기능 수준이 바뀌면 그 수준이 다른 자원만 다시 만든다(`:142–162`). iOS는 첫 초기화 뒤 목록을 비운다(`:136–139`).
- 지연 정리는 프레임 끝 동기 한 번 뒤 delete(`RC/Private/RenderingThread.cpp:1323–1419`), RHI 자원은 참조 0에서 지연 삭제 목록(`RHI/Private/RHIResources.cpp:46–58`).

### 6.2 Rocks 규칙

- **장치 자원 소유자.** 렌더 lane 쪽 객체로, 장치 handle과 상태(`Pending`·`Ready`·`Failed`·`Retired`)를 가진다. 게임 lane은 생성 요청 때 곧바로 `RenderHandle`을 예약받고(5.4절), 실제 장치 자원 생성은 렌더 lane 작업이 한다. 생성이 실패하면 `Failed`가 되고 완료 통지로 알린다.
- **준비 전 사용.** `Pending`·`Failed` handle을 그리기에 쓰면 그 그리기는 내장 대체 자원(형식·차원이 맞는 typed fallback, 계획 9.6절)을 쓰고 진단 계수를 올린다.
- **회수.** 게임 lane의 해제 요청은 `Retire` lane 작업이다. 게임 lane은 last-use를 모르므로 `Retire`는 handle만 받고, last-use는 렌더 lane과 장치의 내부 집계가 정한다(계획 11.2절 "RHI 내부 last-use 집계가 최종 기준"). `Retire`는 새 lease를 막고, 이미 승인된 기록(그래프 import·기록 packet)의 lease와 마지막으로 쓴 모든 queue의 `GpuFencePoint`가 끝난 뒤 장치 자원을 해제하며, 회수 완료를 통지한다.
- **소멸 진단.** `Ready` 상태로 소유자가 파괴되면 모든 구성에서 `Retire` 경로로 넘기고, Development에서는 진단을 더한다(누수 Gate, 계획 29.6절).
- **장치 재생성.** 장치 손실 뒤 새 device epoch에서 소유자 목록을 다시 초기화한다. 구 장치 handle은 stale이다(계획 11.2절 device epoch, 9.6절 BR04). 장치 능력이 바뀌는 경우(장치 교체)도 같은 경로다.
- **갱신.** 버퍼·텍스처 내용 갱신은 GX8 업로드 ring을 쓰는 lane 작업이다. 같은 프레임 안 갱신 순서는 lane FIFO가 보장한다.
  - **앞 제출과의 순서(개정 72 — Renderer 22.7절).** `Device::UpdateBuffer`의 복사는 다음 제출 앞에서 같은 queue로 실행되고, **앞 제출의 같은 버퍼 읽기·쓰기가 끝난 뒤** 실행된다(WAR·WAW). Vulkan backend는 업로드 복사 앞에 barrier를 건다(`VulkanUpload.cpp`). D3D12는 같은 queue에 연이은 `ExecuteCommandLists`의 앞 일이 끝난 뒤 다음 일이 실행된다(Microsoft "Executing and synchronizing command lists"). D3D11·GL은 드라이버가 같은 자원의 순서를 지킨다. 그래서 GPU가 직전 프레임에 읽는 영역도 다음 프레임 값을 `UpdateBuffer`로 바로 덮어쓸 수 있다(GPU Scene 변환 갱신). 다른 queue(async compute — RS4)가 읽는 버퍼는 이 보장 밖이라 queue 사이 fence가 필요하다.
  - **사각형 갱신(개정 85 — 지형 TNR2, UE `RHIUpdateTexture2D`·`FUpdateTextureRegion2D`).** 편집 붓이 바꾼 heightmap·weightmap texel 사각형만 올린다(UE 지형 편집 `LandscapeEditInterface.cpp:4125` `UpdateTextureRegions` → `RHIUpdateTexture2D`, 경계 보정 `LandscapeEdgeFixup.cpp:1175`). 계약은 다음과 같다.
    - **장치.** `Device::UpdateTextureRegion(TextureHandle texture, uint32 mipLevel, const TextureRegion2D& region, uint64 sourceRowPitch, Span<const uint8> pixels)`. `TextureRegion2D`는 Graphics `DeviceTypes.h`의 값 `{x, y, width, height}`(texel)다. 검사는 모든 backend가 공용 `CheckTextureRegion`(같은 헤더 — 결과 `TextureRegionLayout`: 시작 블록·블록 열·행 수·행 byte)으로 하고, 다시 담기는 `CopyTextureRegionRows`다. UE의 원본 시작점(`SrcX`·`SrcY`)은 두지 않는다 — 호출자가 `pixels`를 사각형 왼쪽 위에서 시작하게 자른다. `sourceRowPitch`는 원본 행(블록 압축이면 블록 행) 사이 byte 수이고 행 byte 이상이어야 한다(UE `SourcePitch`). 필요한 크기는 `sourceRowPitch × (행 수 − 1) + 행 byte`이고 `pixels`가 이보다 작으면 거부, 크면 남는 byte를 읽지 않는다.
    - **대상.** 2D 텍스처 하나(차원 2D, 배열 길이 1, sample 1, 깊이 1, 색·블록 압축 형식 — 깊이 형식은 깊이 타깃이고 비디오는 다중 plane이다)만 받는다 — UE도 2D 함수와 3D 함수가 따로이고 지형은 2D만 쓴다. 기존 `UpdateTexture`와 같이 view·렌더 타깃·깊이 타깃은 거부한다. 블록 압축 형식은 x·y가 블록 크기의 배수이고 width·height가 블록 크기의 배수이거나 mip 끝에 닿아야 한다(D3D12·Vulkan 복사 규칙).
    - **오류.** 모르는 handle `StaleHandle`. mip 범위 밖, 빈 사각형(width 또는 height 0), mip 크기를 넘는 사각형(`x + width > mip 너비` — UE `checkf`는 개발 중 assert, Rocks는 오류), 위 대상·블록 규칙 위반, 행 간격·크기 부족은 `InvalidArgument`. ring·staging을 잡지 못하면 그 오류다.
    - **실행.** `UpdateTexture`와 같은 업로드 기록이다 — 다음 제출 앞에서 같은 queue로 실행되고 앞 제출과의 순서 규칙(위)을 그대로 따른다. backend:
      - **D3D11** `UpdateSubresource`(`D3D11_BOX`). 미룬 업로드 기록(`UploadOp`)은 원본 포인터만 가지므로(`D3D11Upload.cpp` `UploadOp`) 사각형 갱신은 `pixels`를 upload ring(크면 전용 버퍼)에 꽉 찬 행으로 복사한다(호출 뒤 호출자 버퍼가 사라져도 된다).
      - **D3D12** footprint를 직접 만든다: Width·Height = 사각형을 블록 단위로 올린 값, Format = 텍스처 형식, RowPitch = 행 byte를 256 byte(`D3D12_TEXTURE_DATA_PITCH_ALIGNMENT`)로 올린 값, placement offset = 512 byte 정렬(기존 `TexturePlacementAlignment` — `D3D12Upload.cpp:265`). mip 전체로 `GetCopyableFootprints`를 쓰지 않는다. upload ring에 그 행 간격으로 다시 담고 `CopyTextureRegion`(대상 x·y, 원본은 placed footprint)이다.
      - **Vulkan** ring에 꽉 찬 행으로 다시 담고 `vkCmdCopyBufferToImage`(`bufferRowLength` = 0(꽉 찬 행), `bufferOffset`은 texel 블록 byte의 배수이자 4의 배수, `imageOffset`·`imageExtent`, 앞 barrier는 기존 텍스처 업로드와 같다).
      - **GL ES**에는 ring이 없다 — `UpdateTexture`가 바로 `glTexSubImage2D`를 부르고 `UploadStats`가 비어 있다(`GlesDeviceTransfer.cpp:70–109`). 사각형 갱신도 바로 부른다: 비압축은 `GL_UNPACK_ROW_LENGTH` = 행 간격 ÷ texel byte(나누어떨어지지 않으면 임시 버퍼에 꽉 찬 행으로 담는다), 부른 뒤 `GL_UNPACK_ROW_LENGTH`를 0으로 되돌린다. 블록 압축은 `glCompressedTexSubImage2D`이고 행 간격이 꽉 찬 값이 아니면 임시 버퍼에 꽉 찬 행으로 담는다.
      - **Metal** blit `copyFromBuffer:...toTexture:destinationOrigin:`(Mac 빌드 확인은 Mac 차례).
    - **lane.** `RenderLane::UpdateTextureRegion(RenderHandle texture, uint32 mipLevel, const TextureRegion2D& region, uint64 sourceRowPitch, RenderBlob&& pixels)`. 행 간격을 따로 받는다(lane은 텍스처 형식을 모르므로 blob 크기에서 행 byte를 되짚을 수 없다 — 꽉 찬 행이면 행 byte를 준다). 검증·Ready 아닌 handle 처리·FIFO 순서는 `UpdateTexture`와 같다(5.2절 갱신 작업 — 장치의 `InvalidArgument`는 그 갱신만 버린다). `RecordingDevice`(RenderBase 시험)도 기록한다(`Op::UpdateTextureRegion`, `LastTextureRegion`).
    - **시험.** 장치별(D3D11·D3D12·Vulkan(lavapipe)·GL ES): mip 0·mip 1의 가운데 사각형을 바꾼 뒤 readback이 사각형 안은 새 값, 밖은 옛 값; 행 간격이 행 byte보다 큰 원본; 같은 프레임에 전체 갱신 → 사각형 갱신 순서; 거부 묶음(빈 사각형, 범위 밖, 배열·3D·렌더 타깃, 블록 정렬 위반, 크기 부족 — 거부 뒤 내용 그대로). lane: 시험 장치 기록 순서와 Ready 전 handle 버림.
    - **구현(개정 86 — 지형 TNR2, 2026-12-18).** 공용 검사 `CheckTextureRegion`·`CopyTextureRegionRows`(Graphics `DeviceTypes.cpp`, 단위 시험 `TextureRegion_*` 6). backend: D3D11은 ring에 꽉 찬 행으로 옮겨 `UploadOp`(box = 블록 끝까지 올린 texel 좌표), D3D12는 직접 만든 footprint(행 간격 256 정렬, 시작 512 정렬)와 `CopyTextureFrom`의 대상 x·y, Vulkan은 꽉 찬 행·`CopyOffsetAlignment` 시작·`MipLayerBarriers`, GL ES는 바로 `TexSubImage2D`(`GL_UNPACK_ROW_LENGTH` 뒤 0으로 복원, 나누어떨어지지 않거나 압축이면 임시 버퍼), Metal은 `UploadOp::origin`(Mac 빌드 확인은 Mac 차례). D3D11 staging 텍스처(staging 업로드·`ReadTexture`)는 블록 압축 mip 끝의 부분 블록을 블록 끝까지 올려 만든다(BC1 2×2 mip readback에서 드러난 기존 결함 — debug layer 101). lane `ContentUpdate`에 사각형·행 간격, `RecordingDevice` `Op::UpdateTextureRegion`. 장치 시험은 Sandbox `--self-test` 업로드 검사 `RunTextureRegion`(전체 갱신 뒤 사각형, 넓은 행 간격, mip 1, 배열·3D·렌더 타깃 거부 — `ReadTexture`로 texel 확인)와 `RunTextureRegionCompressed`(BC1 블록 하나, 2×2 mip의 부분 블록, 블록 정렬 위반 거부 — 블록 byte 확인, GL ES는 압축 텍스처를 읽지 못해 성공만), lane 시험 `RenderLane_TextureRegionUpdateReachesDeviceInOrder`.

### 6.3 내장 자원 팩 초기화

5.5절 시작 순서에서 엔진 셰이더 집합 검사 뒤, `BuiltinReady` 전에 만든다. 계획 9.6절 팩이 fallback 셰이더(cooked shader variant)를 포함하므로 셰이더 집합 검사가 먼저다. UE와 다른 점: 정적 초기화 목록에 기대지 않고, 생성 실패 시 `BuiltinReady`를 게시하지 않으며 시작이 실패한다(UE에는 준비 완료 gate와 생성 실패 경로가 없다). 1차 내용은 11.1절이다.

### 6.4 완료 기준(RB2)

- 계획 11.2절 API04(recording·cancel·late submit·자원 교체·builtin·GPU completion 수명), 9.6절 BR02–BR04, BR01은 11.1절 1차 팩 범위로 판정한다(error material·글꼴은 그 단계에서 범위를 넓힌다).
- `Pending`·`Failed` handle 그리기의 대체 자원 사용과 계수.
- `Retire` 뒤 lease가 남은 동안 회수 0건, fence 완료 이벤트 뒤 회수(이벤트를 gate로 막아 단언).
- 장치 재생성 뒤 구 handle 사용이 stale 오류.

### 6.5 텍스처 플랫폼 데이터 입력 계약

AssetSystem A5가 쿠킹하는 텍스처 플랫폼 데이터를 렌더(GPU 업로드·텍스처 스트리밍)가 읽는 계약이다. 에셋 세션과 합의했다(2026-11-16). 분담은 다음과 같다. 압축(BC·ASTC·ETC2)·색 보정은 에셋 빌드(A 단계, 에셋 너겟 키)가 맡는다. GPU 업로드·스트리밍·mip 상주는 렌더가 맡는다. 무손실 원본 bulk는 에디터 전용이며 쿠킹 데이터에 들어가지 않으므로 렌더는 읽지 않는다. 플랫폼 데이터는 TargetProfile마다 만들고 에셋 너겟 키로 캐시한다(형식 선택이 프로필에 걸린다).

**UE 5.8 대응.**
- 플랫폼 데이터는 크기·cube 여부·slice 수·픽셀 형식·플랫폼별 추가 데이터(mip tail 수 포함)·mip 배열을 가진다(`Engine/Classes/Engine/Texture.h:880–895`).
- mip 하나는 크기(SizeX·SizeY, depth 또는 array 크기를 담는 SizeZ)와 bulk 하나를 가진다(`Engine/Public/TextureResource.h:45–57`).
- cube는 한 mip의 bulk 안에 face를 이어 둔다(`Engine/Private/TextureCube.cpp:392`). face 순서는 +X·−X·+Y·−Y·+Z·−Z다(`RHI/Public/RHIDefinitions.h:506–515`).
- 쿠킹은 mip을 셋으로 나눈다. optional(선택 다운로드)·스트리밍(별도 파일)·inline(에셋과 함께 상주)이다. inline 꼬리는 기본 7개와 형식 mip tail 수 가운데 큰 값이다(`Engine/Private/TextureDerivedData.cpp:1644, 3374–3392`, `Engine/Private/TextureDerivedDataTask.h:32`).

**메타.** 텍스처마다 다음을 가진다.
- 차원(2D·Cube·3D·2DArray·CubeArray).
- 형식·sRGB·swizzle. 모두 GraphicsTypes 값이다.
- 기준 크기: 폭·높이, 그리고 depth(3D) 또는 slice 수(array). cube는 face 6 × cube 수다.
- mip 수와 상주 꼬리 mip 수.
- mip마다: 크기(폭·높이·depth), 바이트 크기(패딩 제외), 덩어리 hash(Core 공용 hash. 스트리밍 전송이 읽은 뒤 대조한다, [텍스처 스트리밍](../TextureStreaming/05-MipTransfer.ko.md) 5.1절), 위치(상주 꼬리 덩어리 안의 오프셋, 또는 스트리밍 덩어리 id·오프셋).
- 렌더는 상주 mip 수를 다시 계산하지 않고 메타 값을 쓴다.

**바이트 배치.**
- mip-major: 큰 mip(0)부터 둔다. 스트리밍이 mip 하나의 모든 slice를 함께 올리기 때문이다.
- 한 mip 안의 순서:
  - array는 slice 0부터.
  - cube는 face +X·−X·+Y·−Y·+Z·−Z 순(UE와 같다).
  - cube array는 cube 0의 face 6개, 다음 cube 순.
  - 3D는 z 0부터.
- 2D 이미지 하나 안은 첫 행이 위이고 행 사이 padding이 없다. 지금 `TextureDesc`의 초기 픽셀 규칙(`Engine/Source/Runtime/Graphics/Public/Graphics/DeviceTypes.h:108–128` 주석)을 확장한 것이다.
- 블록 압축 형식은 블록 행 단위다. 크기는 ceil(폭/블록 폭) × ceil(높이/블록 높이) × 블록 바이트다.
- 장치 정렬(D3D12 행 pitch 256 byte, placed 자원 정렬 등)은 렌더 업로드(GX8)가 맞춘다. 에셋 데이터는 장치 정렬을 담지 않는다.

**스트리밍 단위와 정렬.**
- 스트리밍 mip은 mip마다 따로 읽을 수 있는 덩어리 하나다.
- 상주 꼬리(가장 작은 mip들)는 한 덩어리로 묶어 에셋과 함께 읽는다.
- 상주 꼬리 mip 수는 max(설정한 최소 상주 mip 수, 형식이 요구하는 mip tail 수)이고, 쿠킹 때 정해 메타에 적는다. 최소 상주 mip 수의 기본값은 7이고, 블록 압축 형식은 가장 작은 스트리밍 mip이 블록 4×4 이상이 되도록 늘린다(UE와 같다, [텍스처 스트리밍](../TextureStreaming/04-ResidencyPlan.ko.md) 4.3절).
- 스트리밍 덩어리의 시작 오프셋은 파일 안에서 4 KiB 정렬이고 패딩은 0으로 채운다. 메타의 크기는 패딩을 뺀 실제 크기다. 나중에 unbuffered 비동기 읽기나 mmap을 쓸 여지를 남기려는 것이고, 지금 직접 I/O를 쓰지는 않는다. 상주 꼬리 덩어리 안의 mip 오프셋은 16 byte 정렬이다.
- 덩어리를 패키지 안에 둘지 별도 파일에 둘지는 AssetSystem A1 패키지 형식이 정한다.

**직렬화.** 형식·sRGB·swizzle·차원은 GraphicsTypes가 가진 고정 번호표와 안정 이름(텍스트·JSON용)으로 기록하고 enum 순서 값을 쓰지 않는다. 번호는 한 번 정하면 재사용하지 않는다. 렌더 쪽 장치 형식 변환도 이 번호표를 기준으로 한다.

**swizzle의 뜻과 적용(2026-11-25 에셋 세션 합의, 개정 48).** 메타의 swizzle은 UE sampler type 계약 데이터다(단일 채널 복제, 노멀 채널 배치 — AssetSystem 12.4.3·12.16.4절). 렌더는 이것을 view swizzle로 적용하지 않는다.
- 텍스처 view swizzle은 늘 항등이다(`TextureDesc::swizzle` 기본값). 셰이더가 sampler type에 따라 복제한다. UE도 같다: 머티리얼 셰이더가 sampler type별 함수로 단일 채널을 복제한다(`Engine/Shaders/Private/MaterialTexture.ush:168–204`, sampler type은 `MaterialExpressionUtils.cpp` `GetSamplerTypeForTexture`).
- 값(개정 63 — AssetSystem 12.4.3절 테이블, TC2): swizzle은 CompressionSettings만으로 정해지고 출력 형식과 무관하다.
  - Grayscale·LinearGrayscale·Alpha·DistanceFieldFont는 `.rrrr`이다.
  - Displacementmap은 `r001`이다. Color sampler라 복제하지 않는다(형식 규칙대로 읽은 값 그대로 — 단일 채널 형식은 장치가 이미 (r, 0, 0, 1)로 읽는다).
  - Normalmap은 `rg01`이다(BC5와 비압축 대체 BGRA8·RGBA8 모두). Normal sampler다: 셰이더가 x·y를 [-1, 1]로 펴고 z = sqrt(saturate(1 − x² − y²))로 복원한다. UE `UnpackNormalMap`(`Engine/Shaders/Private/Common.ush:1698–1711`)과 같은 뜻이고, 머티리얼은 sampler type `SAMPLERTYPE_Normal`에서 그것을 부른다(`MaterialTexture.ush:227`, `HLSLMaterialTranslator.cpp:6953–6955`). BGRA8 대체의 B 채널(쿠킹이 남긴 z)은 읽지 않는다.
  - 다른 설정(Default·Masks·HDR류·HalfFloat·SingleFloat·BC7·EditorIcon)은 항등이다.
- 이유: D3D11에는 view swizzle이 없다(`DeviceFeatures::textureViewSwizzle`). view swizzle을 쓰면 backend마다 결과가 갈리거나, 셰이더 복제와 겹쳐 두 번 적용된다.
- 셰이더 공용 함수는 `/Engine/Private/Material/MaterialTextureSampling.rsh`(엔진 셰이더 A05)다. sampler type 함수(`ReplicateRedChannel`, 노멀 맵 법선 복원 `DecodeTangentNormal` — 개정 63)와 쿠킹 swizzle 값을 그대로 받는 함수(`ApplyCookedChannelSwizzle` — 텍스처 표시처럼 sampler type 대신 메타를 읽는 도구용)를 둔다. 머티리얼 생성 코드는 sampler type 함수를 쓴다(MS 단계).
- 텍스처 표시(`Debug/TextureInspector.rsf`)는 swizzle이 `rg01`이면 노멀 맵으로 보고, swizzle 뒤 `DecodeTangentNormal`로 복원한 법선 n을 n × 0.5 + 0.5 색으로 보인다(표시 방식 `Normal`, 개정 63). UE 텍스처 편집기 미리보기와 같은 표시다(`SimpleElementTexture2DPreviewPixelShader.usf:115–121` — `UnpackNormalMap` 뒤 `Normal.xyz * 0.5 + 0.5`). `rg01`은 Normalmap에만 쓰이므로 표시 쪽이 따로 CompressionSettings를 받지 않는다.
- `TextureDesc::swizzle`(view swizzle) 기능 자체는 장치 계약에 남는다(D3D12·Vulkan·GLES 시험, A0-G). 쿠킹 텍스처 경로가 쓰지 않을 뿐이다.

**블록 압축 형식과 비압축 대체(개정 63 — 에셋 빌드 TC2, AssetSystem 12.17.5절·12.16절).** 쿠킹 형식은 에셋 빌드가 정하고 렌더 업로드는 받은 형식을 그대로 올린다(압축 해제·채널 재배치 없음).
- 데스크톱(Windows·Mac) 쿠킹: 최상위 mip 두 변이 4의 배수면 Default·Masks → BC1·BC3(원본 알파로 고르는 AutoDXT — sRGB는 `BC1UnormSrgb`·`BC3UnormSrgb`), Normalmap → `BC5Unorm`, Alpha → `BC4Unorm`이다. TC3부터(AssetSystem 12.17.6) BC7 → `BC7Unorm`·`BC7UnormSrgb`(알파가 있으면 알파 프로필 — 형식은 같다), HDR_Compressed(float 원본의 기본 설정) → `BC6HUfloat`(알파 없음 — 셰이더는 1로 읽는다)다. TC3 전의 `RGBA16Float`·`BGRA8Unorm(Srgb)` 대체와 `EncoderUnavailable` 경고는 데스크톱에서 없어졌다(개정 65).
- 4보다 작은 아래 mip도 같은 블록 형식이다. 블록 하나이고 크기는 위 "바이트 배치" 공식(블록 수 올림)이다. 블록 배수 검사는 최상위 mip에만 한다(아래 "BC 최상위 블록 배수 아님").
- 비압축 대체는 UE와 같다: 4채널 8비트는 `BGRA8Unorm(Srgb)`(byte 순서 B, G, R, A — 장치 형식이 BGRA8이라 셰이더는 (r, g, b, a)로 읽는다), float 원본은 `RGBA16Float`, Grayscale·Displacementmap·DistanceFieldFont의 회색 원본은 `R8Unorm`·`R16Unorm`, 회색 원본 + sRGB는 `BGRA8UnormSrgb`다. 전 판의 RG8·RG16·`RGBA16Unorm`·`RGBA8` 기본 출력은 없어졌다.
- Android(TC4 전)는 비압축이다. GLES는 BGRA8 샘플링 보장이 없어 `RGBA8Unorm(Srgb)` 대체(`PlatformFormatFallback` 경고)다. Windows 쿠킹은 GLES 대상이 아니다: Windows의 GLES 미리보기 장치가 BC를 샘플링할 수 있으면 그대로 그리고, 못 하면 `UnsupportedCapability`다(self-test는 NOT RUN 사유 — 18.5절 7항).

**렌더 쪽 검사.** 텍스처를 만들 때 다음을 확인한다(구현은 아래 "업로드").
- 메타의 mip 크기·바이트 크기가 위 공식과 맞는지. 다르면 `CorruptEntry`다.
- 차원·형식 조합을 장치가 지원하는지(`DeviceCaps`, GX1). 지원하지 않으면 `UnsupportedCapability`다.
- 상주 꼬리만으로 GPU 자원을 만들 수 있는지(가장 큰 상주 mip 기준으로 만들고, 스트리밍 mip은 상주가 늘 때 채운다). 텍스처 스트리밍 전(화면 마일스톤)에는 상주 꼬리와 스트리밍 mip bulk를 모두 읽어 한 번에 올린다.

**업로드(SM7, 개정 48 — 18.5절 7항).** RenderBase 쪽은 `CookedTexture.h` 하나다. 에셋 타입(Texture 모듈)을 모르는 중립 입력을 받는다. `TexturePlatformData`와 패키지 bulk를 이 입력으로 바꾸는 일은 텍스처 에셋을 아는 층이 한다. 그 층은 WorldIntegration이다(SM8, 개정 54 — 18.5절 8항): 변환 `PlatformTextureSource.h`와, 텍스처 에셋마다 handle을 예약하고 lease·Retire 순서를 지키는 `TextureRenderCache`다. UE도 장치 자원 만들기는 Engine 모듈의 텍스처 자원 클래스가 하고 RenderCore는 텍스처 에셋을 모른다.
- 입력 `CookedTextureSource`: 차원·형식·sRGB·기준 크기(폭·높이·depth·slice 수)·상주 꼬리 mip 수·샘플러·mip 목록(크기·패딩 제외 byte 수, 스트리밍 mip은 그 bulk byte, 상주 mip은 꼬리 덩어리 안 오프셋)·꼬리 덩어리 byte다. byte는 빌린다.
- 검사 `CheckCookedTexture`(장치 능력 값과 그 형식의 `PixelFormatCaps`를 받는다 — 장치 없이 시험한다) → `graphics::TextureDesc`. 오류는 두 갈래이고, 원인은 `CookedTextureIssue` 칸으로 따로 돌려준다.
  - 데이터가 계약과 다름(`CorruptEntry`)은 `ErrorCode::CorruptData`다(개정 58 — 6.6절, 전에는 `InvalidArgument`). 원인: 모르는 차원·형식, 깊이·다중 plane 형식, 형식의 sRGB와 sRGB 칸이 다름(PX1 (가) — sRGB는 형식에 들어 있다), 0 크기, 차원별 크기 규칙(cube 정사각·slice 6 배수·volume slice 1), mip 수 0·전체 mip 수 초과, mip 크기 사슬, mip byte 수 ≠ 공식, 상주 꼬리 수 0·mip 수 초과, 스트리밍 mip bulk 크기 ≠ byte 수(잘린 bulk), 꼬리 오프셋이 16 byte 정렬 아님·앞 mip과 겹침·덩어리 밖(잘린 꼬리), BC 최상위 블록 배수 아님, 샘플러 값 범위 밖.
  - 장치가 못 함은 `ErrorCode::UnsupportedCapability`다. 원인: 형식 능력(`Sampled`, mip 둘 이상이면 `Mipmaps`, volume이면 `Texture3D`, cube 계열이면 `TextureCube`) 없음, cube array 기능 없음, 장치 한도(`CheckTextureLimits` — 한 변·slice 수) 초과.
- 바이트: 장치 초기 픽셀 배치(`TextureDesc` 주석)가 이 절의 mip-major 배치와 같다. 그래서 mip을 큰 것부터 잇기만 한다(꼬리의 16 byte 정렬 패딩은 뺀다). 블록 압축 형식 크기는 PixelFormat 블록 정보로 계산한다(`PixelFormatImageBytes` — ASTC처럼 블록 배수가 아닌 크기는 블록 수를 올림한다). 장치 행 pitch·정렬은 장치 업로드(GX8)가 맞춘다.
- 샘플러: 쿠킹 값 그대로다(필터·세 축 주소·border 색). `maxAnisotropy` 0은 "장치 기본 이방성"이라 그대로 장치에 넘긴다. 장치가 `Device::DefaultMaxAnisotropy`로 풀고, 렌더러가 CVar `render.max_anisotropy`(UE `r.MaxAnisotropy`, 적용은 `RHI/Public/RHIUtilities.h:699` `ComputeAnisotropyRT`)로 그 값을 정한다(Renderer 33장). 16보다 큰 값은 16으로 자른다.
- 생성: `PrepareCookedTexture`가 검사·묶기를 게임 lane에서 하고(바이트를 `RenderBlob`으로 복사 — 패키지 bulk는 게임 스레드 전용이다), 렌더 lane 작업 `CreateCookedTextureOnLane`이 장치 텍스처를 만들어 `RenderHandle`에 잇고 `ResourceReady`·`ResourceFailed`를 통지한다(6.2절 장치 자원 소유자). 게시 전에 그린 handle은 typed 대체로 그린다(6.2절 "준비 전 사용").
- 패키지 게시에서 시작한다: 쿠킹 텍스처에는 PostLoad hook이 없고(AssetSystem 12.15절 A5k), 샘플러도 쿠킹 때 정해진다. 그래서 업로드는 AssetManager 준비 callback(패키지 공개) 뒤 게임 lane이 낸다(`TextureRenderCache::Update`). 상주 수명은 그 lease가 정한다(lease를 놓기 전에 handle을 `Retire`한다).
- CPU Availability 텍스처(AssetSystem 12.4.1절)는 쿠킹 mip을 올리지 않는다. 그리는 쪽이 내장 검정 2D(`BuiltinTexture::Black2D`)로 대체한다(UE는 쿠킹 때 작은 검정 placeholder를 GPU에 둔다 — `Engine/Private/Texture.cpp:4477–4481`). Availability는 에셋 칸이라 변환 층이 본다.

**후속.** 가상 텍스처(AssetSystem 12.4절), 플랫폼 tiling 배치. 블록 압축 형식 테이블(BC1–7·ASTC·ETC2와 GLES·Android 가용성)는 에셋 세션 압축 단계(AssetSystem 12.17절 TC1–TC5)가 정한다 — BC1·BC3·BC4·BC5는 TC2, BC6H·BC7은 TC3에서 들어왔고(위 "블록 압축 형식과 비압축 대체"), Android ASTC(TC4)가 남았다. 형식 정의·블록 크기·고정 번호표·backend 가용성은 [픽셀 형식](../PixelFormat/05-FormatList.ko.md) 5·6·8·12절이 정하고, 프로필별 형식 선택과 인코더가 에셋 세션 몫으로 남는다. 메타의 "sRGB" 항목은 픽셀 형식 결정 PX1에 따라 형식에 포함되거나 따로 남는다.

### 6.6 손상 데이터 오류(`CorruptData`, 개정 58)

Core `ErrorCode::CorruptData`가 생기며 에셋 계열이 읽기 손상을 `InvalidArgument`에서 옮겼다([AssetSystem 19장](../AssetSystem/19-CorruptData.ko.md), origin 420f68b8). 렌더가 소유한 읽기 경로도 같은 규칙을 따른다(19.1절 테이블 그대로).
- 읽은 byte(쿠킹 텍스처 메타·bulk·꼬리, 쿠킹 셰이더 라이브러리 파일, 매니페스트 사본)가 구조·크기·SHA-256·형식 규칙을 어기면 `CorruptData`다.
- 호출자 인자 오용(빈 경로·null·범위 밖 값 등 desc 입력)은 `InvalidArgument` 그대로다. 장치가 못 함은 `UnsupportedCapability`, 한도는 `CapacityExceeded`, 지원하지 않는 판은 `Unsupported`다.
- 진단(`CookedTextureIssue`·`ShaderSetProblem`·`Problem()` 문장의 `CorruptPackage (...)`)은 그대로이고 오류 값만 바뀐다. 하부의 `CorruptData`는 위층이 그대로 전달한다.

바뀐 함수:

| 함수 | 바뀐 경우 | 전 → 후 |
|---|---|---|
| `CheckCookedTexture`·`PrepareCookedTexture`(`CookedTexture.h`) | `CookedTextureIssue`의 손상 계열(모르는 차원·형식 ~ 샘플러 값 범위 밖, 6.5절) | `InvalidArgument` → `CorruptData` |
| `PackCookedTexturePixels` | 상주 꼬리 수 > mip 수, 스트리밍 bulk 크기 ≠ byte 수, 꼬리 범위 밖 | `InvalidArgument` → `CorruptData` |
| `CookedManifestShaderLibraries::TryCreate` | 매니페스트 backend 이름을 읽지 못함(검증된 매니페스트에는 없다) | `InvalidArgument` → `CorruptData`(빈 `cookedRoot`는 `InvalidArgument` 그대로) |
| `CookedManifestShaderLibraries::ReadLibrary` | 파일 없음·크기·SHA-256 불일치(`CorruptPackage`) | `InvalidArgument` → `CorruptData` |
| `SelectCookedShaderFormat`(`CookedShaderFormat.h`) | 라이브러리 헤더를 읽지 못함 | `InvalidArgument` → `CorruptData` |
| `ShaderSet::OpenCooked`·`OpenFromProvider`(9.2절) | `CorruptLibrary`·`CorruptEntry` 문제 | `DependencyFailed` → `CorruptData`(그 밖 검사 실패는 `DependencyFailed` 그대로, 항목 테이블 할당 실패는 `OutOfMemory`로 바로잡음) |
| `EngineRenderResources::Open`(9.12절) | 위의 손상을 그대로 전달 | `InvalidArgument` → `CorruptData` |
| `MakePlatformTextureSource`(WorldIntegration, 18.5절 8항) | 모르는 차원·PixelFormat 번호·샘플러 enum·swizzle, mip 배열 수 ≠ numMips, 빈 bulk ref | `InvalidArgument` → `CorruptData`. `TextureRenderCache`의 `TextureRenderInfo::error`도 그대로 이 값이다 |

바꾸지 않은 것: 장치 `CreateShader`의 바인딩 layout·GLES 헤더 decode 실패는 장치 계약상 desc 입력 오류라 `InvalidArgument` 그대로다(장치는 파일을 읽지 않는다 — 쿠킹 byte의 손상은 그 전에 `ShaderSet`이 `CorruptEntry`로 거른다). ShaderCore decode 함수는 `ShaderReadStatus`(`CorruptPackage`·`UnsupportedVersion`)를 돌려주며 `ErrorCode`가 없다.

### 6.7 자원을 나누어 놓는 heap(개정 139)

D3D12에서 자원마다 `CreateCommittedResource`를 부르면 드라이버가 그때마다 메모리를 잡는다. 자원을 많이 만드는 프레임은 그만큼 멈춘다. 데모에서 골짜기를 켜기 시작하면 렌더 스레드가 1–2초 섰고, 스택 표본은 거의 모두 이 호출 안이었다.

3070 Ti에서 자원 하나를 만드는 시간이다(ms, 세 번 잰 범위, 다른 빌드가 도는 중).

| 자원 | committed | committed, `CREATE_NOT_ZEROED` | heap에 놓기(heap 만들기 포함) |
|---|---|---|---|
| 256 BC7 텍스처 | 0.26–0.35 | 0.29–0.33 | 0.02–0.03 |
| 1024 BC7 텍스처 | 0.43–0.75 | 0.40–0.66 | 0.09–0.17 |
| 2048 BC7 텍스처 | 0.64–1.77 | 0.63–1.78 | 0.29–0.65 |
| 64 KiB 버퍼 | 0.25–0.40 | 0.26–0.29 | 0.014 |

0으로 채우는 것은 CPU 시간에 거의 영향이 없다. 비용은 자원마다 하는 할당이다. heap에 놓는 시간은 대부분 heap을 만드는 시간이다(64 MiB 하나에 3–7 ms).

**규칙(UE `D3D12RHI/Private/D3D12Allocation.cpp`, `D3D12PoolAllocator.cpp`).** 오래 사는 자원을 큰 heap 안에 `CreatePlacedResource`로 놓는다.

| heap | 크기 | 정렬 | 받는 자원 |
|---|---|---|---|
| 작은 텍스처 | 4 MiB | 4 KiB | 읽기 전용이고 가장 큰 mip이 4 KiB 타일 16개 안인 텍스처 |
| 텍스처 | 64 MiB | 64 KiB | 그 밖의 읽기 전용 텍스처, 64 MiB까지 |
| 버퍼 | 32 MiB | 64 KiB | 버퍼, 16 MiB까지 |
| 가속 구조 | 32 MiB | 64 KiB | 가속 구조 저장소, 16 MiB까지. 상주 우선순위를 높인다 |

- 장부는 Graphics의 `GpuPagePool`이다. 많이 찬 페이지부터 보고, 페이지 안에서는 들어가는 가장 작은 빈 구간을 쓴다. D3D12의 `ResourceHeaps`가 페이지마다 heap을 갖는다.
- heap은 `CREATE_NOT_ZEROED`로 만든다. 그래서 내용을 모두 채우는 자원만 놓는다: 초기 데이터가 있는 텍스처와 버퍼, 그리기 전에 모든 mip을 채우는 `deferredContents` 텍스처, 빌드가 채우는 가속 구조.
- `CreateZeroedBuffer`는 committed로 만들고 0으로 채운다. 렌더 타깃, 깊이, 셰이더가 쓰는 텍스처도 committed다(UE의 RT·UAV 풀도 기본 크기가 0이다). 크기를 넘는 자원도 그렇다.
- 구간은 자원을 회수할 때 함께 회수 목록에 들어가 두 queue의 fence가 끝난 뒤 돌아온다(`HeapBlock`). 버퍼 view는 버퍼 자원을 붙들므로 구간도 함께 붙든다.
- 비고 나서 제출 1024번 동안 쓰지 않은 heap은 놓는다(UE는 20프레임). 메모리가 모자라 만들지 못하면 빈 heap을 모두 놓고 한 번 더 해 본다.
- `DeviceMemoryUsage`의 값은 지금처럼 자원의 할당 크기다. heap이 잡고 있지만 쓰지 않는 몫은 `unusedHeapBytes`로 따로 준다. `TextureAllocationBytes`는 작은 텍스처에서 4 KiB 단위로 답한다.

**UE와 다른 것과 남은 일.**
- 읽기 전용 버퍼: UE는 큰 버퍼 하나를 16 byte 단위로 나누어 쓴다. Rocks는 버퍼마다 상태를 추적하므로 모두 placed 자원이고, 64 KiB보다 작은 버퍼도 64 KiB를 쓴다(committed와 같다). 남은 일: 아래 진단에서 버리는 몫이 크면 UE처럼 나누어 쓴다.
- 셰이더가 쓰는 텍스처: UE는 committed에도 `CREATE_NOT_ZEROED`를 준다. Rocks는 0으로 채운다. 위 표대로 CPU 시간에서 얻는 것은 없고, 처음 내용이 0이라고 믿는 곳이 있으면 화면이 깨진다. 남은 일: 그런 곳을 찾아 고친 뒤 UE와 같게 한다.
- 조각 모음이 없다. 남은 일: `unusedHeapBytes`를 재고 정한다.
- 버퍼 heap을 작업 스레드에서 미리 만들지 않는다. 남은 일: 한 프레임에 heap이 몇 개 생기고 얼마나 걸리는지 재고 정한다.

**진단.** heap을 만들 때마다 종류와 걸린 시간을 `Graphics.D3D12` 범주의 Debug로 적는다. 장치를 없앨 때 놓은 자원 수, heap 수와 시간, 1 MiB 아래 버퍼가 가장 많았을 때의 수·요청한 크기·차지한 크기를 Info로 적는다.

**시험.** EngineTests `GpuPagePool_*`(페이지를 더하는 때, 고르는 순서, 오래 빈 페이지), `GpuPageAllocator_BestFitTakesTheSmallestHole`. Sandbox `--self-test`의 `RunResourceHeapChecks`(걸러 놓고 다시 만든 자원들의 내용, view가 구간을 붙드는 것, 0으로 채운 버퍼, 검증 오류 0).
