# 렌더러(Renderer) 설계 — 27. RS4 설계(2단계 occlusion·GPU 인스턴스 culling·간접 draw)

[목차](README.ko.md)

## 27. RS4 설계 — 2단계 occlusion·GPU 인스턴스 culling·간접 draw

17절 RS4 행(5.3절 V2–V4, 15.2절 "GPU가 만드는 간접 draw")의 구현 설계다. 2단계 구조(이전 HZB로 1차, 현재 HZB로 가려진 것 재검사)는 계획 11.4절의 요구로, UE 비 Nanite 인스턴스 culling(이전 HZB 한 번 — `InstanceCulling/BuildInstanceDrawCommands.usf:200–230`)에는 없고 Nanite의 main·post pass(`Nanite/NaniteCullingCommon.ush:642`)와 같은 꼴이다. 판정 식은 UE를 옮긴다. 개정 72(초안)·73(교차 검증 반영 — 중요 3·중간 4).

### 27.1 나눔

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| RS4a | CPU 기반: HZB 판정 CPU 참조 함수(`Renderer/OcclusionCull.h`), view마다 occlusion 허용 판정, 그리기 항목마다 간접 인자 template와 간추리기 입력(항목 → 후보 번호·pass 묶음 비트), 단위 시험 | 판정 함수 시험(근평면 걸침·직전 화면 밖·한 texel·발자국 경계·mip 상한·직교·view 사각형 offset), 허용 표(처음·cut·크기 변경·prepass 끔·설정 끔), 인자 template = 지금 직접 draw 인자 |
| RS4b | GPU: compute 셰이더 타입(판정·scan·쓰기·인자), `RendererGpu` pass 순서(27.4절), 간접 draw 기록, 직전 HZB import | 기존 self-test 전부 그대로 PASS(장면 색·깊이 bit 동일) |
| RS4c | self-test: occlusion 장면(엔진 셰이더만 — GLES 포함), 시퀀스, 머티리얼 장면 D의 가려진 WPO·마스크 인스턴스 | 17절 RS4 (a)–(d), 27.8절 |

### 27.2 지금 상태

- V1(CPU frustum·거리)이 `RenderViewResult::visibleRows`를 만들고 `AppendInstanceBatches`가 pass마다(`batches` depth prepass, `materialDepthBatches`, `velocityBatches`, `baseBatches`) 그리기 항목 키로 묶어 `InstanceIndices`(GPU Scene 행 번호 목록, `R32Uint` typed SRV)의 범위를 정한다. 그리기는 묶음 section마다 직접 `DrawIndexed(indexCount, count, …)`이고 인스턴스 offset은 루트 상수(`MeshDrawConstants`)다.
- GPU Scene 항목(21.7절)에 local bounds(중심·반 크기, float4 8–9)와 현재·이전 변환이 있다. view 상수에 `prevTranslatedWorldToClip`·`prevTranslatedWorldToClipNoJitter`가 있고 velocity가 이전 위치를 직전 카메라 기준으로 만든다(`GpuSceneRead.rsh:130`, `VelocityPass.rsf:30`).
- HZB(furthest·closest, 22.9.1절)는 원점이 view 사각형 시작점이다(mip 0 texel (x, y)는 깊이 `viewRectMin + 2·(x, y)` — `BuildHzb.rsf:67–70`, UE `SceneTextureReductions.cpp:310–318`과 같다). 크기는 `HzbSizeFor`(renderSize를 2의 거듭제곱으로 올린 뒤 절반)이고 (장면, view)마다 export해 `ViewHistory`의 직전 HZB로 둔다(22.9.2절).
- 장치: `DrawIndexedIndirect`(인자 20 byte), `ResourceAccess::IndirectArgs`, 버퍼 용도 `Indirect`(D3D11은 `DRAWINDIRECT_ARGS` misc flag — `D3D11Resources.cpp`), typed UAV `RWBuffer<uint>`·`ROCKS_IMAGE_FORMAT(r32ui)`(light grid가 쓴다). GLES 대상은 ES 3.2 context(RenderBase 4장)다.

