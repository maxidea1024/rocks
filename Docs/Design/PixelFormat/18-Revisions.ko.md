## 18. 개정 이력

- 개정 1(2026-11-17): 초안. UE 5.8.4 `EPixelFormat` 94개 값 전체, 정보 표·능력 플래그·판정 위치, D3D12·D3D11·Vulkan·OpenGL·Metal 형식 표, sRGB·깊이·스텐실·비디오 처리, 쿠킹 대상 위치를 조사하였다. OpenGL ES 3.2 사양서 Table 8.10·8.11·8.17·8.19·8.26과 NDK 헤더로 GLES 대응을 확인하였다. 사용자 지시 "PixelFormat으로", "언리얼에서 지원하는거 full로 지원", "시간이 걸리더라도 제대로해"에 따라 형식마다 근거를 달고 확인하지 못한 것은 미확인으로 남겼다.
- 개정 2(2026-11-17): 사용자 결정 반영. PX1 (가) sRGB 별도 형식, PX2 계열별 번호 구간, PX3 비디오 형식은 D3D12 생성까지 지금 구현(권장안이던 "생성은 미디어 단계까지 계약"이 아님). 1·11·16절과 PF6 행을 고쳤다.
- 개정 3(2026-11-17): PF2(D3D12)·PF3 틀·PF6(D3D12) 구현과 스펙 차이를 14.1절에 기록하였다. 깊이·스텐실 이미지 크기를 plane 합으로 바꾸었고, `TextureUsage::DepthStencil`·`CreateTextureView`·`ReadTexture`·`GetPixelFormatCaps`를 Graphics 계약에 더하였다.
- 개정 4(2026-11-18): PF4. D3D11·Vulkan·OpenGL ES 대응 표·능력 질의·깊이·스텐실·비디오·view·readback(14.2절). 8.6절 표의 norm16·SNORM 렌더 타깃·BGRA8 조건을 확장 사양으로 대조해 고치고 32F 블렌드 조건(`GL_EXT_float_blend`)을 더하였다.
- 개정 5(2026-11-18): RenderBase GX1·GX2(버퍼) 1단계와 함께 `Multisample` 능력·`GetPixelFormatSampleCounts`를 모든 backend에 넣고, GLES texel buffer 형식을 ES 3.2 Table 8.18로 대조해 공개했다(RQ9, 7절 표·14.3절). Vulkan texel buffer 쓰기 능력은 읽기도 되는 형식만, D3D11 `RGB9E5Ufloat` texel buffer는 공개하지 않는다.
- 개정 6(2026-11-25): 에셋 세션 요청으로 12절에 번호의 뜻을 바꾸지 않는 규칙을 더하였다. `pixelFormat` 숫자는 쿠킹 데이터(`TexturePlatformData`)에 그대로 저장되므로 기존 번호를 다른 뜻으로 다시 쓰지 않고, 부득이 뜻을 바꾸면 `TexturePlatformData` 타입 버전을 올려 다시 쿠킹되게 한다.
- 개정 8(2026-12-10): RenderBase RS8c2(Windows GLES 미리보기 장치가 Windows 쿠킹 텍스처를 받아야 함)로 OpenGL ES의 `BGRA8UnormSrgb`와 확장 없는 `BGRA8Unorm`을 UE처럼 RGBA8·SRGB8_ALPHA8 저장소 + R·B swizzle로 흉내 낸다(샘플 전용, 8.6절). 7.1절 보장 표는 그대로다.
- 개정 7(2026-11-26): 에셋 세션(rocks-c8) 요청으로 7.1절 쿠킹 보장 샘플링 표를 더하였다(AssetSystem 12.17절 TD12). 키는 (`Backend`, `GraphicsPlatform`)이고 `Backend`를 Graphics에서 GraphicsTypes(`GraphicsBackend.h`)로 옮겼다. 보장은 API 최소(D3D FL 11_0·Vulkan 1.1 필수 표·ES 3.2 core·Metal Apple7)와 엔진 요구(데스크톱 Vulkan BC·16비트 unorm·32F 필터, Android Vulkan ASTC LDR·ETC2, Mac BC·32F 필터) 두 등급이며, D3D12·D3D11·Vulkan·OpenGL ES 장치 생성이 표를 장치 능력과 대조해 보장 칸이 없는 장치를 `Unsupported`로 받지 않는다. 보장 비압축 대체(`CookSamplingFallback` — BGRA8 → RGBA8, 고정밀은 RGBA16Float)와 14.4절 구현 상태를 적었다.
- 개정 9(2026-12-25): Polyte PYR1 — D3D12 `R64Uint`를 `R32G32_UINT`로 연결하고 원자 연산 능력을 OPTIONS9로 답한다(8.1절 표, 14절). Vulkan 쪽 필요 기능을 확인해 미확인 목록에서 뺐다.
- 개정 10(2026-12-26): `R64Uint`의 읽기를 모든 장치에서 `Texture2D<uint2>`로 정했다(6절, 8.1절, 8.5절). Vulkan의 GTX 1060이 `R64_UINT`의 storage와 원자 연산만 지원하고 샘플을 지원하지 않아 Polyte가 꺼지던 문제를 고친다.
