# 1. 근거와 결정

## 1.1 UE 5.8 방식

| 주제 | UE 5.8 | 근거(`Engine/Source/Runtime/`) |
| --- | --- | --- |
| 장면 | view마다 TLAS 하나. 층은 `Base`, `Decals`, `FarField` | `Renderer/Private/RayTracing/RayTracingScene.h`, `.cpp` |
| 좌표 | TLAS는 view의 pre-view translation만큼 옮긴 world 좌표 | `RayTracingScene.cpp` |
| 인스턴스 버퍼 | CPU가 인스턴스 서술자를 올리고, compute 셰이더가 GPU Scene의 변환과 BLAS 주소를 합쳐 API 배치(64 byte)로 채운다 | `RayTracingInstanceBufferUtil.cpp`, `RayTracingInstanceBufferUtil.usf` |
| 마스크 | 불투명, 반투명, 그림자(불투명·반투명·얇은), 머리카락 등으로 나눈 8 bit | `RayTracing/RayTracingInstanceMask.cpp` |
| 선별 | `r.RayTracing.Culling` 3(거리 또는 입체각), `.Radius` 30000, `.Angle` 1° | `RayTracing/RayTracingInstanceCulling.cpp` |
| BLAS | 정적 메시는 LOD마다 하나(fast trace, 압축 허용), skinned·WPO는 프레임마다 갱신(fast build, 갱신 허용) | `Engine/Private/StaticMesh.cpp`, `RayTracing/RayTracingDynamicGeometryUpdateManager.cpp` |
| 셰이더 | Lumen은 inline(`r.Lumen.HardwareRayTracing.Inline` 1)이 기본이고, 히트 삼각형의 정점·index를 bindless로 읽는다 | `Lumen/LumenHardwareRayTracingCommon.ush` |
| 자원 상태 | `ERHIAccess::BVHRead`·`BVHWrite`, 버퍼 용도 `BUF_AccelerationStructure` | `RHI/Public/RHIAccess.h`, `RHIDefinitions.h` |
| Lumen 빛 | 기본은 surface cache, hit lighting은 반사와 GI에서 선택 | `Lumen/LumenHardwareRayTracingCommon.cpp` |

## 1.2 결정

- **RYD1. 상주 조건.** 광선 추적을 쓰는 기능이 하나라도 켜진 view가 있을 때만 `RayScene`을 만들고 갱신한다. 없으면 BLAS도 만들지 않는다(UE `r.RayTracing.EnableOnDemand`에 해당하며 Rocks에서는 유일한 방식이다).
- **RYD2. 장치 조건.** `DeviceFeatures::rayQuery`가 참인 D3D12·Vulkan 장치만 쓴다. 나머지 장치는 지금의 거리장 추적을 그대로 쓰고, 요청이 낮아졌다는 경고를 한 번 남긴다(37.00절의 낮춤 규칙).
- **RYD3. inline 먼저.** 셰이더 안 ray query만 먼저 쓴다. raygen·hit 셰이더 파이프라인은 hit lighting과 path tracing(RT6 이후)에서 필요해질 때 더한다.
- **RYD4. 가속 구조는 버퍼다.** 저장소는 용도 `BufferUsage::AccelerationStructure`인 버퍼이고, 그 구간을 가리키는 view(`BufferViewKind::AccelerationStructure`)가 가속 구조 하나다. 새 handle 종류를 만들지 않는다.
- **RYD5. 빌드는 명령이다.** 크기를 장치에 묻고, 결과·scratch 버퍼를 부르는 쪽이 준비한 뒤, `CommandContext`에 빌드를 기록한다. 장치가 몰래 메모리를 잡지 않는다.
- **RYD6. TLAS 좌표.** view의 카메라 위치만큼 옮긴 world 좌표(cm)다. view마다 프레임마다 다시 만든다.
- **RYD7. 인스턴스 채우기는 GPU다.** compute 셰이더가 GPU Scene 행의 변환과 BLAS 주소로 64 byte 항목을 채운다. 이 배치는 D3D12와 Vulkan이 같다.
- **RYD8. 삼각형 테이블.** 히트 삼각형의 법선은 `RayTriangles` 버퍼(삼각형마다 8면체 부호화 법선 4 byte)에서 읽는다. Rocks에는 bindless가 없어 UE처럼 임의 메시의 정점·index 버퍼를 히트 뒤에 읽을 수 없다.
- **RYD9. 번호.** 인스턴스의 `InstanceID`(24 bit)는 GPU Scene 행 번호이고, `InstanceContributionToHitGroupIndex`(24 bit)는 그 메시의 첫 구획 번호다. 삼각형 테이블의 시작과 구획 정보는 지오메트리 테이블이 갖는다. 히트마다 읽는 인스턴스 버퍼를 따로 두지 않는다. 뒤에 hit 셰이더 테이블이 생겨도 같은 값이 그 테이블의 시작 자리가 된다.
- **RYD10. 마스크.** 1.4절의 8 bit다.
- **RYD11. 가려내기.** UE 기본값(거리 30000 cm 밖이면서 입체각 1° 미만이면 뺀다)과 같다. CPU에서 가리고, 인스턴스 여러 개를 가진 컴포넌트는 인스턴스마다 가린다.
- **RYD12. LOD.** 광선 추적은 렌더와 같은 LOD를 쓴다. 상주하지 않은 LOD면 상주한 다음 LOD를 쓴다. Polyte 메시는 fallback 메시를 쓴다.
- **RYD13. 압축.** 첫 구현은 압축(compaction)을 하지 않는다. RT8에서 더한다. 그때까지 정적 BLAS도 `PreferFastTrace`만 준다.
- **RYD14. Ignis.** Ignis IG-RT가 요구한 최소 API(8.3.1절)는 2장과 3장이 모두 담는다. Ignis GPU 백엔드는 이 API 위에 선다.

## 1.3 UE와 다른 점

| 이름 | 내용 | 이유 |
| --- | --- | --- |
| `RayTriangles` | 삼각형 법선 버퍼를 BLAS와 함께 만든다. UE는 bindless 정점·index | bindless 없음. 법선은 같은 값이다(면 법선) |
| 상주 | 기능이 꺼지면 BLAS를 모두 놓는다 | UE의 on demand 모드 하나만 둔다 |
| 층 | `Base` 하나로 시작한다. decal·far field 층은 쓰는 기능이 생길 때 더한다 | 쓰는 곳 없음 |

## 1.4 인스턴스 마스크

| bit | 이름 | 뜻 |
| --- | --- | --- |
| 0 | `RayMaskOpaque` | 불투명·마스크 머티리얼. GI와 반사가 본다 |
| 1 | `RayMaskTranslucent` | 반투명 머티리얼 |
| 2 | `RayMaskOpaqueShadow` | 그림자를 드리우는 불투명·마스크 |
| 3 | `RayMaskTranslucentShadow` | 그림자를 드리우는 반투명 |
| 4 | `RayMaskReflectionOnly` | GI에는 없고 반사에만 보이는 것 |
| 5–7 | 예약 | 머리카락, 얇은 그림자, 첫 사람 시점(UE 대응) |

- `NoDynamicIndirect` 인스턴스는 bit 0을 켜지 않고 bit 4만 켠다. 그림자를 드리우지 않는 인스턴스는 bit 2·3을 켜지 않는다.
- 구획의 머티리얼이 섞이면 해당 bit를 모두 켠다. 이때 모든 구획이 불투명이고 그림자 설정이 같을 때만 지오메트리를 opaque로 표시하고, 아니면 셰이더가 후보 삼각형마다 구획 정보로 가린다.
