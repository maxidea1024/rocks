#include <Renderer/ForwardLightRecords.h>

#include <Renderer/AtmosphereTransmittance.h>
#include <Renderer/LightFunctionAtlas.h>
#include <Renderer/LightGrid.h>
#include <Renderer/RenderLightTable.h>

namespace rocks::render {

namespace {

uint32 ForwardSlotOfRow(Span<const uint32> slots, uint32 row, uint32 none) noexcept {
    return row < slots.Size() ? slots[row] : none;
}

// 광원 profile(32.14.6절)과 rect source texture(32.14.5절)의 자리다. directional은 둘 다 없다.
void WriteForwardAtlasCells(const ForwardLightAtlasSlots& slots, uint32 row,
                            shader::ShaderFloat4* light) noexcept {
    const uint32 slice = ForwardSlotOfRow(slots.profileSliceOfRow, row, LightProfileAtlasNoSlice);
    if (slice != LightProfileAtlasNoSlice) {
        light[7].z = static_cast<float>(slice);
    }

    const uint32 slot = ForwardSlotOfRow(slots.rectSlotOfRow, row, RectLightAtlasNoSlot);
    if (slot != RectLightAtlasNoSlot && slots.rectAtlas != nullptr) {
        const RectLightAtlasSlotUv uv = RectLightAtlasSlotUvOf(*slots.rectAtlas, slot);
        light[5].w = uv.maxMip;
        light[8] =
            shader::ShaderFloat4{uv.uvOffset[0], uv.uvOffset[1], uv.uvScale[0], uv.uvScale[1]};
    }
}

// 광원 함수 정보 하나다(32.14.7절). lightIndex는 자료 안의 광원 번호다.
Result<void> AppendLightFunctionInfo(const RenderLightTable& lights,
                                     const ForwardLightAtlasSlots& slots,
                                     const Vec3d& cameraLocation, uint32 row, uint32 lightIndex,
                                     uint32 maxEntries, Array<shader::ShaderFloat4>& data,
                                     ForwardLightRecordDrops& drops) noexcept {
    const uint32 slot = ForwardSlotOfRow(slots.functionSlotOfRow, row, LightFunctionNoSlot);
    if (slot == LightFunctionNoSlot || slots.profileAtlas == nullptr) {
        return Result<void>::Success();
    }

    const usize at = data.Size();
    if (at + LightFunctionInfoFloat4Count > maxEntries) {
        ++drops.lightFunctions;
        return Result<void>::Success();
    }

    if (auto resized = data.TryResize(at + LightFunctionInfoFloat4Count); !resized) {
        return resized;
    }

    PackLightFunctionInfo(lights.Desc(row), cameraLocation,
                          slots.profileAtlas->FirstLightFunctionSlice() + slot,
                          slots.profileAtlas->resolution, &data[at]);
    data[usize{lightIndex} * ForwardLightFloat4Count + 7].w = static_cast<float>(at);
    return Result<void>::Success();
}

// 화소별 대기 투과율(53.6절)을 켠 대기 광원의 기록이다.
Result<void> AppendAtmosphereRecord(const RenderLightTable& lights, const ForwardLightRows& rows,
                                    uint32 lightIndex, uint32 maxEntries,
                                    Array<shader::ShaderFloat4>& data,
                                    ForwardLightRecordDrops& drops) noexcept {
    const RenderLightDesc& light = lights.Desc(rows.directional[lightIndex]);
    uint32 index = 0;
    while (index < RenderAtmosphereLightCount && lights.AtmosphereLight(index) != &light) {
        ++index;
    }

    if (!light.perPixelAtmosphereTransmittance || index == RenderAtmosphereLightCount) {
        return Result<void>::Success();
    }

    const usize at = data.Size();
    if (at + AtmosphereTransmittanceRecordFloat4Count > maxEntries) {
        ++drops.atmosphereTransmittance;
        return Result<void>::Success();
    }

    if (auto resized = data.TryResize(at + AtmosphereTransmittanceRecordFloat4Count); !resized) {
        return resized;
    }

    const double scale =
        rows.indirectLighting ? static_cast<double>(light.indirectLightingScale) : 1.0;
    PackAtmosphereTransmittanceRecord(lights.SkyAtmosphere(),
                                      lights.AtmosphereLightIlluminanceOuterSpace(index) * scale,
                                      rows.cameraLocation, &data[at]);
    const usize cell = usize{lightIndex} * ForwardLightFloat4Count;
    data[cell + AtmosphereTransmittanceRecordCell].y = static_cast<float>(at);
    return Result<void>::Success();
}

} // namespace

Result<void> AppendForwardLightRecords(const RenderLightTable& lights,
                                       const ForwardLightAtlasSlots& slots,
                                       const ForwardLightRows& rows, uint32 maxEntries,
                                       Array<shader::ShaderFloat4>& data,
                                       ForwardLightRecordDrops& drops) noexcept {
    const uint32 directionalCount = static_cast<uint32>(rows.directional.Size());
    const uint32 localCount = static_cast<uint32>(rows.local.Size());
    for (uint32 index = 0; index < localCount; ++index) {
        WriteForwardAtlasCells(slots, rows.local[index],
                               &data[(usize{directionalCount} + index) * ForwardLightFloat4Count]);
    }

    for (uint32 index = 0; index < directionalCount + localCount; ++index) {
        const uint32 row = index < directionalCount ? rows.directional[index]
                                                    : rows.local[index - directionalCount];
        if (auto added = AppendLightFunctionInfo(lights, slots, rows.cameraLocation, row, index,
                                                 maxEntries, data, drops);
            !added) {
            return added;
        }
    }

    if (!lights.SkyAtmosphere().present || !rows.atmosphereTransmittance) {
        return Result<void>::Success();
    }

    for (uint32 index = 0; index < directionalCount; ++index) {
        if (auto added = AppendAtmosphereRecord(lights, rows, index, maxEntries, data, drops);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
