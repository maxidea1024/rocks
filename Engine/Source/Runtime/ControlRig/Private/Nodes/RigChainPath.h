#pragma once

#include <Base/Types.h>
#include <ControlRig/RigHierarchy.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>

namespace rocks::rig_nodes {

// 사슬의 요소를 차례로 이은 선에서 거리로 자리를 찾는다(Docs/Design/ControlRig 14.1절). 요소는
// 하나가 넘거나 같아야 한다.
struct RigChainPath {
    // 요소마다 첫 요소에서 선을 따라 잰 거리다. 길이는 요소의 수이고 메모리는 노드의 임시 배열이다.
    Span<double> distances;

    void Measure(Span<const Transform3d> places) noexcept;

    // Initial에서 잰 마디를 앞 요소의 지금 크기에 맞춘 거리다. 노드가 앞서 놓은 자리에 흔들리지
    // 않는다.
    void MeasureRest(const RigHierarchy& hierarchy, Span<const uint32> elements) noexcept;

    double Length() const noexcept {
        return distances.Last();
    }

    // 요소까지의 길이의 비율이다. 선의 길이가 0이면 고르게 나눈 것이다.
    double RatioOf(usize element) const noexcept;

    // distance가 든 마디다. 마디의 번호는 앞 요소의 번호다. 두 마디가 만나는 자리면 뒤의 것이다.
    // 길이가 없는 마디는 고르지 않는다. 모두 길이가 없으면 0이다.
    usize SegmentAt(double distance) const noexcept;

    // 마디의 안에서 distance가 어디쯤인지다. 0에서 1이다. 길이가 없는 마디면 0이다.
    double RatioIn(usize segment, double distance) const noexcept;
};

} // namespace rocks::rig_nodes
