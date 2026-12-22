#include <IgnisCore/Backend/BakeShadowUnitFile.h>

#include "BakeFileArchive.h"
#include "BakeUnitBodySize.h"
#include "BakeUnitFrame.h"

namespace rocks::ignis {

namespace BakeShadowUnitFile_cpp {

// 무관하지 않은 광원의 채널 bit다. 광원 목록이 규칙에 어긋나면 false다.
bool ReadChannelMask(Span<const BakeShadowLight> lights, uint32& mask) noexcept {
    mask = 0;
    for (usize index = 0; index < lights.Size(); ++index) {
        const BakeShadowLight& light = lights[index];
        if (light.channel >= StaticShadowChannelCount ||
            light.state > BakeShadowState::Irrelevant ||
            (index > 0 && light.light <= lights[index - 1].light)) {
            return false;
        }

        if (light.state != BakeShadowState::Irrelevant) {
            mask |= 1u << light.channel;
        }
    }

    return true;
}

bool IsValidValue(float value) noexcept {
    return value == BakeShadowNotCovered || (value >= 0.0f && value <= 1.0f);
}

bool IsValid(const BakeShadowUnitData& data) noexcept {
    uint32 mask = 0;
    if (!ReadChannelMask(data.lights.View(), mask)) {
        return false;
    }

    for (uint32 channel = 0; channel < StaticShadowChannelCount; ++channel) {
        const bool isUsed = (mask & (1u << channel)) != 0;
        if (data.channels[channel].Size() != (isUsed ? data.unit.rect.TexelCount() : 0)) {
            return false;
        }

        for (const float value : data.channels[channel]) {
            if (!IsValidValue(value)) {
                return false;
            }
        }
    }

    return true;
}

ErrorCode ReadBody(BakeFileReader& reader, uint32 lightCount, BakeShadowUnitData& out) noexcept {
    const uint32 count = reader.U32();
    if (reader.Failed() || count > lightCount) {
        return ErrorCode::CorruptData;
    }

    if (!out.lights.TryResize(count)) {
        return ErrorCode::OutOfMemory;
    }

    for (BakeShadowLight& light : out.lights) {
        light.light = reader.U32();
        light.channel = reader.U32();
        const uint32 state = reader.U32();
        if (light.light >= lightCount || state > static_cast<uint32>(BakeShadowState::Irrelevant)) {
            return ErrorCode::CorruptData;
        }

        light.state = static_cast<BakeShadowState>(state);
    }

    uint32 expected = 0;
    const uint32 mask = reader.U32();
    if (reader.Failed() || !ReadChannelMask(out.lights.View(), expected) || mask != expected) {
        return ErrorCode::CorruptData;
    }

    for (uint32 channel = 0; channel < StaticShadowChannelCount; ++channel) {
        if ((mask & (1u << channel)) == 0) {
            continue;
        }

        if (!out.channels[channel].TryResize(out.unit.rect.TexelCount())) {
            return ErrorCode::OutOfMemory;
        }

        for (float& value : out.channels[channel]) {
            value = reader.F32();
            if (reader.Failed() || !IsValidValue(value)) {
                return ErrorCode::CorruptData;
            }
        }
    }

    return reader.AtEnd() ? ErrorCode::None : ErrorCode::CorruptData;
}

} // namespace BakeShadowUnitFile_cpp

Result<ContentHash> WriteBakeShadowUnitFile(const BakeUnitFileHeader& header,
                                            const BakeShadowUnitData& data,
                                            Array<uint8>& out) noexcept {
    using namespace BakeShadowUnitFile_cpp;
    if (header.unit != data.unit || header.unit.kind != BakeWorkUnitKind::StaticShadow ||
        !IsValidBakeUnitHeader(header) || !IsValid(data)) {
        return Result<ContentHash>::Failure(ErrorCode::InvalidArgument);
    }

    usize valueCount = 0;
    uint32 mask = 0;
    (void)ReadChannelMask(data.lights.View(), mask);
    for (const Array<float>& values : data.channels) {
        valueCount += values.Size();
    }

    BakeFileWriter body(out.GetAllocator());
    if (auto reserved =
            body.Reserve(BakeShadowCountBytes + data.lights.Size() * BakeShadowLightRecordBytes +
                         valueCount * sizeof(float));
        !reserved) {
        return Result<ContentHash>::Failure(reserved.Error());
    }

    body.U32(static_cast<uint32>(data.lights.Size()));
    for (const BakeShadowLight& light : data.lights) {
        body.U32(light.light);
        body.U32(light.channel);
        body.U32(static_cast<uint32>(light.state));
    }

    body.U32(mask);
    for (const Array<float>& values : data.channels) {
        for (const float value : values) {
            body.F32(value);
        }
    }

    return body.Error() == ErrorCode::None
               ? WriteBakeUnitFrame(BakeUnitPreamble{.header = header}, body.View(), out)
               : Result<ContentHash>::Failure(body.Error());
}

Result<BakeShadowUnitFile> ReadBakeShadowUnitFile(Span<const uint8> bytes, uint32 lightCount,
                                                  Allocator& allocator) noexcept {
    auto preamble = ReadBakeUnitPreamble(bytes);
    if (!preamble) {
        return Result<BakeShadowUnitFile>::Failure(preamble.Error());
    }

    auto body =
        ReadBakeUnitFrame(bytes, BakeWorkUnitKind::StaticShadow,
                          MaxBakeUnitBodyBytes(preamble.Value().header, lightCount), allocator);
    if (!body) {
        return Result<BakeShadowUnitFile>::Failure(body.Error());
    }

    BakeShadowUnitFile out(allocator);
    out.header = body.Value().preamble.header;
    out.hash = body.Value().hash;
    out.data.unit = out.header.unit;
    BakeFileReader reader(body.Value().bytes.View());
    const ErrorCode error = BakeShadowUnitFile_cpp::ReadBody(reader, lightCount, out.data);
    return error == ErrorCode::None
               ? Result<BakeShadowUnitFile>::Success(static_cast<BakeShadowUnitFile&&>(out))
               : Result<BakeShadowUnitFile>::Failure(error);
}

} // namespace rocks::ignis