### 27.3 판정(UE 식)

- **상자 투영.** 인스턴스 local bounds(중심 c, 반 크기 e)와 local → translated world 행렬로 UE `BoxCullFrustum`이다(`NaniteHZBCull.ush:444–541` 원근 — 모서리 여덟의 clip 좌표, `MinW`·`MaxW`, `MinZ = MaxW·M22 + M32`, `MaxZ = MinW·M22 + M32`, `w`가 0을 걸치면 화면 전체, 직교는 `:414–442`). 화면 옆 판정은 하지 않는다(V1이 했다 — UE도 occlusion 판정은 `bSkipFrustumCull`). 직교 여부는 단계마다 그 단계의 `viewToClip`으로 정한다(1차는 직전 — UE `bPrevIsOrtho`, `BuildInstanceDrawCommands.usf:206`). 퍼뮤테이션이 아니라 상수 분기다(투영 종류가 cut 없이 바뀌어도 같은 셰이더).
- **보임 판정.** 근평면을 걸치거나 상자가 근·원평면 사이에 없으면 보임이다(UE는 `PrevCull.bIsVisible && !PrevCull.bCrossesNearPlane`일 때만 HZB를 본다 — `BuildInstanceDrawCommands.usf:208`). 아니면 `GetScreenRect`(`:76–108`, 발자국 4 — 픽셀 중심 덮음, HZB mip 0은 반 해상도 `>> 1`, `MipLevelForRect` `:40–74`), 깊이는 `RoundUpF16(RectMax.z)`(자기 가림 방지 — `BuildInstanceDrawCommands.usf:213`), `IsVisibleHZB(rect, 4×4)`(`:195–200` — furthest 4×4 min ≤ 상자 가장 가까운 깊이면 보임, reversed-Z). mip은 HZB mip 수 − 1로 자른다(UE는 `SampleLevel` clamp에 기댄다).
- **HZB 판정 사각형은 view 상대 (0, 0, renderSize)다.** Rocks HZB 원점이 view 사각형 시작점이므로 `GetScreenRect`의 `ViewRect`에 절대 좌표(UE `HZBTestViewRect = PrevViewInfo.ViewRect`, `NaniteShared.cpp:408`)를 넣지 않는다. 1차는 직전 renderSize, 2차는 현재 renderSize다(허용 조건상 같다).
- **HZB 읽기는 `Load`(명시 mip, mip 크기로 좌표 clamp)다.** UE `!COMPILER_SUPPORTS_GATHER_LOD_RED` 경로(`:128–152`)의 표본점과 같은 texel이고 샘플러가 없다 — GLES에서 `R32Float`는 필터링 불가 형식이라 샘플러 경로는 mip 필터까지 점 표본이어야 하는데, `Load`는 그 조건이 없다.
- **Rocks 편차 하나.** 사각형이 픽셀 중심을 덮지 않는 상자(`bOverlapsPixelCenter` 거짓 — 1차에서는 직전 화면 밖이던 상자, 2차에서는 픽셀 중심 사이의 작은 상자)는 보임이다. UE는 가장자리로 clamp한 사각형을 판정해 strafe로 막 들어온 물체를 가릴 수 있다 — Rocks는 2차가 되살리지만 1차에서 그리는 편이 재검사 일을 줄인다.
- **1차(V2).** 직전 HZB, 이전 변환을 **직전 카메라 기준** translated로(velocity와 같은 공용 함수), `prevTranslatedWorldToClip`(jitter 포함 — HZB가 jitter된 깊이에서 나오므로 UE와 같다, RS6 전에는 jitter 없음)이다.
- **2차(V4).** 1차 깊이로 만든 현재 HZB(V3), 현재 변환, `translatedWorldToClip`이다. 1차에서 보인 것은 다시 보지 않는다.
- **판정하지 않고 늘 보임.** (가) 최대 변위를 정하지 않은 WPO section이 있거나 custom depth를 그리는 인스턴스(53.5절 FU5 — 최대 변위가 있으면 늘린 bounds로 판정한다), (나) occlusion이 허용되지 않은 view(27.5절)의 모든 인스턴스.
- **누락 0 근거.** 2차가 실제로 그린 1차 깊이의 HZB와 현재 변환으로 1차에서 가린 것 전부를 다시 보므로 1차 오차(직전 버림·새 인스턴스·순간 이동·삭제된 occluder)는 2차가 덮는다. 2차의 보수성: WPO 제외, PDO는 깊이를 멀게만 밀고 마스크는 깊이를 덜 쓰므로 HZB가 실제보다 앞서지 않고, furthest는 `RoundDownF16`·상자 깊이는 `RoundUpF16`, 근평면 걸침은 보임, po2 여백 texel은 view 가장자리 clamp 복제다.
- CPU 참조 함수(`Renderer/OcclusionCull.h` — `OcclusionBoxCull`·`OcclusionScreenRect`·`OcclusionMipLevelForRect`·`IsVisibleHzbReference`)가 같은 식을 갖는다. self-test는 읽어 온 HZB로 GPU 판정과 비교한다(27.8절).

