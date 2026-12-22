# Ignis — 8. CPU·GPU 백엔드

[목차](README.ko.md)

## 8. CPU·GPU 백엔드

### 8.1 두 백엔드가 공유하는 것

백엔드가 다른 것은 **광선 질의와 실행 장치**뿐이다. 아래는 `IgnisCore`의 정의 하나를 두 쪽이 그대로 따른다.

| 공유 정의 | 내용 | 장 |
| --- | --- | --- |
| 표본점 | texel 표본점·볼륨 표본점의 위치·법선·덮음은 `IgnisCore` 함수 하나가 `BakeScene` 내용에서 만든다(파일에는 넣지 않음 — 4.5절). worker가 Prepare 전에 한 번 만들어 두 백엔드에 같은 배열을 준다. GPU가 따로 래스터하지 않는다 | 7.2절 |
| 표본열 | seed → 난수 → 방향 변환 식 | 7.3절 |
| 추정식 | 경로 길이·NEE·MIS 가중·러시안 룰렛·하늘·발광·항 분리 | 7.4–7.5절 |
| 표면 표본 | 표면 데이터 bilinear·wrap·texel 중심 | 6.7절 |
| 광선 규칙 | 시작점 offset, 양면·뒷면, alpha test, 최대 거리 | 8.1.1 |
| 누적 형식 | 항별 float 합 + 표본 수 | 7.6절 |

GPU 셰이더는 같은 식을 HLSL로 다시 쓴다(C++와 HLSL을 한 원본으로 묶지 않는다 — 결정 IGD8). 대신 같은 입력의 표본 하나 단위 결과를 두 쪽이 내는 "단일 경로 시험"으로 식이 같은지 확인한다(13.4절).

#### 8.1.1 광선 규칙

- **시작점 offset**: 표면 위 시작점은 기하 법선 방향으로 `max(2^-8 cm, 16 ulp)`만큼 민다(ulp는 위치 성분과 앞 hit 거리 가운데 큰 값에서 — UE `ApplyRayBias`, 14.10.8절). texel 표본점에서는 광선 방향과 관계없이 늘 + 쪽이다.
- **closest hit**: 간접·하늘·볼륨 표본 광선. 결과는 (인스턴스, 삼각형, 무게중심 좌표, 앞·뒷면, 거리)와 그 앞 반투명 층의 투과율·발광이다.
- **any hit**: 그림자 광선. 막힘이 확인되면 끝난다. Translucent 표면은 transmission을 곱하며 계속 간다(최대 8층, 넘으면 막힘으로 치고 IGN022로 센다. 곱하는 순서와 초과 판정은 후보가 오는 순서와 무관하다 — 14.10.8절).
- **alpha test**: Masked 표면의 후보 hit은 표면 데이터 opacity를 표본해 머티리얼 clip 값보다 작으면 무시한다(6.6절). CPU는 Embree filter 함수, GPU는 ray query 후보 루프에서 한다.
- **앞·뒷면**: 직접 그림자 광선은 앞면이 빛을 보는 한면 표면에만 막히고(two-sided·`castShadowAsTwoSided`면 늘 막음), 그 밖의 광선은 앞·뒷면 모두에 닿는다(6.6절, UE `LM/Lighting/Embree.cpp:243–256`).
- **그림자 끔**: `castStaticShadow` 거짓인 primitive는 모든 광선이 지나간다(4.1절, UE `:526–530`).
- **LOD 거르기**: 표본점과 같은 컴포넌트의 기하는 같은 LOD만, 다른 컴포넌트의 기하는 LOD 0만 닿는다. 표본점이 메시에 없는 광선(볼륨·하늘 capture)은 LOD 0만 닿는다(UE `:337–363`). LOD를 공유하는 메시는 LOD 0만 장면에 있다(4.1절).
- 좌표·단위는 UE와 같다(Z-up, cm). 광선 길이 상한은 `LightBakeSettings.maxRayDistance`(기본 0 = 장면 경계 대각선, 4.2절).

