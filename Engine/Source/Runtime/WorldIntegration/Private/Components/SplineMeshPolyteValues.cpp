#include <WorldIntegration/Components/SplineMeshPolyteValues.h>

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/VectorUtility.h>

// 휘는 함수의 배율과 굽은 정도를 구간마다 재서 위에서 막는다(Docs/Design/Renderer 56.10.1절).
namespace rocks {

namespace {

constexpr usize PolyteSegments = 64;
constexpr usize SectionCorners = 4;
// 한 구간을 반으로 나누는 횟수의 한도다.
constexpr uint32 PolyteMaxSplits = 8;
// 구간의 앞뒤 절반에서 잰 미분이 배율의 이 몫보다 다르면 나눈다.
constexpr double PolyteSplitChange = 1.0 / 8.0;
// 표본 사이의 몫이다.
constexpr double PolyteSampleMargin = 1.0 + 1.0 / 16.0;
// 단면의 방향이 튀는 자리에서 배율이 멈추는 값이다. float의 구와 오차가 유한하게 남는다.
constexpr double PolyteScaleLimit = 1.0e6;
// 긴 곡선의 2차 미분은 길이만큼 크므로 따로 둔다.
constexpr double PolyteBulgeLimit = 1.0e12;

// 휜 단면 하나다: 단면 상자의 네 귀퉁이와, 단면 안의 미분인 두 축이다.
struct PolyteSection {
    Vec3d corners[SectionCorners];
    Vec3d sides[2];
};

// 유한하지 않은 값(NaN 포함)도 한계로 자른다.
float LimitedPolyteValue(double value, double limit) noexcept {
    return static_cast<float>(value < limit ? value : limit);
}

// 미분 행렬 (진행 방향, 단면의 두 축)이 벡터를 늘리는 배율의 상한이다. JᵀJ의 가장 큰 고유값은 행
// 합보다 크지 않다. 단면의 두 축은 서로 수직이다.
double StretchOf(const Vec3d& along, const Vec3d (&sides)[2]) noexcept {
    const double first = math::Abs(Dot(along, sides[0]));
    const double second = math::Abs(Dot(along, sides[1]));
    const double squared =
        math::Max(Dot(along, along) + first + second,
                  math::Max(Dot(sides[0], sides[0]) + first, Dot(sides[1], sides[1]) + second));
    return math::Sqrt(squared);
}

// 메시 상자를 진행 축으로 나눠 재는 계산이다. 미분은 단면 안의 자리에 대해 1차식이고 크기는
// 볼록하므로 귀퉁이의 값이 그 단면의 최댓값이다.
class PolyteCurveMeasure {
public:
    PolyteCurveMeasure(const SplineMeshCurve& curve, const ComponentBounds& meshBox) noexcept
        : curve_(curve), meshBox_(meshBox), forward_(static_cast<usize>(curve.ForwardAxis())),
          range_(math::Abs(curve.MeshRange())) {
    }

    void Run() noexcept {
        const double thickness = 2.0 * meshBox_.boxExtent[forward_];
        const double low = meshBox_.origin[forward_] - 0.5 * thickness;
        const PolyteSection first = SectionAt(low);
        if (!(thickness > 0.0)) {
            // 두께가 없는 메시는 진행 방향으로 늘어날 것이 없다.
            stretch_ = StretchOf(Vec3d::Zero(), first.sides);
            return;
        }

        // 급한 구간을 가리는 기준이 전체의 배율이므로 모두 한 번 재고 나눈다.
        const double length = thickness / static_cast<double>(PolyteSegments);
        for (usize pass = 0; pass < 2; ++pass) {
            PolyteSection head = first;
            for (usize index = 0; index < PolyteSegments; ++index) {
                const double start = low + length * static_cast<double>(index);
                const PolyteSection middle = SectionAt(start + 0.5 * length);
                const PolyteSection tail = SectionAt(start + length);
                const double change = Measure(head, middle, tail, 0.5 * length);
                if (pass != 0 && change > stretch_ * PolyteSplitChange) {
                    Split(head, middle, tail, start, 0.5 * length, PolyteMaxSplits);
                }

                head = tail;
            }
        }
    }

    double Stretch() const noexcept {
        return stretch_ * PolyteSampleMargin;
    }

    double Bulge() const noexcept {
        return bulge_ * PolyteSampleMargin;
    }

private:
    // 메시 진행 축 값(cm)의 단면이다.
    PolyteSection SectionAt(double distance) const noexcept {
        const usize first = (forward_ + 1) % 3;
        const usize second = (forward_ + 2) % 3;
        const SplineMeshSlice slice = curve_.SliceAt(distance);
        PolyteSection section;
        section.sides[0] = slice.axes[first] * slice.scale[first];
        section.sides[1] = slice.axes[second] * slice.scale[second];
        for (usize corner = 0; corner < SectionCorners; ++corner) {
            const double x = (corner & 1u) == 0 ? -1.0 : 1.0;
            const double y = (corner & 2u) == 0 ? -1.0 : 1.0;
            section.corners[corner] =
                slice.origin +
                section.sides[0] * (meshBox_.origin[first] + x * meshBox_.boxExtent[first]) +
                section.sides[1] * (meshBox_.origin[second] + y * meshBox_.boxExtent[second]);
        }

        return section;
    }

