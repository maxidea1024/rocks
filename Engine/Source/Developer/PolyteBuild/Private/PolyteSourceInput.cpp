#include "PolyteSourceInput.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>

namespace rocks::polyte_build {

namespace {

namespace polyte_source_input {

// 번호로 쓸 수 없는 값이다.
constexpr uint32 MaxCount = NumericLimits<uint32>::Max();

template <class T>
bool AllFinite(Span<const T> values) noexcept {
    const auto* const numbers = reinterpret_cast<const float*>(values.Data());
    for (usize index = 0; index < values.Size() * (sizeof(T) / sizeof(float)); ++index) {
        if (!math::IsFinite(numbers[index])) {
            return false;
        }
    }

    return true;
}

} // namespace polyte_source_input

} // namespace

bool ValidSource(const PolyteSourceVertices& source, Span<const uint32> indices,
                 Span<const uint16> triangleSections, bool tangents) noexcept {
    using namespace polyte_source_input;
    const usize vertices = source.positions.Size();
    if (vertices >= MaxCount || source.normals.Size() != vertices ||
        source.texCoordChannels > PolyteMaxTexCoords ||
        source.texCoords.Size() != vertices * source.texCoordChannels ||
        (!source.colors.IsEmpty() && source.colors.Size() != vertices) ||
        source.influencesPerVertex > PolyteMaxInfluences ||
        source.bones.Size() != vertices * source.influencesPerVertex ||
        source.boneWeights.Size() != source.bones.Size() ||
        (source.influencesPerVertex != 0) != (source.boneCount != 0) ||
        source.boneCount > PolyteMaxBones || indices.Size() % 3 != 0 ||
        indices.Size() >= MaxCount || triangleSections.Size() * 3 != indices.Size() ||
        (tangents &&
         (source.tangents.Size() != vertices || source.binormalSigns.Size() != vertices))) {
        return false;
    }

    for (const uint32 index : indices) {
        if (index >= vertices) {
            return false;
        }
    }

    for (usize first = 0; first < source.boneWeights.Size(); first += source.influencesPerVertex) {
        uint32 total = 0;
        for (uint32 index = 0; index < source.influencesPerVertex; ++index) {
            const uint32 weight = source.boneWeights[first + index];
            if (weight != 0 && source.bones[first + index] >= source.boneCount) {
                return false;
            }

            total += weight;
        }

        if (total == 0) {
            return false;
        }
    }

    return AllFinite(source.positions) && AllFinite(source.normals) &&
           AllFinite(source.texCoords) && AllFinite(source.colors) &&
           (!tangents || (AllFinite(source.tangents) && AllFinite(source.binormalSigns)));
}

PolyteVertexFormat ChooseSourceFormat(const PolyteSourceVertices& source, bool tangents) noexcept {
    PolyteVertexFormat format;
    format.tangents = tangents;
    format.colors = !source.colors.IsEmpty();
    format.texCoordChannels = source.texCoordChannels;
    format.influences = source.influencesPerVertex;
    return format;
}

Result<void> GatherAttributes(const PolyteSourceVertices& source, const PolyteVertexFormat& format,
                              Array<float>& out) noexcept {
    const usize vertices = source.positions.Size();
    const usize stride = format.Stride();
    auto items = out.TryAppendUninitialized(vertices * stride);
    if (!items) {
        return Result<void>::Failure(items.Error());
    }

    for (usize vertex = 0; vertex < vertices; ++vertex) {
        float* const values = items.Value().Data() + vertex * stride;
        const Vec3& normal = source.normals[vertex];
        values[PolyteVertexFormat::NormalAt] = normal.x;
        values[PolyteVertexFormat::NormalAt + 1] = normal.y;
        values[PolyteVertexFormat::NormalAt + 2] = normal.z;
        if (format.tangents) {
            const Vec3& tangent = source.tangents[vertex];
            values[PolyteVertexFormat::TangentAt] = tangent.x;
            values[PolyteVertexFormat::TangentAt + 1] = tangent.y;
            values[PolyteVertexFormat::TangentAt + 2] = tangent.z;
            values[PolyteVertexFormat::TangentAt + 3] = source.binormalSigns[vertex];
        }

        if (format.colors) {
            const Vec4 color =
                source.colors.IsEmpty() ? Vec4(1.0f, 1.0f, 1.0f, 1.0f) : source.colors[vertex];
            values[format.ColorAt()] = color.x;
            values[format.ColorAt() + 1] = color.y;
            values[format.ColorAt() + 2] = color.z;
            values[format.ColorAt() + 3] = color.w;
        }

        for (uint32 channel = 0; channel < format.texCoordChannels; ++channel) {
            const Vec2 uv = channel < source.texCoordChannels
                                ? source.texCoords[channel * vertices + vertex]
                                : Vec2(0.0f, 0.0f);
            values[format.UvAt(channel)] = uv.x;
            values[format.UvAt(channel) + 1] = uv.y;
        }

        // 쓰지 않는 칸은 본 번호도 0이다. 그래야 같은 영향이 같은 값이다.
        for (uint32 influence = 0; influence < format.influences; ++influence) {
            const usize place = vertex * source.influencesPerVertex + influence;
            const uint16 weight =
                influence < source.influencesPerVertex ? source.boneWeights[place] : uint16{0};
            const uint32 at = format.InfluenceAt(influence);
            values[at] = weight != 0 ? static_cast<float>(source.bones[place]) : 0.0f;
            values[at + 1] = static_cast<float>(weight);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::polyte_build
