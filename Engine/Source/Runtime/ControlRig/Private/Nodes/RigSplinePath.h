#pragma once

#include <Base/Types.h>
#include <ControlRig/RigNodeContext.h>
#include <ControlRig/RigValueView.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>

// 표본의 배열로 적은 스플라인을 읽는다(Docs/Design/ControlRig 15.1절).
namespace rocks::rig_nodes {

// ratio는 표본의 번호를 0에서 1로 적은 것이다. 이웃한 표본 사이는 직선이다.
struct RigSplinePath {
    // 하나는 있어야 한다.
    Span<const Transform3d> samples;
    // 표본마다 첫 표본에서 스플라인을 따라 잰 길이다. 길이는 samples와 같고 Measure가 채운다.
    Span<double> distances;

    // 거짓이면 유한하지 않은 자리가 있어 NotFinite를 알렸다. 아래는 이것을 부른 뒤에 쓴다.
    bool Measure(RigNodeContext& context) noexcept;

    // 사슬을 놓는 노드가 Measure 대신 부른다. reversed가 비어 있지 않으면 samples를 거꾸로 옮겨
    // 그것을 읽는다. 거짓이면 유한하지 않거나 길이가 없어(InvalidValue) 오류를 알렸다.
    bool MeasureForChain(RigNodeContext& context, Span<Transform3d> reversed) noexcept;

    double Length() const noexcept {
        return distances.Last();
    }

    // 마디의 수다.
    double Samples() const noexcept {
        return static_cast<double>(samples.Size() - 1);
    }

    // 처음에서 distance만큼 간 자리의 ratio다. 0이면 정확히 0, Length()면 정확히 1이다.
    double RatioAt(double distance) const noexcept;

    // 길이의 비율 part인 자리의 ratio다. 길이가 없으면 part 그대로다.
    double RatioAtPart(double part) const noexcept;

    double DistanceAt(double ratio) const noexcept;
    Vec3d At(double ratio) const noexcept;

    // ratio에서 스플라인이 가는 쪽이고 길이는 1이다. 스플라인에 길이가 없으면 0이다.
    Vec3d DirectionAt(double ratio) const noexcept;

    // 앞뒤 표본을 섞은 변환이다. 거짓이면 표본의 회전이 틀려 오류를 알렸다.
    bool ReadFrame(RigNodeContext& context, double ratio, Transform3d& out) const noexcept;

private:
    struct Spot {
        usize segment = 0;
        // 마디의 안에서 0에서 1이다.
        double part = 0.0;
    };

    // 표본이 하나면 마디가 0이고 다음 표본도 그 표본이다.
    Spot Find(double ratio) const noexcept;
    usize After(usize sample) const noexcept;

    bool IsClosed() const noexcept;
    // 표본의 앞이나 뒤로 길이가 있는 가장 가까운 표본까지의 방향이다. 없으면 0이다.
    Vec3d DirectionInto(usize sample) const noexcept;
    Vec3d DirectionOutOf(usize sample) const noexcept;
    Vec3d DirectionOf(usize sample) const noexcept;
};

// 비어 있지 않은 표본을 읽고 표본마다 명령 하나를 쓴다. 거짓이면 오류를 알렸다.
bool ReadSamples(RigNodeContext& context, const RigValueView& spline,
                 Span<const Transform3d>& out) noexcept;

// 임시 배열을 이것에만 쓰는 노드가 읽고 잰다. 거짓이면 오류를 알렸다.
bool ReadSpline(RigNodeContext& context, const RigValueView& spline, RigSplinePath& out) noexcept;

// 사슬이 놓일 구간이다. 거꾸로 가는 구간은 뒤집은 스플라인의 바로 가는 구간으로 바꿔 둔다.
struct RigSplineRange {
    // 0에서 1로 자른다. 거짓이면 NotFinite를 알렸다.
    bool Read(RigNodeContext& context, const RigValueView& minimumPin,
              const RigValueView& maximumPin) noexcept;

    double minimum = 0.0;
    double maximum = 1.0;
    bool isReversed = false;
};

} // namespace rocks::rig_nodes
