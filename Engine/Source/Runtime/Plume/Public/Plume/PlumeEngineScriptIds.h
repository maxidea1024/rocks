#pragma once

#include <Plume/PlumeEngineScriptEntry.h>

// 엔진 Plume 스크립트(기본 모듈·함수·동적 입력)의 고정 id 테이블이다
// (Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.13-BasicModules.ko.md "자리와 고정 id"). 원본은
// 저장소 `Engine/SourceArt/Plume/<UE 분류 경로>.rplumescript`, 패키지는 `/Engine/Plume/<같은 경로>`
// (`Engine/Content/Plume/...rasset`을 커밋)다. 패키지 형식 판이나 임포터 판이 오르면 같은 id로 다시
// 가져온다(`asset-import /Engine/Plume/<경로> <원본> --asset-id=<id>` — 엔진 자산 시험이 낡은
// 패키지를 잡는다). 필수 에셋 테이블(EngineContent.json5)에는 넣지 않는다(편집 데이터 — 쿠킹은
// 시스템 컴파일 결과만 싣는다). 원본 `version.id`는 바꾸지 않는다(바꾸면 그 버전을 가리키는 호출이
// ScriptNotFound).
//
// 사용 예(편집기 기본 스택이 모듈 호출 노드를 만든다):
//   properties.script = PlumeEngineScriptGravityForceId;
//   properties.scriptVersion = PlumeEngineScriptGravityForceVersionId;
namespace rocks {

// Gravity Force(Modules/Update/Forces/GravityForce): Transient.PhysicsForce에 Gravity ×
// Particles.Mass를 더한다.
inline constexpr AssetId PlumeEngineScriptGravityForceId{
    Guid{0x2a26f9cd49894bf1ull, 0xb547b66a46e5272aull}};
inline constexpr Guid PlumeEngineScriptGravityForceVersionId{0x0468830d387f426eull,
                                                             0xa316ec160e524088ull};

// Initialize Particle(Modules/Spawn/Initialization/V2/InitializeParticle — 06.12.17절 PU4f2d3):
// 생성 때 흔한 입자 속성(수명·색·질량·sprite·메시·위치·ribbon·재질 난수)을 정한다.
inline constexpr AssetId PlumeEngineScriptInitializeParticleId{
    Guid{0xb611854278384bd5ull, 0x8b5c3db3c427a292ull}};
inline constexpr Guid PlumeEngineScriptInitializeParticleVersionId{0x28ffdd4df0bc4e24ull,
                                                                   0xa9f1deb378a4c58cull};

// Shape Location(Modules/Spawn/Location/V2/ShapeLocation — 06.12.19절 PU4f2f): 입자 위치를
// 모양(구·상자/판·원기둥·원뿔·고리/원판·원환)의 점으로 정하고 크기·회전·오프셋을 적용한다.
inline constexpr AssetId PlumeEngineScriptShapeLocationId{
    Guid{0xc5f9b6322a6642d0ull, 0xae4e87aacfd69cabull}};
inline constexpr Guid PlumeEngineScriptShapeLocationVersionId{0x03d0284edb5640a2ull,
                                                              0x8f41483574e6f143ull};

// Add Velocity(Modules/Spawn/Velocity/AddVelocity — 06.12.16절 PU4f2c3): Particles.Velocity에
// 선형·한 점에서·원뿔 안 속도(선택 회전)를 더한다.
inline constexpr AssetId PlumeEngineScriptAddVelocityId{
    Guid{0xd4ba70ad6037423dull, 0xa696b73f35d5f3a8ull}};
inline constexpr Guid PlumeEngineScriptAddVelocityVersionId{0x548d0527518942caull,
                                                            0x87b7678c2f6f9ca7ull};

// 공간 라이브러리 함수(Functions/Localspace/·Functions/ — 06.12.15절 PU4f2b1)다.
// Direction And Length Safe: 방향과 길이(문턱보다 짧으면 대체 벡터와 그 길이).
inline constexpr AssetId PlumeEngineScriptDirectionAndLengthSafeId{
    Guid{0x5b3c1e158e304d50ull, 0x98c818f975b5dd57ull}};
inline constexpr Guid PlumeEngineScriptDirectionAndLengthSafeVersionId{0xfc250ee16d9f469aull,
                                                                       0xaee04d8ef4a55c1dull};

// Simulation Position: 시뮬레이션 공간 원점의 월드 위치(로컬 공간이면 0).
inline constexpr AssetId PlumeEngineScriptSimulationPositionId{
    Guid{0x4a5caf99e06c44bdull, 0x8a6c19f6ab0ebe43ull}};
inline constexpr Guid PlumeEngineScriptSimulationPositionVersionId{0x2878ab4bed3c4419ull,
                                                                   0xae31463625108042ull};

// Transform Base: 두 좌표 공간 사이 변환 행렬 고르기(같은 공간이면 원값 마커).
inline constexpr AssetId PlumeEngineScriptTransformBaseId{
    Guid{0xf62fee9b69db421cull, 0xb7030dfea3cd13a2ull}};
inline constexpr Guid PlumeEngineScriptTransformBaseVersionId{0x6647bc864e024282ull,
                                                              0x8b63d370c9c48a4bull};

// Transform Position: 위치를 원본 공간에서 대상 공간으로.
inline constexpr AssetId PlumeEngineScriptTransformPositionId{
    Guid{0xaa5819fc10e74f3bull, 0x8e29650ffa9503c1ull}};
inline constexpr Guid PlumeEngineScriptTransformPositionVersionId{0x75fbce94f628446dull,
                                                                  0xa480362181f92ef0ull};

// Transform Vector: 벡터(이동 없음)를 원본 공간에서 대상 공간으로.
inline constexpr AssetId PlumeEngineScriptTransformVectorId{
    Guid{0x89cbc8bca5194f44ull, 0xa1a50d8ac6db47c3ull}};
inline constexpr Guid PlumeEngineScriptTransformVectorVersionId{0x9fee388021d44065ull,
                                                                0x93f2b87f7a8c91c7ull};

// Add Velocity 라이브러리 함수(Functions/Math/·Functions/·Functions/V2/ — 06.12.16절 PU4f2c2)다.
// Calculate Random Point In Cone Sphere Intersection: 원뿔과 구가 겹친 곳의 무작위 점과 그
// 법선·접선.
inline constexpr AssetId PlumeEngineScriptCalculateRandomPointInConeSphereIntersectionId{
    Guid{0x84ad948f6bea4425ull, 0xb724d151e64b4bfdull}};
inline constexpr Guid PlumeEngineScriptCalculateRandomPointInConeSphereIntersectionVersionId{
    0x237b5eae49794badull, 0xae46ccd846f35db3ull};

// Saturate Float: 값을 0–1로 자르기.
inline constexpr AssetId PlumeEngineScriptSaturateFloatId{
    Guid{0x4a7d90e2773249caull, 0x9b0653b66f824624ull}};
inline constexpr Guid PlumeEngineScriptSaturateFloatVersionId{0x2151c1f086524073ull,
                                                              0xa36a20b5f625e837ull};

// Normalize Distance Range: 두 위치 거리를 범위의 0–1 비율·그 반대·방향·범위 안 여부로.
inline constexpr AssetId PlumeEngineScriptNormalizeDistanceRangeId{
    Guid{0x4c122f1b2e704ca5ull, 0x84a50686ec6f2476ull}};
inline constexpr Guid PlumeEngineScriptNormalizeDistanceRangeVersionId{0xf105a862909a4c24ull,
                                                                       0x9c0577947959b214ull};

// Distance Based Falloff: 두 위치 거리의 감쇠(뒤집기·배율)와 정규화 거리·방향·범위 안 여부.
inline constexpr AssetId PlumeEngineScriptDistanceBasedFalloffId{
    Guid{0xa925e984587a490cull, 0xa81c5666fa8a5d05ull}};
inline constexpr Guid PlumeEngineScriptDistanceBasedFalloffVersionId{0xb5a12845da0e4499ull,
                                                                     0xb8d1674937acce09ull};

// 색 라이브러리 함수(Functions/LinearColor/ — 06.12.17절 PU4f2d2)다.
// HSV To RGB: 색상·채도·명도(묶은 색 또는 따로 넷)를 선형 색으로.
inline constexpr AssetId PlumeEngineScriptHSVToRGBId{
    Guid{0x7f699a4dcfae453full, 0xa6e32a5a3f1ae437ull}};
inline constexpr Guid PlumeEngineScriptHSVToRGBVersionId{0xfa811e1bc6744f74ull,
                                                         0xa63c56671b62a72cull};

// Hue Shift Linear Color: 선형 색의 색상 돌리기(한 바퀴 비율)와 채도·명도 배율.
inline constexpr AssetId PlumeEngineScriptHueShiftLinearColorId{
    Guid{0xe1270e8521e34a7full, 0x922b788c1e1612f4ull}};
inline constexpr Guid PlumeEngineScriptHueShiftLinearColorVersionId{0xe3b0663eb4674261ull,
                                                                    0xb94e38e1600c1815ull};

// RGB To HSV: 선형 색을 색상(한 바퀴 비율)·채도·명도로(알파는 그대로).
inline constexpr AssetId PlumeEngineScriptRGBToHSVId{
    Guid{0x222061943b954eb8ull, 0xab4b31eb806a42c3ull}};
inline constexpr Guid PlumeEngineScriptRGBToHSVVersionId{0x8a54bcd572dc4b82ull,
                                                         0xb2ad87c456c938d0ull};

// 회전 라이브러리 함수(Functions/Rotation/ — 06.12.15절 PU4f2b2)다.
// Angle Unit Converter: 도·정규화 각(1 = 360도)·라디안 사이 각 바꾸기.
inline constexpr AssetId PlumeEngineScriptAngleUnitConverterId{
    Guid{0x88c6db2b4a9440f1ull, 0xb92f7d74196ccddfull}};
inline constexpr Guid PlumeEngineScriptAngleUnitConverterVersionId{0x5be5a06593fd4b82ull,
                                                                   0x8e74c3145142587aull};

// Axis Angle To Quaternion: 축(XYZ)과 각(W, 라디안)의 사원수.
inline constexpr AssetId PlumeEngineScriptAxisAngleToQuaternionId{
    Guid{0xd544a9c972d143abull, 0x9c47df52c2b8527eull}};
inline constexpr Guid PlumeEngineScriptAxisAngleToQuaternionVersionId{0x1b4649b90f8c4d02ull,
                                                                      0xb9401da4d5eae628ull};

// Find Quat Between: From 방향을 To 방향으로 돌리는 가장 짧은 회전.
inline constexpr AssetId PlumeEngineScriptFindQuatBetweenId{
    Guid{0xe5e5fc68c06446a5ull, 0x969a92c7622d88c3ull}};
inline constexpr Guid PlumeEngineScriptFindQuatBetweenVersionId{0x461fc80d0b9e4ccbull,
                                                                0x85dc616f5aea26d2ull};

// Invert Quaternion: 사원수의 반대 회전(켤레).
inline constexpr AssetId PlumeEngineScriptInvertQuaternionId{
    Guid{0x462f56600bac4863ull, 0x98f1bb17db3922ffull}};
inline constexpr Guid PlumeEngineScriptInvertQuaternionVersionId{0x7e955c6ad3434b73ull,
                                                                 0xa7f5cc44ae8eb4c4ull};

// Make Quaternion From 3 Basis Vectors: 세 기준 축 벡터가 X·Y·Z 축인 회전의 사원수.
inline constexpr AssetId PlumeEngineScriptMakeQuaternionFrom3BasisVectorsId{
    Guid{0xbf2b1c4a620f41a5ull, 0xbe81bf62fb32c916ull}};
inline constexpr Guid PlumeEngineScriptMakeQuaternionFrom3BasisVectorsVersionId{
    0x1c3bd3e67a7946b1ull, 0xb38712455403da91ull};

// Matrix To Quaternion: 회전 행렬의 방향 사원수(UE VM 판 식).
inline constexpr AssetId PlumeEngineScriptMatrixToQuaternionId{
    Guid{0xdefbc49faa204d61ull, 0x95530089cf914c71ull}};
inline constexpr Guid PlumeEngineScriptMatrixToQuaternionVersionId{0x2abbcdd90205457cull,
                                                                   0xa2f3d815b140699aull};

// Multiply Quaternion: 두 회전 합치기(B 먼저, 그다음 A).
inline constexpr AssetId PlumeEngineScriptMultiplyQuaternionId{
    Guid{0x18fa62c0f9c3451aull, 0xbb36aea490bcff81ull}};
inline constexpr Guid PlumeEngineScriptMultiplyQuaternionVersionId{0xa3968fa39d1049edull,
                                                                   0x9c54dbc511f528e8ull};

// Multiply Vector With Quaternion: 벡터를 사원수로 돌리기.
inline constexpr AssetId PlumeEngineScriptMultiplyVectorWithQuaternionId{
    Guid{0xd3f77936b4d348c1ull, 0x9d8371043d7a9593ull}};
inline constexpr Guid PlumeEngineScriptMultiplyVectorWithQuaternionVersionId{0x40805781557b4e2cull,
                                                                             0xa20e49e90897311dull};

// Transform Stack Rotation: 벡터·법선·접선·종법선을 회전 모드(공간·축과
// 각·Yaw/Pitch/Roll·사원수·행렬)로 돌리기.
inline constexpr AssetId PlumeEngineScriptTransformStack_RotationId{
    Guid{0xef038e5f5ecf42edull, 0xaf881c0fe137bd36ull}};
inline constexpr Guid PlumeEngineScriptTransformStack_RotationVersionId{0xbbf6080d68fd4e2dull,
                                                                        0xa91ba27cada7cd76ull};

// XYZ Rotation To Quaternion: X·Y·Z 축 회전(정규화 각)의 사원수.
inline constexpr AssetId PlumeEngineScriptXYZRotationToQuaternionId{
    Guid{0x4998161b563443d5ull, 0xa3caeb6043598aedull}};
inline constexpr Guid PlumeEngineScriptXYZRotationToQuaternionVersionId{0xad6fdb3588c0449dull,
                                                                        0x81ee47bf724b53fbull};

// 무작위 라이브러리 함수(Functions/V2/ — 06.12.15절 PU4f2a)다.
// Calculate Random Bool: 무작위 참·거짓(Integer 함수 [0, 1]을 bool로).
inline constexpr AssetId PlumeEngineScriptCalculateRandomBoolId{
    Guid{0x341dc1bead5c4e64ull, 0xa63579db574156b0ull}};
inline constexpr Guid PlumeEngineScriptCalculateRandomBoolVersionId{0x7af19bde68a0444full,
                                                                    0x987877b74d305b2dull};

// Calculate Random Range: 일반 수치 타입의 성분마다 [Min, Max) 무작위 값.
inline constexpr AssetId PlumeEngineScriptCalculateRandomRangeId{
    Guid{0x44b394d6d2c24373ull, 0x8d1a94349c9501c9ull}};
inline constexpr Guid PlumeEngineScriptCalculateRandomRangeVersionId{0x6eee0b1639f54cb4ull,
                                                                     0xbf72d29dc946e4efull};

// Calculate Random Range Float: [Min, Max) 무작위 float.
inline constexpr AssetId PlumeEngineScriptCalculateRandomRangeFloatId{
    Guid{0x9e0cfa7f888f4d6full, 0xb25301dd0650eaddull}};
inline constexpr Guid PlumeEngineScriptCalculateRandomRangeFloatVersionId{0x9e99f9a631cf4ed8ull,
                                                                          0x85a7678dc427f2cbull};

// Calculate Random Range Integer: [Min, Max](양 끝 포함) 무작위 int.
inline constexpr AssetId PlumeEngineScriptCalculateRandomRangeIntegerId{
    Guid{0x8d1425486e3447a2ull, 0xa623b1147f32040full}};
inline constexpr Guid PlumeEngineScriptCalculateRandomRangeIntegerVersionId{0xd5b14f40e6974f32ull,
                                                                            0x96d56e9fe2be1f34ull};

// Calculate Random Unit Vector: 길이 1인 무작위 3D·2D 방향.
inline constexpr AssetId PlumeEngineScriptCalculateRandomUnitVectorId{
    Guid{0xf3472b9b42974296ull, 0xb0521d9838e25917ull}};
inline constexpr Guid PlumeEngineScriptCalculateRandomUnitVectorVersionId{0x30844a2e5b3e4c03ull,
                                                                          0xb121907fef40b643ull};

// Shape Location 라이브러리 함수(Functions/·Functions/Rotation/·Functions/V2/ — 06.12.18절
// PU4f2e)다. UE 그래프를 노드 하나씩 옮겼다.
// Isolate Longest Vector Component: 크기가 가장 큰 성분만 남긴 벡터(동점이면 그대로).
inline constexpr AssetId PlumeEngineScriptIsolateLongestVectorComponentId{
    Guid{0xe2f84ac8f0c84f21ull, 0x8d8ee104f5a483f2ull}};
inline constexpr Guid PlumeEngineScriptIsolateLongestVectorComponentVersionId{
    0x9d6880e7176b4d58ull, 0xa2bc18f817310dc0ull};

// Normalized Execution Index: 실행 번호를 실행 수로 나눈 0–1 값(1 포함 여부 선택).
inline constexpr AssetId PlumeEngineScriptNormalizedExecutionIndexId{
    Guid{0x8118ad22ab5245eeull, 0x822dd7373eb584daull}};
inline constexpr Guid PlumeEngineScriptNormalizedExecutionIndexVersionId{0xc708e8133ade48a5ull,
                                                                         0x9bfba538c1e35bf6ull};

// Parametric Torus: 정규화 각 U·V의 토러스 점과 접선·종접선·법선.
inline constexpr AssetId PlumeEngineScriptParametricTorusId{
    Guid{0xf4f79a1fd7eb4292ull, 0x9f8ba96ccf7d5931ull}};
inline constexpr Guid PlumeEngineScriptParametricTorusVersionId{0xf85491c14fc7425eull,
                                                                0xae3bca9c8c643852ull};

// Parametric Torus Knot: (p, q) 토러스 매듭 위 점과 접선·종접선·법선.
inline constexpr AssetId PlumeEngineScriptParametricTorusKnotId{
    Guid{0xd2a95d8f6da64ad8ull, 0xb777ac399c6e9e5dull}};
inline constexpr Guid PlumeEngineScriptParametricTorusKnotVersionId{0xf250bed4ff4345d8ull,
                                                                    0x9c83862cf2a87bb3ull};

// Polar To Cartesian Coordinates: 극좌표(각·반지름·주기)의 XY와 미분.
inline constexpr AssetId PlumeEngineScriptPolarToCartesianCoordinatesId{
    Guid{0x346bafa796e2460cull, 0x8f1dedf93258b634ull}};
inline constexpr Guid PlumeEngineScriptPolarToCartesianCoordinatesVersionId{0x28713e9d73334c05ull,
                                                                            0xb3d3014df5ded1b1ull};

// Random Point In Box: 상자 부피 또는 두께 있는 겉면 위 무작위 점과 법선·접선.
inline constexpr AssetId PlumeEngineScriptRandomPointInBoxId{
    Guid{0x5d11de80186b4f46ull, 0xa60147857c8226c3ull}};
inline constexpr Guid PlumeEngineScriptRandomPointInBoxVersionId{0x098688befbc744afull,
                                                                 0x972d2d0aec5d7f7aull};

// Rotate Vector 2D: 2D 벡터를 정규화 각만큼 돌리기.
inline constexpr AssetId PlumeEngineScriptRotateVector2DId{
    Guid{0xdf71b9f10d9f443full, 0x92e8dd52ab703f55ull}};
inline constexpr Guid PlumeEngineScriptRotateVector2DVersionId{0xb2acb12701fa474bull,
                                                               0x8d68f8610a9e8aeaull};

// Spherical To Cartesian Coordinates: 구면 좌표(정규화 각 또는 라디안)의 3D 벡터.
inline constexpr AssetId PlumeEngineScriptSphericalToCartesianCoordinatesId{
    Guid{0x0e48e927209141acull, 0xae0f46887db9da8bull}};
inline constexpr Guid PlumeEngineScriptSphericalToCartesianCoordinatesVersionId{
    0x5b4cee97f8064101ull, 0x8daa51e30d0d0026ull};

// Remap Range: 값을 입력 범위에서 출력 범위로(선택 Clamp).
inline constexpr AssetId PlumeEngineScriptRemapRangeId{
    Guid{0xe68091b20ba9497bull, 0x98f6964a2a43c9e2ull}};
inline constexpr Guid PlumeEngineScriptRemapRangeVersionId{0x63776fef141d4fddull,
                                                           0x885b7e4b3a644873ull};

// Drag Velocity: 이송 속도 기준 끌림을 적용한 속도(질량 무시 선택).
inline constexpr AssetId PlumeEngineScriptDragVelocityId{
    Guid{0xc6d8a704e23b452full, 0x94b764939c1777baull}};
inline constexpr Guid PlumeEngineScriptDragVelocityVersionId{0xa9dbbf2538274111ull,
                                                             0xa25a24d194302cc5ull};

// Centimeter Meter Conversion: cm→m(× 0.01)와 m→cm(× 100).
inline constexpr AssetId PlumeEngineScriptCentimeterMeterConversionId{
    Guid{0xa2d7f905f7984837ull, 0x878cad65c3f8efc2ull}};
inline constexpr Guid PlumeEngineScriptCentimeterMeterConversionVersionId{0xf5bb64e924854e99ull,
                                                                          0xa4530574b88a090cull};

// Apply Rotation Vector: 회전 속도 벡터 × dt를 사원수로 바꿔 기존 방향에 곱한다.
inline constexpr AssetId PlumeEngineScriptApplyRotationVectorId{
    Guid{0x73393663f2c44b3dull, 0xab8418131e01219cull}};
inline constexpr Guid PlumeEngineScriptApplyRotationVectorVersionId{0xc350254759434560ull,
                                                                    0x83e6897de9d0736cull};

// Drag: 선형·회전 끌림을 Transient.PhysicsDrag·PhysicsRotationalDrag에 더한다(Solve가 적용).
inline constexpr AssetId PlumeEngineScriptDragId{
    Guid{0xf91273d333304a53ull, 0xb5581fe324e647b5ull}};
inline constexpr Guid PlumeEngineScriptDragVersionId{0x19e1146590ff41d0ull, 0xa153914253cad2b2ull};

// Particle State: 나이·정규화 나이 갱신과 수명 끝 죽임·반복.
inline constexpr AssetId PlumeEngineScriptParticleStateId{
    Guid{0x0ea155e348c04a97ull, 0xad65f7f9a6688911ull}};
inline constexpr Guid PlumeEngineScriptParticleStateVersionId{0xd1310a0134f549edull,
                                                              0xbf96f074d6cb9970ull};

// Solve Forces and Velocity: Transient 힘·끌림을 속도·위치에 적분하고, 켜지면 회전 해석기를 돈다.
inline constexpr AssetId PlumeEngineScriptSolveForcesAndVelocityId{
    Guid{0xa11fd3f39eb14cb8ull, 0x90b671edcc3430e1ull}};
inline constexpr Guid PlumeEngineScriptSolveForcesAndVelocityVersionId{0x501d0d4b744941c4ull,
                                                                       0xa12c74b732a4b32bull};

// Scale Color: 초기 색에 배율을 곱하고 배율을 Transient.ParticleColorScaleFactor에 누적한다.
inline constexpr AssetId PlumeEngineScriptScaleColorId{
    Guid{0x40ccb24d5002498eull, 0x83034bb2050d8476ull}};
inline constexpr Guid PlumeEngineScriptScaleColorVersionId{0x5b3de01fedc54964ull,
                                                           0x823e903ae404ecc5ull};

// Scale Sprite Size: 초기 sprite 크기에 배율을 곱하고 배율을 Transient.SpriteSizeScaleFactor에
// 누적한다.
inline constexpr AssetId PlumeEngineScriptScaleSpriteSizeId{
    Guid{0x64a3f05593ef4965ull, 0x8159e00fcf1ba959ull}};
inline constexpr Guid PlumeEngineScriptScaleSpriteSizeVersionId{0x544260db6bd344f3ull,
                                                                0x9e5354283abd1ef9ull};

// Sprite Rotation Rate: sprite 회전(도)에 초당 회전 × 시간 간격을 더한다.
inline constexpr AssetId PlumeEngineScriptSpriteRotationRateId{
    Guid{0xcb4121ea3db34319ull, 0xbc0c784a8bb5b17eull}};
inline constexpr Guid PlumeEngineScriptSpriteRotationRateVersionId{0x3a7ca769c2f74284ull,
                                                                   0x99cd413d4857e613ull};

// Set Bool By Timer: timer 속성을 Delta Time만큼 줄이고, 끝났을 때 Trigger면 다시 채운다.
inline constexpr AssetId PlumeEngineScriptSetBoolByTimerId{
    Guid{0xef5b5df0e406437full, 0xacfb21b0737ba2e2ull}};
inline constexpr Guid PlumeEngineScriptSetBoolByTimerVersionId{0x9b81d915a5d4433aull,
                                                               0x89f7c96e8c04c9d3ull};

// SubUV Animation: flipbook 프레임 색인(Particles.SubImageIndex)을 모드(Linear·Curve·Random·
// Infinite Loop·Direct Index)로 정한다.
inline constexpr AssetId PlumeEngineScriptSubUVAnimationId{
    Guid{0x1489544ff7bd4536ull, 0xbf5dacf208a8116dull}};
inline constexpr Guid PlumeEngineScriptSubUVAnimationVersionId{0xf9961d6410534c3full,
                                                               0xa1ce319b5cf2528aull};

// 생성 모듈과 무작위 정보 함수(Functions/·Modules/Emitter/ — 06.12.23절 PU4f5b)다.
// Get Random Info: 결정성·seed 설정으로 다른 무작위 함수가 쓸 RandInfo를 만든다.
inline constexpr AssetId PlumeEngineScriptGetRandomInfoId{
    Guid{0xc489158906ef468eull, 0x89acd8486be2a531ull}};
inline constexpr Guid PlumeEngineScriptGetRandomInfoVersionId{0xb4b9ec9c5e0f44bfull,
                                                              0xaf8f482b99121240ull};

// Random Range Float: RandInfo로 [Min, Max) 무작위 float(숨김 — 생성 모듈 확률용).
inline constexpr AssetId PlumeEngineScriptRandomRangeFloatId{
    Guid{0x90c37c09201d48eeull, 0x9ed238caf080c553ull}};
inline constexpr Guid PlumeEngineScriptRandomRangeFloatVersionId{0xf09405dd82684d4full,
                                                                 0x919918667f663ef9ull};

// Spawn Burst Instantaneous: 정한 시각에 입자 묶음을 한 번에 낳는다(SpawnInfo 출력).
inline constexpr AssetId PlumeEngineScriptSpawnBurst_InstantaneousId{
    Guid{0x01b13177d130471dull, 0x8f09dfd5182e074bull}};
inline constexpr Guid PlumeEngineScriptSpawnBurst_InstantaneousVersionId{0xd2bb0f506e584786ull,
                                                                         0xacbae286b6d1a31full};

// Spawn Rate: 초당 비율로 입자를 이어서 낳는다(SpawnInfo 출력).
inline constexpr AssetId PlumeEngineScriptSpawnRateId{
    Guid{0xfeb16e0a798245c7ull, 0x8f35056fb7bf3478ull}};
inline constexpr Guid PlumeEngineScriptSpawnRateVersionId{0x118640eb38cd4367ull,
                                                          0xb2aaa7f794420d5dull};

// 이미터 수명 주기 모듈과 상태 함수(Functions/Emitter/·Modules/Emitter/ — 06.12.24절 PU4f5c)다.
// Emitter Change State: 출처 우선순위와 끝난 상태를 지켜 이미터 실행 상태를 바꾼다.
inline constexpr AssetId PlumeEngineScriptEmitterChangeStateId{
    Guid{0x0cb198e3840f4b87ull, 0xaac7da07014c85a9ull}};
inline constexpr Guid PlumeEngineScriptEmitterChangeStateVersionId{0x38565cc4a4cf4c0dull,
                                                                   0xa413a3aba4e18c2aull};

// Emitter State: 이미터 나이·반복·규모 판정·실행 상태를 관리한다.
inline constexpr AssetId PlumeEngineScriptEmitterStateId{
    Guid{0x405ce537458e47b7ull, 0x8ffa9cd1ac224165ull}};
inline constexpr Guid PlumeEngineScriptEmitterStateVersionId{0xf9d6c2ea40a34dc7ull,
                                                             0x87acfbfdd94ff960ull};

// 시스템 수명 주기 모듈과 상태 함수(Functions/System/·Modules/System/ — 06.12.25절 PU4f5d)다.
// System Change State: 출처 우선순위를 지켜 시스템 실행 상태를 바꾼다.
inline constexpr AssetId PlumeEngineScriptSystemChangeStateId{
    Guid{0xd274e9d84b824ae4ull, 0xba5b6b508ab11d4eull}};
inline constexpr Guid PlumeEngineScriptSystemChangeStateVersionId{0x1884c05a0af2483bull,
                                                                  0x90ac257edfecb6ccull};

// System State: 시스템 나이·반복·실행 상태를 관리한다.
inline constexpr AssetId PlumeEngineScriptSystemStateId{
    Guid{0xfed505e89192486dull, 0x9533851e283701bdull}};
inline constexpr Guid PlumeEngineScriptSystemStateVersionId{0x6db7a024e737421eull,
                                                            0x96e4224ac3f51cb3ull};

// 입자 값 내보내기 모듈(Modules/ExportParticleData/ — Docs/Design/Plume/09-DataPorts/
// 09.15-Pu8f4ExportPort.ko.md 9.15.7절 PU8f4)이다.
// Export Particle Data To Blueprint: 조건(지연 timer 포함)이 참인 입자의 위치·크기·속도를 Export
// 포트로 handler에 보낸다.
inline constexpr AssetId PlumeEngineScriptExportParticleDataToBlueprintId{
    Guid{0xfca6cf9923424b59ull, 0x93247c7d061f1b42ull}};
inline constexpr Guid PlumeEngineScriptExportParticleDataToBlueprintVersionId{
    0x58c254609ee248d3ull, 0x9abca6f320d51598ull};

// NearlyEqual(Functions/Math/NearlyEqual — 09.21.14절 PU8g4f): 두 수 입력이 허용 오차 안에서 같은지
// 본다.
inline constexpr AssetId PlumeEngineScriptNearlyEqualId{
    Guid{0xf9dadde4eec8499cull, 0x8106ed3cb5a7be67ull}};
inline constexpr Guid PlumeEngineScriptNearlyEqualVersionId{0xf466fb63e2a540faull,
                                                            0x8489a354a6dde0aaull};

// PointPlaneDistance(Functions/Helpers/PointPlaneDistance — 09.21.14절 PU8g4f): 점과
// 평면(점·법선)의 부호 있는 거리를 낸다.
inline constexpr AssetId PlumeEngineScriptPointPlaneDistanceId{
    Guid{0xe0e1c52b4cfc490eull, 0x858855876d70db70ull}};
inline constexpr Guid PlumeEngineScriptPointPlaneDistanceVersionId{0x4abd98edf5074976ull,
                                                                   0xa356ba01f68a88a8ull};

// CalculateLinePlaneIntersection(Functions/Math/CalculateLinePlaneIntersection — 09.21.14절
// PU8g4f): 선(원점·방향)과 평면의 교점 거리를 낸다(평행이면 유효 bool이 거짓).
inline constexpr AssetId PlumeEngineScriptCalculateLinePlaneIntersectionId{
    Guid{0x533a792250454454ull, 0x921d67eaadcef4a2ull}};
inline constexpr Guid PlumeEngineScriptCalculateLinePlaneIntersectionVersionId{
    0x77845f02fb0d4d5full, 0x85121c0fa0e19bafull};

// TranslateBarycentricEdgeCoordinates(Functions/Math/BarycentricCoordinates/TranslateBarycentricEdgeCoordinates
// — 09.21.14절 PU8g4f): 삼각형 변 위 무게중심 좌표를 이웃 삼각형의 좌표로 옮긴다.
inline constexpr AssetId PlumeEngineScriptTranslateBarycentricEdgeCoordinatesId{
    Guid{0x0d91eeaf9d1b418full, 0x8b8096e4587b822aull}};
inline constexpr Guid PlumeEngineScriptTranslateBarycentricEdgeCoordinatesVersionId{
    0x38e650494c1c4ac8ull, 0xaad873e5cc354e9dull};

// ValidateBarycentricCoordinates(Functions/Math/BarycentricCoordinates/ValidateBarycentricCoordinates
// — 09.21.14절 PU8g4f): 무게중심 좌표를 유효 범위로 맞추고 꼭짓점에서 조금 띄울 수 있다.
inline constexpr AssetId PlumeEngineScriptValidateBarycentricCoordinatesId{
    Guid{0x937e87fb05e44befull, 0x9b9a6336eb6d0ad1ull}};
inline constexpr Guid PlumeEngineScriptValidateBarycentricCoordinatesVersionId{
    0x523196d135ad48beull, 0x8f907f71ba7156e3ull};

// SimulationStageIterationInfo(Functions/SimulationStageIterationInfo — 09.21.14절 PU8g4f): 지금
// 시뮬레이션 단계 반복 정보를 낸다.
inline constexpr AssetId PlumeEngineScriptSimulationStageIterationInfoId{
    Guid{0xcff6634fb0a2464eull, 0x8e6b439edec2919dull}};
inline constexpr Guid PlumeEngineScriptSimulationStageIterationInfoVersionId{0xc4bb489615a84908ull,
                                                                             0xbc05d04c08a8d411ull};

// QuaternionToRotationMatrix(Functions/Rotation/QuaternionToRotationMatrix — 09.21.14절 PU8g4f):
// 사원수를 회전 행렬로 바꾼다.
inline constexpr AssetId PlumeEngineScriptQuaternionToRotationMatrixId{
    Guid{0xc6347cf39d274938ull, 0xa5ba3cce4e30435dull}};
inline constexpr Guid PlumeEngineScriptQuaternionToRotationMatrixVersionId{0x58d63df888104d64ull,
                                                                           0x9f8f5765fed1f2cdull};

// TransformQuaternion(Functions/Localspace/TransformQuaternion — 09.21.14절 PU8g4f): 사원수를 원본
// 좌표 공간에서 대상 좌표 공간으로 옮긴다.
inline constexpr AssetId PlumeEngineScriptTransformQuaternionId{
    Guid{0x88563b295646444eull, 0x8a7a41770c1ee7c3ull}};
inline constexpr Guid PlumeEngineScriptTransformQuaternionVersionId{0xa4cace0b678d4754ull,
                                                                    0xbb4c1b668b060b5cull};

// CalculateTriangleArea(Functions/CalculateTriangleArea — 09.21.14절 PU8g4f): Heron 식으로 삼각형
// 넓이를 낸다.
inline constexpr AssetId PlumeEngineScriptCalculateTriangleAreaId{
    Guid{0x44c110f20e1f4fe4ull, 0x8eb66a6c27d8fe6cull}};
inline constexpr Guid PlumeEngineScriptCalculateTriangleAreaVersionId{0xc30ad740edce4f1dull,
                                                                      0x9ad38f451890257dull};

// RandomRangeInteger(Functions/RandomRangeInteger — 09.21.14절 PU8g4f): 정수·bool·enum 구간 균등
// 난수를 낸다(Min·Max 포함).
inline constexpr AssetId PlumeEngineScriptRandomRangeIntegerId{
    Guid{0xf4c468fe012b4f07ull, 0xa20790d6e35b0802ull}};
inline constexpr Guid PlumeEngineScriptRandomRangeIntegerVersionId{0xf106ed3b5afb4597ull,
                                                                   0x9f0af391afbc6918ull};

// FindPlaneNormal(Functions/V2/FindPlaneNormal — 09.21.14절 PU8g4f): 평면 위 세 점으로 법선을
// 낸다(판 2 — UE 메시 삼각형 감김 차례).
inline constexpr AssetId PlumeEngineScriptFindPlaneNormalId{
    Guid{0x4269d3d30ece41ebull, 0xa0d90d04c7ffe8ebull}};
inline constexpr Guid PlumeEngineScriptFindPlaneNormalVersionId{0x487e07f1b2c64c42ull,
                                                                0x8d4828de4924e14aull};

// FindBarycentricCoordinate(Functions/Math/BarycentricCoordinates/FindBarycentricCoordinate —
// 09.21.14절 PU8g4f): 삼각형 꼭짓점으로 점의 무게중심 좌표를 낸다.
inline constexpr AssetId PlumeEngineScriptFindBarycentricCoordinateId{
    Guid{0xa488a0fa60de42cbull, 0xbbac2f25bd49c27cull}};
inline constexpr Guid PlumeEngineScriptFindBarycentricCoordinateVersionId{0x9a5723763c864102ull,
                                                                          0xbd2f080c7149a120ull};

// ProjectPositionOnPlane(Functions/Helpers/ProjectPositionOnPlane — 09.21.14절 PU8g4f): 위치를 평면
// 위로 투영한다.
inline constexpr AssetId PlumeEngineScriptProjectPositionOnPlaneId{
    Guid{0x153a518af1234e2eull, 0xad7efc0e47204c4aull}};
inline constexpr Guid PlumeEngineScriptProjectPositionOnPlaneVersionId{0xa92bbe98eddd4144ull,
                                                                       0x99c3872381a51206ull};

// DeriveTriangleInformation(Functions/Math/DeriveTriangleInformation — 09.21.14절 PU8g4f):
// SkeletalMesh 삼각형의 면 법선·변 법선·중심·꼭짓점 위치를 낸다.
inline constexpr AssetId PlumeEngineScriptDeriveTriangleInformationId{
    Guid{0x0ceb34890d7447c8ull, 0xbc8b5fc2b75d97b1ull}};
inline constexpr Guid PlumeEngineScriptDeriveTriangleInformationVersionId{0x9b559e221a0045d1ull,
                                                                          0xa65e128291645b2eull};

// FindSkeletalMeshTriangleNormal(Functions/SkeletalMesh/FindSkeletalMeshTriangleNormal — 09.21.14절
// PU8g4f): SkeletalMesh 삼각형 꼭짓점 위치로 면 법선을 낸다.
inline constexpr AssetId PlumeEngineScriptFindSkeletalMeshTriangleNormalId{
    Guid{0x6ced64bafeab4000ull, 0xae7cf52b05ba2980ull}};
inline constexpr Guid PlumeEngineScriptFindSkeletalMeshTriangleNormalVersionId{
    0xce762945b1524a70ull, 0x8f0f1fabccb5bb8dull};

// SampleStaticMesh(Modules/Spawn/MeshInterface/SampleStaticMesh — 09.21.14절 PU8g4f): StaticMesh를
// 표본하고 표본 값을 입자 속성에 쓴다.
inline constexpr AssetId PlumeEngineScriptSampleStaticMeshId{
    Guid{0xff2a4b668e124237ull, 0xb977858927f9728aull}};
inline constexpr Guid PlumeEngineScriptSampleStaticMeshVersionId{0x2d306c5ccd3c4611ull,
                                                                 0xa6121da49f23f658ull};

// SampleStaticMesh_PositionOnly(Modules/Spawn/MeshInterface/SampleStaticMesh_PositionOnly —
// 09.21.14절 PU8g4f): StaticMesh 위치만 표본한다(폐기 — Sample Static Mesh 추천).
inline constexpr AssetId PlumeEngineScriptSampleStaticMesh_PositionOnlyId{
    Guid{0x0957341b4ee24765ull, 0xaac82e71b9abc04bull}};
inline constexpr Guid PlumeEngineScriptSampleStaticMesh_PositionOnlyVersionId{
    0xe9236344ad7344b3ull, 0x893fcd6a5c359b58ull};

// RandomTriCoordinate_StaticMesh(DynamicInputs/DataInterface/RandomTriCoordinate_StaticMesh —
// 09.21.14절 PU8g4f): StaticMesh의 임의 삼각형 좌표를 만든다(동적 입력).
inline constexpr AssetId PlumeEngineScriptRandomTriCoordinate_StaticMeshId{
    Guid{0x3cc2791f6bbf41e8ull, 0xb139a28f00244e6bull}};
inline constexpr Guid PlumeEngineScriptRandomTriCoordinate_StaticMeshVersionId{
    0x037d6d45982443d2ull, 0x85c7424ae03fd32eull};

// StaticMeshLocation(Modules/Spawn/Location/StaticMeshLocation — 09.21.14절 PU8g4f): StaticMesh
// 표면·정점·소켓에서 입자를 만든다.
inline constexpr AssetId PlumeEngineScriptStaticMeshLocationId{
    Guid{0xafeb99c05e094792ull, 0x8339d0fbae69b8a9ull}};
inline constexpr Guid PlumeEngineScriptStaticMeshLocationVersionId{0xac858d9043b745d5ull,
                                                                   0xa480bd2875f677a0ull};

// StaticMeshVelocity(Modules/Spawn/Velocity/StaticMeshVelocity — 09.21.14절 PU8g4f): StaticMesh
// 법선과 메시 속도로 속도를 더한다.
inline constexpr AssetId PlumeEngineScriptStaticMeshVelocityId{
    Guid{0x4d6d59f95d044112ull, 0x86aacecbafff5a66ull}};
inline constexpr Guid PlumeEngineScriptStaticMeshVelocityVersionId{0xb9f2b51668ae4784ull,
                                                                   0xaac7ae594498087full};

// RandomTriCoordinate_SkeletalMesh(DynamicInputs/DataInterface/RandomTriCoordinate_SkeletalMesh —
// 09.21.14절 PU8g4f): SkeletalMesh의 임의 삼각형 좌표를 만든다(동적 입력).
inline constexpr AssetId PlumeEngineScriptRandomTriCoordinate_SkeletalMeshId{
    Guid{0x19e60669f5e44089ull, 0x974154b54924ce3aull}};
inline constexpr Guid PlumeEngineScriptRandomTriCoordinate_SkeletalMeshVersionId{
    0xb5d4dc172493489full, 0xb3f3c923bcffec29ull};

// GetVertexCount(DynamicInputs/Meshes/GetVertexCount — 09.21.14절 PU8g4f): SkeletalMesh 정점 수를
// 낸다(동적 입력).
inline constexpr AssetId PlumeEngineScriptGetVertexCountId{
    Guid{0x41480b83db744ca1ull, 0x94107fb59c9f6f39ull}};
inline constexpr Guid PlumeEngineScriptGetVertexCountVersionId{0x95e26c5a44e04515ull,
                                                               0xafcb5605bb31276full};

// RandomSpecificBone(DynamicInputs/Meshes/RandomSpecificBone — 09.21.14절 PU8g4f): 지정 뼈 목록에서
// 임의 뼈를 고른다(동적 입력).
inline constexpr AssetId PlumeEngineScriptRandomSpecificBoneId{
    Guid{0xbb4ff82fe4644744ull, 0xbe36b18d81590b7bull}};
inline constexpr Guid PlumeEngineScriptRandomSpecificBoneVersionId{0x70dce64b3c0148bfull,
                                                                   0xb1ee476172295879ull};

// RandomSpecificSocket(DynamicInputs/Meshes/RandomSpecificSocket — 09.21.14절 PU8g4f): 지정 소켓
// 목록에서 임의 소켓의 뼈를 고른다(동적 입력).
inline constexpr AssetId PlumeEngineScriptRandomSpecificSocketId{
    Guid{0x3e8f4f330c6948dfull, 0x92b229cca8d34250ull}};
inline constexpr Guid PlumeEngineScriptRandomSpecificSocketVersionId{0xbba5f2f4fb04403dull,
                                                                     0xa701b66b90c00f87ull};

// SpecificBone(DynamicInputs/Meshes/SpecificBone — 09.21.14절 PU8g4f): 지정 뼈 목록 번호의 실제 뼈
// 번호를 낸다(동적 입력).
inline constexpr AssetId PlumeEngineScriptSpecificBoneId{
    Guid{0x351467521c1c4540ull, 0xb61beae0d6d23e0cull}};
inline constexpr Guid PlumeEngineScriptSpecificBoneVersionId{0x90c3dbf097104dffull,
                                                             0xa8227fdabe18fe7aull};

// SpecificSocket(DynamicInputs/Meshes/SpecificSocket — 09.21.14절 PU8g4f): 지정 소켓 목록 번호의
// 실제 뼈 번호를 낸다(동적 입력).
inline constexpr AssetId PlumeEngineScriptSpecificSocketId{
    Guid{0x3f1c51609280411cull, 0x81006ff50ace16cfull}};
inline constexpr Guid PlumeEngineScriptSpecificSocketVersionId{0xd51f0d8585cf48a3ull,
                                                               0x8427bad2f757490bull};

// InitializeTraverseSkeletalMesh(Modules/Mesh/InitializeTraverseSkeletalMesh — 09.21.14절 PU8g4f):
// SkeletalMesh 표면 따라가기 변수를 준비한다(입자 생성 끝).
inline constexpr AssetId PlumeEngineScriptInitializeTraverseSkeletalMeshId{
    Guid{0x161cbfddc2a24d98ull, 0xba9d7de5f2d1ed46ull}};
inline constexpr Guid PlumeEngineScriptInitializeTraverseSkeletalMeshVersionId{
    0x28ada6902561496dull, 0x9a55cbe7a8cea6e7ull};

// PrepareTraverseSkeletalMesh(Modules/Mesh/PrepareTraverseSkeletalMesh — 09.21.14절 PU8g4f):
// SkeletalMesh 표면 따라가기의 이동·찾기 벡터를 셈한다(입자 갱신 끝).
inline constexpr AssetId PlumeEngineScriptPrepareTraverseSkeletalMeshId{
    Guid{0x7957dc1b59974601ull, 0xae90b3100fdf14c5ull}};
inline constexpr Guid PlumeEngineScriptPrepareTraverseSkeletalMeshVersionId{0x603d8a6802884633ull,
                                                                            0x87fe2e1deceff669ull};

// ApplyTraverseSkeletalMeshUpdate(Modules/Mesh/ApplyTraverseSkeletalMeshUpdate — 09.21.14절
// PU8g4f): SkeletalMesh 표면 따라가기 결과를 입자 기본 속성에 쓴다.
inline constexpr AssetId PlumeEngineScriptApplyTraverseSkeletalMeshUpdateId{
    Guid{0xf289b99fd7d24c9bull, 0xbc322313181e9bf5ull}};
inline constexpr Guid PlumeEngineScriptApplyTraverseSkeletalMeshUpdateVersionId{
    0x5c7ab7847a474aebull, 0xb90197ac52cab623ull};

// TraverseSkeletalMesh(Modules/Mesh/TraverseSkeletalMesh — 09.21.14절 PU8g4f): 메시 인접 정보로
// SkeletalMesh 표면을 따라 걷는다(GPU 전용 함수를 부름).
inline constexpr AssetId PlumeEngineScriptTraverseSkeletalMeshId{
    Guid{0x82490218b43b4dbbull, 0x8d924facb9af5fecull}};
inline constexpr Guid PlumeEngineScriptTraverseSkeletalMeshVersionId{0x37f0d970764e4beaull,
                                                                     0x8517d3fecfbdf4c8ull};

// SkeletalMeshLocation(Modules/Spawn/Location/V2/SkeletalMeshLocation — 09.21.14절 PU8g4f):
// SkeletalMesh 뼈·소켓·삼각형·정점에 입자를 두고 표본 값을 낸다.
inline constexpr AssetId PlumeEngineScriptSkeletalMeshLocationId{
    Guid{0x485394b312cb4822ull, 0xa8bdbf9288785f0bull}};
inline constexpr Guid PlumeEngineScriptSkeletalMeshLocationVersionId{0x53a9bc3f87e24593ull,
                                                                     0xb05afecaeed9e3a8ull};

// Initialize_MeshReproductionSprite(Modules/Spawn/MeshInterface/Initialize_MeshReproductionSprite —
// 09.21.14절 PU8g4f): SkeletalMesh 임의 삼각형에 맞춘 sprite 크기·UV·정렬을 정한다.
inline constexpr AssetId PlumeEngineScriptInitialize_MeshReproductionSpriteId{
    Guid{0x16cb5b7c72d2480dull, 0xa399cec5e4789845ull}};
inline constexpr Guid PlumeEngineScriptInitialize_MeshReproductionSpriteVersionId{
    0xa69a088fd1a34abdull, 0xa42a7a396bb399aeull};

// SampleSkeletalMeshSkeleton(Modules/Spawn/MeshInterface/SampleSkeletalMeshSkeleton — 09.21.14절
// PU8g4f): SkeletalMesh 뼈·소켓 위치를 표본해 입자 속성에 쓴다.
inline constexpr AssetId PlumeEngineScriptSampleSkeletalMeshSkeletonId{
    Guid{0x99a1810098ea45cdull, 0x8beadbbc5789cc97ull}};
inline constexpr Guid PlumeEngineScriptSampleSkeletalMeshSkeletonVersionId{0xa18f7b9c11c94e19ull,
                                                                           0x95e22f201ec747b0ull};

// SampleSkeletalMeshSurfaceDeprecated(Modules/Spawn/MeshInterface/SampleSkeletalMeshSurface —
// 09.21.14절 PU8g4f): SkeletalMesh를 표본한다(폐기 — Surface/SampleSkeletalMeshSurface 추천).
inline constexpr AssetId PlumeEngineScriptSampleSkeletalMeshSurfaceDeprecatedId{
    Guid{0x9afd1d2c35ba4823ull, 0xa2ffa14de7850a99ull}};
inline constexpr Guid PlumeEngineScriptSampleSkeletalMeshSurfaceDeprecatedVersionId{
    0x370a041a94024aeeull, 0xb54297a3fe6876e7ull};

// SampleSkeletalMeshSurface(Modules/Spawn/MeshInterface/Surface/SampleSkeletalMeshSurface —
// 09.21.14절 PU8g4f): SkeletalMesh 표면(삼각형·정점)을 표본해 입자 속성에 쓴다.
inline constexpr AssetId PlumeEngineScriptSampleSkeletalMeshSurfaceId{
    Guid{0x9c8a3e8f8d5648c1ull, 0xb49dbaf26d111f9cull}};
inline constexpr Guid PlumeEngineScriptSampleSkeletalMeshSurfaceVersionId{0x4d30f3111c3d40d4ull,
                                                                          0x857e86370bcd342bull};

// SampleSkeletalMesh(Modules/Update/MeshInterface/SampleSkeletalMesh — 09.21.14절 PU8g4f): 어느
// 스택 문맥에서나 SkeletalMesh 뼈·삼각형·정점을 표본한다.
inline constexpr AssetId PlumeEngineScriptSampleSkeletalMeshId{
    Guid{0x05dcba9ffd614355ull, 0x88f7562d214e8abcull}};
inline constexpr Guid PlumeEngineScriptSampleSkeletalMeshVersionId{0x129c066c95d64690ull,
                                                                   0xa725e9f413ef819dull};

// Update_MeshReproductionSprite(Modules/Update/MeshInterface/Update_MeshReproductionSprite —
// 09.21.14절 PU8g4f): Initialize Mesh Reproduction Sprite가 고른 삼각형을 따라 sprite를 갱신한다.
inline constexpr AssetId PlumeEngineScriptUpdate_MeshReproductionSpriteId{
    Guid{0x54d2c2f37f714a61ull, 0xb00f51634bee1db0ull}};
inline constexpr Guid PlumeEngineScriptUpdate_MeshReproductionSpriteVersionId{
    0x07b23f2c42cd4659ull, 0x8e3e0e49d9b2b15aull};

// GetCameraPropertiesGPU(Functions/Camera/GetCameraPropertiesGPU — 09.23.5절 PU8h3): GPU 시점
// 값에서 카메라 위치·방향을 낸다(ScaleAttributesByCameraDistance의 GPU 길).
inline constexpr AssetId PlumeEngineScriptGetCameraPropertiesGPUId{
    Guid{0xe755a3eff8ed4e5cull, 0x8685668b0db35560ull}};
inline constexpr Guid PlumeEngineScriptGetCameraPropertiesGPUVersionId{0xaf141ad67c5d4c5bull,
                                                                       0xae85bbd2ee32280cull};

// DistanceToCamera(DynamicInputs/Camera/DistanceToCamera — 09.23.5절 PU8h3): 위치와 지금 카메라
// 사이 거리를 낸다(동적 입력).
inline constexpr AssetId PlumeEngineScriptDistanceToCameraId{
    Guid{0x6c70dc7646ff40f3ull, 0x9fdaf36462c74a79ull}};
inline constexpr Guid PlumeEngineScriptDistanceToCameraVersionId{0xb0b380cdf82148dfull,
                                                                 0x9288cd29daf3386eull};

// ScaleAttributesByCameraDistance(Modules/Update/Camera/ScaleAttributesByCameraDistance — 09.23.5절
// PU8h3): 카메라 거리를 최소·최대 거리로 정규화해(Output.Module.NormalizedCameraDistance) 초기
// sprite 크기에 최소·최대 배율 사이 값을 곱한다.
inline constexpr AssetId PlumeEngineScriptScaleAttributesByCameraDistanceId{
    Guid{0x0178795f1de54216ull, 0xb3ef74c3389fb249ull}};
inline constexpr Guid PlumeEngineScriptScaleAttributesByCameraDistanceVersionId{
    0xa55f201448354fb4ull, 0x81b3c3a0c965c9c6ull};

// 모든 엔진 스크립트다(경로 순).
inline constexpr PlumeEngineScriptEntry PlumeEngineScripts[] = {
    {PlumeEngineScriptDistanceToCameraId, PlumeEngineScriptDistanceToCameraVersionId,
     "/Engine/Plume/DynamicInputs/Camera/DistanceToCamera",
     "SourceArt/Plume/DynamicInputs/Camera/DistanceToCamera.rplumescript"},
    {PlumeEngineScriptRandomTriCoordinate_SkeletalMeshId,
     PlumeEngineScriptRandomTriCoordinate_SkeletalMeshVersionId,
     "/Engine/Plume/DynamicInputs/DataInterface/RandomTriCoordinate_SkeletalMesh",
     "SourceArt/Plume/DynamicInputs/DataInterface/RandomTriCoordinate_SkeletalMesh.rplumescript"},
    {PlumeEngineScriptRandomTriCoordinate_StaticMeshId,
     PlumeEngineScriptRandomTriCoordinate_StaticMeshVersionId,
     "/Engine/Plume/DynamicInputs/DataInterface/RandomTriCoordinate_StaticMesh",
     "SourceArt/Plume/DynamicInputs/DataInterface/RandomTriCoordinate_StaticMesh.rplumescript"},
    {PlumeEngineScriptGetVertexCountId, PlumeEngineScriptGetVertexCountVersionId,
     "/Engine/Plume/DynamicInputs/Meshes/GetVertexCount",
     "SourceArt/Plume/DynamicInputs/Meshes/GetVertexCount.rplumescript"},
    {PlumeEngineScriptRandomSpecificBoneId, PlumeEngineScriptRandomSpecificBoneVersionId,
     "/Engine/Plume/DynamicInputs/Meshes/RandomSpecificBone",
     "SourceArt/Plume/DynamicInputs/Meshes/RandomSpecificBone.rplumescript"},
    {PlumeEngineScriptRandomSpecificSocketId, PlumeEngineScriptRandomSpecificSocketVersionId,
     "/Engine/Plume/DynamicInputs/Meshes/RandomSpecificSocket",
     "SourceArt/Plume/DynamicInputs/Meshes/RandomSpecificSocket.rplumescript"},
    {PlumeEngineScriptSpecificBoneId, PlumeEngineScriptSpecificBoneVersionId,
     "/Engine/Plume/DynamicInputs/Meshes/SpecificBone",
     "SourceArt/Plume/DynamicInputs/Meshes/SpecificBone.rplumescript"},
    {PlumeEngineScriptSpecificSocketId, PlumeEngineScriptSpecificSocketVersionId,
     "/Engine/Plume/DynamicInputs/Meshes/SpecificSocket",
     "SourceArt/Plume/DynamicInputs/Meshes/SpecificSocket.rplumescript"},
    {PlumeEngineScriptCalculateTriangleAreaId, PlumeEngineScriptCalculateTriangleAreaVersionId,
     "/Engine/Plume/Functions/CalculateTriangleArea",
     "SourceArt/Plume/Functions/CalculateTriangleArea.rplumescript"},
    {PlumeEngineScriptGetCameraPropertiesGPUId, PlumeEngineScriptGetCameraPropertiesGPUVersionId,
     "/Engine/Plume/Functions/Camera/GetCameraPropertiesGPU",
     "SourceArt/Plume/Functions/Camera/GetCameraPropertiesGPU.rplumescript"},
    {PlumeEngineScriptDirectionAndLengthSafeId, PlumeEngineScriptDirectionAndLengthSafeVersionId,
     "/Engine/Plume/Functions/DirectionAndLengthSafe",
     "SourceArt/Plume/Functions/DirectionAndLengthSafe.rplumescript"},
    {PlumeEngineScriptDragVelocityId, PlumeEngineScriptDragVelocityVersionId,
     "/Engine/Plume/Functions/Drag/DragVelocity",
     "SourceArt/Plume/Functions/Drag/DragVelocity.rplumescript"},
    {PlumeEngineScriptEmitterChangeStateId, PlumeEngineScriptEmitterChangeStateVersionId,
     "/Engine/Plume/Functions/Emitter/EmitterChangeState",
     "SourceArt/Plume/Functions/Emitter/EmitterChangeState.rplumescript"},
    {PlumeEngineScriptGetRandomInfoId, PlumeEngineScriptGetRandomInfoVersionId,
     "/Engine/Plume/Functions/GetRandomInfo",
     "SourceArt/Plume/Functions/GetRandomInfo.rplumescript"},
    {PlumeEngineScriptPointPlaneDistanceId, PlumeEngineScriptPointPlaneDistanceVersionId,
     "/Engine/Plume/Functions/Helpers/PointPlaneDistance",
     "SourceArt/Plume/Functions/Helpers/PointPlaneDistance.rplumescript"},
    {PlumeEngineScriptProjectPositionOnPlaneId, PlumeEngineScriptProjectPositionOnPlaneVersionId,
     "/Engine/Plume/Functions/Helpers/ProjectPositionOnPlane",
     "SourceArt/Plume/Functions/Helpers/ProjectPositionOnPlane.rplumescript"},
    {PlumeEngineScriptSetBoolByTimerId, PlumeEngineScriptSetBoolByTimerVersionId,
     "/Engine/Plume/Functions/Helpers/SetBoolByTimer",
     "SourceArt/Plume/Functions/Helpers/SetBoolByTimer.rplumescript"},
    {PlumeEngineScriptIsolateLongestVectorComponentId,
     PlumeEngineScriptIsolateLongestVectorComponentVersionId,
     "/Engine/Plume/Functions/IsolateLongestVectorComponent",
     "SourceArt/Plume/Functions/IsolateLongestVectorComponent.rplumescript"},
    {PlumeEngineScriptHSVToRGBId, PlumeEngineScriptHSVToRGBVersionId,
     "/Engine/Plume/Functions/LinearColor/HSVToRGB",
     "SourceArt/Plume/Functions/LinearColor/HSVToRGB.rplumescript"},
    {PlumeEngineScriptHueShiftLinearColorId, PlumeEngineScriptHueShiftLinearColorVersionId,
     "/Engine/Plume/Functions/LinearColor/HueShiftLinearColor",
     "SourceArt/Plume/Functions/LinearColor/HueShiftLinearColor.rplumescript"},
    {PlumeEngineScriptRGBToHSVId, PlumeEngineScriptRGBToHSVVersionId,
     "/Engine/Plume/Functions/LinearColor/RGBToHSV",
     "SourceArt/Plume/Functions/LinearColor/RGBToHSV.rplumescript"},
    {PlumeEngineScriptSimulationPositionId, PlumeEngineScriptSimulationPositionVersionId,
     "/Engine/Plume/Functions/Localspace/SimulationPosition",
     "SourceArt/Plume/Functions/Localspace/SimulationPosition.rplumescript"},
    {PlumeEngineScriptTransformBaseId, PlumeEngineScriptTransformBaseVersionId,
     "/Engine/Plume/Functions/Localspace/TransformBase",
     "SourceArt/Plume/Functions/Localspace/TransformBase.rplumescript"},
    {PlumeEngineScriptTransformPositionId, PlumeEngineScriptTransformPositionVersionId,
     "/Engine/Plume/Functions/Localspace/TransformPosition",
     "SourceArt/Plume/Functions/Localspace/TransformPosition.rplumescript"},
    {PlumeEngineScriptTransformQuaternionId, PlumeEngineScriptTransformQuaternionVersionId,
     "/Engine/Plume/Functions/Localspace/TransformQuaternion",
     "SourceArt/Plume/Functions/Localspace/TransformQuaternion.rplumescript"},
    {PlumeEngineScriptTransformVectorId, PlumeEngineScriptTransformVectorVersionId,
     "/Engine/Plume/Functions/Localspace/TransformVector",
     "SourceArt/Plume/Functions/Localspace/TransformVector.rplumescript"},
    {PlumeEngineScriptFindBarycentricCoordinateId,
     PlumeEngineScriptFindBarycentricCoordinateVersionId,
     "/Engine/Plume/Functions/Math/BarycentricCoordinates/FindBarycentricCoordinate",
     "SourceArt/Plume/Functions/Math/BarycentricCoordinates/"
     "FindBarycentricCoordinate.rplumescript"},
    {PlumeEngineScriptTranslateBarycentricEdgeCoordinatesId,
     PlumeEngineScriptTranslateBarycentricEdgeCoordinatesVersionId,
     "/Engine/Plume/Functions/Math/BarycentricCoordinates/TranslateBarycentricEdgeCoordinates",
     "SourceArt/Plume/Functions/Math/BarycentricCoordinates/"
     "TranslateBarycentricEdgeCoordinates.rplumescript"},
    {PlumeEngineScriptValidateBarycentricCoordinatesId,
     PlumeEngineScriptValidateBarycentricCoordinatesVersionId,
     "/Engine/Plume/Functions/Math/BarycentricCoordinates/ValidateBarycentricCoordinates",
     "SourceArt/Plume/Functions/Math/BarycentricCoordinates/"
     "ValidateBarycentricCoordinates.rplumescript"},
    {PlumeEngineScriptCalculateLinePlaneIntersectionId,
     PlumeEngineScriptCalculateLinePlaneIntersectionVersionId,
     "/Engine/Plume/Functions/Math/CalculateLinePlaneIntersection",
     "SourceArt/Plume/Functions/Math/CalculateLinePlaneIntersection.rplumescript"},
    {PlumeEngineScriptCalculateRandomPointInConeSphereIntersectionId,
     PlumeEngineScriptCalculateRandomPointInConeSphereIntersectionVersionId,
     "/Engine/Plume/Functions/Math/CalculateRandomPointInConeSphereIntersection",
     "SourceArt/Plume/Functions/Math/CalculateRandomPointInConeSphereIntersection.rplumescript"},
    {PlumeEngineScriptCentimeterMeterConversionId,
     PlumeEngineScriptCentimeterMeterConversionVersionId,
     "/Engine/Plume/Functions/Math/CentimeterMeterConversion",
     "SourceArt/Plume/Functions/Math/CentimeterMeterConversion.rplumescript"},
    {PlumeEngineScriptDeriveTriangleInformationId,
     PlumeEngineScriptDeriveTriangleInformationVersionId,
     "/Engine/Plume/Functions/Math/DeriveTriangleInformation",
     "SourceArt/Plume/Functions/Math/DeriveTriangleInformation.rplumescript"},
    {PlumeEngineScriptNearlyEqualId, PlumeEngineScriptNearlyEqualVersionId,
     "/Engine/Plume/Functions/Math/NearlyEqual",
     "SourceArt/Plume/Functions/Math/NearlyEqual.rplumescript"},
    {PlumeEngineScriptSaturateFloatId, PlumeEngineScriptSaturateFloatVersionId,
     "/Engine/Plume/Functions/Math/SaturateFloat",
     "SourceArt/Plume/Functions/Math/SaturateFloat.rplumescript"},
    {PlumeEngineScriptNormalizeDistanceRangeId, PlumeEngineScriptNormalizeDistanceRangeVersionId,
     "/Engine/Plume/Functions/NormalizeDistanceRange",
     "SourceArt/Plume/Functions/NormalizeDistanceRange.rplumescript"},
    {PlumeEngineScriptNormalizedExecutionIndexId,
     PlumeEngineScriptNormalizedExecutionIndexVersionId,
     "/Engine/Plume/Functions/NormalizedExecutionIndex",
     "SourceArt/Plume/Functions/NormalizedExecutionIndex.rplumescript"},
    {PlumeEngineScriptParametricTorusId, PlumeEngineScriptParametricTorusVersionId,
     "/Engine/Plume/Functions/ParametricTorus",
     "SourceArt/Plume/Functions/ParametricTorus.rplumescript"},
    {PlumeEngineScriptParametricTorusKnotId, PlumeEngineScriptParametricTorusKnotVersionId,
     "/Engine/Plume/Functions/ParametricTorusKnot",
     "SourceArt/Plume/Functions/ParametricTorusKnot.rplumescript"},
    {PlumeEngineScriptPolarToCartesianCoordinatesId,
     PlumeEngineScriptPolarToCartesianCoordinatesVersionId,
     "/Engine/Plume/Functions/PolarToCartesianCoordinates",
     "SourceArt/Plume/Functions/PolarToCartesianCoordinates.rplumescript"},
    {PlumeEngineScriptRandomPointInBoxId, PlumeEngineScriptRandomPointInBoxVersionId,
     "/Engine/Plume/Functions/RandomPointInBox",
     "SourceArt/Plume/Functions/RandomPointInBox.rplumescript"},
    {PlumeEngineScriptRandomRangeFloatId, PlumeEngineScriptRandomRangeFloatVersionId,
     "/Engine/Plume/Functions/RandomRangeFloat",
     "SourceArt/Plume/Functions/RandomRangeFloat.rplumescript"},
    {PlumeEngineScriptRandomRangeIntegerId, PlumeEngineScriptRandomRangeIntegerVersionId,
     "/Engine/Plume/Functions/RandomRangeInteger",
     "SourceArt/Plume/Functions/RandomRangeInteger.rplumescript"},
    {PlumeEngineScriptAngleUnitConverterId, PlumeEngineScriptAngleUnitConverterVersionId,
     "/Engine/Plume/Functions/Rotation/AngleUnitConverter",
     "SourceArt/Plume/Functions/Rotation/AngleUnitConverter.rplumescript"},
    {PlumeEngineScriptAxisAngleToQuaternionId, PlumeEngineScriptAxisAngleToQuaternionVersionId,
     "/Engine/Plume/Functions/Rotation/AxisAngleToQuaternion",
     "SourceArt/Plume/Functions/Rotation/AxisAngleToQuaternion.rplumescript"},
    {PlumeEngineScriptFindQuatBetweenId, PlumeEngineScriptFindQuatBetweenVersionId,
     "/Engine/Plume/Functions/Rotation/FindQuatBetween",
     "SourceArt/Plume/Functions/Rotation/FindQuatBetween.rplumescript"},
    {PlumeEngineScriptInvertQuaternionId, PlumeEngineScriptInvertQuaternionVersionId,
     "/Engine/Plume/Functions/Rotation/InvertQuaternion",
     "SourceArt/Plume/Functions/Rotation/InvertQuaternion.rplumescript"},
    {PlumeEngineScriptMakeQuaternionFrom3BasisVectorsId,
     PlumeEngineScriptMakeQuaternionFrom3BasisVectorsVersionId,
     "/Engine/Plume/Functions/Rotation/MakeQuaternionFrom3BasisVectors",
     "SourceArt/Plume/Functions/Rotation/MakeQuaternionFrom3BasisVectors.rplumescript"},
    {PlumeEngineScriptMatrixToQuaternionId, PlumeEngineScriptMatrixToQuaternionVersionId,
     "/Engine/Plume/Functions/Rotation/MatrixToQuaternion",
     "SourceArt/Plume/Functions/Rotation/MatrixToQuaternion.rplumescript"},
    {PlumeEngineScriptMultiplyQuaternionId, PlumeEngineScriptMultiplyQuaternionVersionId,
     "/Engine/Plume/Functions/Rotation/MultiplyQuaternion",
     "SourceArt/Plume/Functions/Rotation/MultiplyQuaternion.rplumescript"},
    {PlumeEngineScriptMultiplyVectorWithQuaternionId,
     PlumeEngineScriptMultiplyVectorWithQuaternionVersionId,
     "/Engine/Plume/Functions/Rotation/MultiplyVectorWithQuaternion",
     "SourceArt/Plume/Functions/Rotation/MultiplyVectorWithQuaternion.rplumescript"},
    {PlumeEngineScriptQuaternionToRotationMatrixId,
     PlumeEngineScriptQuaternionToRotationMatrixVersionId,
     "/Engine/Plume/Functions/Rotation/QuaternionToRotationMatrix",
     "SourceArt/Plume/Functions/Rotation/QuaternionToRotationMatrix.rplumescript"},
    {PlumeEngineScriptRotateVector2DId, PlumeEngineScriptRotateVector2DVersionId,
     "/Engine/Plume/Functions/Rotation/RotateVector2D",
     "SourceArt/Plume/Functions/Rotation/RotateVector2D.rplumescript"},
    {PlumeEngineScriptTransformStack_RotationId, PlumeEngineScriptTransformStack_RotationVersionId,
     "/Engine/Plume/Functions/Rotation/TransformStack/TransformStack_Rotation",
     "SourceArt/Plume/Functions/Rotation/TransformStack/TransformStack_Rotation.rplumescript"},
    {PlumeEngineScriptXYZRotationToQuaternionId, PlumeEngineScriptXYZRotationToQuaternionVersionId,
     "/Engine/Plume/Functions/Rotation/XYZRotationToQuaternion",
     "SourceArt/Plume/Functions/Rotation/XYZRotationToQuaternion.rplumescript"},
    {PlumeEngineScriptSimulationStageIterationInfoId,
     PlumeEngineScriptSimulationStageIterationInfoVersionId,
     "/Engine/Plume/Functions/SimulationStageIterationInfo",
     "SourceArt/Plume/Functions/SimulationStageIterationInfo.rplumescript"},
    {PlumeEngineScriptFindSkeletalMeshTriangleNormalId,
     PlumeEngineScriptFindSkeletalMeshTriangleNormalVersionId,
     "/Engine/Plume/Functions/SkeletalMesh/FindSkeletalMeshTriangleNormal",
     "SourceArt/Plume/Functions/SkeletalMesh/FindSkeletalMeshTriangleNormal.rplumescript"},
    {PlumeEngineScriptSphericalToCartesianCoordinatesId,
     PlumeEngineScriptSphericalToCartesianCoordinatesVersionId,
     "/Engine/Plume/Functions/SphericalToCartesianCoordinates",
     "SourceArt/Plume/Functions/SphericalToCartesianCoordinates.rplumescript"},
    {PlumeEngineScriptSystemChangeStateId, PlumeEngineScriptSystemChangeStateVersionId,
     "/Engine/Plume/Functions/System/SystemChangeState",
     "SourceArt/Plume/Functions/System/SystemChangeState.rplumescript"},
    {PlumeEngineScriptCalculateRandomBoolId, PlumeEngineScriptCalculateRandomBoolVersionId,
     "/Engine/Plume/Functions/V2/CalculateRandomBool",
     "SourceArt/Plume/Functions/V2/CalculateRandomBool.rplumescript"},
    {PlumeEngineScriptCalculateRandomRangeId, PlumeEngineScriptCalculateRandomRangeVersionId,
     "/Engine/Plume/Functions/V2/CalculateRandomRange",
     "SourceArt/Plume/Functions/V2/CalculateRandomRange.rplumescript"},
    {PlumeEngineScriptCalculateRandomRangeFloatId,
     PlumeEngineScriptCalculateRandomRangeFloatVersionId,
     "/Engine/Plume/Functions/V2/CalculateRandomRangeFloat",
     "SourceArt/Plume/Functions/V2/CalculateRandomRangeFloat.rplumescript"},
    {PlumeEngineScriptCalculateRandomRangeIntegerId,
     PlumeEngineScriptCalculateRandomRangeIntegerVersionId,
     "/Engine/Plume/Functions/V2/CalculateRandomRangeInteger",
     "SourceArt/Plume/Functions/V2/CalculateRandomRangeInteger.rplumescript"},
    {PlumeEngineScriptCalculateRandomUnitVectorId,
     PlumeEngineScriptCalculateRandomUnitVectorVersionId,
     "/Engine/Plume/Functions/V2/CalculateRandomUnitVector",
     "SourceArt/Plume/Functions/V2/CalculateRandomUnitVector.rplumescript"},
    {PlumeEngineScriptDistanceBasedFalloffId, PlumeEngineScriptDistanceBasedFalloffVersionId,
     "/Engine/Plume/Functions/V2/DistanceBasedFalloff",
     "SourceArt/Plume/Functions/V2/DistanceBasedFalloff.rplumescript"},
    {PlumeEngineScriptFindPlaneNormalId, PlumeEngineScriptFindPlaneNormalVersionId,
     "/Engine/Plume/Functions/V2/FindPlaneNormal",
     "SourceArt/Plume/Functions/V2/FindPlaneNormal.rplumescript"},
    {PlumeEngineScriptRemapRangeId, PlumeEngineScriptRemapRangeVersionId,
     "/Engine/Plume/Functions/V2/RemapRange",
     "SourceArt/Plume/Functions/V2/RemapRange.rplumescript"},
    {PlumeEngineScriptEmitterStateId, PlumeEngineScriptEmitterStateVersionId,
     "/Engine/Plume/Modules/Emitter/EmitterState",
     "SourceArt/Plume/Modules/Emitter/EmitterState.rplumescript"},
    {PlumeEngineScriptSpawnBurst_InstantaneousId,
     PlumeEngineScriptSpawnBurst_InstantaneousVersionId,
     "/Engine/Plume/Modules/Emitter/SpawnBurst_Instantaneous",
     "SourceArt/Plume/Modules/Emitter/SpawnBurst_Instantaneous.rplumescript"},
    {PlumeEngineScriptSpawnRateId, PlumeEngineScriptSpawnRateVersionId,
     "/Engine/Plume/Modules/Emitter/SpawnRate",
     "SourceArt/Plume/Modules/Emitter/SpawnRate.rplumescript"},
    {PlumeEngineScriptExportParticleDataToBlueprintId,
     PlumeEngineScriptExportParticleDataToBlueprintVersionId,
     "/Engine/Plume/Modules/ExportParticleData/ExportParticleDataToBlueprint",
     "SourceArt/Plume/Modules/ExportParticleData/ExportParticleDataToBlueprint.rplumescript"},
    {PlumeEngineScriptApplyTraverseSkeletalMeshUpdateId,
     PlumeEngineScriptApplyTraverseSkeletalMeshUpdateVersionId,
     "/Engine/Plume/Modules/Mesh/ApplyTraverseSkeletalMeshUpdate",
     "SourceArt/Plume/Modules/Mesh/ApplyTraverseSkeletalMeshUpdate.rplumescript"},
    {PlumeEngineScriptInitializeTraverseSkeletalMeshId,
     PlumeEngineScriptInitializeTraverseSkeletalMeshVersionId,
     "/Engine/Plume/Modules/Mesh/InitializeTraverseSkeletalMesh",
     "SourceArt/Plume/Modules/Mesh/InitializeTraverseSkeletalMesh.rplumescript"},
    {PlumeEngineScriptPrepareTraverseSkeletalMeshId,
     PlumeEngineScriptPrepareTraverseSkeletalMeshVersionId,
     "/Engine/Plume/Modules/Mesh/PrepareTraverseSkeletalMesh",
     "SourceArt/Plume/Modules/Mesh/PrepareTraverseSkeletalMesh.rplumescript"},
    {PlumeEngineScriptTraverseSkeletalMeshId, PlumeEngineScriptTraverseSkeletalMeshVersionId,
     "/Engine/Plume/Modules/Mesh/TraverseSkeletalMesh",
     "SourceArt/Plume/Modules/Mesh/TraverseSkeletalMesh.rplumescript"},
    {PlumeEngineScriptApplyRotationVectorId, PlumeEngineScriptApplyRotationVectorVersionId,
     "/Engine/Plume/Modules/Solvers/ApplyRotationVector",
     "SourceArt/Plume/Modules/Solvers/ApplyRotationVector.rplumescript"},
    {PlumeEngineScriptSolveForcesAndVelocityId, PlumeEngineScriptSolveForcesAndVelocityVersionId,
     "/Engine/Plume/Modules/Solvers/SolveForcesAndVelocity",
     "SourceArt/Plume/Modules/Solvers/SolveForcesAndVelocity.rplumescript"},
    {PlumeEngineScriptInitializeParticleId, PlumeEngineScriptInitializeParticleVersionId,
     "/Engine/Plume/Modules/Spawn/Initialization/V2/InitializeParticle",
     "SourceArt/Plume/Modules/Spawn/Initialization/V2/InitializeParticle.rplumescript"},
    {PlumeEngineScriptStaticMeshLocationId, PlumeEngineScriptStaticMeshLocationVersionId,
     "/Engine/Plume/Modules/Spawn/Location/StaticMeshLocation",
     "SourceArt/Plume/Modules/Spawn/Location/StaticMeshLocation.rplumescript"},
    {PlumeEngineScriptShapeLocationId, PlumeEngineScriptShapeLocationVersionId,
     "/Engine/Plume/Modules/Spawn/Location/V2/ShapeLocation",
     "SourceArt/Plume/Modules/Spawn/Location/V2/ShapeLocation.rplumescript"},
    {PlumeEngineScriptSkeletalMeshLocationId, PlumeEngineScriptSkeletalMeshLocationVersionId,
     "/Engine/Plume/Modules/Spawn/Location/V2/SkeletalMeshLocation",
     "SourceArt/Plume/Modules/Spawn/Location/V2/SkeletalMeshLocation.rplumescript"},
    {PlumeEngineScriptInitialize_MeshReproductionSpriteId,
     PlumeEngineScriptInitialize_MeshReproductionSpriteVersionId,
     "/Engine/Plume/Modules/Spawn/MeshInterface/Initialize_MeshReproductionSprite",
     "SourceArt/Plume/Modules/Spawn/MeshInterface/Initialize_MeshReproductionSprite.rplumescript"},
    {PlumeEngineScriptSampleSkeletalMeshSkeletonId,
     PlumeEngineScriptSampleSkeletalMeshSkeletonVersionId,
     "/Engine/Plume/Modules/Spawn/MeshInterface/SampleSkeletalMeshSkeleton",
     "SourceArt/Plume/Modules/Spawn/MeshInterface/SampleSkeletalMeshSkeleton.rplumescript"},
    {PlumeEngineScriptSampleSkeletalMeshSurfaceDeprecatedId,
     PlumeEngineScriptSampleSkeletalMeshSurfaceDeprecatedVersionId,
     "/Engine/Plume/Modules/Spawn/MeshInterface/SampleSkeletalMeshSurface",
     "SourceArt/Plume/Modules/Spawn/MeshInterface/SampleSkeletalMeshSurface.rplumescript"},
    {PlumeEngineScriptSampleStaticMeshId, PlumeEngineScriptSampleStaticMeshVersionId,
     "/Engine/Plume/Modules/Spawn/MeshInterface/SampleStaticMesh",
     "SourceArt/Plume/Modules/Spawn/MeshInterface/SampleStaticMesh.rplumescript"},
    {PlumeEngineScriptSampleStaticMesh_PositionOnlyId,
     PlumeEngineScriptSampleStaticMesh_PositionOnlyVersionId,
     "/Engine/Plume/Modules/Spawn/MeshInterface/SampleStaticMesh_PositionOnly",
     "SourceArt/Plume/Modules/Spawn/MeshInterface/SampleStaticMesh_PositionOnly.rplumescript"},
    {PlumeEngineScriptSampleSkeletalMeshSurfaceId,
     PlumeEngineScriptSampleSkeletalMeshSurfaceVersionId,
     "/Engine/Plume/Modules/Spawn/MeshInterface/Surface/SampleSkeletalMeshSurface",
     "SourceArt/Plume/Modules/Spawn/MeshInterface/Surface/SampleSkeletalMeshSurface.rplumescript"},
    {PlumeEngineScriptAddVelocityId, PlumeEngineScriptAddVelocityVersionId,
     "/Engine/Plume/Modules/Spawn/Velocity/AddVelocity",
     "SourceArt/Plume/Modules/Spawn/Velocity/AddVelocity.rplumescript"},
    {PlumeEngineScriptStaticMeshVelocityId, PlumeEngineScriptStaticMeshVelocityVersionId,
     "/Engine/Plume/Modules/Spawn/Velocity/StaticMeshVelocity",
     "SourceArt/Plume/Modules/Spawn/Velocity/StaticMeshVelocity.rplumescript"},
    {PlumeEngineScriptSystemStateId, PlumeEngineScriptSystemStateVersionId,
     "/Engine/Plume/Modules/System/SystemState",
     "SourceArt/Plume/Modules/System/SystemState.rplumescript"},
    {PlumeEngineScriptScaleAttributesByCameraDistanceId,
     PlumeEngineScriptScaleAttributesByCameraDistanceVersionId,
     "/Engine/Plume/Modules/Update/Camera/ScaleAttributesByCameraDistance",
     "SourceArt/Plume/Modules/Update/Camera/ScaleAttributesByCameraDistance.rplumescript"},
    {PlumeEngineScriptScaleColorId, PlumeEngineScriptScaleColorVersionId,
     "/Engine/Plume/Modules/Update/Color/ScaleColor",
     "SourceArt/Plume/Modules/Update/Color/ScaleColor.rplumescript"},
    {PlumeEngineScriptDragId, PlumeEngineScriptDragVersionId,
     "/Engine/Plume/Modules/Update/Forces/Drag",
     "SourceArt/Plume/Modules/Update/Forces/Drag.rplumescript"},
    {PlumeEngineScriptGravityForceId, PlumeEngineScriptGravityForceVersionId,
     "/Engine/Plume/Modules/Update/Forces/GravityForce",
     "SourceArt/Plume/Modules/Update/Forces/GravityForce.rplumescript"},
    {PlumeEngineScriptParticleStateId, PlumeEngineScriptParticleStateVersionId,
     "/Engine/Plume/Modules/Update/Lifetime/ParticleState",
     "SourceArt/Plume/Modules/Update/Lifetime/ParticleState.rplumescript"},
    {PlumeEngineScriptSampleSkeletalMeshId, PlumeEngineScriptSampleSkeletalMeshVersionId,
     "/Engine/Plume/Modules/Update/MeshInterface/SampleSkeletalMesh",
     "SourceArt/Plume/Modules/Update/MeshInterface/SampleSkeletalMesh.rplumescript"},
    {PlumeEngineScriptUpdate_MeshReproductionSpriteId,
     PlumeEngineScriptUpdate_MeshReproductionSpriteVersionId,
     "/Engine/Plume/Modules/Update/MeshInterface/Update_MeshReproductionSprite",
     "SourceArt/Plume/Modules/Update/MeshInterface/Update_MeshReproductionSprite.rplumescript"},
    {PlumeEngineScriptSpriteRotationRateId, PlumeEngineScriptSpriteRotationRateVersionId,
     "/Engine/Plume/Modules/Update/Orientation/SpriteRotationRate",
     "SourceArt/Plume/Modules/Update/Orientation/SpriteRotationRate.rplumescript"},
    {PlumeEngineScriptScaleSpriteSizeId, PlumeEngineScriptScaleSpriteSizeVersionId,
     "/Engine/Plume/Modules/Update/Size/ScaleSpriteSize",
     "SourceArt/Plume/Modules/Update/Size/ScaleSpriteSize.rplumescript"},
    {PlumeEngineScriptSubUVAnimationId, PlumeEngineScriptSubUVAnimationVersionId,
     "/Engine/Plume/Modules/Update/SubUV/V2/SubUVAnimation",
     "SourceArt/Plume/Modules/Update/SubUV/V2/SubUVAnimation.rplumescript"},
};

} // namespace rocks
