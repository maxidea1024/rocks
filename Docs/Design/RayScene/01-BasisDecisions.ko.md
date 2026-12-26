# 1. 근거와 결정

## 1.1 UE 5.8 방식

| 주제 | UE 5.8 | 근거(`Engine/Source/Runtime/`) |
| --- | --- | --- |
| 장면 | view마다 TLAS 하나. 층은 `Base`, `Decals`, `FarField` | `Renderer/Private/RayTracing/RayTracingScene.h`, `.cpp` |
| 좌표 | TLAS는 view의 pre-view translation만큼 옮긴 world 좌표 | `RayTracingScene.cpp` |
| 인스턴스 버퍼 | CPU가 인스턴스 서술자를 올리고, compute 셰이더가 GPU Scene의 변환과 BLAS 주소를 합쳐 API 배치(64 byte)로 채운다 | `RayTracingInstanceBufferUtil.cpp`, `RayTracingInstanceBufferUtil.usf` |
| 마스크 | 불투명, 반투명, 그림자(불투명·반투명·얇은), 머리카락 등으로 나눈 8 bit | `RayTracing/RayTracingInstanceMask.cpp` |
| 선별 | `r.RayTracing.Culling` 3: 상자까지 `.Radius`(30000 cm)보다 멀거나, 구의 반지름 ÷ 중심 거리가 tan(`.Angle` 1°)보다 작거나, 최소 그리기 거리 안이면 뺀다 | `RayTracing/RayTracingInstanceCulling.cpp` |
| 앞면 | 정점이 반시계 방향이면 앞면이다(인스턴스 flag `FRONT_COUNTERCLOCKWISE`가 기본). 거울상 변환은 이 값을 바꾸지 않는다 | `Shaders/Private/RayTracing/RayTracingCommon.ush`, `RayTracingInstanceMask.cpp` |
| BLAS | 정적 메시는 LOD마다 하나(fast trace, 압축 허용), skinned·WPO는 프레임마다 갱신(fast build, 갱신 허용) | `Engine/Private/StaticMesh.cpp`, `RayTracing/RayTracingDynamicGeometryUpdateManager.cpp` |
| 움직이는 정점 | 정점 입력마다의 머티리얼 compute 셰이더가 정점 하나씩 WPO까지 평가해 local 위치를 버퍼에 쓴다. 상수는 첫 view의 것이다 | `Shaders/Private/RayTracing/RayTracingDynamicMesh.usf`, `RayTracingDynamicGeometryUpdateManager.cpp` |
| WPO | `r.RayTracing.Geometry.StaticMeshes.WPO` 1(평가), 카메라에서 12000 cm + 구 반지름보다 멀면 변위 없는 정적 BLAS | `Engine/Private/StaticMeshSceneProxy.cpp` |
| 마스크 | inline 추적은 opacity mask를 평가하지 않는다. any-hit 셰이더가 있는 파이프라인 추적만 평가한다 | `Lumen/LumenHardwareRayTracingCommon.ush` |
| 셰이더 | Lumen은 inline(`r.Lumen.HardwareRayTracing.Inline` 1)이 기본이고, 히트 삼각형의 정점·index를 bindless로 읽는다 | `Lumen/LumenHardwareRayTracingCommon.ush` |
| 자원 상태 | `ERHIAccess::BVHRead`·`BVHWrite`, 버퍼 용도 `BUF_AccelerationStructure` | `RHI/Public/RHIAccess.h`, `RHIDefinitions.h` |
| Lumen 빛 | 기본은 surface cache, hit lighting은 반사와 GI에서 선택 | `Lumen/LumenHardwareRayTracingCommon.cpp` |

## 1.2 결정

