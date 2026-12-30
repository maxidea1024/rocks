#include <Renderer/HeterogeneousVolumeAvsm.h>

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <Platform/PlatformMath.h>
#include <string.h>

// AVSM CPU 참조다(Docs/Design/Renderer 47.5e절 HV6b — 셰이더 식 그대로).

namespace rocks::render {

namespace {

using platform::PlatformMath;

// UE MaxHalfFloat(X 고정 소수 배율)다.
constexpr float AvsmFixedScale = 65504.0f;
constexpr uint32 AvsmPixelOffsetMask = 0x3FFFFFFu;
constexpr uint32 AvsmSampleCountMask = 0x3Fu;

uint32 FloatBits(float value) noexcept {
    uint32 bits = 0;
    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

float BitsFloat(uint32 bits) noexcept {
    float value = 0.0f;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

uint32 HalfBits(float value) noexcept {
    return Float16::FromFloat(value).bits;
}

float HalfValue(uint32 bits) noexcept {
    return Float16::FromBits(static_cast<uint16>(bits & 0xFFFFu)).ToFloat();
}

uint32 Align4(uint32 value) noexcept {
    return (value + 3u) & ~3u;
}

// 노드 쓰기(번호가 list 밖이면 쓰지 않는다 — 셰이더도 같은 판정)다.
bool InList(const HeterogeneousVolumeAvsmList& list, uint32 index) noexcept {
    return index < list.maxSampleCount && index < HeterogeneousVolumeAvsmMaxSampleCount;
}

void SetSample(HeterogeneousVolumeAvsmList& list, uint32 index,
               HeterogeneousVolumeAvsmSample sample) noexcept {
    if (!InList(list, index)) {
        return;
    }

    list.nodes[2 * index] = FloatBits(sample.x);
    list.nodes[2 * index + 1] =
        (list.nodes[2 * index + 1] & 0xFFFFu) | (HalfBits(sample.tau) << 16);
}

void SetPrev(HeterogeneousVolumeAvsmList& list, uint32 index, uint32 prev) noexcept {
    if (!InList(list, index)) {
        return;
    }

    uint32& packed = list.nodes[2 * index + 1];
    packed = (packed & 0xFFFF00FFu) | ((prev & HeterogeneousVolumeAvsmNull) << 8);
}

void SetNext(HeterogeneousVolumeAvsmList& list, uint32 index, uint32 next) noexcept {
    if (!InList(list, index)) {
        return;
    }

    uint32& packed = list.nodes[2 * index + 1];
    packed = (packed & 0xFFFFFF00u) | (next & HeterogeneousVolumeAvsmNull);
}

// 노드 j를 빼고 그 자리에 표본을 prevPtr·nextPtr 사이로 넣는다(UE ReplaceSample).
void ReplaceSample(HeterogeneousVolumeAvsmList& list, uint32 index,
                   HeterogeneousVolumeAvsmSample sample, uint32 prevPtr, uint32 nextPtr) noexcept {
    const uint32 prev = HeterogeneousVolumeAvsmNodePrev(list, index);
    const uint32 next = HeterogeneousVolumeAvsmNodeNext(list, index);
    SetNext(list, prev, next);
    SetPrev(list, next, prev);
    SetSample(list, index, sample);
    SetPrev(list, index, prevPtr);
    SetNext(list, index, nextPtr);
    SetPrev(list, nextPtr, index);
    SetNext(list, prevPtr, index);
}

HeterogeneousVolumeAvsmSample SampleAt(Span<const uint32> samples, usize at,
                                       const HeterogeneousVolumeAvsmIndirection& ind) noexcept {
    return at < samples.Size() ? UnpackHeterogeneousVolumeAvsmSample(samples[at], ind)
                               : HeterogeneousVolumeAvsmSample{};
}

} // namespace

HeterogeneousVolumeAvsmSample
HeterogeneousVolumeAvsmNodeSample(const HeterogeneousVolumeAvsmList& list, uint32 index) noexcept {
    if (!InList(list, index)) {
        return HeterogeneousVolumeAvsmSample{};
    }

    return HeterogeneousVolumeAvsmSample{BitsFloat(list.nodes[2 * index]),
                                         HalfValue(list.nodes[2 * index + 1] >> 16)};
}

uint32 HeterogeneousVolumeAvsmNodePrev(const HeterogeneousVolumeAvsmList& list,
                                       uint32 index) noexcept {
    return InList(list, index) ? (list.nodes[2 * index + 1] >> 8) & HeterogeneousVolumeAvsmNull
                               : HeterogeneousVolumeAvsmNull;
}

uint32 HeterogeneousVolumeAvsmNodeNext(const HeterogeneousVolumeAvsmList& list,
                                       uint32 index) noexcept {
    return InList(list, index) ? list.nodes[2 * index + 1] & HeterogeneousVolumeAvsmNull
                               : HeterogeneousVolumeAvsmNull;
}

void HeterogeneousVolumeAvsmAddSample(HeterogeneousVolumeAvsmList& list,
                                      HeterogeneousVolumeAvsmSample sample, uint32& prev,
                                      uint32& index) noexcept {
    SetSample(list, index, sample);
    SetPrev(list, index, prev);
    SetNext(list, index, index + 1);
    prev = index;
    index = index + 1;
}

uint32 HeterogeneousVolumeAvsmLowestErrorIndex(const HeterogeneousVolumeAvsmList& list) noexcept {
    uint32 lowestIndex = 0;
    float lowest = 1.0e6f;
    for (uint32 index = 1; index + 1 < list.maxSampleCount; ++index) {
        const HeterogeneousVolumeAvsmSample a =
            HeterogeneousVolumeAvsmNodeSample(list, HeterogeneousVolumeAvsmNodePrev(list, index));
        const HeterogeneousVolumeAvsmSample b = HeterogeneousVolumeAvsmNodeSample(list, index);
        const HeterogeneousVolumeAvsmSample c =
            HeterogeneousVolumeAvsmNodeSample(list, HeterogeneousVolumeAvsmNodeNext(list, index));
        const float error =
            math::Abs((c.x - a.x) * (c.tau - b.tau) - (c.x - b.x) * (c.tau - a.tau));
        if (error < lowest) {
            lowest = error;
            lowestIndex = index;
        }
    }

    return lowestIndex;
}

void HeterogeneousVolumeAvsmAddOrReplaceSample(HeterogeneousVolumeAvsmList& list,
                                               HeterogeneousVolumeAvsmSample sample,
                                               bool compression, uint32& prev,
                                               uint32& index) noexcept {
    const uint32 last = list.maxSampleCount - 1;
    if (index < last) {
        HeterogeneousVolumeAvsmAddSample(list, sample, prev, index);
        return;
    }

    if (compression) {
        // 가짜 표본을 마지막 자리에 두고 오차를 잰다(UE 그대로).
        SetSample(list, last, sample);
        SetNext(list, prev, last);
        SetPrev(list, last, prev);
        const uint32 lowest = HeterogeneousVolumeAvsmLowestErrorIndex(list);
        if (lowest > 0) {
            if (lowest == prev) {
                SetSample(list, prev, sample);
            } else {
                ReplaceSample(list, lowest, sample, prev, last);
            }

            prev = lowest;
        }

        return;
    }

    SetSample(list, last, sample);
    SetPrev(list, last, prev);
    prev = last;
}

void HeterogeneousVolumeAvsmFinish(HeterogeneousVolumeAvsmList& list,
                                   HeterogeneousVolumeAvsmSample last, uint32 prev,
                                   uint32 index) noexcept {
    if (prev != HeterogeneousVolumeAvsmNull) {
        SetNext(list, prev, index);
    }

    SetSample(list, index, last);
    SetPrev(list, index, prev);
    SetNext(list, index, HeterogeneousVolumeAvsmNull);
}

void HeterogeneousVolumeAvsmEmpty(HeterogeneousVolumeAvsmList& list) noexcept {
    SetSample(list, 0, HeterogeneousVolumeAvsmSample{0.0f, 1.0f});
    SetPrev(list, 0, HeterogeneousVolumeAvsmNull);
    SetNext(list, 0, HeterogeneousVolumeAvsmNull);
}

void HeterogeneousVolumeAvsmCombine(const HeterogeneousVolumeAvsmList& a,
                                    const HeterogeneousVolumeAvsmList& b, bool compression,
                                    HeterogeneousVolumeAvsmList& out) noexcept {
    out.maxSampleCount = a.maxSampleCount;
    uint32 prev = HeterogeneousVolumeAvsmNull;
    uint32 index = 0;
    float transmittance0 = 1.0f;
    float transmittance1 = 1.0f;
    uint32 at0 = 0;
    uint32 at1 = 0;
    // 노드 수만큼만 걷는다(깨진 list에서 끝나지 않는 일을 막는다 — 정상 list는 그 안에 끝난다).
    int32 guard = static_cast<int32>(2 * HeterogeneousVolumeAvsmMaxSampleCount);
    while (at0 != HeterogeneousVolumeAvsmNull && at1 != HeterogeneousVolumeAvsmNull &&
           guard-- > 0) {
        const HeterogeneousVolumeAvsmSample d0 = HeterogeneousVolumeAvsmNodeSample(a, at0);
        const HeterogeneousVolumeAvsmSample d1 = HeterogeneousVolumeAvsmNodeSample(b, at1);
        HeterogeneousVolumeAvsmSample inserted;
        if (d0.x < d1.x) {
            inserted = d0;
            inserted.tau *= transmittance1;
            transmittance0 = d0.tau;
            at0 = HeterogeneousVolumeAvsmNodeNext(a, at0);
        } else {
            inserted = d1;
            inserted.tau *= transmittance0;
            transmittance1 = d1.tau;
            at1 = HeterogeneousVolumeAvsmNodeNext(b, at1);
        }

        HeterogeneousVolumeAvsmAddOrReplaceSample(out, inserted, compression, prev, index);
    }

    while (at0 != HeterogeneousVolumeAvsmNull && guard-- > 0) {
        HeterogeneousVolumeAvsmSample inserted = HeterogeneousVolumeAvsmNodeSample(a, at0);
        inserted.tau *= transmittance1;
        at0 = HeterogeneousVolumeAvsmNodeNext(a, at0);
        HeterogeneousVolumeAvsmAddOrReplaceSample(out, inserted, compression, prev, index);
    }

    while (at1 != HeterogeneousVolumeAvsmNull && guard-- > 0) {
        HeterogeneousVolumeAvsmSample inserted = HeterogeneousVolumeAvsmNodeSample(b, at1);
        inserted.tau *= transmittance0;
        at1 = HeterogeneousVolumeAvsmNodeNext(b, at1);
        HeterogeneousVolumeAvsmAddOrReplaceSample(out, inserted, compression, prev, index);
    }

    if (prev != HeterogeneousVolumeAvsmNull) {
        SetNext(out, prev, HeterogeneousVolumeAvsmNull);
    }
}

void PackHeterogeneousVolumeAvsmIndirection(const HeterogeneousVolumeAvsmIndirection& indirection,
                                            uint32 (&out)[4]) noexcept {
    out[0] = ((indirection.pixelOffset & AvsmPixelOffsetMask) << 6) |
             (static_cast<uint32>(indirection.sampleCount) & AvsmSampleCountMask);
    out[1] = FloatBits(indirection.beginX);
    out[2] = FloatBits(indirection.endX);
    out[3] = 0;
}

HeterogeneousVolumeAvsmIndirection
UnpackHeterogeneousVolumeAvsmIndirection(const uint32 (&packed)[4]) noexcept {
    HeterogeneousVolumeAvsmIndirection indirection;
    indirection.pixelOffset = (packed[0] >> 6) & AvsmPixelOffsetMask;
    indirection.sampleCount = static_cast<int32>(packed[0] & AvsmSampleCountMask);
    indirection.beginX = BitsFloat(packed[1]);
    indirection.endX = BitsFloat(packed[2]);
    return indirection;
}

uint32
PackHeterogeneousVolumeAvsmSample(HeterogeneousVolumeAvsmSample sample,
                                  const HeterogeneousVolumeAvsmIndirection& indirection) noexcept {
    const float extent = indirection.endX - indirection.beginX;
    // 구간 0이면 정규화 0이다(UE saturate(NaN) = 0 — 47.5e절 결정).
    const float normalized = extent != 0.0f ? (sample.x - indirection.beginX) / extent : 0.0f;
    const uint32 fixed = static_cast<uint32>(math::Clamp(normalized, 0.0f, 1.0f) * AvsmFixedScale);
    return fixed | (HalfBits(sample.tau) << 16);
}

HeterogeneousVolumeAvsmSample UnpackHeterogeneousVolumeAvsmSample(
    uint32 packed, const HeterogeneousVolumeAvsmIndirection& indirection) noexcept {
    const float extent = indirection.endX - indirection.beginX;
    const float normalized = static_cast<float>(packed & 0xFFFFu) / AvsmFixedScale;
    return HeterogeneousVolumeAvsmSample{
        math::Clamp(normalized, 0.0f, 1.0f) * extent + indirection.beginX, HalfValue(packed >> 16)};
}

uint32 HeterogeneousVolumeAvsmSampleStride(uint32 maxSampleCount) noexcept {
    return Align4((maxSampleCount + 3u) / 4u) + Align4(maxSampleCount);
}

void HeterogeneousVolumeAvsmCompress(const HeterogeneousVolumeAvsmList& list, uint32 pixelOffset,
                                     uint32 (&indirection)[4], Span<uint32> samples) noexcept {
    const HeterogeneousVolumeAvsmSample begin = HeterogeneousVolumeAvsmNodeSample(list, 0);
    HeterogeneousVolumeAvsmSample end = begin;
    uint32 next = HeterogeneousVolumeAvsmNodeNext(list, 0);
    uint32 count = next == HeterogeneousVolumeAvsmNull ? 0u : 1u;
    while (next != HeterogeneousVolumeAvsmNull && count <= list.maxSampleCount) {
        ++count;
        end = HeterogeneousVolumeAvsmNodeSample(list, next);
        next = HeterogeneousVolumeAvsmNodeNext(list, next);
    }

    const uint32 top = Align4(count) >> 2;
    HeterogeneousVolumeAvsmIndirection unpacked;
    unpacked.pixelOffset = pixelOffset;
    unpacked.sampleCount = static_cast<int32>(count);
    unpacked.beginX = begin.x;
    unpacked.endX = end.x;
    PackHeterogeneousVolumeAvsmIndirection(unpacked, indirection);
    const usize topOffset = pixelOffset;
    const usize bottomOffset = static_cast<usize>(pixelOffset) + Align4(top);
    const auto write = [&](usize at, HeterogeneousVolumeAvsmSample sample) noexcept {
        if (at < samples.Size()) {
            samples[at] = PackHeterogeneousVolumeAvsmSample(sample, unpacked);
        }
    };
    HeterogeneousVolumeAvsmSample shadow{0.0f, 1.0f};
    uint32 at = 0;
    for (uint32 index = 0; index < count; ++index) {
        shadow = HeterogeneousVolumeAvsmNodeSample(list, at);
        at = HeterogeneousVolumeAvsmNodeNext(list, at);
        write(bottomOffset + (index > 0 ? index - 1 : 0), shadow);
        if (index % 4 == 0) {
            write(topOffset + index / 4, shadow);
        }
    }

    for (uint32 index = count > 0 ? count - 1 : 0; index < Align4(count); ++index) {
        write(bottomOffset + index, shadow);
    }

    for (uint32 index = top; index < Align4(top); ++index) {
        write(topOffset + index, shadow);
    }
}

void ConvertHeterogeneousVolumeBeerToAvsm(const HeterogeneousVolumeBeerTexel& texel,
                                          uint32 pixelOffset, uint32 (&indirection)[4],
                                          Span<uint32> samples) noexcept {
    HeterogeneousVolumeAvsmIndirection unpacked;
    unpacked.pixelOffset = pixelOffset;
    unpacked.sampleCount = static_cast<int32>(HeterogeneousVolumeBeerCameraSampleCount);
    unpacked.beginX = texel.t0;
    unpacked.endX = texel.t1;
    PackHeterogeneousVolumeAvsmIndirection(unpacked, indirection);
    const uint32 first = PackHeterogeneousVolumeAvsmSample({texel.t0, texel.tau0}, unpacked);
    const uint32 last = PackHeterogeneousVolumeAvsmSample({texel.t1, texel.tau1}, unpacked);
    const uint32 stride =
        HeterogeneousVolumeAvsmSampleStride(HeterogeneousVolumeBeerCameraSampleCount);
    for (uint32 index = 0; index < stride; ++index) {
        const usize at = static_cast<usize>(pixelOffset) + index;
        if (at < samples.Size()) {
            samples[at] = index == 0 ? first : last;
        }
    }
}

Vector4<double> HeterogeneousVolumeTranslucentFog(const Vector4<double>& fog, const Vec3d& radiance,
                                                  double radianceAlpha,
                                                  double transmittance) noexcept {
    // UE SafeRcp(0) = 0이다.
    const double opacity = 1.0 - radianceAlpha;
    const double weight =
        math::Clamp((1.0 - transmittance) * (opacity != 0.0 ? 1.0 / opacity : 0.0), 0.0, 1.0);
    return Vector4<double>(radiance.x * weight + fog.x * transmittance,
                           radiance.y * weight + fog.y * transmittance,
                           radiance.z * weight + fog.z * transmittance, fog.w * transmittance);
}

float HeterogeneousVolumeAvsmInterpolate(HeterogeneousVolumeAvsmSample a,
                                         HeterogeneousVolumeAvsmSample b, float z) noexcept {
    if (a.tau <= 0.0f) {
        return 0.0f;
    }

    const float deltaX = math::Max(b.x - a.x, 0.0f);
    const float x = math::Clamp(z - a.x, 0.0f, deltaX);
    if (deltaX <= 0.0f) {
        return math::Clamp(a.tau, 0.0f, 1.0f);
    }

    if (b.tau <= 0.0f) {
        return x > 0.0f ? 0.0f : math::Clamp(a.tau, 0.0f, 1.0f);
    }

    const float sigma = -PlatformMath::Log(b.tau / a.tau) / deltaX;
    return math::Clamp(a.tau * PlatformMath::Exp(-x * sigma), 0.0f, 1.0f);
}

float HeterogeneousVolumeAvsmSampleBinary(const uint32 (&indirection)[4],
                                          Span<const uint32> samples, float z) noexcept {
    const HeterogeneousVolumeAvsmIndirection ind =
        UnpackHeterogeneousVolumeAvsmIndirection(indirection);
    if (z < ind.beginX) {
        return 1.0f;
    }

    HeterogeneousVolumeAvsmSample shadow[2] = {{0.0f, 1.0f}, {0.0f, 1.0f}};
    const int32 count = ind.sampleCount;
    const uint32 top = Align4(static_cast<uint32>(count)) >> 2;
    if (top > 0) {
        const usize bottom = static_cast<usize>(ind.pixelOffset) + Align4(top);
        if (z >= ind.endX) {
            return SampleAt(samples, bottom + static_cast<usize>(count - 1), ind).tau;
        }

        shadow[0] = SampleAt(samples, ind.pixelOffset, ind);
        int32 low = -1;
        int32 high = count - 1;
        while (high - low > 1) {
            const int32 middle = (low + high + 1) / 2;
            const HeterogeneousVolumeAvsmSample sample =
                SampleAt(samples, bottom + static_cast<usize>(middle), ind);
            if (z < sample.x) {
                high = middle;
                shadow[1] = sample;
            } else {
                low = middle;
                shadow[0] = sample;
            }
        }
    }

    return HeterogeneousVolumeAvsmInterpolate(shadow[0], shadow[1], z);
}

float HeterogeneousVolumeAvsmSampleVectorized(const uint32 (&indirection)[4],
                                              Span<const uint32> samples, float z) noexcept {
    const HeterogeneousVolumeAvsmIndirection ind =
        UnpackHeterogeneousVolumeAvsmIndirection(indirection);
    if (z < ind.beginX) {
        return 1.0f;
    }

    HeterogeneousVolumeAvsmSample shadow[2] = {{0.0f, 1.0f}, {0.0f, 1.0f}};
    const int32 count = ind.sampleCount;
    const int32 top = static_cast<int32>(Align4(static_cast<uint32>(count)) >> 2);
    int32 topIndex = 0;
    const usize bottom = static_cast<usize>(ind.pixelOffset) + Align4(static_cast<uint32>(top));
    if (top > 0) {
        if (z >= ind.endX) {
            return SampleAt(samples, bottom + static_cast<usize>(count - 1), ind).tau;
        }

        HeterogeneousVolumeAvsmSample four[4];
        int32 local = 0;
        for (int32 lane = 0; lane < 4; ++lane) {
            four[lane] = SampleAt(samples, static_cast<usize>(ind.pixelOffset) + lane, ind);
            local += z > four[lane].x ? 1 : 0;
        }

        shadow[0] = four[math::Max(local - 1, 0)];
        shadow[1] = four[math::Min(local, 3)];
        topIndex = math::Min(local, top);
    }

    if (top > 0) {
        const usize base = static_cast<usize>(math::Max((topIndex - 1) * 4, 0));
        HeterogeneousVolumeAvsmSample four[4];
        int32 index = 0;
        for (int32 lane = 0; lane < 4; ++lane) {
            four[lane] = SampleAt(samples, bottom + base + static_cast<usize>(lane), ind);
            index += z > four[lane].x ? 1 : 0;
        }

        if (index > 0) {
            shadow[0] = four[index - 1];
        }

        shadow[1] = four[math::Min(index, 3)];
    }

    return HeterogeneousVolumeAvsmInterpolate(shadow[0], shadow[1], z);
}

float SampleHeterogeneousVolumeAvsmReference(const HeterogeneousVolumeShadowMapSetup& setup,
                                             Span<const uint32> indirection,
                                             Span<const uint32> samples,
                                             const Vec3d& translated) noexcept {
    if (setup.faceCount == 0 || setup.resolution <= 0) {
        return 1.0f;
    }

    const HeterogeneousVolumeShadowFaceChoice choice =
        ChooseHeterogeneousVolumeShadowFaces(setup, translated);
    const int32 r = setup.resolution;
    const usize pixels = static_cast<usize>(r) * static_cast<usize>(r);
    float values[2] = {1.0f, 1.0f};
    for (uint32 pick = 0; pick < 2; ++pick) {
        const uint32 faceIndex = choice.faces[pick];
        const HeterogeneousVolumeShadowFace& face = setup.faces[faceIndex];
        const Vec4d q = face.translatedWorldToShadow.TransformVector4(Vec4d::Point(translated));
        if (!(q.w > 0.0)) {
            continue;
        }

        const Vec3d s(q.x / q.w, q.y / q.w, q.z / q.w);
        // UE 판정 그대로(논리합 — 47.5e절 HV6b)다.
        if (!((s.x > 0.0 && s.y > 0.0 && s.z > 0.0) || (s.x < 1.0 && s.y < 1.0))) {
            continue;
        }

        const double cx = math::Clamp(s.x * r - 0.5, 0.0, static_cast<double>(r - 1));
        const double cy = math::Clamp(s.y * r - 0.5, 0.0, static_cast<double>(r - 1));
        double shadowZ = (translated - face.translatedOrigin).Length();
        if (setup.directional) {
            shadowZ =
                Dot(Vec3d(face.plane.x, face.plane.y, face.plane.z), translated) + face.plane.w;
        }

        const int32 baseX = static_cast<int32>(cx);
        const int32 baseY = static_cast<int32>(cy);
        float taps[4];
        for (uint32 corner = 0; corner < 4; ++corner) {
            const int32 x = math::Clamp(baseX + static_cast<int32>(corner & 1u), 0, r - 1);
            const int32 y = math::Clamp(baseY + static_cast<int32>(corner >> 1), 0, r - 1);
            const usize linear = faceIndex * pixels + static_cast<usize>(y) * r + x;
            uint32 packed[4] = {0, 0, 0, 0};
            for (usize lane = 0; lane < 4; ++lane) {
                const usize at = linear * 4 + lane;
                packed[lane] = at < indirection.Size() ? indirection[at] : 0u;
            }

            taps[corner] =
                HeterogeneousVolumeAvsmSampleBinary(packed, samples, static_cast<float>(shadowZ));
        }

        const double wx = cx - PlatformMath::Floor(cx);
        const double wy = cy - PlatformMath::Floor(cy);
        const double top = taps[0] + (taps[1] - taps[0]) * wx;
        const double bottom = taps[2] + (taps[3] - taps[2]) * wx;
        values[pick] = static_cast<float>(top + (bottom - top) * wy);
    }

    return static_cast<float>((1.0 - choice.alpha) * values[0] + choice.alpha * values[1]);
}

} // namespace rocks::render