### 27.4 프레임 흐름(view마다)

| 순서 | pass | 입력 → 출력 |
|---|---|---|
| 1 | `InstanceOcclusionCull` 1차(compute) | V1 후보(보이는 행), 직전 HZB → 후보마다 표지(비트 0 1차 보임) |
| 2 | 간추리기 P1(compute — scan·쓰기·인자) | depth prepass·머티리얼 depth 항목, 표지 비트 0 → P1 목록, P1 인자 |
| 3 | depth prepass·머티리얼 depth P1(간접) | 깊이 clear 뒤 그림 |
| 4 | HZB 생성(V3) | 1차 깊이 → 현재 HZB |
| 5 | `InstanceOcclusionCull` 2차 | 같은 후보 전체 dispatch(비트 0이면 건너뜀), 현재 HZB → 비트 1(2차 보임) |
| 6 | 간추리기 P2 | 같은 항목, 비트 1 → P2 목록·인자 |
| 7 | depth prepass·머티리얼 depth P2(간접) | 깊이 load(이어 그림) |
| 8 | HZB 생성(최종) | 최종 깊이 → HZB(다음 프레임 직전 HZB) |
| 9 | light grid | 지금 light grid는 HZB를 쓰지 않는다 — HZB 셀 판정을 더하면 최종 HZB 뒤여야 한다(5.3절) |
| 10 | 간추리기 F | velocity·base 항목, 비트 0 ∨ 1 → F 목록·인자 |
| 11 | velocity·base pass(간접) | 지금과 같다 |

