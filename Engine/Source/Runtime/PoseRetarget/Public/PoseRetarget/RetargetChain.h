#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <IkRig/IkHierarchy.h>
#include <IkRig/IkRigChain.h>
#include <PoseRetarget/RetargetChainPoint.h>

namespace rocks {

// 메시의 본으로 푼 사슬 하나다(Docs/Design/PoseRetarget 2.3절 — UE FResolvedBoneChain). 만든 뒤에는
// 바꾸지 않는다.
class ROCKS_POSERETARGET_API RetargetChain {
public:
    explicit RetargetChain(Allocator& allocator) noexcept;

    // start에서 end까지의 본을 담고 비율을 잰다. start와 end는 chain의 본을 찾은 번호이고, start는
    // end의 조상이거나 같은 본이어야 한다. hierarchy의 기준 pose는 리타깃 pose여야 한다. 오류:
    // OutOfMemory.
    Result<void> Build(const IkHierarchy& hierarchy, const IkRigChain& chain, uint32 start,
                       uint32 end) noexcept;

    Name ChainName() const noexcept {
        return name_;
    }

    // 끝 본을 끄는 IK 목표의 이름이다. 없으면 빈 이름이다.
    Name Goal() const noexcept {
        return goal_;
    }

    // 시작 본에서 끝 본의 차례다. 하나 이상이다.
    Span<const uint32> Bones() const noexcept {
        return bones_.View();
    }

    // 시작 본의 부모다. 루트이면 −1이다.
    int32 ParentBone() const noexcept {
        return parentBone_;
    }

    // 본마다 시작 본에서 그 본까지의 길이를 사슬의 길이로 나눈 값이다(0–1). 본이 하나면 1이고,
    // 사슬의 길이가 0이면 고르게 나눈 값이다.
    Span<const double> Ratios() const noexcept {
        return ratios_.View();
    }

    // 리타깃 pose에서 뼈들의 길이를 더한 것이다(cm).
    double Length() const noexcept {
        return length_;
    }

    RetargetChainPoint PointAt(double ratio) const noexcept;

    // 비율이 가장 가까운 본이다(Bones의 번호). 같으면 앞의 것이다.
    uint32 NearestLink(double ratio) const noexcept;

    // other에서 이 사슬의 link번째 본과 같은 곳이다. 두 사슬의 본 수와 비율이 모두 같으면 같은
    // 번째 본이고, 아니면 비율이 같은 곳이다.
    RetargetChainPoint PointIn(const RetargetChain& other, uint32 link) const noexcept;

    // PointIn과 같은 규칙으로, 섞지 않고 본 하나를 고른다(Bones의 번호).
    uint32 NearestIn(const RetargetChain& other, uint32 link) const noexcept;

private:
    bool HasSameRatios(const RetargetChain& other) const noexcept;

    Name name_;
    Name goal_;
    Array<uint32> bones_;
    Array<double> ratios_;
    double length_ = 0.0;
    int32 parentBone_ = -1;
};

} // namespace rocks