    // 단면 셋(간격 half cm) 사이를 잰다. 앞뒤 절반의 미분이 가장 많이 다른 양을 돌려준다.
    double Measure(const PolyteSection& head, const PolyteSection& middle,
                   const PolyteSection& tail, double half) noexcept {
        const double inverse = 1.0 / half;
        // 비율에 대한 2차 미분으로 바꾸는 배율이다. range가 0이면 모든 단면이 같다.
        const double toRatio = range_ * range_ * inverse * inverse;
        double change = 0.0;
        for (usize corner = 0; corner < SectionCorners; ++corner) {
            const Vec3d before = (middle.corners[corner] - head.corners[corner]) * inverse;
            const Vec3d after = (tail.corners[corner] - middle.corners[corner]) * inverse;
            stretch_ = math::Max(
                stretch_,
                math::Max(math::Max(StretchOf(before, head.sides), StretchOf(before, middle.sides)),
                          math::Max(StretchOf(after, middle.sides), StretchOf(after, tail.sides))));
            change = math::Max(change, (after - before).Length());
            const Vec3d second =
                head.corners[corner] + tail.corners[corner] - middle.corners[corner] * 2.0;
            bulge_ = math::Max(bulge_, second.MaxAbsComponent() * toRatio);
        }

        return change;
    }

    // 두 절반을 재고, 아직 급한 쪽을 다시 나눈다. half는 절반의 길이(cm)다.
    void Split(const PolyteSection& head, const PolyteSection& middle, const PolyteSection& tail,
               double start, double half, uint32 splits) noexcept {
        const PolyteSection* const ends[] = {&head, &middle, &tail};
        for (usize side = 0; side < 2; ++side) {
            const double from = start + half * static_cast<double>(side);
            const PolyteSection center = SectionAt(from + 0.5 * half);
            const double change = Measure(*ends[side], center, *ends[side + 1], 0.5 * half);
            if (splits > 1 && change > stretch_ * PolyteSplitChange) {
                Split(*ends[side], center, *ends[side + 1], from, 0.5 * half, splits - 1);
            }
        }
    }

    const SplineMeshCurve& curve_;
    const ComponentBounds& meshBox_;
    usize forward_;
    double range_;
    double stretch_ = 0.0;
    double bulge_ = 0.0;
};

// 메시의 오차를 화면에 옮기는 배율이다(UE MeshDeformScaleMinMax.X): 세 축의 배율 가운데 가장 작은
// 것이고, 진행 축은 비틀린 몫을 더한 곡선 길이를 쓴다.
double PolyteErrorScale(const SplineMeshCurve& curve, const ComponentBounds& meshBox) noexcept {
    const SplineMeshParams& params = curve.Params();
    const double sections =
        math::Min((math::Abs(params.startScale.x) + math::Abs(params.endScale.x)) * 0.5,
                  (math::Abs(params.startScale.y) + math::Abs(params.endScale.y)) * 0.5);
    const double range = math::Abs(curve.MeshRange());
    if (range == 0.0) {
        return sections;
    }

    double length = 0.0;
    Vec3d previous = curve.PositionAtRatio(0.0);
    for (usize index = 1; index <= PolyteSegments; ++index) {
        const double ratio = static_cast<double>(index) / static_cast<double>(PolyteSegments);
        const Vec3d next = curve.PositionAtRatio(ratio);
        length += (next - previous).Length();
        previous = next;
    }

    const auto forward = static_cast<usize>(curve.ForwardAxis());
    const Vec2d section(meshBox.boxExtent[(forward + 1) % 3], meshBox.boxExtent[(forward + 2) % 3]);
    const double largest =
        math::Max(params.startScale.MaxAbsComponent(), params.endScale.MaxAbsComponent());
    length += math::Abs(params.endRoll - params.startRoll) * section.Length() * largest;
    return math::Min(length / range, sections);
}

} // namespace

void SetSplineMeshPolyteValues(const SplineMeshCurve& curve, const ComponentBounds& meshBox,
                               render::RenderSplineMeshDesc& desc) noexcept {
    PolyteCurveMeasure measure(curve, meshBox);
    measure.Run();
    desc.polyteMaxStretch = LimitedPolyteValue(measure.Stretch(), PolyteScaleLimit);
    desc.polyteErrorScale = LimitedPolyteValue(PolyteErrorScale(curve, meshBox), PolyteScaleLimit);
    desc.polyteBulge = LimitedPolyteValue(measure.Bulge(), PolyteBulgeLimit);
}

} // namespace rocks