- 반투명과 입자도 F 목록을 읽는다(27.10절).
- 그림자 view는 바꾸지 않는다(V5 CPU, 직접 draw — 5.3절).
- **2차는 보류 목록을 만들지 않는다.** 후보 전체로 dispatch하고(후보 수는 CPU가 안다) 1차 보임은 바로 돌아간다 — 간접 dispatch·원자 연산이 필요 없다.
- **prepass를 끈 view**는 occlusion 허용이 거짓이라 1차가 모두 보임이고 4–8은 없다(base pass가 깊이를 쓴다). 그리기 경로는 같은 간접 draw다(코드 경로 하나).
- **허용되지 않은 view의 1차**는 판정 dispatch 없이 표지 버퍼를 1로 올린다(HZB를 묶지 않는다).
- **빈 경우.** view 항목이 없으면 간추린 목록 버퍼를 만들지 않고 CPU `InstanceIndices` view를 그대로 둔다. 그리기가 없으면 인자 버퍼도 없다(null — pass가 인자 접근을 선언하지 않는다). 쓰지 않은 버퍼를 읽는 pass를 만들지 않는다(그래프 검증).
- **간추리기(원자 연산 없음, 결정적).** light grid와 같은 2단 prefix scan(그룹 scan → 그룹 합 scan → 더하기 — 24장 `LightGridScanGroup`·`LightGridScanAdd`와 같은 방식)이다. 단계마다 view의 해당 pass 항목 범위에서 "선택"(그 항목 후보의 표지 & 단계 마스크 ≠ 0, 그리고 항목이 그 단계 pass 묶음에 속함)의 배타 scan S를 만들고, 쓰기 pass가 항목 e(묶음 b)를 `출력[offset_b + S[e] − S[시작_b]]`에 쓴다. 묶음 수는 `S[끝_b] − S[시작_b]`이고 인자 pass가 section마다 인자를 쓴다. 출력 순서는 CPU 목록 순서다.
- **목록 버퍼.** P1·P2·F는 CPU `InstanceIndices`와 같은 크기의 그래프 버퍼(`R32Uint` typed — 쓰기는 UAV, 그리기 VS는 SRV)이고 묶음 offset이 같다(루트 상수 offset 그대로 — 15.2절 GLES base instance 0 규칙). 각각 `texelBufferElements` 상한 안이다(CPU 목록이 이미 그 안 — 22장).
- **표지 버퍼.** view의 V1 후보 수만큼 `R32Uint`(비트 0 1차 보임, 비트 1 2차 보임). CPU가 항목과 나란한 "후보 번호·pass 묶음" 목록(`R32Uint` — 하위 비트 후보 번호, 상위 비트 depth 묶음(P1·P2)·최종 묶음(F) 소속)을 함께 올린다.
- **인자 버퍼.** pass 묶음 셋(P1·P2·F)마다 하나, section마다 `{indexCount, instanceCount, firstIndex, baseVertex, 0}`(20 byte, typed `R32Uint` UAV로 쓰고 `IndirectArgs`로 읽는다 — 용도 `ShaderWrite | Indirect`, Typed). D3D·Vulkan·GLES(base instance 자리 0) 모두 같은 배치다. CPU 인자 template(indexCount·firstIndex·baseVertex·묶음 번호)를 올리고 인자 pass가 instanceCount만 채운다.

### 27.5 occlusion 허용(view마다, CPU)

허용 = depth prepass 켬 ∧ 직전 HZB 있음 ∧ `historyReset` 아님(처음·cut·teleport — 22장 `ViewHistory`) ∧ 직전 HZB의 renderSize = 이번 renderSize ∧ 렌더러 설정 `render.occlusion`(기본 켬 — UE `r.HZBOcclusion` 끔 스위치) ∧ view 종류가 허용(지금은 장면 view 전부 — scene capture 같은 view 종류가 생기면 거기서 끈다). 거짓이면 1차가 모두 보임이고 2차는 없다(5.3절 보수 규칙).

### 27.6 셰이더 타입(`RendererShaders` 엔진 compute)

| 타입 | 원문 | 쓰기 자원 | 읽기 자원 |
|---|---|---|---|
| `InstanceOcclusionCullCompute` | `Scene/InstanceOcclusionCull.rsf` | 표지 | GPU Scene, 후보 목록, HZB(`Texture2D<float>` `Load`) |
| `InstanceListSelectCompute` | `Scene/InstanceListSelect.rsf` | 선택(0·1) | 항목 후보·묶음 목록, 표지 |
| (scan) `LightGridScanGroupCompute`·`LightGridScanAddCompute` | 24장 원문 그대로 | 배타 scan | 선택 |
| `InstanceListWriteCompute` | `Scene/InstanceListWrite.rsf` | 출력 목록 | CPU 목록, 항목 묶음 시작, 선택, scan |
| `IndirectArgsBuildCompute` | `Scene/IndirectArgsBuild.rsf` | 인자 | 인자 template(indexCount·firstIndex·묶음 시작·수), 선택, scan |

