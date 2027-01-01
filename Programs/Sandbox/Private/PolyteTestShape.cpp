#include "PolyteTestShape.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <RenderData/RenderMeshPolyte.h>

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
        !heights.TryResize(vertexCount) || !indices.TryReserve(triangles * 3) ||
        !sections.TryReserve(triangles)) {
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
            heights[at] = normals[at].z;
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

bool PolyteTestShape::MakeLeaves(uint32 count, float size) noexcept {
    constexpr uint32 Corners = 4;
    const usize vertexCount = usize{count} * Corners;
    if (!positions.TryResize(vertexCount) || !normals.TryResize(vertexCount) ||
        !tangents.TryResize(vertexCount) || !binormalSigns.TryResize(vertexCount) ||
        !texCoords.TryResize(vertexCount * TexCoordChannels) || !colors.TryResize(vertexCount) ||
        !heights.TryResize(vertexCount) || !indices.TryReserve(usize{count} * 6) ||
        !sections.TryReserve(usize{count} * 2)) {
        return false;
    }

    RandomStream random(count);
    const auto direction = [&random]() noexcept {
        const float z = random.NextFloatInRange(-1.0f, 1.0f);
        const float angle = random.NextFloatInRange(0.0f, 2.0f * math::Pi<float>);
        const float side = math::Sqrt(math::Max(1.0f - z * z, 0.0f));
        return Vec3(side * math::Cos(angle), side * math::Sin(angle), z);
    };
    // 모서리까지 공 안에 든다.
    const float radius = 100.0f - size;
    for (uint32 leaf = 0; leaf < count; ++leaf) {
        // 고른 값 셋 가운데 큰 것은 공 안에 고르게 흩어진 점의 반지름과 분포가 같다.
        const float reach =
            math::Max(math::Max(random.NextFloat01(), random.NextFloat01()), random.NextFloat01());
        const Vec3 center = direction() * (radius * reach);
        const Vec3 normal = direction();
        const Vec3 helper = math::Abs(normal.z) < 0.9f ? Vec3::UnitZ() : Vec3::UnitX();
        const Vec3 side = Cross(helper, normal);
        const Vec3 tangent = side / side.Length();
        const Vec3 up = Cross(normal, tangent);
        const Vec4 color(ByteStep(random.NextFloat01()), ByteStep(random.NextFloat01()), 0.0f,
                         1.0f);
        const uint32 first = leaf * Corners;
        for (uint32 corner = 0; corner < Corners; ++corner) {
            const Vec2 uv(static_cast<float>(corner & 1u), static_cast<float>(corner >> 1u));
            const usize at = usize{first} + corner;
            positions[at] = center + tangent * ((uv.x - 0.5f) * size) + up * ((uv.y - 0.5f) * size);
            normals[at] = normal;
            heights[at] = center.z * 0.01f;
            tangents[at] = tangent;
            binormalSigns[at] = -1.0f;
            texCoords[at] = uv;
            texCoords[vertexCount + at] = uv * 0.5f;
            colors[at] = color;
        }

        // 구처럼 (c − a) × (b − a)가 법선 쪽이다.
        const uint32 corners[6] = {first, first + 2, first + 1, first + 2, first + 3, first + 1};
        for (const uint32 corner : corners) {
            (void)indices.TryPushBack(corner);
        }

        const uint16 section = leaf * 2 < count ? 0 : 1;
        (void)sections.TryPushBack(section);
        (void)sections.TryPushBack(section);
    }

    return true;
}

bool PolyteTestShape::MakeTwoSided(const PolyteTestShape& leaves) noexcept {
    const uint32 count = leaves.VertexCount();
    // 뒷면의 정점은 앞면의 정점 뒤에 같은 차례로 놓인다.
    const usize total = usize{count} * 2;
    const usize influences = leaves.bones.Size();
    if (!positions.TryResize(total) || !normals.TryResize(total) || !tangents.TryResize(total) ||
        !binormalSigns.TryResize(total) || !texCoords.TryResize(total * TexCoordChannels) ||
        !colors.TryResize(total) || !heights.TryResize(total) || !bones.TryResize(influences * 2) ||
        !boneWeights.TryResize(influences * 2) || !indices.TryReserve(leaves.indices.Size() * 2) ||
        !sections.TryReserve(leaves.sections.Size() * 2)) {
        return false;
    }

    for (usize at = 0; at < total; ++at) {
        const usize from = at % count;
        const float side = at < count ? 1.0f : -1.0f;
        positions[at] = leaves.positions[from];
        normals[at] = leaves.normals[from] * side;
        tangents[at] = leaves.tangents[from];
        binormalSigns[at] = leaves.binormalSigns[from] * side;
        colors[at] = leaves.colors[from];
        heights[at] = leaves.heights[from];
        for (usize channel = 0; channel < TexCoordChannels; ++channel) {
            texCoords[channel * total + at] = leaves.texCoords[channel * count + from];
        }
    }

    for (usize at = 0; at < influences * 2; ++at) {
        bones[at] = leaves.bones[at % influences];
        boneWeights[at] = leaves.boneWeights[at % influences];
    }

    for (usize triangle = 0; triangle < leaves.sections.Size(); ++triangle) {
        const uint32* const corners = &leaves.indices[triangle * 3];
        const uint32 both[6] = {corners[0],         corners[1],         corners[2],
                                corners[0] + count, corners[2] + count, corners[1] + count};
        for (const uint32 corner : both) {
            (void)indices.TryPushBack(corner);
        }

        (void)sections.TryPushBack(leaves.sections[triangle]);
        (void)sections.TryPushBack(leaves.sections[triangle]);
    }

    return true;
}

void PolyteTestShape::Shrink(float factor) noexcept {
    for (Vec3& position : positions) {
        position = position * factor;
    }
}

void PolyteTestShape::ScaleFirstTexCoords(const Vec2& scale) noexcept {
    for (Vec2& texCoord : texCoords.View().Left(VertexCount())) {
        texCoord = Vec2(texCoord.x * scale.x, texCoord.y * scale.y);
    }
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
            math::Clamp((heights[vertex] * 0.5f + 0.5f) * Spans, 0.0f, static_cast<float>(Spans));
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

float PolyteTestShape::DisplacementHeight(const Vec2& uv) noexcept {
    constexpr float WavesAround = 6.0f;
    constexpr float WavesDown = 2.0f;
    const float turn = 2.0f * math::Pi<float>;
    return 0.5f + 0.5f * math::Sin(uv.x * WavesAround * turn) * math::Sin(uv.y * WavesDown * turn);
}

bool PolyteTestShape::MakeDisplaced(const PolyteTestShape& coarse, uint32 parts) noexcept {
    const usize triangles = coarse.sections.Size();
    const usize pointsPerTriangle = usize{parts + 1} * (parts + 2) / 2;
    const usize vertexCount = triangles * pointsPerTriangle;
    const usize coarseCount = coarse.VertexCount();
    if (!positions.TryResize(vertexCount) || !normals.TryResize(vertexCount) ||
        !tangents.TryResize(vertexCount) || !binormalSigns.TryResize(vertexCount) ||
        !texCoords.TryResize(vertexCount * TexCoordChannels) || !colors.TryResize(vertexCount) ||
        !indices.TryReserve(triangles * parts * parts * 3) ||
        !sections.TryReserve(triangles * parts * parts)) {
        return false;
    }

    for (usize triangle = 0; triangle < triangles; ++triangle) {
        const uint32 corners[3] = {coarse.indices[triangle * 3], coarse.indices[triangle * 3 + 1],
                                   coarse.indices[triangle * 3 + 2]};
        const uint16 section = coarse.sections[triangle];
        const uint32 first = static_cast<uint32>(triangle * pointsPerTriangle);
        // 줄 row에는 점이 parts − row + 1개 있다.
        uint32 at = first;
        for (uint32 row = 0; row <= parts; ++row) {
            for (uint32 column = 0; column + row <= parts; ++column) {
                const float weights[3] = {static_cast<float>(parts - row - column) /
                                              static_cast<float>(parts),
                                          static_cast<float>(column) / static_cast<float>(parts),
                                          static_cast<float>(row) / static_cast<float>(parts)};
                const auto mix = [&](const auto& values, usize offset) noexcept {
                    return values[offset + corners[0]] * weights[0] +
                           values[offset + corners[1]] * weights[1] +
                           values[offset + corners[2]] * weights[2];
                };
                const Vec3 normal = mix(coarse.normals, 0);
                Vec3 position = mix(coarse.positions, 0);
                for (uint32 channel = 0; channel < TexCoordChannels; ++channel) {
                    texCoords[channel * vertexCount + at] =
                        mix(coarse.texCoords, channel * coarseCount);
                }

                if (section == 0) {
                    const float height = DisplacementHeight(texCoords[at]);
                    position += normal * ((height - DisplacementCenter) * DisplacementMagnitude);
                }

                positions[at] = position;
                normals[at] = normal.TryNormalize().Value();
                tangents[at] = mix(coarse.tangents, 0).TryNormalize().Value();
                binormalSigns[at] = coarse.binormalSigns[corners[0]];
                colors[at] = mix(coarse.colors, 0);
                ++at;
            }
        }

        uint32 start = first;
        for (uint32 row = 0; row < parts; ++row) {
            const uint32 next = start + parts - row + 1;
            for (uint32 column = 0; column + row < parts; ++column) {
                const uint32 point = start + column;
                const uint32 above = next + column;
                const uint32 pair[6] = {point, point + 1, above, point + 1, above + 1, above};
                // 줄의 마지막 칸에는 삼각형이 하나다.
                const uint32 count = column + row + 1 < parts ? 6 : 3;
                for (uint32 corner = 0; corner < count; ++corner) {
                    (void)indices.TryPushBack(pair[corner]);
                }

                for (uint32 made = 0; made < count / 3; ++made) {
                    (void)sections.TryPushBack(section);
                }
            }

            start = next;
        }
    }

    return true;
}

bool PolyteTestShape::MeasureUvDensities(Array<float>& densities) const noexcept {
    if (!densities.TryResize(usize{SectionCount} * render::RenderMeshPolyteUvChannels)) {
        return false;
    }

    for (float& density : densities) {
        density = 0.0f;
    }

    const usize count = VertexCount();
    for (uint32 section = 0; section < SectionCount; ++section) {
        for (uint32 channel = 0; channel < TexCoordChannels; ++channel) {
            double area = 0.0;
            double uvArea = 0.0;
            for (usize triangle = 0; triangle < sections.Size(); ++triangle) {
                if (sections[triangle] != section) {
                    continue;
                }

                const uint32 a = indices[triangle * 3];
                const uint32 b = indices[triangle * 3 + 1];
                const uint32 c = indices[triangle * 3 + 2];
                area += static_cast<double>(
                    Cross(positions[b] - positions[a], positions[c] - positions[a]).Length());
                const usize start = channel * count;
                const Vec2 across = texCoords[start + b] - texCoords[start + a];
                const Vec2 down = texCoords[start + c] - texCoords[start + a];
                uvArea += static_cast<double>(math::Abs(across.x * down.y - across.y * down.x));
            }

            if (uvArea > 0.0) {
                densities[usize{section} * render::RenderMeshPolyteUvChannels + channel] =
                    static_cast<float>(math::Sqrt(area / uvArea));
            }
        }
    }

    return true;
}

} // namespace sandbox
