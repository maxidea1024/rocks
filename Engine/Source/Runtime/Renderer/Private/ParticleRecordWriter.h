#pragma once

#include <Base/Types.h>
#include <Platform/Memory.h>
#include <RenderData/RenderParticles.h>

// 입자 묶음 레코드(particleData의 dword)를 쓰고 값 범위를 검사하는 공통 함수다(Docs/Design/Renderer
// 53.13절 FU13). sprite·ribbon 레코드가 함께 쓴다.
namespace rocks::render::particle_records {

inline constexpr uint32 WordsPerElement = 4;

inline uint32 FloatWord(float value) noexcept {
    return platform::BitCast<uint32>(value);
}

// 레코드의 uint4 한 칸을 쓴다.
inline void WriteFloat4(uint32* record, uint32 slot, float x, float y, float z, float w) noexcept {
    uint32* const out = record + slot * WordsPerElement;
    out[0] = FloatWord(x);
    out[1] = FloatWord(y);
    out[2] = FloatWord(z);
    out[3] = FloatWord(w);
}

// first부터 stride 간격 성분 components개를 count개 입자가 읽을 때 size 안에 있는가다.
inline bool RangeFits(uint32 first, uint32 stride, uint32 offset, uint32 components, uint32 count,
                      usize size) noexcept {
    const uint64 last = static_cast<uint64>(first) +
                        (static_cast<uint64>(offset) + components - 1u) * stride + count - 1u;
    return last < size;
}

// 속성 하나가 값 배열 안에 있는가다(없으면 참).
inline bool AttributeFits(const RenderParticleBatch& batch, uint32 offset, uint32 components,
                          usize floatCount, usize halfCount) noexcept {
    if (offset == RenderParticleNoAttribute) {
        return true;
    }

    const bool half = (offset & RenderParticleHalfAttribute) != 0;
    const uint32 element = offset & ~RenderParticleHalfAttribute;
    return half ? RangeFits(batch.firstHalf, batch.halfStride, element, components, batch.count,
                            halfCount)
                : RangeFits(batch.firstValue, batch.floatStride, element, components, batch.count,
                            floatCount);
}

// particleData 안 값 배열의 시작 dword다.
struct ValueStarts {
    uint32 floats = 0;
    uint32 halves = 0;
};

// 레코드 첫 칸(값 구간)이다. 모든 모양이 같다.
inline void WriteValueRange(uint32* record, const RenderParticleBatch& batch,
                            const ValueStarts& starts) noexcept {
    record[0] = starts.floats + batch.firstValue;
    record[1] = batch.floatStride;
    record[2] = starts.halves * 2u + batch.firstHalf;
    record[3] = batch.halfStride;
}

} // namespace rocks::render::particle_records
