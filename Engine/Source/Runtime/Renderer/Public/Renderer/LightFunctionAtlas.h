#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderLightDesc.h>
#include <ShaderCore/ShaderParameterTypes.h>

// 광원 함수 atlas 배정·광원 정보다(Docs/Design/Renderer 32.14.7절 RS9e4 — UE LightFunctionAtlas.cpp
// AllocateAtlasSlots·RenderAtlasSlots). slot은 광원 profile atlas(LightProfileAtlas.h) slice 하나의
// 왼쪽 위 LightFunctionAtlasSlotResolution²이고, 광원 정보는 view마다 forward 광원 데이터 뒤에
// LightFunctionInfoFloat4Count개씩 붙는다(광원 칸 7.w가 시작 번호 — 셰이더
// Lighting/LightFunction.rsh).
//
// 사용 예(프레임마다):
//   Array<RenderMaterialId> slots(allocator);
//   auto overflow = render::AssignLightFunctionSlots(candidates, LightFunctionAtlasMaxSlots, slots,
//                                                    slotOfRow);
//   // view마다: PackLightFunctionInfo(desc, camera, slice, resolution, info)
namespace rocks::render {

// slot 한 변(UE r.LightFunctionAtlas.SlotResolution 128)·slot 상한(UE r.LightFunctionAtlas.Size 4 →
// 4 × 4)·광원 정보 float4 수다(HLSL Shared/LightFunctionAtlasDefinitions.h와 같다).
inline constexpr uint32 LightFunctionAtlasSlotResolution = 128;
inline constexpr uint32 LightFunctionAtlasMaxSlots = 16;
inline constexpr uint32 LightFunctionInfoFloat4Count = 5;
// slot이 없다는 표지다(광원 함수 없음).
inline constexpr uint32 LightFunctionNoSlot = NumericLimits<uint32>::Max();
// 원뿔 tan이 없다는 값(UE −1 — point·directional, cone 0인 rect)이다.
inline constexpr float LightFunctionNoConeTan = -1.0f;

// 광원 함수가 있는 광원 하나(slot 배정 입력)다.
struct LightFunctionCandidate {
    uint32 row = 0;
    RenderMaterialId material;
    // 정렬 키다(UE MinDistanceToViews — directional 0, 나머지는 view 원점들과의 최소 거리 제곱).
    double distanceSquared = 0.0;
};

// UE AllocateAtlasSlots다: candidates를 거리 오름차순(같으면 행 순 — 결정적)으로 정렬하고
// 앞에서부터 같은 머티리얼은 slot 하나를 나누며, 새 머티리얼은 maxSlots까지 slots 끝에 넣는다.
// slotOfRow[row]에 slot 번호를 쓰고(못 넣은 광원은 LightFunctionNoSlot) 넘친 광원 수를 돌려준다.
// maxLights(UE r.LightFunctionAtlas.MaxLightCount)를 넘는 뒤쪽 광원은 slot을 받지 않고 넘친 수에
// 넣지 않는다(설정이 고른 것이다). slotOfRow는 호출자가 NoSlot으로 채운 행 표다. 오류: 행이
// slotOfRow 밖이면 InvalidArgument, 할당 실패 OutOfMemory.
ROCKS_RENDERER_API Result<uint32>
AssignLightFunctionSlots(Span<LightFunctionCandidate> candidates, uint32 maxSlots,
                         Array<RenderMaterialId>& slots, Span<uint32> slotOfRow,
                         uint32 maxLights = NumericLimits<uint32>::Max()) noexcept;

// 광원 하나의 원뿔 tan이다(UE RenderAtlasSlots — spot은 tan(바깥 원뿔), rect는 lightFunctionConeTan
// > 0일 때 그 값, 그 밖 LightFunctionNoConeTan).
ROCKS_RENDERER_API float LightFunctionConeTan(const RenderLightDesc& desc) noexcept;

// 광원 하나의 정보 float4 다섯을 쓴다(셰이더 Lighting/LightFunction.rsh 배치): 0 = (fade 거리, 끈
// 밝기, 광원 종류, 원뿔 tan), 1–3 = translated world(카메라 cameraLocation 기준) → light ×
// 축척(1/Scale.Z, 1/Scale.Y, 1/Scale.X) 행렬의 열 0·1·2(광원 방향·오른쪽·위 축 — UE 광원 틀 X =
// 비추는 방향, Z = 위, Y = Z × X), 4 = (slice, slot 최소 U, 최소 V, slot UV 크기 — UE (slot +
// 0.5)/해상도, (slot − 1)/해상도).
ROCKS_RENDERER_API void PackLightFunctionInfo(const RenderLightDesc& desc,
                                              const Vec3d& cameraLocation, uint32 slice,
                                              uint32 atlasResolution,
                                              shader::ShaderFloat4* out) noexcept;

} // namespace rocks::render
