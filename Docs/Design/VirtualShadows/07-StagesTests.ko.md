# 7. 단계와 시험

[목차](README.ko.md)

## 7.1 단계

| 단계 | 내용 | 끝났다고 보는 조건 |
|---|---|---|
| VS1 | 대상 없는 pass(Graphics, render graph), `VirtualShadowLayout.h`, 맵 고르기와 행렬(CPU), 설정 | backend마다 대상 없는 pass로 storage에 쓴 값이 맞다. 맵 행렬과 단계 고르기의 CPU 시험 |
| VS2 | 페이지: 요청, 할당, 이어 붙이기, 초기화 | CPU 기준 구현과 GPU의 표가 같다(7.2절) |
| VS3 | Polyte 그리기: view 만들기, 겹침 시험, 창, 소프트웨어와 하드웨어, voxel, 머티리얼 섹션 | 같은 물체를 16k 깊이로 바로 그린 것과 페이지마다 같다 |
| VS4 | 보통 메시, 지형 | 같다. 인스턴스 묶음과 스킨 메시를 넣는다 |
| VS5 | 한 번 읽기와 읽는 곳 전부, 광선 수 0의 마스크 | 가상 그림자를 켠 기본 장면에서 그림자가 빠진 곳이 없다 |
| VS6 | 캐시: 정적 층, 무효화, 광원의 수명, `LodPending`, 넘침 뒤의 다시 그리기 | 임의로 움직인 뒤의 그림이 캐시를 끈 것과 같다 |
| VS7 | 그림자 맵 안의 광선, 투과, 받는 곳 mask, 막는 물체 가림(HZB) | HZB를 켠 그림이 끈 것과 같다. 반그림자의 폭이 식과 맞는다 |
| VS8 | 작은 광원 맵, 풀이 찰 때의 bias, 품질 묶음, 통계와 보기 모드 | 광원 1000개 장면이 풀 안에 든다 |
| VS9 | 측정과 기본값, 먼 clipmap 미리 거르기의 필요 | 7.4절의 표 |

VS1–VS6까지가 쓸 수 있는 첫 묶음이다. 그 전에는 설정을 켤 수 없다. 켜면 그림자가 빠지는 중간 상태를 내놓지 않는다.

**HZB(VS7).** 풀의 페이지마다 mip 7단을 만든다. Polyte는 지난 프레임의 표와 HZB로 한 번 거르고, 새 HZB로 가려졌던 것을 다시 본다. 자리가 없던 페이지는 보이는 것으로 친다. 보통 메시는 Polyte 뒤에 그리므로 이번 프레임의 HZB로 한 번 본다. HZB는 그려진 페이지만 다시 만든다.

## 7.2 시험

| 시험 | 방법 |
|---|---|
| 단계와 mip 고르기 | CPU와 셰이더가 같은 식인가. 거리와 화면 크기를 훑고, 요청과 읽기가 같은 답인가 |
| clipmap 이동 | 카메라를 임의로 옮기며, 지난 페이지의 새 주소가 월드의 같은 자리인가. 카메라가 원점에서 1000 km 떨어진 때도 본다 |
| 할당 | CPU 기준 구현과 같은 순서로 임의 요청 수백 프레임. 한 자리를 두 페이지가 갖지 않는다, 목록 넷의 합이 풀의 크기다, 오래된 것부터 뺏는다 |
| 이어 붙이기 | 임의로 비운 표에서 모든 칸이 가장 가까운 성긴 페이지를 가리킨다 |
| 무효화 | 상자를 투영한 페이지가 표시되는가. 상자가 여러 페이지, 맵 밖, 두 면에 걸칠 때. 넘친 목록을 합쳤을 때 빠지는 페이지가 없는가 |
| 겹침 시험 | 보수적인가: 겹치는데 버린 것이 하나도 없다. 임의 상자와 임의 플래그로 견준다 |
| 창 나누기 | cluster가 창의 변에 걸칠 때 화소가 두 번 빠지거나 새지 않는다 |
| 래스터 | 소프트웨어만, 하드웨어만, 섞음이 같은 페이지 내용을 낸다(지금 Polyte의 허용 오차) |
| 광선 | 높이 h의 네모 판이 바닥에 드리운 반그림자의 폭이 `2 h tan(각반지름)`인가. 얇은 판의 빛샘이 없는가 |
| 캐시 | 임의로 물체와 광원을 옮기고 지우고 더하는 200프레임. 프레임마다 캐시를 끈 결과와 풀의 내용을 견준다 |
| 넘침 | 목록과 풀의 용량을 일부러 작게 둔다. 경고가 한 번 나고, 용량이 자란 뒤 그림이 온전해진다 |
| 지원하지 않는 장치 | D3D11, GLES, 기능 bit를 하나씩 끈 장치에서 atlas 그림자가 그대로 나온다 |
| 자기 시험 장면 | 방향광과 물체, 점 광원, 투과 재질, 작은 광원 다수, 반투명과 안개, 화면 분할(Deferred와 Forward+) |

CPU 기준 구현은 시험 폴더에 둔다. 셰이더의 식을 옮긴 것이 아니라 정의(무엇이 참이어야 하는가)로 견준다.