- 쓰기 자원은 모두 `ROCKS_IMAGE_FORMAT(r32ui) RWBuffer<uint>`(light grid와 같다)이고 pass마다 하나(scan은 둘)다(GLES ES 3.2 compute image 최소 한도 4 안). 원자 연산은 쓰지 않는다. scan은 light grid의 다단계 scan을 공용 함수(`AddExclusiveScanPasses` — `LightGridGpu.h`)로 꺼내 같이 쓴다.
- 구현: `Renderer/InstanceCullingGpu.h`(`AddInstanceCullPass`·`AddInstanceListPasses`·`AddIndirectArgsPass`), `RendererGpu::AddScenePasses`의 view 흐름(27.4절 순서), HZB 생성은 두 번 부르는 함수(V3 `HzbOcclusion*` — export하지 않음, 최종 `Hzb*` — 직전 HZB로 export). 판정 후보의 늘 보임 비트는 `RenderScene::OcclusionExempt`(Draw section에 WPO 머티리얼)와 GPU 행이 없는 행이다.
- 단계 차이(1·2차, 단계 마스크)는 pass 상수(`OcclusionCullConstants`·`InstanceListConstants`)다. 공유 `View`·`Scene` slot을 쓴다.

### 27.7 그리기 기록

- `DrawBatch`에 간접 칸(인자 그래프 버퍼, 첫 인자 위치)을 더한다. 있으면 section마다 `DrawIndexedIndirect(인자, 위치 + section × 20)`이고 루트 상수 offset은 지금과 같다. pass 접근에 인자 버퍼 `IndirectArgs`와 목록 버퍼 SRV를 더한다.
- view의 depth·머티리얼 depth·velocity·base 묶음은 모두 간접이다. 반투명 쪽은 27.10절이다. 그림자·디버그·self-test 직접 draw는 그대로다.

### 27.8 시험(RS4c)

