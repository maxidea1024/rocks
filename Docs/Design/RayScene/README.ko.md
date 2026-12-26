# RayScene — 하드웨어 광선 추적 장면

상태: 설계(개정 3, 2026-12-26). 구현은 6장의 단계 순서대로 한다.

`RayScene`은 하드웨어 광선 추적(ray tracing)이 쓰는 장면 표현이다. 메시마다의 하위 가속 구조(BLAS)와 프레임마다의 상위 가속 구조(TLAS)를 소유하고, 이를 쓰는 기능(Radia의 추적, 반사, 그림자, 뒤의 `DynamicGiMethod::RayTraced`와 `RenderMode::PathTracing`)에 같은 장면을 준다. 계획 14.4절과 Renderer 12.3절이 가리키는 "별도 스펙"이 이 문서다.

| 장 | 내용 |
| --- | --- |
| [1. 근거와 결정](01-BasisDecisions.ko.md) | UE 5.8 방식, 결정 RYD1–RYD22, UE와 다른 점 |
| [2. Graphics API](02-GraphicsApi.ko.md) | 가속 구조 버퍼, 크기 질의, 빌드 명령, 접근 상태, D3D12·Vulkan 낮추기 |
| [3. 셰이더 바인딩](03-ShaderBinding.ko.md) | `RaytracingAccelerationStructure` 자원, 서술자, 리플렉션, 렌더 그래프 |
| [4. 장면](04-Scene.ko.md) | BLAS 수명, 삼각형 테이블, 인스턴스 선별·마스크, TLAS, 프레임 순서 |
| [5. Radia 추적](05-RadiaTracing.ko.md) | RD11: Radia의 거리장 추적을 광선 추적으로 바꾸는 기능별 규칙 |
| [6. 단계와 시험](06-StagesTests.ko.md) | RT1–RT8, 시험 장치(WARP, lavapipe), 완료 조건 |

## 개정

- 개정 3(2026-12-26): RT4 세부. 광선 추적 셰이더를 다른 타입으로 두고(RYD22), 광선을 장면의 구로 자르는 규칙, 자기 교차 거리(5 cm, 1 cm), 치우침 설정 셋, 맞은 표면의 움직임을 5장에 적는다. 고친 것: 마스크 머티리얼은 RT5 앞에는 불투명으로 본다. 얇은 벽의 빛샘 시험은 RT4b로 옮긴다.
- 개정 2(2026-12-26): RT3 세부. BLAS의 열쇠를 렌더 메시 하나로 줄이고(RYD15), 구획 테이블을 인스턴스마다 두며(RYD16), CPU와 GPU의 몫을 나눈다(RYD17). 고친 것: 가려내기는 거리 또는 입체각이다(RYD11), 거울상 인스턴스도 앞면 방향을 뒤집지 않는다(RYD18), 숨지 않은 인스턴스는 간접광 bit를 늘 켠다(1.4절), 빌드 pass가 TLAS view를 쓰기로 선언할 수 있다(3장).
- 개정 1(2026-12-26): 첫 설계. Ignis 14.2절 IG-RT(최소 가속 구조 API)를 RT1이 대신 구현한다.