### 8.2 CPU 백엔드(`IgnisCpu`)

- **광선 질의**: Embree 4(Apache-2.0, ThirdParty로 원본 포함). UE CPU Lightmass도 Embree를 쓴다(`LM/Lighting/Embree.cpp`). 직접 BVH를 만들지 않는 이유는 성능·정확성 검증 비용이 크기 때문이다("어려우면 외부 lib").
  - 빌드 설정: 내부 tasking(`EMBREE_TASKING_SYSTEM=INTERNAL` — TBB 없음), ISPC API 끔, 기하 종류는 삼각형만, `RTC_SCENE_FLAG_ROBUST`, BVH 품질 high.
  - 대상: Win64(x64), Mac(Arm64 — Embree 4의 NEON 경로), Linux x64. 명령 집합은 x64 SSE2, Arm64 NEON 하나씩이고 근사 명령을 정확한 나눗셈으로 바꾸므로 x64 CPU 종류는 결과를 바꾸지 않는다(14.10.2절, IGD68).
  - alpha test·transmission·LOD 거르기는 Embree filter 함수로 한다.
  - **동률 hit**: closest hit 거리가 같은 후보(겹친 동일 평면 기하)는 (인스턴스 번호, 삼각형 번호)가 작은 쪽을 고른다. intersect filter가 질의 context에 둔 현재 최선 (거리, 번호)와 비교한다. BVH도 메시마다 한 스레드가 만들어 모양이 스레드 수와 무관하다(14.10.11절).
- **병렬**: `Task` 모듈 `ParallelFor`로 단위 묶음의 줄을 나눈다(14.10.12절). 줄 안 texel 순서는 고정이다. 진행은 `ProgressCounter`로 올린다.
- **SIMD**: 처음은 광선 하나씩(`rtcIntersect1`·`rtcOccluded1`). 광선 묶음(stream)은 측정 뒤 IG-P 단계에서 정한다.
- **메모리**: Embree 장면 + 표면 데이터 + 작업 중 단위 누적. 3.7절 상한.

### 8.3 GPU 백엔드(`IgnisGpu`)

#### 8.3.1 Graphics 층 요구

지금 Graphics는 RT 능력만 알고(`DeviceFeatures::rayTracingTier`·`rayQuery`) 가속 구조 API가 없다. Ignis GPU 백엔드는 아래 최소 집합을 요구한다. 계획 14.4절 `RayScene`(렌더러의 BLAS/TLAS 수명·갱신·skinned)은 이 위에 나중에 선다.

| 요구 | D3D12 | Vulkan |
| --- | --- | --- |
| 능력 | `rayQuery`(Tier 1.1) | `rayQuery`(`VK_KHR_ray_query` + `VK_KHR_acceleration_structure`) |
| BLAS 만들기·빌드 | `BuildRaytracingAccelerationStructure`(삼각형, geometry별 opaque 플래그) | `vkCmdBuildAccelerationStructuresKHR` |
| TLAS 빌드 | instance desc(변환 3×4, instance ID, mask 0xFF, 플래그) | 같음 |
| scratch·결과 버퍼 | 장치 메모리 버퍼, 크기 질의 API | 같음 |
| compact | 선택(처음엔 안 함) | 선택 |
| 셰이더 바인딩 | compute 셰이더에서 TLAS를 SRV로 묶음 | descriptor `ACCELERATION_STRUCTURE_KHR` |
| 셰이더 형식 | DXC SM 6.6(지금 D3D12 형식 값) `RayQuery<>` | DXC → SPIR-V `SPV_KHR_ray_query` |