- **occlusion 장면.** 엔진 셰이더만(위치 전용 depth prepass·velocity — RS0a self-test 3부와 같은 꼴)이라 GLES도 돈다. 큰 벽(occluder) 뒤 작은 cube 격자, 벽 옆으로 보이는 cube 몇. view는 셋이다: 보통 원근, viewRect offset이 있는 view(`viewRectMin ≠ 0` — HZB view 상대 규칙), 직교 view.
- **누락 0(계획 13.1절).** (가) 결과 깊이가 `render.occlusion` 끈 실행과 bit로 같다(보이는 것을 빼면 깊이가 달라진다 — 픽셀 단위 기준). (나) 인스턴스 단위: CPU ray(픽셀 중심)로 3 픽셀 이상 보이는 인스턴스 집합 V_ref ⊆ 읽어 온 F 목록 V_submit(1–2 픽셀 sliver는 CPU double·GPU fp32 래스터 경계 차이라 빼고 센다).
- **culling이 일한다.** 정지 두 번째 프레임부터 벽 뒤 cube가 F에 없다(개수 기대).
- **시퀀스.** 정지 → 느린 strafe(벽 가장자리로 cube가 드러남) → occluder 이동 → occluder 삭제(직전 HZB가 막던 cube가 2차에서 복구 — 복구 수 > 0, 읽어 온 표지로 셈) → cut(`historyReset` — 모두 1차 보임, 비트 1 없음) → teleport(같다) → renderSize 변경(직전 HZB 무효) → prepass 끔 프레임(F = V1).
- **GPU 판정 = CPU 참조.** 1·2차 표지를 읽어 와 같은 HZB(읽어 온 직전·현재 HZB)·같은 행렬로 CPU 참조와 비교한다. CPU double 값이 판정 경계(깊이 비교·사각형 픽셀 중심·mip 선택)에서 1e-5 안인 후보는 빼고 센다.
- **머티리얼 경로(장치 6개).** 머티리얼 장면 D의 엔진 기본 머티리얼 벽 뒤에 마스크 plane과 WPO cube를 더한다(화면에 안 보임 — 기존 대조 그대로): 둘째 프레임부터 마스크 plane은 F에 없고(머티리얼 depth P1·P2 간접 경로), WPO cube는 늘 F에 있다. 기존 장면 D·E 대조와 prepass 끈 실행은 그대로 PASS다.
- **구현(RS4c — `RendererSelfTest.cpp` 4부, 개정 76).** occlusion 켬·끔 렌더러 둘이 같은 packet을 그린다. 장면: 벽(Plane 400 × 600) 뒤 cube 16개, 벽 옆 cube 둘, 큰 월드 카메라. view: 원근 256×144, 같은 원근에 view 사각형 offset (20, 10)(버퍼 300×180), 직교 128²(폭 1600). 시퀀스: 처음 → 정지(벽 뒤 절반 이상 가림) → strafe 40 cm → 벽 600 cm 올림(2차 복구 > 0) → 벽 제자리 → 정지 → 벽 삭제(2차 복구 > 0) → cut(모두 1차 보임) → view 0 크기 변경(그 view만 occlusion 없음). 프레임·view마다 깊이 bit 동일, V_ref(3 픽셀 이상) ⊆ 표지 ≠ 0, GPU 표지 = CPU 참조(직전 HZB = `PreviousHzb` handle, 현재 HZB = `RendererSceneOutput::occlusionHzb` export — bounds를 ±1e-4 상대로 흔든 판정이 다른 후보는 뺀다). 장면 D: 벽 뒤 마스크 plane·WPO cube의 셋째 프레임 표지(prepass 실행 0·1, prepass 없는 실행 1·1). 시험 출력은 `RendererSceneOutput::cullingFlags`·`occlusion`·`occlusionHzb`다.
- **GLES.** base instance 0 간접 draw + 루트 상수 offset 경로의 깊이가 D3D12와 같다(17절 RS4 (d)).
- **간추리기 GPU 시험(RS4b 리뷰 반영 — `InstanceCullingSelfTest.cpp`).** 합성 표지(후보 50개 — 홀수 1, 3의 배수 짝수 2, 나머지 0)와 view 범위가 0이 아닌 위치에서 시작하는 묶음(1·5·130·44 depth, 120·0 최종 — 130은 scan 그룹을 넘는다, section 1–3개)으로 P1·P2·F 목록과 간접 인자를 읽어 CPU 기대(묶음 offset에서 CPU 순서, section마다 같은 수)와 대조한다. 엔진 셰이더만이라 GLES도 돈다.
- **계약 검사.** view 항목 범위가 연속이 아니면(범위 안 항목 수 ≠ 그 view 묶음 수 합) Error와 실패, 그릴 section이 있는데 인자가 없으면 Error와 실패다. 판정 mip이 피라미드를 넘으면(계약 밖) 자르지 않고 보임이다.
- **CPU 단위(RS4a).** 판정 함수(UE 식의 손 계산 값), `MipLevelForRect` 경계·mip 상한, view 사각형 offset, 허용 표, 인자 template, 후보·묶음 목록.
- **비용.** HZB 두 번·판정·간추리기의 GPU 시간은 16장 geometry/depth 예산 안의 측정 항목이다.

### 27.9 남는 것

- RS-T11(WPO bounds는 53.5절 FU5에서 끝남): 그림자 view GPU culling, 여러 view 한 dispatch·multi-draw indirect(backend 최적화 — 15.2절), 인스턴스 occlusion query(UE `InstanceOcclusionQueryMask`).

### 27.10 반투명과 입자의 간접 그리기(개정 924)

