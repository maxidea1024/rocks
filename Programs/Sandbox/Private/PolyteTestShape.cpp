#include "PolyteTestShape.h"

#include <Core/Math/MathUtility.h>

namespace sandbox {

using namespace rocks;

namespace {

float ByteStep(float value) noexcept {
    return math::Round(value * 255.0f) / 255.0f;
}

} // namespace

bool PolyteTestShape::MakeSphere(uint32 rings, uint32 slices) noexcept {
    const uint32 stride = slices + 1;
    const usize vertexCount = usize{rings + 1} * stride;
    const usize triangles = usize{rings} * slices * 2;
    if (!positions.TryResize(vertexCount) || !normals.TryResize(vertexCount) ||
        !tangents.TryResize(vertexCount) || !binormalSigns.TryResize(vertexCount) ||
        !texCoords.TryResize(vertexCount * TexCoordChannels) || !colors.TryResize(vertexCount) ||
        !indices.TryReserve(triangles * 3) || !sections.TryReserve(triangles)) {
        return false;
    }

    for (uint32 ring = 0; ring <= rings; ++ring) {
        const float down = static_cast<float>(ring) / static_cast<float>(rings);
        const float polar = math::Pi<float> * down;
        for (uint32 slice = 0; slice <= slices; ++slice) {
            // 끝 정점이 첫 정점과 같은 자리에 놓인다.
            const float around = 2.0f * math::Pi<float> * static_cast<float>(slice % slices) /
                                 static_cast<float>(slices);
            const float width = math::Sin(polar);
            const usize at = usize{ring} * stride + slice;
            normals[at] =
                Vec3(math::Cos(around) * width, math::Sin(around) * width, math::Cos(polar));
            positions[at] = normals[at] * 100.0f;
            tangents[at] = Vec3(-math::Sin(around), math::Cos(around), 0.0f);
            binormalSigns[at] = -1.0f;
            texCoords[at] = Vec2(static_cast<float>(slice) / static_cast<float>(slices), down);
            texCoords[vertexCount + at] = Vec2(0.25f + down * 0.5f, 0.5f + normals[at].x * 0.5f);
            colors[at] = Vec4(ByteStep(0.5f + normals[at].y * 0.5f), ByteStep(down), 0.0f, 1.0f);
        }
    }

    for (uint32 ring = 0; ring < rings; ++ring) {
        for (uint32 slice = 0; slice < slices; ++slice) {
            const uint32 at = ring * stride + slice;
            // UE처럼 (c − a) × (b − a)가 바깥쪽이다.
            const uint32 corners[6] = {at,     at + 1,          at + stride,
                                       at + 1, at + stride + 1, at + stride};
            for (const uint32 corner : corners) {
                (void)indices.TryPushBack(corner);
            }

            const uint16 section = ring * 2 < rings ? 0 : 1;
            (void)sections.TryPushBack(section);
            (void)sections.TryPushBack(section);
        }
    }

    return true;
}

bool PolyteTestShape::AddBones() noexcept {
    const usize influences = positions.Size() * InfluencesPerVertex;
    if (!bones.TryResize(influences) || !boneWeights.TryResize(influences)) {
        return false;
    }

    constexpr uint32 Spans = BoneCount - (InfluencesPerVertex - 1);
    constexpr uint16 WeightSum = 255;
    for (usize vertex = 0; vertex < positions.Size(); ++vertex) {
        const float place =
            math::Clamp((normals[vertex].z * 0.5f + 0.5f) * Spans, 0.0f, static_cast<float>(Spans));
        const uint32 span = math::Min(static_cast<uint32>(place), Spans - 1u);
        const float t = place - static_cast<float>(span);
        const float left = 1.0f - t;
        // 3차 B-spline의 네 값이다. 합은 1이다.
        const float weights[InfluencesPerVertex] = {
            left * left * left / 6.0f, (3.0f * t * t * t - 6.0f * t * t + 4.0f) / 6.0f,
            (3.0f * left * left * left - 6.0f * left * left + 4.0f) / 6.0f, t * t * t / 6.0f};
        uint16 used = 0;
        uint32 largest = 0;
        for (uint32 index = 0; index < InfluencesPerVertex; ++index) {
            const usize at = vertex * InfluencesPerVertex + index;
            bones[at] = static_cast<uint16>(span + index);
            boneWeights[at] = static_cast<uint16>(weights[index] * WeightSum);
            used = static_cast<uint16>(used + boneWeights[at]);
            largest = weights[index] > weights[largest] ? index : largest;
        }

        uint16& rest = boneWeights[vertex * InfluencesPerVertex + largest];
        rest = static_cast<uint16>(rest + WeightSum - used);
    }

    return true;
}

} // namespace sandbox
