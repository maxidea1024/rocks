# 렌더러(Renderer) 설계 — 50. 외부 업스케일러 어댑터 설계(FSR·DLSS·XeSS)

[목차](README.ko.md)

## 50. 외부 업스케일러 어댑터 설계(2026-12-19, 개정 502 — 장 신설·UP1 세부)

계획 12.1절(U2 FSR, U3 DLSS·XeSS)과 29.8절 `Upscaler` interface가 남긴 외부 temporal 업스케일러를 들인다. UE 5.8 엔진은 TSR·TAA만 내장하고 FSR·DLSS·XeSS는 공급자 plugin이 `ITemporalUpscaler`(`R/PostProcess/TemporalUpscaler.h` — `FSceneViewFamily::SetTemporalUpscalerInterface`)로 temporal 자리를 바꾼다. Rocks는 같은 자리(29.9절 내장 TAA·TAAU 자리)를 `Upscaler` 구현으로 바꾼다. 이 장은 범위·결정·단계를 정하고 단계마다 세부(식·시험)는 구현 전에 덧붙인다(40·44·47·48장과 같다).

- 경로 약어: **R/** = `Engine/Source/Runtime/Renderer/Private`(UE 5.8 로컬 클론), **FFX/** = FidelityFX SDK v2.4.0(`Kits/FidelityFX/` — 태그 v2.4.0, commit 7539ae8b6568), **NGX** = NVIDIA DLSS SDK, **XeSS** = Intel XeSS SDK.

### 50.1 근거

- **UE 자리.** `PostProcessing.cpp:1107–1184`가 `View.Family->GetTemporalUpscalerInterface()`가 있으면 `AddThirdPartyTemporalUpscalerPasses`(:304–362)로 그 `AddPasses`를 TAA·TSR 대신 부른다. history는 view 상태의 `ThirdPartyTemporalUpscalerHistory`이고 upscaler 이름이 같을 때만 다음 프레임에 넘긴다(:327–329·:360). 입력은 장면 색(HDR, render 사각형)·깊이·velocity·노출(eye adaptation)·반투명 전 색·jitter이고 출력은 출력(secondary) 해상도 색과 다음 프레임 history다. 그 뒤 motion blur·bloom·tone map은 출력 해상도다(11절). plugin은 화면 비율도 정한다(`ISceneViewFamilyScreenPercentage` — 품질 모드 → 비율).
- **FSR.** FFX/upscalers/fsr3 — FSR 3.1.6 업스케일러(`FFX_FSR3UPSCALER_VERSION` 3.1.6). GPU 헤더(`include/gpu/fsr3upscaler/*.h`·`include/gpu/fsr1/ffx_fsr1.h`·`include/gpu/spd/ffx_spd.h`·`api/internal/gpu/ffx_core*.h`)와 host(`internal/ffx_fsr3upscaler.cpp`)는 SDK `docs/license.md`의 MIT 예외 목록에 있다(그 밖의 SDK 파일 — 특히 FSR 4·frame generation·prebuilt DLL — 은 "binary form only" AMD 라이선스라 들이지 않는다). pass: prepare inputs → luma pyramid(SPD) → shading change pyramid → shading change → prepare reactivity → luma instability → accumulate(또는 accumulate + sharpen) → RCAS, 선택 pass로 reactive 만들기(`GENERATE_REACTIVE`)·debug view(`include/ffx_fsr3upscaler.h:82–97`). GPU 헤더는 HLSL만 있다(v2.4.0에 GLSL 판이 없다).
- **DLSS.** NGX DLSS Super Resolution(D3D11·D3D12·Vulkan, RTX GPU와 드라이버 필요). UE DLSS plugin은 Streamline이 아니라 NGX를 직접 부른다(`NGXRHI` — 장치·명령 목록·자원의 native handle로 `NVSDK_NGX_*_EvaluateFeature`). 품질 모드 비율은 `NGX_DLSS_GET_OPTIMAL_SETTINGS`가 준다.
- **XeSS.** XeSS Super Resolution(D3D12, 1.3부터 Vulkan — Intel 밖 GPU는 DP4a 경로, SM 6.4). 품질 모드 비율은 `xessGetOptimalInputResolution`이 준다.
- **이 머신.** GeForce GTX 1060(Pascal — RTX 아님): DLSS는 NGX가 지원 안 함을 돌려주는 경로만 확인할 수 있고, XeSS DP4a·FSR은 실행 확인이 된다. DLSS 실행 확인은 RTX 장치가 있을 때의 사람 확인(묶음 끝 목록)이다.

### 50.2 Rocks 결정(권장안)

- **D1 고르기.** `PostSettings::temporalUpscaler`(`TemporalUpscalerMethod` — `Builtin` 0·`Fsr` 1·`Dlss` 2·`XeSS` 3, 기본 `Builtin`)는 `antiAliasing == TemporalAA`일 때만 뜻이 있다(UE plugin CVar `r.FidelityFX.FSR3.Enabled`·`r.NGX.DLSS.Enable`가 TAA·TSR 자리를 바꾸는 것과 같다). CVar `render.temporal_upscaler`(0–3). 고른 어댑터가 장치·SDK·셰이더 없음으로 쓸 수 없으면 그 view는 내장 TAA로 그리고 (view, 방식, 이유)마다 Warning 한 번이다(UE plugin도 엔진 upscaler로 돌아간다 — 조용한 대체 아님).
- **D2 품질 모드.** `PostSettings::upscalerQuality`(`UpscalerQualityMode` — `Custom` 0·`NativeAA` 1·`Quality` 2·`Balanced` 3·`Performance` 4·`UltraPerformance` 5, 기본 `Custom`). `Custom`이면 지금처럼 `render.screen_percentage`(29.8절)다. 그 밖이면 어댑터가 비율을 정한다: FSR 고정 표(1.0·1.5·1.7·2.0·3.0 — `ffxFsr3UpscalerGetUpscaleRatioFromQualityMode`), DLSS·XeSS는 SDK 질의다. 내장 TAA는 `Custom`만 받는다(그 밖은 Warning 한 번과 `Custom`).
- **D3 jitter.** 엔진 jitter를 그대로 쓴다(29.9절 — upsampling Halton(2, 3), 표본 수 round(8 × 1 ÷ fraction²)). UE plugin도 엔진 jitter를 받고 SDK에 jitter·표본 수를 넘긴다. FSR의 `ffxFsr3UpscalerGetJitterPhaseCount`(버림)와는 표본 수가 1 다를 수 있으나 SDK는 받은 jitter로 계산하므로 맞을 필요가 없다. 어댑터에 넘길 때 부호·단위만 바꾼다(UP 단계 세부).
- **D4 reactive·transparency mask.** FSR·DLSS·XeSS 모두 반투명·입자 자리를 알려 주는 mask를 받는다. Rocks는 불투명만 그린 장면 색 사본(반투명 전 — UE plugin `SceneColorPreAlpha`)을 어댑터가 원할 때만 만들고, FSR은 `GENERATE_REACTIVE` pass로 reactive를 만든다. DLSS는 `InBiasCurrentColorMask`에 같은 reactive를 준다. 머티리얼별 반응성(UE `bOutputsVelocity`·translucency reactive 머티리얼 출력)은 들이지 않는다(UE 5.8 엔진에 없다).
- **D5 FSR 구현.** FFX GPU 헤더를 수정 없이 `Engine/Source/ThirdParty/FidelityFX/`에 들이고(MIT 파일만, 라이선스 파일과 출처 commit 기록), pass마다 Rocks 엔진 CS 타입과 `.rsf` 진입점(FFX `*_pass.hlsl`과 같은 정의 묶음 — 자원은 원문 선언·이름 표)을 둔다. host는 FFX `ffx_fsr3upscaler.cpp`를 참조해 Rocks에서 다시 쓴다(상수 계산·자원 수명·dispatch 크기 — FFX backend interface를 들이지 않는다, 셰이더·파이프라인·자원은 Rocks 한 체계). 퍼뮤테이션: HDR 입력·저해상도 motion·jitter 든 motion·역 깊이·Lanczos LUT(FFX `FFX_FSR3UPSCALER_OPTION_*`), FP16 끔·wave 연산 끔(SPD `FFX_SPD_NO_WAVE_OPERATIONS` — 모든 backend에서 같은 결과). 대상 backend는 compute가 있는 전부(D3D11·D3D12·Vulkan·GLES 3.1 — GLES는 필요한 storage image 형식이 없으면 QueryCaps 거짓).
- **D6 DLSS 구현.** NGX를 직접 부른다(Streamline은 swap chain을 가로채는 층이라 Rocks present 경로와 겹친다 — 들이지 않는다). 먼저 Graphics native interop(UP3a — D3D11·D3D12·Vulkan의 장치·명령 context·텍스처 native handle과 "외부 기록" 그래프 pass: 기록 전 상태 확정·기록 뒤 backend 상태 캐시 무효)을 둔다. SDK는 `Engine/Source/ThirdParty/NvidiaDlss/`(헤더·import lib·`nvngx_dlss.dll`, NVIDIA RTX SDK 라이선스 파일 — 재배포 조건과 표기 의무를 README에 적는다)다. NGX 초기화 값: 엔진 종류 `NVSDK_NGX_ENGINE_TYPE_CUSTOM`, project id = 프로젝트 설정의 GUID(없으면 DLSS 쓸 수 없음 — Warning), 기록 경로 = 로그 폴더. DLSS Ray Reconstruction·Frame Generation은 범위 밖이다.
- **D7 XeSS 구현.** XeSS SDK(Intel Simplified Software License — 재배포 가능)를 `Engine/Source/ThirdParty/IntelXeSS/`에 두고 D3D12·Vulkan에서 UP3a interop으로 부른다. D3D11·GLES는 QueryCaps 거짓이다.
- **D8 history.** 어댑터 history는 어댑터 소유(view id마다 — SDK context·FSR 내부 자원)다(UE는 view 상태에 두고 이름으로 맞춘다 — 방식이 바뀌면 버리는 뜻이 같다). view가 사라지거나 출력 크기·형식·퍼뮤테이션이 바뀌면 다시 만든다(UE plugin과 같다). 내장 TAA history(29.9절)와 겹쳐 만들지 않는다.
- **D9 순서.** 공통 기반(UP1) → FSR(UP2) → interop·DLSS(UP3) → XeSS(UP4).

### 50.3 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| UP1 | 공통 기반: 설정(방식·품질 모드)·CVar, 어댑터 등록·고르기·쓸 수 없음 Warning과 내장 TAA, 품질 모드 → 비율(Configure), 반투명 전 장면 색 사본 경로, view별 어댑터 history 수명 | RS6d |
| UP2 | FSR 3.1.6: ThirdParty 반입, pass CS 타입·퍼뮤테이션, host(상수·자원·dispatch), reactive 만들기, RCAS(사슬 sharpen과 겹치지 않게), 장면 run | UP1 |
| UP3 | UP3a Graphics native interop·외부 기록 pass, UP3b DLSS(NGX 초기화·지원 질의·품질 모드·평가·해제) | UP1 |
| UP4 | XeSS(D3D12·Vulkan) | UP3a |

### 50.4 완료 기준

- 단위: 설정·CVar 범위, 고르기 표(방식 × 장치 능력 × AA 방식), 품질 모드 비율(FSR 표 — 손 계산), Warning 한 번, history 다시 만들기 조건.
- GPU(Sandbox, 묶음 끝): FSR — 정지 장면을 jitter로 N 프레임 모으면 출력 해상도로 그린 기준과 PSNR 문턱 안(문턱은 UP2 세부), 움직이는 물체 잔상 없음(움직임 경계 픽셀이 현재 색과 문턱 안), 반투명 reactive 적용 확인, 장치 넷(D3D11·D3D12·Vulkan·GLES — GLES 쓸 수 없으면 그 사유 Warning이 나오는지). DLSS — 이 머신은 지원 안 함 경로(Warning과 내장 TAA 그림이 내장만 고른 것과 같음), RTX 실행은 사람 확인. XeSS — D3D12·Vulkan에서 정지 장면 수렴.

### 50.5 UP1 세부(개정 502)

1. **설정.** `RenderData/PostSettings.h`에 `TemporalUpscalerMethod`·`UpscalerQualityMode`(D1·D2 값)와 `PostSettings::temporalUpscaler`·`upscalerQuality`를 더한다. CVar `render.temporal_upscaler`(0–3, 기본 0)·`render.upscaler_quality`(0–5, 기본 0)는 렌더러 설정 묶음(`RendererSettings`)이 `SceneFrameSettings`로 옮긴다(기존 `render.temporal_aa.upsampling`과 같은 길).
2. **어댑터 등록.** `Renderer/TemporalUpscalerAdapter.h`: `class TemporalUpscalerAdapter : public Upscaler`(`Method()`, `QueryCaps`, `Configure`, `QualityFraction(mode, outputSize) → Result<float>`, `AddPasses`, `ReleaseView(ViewId)`, `ReleaseAll()`). `RendererGpu`가 방식마다 어댑터 하나를 가진다(`SetTemporalUpscalerAdapter(method, UniquePtr)` — UP2·UP3·UP4가 Open에서 등록, 없으면 null).
3. **고르기.** view마다 `ResolveTemporalUpscaler(settings, caps, adapterPresent) → {method, reason}`: AA가 TemporalAA가 아니면 `Builtin`(adapter 쓰지 않음, Warning 없음), `Builtin`이면 그대로, 어댑터 없음·`QueryCaps().supported` 거짓·비율 범위 밖이면 `Builtin`과 이유(`NotRegistered`·`Unsupported`·`FractionOutOfRange`). 이유가 있으면 (view, 방식, 이유)마다 Warning 한 번(이유가 사라졌다 다시 생기면 다시 한 번).
4. **비율.** 고른 방식이 어댑터이고 품질 모드가 `Custom`이 아니면 render 크기 = `Configure({outputSize, QualityFraction(mode)})`, `Custom`이면 지금 화면 비율이다. 내장이 `Custom`이 아닌 품질 모드를 받으면 Warning 한 번과 `Custom`이다. 어댑터가 고르는 비율은 그 view의 `ScaleViewRect`에 그대로 쓴다(29.8절 규칙 — min 8 올림).
5. **반투명 전 장면 색.** 어댑터 caps에 `needsPreTranslucencyColor`를 더한다. 참이면 반투명 pass 바로 앞에서 장면 색을 같은 형식 그래프 텍스처로 복사하고 `UpscaleInputs::preTranslucencyColor`로 넘긴다(아니면 만들지 않는다).
6. **history 수명.** view가 사라지면(RenderView 표 제거) `ReleaseView`, 렌더러 Close·장치 잃음이면 `ReleaseAll`이다. 방식이 바뀌면 이전 어댑터의 그 view history를 놓는다. 내장 TAA history는 어댑터를 쓰는 동안 만들지 않고, 내장으로 돌아오면 이력 버림(reset)으로 시작한다.
7. **시험(UP1).** 단위: 설정 기본값·CVar 범위 거부, 고르기 표(AA 셋 × 방식 넷 × 어댑터 없음·지원 안 함·비율 범위 밖), Warning 한 번·이유 바뀜 다시 한 번, 품질 모드 내장 거부, 시험용 가짜 어댑터로 Configure 비율·ReleaseView 호출 시점·방식 바뀜 history 놓기·내장 복귀 reset.