상태: 구현 끝(2026-12-31). 실제 GPU에서는 아직 돌리지 않았다. 엔진 셰이더 둘이 바뀌어 다시 쿠킹해야 한다. 요청은 Plume PUR22다.

지금은 깊이를 쓰는 메시와 지형만 판정 결과를 쓴다. 입자와 반투명 메시는 벽 뒤에 있어도 정점과 화소 일을 모두 한다. UE는 primitive 단위로 반투명도 버린다(`SceneVisibility.cpp:3318`). 효과는 대부분 반투명이라 "가림 판정 제외" 같은 설정도 이 일이 있어야 뜻이 있다.

**판정은 이미 있다.** 입자 행과 반투명 메시 행도 V1 후보이고 GPU Scene에 bounds가 있어 표지가 나온다. 빠진 것은 그리기가 표지를 읽는 길이다. 셰이더 타입은 늘지 않고 `InstanceListSelect.rsf`와 `IndirectArgsBuild.rsf` 둘이 바뀐다.

| 그리기 | 지금 | 바뀐 뒤 |
|---|---|---|
| 불투명·마스크 입자의 depth·base·velocity | 직접, 1차 depth에만 | P1·P2·F 목록의 간접 |
| 반투명(순서·DOF 단계 전부, Modulate, holdout 누적), 굴절, 반투명 velocity, 물, Radia 앞층 | 직접 | F 목록의 간접 |
| 그림자, custom depth, 편집 pass, Wireframe, 볼륨 안개·반투명 조명 볼륨 표지, 물 깊이 | 직접 | 그대로 |

- **입자 항목.** 입자 묶음은 색인 목록이 `particleData`에 있어 `InstanceIndices`를 읽지 않는다. 지형처럼 묶음마다 **항목 하나**를 목록에 둔다(`InstanceBatch::listEntry`). 항목이 뽑히면 입자 전부를, 아니면 0개를 그린다. 그래서 인자 template에 다섯째 칸 "항목마다 인스턴스 수"를 더한다. 메시와 지형은 1, 입자는 묶음의 입자 수다. 인자의 `instanceCount`는 뽑힌 수 × 이 값이다.
- **반투명 항목.** 반투명·굴절·물 묶음의 항목에도 후보 번호와 최종 묶음(F) 비트를 적는다. 후보 번호는 `MeshRows()` 순서로 센다(후보 목록과 같은 순서). 반투명 목록들은 지형 항목 바로 뒤에 있으므로 view 항목 범위가 거기까지 늘어난다. custom depth부터는 범위 밖이다.
- **늘 뽑는 항목.** 새 비트 `InstanceCandidateAlwaysSelected`(bit 30)가 있으면 표지를 읽지 않고 뽑는다. 쓰는 곳은 셋이다. (가) 깊이를 보지 않는 `AfterMotionBlur` 반투명: 벽 뒤에 있어도 보여야 한다. (나) 반투명·굴절·물 지형과 편집 덧그리기: 지형 판정은 base 항목의 머티리얼로만 정점 이동을 보므로(`AppendTerrainCullEntries`) 이 머티리얼들에는 쓸 수 없다. (다) `MeshRows()`에 없는 행. 목록 버퍼를 하나만 묶을 수 있어, 이 항목들도 간접으로 그리고 늘 뽑는다.
- **지형의 묶음 시작.** 지형 그리기의 `instanceOffset`은 LOD 블록 번호라 목록 자리가 아니다. 그래서 반투명 쪽 지형도 `DrawBatch::listEntry`에 묶음의 목록 자리를 적는다. 인자 template은 그 값을 읽는다.
- **후보가 없는 view.** 보이는 메시 없이 지형 덧그리기만 있는 Wireframe view에는 항목은 있고 후보는 없다. 표지 버퍼를 아무도 쓰지 않으면 그래프가 읽기를 거부하므로, 후보가 없으면 1 하나를 올린다.
- **순서.** 간추리기는 CPU 목록 순서를 지키고 묶음끼리 섞지 않으므로 뒤 → 앞 순서가 그대로다.
- **항목을 두는 pass.** 간접으로 그리는 pass의 입자만 항목을 둔다. 항목 자리가 없으면 그리지 않고 다른 묶음처럼 센다(Error). 직접 그리는 pass의 입자는 지금처럼 자리를 쓰지 않아 목록이 차도 그린다.
- `DrawBatch::direct`는 쓰는 곳이 없어져 지운다. 입자도 2차 depth prepass에 들어가므로 1차에서 가린 입자가 드러나는 프레임에 빠지지 않는다.

