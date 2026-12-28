#include <IgnisCore/Volume/FinishBakeVolume.h>

#include <Core/Math/MathUtility.h>

#include "ForEachSlice.h"

namespace rocks::ignis {

namespace FillBakeVolume_cpp {

constexpr uint32 PassCount = 4;
constexpr usize SamplesPerSlice = 256;

// 단계 하나의 무효 표본을 채운다.
class StepFiller {
public:
    StepFiller(BakeVolumeField& field, uint32 step, BakeWorkSplitter& splitter) noexcept
        : field_(&field), splitter_(&splitter), step_(step), missing_(field.GetAllocator()),
          isFilled_(field.GetAllocator()) {
    }

    ErrorCode Fill() noexcept {
        if (const ErrorCode error = ListMissing(); error != ErrorCode::None) {
            return error;
        }

        // 가장 거친 단계는 물려받을 곳이 없어 더 퍼지지 않을 때까지 한다.
        const bool isCoarsest = step_ == BakeVolumeCoarsestStep;
        bool isSpreading = true;
        for (uint32 pass = 0; isSpreading && (isCoarsest || pass < PassCount); ++pass) {
            if (const ErrorCode error = Spread(isSpreading); error != ErrorCode::None) {
                return error;
            }
        }

        return InheritRest();
    }

private:
    struct Slot {
        uint32 brick = 0;
        uint32 point = 0;
    };

    ErrorCode ListMissing() noexcept {
        for (uint32 brick = 0; brick < field_->Bricks().Size(); ++brick) {
            if (field_->Bricks()[brick].step != step_ || field_->IsRemoved(brick)) {
                continue;
            }

            for (uint32 point = 0; point < BakeVolumeBrickPoints; ++point) {
                if (!field_->IsValid(brick, point) && !missing_.TryPushBack(Slot{brick, point})) {
                    return ErrorCode::OutOfMemory;
                }
            }
        }

        return ErrorCode::None;
    }

    // 이웃에서 한 겹 채운다. 유효 표시는 모두 읽은 뒤에 바꾸므로 앞 차례의 결과만 읽는다.
    ErrorCode Spread(bool& isSpreading) noexcept {
        isFilled_.Clear();
        if (!isFilled_.TryResize(missing_.Size())) {
            return ErrorCode::OutOfMemory;
        }

        const ErrorCode error =
            ForEachSlice(*splitter_, missing_.Size(), SamplesPerSlice, [&](usize index) noexcept {
                isFilled_[index] = AverageNeighbors(missing_[index]) ? 1 : 0;
            });
        if (error != ErrorCode::None) {
            return error;
        }

        usize kept = 0;
        for (usize index = 0; index < missing_.Size(); ++index) {
            if (isFilled_[index] != 0) {
                field_->SetValid(missing_[index].brick, missing_[index].point);
            } else {
                missing_[kept++] = missing_[index];
            }
        }

        isSpreading = kept < missing_.Size() && kept > 0;
        // 줄이기는 실패하지 않는다.
        (void)missing_.TryResize(kept);
        return ErrorCode::None;
    }

    bool AverageNeighbors(const Slot& slot) noexcept {
        const int32 spacing = BakeVolumeBrickCells(step_);
        const IntVec3 center = field_->Bricks()[slot.brick].SampleAt(slot.point);
        const IntVec3 extent = field_->Grid().IndexCells() * BakeVolumeBrickSize;
        VolumeLightmapSample sum;
        sum.directionalLightShadowing = 0.0f;
        float total = 0.0f;
        for (int32 z = -1; z <= 1; ++z) {
            for (int32 y = -1; y <= 1; ++y) {
                for (int32 x = -1; x <= 1; ++x) {
                    const IntVec3 at = center + IntVec3(x, y, z) * spacing;
                    const int32 distance = math::Abs(x) + math::Abs(y) + math::Abs(z);
                    const bool isInside = at.x >= 0 && at.y >= 0 && at.z >= 0 && at.x < extent.x &&
                                          at.y < extent.y && at.z < extent.z;
                    if (distance == 0 || !isInside) {
                        continue;
                    }

                    if (const VolumeLightmapSample* neighbor = FindValid(at)) {
                        const float weight = 1.0f / static_cast<float>(distance);
                        Add(sum, *neighbor, weight);
                        total += weight;
                    }
                }
            }
        }

        if (total <= 0.0f) {
            return false;
        }

        VolumeLightmapSample average;
        average.directionalLightShadowing = 0.0f;
        Add(average, sum, 1.0f / total);
        field_->SetSample(slot.brick, slot.point, average);
        return true;
    }

    // 자리 at의 같은 단계 표본이다. 벽돌이 없거나 무효면 null이다.
    const VolumeLightmapSample* FindValid(const IntVec3& at) const noexcept {
        const IntVec3 cell = at / BakeVolumeBrickSize;
        const uint32 brick = field_->Find(step_, cell);
        if (brick == BakeVolumeField::NoBrick) {
            return nullptr;
        }

        const uint32 point = field_->Bricks()[brick].PointOf(at);
        return field_->IsValid(brick, point) ? &field_->Sample(brick, point) : nullptr;
    }

    static void Add(VolumeLightmapSample& sum, const VolumeLightmapSample& value,
                    float weight) noexcept {
        for (uint32 index = 0; index < VolumeLightmapShCoefficientCount; ++index) {
            sum.shCoefficients[index] += value.shCoefficients[index] * weight;
        }

        sum.skyBentNormal += value.skyBentNormal * weight;
        sum.directionalLightShadowing += value.directionalLightShadowing * weight;
    }

    ErrorCode InheritRest() noexcept {
        const bool isCoarsest = step_ == BakeVolumeCoarsestStep;
        VolumeLightmapSample dark;
        dark.directionalLightShadowing = 0.0f;
        return ForEachSlice(
            *splitter_, missing_.Size(), SamplesPerSlice, [&](usize index) noexcept {
                const Slot& slot = missing_[index];
                const IntVec3 at = field_->Bricks()[slot.brick].SampleAt(slot.point);
                field_->SetSample(slot.brick, slot.point,
                                  isCoarsest ? dark : field_->SampleAt(step_ + 1, at));
                field_->SetValid(slot.brick, slot.point);
            });
    }

    BakeVolumeField* field_;
    BakeWorkSplitter* splitter_;
    uint32 step_;
    Array<Slot> missing_;
    Array<uint8> isFilled_;
};

} // namespace FillBakeVolume_cpp

ErrorCode FillBakeVolume(BakeVolumeField& field, BakeWorkSplitter& splitter) noexcept {
    for (uint32 step = BakeVolumeStepCount; step-- > 0;) {
        FillBakeVolume_cpp::StepFiller filler(field, step, splitter);
        if (const ErrorCode error = filler.Fill(); error != ErrorCode::None) {
            return error;
        }
    }

    return ErrorCode::None;
}

} // namespace rocks::ignis
