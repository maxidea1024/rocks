#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Platform/PlatformMath.h>
#include <PolyteData/PolytePageView.h>
#include <Renderer/SkinRecords.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <Shared/GpuSceneLayout.h>

#include "PolyteReferenceTransform.h"

// Polyte 정점과 상자를 본으로 옮기는 셰이더(Polyte/PolyteSkin.rsh)의 배정밀도 기준이다. CPU
// culling과 래스터 기준이 함께 쓴다(Docs/Design/Polyte 8.5–8.6절).
namespace rocks::render::polyte_reference {

struct Box {
    Vec3d center;
    Vec3d extent;
};

// 행 벡터 4×3 affine의 열 셋이다. offset은 그 이동이다.
struct SkinMatrix {
    Vec3d columns[3];
    Vec3d offset;

    Vec3d Point(const Vec3d& at) const noexcept {
        return Vec3d(Dot(at, columns[0]), Dot(at, columns[1]), Dot(at, columns[2])) + offset;
    }

    Vec3d Extent(const Vec3d& extent) const noexcept {
        const auto along = [&extent](const Vec3d& column) noexcept {
            return extent.x * math::Abs(column.x) + extent.y * math::Abs(column.y) +
                   extent.z * math::Abs(column.z);
        };
        return Vec3d(along(columns[0]), along(columns[1]), along(columns[2]));
    }
};

// 뼈로 옮긴 상자다. bind pose에서 길이 edge인 모서리는 옮긴 뒤 edge × stretch + spread를 거의 넘지
// 않는다.
struct SkinnedBox {
    Box box;
    double stretch = 1.0;
    double spread = 0.0;
};

// 인스턴스 하나의 현재 pose다.
class SkinPose {
public:
    // entry는 GPU Scene 항목의 첫 float4, skin은 SkinRecords.h의 자료다. 오류: 머리가 자료 밖이면
    // CorruptData.
    static Result<SkinPose> Open(const shader::ShaderFloat4* entry,
                                 Span<const shader::ShaderFloat4> skin) noexcept {
        using Out = Result<SkinPose>;
        SkinPose pose;
        const usize slot = static_cast<usize>(entry[GpuSceneBoundsExtentFloat4].w);
        if (slot == 0) {
            return Out::Success(pose);
        }

        if (slot > skin.Size()) {
            return Out::Failure(ErrorCode::CorruptData);
        }

        const shader::ShaderFloat4& header = skin[slot - 1];
        const usize first = static_cast<usize>(header.x);
        const usize count = static_cast<usize>(header.z);
        if (count * SkinRecordBoneElements > skin.Size() ||
            first > skin.Size() - count * SkinRecordBoneElements) {
            return Out::Failure(ErrorCode::CorruptData);
        }

        pose.bones_ = skin.Slice(first, count * SkinRecordBoneElements);
        return Out::Success(pose);
    }

    // 거짓이면 bind pose 그대로 그린다.
    bool Moves() const noexcept {
        return !bones_.IsEmpty();
    }

    uint32 BoneCount() const noexcept {
        return static_cast<uint32>(bones_.Size() / SkinRecordBoneElements);
    }

    // bone은 BoneCount()보다 작아야 한다.
    SkinMatrix Bone(uint32 bone) const noexcept {
        const shader::ShaderFloat4* const rows =
            bones_.Data() + usize{bone} * SkinRecordBoneElements;
        SkinMatrix matrix;
        for (uint32 column = 0; column < 3; ++column) {
            matrix.columns[column] = Load(rows[column]);
        }

        matrix.offset = Vec3d(rows[0].w, rows[1].w, rows[2].w);
        return matrix;
    }

    // 정점의 local 위치다. 오류: 본 번호가 pose의 본 수 이상이면 CorruptData.
    Result<Vec3d> Position(const PolytePageView& page, const PolytePageCluster& cluster,
                           uint32 vertex) const noexcept {
        const Vec3d at(page.Position(cluster, vertex));
        if (!Moves() || cluster.influences == 0) {
            return Result<Vec3d>::Success(at);
        }

        Vec3d sum(0.0, 0.0, 0.0);
        for (uint32 index = 0; index < cluster.influences; ++index) {
            const PolytePageInfluence influence = page.Influence(cluster, vertex, index);
            if (influence.weight == 0.0f) {
                break;
            }

            if (influence.bone >= BoneCount()) {
                return Result<Vec3d>::Failure(ErrorCode::CorruptData);
            }

            sum = sum + Bone(influence.bone).Point(at) * static_cast<double>(influence.weight);
        }

        return Result<Vec3d>::Success(sum);
    }

    // box를 count개의 본마다 옮겨 합친다. boneOf(index)가 본 번호를 준다. count가 0이면(본이 너무
    // 많아 적지 않았다) whole이고 늘어난 길이를 알 수 없다. 오류는 Position과 같다.
    template <typename BoneOf>
    Result<SkinnedBox> Move(const Box& box, const Box& whole, uint32 count,
                            const BoneOf& boneOf) const noexcept {
        using Out = Result<SkinnedBox>;
        if (!Moves()) {
            return Out::Success(SkinnedBox{box, 1.0, 0.0});
        }

        if (count == 0) {
            return Out::Success(SkinnedBox{whole, 1.0, UnknownSpread});
        }

        Vec3d low = Vec3d::Splat(1.0e30);
        Vec3d high = Vec3d::Splat(-1.0e30);
        double stretchSquared = 0.0;
        double spread = 0.0;
        SkinMatrix first;
        for (uint32 index = 0; index < count; ++index) {
            const uint32 bone = boneOf(index);
            if (bone >= BoneCount()) {
                return Out::Failure(ErrorCode::CorruptData);
            }

            const SkinMatrix matrix = Bone(bone);
            first = index == 0 ? matrix : first;
            const Vec3d center = matrix.Point(box.center);
            const Vec3d extent = matrix.Extent(box.extent);
            low = ComponentMin(low, center - extent);
            high = ComponentMax(high, center + extent);
            const Vec3d& x = matrix.columns[0];
            const Vec3d& y = matrix.columns[1];
            const Vec3d& z = matrix.columns[2];
            const Vec3d axes(x.x * x.x + y.x * y.x + z.x * z.x, x.y * x.y + y.y * y.y + z.y * z.y,
                             x.z * x.z + y.z * y.z + z.z * z.z);
            stretchSquared = math::Max(stretchSquared, axes.MaxComponent());
            SkinMatrix apart = matrix;
            for (uint32 column = 0; column < 3; ++column) {
                apart.columns[column] = matrix.columns[column] - first.columns[column];
            }

            apart.offset = matrix.offset - first.offset;
            const Vec3d drift = apart.Point(box.center);
            const Vec3d reach = Vec3d(math::Abs(drift.x), math::Abs(drift.y), math::Abs(drift.z)) +
                                apart.Extent(box.extent);
            spread = math::Max(spread, reach.Length());
        }

        SkinnedBox moved;
        moved.box = Box{(low + high) * 0.5, (high - low) * 0.5};
        moved.stretch = platform::PlatformMath::Sqrt(stretchSquared);
        moved.spread = spread;
        return Out::Success(moved);
    }

private:
    static constexpr double UnknownSpread = 1.0e30;

    Span<const shader::ShaderFloat4> bones_;
};

} // namespace rocks::render::polyte_reference
