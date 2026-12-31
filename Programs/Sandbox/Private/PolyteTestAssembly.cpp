#include "PolyteTestAssembly.h"

#if SANDBOX_POLYTE_BUILD
#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/RandomStream.h>

namespace sandbox {

using namespace rocks;

namespace {

// 붙임이 따라가는 본 둘의 가중치다. 보통 메시의 정점처럼 합이 255다.
constexpr uint16 AttachedBoneWeights[2] = {191, 64};

Quatd RandomTurn(RandomStream& random) noexcept {
    const double angle = random.NextFloatInRange(0.0f, 2.0f * math::Pi<float>);
    return Quatd::FromUnitAxisAngle(
        random.NextFloat01() < 0.5f ? Vec3d(0.6, 0.0, 0.8) : Vec3d(0.0, 0.8, -0.6), angle);
}

PolyteAttachmentTransform RandomPlace(RandomStream& random, const PolyteTestPlacement& placement,
                                      bool mirrored) noexcept {
    const auto scale = [&random, &placement]() noexcept {
        return static_cast<double>(random.NextFloatInRange(placement.minScale, placement.maxScale));
    };
    const double x = scale();
    const double y = scale();
    const double z = scale();
    const Quatd before = RandomTurn(random);
    const Quatd after = RandomTurn(random);
    const Mat4d matrix =
        MakeRotation(before) * Mat4d::Scale(Vec3d(mirrored ? -x : x, y, z)) * MakeRotation(after);
    const Vec3d away =
        MakeRotation(RandomTurn(random) * RandomTurn(random))
            .TransformVector(Vec3d(
                random.NextFloatInRange(placement.minDistance, placement.maxDistance), 0.0, 0.0));
    PolyteAttachmentTransform transform;
    transform.axisX = Vec3(matrix.TransformVector(Vec3d(1.0, 0.0, 0.0)));
    transform.axisY = Vec3(matrix.TransformVector(Vec3d(0.0, 1.0, 0.0)));
    transform.axisZ = Vec3(matrix.TransformVector(Vec3d(0.0, 0.0, 1.0)));
    transform.origin = Vec3(away);
    return transform;
}

// 부품 공간의 정점 값을 메시 공간으로 옮긴다. 붙임이 없으면 그대로다.
class PartPlacer {
public:
    explicit PartPlacer(const PolyteAttachment* attachment) noexcept {
        if (attachment == nullptr) {
            return;
        }

        const PolyteAttachmentTransform& from = attachment->transform;
        axes_[0] = from.axisX;
        axes_[1] = from.axisY;
        axes_[2] = from.axisZ;
        origin_ = from.origin;
        side_ = Dot(Cross(axes_[0], axes_[1]), axes_[2]) < 0.0f ? -1.0f : 1.0f;
    }

    Vec3 Position(const Vec3& value) const noexcept {
        return Along(value) + origin_;
    }

    Vec3 Tangent(const Vec3& value) const noexcept {
        return Along(value).TryNormalize().Value();
    }

    // 기울여도 표면에 수직이고, 거울상이어도 바깥을 본다.
    Vec3 Normal(const Vec3& value) const noexcept {
        const Vec3 placed = Cross(axes_[1], axes_[2]) * value.x +
                            Cross(axes_[2], axes_[0]) * value.y +
                            Cross(axes_[0], axes_[1]) * value.z;
        return (placed * side_).TryNormalize().Value();
    }

    // 거울상이면 -1이다.
    float Side() const noexcept {
        return side_;
    }

private:
    Vec3 Along(const Vec3& value) const noexcept {
        return axes_[0] * value.x + axes_[1] * value.y + axes_[2] * value.z;
    }

    Vec3 axes_[3] = {Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f)};
    Vec3 origin_{0.0f, 0.0f, 0.0f};
    float side_ = 1.0f;
};

// from의 정점을 out의 first부터 담는다. out의 배열은 이미 다 큰 크기다.
void ExpandVertices(const PolyteTestShape& from, const PolyteAttachment* attachment, usize first,
                    PolyteTestShape& out) noexcept {
    constexpr uint32 Influences = PolyteTestShape::InfluencesPerVertex;
    const PartPlacer placer(attachment);
    const usize count = from.VertexCount();
    const usize total = out.VertexCount();
    for (usize index = 0; index < count; ++index) {
        const usize at = first + index;
        out.positions[at] = placer.Position(from.positions[index]);
        out.normals[at] = placer.Normal(from.normals[index]);
        out.tangents[at] = placer.Tangent(from.tangents[index]);
        out.binormalSigns[at] = from.binormalSigns[index] * placer.Side();
        out.colors[at] = from.colors[index];
        out.heights[at] = from.heights[index];
        for (usize channel = 0; channel < PolyteTestShape::TexCoordChannels; ++channel) {
            out.texCoords[channel * total + at] = from.texCoords[channel * count + index];
        }

        for (uint32 part = 0; !out.bones.IsEmpty() && part < Influences; ++part) {
            const usize to = at * Influences + part;
            if (attachment == nullptr) {
                out.bones[to] = from.bones[index * Influences + part];
                out.boneWeights[to] = from.boneWeights[index * Influences + part];
            } else {
                const bool used = part < attachment->influenceCount;
                out.bones[to] = used ? attachment->bones[part] : uint16{0};
                out.boneWeights[to] = used ? attachment->weights[part] : uint16{0};
            }
        }
    }
}

} // namespace