## 7.3 설정

이름은 모두 `render.virtual_shadows.` 뒤에 온다. "범위"가 없는 bool은 켬과 끔이다.

| 이름 | 기본 | 범위 | UE |
|---|---|---|---|
| `enabled` | 끔 | | `r.Shadow.Virtual.Enable` |
| `max_pages` | 2048 | 512–16384 | `MaxPhysicalPages` |
| `clipmap.first_level`, `.last_level` | 6, 22 | 0–30 | `Clipmap.FirstLevel`, `LastLevel` |
| `clipmap.z_range_scale` | 1000 | 1–10000 | `Clipmap.ZRangeScale` |
| `clipmap.wpo_level_bias` | 3 | 0–10 | `Clipmap.WPODisableDistance.LodBias` |
| `resolution_bias.directional`, `.directional_moving` | 0, 0 | −4–4 | `ResolutionLodBiasDirectional…` |
| `resolution_bias.local`, `.local_moving` | 0, 1 | −4–4 | `ResolutionLodBiasLocal…` |
| `request_stride` | 2 | 1–4 | `PageMarkingPixelStrideX/Y` |
| `request_border` | 0.05 | 0–0.5 | `PageDilationBorderSizeDirectional/Local` |
| `coarse_pixels.dynamic`, `.static`, `.dynamic_polyte` | 16, 1, 4 | 0–128 | `CoarsePagePixelThreshold…` |
| `max_page_age` | 1000 | 1–100000 | `Cache.MaxPageAgeSinceLastRequest` |
| `max_light_age` | 10 | 0–1000 | `Cache.MaxLightAgeSinceLastRequest` |
| `static_after_frames` | 100 | 1–100000 | `Cache.FramesStaticThreshold` |
| `max_invalidations` | 65536 | 1024–1048576 | 없음 |
| `streaming_updates_per_frame` | 64 | 0–16384 | `DeferredInvalidationBudget`(기본 제한 없음) |
| `max_pool_load`, `max_pressure_bias` | 0.85, 2 | 0.1–1, 0–4 | `DynamicRes.MaxPagePoolLoadFactor`, `MaxResolutionLodBias` |
| `max_small_light_updates` | 1 | 0–1024 | `MaxDistantUpdatePerFrame` |
| `receiver_mask.directional`, `.local` | 켬, 끔 | | `UseReceiverMaskDirectional`, `…Local` |
| `max_mask_lights` | 16 | 8, 16, 32 | `OnePassProjection.MaxLightsPerPixel` |
| `rays.*`, `samples.*` | 7, 8 | 0–64, 1–64 | `SMRT.RayCount…`, `SamplesPerRay…` |
| `adaptive` | 켬 | | `SMRT.AdaptiveRayCount` |
| `texel_dither` | 2 | 0–10 | `SMRT.TexelDitherScale…` |
| `normal_bias` | 0.5 | 0–10 | `NormalBias` |
| `screen_ray_length` | 0.015 | 0–0.1 | `ScreenRayLength` |
| `subsurface_min_angle` | 5 | 0–45 | `SubsurfaceShadowMinSourceAngle` |

품질 묶음(그림자)이 바꾸는 값이다. UE `BaseScalability`와 같다.

| 값 | 낮음 | 중간 | 높음 | 매우 높음 | 최고 |
|---|---|---|---|---|---|
| `max_pages` | 512 | 512 | 2048 | 4096 | 8192 |
| `resolution_bias.directional` | 0 | 0 | 0 | −1.5 | −1.5 |
| `resolution_bias.local` | 1 | 1 | 0 | 0 | 0 |
| `resolution_bias.local_moving` | 2 | 2 | 1 | 1 | 0 |
| `rays.directional` / `samples.directional` | 0 / 2 | 4 / 2 | 8 / 4 | 8 / 4 | 16 / 8 |
| `rays.local` / `samples.local` | 0 / 2 | 4 / 2 | 4 / 4 | 8 / 4 | 16 / 8 |

## 7.4 측정(VS9)

GTX 1060(3 GB)과 큰 장치 하나에서 잰다. 1060에서는 풀 512쪽(64 MiB)과 2048쪽(256 MiB)을 모두 본다.

| 잴 것 | 견줄 것 |
|---|---|
| 요청, 할당, 그리기, 마스크의 GPU 시간 | 같은 장면의 CSM 4단과 지역 광원 atlas |
| 카메라가 멈춤, 걷기, 순간 이동한 프레임 | 캐시가 줄인 페이지 수 |
| 보통 메시의 mip마다 그리기 | `SV_ClipDistance` 하나로 그리기(VSD12) |
| CPU의 후보 모으기 | 물체 1만, 10만. 느리면 정적 물체의 후보를 GPU에 남긴다 |
| 셰이더 | 머티리얼 셰이더의 수(그대로여야 한다)와 컴파일 시간 |
| 텍스처 스트리밍과의 메모리 다툼 | 풀이 있을 때 남는 예산 |

기본 끔을 켬으로 바꿀지는 이 표를 보고 사용자가 정한다.
