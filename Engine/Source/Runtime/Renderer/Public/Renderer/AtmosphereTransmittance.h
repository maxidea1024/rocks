#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderLightDesc.h>
#include <ShaderCore/ShaderParameterTypes.h>

// 표면마다 대기 투과율을 구하는 대기 광원의 기록이다(Docs/Design/Renderer 53.6절 — UE
// DirectionalLight bPerPixelAtmosphereTransmittance). view의 광원 데이터 끝에 기록을 붙이고 그
// 광원의 칸 8.y에 첫 float4 위치를 둔다(0이면 기록 없음 — 지면 투과율을 곱한 색을 쓴다). 셰이더
// Lighting/AtmosphereTransmittance.rsh가 읽는다.
//
// 사용 예(렌더러 — 켠 대기 광원마다):
//   const usize at = data.Size();
//   data.TryResize(at + AtmosphereTransmittanceRecordFloat4Count);
//   PackAtmosphereTransmittanceRecord(sky, outerColor, camera, &data[at]);
//   data[slot * ForwardLightFloat4Count + AtmosphereTransmittanceRecordCell].y = float(at);
namespace rocks::render {

// 기록의 float4 수와 기록 위치가 든 광원 칸이다.
inline constexpr uint32 AtmosphereTransmittanceRecordFloat4Count = 6;
inline constexpr uint32 AtmosphereTransmittanceRecordCell = 8;

// 기록을 out[0..6)에 쓴다: (우주 색 rgb, 대기 꼭대기 반지름), (행성 중심 − 카메라 xyz, 바닥
// 반지름), (Rayleigh 산란, 높이 지수), (Mie 소멸, 높이 지수), (흡수 소멸, 아래층 두께), 흡수 밀도
// 네 값이다. 길이는 km다. outerColor는 대기 밖 광원 색, cameraLocation은 view 카메라 world
// 위치(cm)다.
ROCKS_RENDERER_API void PackAtmosphereTransmittanceRecord(const RenderSkyAtmosphereDesc& atmosphere,
                                                          const Vec3d& outerColor,
                                                          const Vec3d& cameraLocation,
                                                          shader::ShaderFloat4* out) noexcept;

// 셰이더 AtmosphereTransmittanceColor의 CPU 참조다. record는 기록 float4 여섯, translatedCm은
// 표면의 translated world 위치(cm), toLight는 광원 쪽 단위 벡터다. 반환은 우주 색 × 투과율이다(광원
// 쪽이 행성에 가리면 0).
ROCKS_RENDERER_API Vec3d EvaluateAtmosphereTransmittanceRecord(const shader::ShaderFloat4* record,
                                                               const Vec3d& translatedCm,
                                                               const Vec3d& toLight) noexcept;

} // namespace rocks::render
