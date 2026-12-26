# 6. 단계와 시험

## 6.1 단계

| 단계 | 내용 | 선행 |
| --- | --- | --- |
| RT1 | Graphics API(2장): 타입, 규칙 검사, D3D12, Vulkan. 구현함(장치 시험은 RT2의 셰이더와 함께) | — |
| RT2 | 셰이더 바인딩(3장): 리플렉션, 형식 기능, 서술자, MetaCompiler, 렌더 그래프 접근. 구현함(장치 시험은 아직 돌리지 않음) | RT1 |
| RT3 | 장면(4장): BLAS 캐시, 테이블, 인스턴스, TLAS, 통계, 시각화(법선·인스턴스·거리) | RT2 |
| RT4 | Radia 추적 1(5장): 화면 probe, 반사 | RT3 |
| RT4b | Radia 추적 2: 직접광 그림자, radiosity, world probe, 짧은 거리 가림, 반투명 볼륨 | RT4 |
| RT5 | 움직이는 표면: skinned, WPO, 지형 | RT3, 지형 세션의 메시 |
| RT6 | 광선 추적 그림자(광원마다)와 `DynamicGiMethod::RayTraced` | RT5 |
| RT7 | 광선 추적 파이프라인, 히트에서 조명 | RT4b |
| RT8 | BLAS 압축, 측정 뒤 비용 줄이기 | RT5 |

`RenderMode::PathTracing`은 RT7 뒤 Renderer 35장의 단계로 한다. RD11은 RT4, RT4b, RT7이 끝나면 끝이다.

## 6.2 시험 장치

이 PC의 GPU(GTX 1060 3GB)는 ray query를 지원하지 않는다. 두 소프트웨어 장치로 시험한다.

| 백엔드 | 장치 | 확인한 능력 |
| --- | --- | --- |
| D3D12 | WARP | raytracing tier 1.1, SM 6.7 |
| Vulkan | lavapipe(Mesa 26.2) | `VK_KHR_acceleration_structure`, `VK_KHR_ray_query`, scratch 정렬 8 |

하드웨어에서의 시간과 드라이버 차이는 이 PC에서 확인할 수 없다. 문서와 보고에 "하드웨어 미확인"으로 적는다.

## 6.3 시험

- **단위(EngineTests, Graphics)**: 버퍼·view 규칙, 빌드 규칙(정렬, 겹침, 개수 어긋남, 갱신 조건), 접근 비트의 조합과 queue 규칙, `RayInstance` 배치(크기, 자리, bit).
- **단위(ShaderCore, ShaderCompiler, ToolTests)**: 새 모양의 부호화·해독, D3D12와 Vulkan 리플렉션, 기능 없는 형식의 오류, 생성 HLSL.
- **장치(Sandbox self-test)**: 삼각형 둘과 인스턴스 셋의 장면을 빌드하고, compute 셰이더가 광선 여덟을 쏘아 거리·인스턴스·삼각형·앞뒤 면·못 맞음을 정답과 비교한다. 마스크로 가린 인스턴스, 비불투명 후보, 정점을 옮긴 뒤의 갱신, 두 BLAS의 한 묶음 빌드도 본다. ray query가 없는 장치에서는 모든 호출이 `Unsupported`임을 본다.
- **장면(RT3)**: 알려진 배치의 상자들을 카메라 광선으로 추적해 래스터의 깊이·법선과 비교한다.
- **Radia(RT4)**: 장면 RG에서 거리장과 광선 추적의 간접광 평균이 허용치 안에 들고, 얇은 벽의 빛샘은 광선 추적이 더 적다.