bool PolyteTestAssembly::Place(uint32 count, const PolyteTestPlacement& placement) noexcept {
    attachments_.Clear();
    if (!attachments_.TryReserve(count)) {
        return false;
    }

    RandomStream random(17);
    for (uint32 index = 0; index < count; ++index) {
        PolyteAttachment attachment;
        attachment.part = index % static_cast<uint32>(parts_.Size());
        attachment.transform = RandomPlace(random, placement, index % 3 == 2);
        if (!base_->bones.IsEmpty()) {
            attachment.influenceCount = 2;
            attachment.bones[0] = static_cast<uint16>(index % PolyteTestShape::BoneCount);
            attachment.bones[1] = static_cast<uint16>((index + 3) % PolyteTestShape::BoneCount);
            attachment.weights[0] = AttachedBoneWeights[0];
            attachment.weights[1] = AttachedBoneWeights[1];
        }

        (void)attachments_.TryPushBack(attachment);
    }

    return true;
}

bool PolyteTestAssembly::Expand(PolyteTestShape& out) const noexcept {
    // 0번은 바탕이고 그 뒤는 붙임이다.
    const usize sources = attachments_.Size() + 1;
    const auto attachmentOf = [this](usize source) noexcept {
        return source == 0 ? nullptr : &attachments_[source - 1];
    };
    const auto shapeOf = [&](usize source) noexcept -> const PolyteTestShape& {
        return source == 0 ? *base_ : *parts_[attachments_[source - 1].part];
    };
    usize vertices = 0;
    usize triangles = 0;
    for (usize source = 0; source < sources; ++source) {
        vertices += shapeOf(source).VertexCount();
        triangles += shapeOf(source).sections.Size();
    }

    const usize influences =
        base_->bones.IsEmpty() ? 0 : vertices * PolyteTestShape::InfluencesPerVertex;
    if (!out.positions.TryResize(vertices) || !out.normals.TryResize(vertices) ||
        !out.tangents.TryResize(vertices) || !out.binormalSigns.TryResize(vertices) ||
        !out.texCoords.TryResize(vertices * PolyteTestShape::TexCoordChannels) ||
        !out.colors.TryResize(vertices) || !out.heights.TryResize(vertices) ||
        !out.bones.TryResize(influences) || !out.boneWeights.TryResize(influences) ||
        !out.indices.TryReserve(triangles * 3) || !out.sections.TryReserve(triangles)) {
        return false;
    }

    usize first = 0;
    for (usize source = 0; source < sources; ++source) {
        ExpandVertices(shapeOf(source), attachmentOf(source), first, out);
        first += shapeOf(source).VertexCount();
    }

    for (uint16 section = 0; section < PolyteTestShape::SectionCount; ++section) {
        first = 0;
        for (usize source = 0; source < sources; ++source) {
            const PolyteTestShape& from = shapeOf(source);
            // 거울상이면 앞면이 도는 방향이 바뀐다.
            const bool flipped = PartPlacer(attachmentOf(source)).Side() < 0.0f;
            for (usize triangle = 0; triangle < from.sections.Size(); ++triangle) {
                if (from.sections[triangle] != section) {
                    continue;
                }

                const uint32* const corners = &from.indices[triangle * 3];
                const uint32 start = static_cast<uint32>(first);
                (void)out.indices.TryPushBack(start + corners[0]);
                (void)out.indices.TryPushBack(start + corners[flipped ? 2 : 1]);
                (void)out.indices.TryPushBack(start + corners[flipped ? 1 : 2]);
                (void)out.sections.TryPushBack(section);
            }

            first += from.VertexCount();
        }
    }

    return true;
}

} // namespace sandbox
#endif