**가림 판정 방식.** `RenderInstanceDesc::occlusionTest`(`RenderOcclusionTest`)를 더한다. 바꾸려면 인스턴스를 다시 추가한다(UE도 프록시를 다시 만든다).

| 값 | 뜻 | UE `ENiagaraOcclusionQueryMode` |
|---|---|---|
| `Automatic`(기본) | 27.3절 규칙: 변위 한도가 없는 WPO나 custom depth면 판정하지 않는다 | `Default` |
| `Never` | 판정하지 않는다. 가려져도 늘 그린다 | `AlwaysDisabled` |
| `Always` | 위 예외 없이 판정한다. 깊이를 보지 않는 반투명도 가려지면 그리지 않는다. bounds가 맞는지는 부른 쪽 책임이다 | `AlwaysEnabled` |

- `RenderScene::OcclusionExempt`가 이 값을 먼저 본다. Polyte 후보(`PolyteAlwaysVisible`)도 같은 함수를 읽는다.
- `RenderSceneSubsystem::AddParticlePrimitive`가 셋째 인자로 받는다. 컴포넌트의 값이 바뀌면 Plume이 행을 빼고 다시 넣는다.
- UE의 `Default`는 깊이를 보지 않는 머티리얼을 아직 따지지 않는다(`NiagaraComponent.cpp:544`의 TODO). 가려지면 안 되는 효과가 사라지는 분명한 결함이라 여기서는 (가)로 막는다. 메시는 UE도 막는다(`SkeletalMeshSceneProxy.cpp:1458`). UE는 primitive 전체를 빼지만 여기서는 그 묶음만 뺀다.

**남는 한계.** 판정은 V1과 같이 물체의 bounds 하나로 한다. 입자마다 따로 판정하지 않는다. occlusion을 허용하지 않은 view(27.5절)에서는 모두 그린다. `traits.disableDepthTest`는 렌더러가 아직 구현하지 않았다. 구현할 때 (가)에 더한다.

**시험.**
- CPU: 묶음마다 항목 하나와 template 다섯째 칸, 후보 번호(Polyte 행이 빠진 `MeshRows()`와 묶음 행이 섞인 경우), 항목 범위가 반투명 목록까지 이어짐, 늘 뽑는 항목 셋, 둘째 view의 지형 물, 후보 없는 Wireframe view, `occlusionTest` 셋 × (WPO·custom depth·보통) 표, 목록이 찼을 때 센 수. 기록 장치의 렌더러는 머티리얼 pass를 그리지 않으므로 반투명 pass의 간접 draw는 장면 PT가 본다.
- GPU: `InstanceCullingSelfTest`의 합성 묶음에 항목마다 인스턴스 수가 1이 아닌 묶음과 늘 뽑는 항목을 더해 목록과 인자를 CPU 기대와 대조한다. 장면 PT에는 bounds만 벽 뒤에 있고 입자는 벽 앞에 있는 물체 둘(`Automatic`, `Never`)을 둔다. 물체마다 불투명 입자와 반투명 입자를 그린다. 첫 프레임은 지난 HZB가 없어 모두 보이고, 둘째 프레임은 `Automatic`의 둘만 사라져야 한다.
