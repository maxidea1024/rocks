# 렌더러(Renderer) 설계 — 57. 프레임 생성 설계(FG1–FG6)

[목차](README.ko.md)

## 57. 프레임 생성 설계(2026-12-26, 개정 800 — 장 신설, 개정 801 — Rendering 설계 리뷰 반영, 개정 809 — 반입 자리·패치 목록 확정, 개정 822 — optical flow host, 개정 823 — 보간 host, 개정 824 — 표시 세부, 개정 825 — 호스트 연결 세부, 개정 841 — Sandbox 연결, 개정 842 — 층과 스왑체인은 하나만)

그린 프레임 두 장 사이에 프레임 한 장을 만들어 끼운다. 화면에 나가는 프레임 수가 두 배가 된다. 엔진 계획 U4(P3 선택 기능)를 사용자 결정(2026-12-26)으로 앞당긴다. 첫 목표 장치는 RTX 3070 Ti이고, 방식은 FSR 3 프레임 생성이다(DLSS 프레임 생성은 RTX 40부터라 이 장치에서 쓰지 못한다).

프레임 생성은 게임 갱신과 입력 반응을 빠르게 하지 않는다. 60 프레임 성능 판정(계획 12.1절)은 그린 프레임만 센다.

- 경로 약어: **FFX1/** = FidelityFX SDK v1.1.4 `sdk/`(태그 v1.1.4, commit c6efa6bf7f20). 50장의 **FFX/**(v2.4.0)와 다른 버전이다.
- 말: **그린 프레임**은 렌더러가 그린 프레임, **생성 프레임**은 그 사이에 만든 프레임이다.

### 57.1 근거

- **UE.** UE 5.8 엔진에는 프레임 생성이 없다(로컬 클론 `RHI`·`RHICore`·`D3D12RHI`·`Renderer`·`Slate*`에 해당 코드 없음). UE에서는 플러그인이 `FRHIViewport::SetCustomPresent`(`RHIResources.h`)로 present를 바꿔 넣는다. 따라서 이 장은 UE 구조 대신 FFX1과 Rocks의 창 층 구조(51.8.17절)를 따른다. 입력 지연을 재고 줄이는 자리만 UE(`Performance/LatencyMarkerModule.h`·`MaxTickRateHandlerModule.h`)를 참고한다.
- **FFX1 구성.** 셋이 서로 독립이다.
  - optical flow(`components/opticalflow`): 표시 해상도 그림의 휘도 7단 pyramid에서 8×8 블록 움직임을 찾고, 히스토그램으로 장면 바뀜을 판정한다. 출력은 `R16G16_SINT` 움직임(8 픽셀에 하나)과 `R32_UINT` 3×1 판정이다.
  - frame interpolation(`components/frameinterpolation`): 두 그림, 넓힌(dilated) 깊이·motion, optical flow로 가운데 그림을 만들고 빈 곳을 채운다.
  - 표시(`backends/dx12/FrameInterpolationSwapchain`): 전용 present queue와 CPU 스레드 둘로 두 프레임을 같은 간격으로 내보낸다.
- **UI.** FFX1은 셋을 준다: 프레임마다 UI를 다시 그리기, UI를 따로 그려 합치기, UI 없는 그림을 함께 주기. Rocks는 장면 층과 UI 층을 따로 그려 합치는 길(`UiWindowLayers`·`UiHdrComposite`)이 이미 있다.
- **지금 present.** D3D12는 버퍼 2장 flip discard이고 graphics queue에서 `Present(vsync ? 1 : 0, 0)`을 부른다(`D3D12Frame.cpp`의 `EndFrame`). `ALLOW_TEARING`은 쓰지 않는다.

### 57.2 라이선스

`LICENSE.txt`가 MIT이고, 들이거나 참고하는 디렉터리의 `.h`·`.hlsl`·`.cpp`를 모두 검사해 파일마다 MIT 고지가 있음을 확인했다(2026-12-26).

| 디렉터리(FFX1) | 파일 | MIT 고지 없음 | 쓰임 |
|---|---:|---:|---|
| `include/FidelityFX/gpu/opticalflow` | 11 | 0 | 반입 |
| `include/FidelityFX/gpu/frameinterpolation` | 15 | 0 | 반입 |
| `include/FidelityFX/gpu`의 `ffx_core*.h`·`ffx_common_types.h` | 8 | 0 | 6개 반입(`ffx_core_cpu.h`·`ffx_core_glsl.h` 제외) |
| `include/FidelityFX/gpu/spd/ffx_spd.h` | 1 | 0 | 반입 |
| `src/components/opticalflow`·`frameinterpolation`·`fsr3` | 6 | 0 | 참고(host를 다시 씀) |
| `src/backends/dx12`(sparse 반입분: swap chain·두 효과의 진입점) | 28 | 0 | 참고 |

공용 헤더(`ffx_core*.h`·`ffx_common_types.h`·`spd/ffx_spd.h`)는 2026-12-28에 같은 검사를 했다. 반입할 헤더의 include를 끝까지 따라가 나오는 파일은 모두 이 표 안에 있다. 검사하지 않은 파일은 저장소에 넣지 않는다. v2.x의 프레임 생성은 바이너리 전용 라이선스라 지금처럼 들이지 않는다(50.1절).

### 57.3 결정(권장안)

- **D1 독립.** 업스케일 방식(내장 TAA·TSR·FSR·DLSS·XeSS)과 AA 방식에 상관없이 쓴다. 넓힌 깊이·motion은 늘 FFX1의 준비 pass(`reconstruct_and_dilate`)로 만들고 FSR 업스케일러의 내부 자원을 나눠 쓰지 않는다. 나눠 쓰면 방식마다 길이 둘이 되고 FFX/와 FFX1/의 버전도 섞인다. 비용이 크다고 재어지면 그때 다시 정한다.
- **D2 배수.** 그린 프레임 하나에 생성 프레임 하나(두 배)다. FFX1이 이것만 준다. 더 높은 배수와 DLSS·XeSS 프레임 생성은 범위 밖이다.
- **D3 host.** 50장 D5와 같다. GPU 헤더만 들이고 host(상수·자원·dispatch)는 Rocks가 다시 쓴다. FFX backend interface와 swap chain 대리 객체(`IDXGISwapChain4` 흉내)는 들이지 않는다. Rocks가 present를 직접 부르므로 대리가 필요 없다.
- **D4 보간 입력.** 후처리와 tone map이 끝난 **장면 층**이다(UI 없음, 창 크기). UI는 보간하지 않는다. 월드에 놓인 위젯은 장면의 일부라 함께 보간한다.
- **D5 UI.** 같은 UI 층을 생성 프레임과 그린 프레임에 각각 합친다. UI가 바뀌는 빠르기는 그린 프레임과 같다. 뒤 배경을 흐리는 유리 표면은 그린 프레임의 배경으로 만든 층을 두 프레임에 쓴다.
- **D6 색 공간.** 장면 층은 선형 sRGB 원색, 1.0 = paper white다(51.8.17절). HDR 부호화(PQ·scRGB)는 합성 pass가 UI와 합친 **뒤에** 하므로 보간은 늘 부호화 전의 값으로 한다.
  - SDR 창: 콜백이 읽을 때 sRGB로 부호화해 FFX1의 전달 함수 0으로 다룬다. 두 색을 섞는 공간이 FFX1과 같다.
  - HDR 창: 전달 함수 2(scRGB)에 `최소 0, 최대 = 화면 최대 휘도 × 80 ÷ paper white 휘도`를 준다. 이러면 화면이 낼 수 있는 가장 밝은 값이 1이 된다.
  - 출력은 두 경우 모두 장면 층과 같은 뜻의 선형 `RGBA16Float`다. alpha는 FFX1이 중간 값으로 쓴다.
- **D7 반투명·입자.** velocity가 없는 것은 optical flow가 맡는다. FFX1은 두 움직임 가운데 앞뒤 색이 더 비슷한 쪽을 고른다. 반응 마스크 입력은 FFX1에 없으므로 TSR 마스크(54장)는 쓰지 않는다. 54.6절의 반투명 velocity는 장면 velocity에 들어 있으면 그대로 도움이 된다.
- **D8 렌즈 왜곡.** 왜곡을 켜면 장면 층은 휘어 있고 깊이·motion은 곧다. FFX1은 그림의 자리에 distortion field를 더한 자리에서 깊이와 motion을 읽는다(`ffx_frameinterpolation_reconstruct_previous_depth.h`·`game_motion_vector_field.h`·`disocclusion_mask.h`). 곧, 필요한 것은 **휜 화면의 UV → 곧은 화면의 UV** 이동이고 단위는 UV다. 이것은 왜곡 LUT의 `zw`다(`LensUndistortUv`, 51.7.5절). 텍스처를 새로 만들지 않고 콜백이 LUT의 `zw`를 읽는다. 왜곡이 없으면 0이다. field가 하나뿐이라 앞 장면 층에도 이번 왜곡이 쓰인다. 화각만 바뀐 프레임은 앞 그림이 조금 어긋나는데, 알려진 차이로 둔다.
- **D9 생성하지 않는 프레임.** 아래 가운데 하나면 생성 프레임 없이 그린 프레임만 낸다. 이유는 `FrameGenerationSkipReason`으로 남기고 통계에 센다.
  - 이력 없음: 켠 뒤 첫 프레임, `historyReset`(카메라 cut·첫 view 프레임 — 이때는 velocity도 없다), 창 크기, 장면 사각형, 색 공간·전달 함수·HDR 밝기 범위가 바뀐 프레임, 렌즈 왜곡을 켜거나 끈 프레임(두 `LensDistortionPlan`의 `enabled`가 다름). 렌더 크기만 바뀐 프레임은 생성한다. 이력에는 창 크기의 것만 있고 렌더 크기의 텍스처는 모두 이번 프레임에 만든다. 동적 해상도가 크기를 자주 바꿔도 생성이 끊기지 않는다(개정 823).
  - 장면 없음: 창에 월드 장면이 없거나(메뉴·로딩) 텍스처 검사 화면이다.
  - 여러 view: 창에 장면 view가 둘 이상이다(분할 화면). 첫 구현은 받지 않고 Warning을 한 번 남긴다.
  - optical flow가 장면 바뀜으로 판정한 프레임은 GPU만 안다. CPU로 읽어 오면 늦으므로 생성 프레임을 그대로 내보내되 그림은 새 장면 S(N)이다. FFX1이 이미 이렇게 한다: 초기화 pass가 장면 바뀜이면 이력 세는 값을 0으로 되돌리고, 보간 pass는 그 값이 0이면 새 그림을 빈 곳 가중치 0으로 내어 채움 pass도 건드리지 않는다. 판정은 최근 네 프레임을 보므로 바뀐 뒤 네 프레임 동안 이어진다. 수는 늦은 readback으로 센다.
- **D9a 장면 사각형.** 장면이 창보다 작으면(비율 고정 띠, 창 안의 작은 viewport) 그 출력 사각형(`outputRectMin`·크기)을 FFX1의 보간 사각형으로 준다. 사각형 밖은 FFX1이 새 그림을 그대로 낸다. optical flow는 창 전체에서 돈다.
- **D10 표시.** 전용 present queue에서 내보낸다(57.6절). graphics queue로는 안 된다. 반 프레임 늦게 부른 present가 다음 프레임의 GPU 작업 뒤로 밀리기 때문이다.
- **D11 쓸 수 없음.** 장치·셰이더가 받지 않으면 끈 것과 같이 그리고 Warning을 (창, 이유)마다 한 번 남긴다. 옵션 화면은 `QueryCaps`로 줄을 회색으로 하고 이유를 보인다.
- **D12 backend.** 첫 대상은 D3D12다. 그다음이 Vulkan이다(FG6). D3D11은 queue를 나눌 수 없어 받지 않고, OpenGL ES는 필요한 storage 형식이 없어 받지 않는다. Metal은 Metal 순서([구현 계획](../EngineImplementationPlan.ko.md))에서 다시 본다.
- **D13 이름.** 기능은 `FrameGeneration`이다. 설정은 `PostSettings`가 아니라 창에 붙는다. view의 모습이 아니라 창에 내보내는 방법이기 때문이다. CVar는 `render.frame_generation`(0 끔 · 1 FSR, 기본 0)이다.

### 57.4 한 프레임의 흐름

그린 프레임 N이 끝날 때의 순서다. 생성 프레임을 G(N)이라 하면 G(N)은 N−1과 N의 가운데다.

1. 장면을 그리고 후처리해 장면 층 S(N)을 만든다. UI 층 U(N)을 그린다.
2. 준비 pass가 깊이와 velocity로 넓힌 깊이·motion과 앞 깊이를 만든다(렌더 해상도).
3. optical flow가 S(N)의 pyramid를 만들고 S(N−1)의 pyramid와 비교한다.
4. 보간이 S(N−1)·S(N)으로 장면 G(N)을 만든다. S(N)을 다음 프레임의 입력으로 복사해 둔다.
5. 합성 pass를 두 번 한다: G(N) + U(N) → 표시 텍스처 A, S(N) + U(N) → 표시 텍스처 B.
6. 표시 쪽이 A를 내보내고, 반 간격 뒤 B를 내보낸다.

2–5는 모두 RenderGraph pass이고 graphics queue에서 돈다. 3과 4를 async compute로 옮기는 것은 FG5의 측정 뒤에 정한다(FFX1도 선택이다).

비용의 성질: 3·4는 창 해상도에 비례하고 그리는 내용과 무관하다. GPU가 이미 가득 찬 장면에서는 그린 프레임 수가 그만큼 줄어든다. 그래서 켜도 표시 프레임이 정확히 두 배가 되지는 않는다.

### 57.5 보간(FG1·FG2)

- **반입(FG1a).** 새 라이브러리 폴더 `Engine/Source/ThirdParty/FidelityFXFrameGeneration/`을 만든다. 기존 `FidelityFX/`(v2.4.0)에 함께 둘 수 없다. manifest 하나는 원본 폴더(`upstreamDirectory`)를 하나만 받고, 정책은 가상 루트 이름이 라이브러리 폴더 이름과 같은지 검사한다.
  - **파일.** 원본 폴더는 `fidelityfx-sdk-v1.1.4/`이고 SDK 경로 그대로 둔다: `LICENSE.txt`와 `sdk/include/FidelityFX/gpu/`의 헤더 28개(공용 6, `spd` 1, `opticalflow` 9, `frameinterpolation` 12). 콜백 헤더 넷과 `ffx_frameinterpolation_debug_view.h`는 들이지 않는다.
  - **manifest.** `ThirdParty.json`은 `FidelityFX`와 같은 꼴이다(`"kind": "data"`, `embeddedIn`은 `RendererShaders`, 라이선스 파일은 `LICENSE.txt`). 출처는 commit c6efa6bf7f20의 GitHub archive와 그 SHA-256이다.
  - **mount.** 가상 루트 `/ThirdParty/FidelityFXFrameGeneration`이 `sdk/include/FidelityFX/gpu`를 가리킨다. `EngineThirdPartyShaderDirectories`(`ShaderSourceTree.h`)와 `EngineThirdPartyShaderSources.Directories`(`Rocks.Tooling.Common`)에 같은 순서로 더한다. 한쪽만 고치면 정책 검사가 실패한다.
  - **패치(`Rocks.patch`).** 여섯뿐이다. 까닭은 50.6절 1과 같다.
    1. `ffx_core.h`: `__hlsl_dx_compiler` 조건 둘을 `ROCKS_COMPILER_DXC`로.
    2. `ffx_core_hlsl.h`: `__HLSL_VERSION >= 2021`을 `ROCKS_HLSL2021`로.
    3. `ffx_opticalflow_compute_luminance_pyramid.h`와 보간의 pyramid 헤더 둘: `"spd/ffx_spd.h"`를 `"../spd/ffx_spd.h"`로.
    4. `ffx_opticalflow_compute_optical_flow_v5.h`: 아래 "wave 연산".
    5. `ffx_opticalflow_compute_scd_divergence.h`: 아래 host 6항의 그룹 장벽(개정 822).
    6. 보간의 pyramid 헤더 둘: `SpdLoadSourceImage`가 둘째 dispatch에서 앞 dispatch의 마지막 단을 읽는 두 줄(아래 보간 host 3항, 개정 823).
  - **두 버전.** `ffx_core`는 버전마다 제 것을 쓴다. 두 `ffx_core.h`는 include guard 이름(`FFX_CORE_H`)이 같아, 한 셰이더가 둘을 include하면 뒤의 것이 조용히 빠진다. 그래서 `.rsf` 하나는 두 가상 루트 가운데 하나만 include한다. 함께 쓰는 `FsrPrepareMotion.rsf`는 어느 쪽도 include하지 않는다.
- **콜백.** 50.6절 2와 같다. `/Engine/Private/PostProcess/FrameGeneration/`에 optical flow와 보간의 Rocks 콜백을 쓰고 자원 선언은 Rocks 규약을 따른다. optical flow의 고정 옵션은 `FFX_OPTICALFLOW_USE_MSAD4_INSTRUCTION` 0, `FFX_OPTICALFLOW_FIX_TOP_LEFT_BIAS` 1, `FFX_LOCAL_SEARCH_FALLBACK` 1이다. FFX1도 wave64를 강제하지 않을 때는 `msad4`를 쓰지 않는다. `FFX_HALF`는 0이고 `FFX_WAVE`는 정의하지 않는다.
- **pass(FG1b optical flow).** luma 준비 → pyramid(SPD) → 장면 바뀜 히스토그램 → 판정 → 7단계에서 검색·거르기·늘리기(마지막 단계는 늘리기 없음).
- **optical flow host(FG1b, 개정 822).** 셰이더의 계산은 FFX1과 같다. 자원과 dispatch, 동기화는 아래 여섯 가지가 다르다.
  1. **히스토그램 두 벌.** FFX1의 판정 pass는 자리를 옮긴 세 벌(shift) 가운데 하나가 이번 히스토그램을 0으로 지우고 앞 히스토그램을 새 값으로 덮는다. 나머지 두 벌이 아직 그 값을 읽고 있을 수 있다. Rocks는 앞 히스토그램을 읽고 다음 히스토그램에 쓰며, 이번 히스토그램은 그래프 임시 텍스처로 두고 셈 앞에서 지운다.
  2. **검색의 입력과 출력.** FFX1은 흐름 텍스처 하나를 UAV로 읽고 쓴다. Rocks는 예측(윗 단계를 늘린 것)을 읽고 결과를 다른 텍스처에 쓴다. `RG16Sint`의 UAV 읽기는 장치가 따로 답하는 능력이라 피한다.
  3. **검색 범위.** FFX1은 그룹 수를 luma 크기로 센다. 단계의 luma는 내림, 흐름은 올림이라 끝 블록이 검색되지 않는 크기가 있다(높이 1080의 6단계). FFX1은 그 자리에 남은 옛 값을 거르기에 쓴다. Rocks는 흐름 크기로 세어 모든 블록을 쓴다.
  4. **이력 없음.** 앞 pyramid 자리에 이번 pyramid를, 앞 히스토그램 자리에 고른 값(1/256)을 묶는다. 처음 여섯 프레임은 셰이더가 장면 바뀜으로 보아 흐름이 0이므로 앞 그림을 읽지 않는다. 앞 그림을 지우는 pass가 없다. 고른 값과의 차이는 늘 문턱을 넘으므로 첫 프레임은 판정 bit를 세우지 않는다(개정 823). 보간은 이 bit를 네 프레임 동안 보고 이번 그림만 내기 때문이다. FFX1은 앞 히스토그램을 0으로 지우고, 그때의 계산이 NaN이 되어 bit가 서지 않는다.
  5. **값의 범위.** 콜백이 입력 색을 [바닥, 65504]로, luma를 255로 자른다. 이 바닥은 휘도를 구할 때만 쓴다. 보간이 섞어서 내는 색은 음수(sRGB 밖의 색)를 지킨다. 바닥은 0이고, scRGB에서는 휘도 범위의 최소(`최소 nit / 80`)다. 바닥보다 어두운 색은 FFX1의 식에서 음수가 되고, 음수와 무한대를 부호 없는 정수로 바꾼 값은 SPIR-V가 정하지 않는다. 범위 밖 정수를 8 bit image에 쓴 값도 D3D12와 Vulkan에서 다르다. luma와 흐름 텍스처의 밖을 읽으면 0이다(D3D12의 규칙을 콜백이 직접 지킨다). 셈 pass는 너비가 12로 나누어떨어지지 않으면 화면 밖을 몇 픽셀 읽는다.
  6. **판정의 장벽.** FFX1의 판정 pass는 히스토그램 합을 절반씩 줄이는 단계 사이에 그룹 장벽이 없다. 한 wave가 32 thread 이상일 때만 순서가 지켜지고, 16 이하(Intel GPU, WARP)에서는 합이 조용히 틀린다. 단계마다 장벽을 더한다(`Rocks.patch`). 묶음 사이의 합은 콜백이 끝난 묶음 수의 앞뒤에 `DeviceMemoryBarrier`를 두어 지킨다.
  - 출력은 블록(8×8 픽셀)마다의 움직임(`RG16Sint`, 이번 → 앞, 창 픽셀)과 장면 바뀜(`R32Uint` 3×1)이다. 이력은 창의 것(`OpticalFlowHistory`)이고 pass 묶음(`OpticalFlow`)은 창이 함께 쓴다.
  - 이력의 짝(luma, 앞 히스토그램)은 첫 두 프레임에 하나씩 만든다. 쓰지 않은 텍스처를 내보내지 않기 위해서다. 다시 시작한 프레임은 앞 짝을 들이지 않는다. 그래프의 실행이 실패하면 호출자가 `OpticalFlowHistory::Release`를 부른다.
  - 지우기는 FSR host와 같은 도우미(`UpscalerClearList`)를 쓴다.
  - 창의 두 변은 64 픽셀 이상이어야 한다(pyramid 7단). 작으면 `InvalidArgument`이고, FG4가 부르기 전에 거른다.
  - storage image 형식 태그 `ShaderImageR8ui`·`ShaderImageRg16i`를 더한다(ShaderSystem 개정 106).
- **pass(FG2 보간).** 준비(`reconstruct_and_dilate`) → 초기화 → 가운데 깊이 → 게임 움직임 field → field pyramid → optical flow field → 가림 마스크 → 보간 → 채움 pyramid → 채움. FFX1의 debug view와 tear line은 들이지 않고, 대신 `render.frame_generation.visualize`(0 장면 · 1 움직임 · 2 가림 마스크)를 둔다.
- **보간 host(FG2, 개정 823).** 셰이더의 계산은 FFX1과 같다. 자원과 dispatch는 아래 아홉 가지가 다르다.
  1. **렌더 크기의 텍스처.** 넓힌 깊이·motion, 앞 깊이, 가운데 깊이, 움직임 field, 가림 마스크는 이번 렌더 크기로 그래프 임시 텍스처를 만든다. FFX1은 최대 크기로 만들고 왼쪽 위만 쓴다. 그래서 `maxRenderSize`는 `renderSize`와 같다. 장면 깊이·velocity의 view 자리(`rect`)는 준비 pass의 콜백이 더한다.
  2. **motion.** `FsrPrepareMotion`이 이미 (이전 − 현재) UV를 내므로 `motionVectorScale`은 1이고 jitter를 빼지 않는다.
  3. **pyramid 두 번.** 움직임 field와 채움 색의 pyramid(`RGBA16Float`, 반 크기부터 최대 12단)는 SPD를 6단까지만 돌려 두 dispatch로 만든다. 첫 번이 1–6단을, 둘째 번이 6단을 읽어 7–12단을 쓴다. FFX1은 한 dispatch의 마지막 묶음이 다른 묶음이 쓴 6단을 UAV로 읽는다. 나누면 원자 카운터, 묶음 사이의 순서, `RGBA16Float`의 UAV 읽기 능력이 필요 없다. 크기가 6단 이하이면 둘째는 돌리지 않는다. 만들지 않은 단계는 셰이더가 크기 0으로 보아 읽지 않는다.
  4. **보간 결과와 최종 출력.** FFX1의 채움 pass는 출력 텍스처를 UAV로 읽고 고쳐 쓴다. Rocks는 보간 결과(alpha = 채울 정도)를 읽고 다른 텍스처에 모든 픽셀을 쓴다. 출력의 alpha는 1이다.
  5. **색 공간.** SDR 창에서는 콜백이 두 장면 층을 읽을 때 sRGB로 부호화하고, 최종 출력에 쓸 때 선형으로 되돌린다. 보간 결과와 채움 pyramid는 부호화한 값이다. scRGB 창은 바꾸지 않는다. 읽은 색은 optical flow와 같은 범위로 자른다.
  6. **채울 색이 없음.** 화면 전체가 빈 곳이면 FFX1의 채움은 0 ÷ 0이다. 최종 출력을 쓰는 콜백이 유한하지 않은 색을 새 그림의 색으로 바꾼다.
  7. **다시 시작한 프레임.** FFX1은 준비 field를 건너뛰고 새 그림을 그대로 낸다. Rocks는 D9에 따라 생성 프레임을 내지 않으므로 보간 pass를 하나도 넣지 않고, 이력 세는 값만 0으로 지우고 새 장면 층을 이력에 복사한다. GPU만 아는 장면 바뀜은 FFX1과 같이 초기화 pass가 처리한다.
  8. **지우기.** FFX1의 초기화 pass는 렌더 크기의 범위만 돌며 움직임 field 넷과 가림 마스크를 지운다. optical flow field가 렌더 크기보다 크면 남는 자리가 생긴다. Rocks는 field를 그래프의 지우기 pass로 통째로 지우고, 초기화 pass는 묶음 하나로 이력 세는 값만 고친다. 가림 마스크는 뒤의 pass가 모든 픽셀을 쓰므로 지우지 않는다.
  9. **창보다 작은 장면의 optical flow.** FFX1의 보간 pass는 두 움직임에 모두 `장면 사각형 ÷ 창` 비율을 곱한다. 게임 움직임은 장면 사각형의 UV라 맞지만, optical flow는 이미 창의 UV라 그만큼 짧아진다. 보간 pass의 콜백이 optical flow field를 읽을 때 그 비율로 미리 나눈다. 장면이 창을 채우면 1이라 바뀌지 않는다.
  - optical flow의 크기는 FFX1과 같이 `창 크기 ÷ 8`의 버림이다. 창이 8로 나누어떨어지지 않으면 마지막 줄의 블록은 이웃으로만 읽는다. 흐름 텍스처 밖은 0이다(D3D12의 규칙을 콜백이 직접 지킨다. 왜곡 이동이 화면 밖을 가리키는 깊이와 motion도 같다).
  - 이력은 앞 장면 층과 세는 값(`R32Uint` 1×1)이다. `OpticalFlowHistory`와 함께 `FrameGenerationHistory`가 갖는다. 장면 층은 호출자가 들인 텍스처일 수 있으므로 그대로 내보내지 않고 복사한다.
  - 필요한 장치 능력은 optical flow와 같다. compute CS는 준비, 초기화, 가운데 깊이, 움직임 field, field pyramid, optical flow field, 가림 마스크, 보간, 채움 pyramid, 채움, 진단 그림의 열하나이고, `FsrPrepareMotion`은 있는 것을 쓴다.
- **wave 연산.** 검색 pass의 `BlockSad64`·`SadMapMinReduction256`(`ffx_opticalflow_compute_optical_flow_v5.h`)은 wave가 32나 64라고 가정하고 16 이하에서는 답이 조용히 틀린다. 두 함수의 몸을 `/Engine/Private/Common/WaveOperations.rsh`의 `GroupSumUint`·`GroupMinUint`로 바꾸고, 쓰지 않게 되는 `sWaveSad`·`sWaveMin`을 지운다(`Rocks.patch`). 패치한 헤더는 `/Engine` 파일을 include하지 않는다. Rocks 진입점이 `GROUP_OPERATION_THREADS` 64를 정의하고 `WaveOperations.rsh`를 먼저 include한다. 두 함수는 그룹의 모든 스레드가 같은 순서로 부르므로 그 API의 조건에 맞는다. 이 pass는 `numthreads(64, 1, 1)`이라 1차원 조건에 맞는다. 결과가 wave 크기와 무관하므로 새 장치 능력이 필요 없고 Intel GPU와 WARP에서도 돈다. wave 형식 기능이 없는 Vulkan은 groupshared 경로를 쓴다. SPD는 50장처럼 `FFX_SPD_NO_WAVE_OPERATIONS`다.
- **입력 규약.** 깊이는 역 깊이·무한 far다. motion은 현재 → 이전, 렌더 해상도, jitter 없음으로 바꿔 준다. velocity가 없는 픽셀과 반투명이 "쓰지 않음"으로 표시한 픽셀(54.6절)은 깊이와 `clipToPrevClip`으로 채운다(FSR UP2d의 `FsrPrepareMotion`을 함께 쓴다). 길이 단위는 cm이므로 `viewSpaceToMetersFactor`는 0.01이다.
- **수명.** 창마다 `FrameGenerationHistory` 하나가 앞 장면 층, optical flow pyramid와 히스토그램 두 벌을 갖는다. 나머지는 그래프의 임시 텍스처다. 끄거나 창 크기가 바뀌거나 창을 닫으면 놓는다.

### 57.6 표시(FG3, Graphics)

- **API.**
  - `DeviceFeatures::pacedPresent`: 표시 queue를 따로 둘 수 있는가. D3D12는 참이고, 다른 장치는 거짓이며 아래 함수가 모두 Unsupported다.
  - 부르는 순서: `AcquirePacedFrame` → 합성을 기록하는 그래프 → `EndFrame` → `PresentPaced`.
  - `Device::SetSwapChainPresentMode(swapChain, SwapChainPresentMode)`: `Direct`(지금 방식) · `Paced`. DXGI 스왑체인은 만들 때의 queue에 묶이므로 GPU를 비우고 스왑체인을 다시 만든다. handle은 그대로다. 규칙은 `SetSwapChainColorSpace`와 같고, 실패하면 앞 방식으로 되돌린다.
  - `Device::AcquirePacedFrame(swapChain) → PacedFrame{generated, rendered}`: 장치가 가진 표시 텍스처 한 쌍을 빌린다. 쌍은 둘이다. 남은 쌍이 없으면 기다린다. 그래서 그리는 쪽이 표시보다 한 프레임 넘게 앞서지 못한다. 텍스처는 창 크기이고 형식은 `SwapChainBufferFormat(colorSpace)`(부호화한 값을 그대로 담는다), 용도는 RenderTarget이다. 쌍은 한 번에 하나만 빌린다. 이미 빌렸으면 Busy다.
  - `Device::PresentPaced(swapChain, PacedPresentDesc{ready, hasGenerated, inputTime, gate})`: 쌍을 표시 쪽에 넘기고 바로 돌아온다. `ready`는 합성을 담은 `EndFrame`이 돌려준 `GpuFencePoint`다. `gate`는 다 내보낸 뒤 표를 돌려줄 `PacedFrameGate`다(57.7절, 없어도 된다). 기록 중이면 Busy, 빌린 쌍이 없거나 `ready`가 null이거나 다른 queue의 지점이면 InvalidArgument다. 그래프가 실패한 프레임은 `ReleasePacedFrame`으로 쌍을 돌려준다.
  - 표시 텍스처를 어느 상태로 끝내도 된다. 표시 queue도 DIRECT 종류라, `PresentPaced` 때 장치가 추적한 상태에서 복사 원본으로 바꾸고 복사 뒤에 되돌린다. 호출자가 지킬 규칙이 없다(개정 824 — 처음 안은 그래프가 `COMMON`으로 끝내는 것이었다).
  - `Paced`인 스왑체인에는 `BeginFrame`을 받지 않는다(InvalidArgument). 백버퍼는 표시 스레드만 만진다.
  - 쌍을 빌린 채로는 크기·색 공간·방식을 바꿀 수 없다(Busy). 바꾸면 표시 텍스처를 새로 만들므로 앞의 handle은 쓸 수 없다.
  - `Device::GetPresentStatistics(swapChain)`: 표시한 생성·그린 프레임 수, 마지막 간격과 목표의 차이, 마지막 입력–표시 시간 둘(57.7절 "재기"). `Direct`에서도 답한다(개정 825 — 앞 이름은 `GetPacedPresentStatistics`이고 `Paced`만 답했다).
- **표시 queue에서 하는 일은 복사뿐이다.** FFX1은 표시 queue에서 UI를 합친다. Rocks는 graphics queue에서 합성을 끝낸 텍스처를 백버퍼로 복사만 한다. 표시 쪽이 셰이더와 파이프라인을 몰라도 되고 `Device`의 기록 잠금을 잡지 않는다. 대가는 프레임마다 복사 한 번과 텍스처 네 장이다.
- **백버퍼 수.** 스왑체인마다 다르게 둔다: `Direct` 2, `Paced` 3. A를 내보낸 뒤 화면이 앞 버퍼를 아직 쓰는 동안에도 B를 복사해 둘 수 있어야 한다. `Paced`의 백버퍼는 복사로만 채워 view가 필요 없다. 그래서 `D3D12PacedPresenter`가 따로 갖고, 장치의 배열·서술자·회수 항목 상한은 2 그대로 둔다. `Direct`는 지금과 같으므로 지연과 메모리가 늘지 않는다. `Paced`는 `FRAME_LATENCY_WAITABLE_OBJECT`로 만들고 표시 대기열을 2로 묶는다. 표시 스레드가 복사 앞에서 그 자리를 기다리므로, 수직 동기화를 켰을 때 화면이 따라오지 못한 프레임이 DXGI 안에 더 쌓이지 않는다. 화면이 멈춰(잠금) 1초 안에 자리가 나지 않으면 그대로 내보내고, 나중에 돌아온 자리를 그만큼 더 거둔다.
- **스레드.** 스왑체인마다 표시 스레드 하나다. FFX1의 두 스레드가 하는 일(보간 완료 기다리기, 간격 맞추기)을 차례로 한다. 표시 queue와 fence도 스왑체인마다 하나이고(D3D12 장치의 다른 상태와 섞이지 않는다) 우선순위는 HIGH다.
  1. 넘겨받은 쌍의 `ready`를 기다린다(fence 이벤트).
  2. A를 복사하고, 복사가 끝난 뒤 목표 시각까지 기다려 `Present`한다.
  3. B도 같다. 끝나면 쌍을 돌려준다.
- **간격 계산은 순수 함수다.** `PresentPacing`(Graphics, 플랫폼 없음)이 시각만 받아 다음 간격을 낸다. 식은 FFX1과 같다: 최근 10개 간격의 평균 ÷ 2 − 표준편차 × 0.1 − 0.1 ms, 음수면 0(FFX1의 코드는 `variance`라고 부르지만 제곱근을 씌운 값이다). 간격은 표시 스레드가 쌍의 GPU 완료를 본 시각 사이다. 다음 표시의 기준은 앞 `Present`를 **부르기 바로 앞**의 시각이다(FFX1과 같다). 돌아온 시각을 쓰면 `Present`의 비용이 간격마다 더해진다. 그 비용이 0.1 ms를 넘으면 표시가 그리기를 늦추고, 늦어진 간격이 다시 평균을 늘려 끝없이 느려진다. 간격이 10개 모이기 전에는 0이라 두 프레임을 바로 내보낸다. 0.1초를 넘는 간격에서 평균을 비운다. FFX1은 처음 한 번 길이 0인 간격을 넣는데, Rocks는 앞 시각이 없으면 넣지 않는다. 생성 프레임이 없는 프레임은 바로 내보내고 평균도 비운다.
- **기다리기.** 고해상도 waitable timer(`platform::PreciseSleeper`)로 목표 1 ms 앞까지 자고 나머지만 돈다. FFX1의 기본값은 전부 busy wait이지만 코어 하나를 계속 쓰므로 따르지 않는다. 깨는 시각의 오차를 FG3에서 재고, 0.2 ms를 자주 넘으면 앞당기는 폭을 늘린다.
- **수직 동기화.** 켜면 두 present 모두 간격 1이다. 그린 프레임은 저절로 화면 주사율의 절반으로 묶인다. 끄면 `ALLOW_TEARING`을 쓴다(UE `r.D3D12.UseAllowTearing` 기본 1). 지금 `Direct` 경로에는 없으므로 D3D12의 두 방식에 함께 더한다. 이 표지는 스왑체인을 만들 때와 크기를 바꿀 때 같아야 한다. 가변 주사율 화면이 창 모드에서 동작하려면 필요하다.
- **프레임 상한.** 상한은 그린 프레임에 건다. 옵션 화면에는 표시 프레임이 그 두 배임을 적는다. 수직 동기화를 끄고 표시 프레임이 주사율을 넘으면 만든 프레임이 버려지므로, 상한이 없으면 주사율의 절반보다 조금 낮게 묶는 값을 권장으로 보인다(FFX1 권장).
- **표시 스레드가 만지는 것.** 아래뿐이다. 장치의 다른 상태와 기록 잠금(`gate_`)은 건드리지 않는다.
  - 자기 것: 표시 queue·fence·명령 할당자와 목록, 간격 계산, 기다리는 timer.
  - 스왑체인마다: DXGI 스왑체인과 백버퍼, 그 index. `Paced`인 동안에는 표시 스레드만 만진다.
  - 주고받는 것(전용 잠금): 넘겨받은 쌍의 대기열, 돌려준 쌍, 첫 오류, 통계.
  - 장치 손실은 표시만 하고, 손실 처리는 기록하는 스레드가 한다.
- **비우기와 회수.** 지금의 회수 목록은 graphics와 compute의 완료 지점만 본다. 표시 queue는 셋째 queue이므로 표시 텍스처와 백버퍼를 그 목록에 맡기지 않는다. 크기·색 공간·방식 바꾸기, `Retire(swapChain)`, 장치 닫기는 모두 이 순서다: 새 쌍을 받지 않음 → 표시 스레드가 대기열을 끝내거나 버림 → 표시 queue의 fence를 기다림 → graphics 쪽 완료를 기다림 → 놓거나 다시 만듦.
- **실패.** 표시 스레드의 첫 오류는 저장했다가 다음 `AcquirePacedFrame`이 돌려준다. 장치 손실이면 지금의 손실 처리로 간다. 손실이 아니면 한 번 돌려주고 지우며, 그 뒤의 프레임은 계속 표시한다. 실패한 쌍도 돌려받으므로 그리는 쪽이 멈추지 않는다.
- **나누기.** 쌍을 주고받는 상태(빌림, 넘김, 표시 중, 돌려받음, 닫기, 오류)는 `PacedPresentQueue`(Graphics, 플랫폼 없음)가 갖는다. D3D12 쪽 `D3D12PacedPresenter`는 queue·스레드·복사·`Present`만 한다. FG6의 Vulkan도 같은 것을 쓴다.
- **읽어 오기.** `Paced`에는 graphics queue가 읽을 백버퍼가 없다. `PacedPresentDesc::captures`는 내보낸 차례대로 백버퍼를 복사해 준다. 시험이 그림과 순서를 확인하는 데 쓴다. 화면 갈무리는 합성 pass의 갈무리 대상(`UiWindowLayers::capture`)이나 표시 텍스처 B에서 읽는다.

### 57.7 호스트 연결과 지연(FG4)

- **나누는 자리.** 모듈 둘이 각자 자기 것을 갖고, 호스트는 층을 넘기기만 한다. Sandbox와 Strata의 Tryout이 같은 함수를 같은 차례로 부른다. 편집 viewport는 받지 않는다. 처음 안의 "둘을 묶는 얇은 함수"는 두지 않는다. UiRender는 Renderer를 모르고, 묶을 내용이 호출 몇 줄뿐이다.
  - Renderer `FrameGeneration`: 창마다 하나다. 쓸 표시 방식, 이력, 생성할지의 판정, 보간 pass, 건너뛴 수를 갖는다. 결과는 생성 프레임의 장면 층(없으면 null)과 이유다.
  - UiRender `UiLaneRenderer`: 창의 스왑체인을 갖고 있으므로 표시 방식, 표시 쌍 빌리기, 두 번 합성, 표시 요청을 맡는다.
- **호스트가 부르는 차례**(렌더 lane, 프레임마다).
  1. `ResizeWindowSurface(창, 크기)`를 부른다. 크기가 같으면 아무 일도 없지만, 앞서 크기·색 공간·표시 방식을 바꾸다 실패한 창은 여기서 스왑체인을 다시 만든다. 그러지 않으면 사용자가 창 크기를 바꿀 때까지 화면이 빈다.
  2. `FrameGeneration::SelectPresentMode(장치 능력, 셰이더, 설정)`이 준 방식을 `SetWindowPresentMode(창, 방식)`에 넘긴다. 같으면 아무 일도 없다. 바꾸지 못하거나 `Paced`인 창의 합성 파이프라인을 만들지 못하면 `Direct`로 두고 Warning을 한 번 남긴다. 되돌리기까지 실패한 스왑체인은 그 자리에서 한 번 더 만든다. 설정을 껐다 켜거나 UI 셰이더를 다시 읽으면 다시 해 본다.
  3. `UpdateWindowOutput(창)`으로 색 공간을 정한다.
  4. 장면 층에 장면을 그리고 `AddPasses(…, &layers)`로 UI 층을 쌓는다.
  5. `FrameGeneration::AddPasses(그래프, 장면 층, 장면 출력, view 결과)` → `layers.generated`.
     창이 `Direct`면 `ReleaseHistory()`를 부른다. SDR 창은 층 없이 그려 여기에 이르지 않으므로, 부르지 않으면 끈 동안에도 이력이 메모리에 남고 다시 켠 첫 프레임이 끄기 전 그림과 섞인다.
  6. `AddWindowComposite(그래프, 창, layers)`: `Paced`면 쌍을 빌려 B(그린 프레임)와 A(생성 프레임, 있을 때만)에 합치고, `Direct`면 지금처럼 백버퍼에 합친다.
  7. `SetWindowInputTime(창, inputTime)`으로 입력 시각을 알리고 그래프를 실행한다. `Direct`의 present는 그래프 안에서 일어나므로 실행하기 전에 알린다.
  8. `FinishWindowFrame(창, 성공, 표)`: 성공이면 `PresentPaced`, 실패면 쌍과 입력 시각을 버린다. 표는 `PacedFrameTicket`이다(아래 "줄이기"). `FrameGeneration::FinishFrame(성공)`도 부른다. 그래프가 돌지 않으면 이력이 쓰이지 않은 텍스처를 가리키므로 놓는다.
- **이어지는 실패.** 생성에 성공한 프레임 없이 세 번 실패하면 `SelectPresentMode`가 `Direct`를 주고 Warning을 남긴다. 실패한 다음 프레임은 이력만 쌓으므로, 보간 pass만 실패하면 실패와 성공이 번갈아 나온다. 그래서 이력만 쌓은 프레임의 성공은 세던 수를 지우지 않는다. 설정을 껐다 켜거나 셰이더 집합이 바뀌면(장치를 다시 만들 때도 그렇다) 다시 해 본다. 프레임 생성의 결함이나 메모리 부족으로 화면이 계속 비지 않게 하려는 것이다.
- **쌍 빌리기.** 6에서 빌린다. 1–5가 실패해 버린 프레임은 쌍을 건드리지 않는다. 표시 텍스처는 장치의 것이라 렌더 handle이 없다. RenderGraph에 `ImportDeviceTexture(TextureHandle)`를 더한다. lease를 얻지 않는 것 말고는 `ImportTexture`와 같고, 그래프가 끝날 때까지 텍스처가 사는 것은 부르는 쪽이 지킨다(빌린 쌍은 `PresentPaced`나 `ReleasePacedFrame`까지 산다).
- **창 층.** `Paced`인 창은 SDR이어도 장면 층과 UI 층을 따로 그린다(지금은 HDR 창만 그렇다). `Paced`인 창에 층 없이 그리려 하면 InvalidArgument다. 단, UI만 있는 창의 `Clear` 그리기는 지금 HDR 창처럼 스스로 층을 만들어 합친다(메뉴·로딩 화면이 이 길이다). 층에 그릴 때 호스트는 렌더러에 층 텍스처만 주고 스왑체인은 주지 않는다. 둘 다 주면 후처리 사슬이 스왑체인에 그려 층이 비므로, 렌더러가 Error를 남기고 InvalidArgument를 돌려준다(개정 842).
- **SDR 합성의 정확도.** 합성 결과는 UI를 백버퍼에 바로 그린 것과 채널마다 1/255 안에서 같아야 한다. SDR 합성(`UiHdrComposite.rsf`)은 장면을 sRGB로 부호화한 뒤 부호화된 값끼리 섞으므로 식은 같다. UI 층은 8 bit라 섞기가 두 번 반올림된다. 한 겹이면 1/255 안이다. 여러 겹이 겹치면 층 안의 반올림이 더해진다: 자체 시험의 색으로 두 길을 계산하면 세 겹은 2/255까지 벌어진다. 자체 시험(`HdrCompositeSelfTest`)은 한 겹을 1, 세 겹을 2로 본다.
- **생성할지의 판정.** 순수 함수 `EvaluateFrameGeneration`이 아래 표를 위에서부터 본다. 먼저 맞는 것이 이유다. 이력을 버리는 이유는 다음 프레임이 다시 `NoHistory`에서 시작한다.

| `FrameGenerationSkipReason` | 조건 | 이력 |
|---|---|---|
| `Disabled` | 설정이 끔이거나 창이 `Direct`다(통계에 세지 않는다) | 버림 |
| `NoScene` | 창에 쓴 장면 view가 없다 | 버림 |
| `MultipleViews` | 창에 쓴 장면 view가 둘 이상이다(Warning 한 번) | 버림 |
| `UnsupportedView` | 직교 투영이거나, 깊이가 없거나, 장면 사각형이 창을 벗어나거나, 그 view의 결과가 없다 | 버림 |
| `TooSmall` | 창의 한 변이 64보다 작거나 렌더 크기의 한 변이 8보다 작다 | 버림 |
| `HistoryReset` | 그 view의 `historyReset`이 참이다 | 이 프레임부터 새로 쌓음 |
| `NoHistory` | 앞 장면 층이 없거나 D9의 크기·사각형·형식·전달 함수·HDR 밝기 범위·왜곡 여부가 바뀌었다(이력을 가진 `FrameInterpolation`이 정한다) | 이 프레임부터 새로 쌓음 |
| `None` | 생성한다 | 이어 씀 |

- **쓸 수 있는가.** `FrameGeneration::QueryCaps(장치, 엔진 셰이더)`가 이유 하나를 돌려준다: `Supported` · `NoPresentQueue`(`DeviceFeatures::pacedPresent`가 거짓) · `UnsupportedDevice`(보간이 요구하는 장치 조건) · `MissingShaders`. 장치 조건은 `OpticalFlow::IsSupported`가 보는 것 그대로다.
- **밝기 범위.** 순수 함수 `FrameGenerationLuminance(화면 최대, paper white)`가 D6의 식을 낸다. 두 값은 그 view의 `ViewDisplayOutput`(`peakNits`·`paperWhiteNits`)에서 온다. 범위가 바뀐 프레임은 앞 luma와 배율이 달라 비교할 수 없으므로 이력을 새로 쌓는다. 톤 곡선이 쓴 값과 같으므로 호스트에서 따로 받지 않는다. 0 이하이거나 유한하지 않으면 최대는 1000 nit, paper white는 기본값을 쓴다. SDR 창은 쓰지 않는다.
- **장면 층의 형식.** SDR view는 표시 색을 `RGBA8UnormSrgb`에 쓰고(51.8.15절) HDR·선형 출력은 `RGBA16Float`에 쓴다. 그래서 창의 장면 층은 둘 가운데 하나다. 이력은 복사로 채우므로 같은 형식으로 만들고, 형식이 바뀌면 다시 시작한다. 생성 프레임은 늘 `RGBA16Float`다. SDR 층을 float로 바꾸지 않는 까닭은 그린 프레임이 기능을 끈 그림과 같아야 하기 때문이다.
- **설정.** `render.frame_generation`(0 끔 · 1 FSR, 기본 0)과 `render.frame_generation.visualize`(0 장면 · 1 움직임 · 2 가림)다. 둘 다 실행 중에 바꾼다. 게임 lane이 읽어 프레임 packet에 싣는다.
- **갈무리·자체 시험.** 화면 갈무리와 동영상 저장은 그린 프레임만 담는다. `UiWindowLayers::generatedCapture`에 텍스처를 주면 생성 프레임도 같은 방식으로 따로 담는다. Sandbox의 `--capture-generated <png>`가 이것을 쓴다(`--capture`와 함께). 생성한 프레임이 하나도 없으면 실행 실패다.
- **늘어나는 지연.** 그린 프레임 N은 G(N)을 먼저 보인 뒤에 나온다. 그래서 끈 것보다 약 (그린 프레임 간격 ÷ 2 + 보간 시간)만큼 늦다. 60 프레임이면 8.3 ms에 보간 시간을 더한 값이다. 이것은 방식 자체의 비용이라 없앨 수 없고, 그 밖에 쌓이는 것을 줄인다.
- **줄이기.** 표시 쌍을 기다리는 자리를 렌더 lane이 아니라 **게임 프레임이 입력을 읽기 앞**에 둔다. 렌더 lane에서 기다리면 이미 읽은 입력이 그만큼 낡는다. 게임 lane은 장치를 만질 수 없으므로 `AcquirePacedFrame`을 부르지 못한다. 그래서 두 lane이 함께 보는 `PacedFrameGate`(Graphics, 플랫폼 없음)를 둔다.
  - 게임 lane: `Wait(시간)` → 입력을 읽음 → `Begin()`이 준 `PacedFrameTicket`을 packet에 싣는다.
  - 표시 스레드가 그 프레임을 다 내보내면 표를 돌려준다. 그리지 못하고 버린 프레임은 표의 소멸자가 돌려준다. 그래서 어느 길로 끝나도 수가 맞는다.
  - `Wait`는 돌아오지 않은 표가 하나 이하가 될 때까지 기다린다. 쌍이 둘이라 하나가 비어 있으면 렌더 lane의 `AcquirePacedFrame`이 막히지 않는다.
  - 창 스레드가 게임 lane이면 표시 스레드의 `Present`가 창 메시지를 기다릴 수 있다. 그래서 `Wait`는 짧게 나눠 부르고 사이마다 메시지를 처리한다. 모두 합쳐 1초가 지나면 그냥 진행한다(렌더 lane이 다시 막는다).
  - 표는 렌더 lane이 마지막 프레임을 `Paced`로 내보낸 동안만 받는다(`ScreenRenderer::IsPaced`). `Direct`인 창에서도 받으면 게임 lane이 렌더 lane보다 한 프레임만 앞서게 되어, 기능을 끈 창의 처리량이 달라진다. 켠 뒤 첫 프레임은 표 없이 나가고 그래도 수는 맞는다.
  - NVIDIA Reflex와 AMD Anti-Lag 2는 범위 밖이다.
- **재기.** 게임 프레임이 입력을 읽은 시각을 렌더 packet에 싣는다(`inputTime`). 켬·끔을 같은 자로 비교하려고 두 방식이 같은 두 값을 낸다.
  - `inputToPresent`: 그린 프레임의 `Present`가 돌아온 시각까지다. `Direct`는 `Device::SetPresentInputTime(swapChain, inputTime)`으로 다음 present의 입력 시각을 알린다.
  - `inputToDisplay`: 화면에 나온 시각까지다. `Present`마다 번호(`GetLastPresentCount`)와 입력 시각을 `PresentTimeline`(Graphics, 플랫폼 없음, 최근 16개)에 적어 두고, `GetFrameStatistics`가 알린 번호와 `SyncQPCTime`을 짝지어 낸다. `PresentRefreshCount`와 `SyncRefreshCount`가 다르면 그 시각은 그 그림이 나온 때가 아니므로 버린다. 화면이 통계를 주지 않으면(합성기를 거치는 창, 찢김 허용) 0이고, 이때는 `inputToPresent`만 본다.
- **통계.** Trace 카운터 `frame_generation.generated`·`frame_generation.skipped`·`frame_generation.pacing_error_ms`·`frame_generation.input_to_present_ms`·`frame_generation.input_to_display_ms`를 낸다. 이유별 수는 `FrameGeneration::Statistics()`에 있다. 프레임률은 그린 것과 표시한 것을 나눠 보인다.
- **트렁크와의 차례.** Graphics·RenderGraph·UiRender·Renderer의 것은 트렁크를 합치기 전에 만든다. Sandbox 호스트에 잇는 것, 전체 화면 전환 시험, `--capture-generated`는 합친 뒤에 한다(트렁크가 같은 파일을 바꾸었다).
- **데모 옵션.** SkyCarrier 옵션창의 FPS 탭에 `Frame Generation`(Off · AMD FSR) 줄을 더한다. 기본은 Off다. 쓸 수 없는 장치에서는 고르지 못하고 까닭을 보인다. OSD는 생성 프레임이 있는 동안 `60 / 120 fps`처럼 그린 프레임과 표시한 프레임을 함께 보인다.
- **Sandbox 연결(개정 841).** `ScreenHost::BeginInput`이 게임 프레임의 첫 단계(창 메시지를 읽기 앞)에서 기다리고 입력 시각을 적는다. `ScreenRenderer`가 위의 차례를 부른다. 장면을 그리지 않는 화면 시험은 설정을 읽지 않으므로 늘 `Direct`다. 종료할 때는 장면 도우미를 닫는 작업에서 이력을 함께 놓는다. 그 뒤로 미루면 lane 자원을 닫을 때 회수할 것이 남는다. Strata의 Tryout은 아직 잇지 않았다.
- **창 시험.** `FrameGenerationScreenTest`가 시험 장면을 자식 엔진으로 그린다: 켠 창의 그린 프레임이 끈 창과 1/255 안에서 같고(멈춘 카메라, 도는 카메라, 크기를 바꾼 창, 검증 계층), 멈춘 장면의 생성 프레임이 그린 프레임과 같고, 도는 카메라의 생성 프레임과 앞뒤 두 그린 프레임의 차이가 그 둘의 차이의 0.8배 안이다. 크기는 `Paced`로 여러 장을 내보낸 뒤에 바꾼다(`--resize-after-scene-ready`). 도중에 껐다 켠 창(`--set-after-scene-ready`)은 켠 첫 프레임에 생성 프레임이 없고 그다음 프레임부터 생성한다. 실행은 찍기를 요청한 프레임 R + K의 다음 프레임까지 같은 갈무리에 덮어 그리고 끝나므로, 파일에 남는 것은 R + K + 1이다. 켜는 시점은 그 프레임을 기준으로 잡는다. Sandbox의 전체 화면은 창 크기와 모니터 해상도를 바꾸는 것이라 스왑체인에는 크기 바꾸기와 같다.

### 57.8 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| FG1 | a 반입·mount, b optical flow(콜백·CS 타입·host·이력) | 이 장 리뷰 |
| FG2 | 준비 pass, 보간, 채움, 렌즈 왜곡, 장면 바뀜 처리, 시각화 | FG1 |
| FG3 | Graphics 표시 API, `PresentPacing`, D3D12 표시 queue·스레드, `ALLOW_TEARING` | 없음(FG1과 나란히 가능) |
| FG4 | 창 층 두 번 합성, 설정·건너뛰기 이유, 입력 앞 기다리기, 지연·통계 기록 | FG2·FG3 |
| FG5 | SkyCarrier 옵션·OSD, 3070 Ti 확인, 비용·지연 측정, async compute 결정 | FG4 |
| FG6 | Vulkan(표시 queue) | FG5 |

코드는 Rendering의 LS3–LS7 묶음과 SkyCarrier 브랜치가 트렁크에 들어간 뒤 그 트렁크에서 시작한다.

### 57.9 완료 기준

- **반입(FG1a).** 정책 검사 `third-party`가 통과한다. 새 가상 루트의 헤더를 include한 셰이더가 D3D12와 Vulkan 형식에서 경고 없이 컴파일된다. 설치형 SDK와 엔진 쿠킹 배치에 새 폴더가 들어간다.
- **단위.** `PresentPacing`: 고른 간격, 흔들리는 간격, `Present`가 여유보다 오래 걸려도 주기가 늘지 않음, 0.1초 넘는 간격 뒤 비움, 음수 방지, 생성 프레임 없음(시각은 시험이 준다 — 실제 시간을 재지 않는다). 건너뛰기 이유 표 전부와 겹칠 때의 차례. HDR 최대값 식. 지원하지 않는 이유와 이어지는 실패 뒤의 `Direct`. `PacedFrameGate`: 표가 하나 남으면 지나가고 둘이면 막힘, 버린 표도 돌아옴, 시간 초과. `PresentTimeline`: 번호 짝짓기, 밀려난 번호, 번호가 넘칠 때. 표시 상태 전이(가짜 queue로 쌍이 없을 때 막힘·돌려받음·닫기·오류 전달).
- **GPU.** optical flow는 WARP에서도 확인한다. 보간은 WARP의 셰이더 컴파일러 결함으로 죽으므로(트러블슈팅 7.62) 표시 queue와 함께 실제 장치에서 확인한다.
  - wave: 검색 pass의 결과가 groupshared 경로를 강제한 것(`GROUP_OPERATION_FORCE_GROUPSHARED`)과 bit까지 같다.
  - optical flow: 통째로 (dx, dy) 옮긴 그림에서 가장자리를 뺀 블록의 움직임이 정답과 같다(0, 1블록 안, 512 픽셀에 가까운 값). 다른 그림으로 바뀌면 장면 바뀜이 선다.
  - 보간: 정지 장면은 생성 프레임이 그린 프레임과 같다(1/255). 일정한 속도로 움직이는 장면은 가운데 시각에 실제로 그린 그림과 비교해, 앞 프레임을 그대로 다시 보인 것보다 오차가 분명히 작다. 셰이더를 CPU로 옮겨 정상일 때와 고장 났을 때의 비를 재고 그 사이에 문턱을 둔다: 화면 전체의 움직임 0.05, 가까운 물체 둘레 0.08, 두 프레임에서 모두 가려진 틈 0.2. velocity가 없는 움직임은 optical flow를 섞기 전 오차의 0.57배 안이다. 두 그림의 같은 자리 색이 비슷하면 FFX1이 게임 움직임의 색을 남기므로, 움직임이 정확해도 0.48배쯤이다.
  - 장면 바뀜·`historyReset` 다음 프레임에 앞 장면의 색이 섞이지 않는다.
  - 장면이 창보다 작을 때 사각형 밖이 그린 프레임과 같고, 안쪽 움직임의 배율이 맞다.
  - 렌즈 왜곡을 켠 채 움직이는 장면에서 왜곡 LUT의 `zw`를 준 것이 주지 않은 것보다 오차가 작다(방향 확인).
  - 장면 층의 형식: `RGBA8UnormSrgb` 층으로도 이력을 쌓고 정지 장면이 그대로 나온다. 형식이 바뀐 프레임은 생성하지 않는다. 움직이는 장면의 정답은 같은 8 bit로 반올림한 그림이다. 반올림만으로도 오차가 앞 프레임을 되풀이한 것의 0.086배라, 반올림하지 않은 정답과는 0.05 안에 들 수 없다(개정 843).
  - 되풀이되는 실패: 생성한 프레임만 세 번 실패하면, 그 사이의 이력만 쌓은 프레임이 성공해도 `Direct`가 된다. 생성에 성공하면 처음부터 다시 센다.
  - HDR: 장면 층의 가장 밝은 값이 화면 최대 휘도를 넘지 않고, 정지 장면에서 생성 프레임과 그린 프레임의 밝기가 같다. 넘는다면 전달 함수의 최대값을 장면 층의 상한으로 바꾼다.
  - 창 합성: 그린 프레임이 기능을 끈 그림과 1/255 안에서 같다. UI 영역은 두 프레임이 byte까지 같다(UI가 불투명한 픽셀).
- **표시.** 켬·끔 전환, 크기 바꾸기, HDR 전환, 창·전체 화면 전환(화면에 창을 띄워야 하므로 호스트를 잇는 FG4에서), 최소화, 닫기를 차례로 하는 자체 시험에서 검증 계층 오류가 없고 멈추지 않는다. 표시 순서는 늘 G(N), N이다. 간격은 기록만 하고 통과 조건으로 쓰지 않는다.
- **사람 확인.** 3070 Ti에서 SkyCarrier: 부드러움, HUD·자막의 일그러짐, 분사구 열기와 구름, 링 통과, 장면이 바뀌는 순간. 켬·끔의 지연 수치를 함께 적는다.

### 57.10 위험과 확인할 것

- **메모리.** 창 크기 텍스처가 앞 장면 층·생성 장면·UI 층·표시 넷이다. 3440×1440에서 `RGBA16Float` 한 장은 약 40 MB, `RGBA8`은 약 20 MB다. 3 GB 장치에서는 부담이 크다. FG2에서 실제 값을 재어 옵션 설명에 적는다. 3 GB 장치에서 Radia·TSR과 함께 켠 값도 한 번 잰다(그 조합은 지금도 넘친다).
- **이력을 버린 뒤.** FFX1은 이력을 비운 뒤 10 프레임 동안 optical flow를 섞지 않고 motion만 쓴다. 그동안 velocity 없는 반투명은 보간이 거칠다. 그대로 따른다.
- **낮은 프레임.** 그린 프레임이 30 근처면 두 그림의 차이가 커서 일그러짐이 눈에 띄고 지연도 커진다. 막지는 않고 옵션 설명에 "그린 프레임 60 이상 권장"을 적는다.
- **구름·연기.** 볼륨 구름은 velocity가 없고 무늬가 흐려 optical flow가 찾을 특징이 적다. 이력 지연으로 생기던 자국(44장)이 보간에서 더 드러나는지 FG2의 화면 확인에 넣는다.
- **GTX 1060.** 개발 머신의 장치는 AMD가 권장하는 등급보다 낮다. 기능 시험은 되지만 성능과 부드러움의 판단은 3070 Ti에서만 한다.
- **모르는 것.** 표시 스레드의 `Present`와 창 스레드의 메시지 처리가 서로 기다리는 경우가 있는지(FG3에서 최소화·전체 화면 전환 시험으로 확인), 창 모드의 표시 시각 통계가 믿을 만한지.