- RT pipeline(raygen·hit 셰이더·shader binding table)은 쓰지 않는다. 머티리얼 셰이더를 hit 셰이더로 돌리지 않으므로(6.1절) compute 셰이더 안 ray query로 충분하다. GPU Lightmass는 RT pipeline과 UE path tracer 머티리얼을 쓴다(2.2절) — Rocks 차이.
- D3D11·GLES·Metal은 GPU 백엔드가 없다(Metal ray query는 Metal backend의 RT 단계 뒤 후속). 그 장치에서 `Auto`는 CPU다.
- 이 API는 Graphics 공용 변경이다. 단계 IG-RT로 Ignis가 RenderBase 문서 개정과 함께 넣고 렌더 세션에 알린다(결정 IGD9, 14.2절).

#### 8.3.2 커널

| 커널 | 한 thread | 하는 일 |
| --- | --- | --- |
| `IgnisTexelPath` | texel 하나(표본 구간을 번호 순서로) | 7.4절 경로 하나, 항별 누적 버퍼에 더함 |
| `IgnisTraceOccluders` | 광선 하나 | 막는 표면까지의 거리(`BakeBackend::TraceOccluders`, 14.11.5절). 정적 그림자와 깊이 맵이 쓴다 |
| `IgnisVolumeProbe` | 볼륨 표본점 하나(표본 구간을 번호 순서로) | 7.4절 경로(방향 SH 투영) |
| `IgnisSkyCapture` | 하늘 cube texel | 4.3절 하늘 capture |

- 누적은 texel마다 thread 하나가 이번 dispatch의 표본 구간 [first, first + count)을 번호 순서로 지속 누적 버퍼(작업 단위가 끝날 때까지 장치에 남는 float 합)에 바로 더한다. 구간마다 부분합을 따로 만들어 나중에 더하지 않고, 원자 더하기도 없다. 그래서 구간을 어떻게 나눠도 더하는 순서는 표본 0, 1, 2, …이다.
- LOD 거르기(8.1.1절): LOD를 따로 굽는 컴포넌트는 LOD마다 TLAS instance를 두고 instance custom index에 (컴포넌트 번호, LOD)를 담는다. LOD 0이 아닌 instance와 그 컴포넌트의 LOD 0 instance는 non-opaque로 올려 candidate 루프에서 규칙대로 거부한다. 나머지 instance는 opaque 그대로다.
- 표면 데이터는 2D 배열 텍스처(6.7절), 기하 속성(법선·UV·라이트맵 UV)은 구조화 버퍼, 광원·하늘은 상수·구조화 버퍼다.
- **TDR 회피**: dispatch 하나가 GPU 시간 `gpuDispatchBudgetMs`(기본 50 ms)를 넘지 않게 표본 구간 크기를 timestamp로 맞춘다. 표본 seed가 표본 번호로 정해지고 누적 순서가 위와 같으므로 구간을 어떻게 나눠도 checksum이 같다(13.4절 시험).
- **장치 분실**: 장치가 사라지면 마지막으로 끝난 작업 단위까지 파일이 남고, worker는 오류로 끝난다. 다시 시작하면 이어서 굽는다.

### 8.4 GPU를 고르는 조건

`Auto`는 아래를 모두 만족하면 GPU다. 하나라도 아니면 CPU이고 이유를 Info로 남긴다.

1. D3D12 또는 Vulkan 장치이고 `rayQuery`가 참이다.
2. 장면(가속 구조 + 표면 데이터 + 기하 버퍼) 예상 크기가 `gpuMemoryBudgetMiB` 안이다(3.7절).
3. 시작 자기 시험(작은 장면 하나의 표본 몇 개를 CPU 결과와 비교, 13.4절의 축소판)이 통과한다. 드라이버 문제로 결과가 틀린 장치를 거른다.

### 8.5 성능 목표

첫 목표는 UE 대조 장면에서 같은 품질 설정의 굽기 시간을 재는 것이다(측정은 IG-P 단계, `IgnisBench`). 숫자 목표는 첫 측정 뒤 정한다. 측정 항목: 장면 준비 시간, 광선/초(CPU 스레드 수별·GPU), 작업 단위 시간 분포, denoise 시간, 메모리 최고치.