- **RYD1. 상주 조건.** 광선 추적을 쓰는 기능이 하나라도 켜진 view가 있을 때만 `RayScene`을 만들고 갱신한다. 없으면 BLAS도 만들지 않는다(UE `r.RayTracing.EnableOnDemand`에 해당하며 Rocks에서는 유일한 방식이다).
- **RYD2. 장치 조건.** `DeviceFeatures::rayQuery`가 참인 D3D12·Vulkan 장치만 쓴다. 나머지 장치는 지금의 거리장 추적을 그대로 쓰고, 요청이 낮아졌다는 경고를 한 번 남긴다(37.00절의 낮춤 규칙).
- **RYD3. inline 먼저.** 셰이더 안 ray query만 먼저 쓴다. raygen·hit 셰이더 파이프라인은 더하지 않는다(RYD44).
- **RYD4. 가속 구조는 버퍼다.** 저장소는 용도 `BufferUsage::AccelerationStructure`인 버퍼이고, 그 구간을 가리키는 view(`BufferViewKind::AccelerationStructure`)가 가속 구조 하나다. 새 handle 종류를 만들지 않는다.
- **RYD5. 빌드는 명령이다.** 크기를 장치에 묻고, 결과·scratch 버퍼를 부르는 쪽이 준비한 뒤, `CommandContext`에 빌드를 기록한다. 장치가 몰래 메모리를 잡지 않는다.
- **RYD6. TLAS 좌표.** view의 카메라 위치만큼 옮긴 world 좌표(cm)다. view마다 프레임마다 다시 만든다.
- **RYD7. 인스턴스 채우기는 GPU다.** compute 셰이더가 GPU Scene 행의 변환과 BLAS 주소로 64 byte 항목을 채운다. 이 배치는 D3D12와 Vulkan이 같다.
- **RYD8. 삼각형 테이블.** 히트 삼각형의 법선은 `RayTriangles` 버퍼(삼각형마다 8면체 부호화 법선 4 byte)에서 읽는다. Rocks에는 bindless가 없어 UE처럼 임의 메시의 정점·index 버퍼를 히트 뒤에 읽을 수 없다.
- **RYD9. 번호.** 인스턴스의 `InstanceID`(24 bit)는 GPU Scene 행 번호이고, `InstanceContributionToHitGroupIndex`(24 bit)는 그 인스턴스의 첫 구획 번호다(RYD16). 삼각형 테이블의 시작과 구획 정보는 지오메트리 테이블이 갖는다. 히트마다 읽는 인스턴스 버퍼를 따로 두지 않는다. 뒤에 hit 셰이더 테이블이 생겨도 같은 값이 그 테이블의 시작 자리가 된다.
- **RYD10. 마스크.** 1.4절의 8 bit다.
- **RYD11. 가려내기.** UE 기본값(방식 3)과 같다. 상자까지 30000 cm보다 멀거나 보이는 각이 1° 미만이면 뺀다. CPU에서 인스턴스마다 가린다.
- **RYD12. LOD.** 광선 추적은 렌더와 같은 LOD를 쓴다. 상주하지 않은 LOD면 상주한 다음 LOD를 쓴다. Polyte 메시는 fallback 메시를 쓴다.
- **RYD13. 압축.** 첫 구현은 압축(compaction)을 하지 않는다. RT8에서 더한다. 그때까지 정적 BLAS도 `PreferFastTrace`만 준다.
- **RYD14. Ignis.** Ignis IG-RT가 요구한 최소 API(8.3.1절)는 2장과 3장이 모두 담는다. Ignis GPU 백엔드는 이 API 위에 선다.
- **RYD15. BLAS의 열쇠.** 렌더 메시 하나가 BLAS 하나다. 렌더 메시는 이미 LOD 하나(또는 Polyte의 대체 메시)이므로 LOD를 열쇠에 넣지 않는다. 구획은 모두 opaque로 빌드하고, 셰이더가 가려야 하는 인스턴스는 인스턴스 flag `ForceNonOpaque`로 바꾼다. 같은 메시를 다른 머티리얼로 쓰는 인스턴스가 BLAS를 함께 쓴다.
- **RYD16. 구획 테이블은 인스턴스마다다.** 머티리얼이 인스턴스마다 다르므로 `RayGeometries`의 기록은 (인스턴스, 구획)마다 하나다. 삼각형이 없는 구획은 BLAS와 테이블에서 모두 뺀다.
- **RYD17. CPU와 GPU의 몫.** CPU 쪽(`RendererRayScenes`)이 인스턴스를 고르고 마스크와 구획 기록을 정하고 이번 프레임에 빌드할 메시를 고른다. GPU 쪽(`RaySceneGpu`)이 저장소, 빌드, TLAS를 맡고 빌드를 기록한 메시를 CPU 쪽에 알린다. 기록하지 못한 메시는 다음 프레임에 다시 고른다.
- **RYD18. 앞면.** 모든 인스턴스에 `FrontCounterClockwise`를 켠다(Rocks의 앞면은 UE처럼 반시계다). 거울상 변환이어도 뒤집지 않는다. 두 API 모두 앞뒤를 물체 공간의 정점 순서로 정하기 때문이다. 래스터는 화면에서 정하므로 뒤집는다.
- **RYD19. 구획 기록은 고를 때 맞춘다.** 고른 인스턴스의 기록이 지금의 메시, 삼각형 테이블 자리, 머티리얼(`RenderScene::MaterialStamp`)과 맞는지 보고 다르면 다시 쓴다. 바뀐 행 목록을 따로 추적하지 않는다.
- **RYD20. scratch.** 여러 BLAS를 한 명령으로 묶어 빌드하되 한 묶음의 scratch는 64 MB까지다. 묶음마다 같은 scratch 버퍼를 다시 쓴다. 하나로 64 MB를 넘는 메시는 혼자 묶는다.
- **RYD21. 기다리는 구획.** 머티리얼을 기다리거나 그리지 않는 구획은 래스터처럼 없는 것으로 본다(구획 flag `RayGeometryHidden`). 하늘 머티리얼 구획과 `SingleLayerWater` 구획도 뺀다(UE `r.RayTracing.ExcludeSky`, 물은 Radia 장면과 같은 규칙).
- **RYD22. 추적 셰이더는 타입을 나눈다.** Radia의 광선 추적 pass는 거리장 pass의 퍼뮤테이션이 아니라 다른 셰이더 타입이다. 기능 조건(`requiredFeatures`)이 타입마다이고, 묶는 자원도 다르기 때문이다. 같은 부분은 include로 나눈다(5.2절). 파라미터 구조체는 나누지 않는다. 가속 구조 멤버의 선언은 받지 못하는 형식에서 빠지고(3장), CS마다 자원 지도가 자기가 읽는 것만 고른다.
- **RYD23. 조명 view마다의 장면.** 카드의 그림자와 radiosity는 타일마다 고른 view의 TLAS에 쏜다. 광선 추적 장면이 없는 view의 타일은 거리장을 추적한다. 한 프레임에 두 방식이 섞여도 저장하는 값의 뜻은 같다.
- **RYD24. 움직이는 표면의 BLAS는 인스턴스마다다.** skinned 인스턴스와, 켜진 WPO가 있고 카메라에 가까운 정적 메시 인스턴스가 자기 BLAS를 갖는다. RYD15의 캐시가 칸을 함께 관리하지만 열쇠가 메시가 아니라 인스턴스의 행이다. 삼각형 테이블의 자리도 인스턴스마다다.
- **RYD25. 정점은 머티리얼 compute 셰이더가 쓴다.** 셰이더 타입 `RayVertexDeformCompute`는 머티리얼 셰이더이고 정점 입력 축을 갖는다. 래스터의 정점 셰이더와 같은 함수로 위치를 구하므로 광선이 보는 모양이 화면의 모양과 같다. 정점 입력을 API가 읽어 주지 않으므로 셰이더가 메시의 버퍼를 raw로 읽어 형식을 푼다. 인스턴스가 회전하거나 움직여도 BLAS를 다시 쓸 수 있게 결과는 local 위치다.
- **RYD26. 첫 빌드 뒤에는 갱신한다.** 첫 빌드는 `PreferFastBuild | AllowUpdate`이고 빌드 상한(4.1절)을 함께 쓴다. 그 뒤 프레임마다 제자리에서 갱신한다(refit). 갱신에는 상한이 없다(UE `MaxUpdatePrimitivesPerFrame` −1). 다시 빌드하지 않는다(UE `ForceBuild` 기본 0).
- **RYD27. 정점을 쓰지 못한 프레임에는 없다.** skin 자료나 셰이더, 텍스처가 준비되지 않아 이번 프레임의 정점을 쓰지 못한 인스턴스는 그 프레임의 TLAS에 넣지 않는다. 래스터도 그 물체를 그리지 않는다. 지난 프레임의 모양으로 대신하지 않는다.
- **RYD28. 마스크.** RT7a의 불투명도 테이블이 준비된 마스크 구획은 구멍을 지나간다. 준비되지 않았으면 구멍 없는 면이다(UE의 inline 추적과 같다).
- **RYD29. 지형의 BLAS는 (view, component)마다다.** 지형의 LOD는 view마다 다르고 이웃 component의 LOD와 섞이므로 모양이 view마다 다르다. UE도 view 상태마다 따로 둔다. UE는 subsection마다 BLAS 하나, Rocks는 component마다 하나다. 구획 기록도 view마다 따로다.
- **RYD30. 지형은 LOD 격자만 쓴다.** LOD n의 정점은 subsection마다 (정점 수 >> n)²개뿐이므로 그 정점만 계산해 빈틈없이 쓴다. 래스터의 공유 정점·index 버퍼는 LOD 0 격자의 번호를 쓰므로, 빈틈없는 번호의 index 버퍼를 (한 변의 정점 수, subsection 수)마다 하나씩 따로 둔다. 정점 버퍼는 없다. 셰이더가 번호에서 격자 좌표를 구한다.
- **RYD31. 지형은 모양이 바뀔 때만 다시 쓴다.** 모양을 정하는 값(지형 값과 높이의 번호, 자기 LOD, 이웃과의 경계 LOD, 평가하는 머티리얼)의 해시가 지난번과 같으면 정점도 BLAS도 그대로 쓴다. RYD27의 "이번 프레임에 쓴 것만"은 이 해시가 같은 칸에는 적용하지 않는다. WPO를 쓰는 머티리얼은 시간에 따라 움직이므로 LOD `render.ray_scene.terrain_wpo_lod`까지는 프레임마다 다시 쓴다.
- **RYD32. 장면의 갱신은 지형 프레임 자료 뒤다.** view의 LOD 블록은 view 목록을 만들 때 정해진다. 그래서 `RendererRayScenes::Update`를 `Renderer::ApplyFrame`의 끝(지형 프레임 자료 뒤)에서 부른다. 앞의 단계들은 이 장면을 읽지 않는다.
- **RYD33. 그림자 마스크.** 광선 추적 그림자는 화면 크기의 마스크에 담고 Deferred 직접광이 읽는다. 광원마다 층 하나다. UE는 광원마다 그리는 pass 앞에서 텍스처 하나를 다시 쓰지만, Rocks의 Deferred 직접광은 모든 광원을 한 pass에서 더하므로 광원 수만큼의 층이 필요하다.
- **RYD34. 광원 수의 상한.** 층 수만큼 메모리가 들므로 view마다 `render.ray_shadows.max_lights`개까지다. 넘은 광원은 그림자 맵으로 돌아가고 경고를 남긴다.
- **RYD35. 그림자 맵을 함께 만든다.** UE는 광선을 쓰는 광원의 그림자 맵을 만들지 않아 반투명과 볼륨 안개가 그 광원의 그림자를 잃는다. Rocks는 만들어 두어 그 소비자와, 장면이 준비되지 않은 프레임이 쓴다. 비용을 줄이려고 끄는 것은 RT8이다.
- **RYD36. 프로젝트 기본은 끔.** `render.ray_shadows.enabled`는 UE `r.RayTracing.Shadows`처럼 거짓이다. 광원의 값을 `Enabled`로 하면 그 광원만 켜진다.
- **RYD37. 길이가 있는 광원.** 축 위의 점을 고르게 고른 뒤 그 점의 구를 고른다. UE는 캡슐을 덮는 입체각에서 고르고 캡슐을 비켜 간 표본을 버린다. 버리는 표본이 없고, 표본의 수가 적을 때 가려짐이 어두운 쪽으로 치우치지 않는다. 밝기의 무게는 길이에 고르다.
- **RYD38. 하늘빛의 광선 추적 그림자는 넣지 않는다.** UE `r.RayTracing.SkyLight`에 해당하는 것은 Radia가 구하는 하늘 가림으로 갈음한다. 그래서 컴포넌트의 설정은 `SkyLightComponent`에 없다.
- **RYD39. 잡음 제거는 떼어 낼 수 있다.** 광선 추적 신호마다 추적과 잡음 제거를 다른 pass로 두고, view가 잡음 제거를 건너뛸 수 있게 한다(7.6절). 외부 잡음 제거 기능이 원신호와 맞은 거리를 받는다. 스위치와 연결은 그 기능의 단계(Renderer 50장)가 만든다.
- **RYD40. 그림자의 잡음 제거는 UE의 그림자 신호 처리를 따른다.** 단계와 상수는 7.5절이다. 광원 넷을 묶어 한 번에 처리하는 UE와 달리 광원마다 dispatch 하나를 쓴다. 층이 텍스처 배열이라 묶어도 읽는 양이 같고, 셰이더가 하나로 준다. 묶어서 빨라지는지는 RT8에서 잰다.
- **RYD41. 이력이 자기 표면을 갖는다.** UE는 지난 프레임의 깊이와 GBuffer를 남겨 읽는다. Rocks는 단계 1이 모은 표면 텍스처(8 byte)를 이력과 함께 남긴다. 공간 단계도 같은 텍스처를 읽으므로 GBuffer를 다시 풀지 않는다.
- **RYD42. 재구성의 무늬는 식으로 만든다.** UE는 2 × 2 픽셀마다 정해 둔 표를 쓴다. Rocks는 고리의 둘레를 고르게 나눈 식을 쓴다. 고리마다의 표본 수(2r)와 바깥부터 모으는 차례는 UE와 같다.
- **RYD43. 길이가 있는 광원의 흐림.** UE는 반지름만 본다. 반지름이 0이고 길이만 있는 광원은 잡음이 그대로 남는다. Rocks는 `max(반지름, 길이 ÷ 4)`를 쓴다. 좁은 축과 넓은 축의 사이 값이다.
- **RYD44. 머티리얼은 compute dispatch가 평가한다.** 광선 추적 파이프라인과 셰이더 테이블을 쓰지 않는다. bindless가 없어 히트 셰이더가 임의의 머티리얼과 메시를 읽을 수 없기 때문이다(8.1절).
- **RYD45. 불투명도 테이블은 삼각형 테이블의 버퍼에 있다.** 모든 추적 셰이더가 이미 묶는 버퍼이므로 자원 자리와 파라미터가 늘지 않는다. 할당자와 늘리기, 잃었을 때의 규칙도 함께 쓴다.
- **RYD46. 불투명도 테이블은 순환하며 다시 구한다.** 마스크가 무엇에 따라 바뀌는지(시간, 파라미터, 텍스처 mip) 가려 추적하지 않는다. 프레임마다 정한 양을 차례로 다시 구한다.
- **RYD47. 히트의 표면은 메시와 머티리얼의 묶음마다 구한다.** 정점 속성을 모은 버퍼를 두지 않고, 묶음의 dispatch가 메시의 버퍼를 직접 묶는다. 움직이는 표면의 법선까지 래스터와 같은 함수로 구하고 메모리가 늘지 않는다. dispatch 수는 늘지만 맞은 자리가 없는 묶음은 그룹이 0이다.
- **RYD48. 히트의 텍스처 mip은 ray cone으로 정한다.** UE의 기본은 mip 0이다. 먼 반사의 텍스처가 반짝이지 않고 캐시에도 낫다.
- **RYD49. 히트의 머티리얼 셰이더는 켠 프로젝트만 쿠킹한다.** 셰이더 수가 머티리얼마다 다섯씩 늘어난다. 기본 추적은 이것을 쓰지 않는다.
- **RYD50. 히트의 조명은 기능과 상관없는 CS 하나다.** 기능의 광선 CS를 기록과 마무리로 나누고, 그 사이의 표면과 조명은 화면 probe, 반사, world probe가 함께 쓴다. UE는 기능마다 raygen 셰이더가 추적부터 저장까지 한 번에 한다. 파이프라인이 없으므로(RYD44) 나눈다. 반사 CS의 텍스처 자리 열여섯에 광원의 atlas를 더 넣을 수 없는 까닭도 있다.
- **RYD51. 히트의 광원은 장면의 모든 광원이다.** view의 light grid는 화면에 보이는 광원만 담는다. view마다 목록을 따로 만들고, 광선마다 모두 돈다. 격자는 비용을 재는 RT8에서 정한다.
- **RYD52. 지형의 불투명도 테이블은 (view, component)마다다.** 메시처럼 함께 쓸 수 없다. 모양이 바뀐 테이블은 버리지 않고 옛 내용을 쓰면서 다시 구한다. LOD를 섞는 동안의 어긋남은 정점이 옮겨 간 만큼이라 작지만, 버리면 카메라가 움직이는 내내 구멍이 막힌다.
- **RYD53. 반사의 튕김은 pass의 되풀이다.** UE는 raygen 셰이더 안에서 돈다. 파이프라인이 없으므로(RYD44) 경로를 버퍼에 두고, 표면 구하기, 비추기, 다음 광선 쏘기를 횟수만큼 넣는다. 다음 광선은 비추는 CS가 고른다. 표면을 이미 읽었고 거친 반사를 얼마나 남길지도 같은 값으로 정하기 때문이다.
- **RYD54. 광선 추적 반사는 Radia 반사의 pass를 쓴다.** 추적과 잡음 지우기가 같고 다른 것은 히트의 간접광뿐이다. Radia가 없는 view에는 빈 장면을 묶어 셰이더를 늘리지 않는다. UE의 standalone Lumen 반사도 같은 pass다(9.2절).
- **RYD55. surface cache가 없는 히트는 가리지 않은 하늘빛을 받는다.** 간접광이 0이면 거울에 비친 그늘이 화면의 그늘보다 어둡다. 가림을 보려면 히트마다 광선이 더 필요하다. UE의 기본도 같다(9.2.3절).
- **RYD56. 광선 추적 GI는 ReSTIR GI다.** UE의 예전 RTGI(Brute Force, Final Gather)는 5.8에서 없어졌고 남은 픽셀 단위의 방식이 ReSTIR gather다. 광선이 픽셀의 1/4뿐이어도 이웃과 지난 프레임의 표본을 나눠 쓰므로 잡음이 적다(9.3절).
- **RYD57. 히트의 간접광은 광선으로 이어 구한다.** surface cache가 없는 방식이 가리지 않은 하늘빛을 쓰면 닫힌 방이 하늘빛으로 밝아진다. 확산 간접광에서는 그 오차가 화면 전체에 보인다. 마지막 광선은 하늘만 보므로 표면을 평가하지 않는다(9.3.2절).
- **RYD58. 결과는 Radia 확산 간접광의 텍스처다.** 조명, 물, 다층 표면, 짧은 거리 AO, 시간 누적이 이미 그 칸을 읽는다. 방식마다 다른 셰이더 갈래를 만들지 않는다(9.3.4절).
- **RYD59. 마지막 공간 pass의 가림 확인은 광선이다.** 화면 추적보다 비싸지만 화면 밖을 틀리지 않고, 이 방식을 쓰는 장치는 모두 광선을 쏠 수 있다(9.3.3절).
- **RYD60. 새 CS는 Radia probe의 파라미터 구조체를 함께 쓴다.** 화면의 표면, 재투영, 거친 반사의 공용 함수가 그 이름을 읽는다. 표본의 텍스처와 버퍼만 더한다.
- **RYD61. 반투명과 안개는 간접광 볼륨 없이 그린다.** 볼륨은 world probe와 surface cache에서 온다. 광선 추적 볼륨은 쓰는 곳이 생기면 따로 정한다(9.3.7절).
- **RYD62. 경로 추적은 기능과 같은 CS들로 나눈다.** 히트의 표면을 구하는 CS(8.3절)가 머티리얼마다 나뉘어 있으므로 한 셰이더 안에서 끝까지 튕기지 않는다. 튕김마다 추적, 표면, 비추기를 되풀이한다(10.3절).
- **RYD63. 광원은 장면에 면으로 넣지 않는다.** 광원에서 고른 표본과 튕긴 방향의 표본을 MIS로 합치고, 튕긴 방향에 놓인 광원은 목록을 훑어 식으로 찾는다. 광원을 TLAS에 넣으면 다른 기능의 광선이 그것을 지나쳐야 한다. UE도 같다(10.5절).
- **RYD64. 누적은 노출을 곱하지 않은 값이다.** 눈 적응이 누적을 끊지 않는다(10.7절).
- **RYD65. 누적을 끊는 것은 요청과 지문이다.** 요청만 보면 늦게 지은 BLAS와 늦게 온 머티리얼이 평균에 섞인 채 남는다. 지문은 실제로 묶은 것에서 구한다(10.7절).
- **RYD66. 하늘과 볼륨은 Raster의 pass가 그린다.** 경로 추적은 첫 히트의 깊이와 덮인 비율을 남기고, 하늘은 그 아래에, 안개와 구름은 그 위에 그린다. UE의 기본도 같다. 경로 안에서 적분하는 참조 방식은 PT5다(10.8절).
- **RYD67. 반투명 면은 확률로 지나간다.** 히트마다 다음 광선은 튕기거나 그대로 지나가는 것 중 하나다. 모든 겹을 한 번에 모으는 UE의 되풀이와 기댓값이 같고, 머티리얼마다 나뉜 pass에 맞는다. 지나간 것은 튕긴 횟수에 넣지 않는다(10.13.2절).
- **RYD68. 지나갈 수 있는 겹의 수에 상한이 있다.** 되풀이마다 dispatch가 들므로 끝없이 돌 수 없다. 기본 8이고 CVar로 바꾼다.
- **RYD69. 배경의 투과는 채널마다 다르다.** 색 유리 너머의 하늘이 물들도록 이력에 rgb로 쌓고 dual-source 블렌드로 합성한다(10.13.3절).
- **RYD70. 색 있는 그림자는 미리 구한 투과 테이블에서 읽는다.** inline 추적은 도중에 머티리얼을 평가할 수 없다. 마스크의 테이블과 할당자, 순환, 상한을 함께 쓴다(10.13.4절).
- **RYD71. 유리는 opacity의 확률로 보통 표면이거나 유리다.** 두 식을 한 히트에서 함께 평가하지 않는다. 확률과 몫이 약분되어 무게가 커지지 않는다(10.14.1절).
- **RYD72. 매질은 광선이 갖고 다닌다.** 표면마다 안쪽 물질을 찾지 않고, 굴절로 들어가면 더하고 나가면 뺀다. 겹친 유리와 물도 같은 식이다(10.14.4절).
- **RYD73. 카메라의 매질은 위로 쏜 광선 하나로 구한다.** 물 밑이나 유리 안의 카메라도 맞게 시작한다. 누적을 다시 시작할 때만 구한다(10.14.4절).
- **RYD74. 물은 경로 추적의 광선에만 보인다.** Radia와 반사, 그림자의 광선에는 물이 없다(RYD21). 그 기능들의 물은 물 pass가 구한다(10.14.6절).
- **RYD75. 데칼은 표면을 평가하기 전에 모은다.** 데칼을 광선마다 DBuffer와 같은 값으로 모으고, 표면을 구하는 셰이더가 머티리얼 바로 뒤에 섞는다. 데칼 응답과 `DBufferTexture` 노드가 Raster와 같게 동작하고 광선을 다시 쏘지 않는다(10.15.1절).
- **RYD76. 데칼마다 pass 하나를 차례대로 부른다.** 준비 pass가 상자 안에 든 자리가 없는 데칼의 간접 인자를 0으로 둔다. 겹친 데칼의 차례가 지켜지고 데칼의 수에 상한이 없다(10.15.3절).
- **RYD77. 데칼은 매끈한 경로에만 보인다.** 경로의 거칠기가 `decal_roughness_cutoff` 이상이면 보지 않는다(10.15.1절).
- **RYD78. 하늘은 4진 나무로 고른다.** 밝기의 합을 버퍼 하나에 담고, 색은 하늘 cube에서 읽는다. 평균보다 어두운 하늘은 튕긴 광선에 맡긴다(11.1절).
- **RYD79. 하늘빛의 무게는 광선을 떠나보낼 때 정한다.** 빗나간 자리에서는 앞 표면의 확률을 알 수 없다. 경로의 flag word에 담는다(11.1.2절).
- **RYD80. 빛의 몫은 처음 산란한 lobe의 종류로 가린다.** 경로가 그 종류를 갖고 다닌다(11.2절).
- **RYD81. 적응 표본은 표본 8개 뒤에 쉰다.** 처음에 빛을 놓친 자리가 검게 남지 않게 한다(11.4절).
- **RYD82. 엔진은 잡음 제거기를 싣지 않는다.** 플러그인이 넣는 자리(`PathTracingDenoiserRegistry`)와 안내 그림만 준다(11.5절).

