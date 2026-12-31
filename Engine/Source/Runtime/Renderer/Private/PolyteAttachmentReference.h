#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Platform/PlatformMath.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/PolyteLayout.h>

#include "PolyteReferenceTransform.h"
#include "PolyteSkinReference.h"

// 조립 메시의 부품을 놓는 셰이더(Polyte/PolyteAttachment.rsh)의 배정밀도 기준이다. CPU culling과
// 래스터 기준이 함께 쓴다(Docs/Design/Polyte 11.4.1절과 11.5절).
namespace rocks::render::polyte_reference {

// 붙임 하나다. 어디서나 attachment는 붙임 번호 + 1이고, 0이면 아무것도 옮기지 않는다.
class AttachmentReference {
public:
    // entry는 GPU Scene 항목의 첫 float4, attachments는 장면의 붙임 표 전체다. 오류: 붙임이나 그
    // 영향이 표 밖이면 CorruptData.
    static Result<AttachmentReference> Open(const shader::ShaderFloat4* entry,
                                            Span<const shader::ShaderFloat4> attachments,
                                            uint32 attachment) noexcept {
        using namespace polyte_layout;
        using Out = Result<AttachmentReference>;
        AttachmentReference result;
        if (attachment == 0) {
            return Out::Success(result);
        }

        const usize link = static_cast<usize>(entry[GpuSceneBoundsPadFloat4].z);
        const usize first = link - 1 + usize{attachment - 1} * PolyteAttachmentFloat4Count;
        if (link == 0 || first + PolyteAttachmentFloat4Count > attachments.Size()) {
            return Out::Failure(ErrorCode::CorruptData);
        }

        const shader::ShaderFloat4* const rows = attachments.Data() + first;
        const shader::ShaderFloat4& info = rows[PolyteAttachmentInfoFloat4];
        result.placed_ = true;
        result.mirrored_ = info.x < 0.0f;
        result.stretch_ = math::Abs(static_cast<double>(info.x));
        for (uint32 column = 0; column < 3; ++column) {
            result.transform_.columns[column] = Load(rows[column]);
        }

        result.transform_.offset = Vec3d(rows[0].w, rows[1].w, rows[2].w);
        result.influenceCount_ = static_cast<uint32>(info.z);
        const usize influences = link - 1 + static_cast<usize>(info.y);
        const usize elements =
            (usize{result.influenceCount_} + PolyteAttachmentInfluencesPerFloat4 - 1) /
            PolyteAttachmentInfluencesPerFloat4;
        if (influences + elements > attachments.Size()) {
            return Out::Failure(ErrorCode::CorruptData);
        }

        result.influences_ = attachments.Slice(influences, elements);
        return Out::Success(result);
    }

    bool IsPlaced() const noexcept {
        return placed_;
    }

    // 앞면이 도는 방향을 뒤집는가다.
    bool IsMirrored() const noexcept {
        return mirrored_;
    }

    // 구의 반지름과 LOD 오차에 곱하는 배수다.
    double Stretch() const noexcept {
        return stretch_;
    }

    // LOD 구의 가운데를 옮긴다. 본은 따라가지 않는다(8.6절).
    Vec3d Point(const Vec3d& at) const noexcept {
        return placed_ ? transform_.Point(at) : at;
    }

    // 따라가는 본까지 넣은 변환이다. IsPlaced가 참일 때만 쓴다. 오류: 본 번호가 pose의 본 수
    // 이상이면 CorruptData.
    Result<SkinMatrix> Posed(const SkinPose& pose) const noexcept {
        using namespace polyte_layout;
        if (!pose.Moves() || influenceCount_ == 0) {
            return Result<SkinMatrix>::Success(transform_);
        }

        SkinMatrix bones;
        for (uint32 index = 0; index < influenceCount_; ++index) {
            const shader::ShaderFloat4& pair =
                influences_[index / PolyteAttachmentInfluencesPerFloat4];
            const bool even = index % PolyteAttachmentInfluencesPerFloat4 == 0;
            const uint32 number = static_cast<uint32>(even ? pair.x : pair.z);
            const double weight = even ? pair.y : pair.w;
            if (number >= pose.BoneCount()) {
                return Result<SkinMatrix>::Failure(ErrorCode::CorruptData);
            }

            const SkinMatrix bone = pose.Bone(number);
            for (uint32 column = 0; column < 3; ++column) {
                bones.columns[column] = bones.columns[column] + bone.columns[column] * weight;
            }

            bones.offset = bones.offset + bone.offset * weight;
        }

        SkinMatrix result;
        for (uint32 column = 0; column < 3; ++column) {
            const Vec3d& along = bones.columns[column];
            result.columns[column] = transform_.columns[0] * along.x +
                                     transform_.columns[1] * along.y +
                                     transform_.columns[2] * along.z;
        }

        result.offset = bones.Point(transform_.offset);
        return Result<SkinMatrix>::Success(result);
    }

    // 부품 공간의 상자를 놓인 자리로 옮긴다. 오류는 Posed와 같다.
    Result<SkinnedBox> Move(const Box& box, const SkinPose& pose) const noexcept {
        const auto posed = Posed(pose);
        if (!posed) {
            return Result<SkinnedBox>::Failure(posed.Error());
        }

        const SkinMatrix& matrix = posed.Value();
        return Result<SkinnedBox>::Success(SkinnedBox{
            Box{matrix.Point(box.center), matrix.Extent(box.extent)}, StretchOf(matrix), 0.0});
    }

private:
    // PolyteAttachmentStretch와 같은 식이다(PolyteData/PolyteAttachmentTransform.h).
    static double StretchOf(const SkinMatrix& matrix) noexcept {
        const auto axis = [&matrix](double Vec3d::* along) noexcept {
            return Vec3d(matrix.columns[0].*along, matrix.columns[1].*along,
                         matrix.columns[2].*along);
        };
        const Vec3d x = axis(&Vec3d::x);
        const Vec3d y = axis(&Vec3d::y);
        const Vec3d z = axis(&Vec3d::z);
        const double xy = math::Abs(Dot(x, y));
        const double yz = math::Abs(Dot(y, z));
        const double zx = math::Abs(Dot(z, x));
        return platform::PlatformMath::Sqrt(
            math::Max(Dot(x, x) + xy + zx, math::Max(Dot(y, y) + xy + yz, Dot(z, z) + yz + zx)));
    }

    SkinMatrix transform_;
    Span<const shader::ShaderFloat4> influences_;
    double stretch_ = 1.0;
    uint32 influenceCount_ = 0;
    bool placed_ = false;
    bool mirrored_ = false;
};

} // namespace rocks::render::polyte_reference
