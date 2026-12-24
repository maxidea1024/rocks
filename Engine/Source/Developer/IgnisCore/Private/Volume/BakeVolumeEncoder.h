#pragma once

#include <Core/Containers/Array.h>
#include <IgnisCore/Volume/BakeVolumeField.h>
#include <IgnisCore/Volume/BakedVolume.h>

#include "ForEachSlice.h"

namespace rocks::ignis {

// 채우고 거둔 표본에서 저장할 벽돌 texel 5³을 만든다(Docs/Design/Ignis 14.18.7절 5·6). 벽돌이
// 맞닿은 면과 변과 꼭짓점의 양쪽에서 화면에 나오는 값이 같다.
class BakeVolumeEncoder {
public:
    // out의 hasSkyLayer는 채워져 있어야 한다.
    BakeVolumeEncoder(const BakeVolumeField& field, BakeWorkSplitter& splitter,
                      BakedVolume& out) noexcept
        : field_(&field), splitter_(&splitter), out_(&out), slots_(field.GetAllocator()) {
    }

    // out의 벽돌과 texel을 채운다.
    //
    // 실패: OutOfMemory, Cancelled.
    ErrorCode Encode() noexcept;

private:
    // 자리 at에 닿는, step보다 거친 벽돌 가운데 가장 거친 것이다. 없으면 NoBrick이다.
    uint32 FindCoarser(uint32 step, const IntVec3& at) const noexcept;
    // 간격이 단계 step인 texel의 값이다. 자리와 단계와 더 거친 벽돌만으로 정해져 맞닿은 같은 단계의
    // 벽돌이 같은 값을 갖는다.
    VolumeLightmapTexel TexelAt(uint32 step, const IntVec3& at) const noexcept;
    // 이미 만든 벽돌의 texel을 자리 at에서 거른 값이다.
    VolumeLightmapTexel FilterStored(uint32 brick, const IntVec3& at) const noexcept;

    const BakeVolumeField* field_;
    BakeWorkSplitter* splitter_;
    BakedVolume* out_;
    // 표본 벽돌마다 out의 벽돌 번호다. 뺀 벽돌은 NoBrick이다.
    Array<uint32> slots_;
};

} // namespace rocks::ignis
