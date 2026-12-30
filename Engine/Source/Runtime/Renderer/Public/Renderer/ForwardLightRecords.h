#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Renderer/LightProfileAtlas.h>
#include <Renderer/RectLightAtlas.h>
#include <ShaderCore/ShaderParameterTypes.h>

namespace rocks::render {

class RenderLightTable;

// 광원 행마다 정한 atlas 자리다. 행이 표보다 크면 자리가 없는 것으로 본다.
struct ForwardLightAtlasSlots {
    // rect light source texture의 배치와, 행 → 슬롯(RectLightAtlasNoSlot)이다.
    const RectLightAtlasLayout* rectAtlas = nullptr;
    Span<const uint32> rectSlotOfRow{};
    // 광원 profile atlas의 배치와, 행 → IES slice(LightProfileAtlasNoSlice)·광원 함수
    // 슬롯(LightFunctionNoSlot)이다.
    const LightProfileAtlasLayout* profileAtlas = nullptr;
    Span<const uint32> profileSliceOfRow{};
    Span<const uint32> functionSlotOfRow{};
};

// 묶은 광원 자료의 순서다. PackForwardLightData로 directional, local 순서로 채운 뒤다.
struct ForwardLightRows {
    Span<const uint32> directional{};
    Span<const uint32> local{};
    // 위치의 기준이 된 카메라다.
    Vec3d cameraLocation;
    // 간접광에 쓰는 자료면 참이다. 기록의 색에 광원의 간접광 배율을 곱한다.
    bool indirectLighting = false;
    // 거짓이면 화소별 대기 투과율의 기록을 붙이지 않는다.
    bool atmosphereTransmittance = true;
};

// 자료가 상한을 넘어 붙이지 못한 기록의 수다.
struct ForwardLightRecordDrops {
    uint32 lightFunctions = 0;
    uint32 atmosphereTransmittance = 0;
};

// 광원 자료에 atlas 자리(칸 5.w·7.z·8)를 적고, 광원 함수 정보(칸 7.w)와 화소별 대기 투과율 기록(칸
// 8.y)을 끝에 붙인다. data가 maxEntries(장치의 typed buffer 상한)를 넘게 되는 기록은 붙이지 않고
// drops에 센다. 그 광원은 광원 함수 없이, 또는 지면의 투과율로 비춘다. 오류: 할당 실패.
//
// 사용 예:
//   PackForwardLightData(desc, camera, &data[slot * ForwardLightFloat4Count]); // 광원마다
//   ForwardLightRecordDrops drops;
//   AppendForwardLightRecords(lights, slots, rows, maxEntries, data, drops);
ROCKS_RENDERER_API Result<void> AppendForwardLightRecords(const RenderLightTable& lights,
                                                          const ForwardLightAtlasSlots& slots,
                                                          const ForwardLightRows& rows,
                                                          uint32 maxEntries,
                                                          Array<shader::ShaderFloat4>& data,
                                                          ForwardLightRecordDrops& drops) noexcept;

} // namespace rocks::render
