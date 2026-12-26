# RayScene — 하드웨어 광선 추적 장면

상태: 설계(개정 1, 2026-12-26). 구현은 6장의 단계 순서대로 한다.

`RayScene`은 하드웨어 광선 추적(ray tracing)이 쓰는 장면 표현이다. 메시마다의 하위 가속 구조(BLAS)와 프레임마다의 상위 가속 구조(TLAS)를 소유하고, 이를 쓰는 기능(Radia의 추적, 반사, 그림자, 뒤의 `DynamicGiMethod::RayTraced`와 `RenderMode::PathTracing`)에 같은 장면을 준다. 계획 14.4절과 Renderer 12.3절이 가리키는 "별도 스펙"이 이 문서다.

| 장 | 내용 |
| --- | --- |
| [1. 근거와 결정](01-BasisDecisions.ko.md) | UE 5.8 방식, 결정 RYD1–RYD14, UE와 다른 점 |
| [2. Graphics API](02-GraphicsApi.ko.md) | 가속 구조 버퍼, 크기 질의, 빌드 명령, 접근 상태, D3D12·Vulkan 낮추기 |
| [3. 셰이더 바인딩](03-ShaderBinding.ko.md) | `RaytracingAccelerationStructure` 자원, 서술자, 리플렉션, 렌더 그래프 |
| [4. 장면](04-Scene.ko.md) | BLAS 수명, 삼각형 테이블, 인스턴스 선별·마스크, TLAS, 프레임 순서 |
| [5. Radia 추적](05-RadiaTracing.ko.md) | RD11: Radia의 거리장 추적을 광선 추적으로 바꾸는 기능별 규칙 |
| [6. 단계와 시험](06-StagesTests.ko.md) | RT1–RT8, 시험 장치(WARP, lavapipe), 완료 조건 |

## 개정

- 개정 1(2026-12-26): 첫 설계. Ignis 14.2절 IG-RT(최소 가속 구조 API)를 RT1이 대신 구현한다.