## 1.3 UE와 다른 점

| 이름 | 내용 | 이유 |
| --- | --- | --- |
| `RayTriangles` | 삼각형 법선 버퍼를 BLAS와 함께 만든다. UE는 bindless 정점·index | bindless 없음. 법선은 같은 값이다(면 법선) |
| 상주 | 기능이 꺼지면 BLAS를 모두 놓는다 | UE의 on demand 모드 하나만 둔다 |
| 추적 안의 물 | `SingleLayerWater` 구획을 경로 추적이 아닌 광선에 보이지 않게 한다. UE는 넣는다 | 물 밑의 빛은 물 pass가 따로 구하고, surface cache에도 물이 없어 맞으면 검정이 된다 |
| 정점 구간 | 구획의 정점 구간이 메시 자료에 없다. 머티리얼이 다른 구획이 있으면 메시의 정점 전체를 머티리얼마다 따로 쓴다. UE는 구획마다 자기 정점 구간만 쓴다 | 결과는 같고, 여러 WPO 머티리얼을 쓰는 메시만 더 계산한다 |
| 지형의 갱신 | 모양이 바뀐 component만 다시 쓴다. UE는 LOD 0인 것을 WPO가 없어도 프레임마다 다시 쓰고(`LODsUpdateEveryFrame` 0), 이웃의 LOD가 바뀐 것은 보지 않는다 | 결과가 같거나 더 정확하고 비용이 적다 |
| 지형의 구멍 | 불투명도 테이블로 화면과 같은 모양을 뚫는다(8.2.5절). UE의 기본은 막힌 면이고 `r.RayTracing.Geometry.Landscape.VertexMask`를 켜면 정점 단위로 뚫는다 | 메시의 마스크와 같은 길이다 |
| 층 | `Base` 하나로 시작한다. decal·far field 층은 쓰는 기능이 생길 때 더한다 | 쓰는 곳 없음 |

## 1.4 인스턴스 마스크

| bit | 이름 | 뜻 |
| --- | --- | --- |
| 0 | `RayMaskOpaque` | 불투명·마스크 머티리얼. GI가 본다 |
| 1 | `RayMaskTranslucent` | 반투명 머티리얼 |
| 2 | `RayMaskOpaqueShadow` | 그림자를 드리우는 불투명·마스크 |
| 3 | `RayMaskTranslucentShadow` | 그림자를 드리우는 반투명 |
| 4 | `RayMaskOpaqueReflection` | 반사가 보는 불투명·마스크. 지금은 bit 0과 같고, 컴포넌트의 "반사에 보임" 설정이 생기면 갈린다 |
| 5 | `RayMaskCamera` | 경로 추적의 카메라 광선이 보는 불투명·마스크·반투명·물(10.2절) |
| 6 | `RayMaskPathIndirect` | 경로 추적의 튕긴 광선이 보는 불투명·마스크·반투명. `NoDynamicIndirect`인 인스턴스는 뺀다(10.2절) |
| 7 | 예약 | 머리카락, 얇은 그림자, 첫 사람 시점(UE 대응) |

- 숨지 않은 인스턴스는 bit 0·1·4를 `NoDynamicIndirect`와 무관하게 켠다(UE: 이 설정은 path tracing만 지킨다. 맞은 표면이 surface cache에 없으므로 빛을 더하지 않고 가리기만 한다). 숨은 인스턴스는 `IndirectWhileHidden`일 때만 켠다.
- bit 2·3은 인스턴스가 그림자를 드리우고, 구획의 머티리얼도 드리우고, 블렌드가 Additive가 아닐 때 켠다. 숨은 인스턴스도 같다(숨은 채 그림자를 드리우는 설정은 게임 쪽이 그림자 flag로 정해 보낸다).
- 결과가 0이면 그 인스턴스는 장면에 없다.
- 구획의 머티리얼이 섞이면 해당 bit를 모두 켠다. 모든 구획이 불투명이고 그림자 설정이 같고 뺀 구획이 없을 때만 opaque 그대로 두고, 아니면 `ForceNonOpaque`를 켜서 셰이더가 후보 삼각형마다 구획 정보로 가린다.
