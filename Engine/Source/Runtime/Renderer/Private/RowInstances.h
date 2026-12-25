#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Renderer/ElementRangeAllocator.h>
#include <Renderer/VisibleInstances.h>

namespace rocks::render {

class GpuScene;
class RenderScene;

// 앞뒤를 뒤집어 그려야 하는 인스턴스를 나누는 부분이다. 그리기 하나는 컬 방향이 하나다.
enum class InstanceFacing : uint8 {
    // 나누지 않는다(양면).
    Any,
    // local 행렬식이 양수라 행의 컬 방향 그대로 그린다.
    Upright,
    // local 행렬식이 음수라 컬 방향을 뒤집어 그린다.
    Mirrored,
};

// 장면 행 하나에서 그리는 인스턴스다(Docs/Design/Renderer 55.5절). 낱개 행은 인스턴스 하나이고,
// 묶음 행은 보이는 chunk의 점유한 자리다. 아직 GPU 행을 받지 못한 자리는 빠진다.
//
// 사용 예:
//   const RowInstances drawn(scene, gpuScene, rows.instances, row, firstCandidate, false);
//   const uint32 count = drawn.Count(InstanceFacing::Any);
//   (void)drawn.Append(InstanceFacing::Any, count, candidateGroup, indices, candidates);
class RowInstances {
public:
    // firstCandidate는 이 행의 첫 후보 번호다(CandidatesOfRow의 앞선 합). movingOnly면 velocity를
    // 쓰는 인스턴스만 남긴다. 인자는 이 값보다 오래 살아야 한다.
    RowInstances(const RenderScene& scene, const GpuScene& gpuScene,
                 const VisibleInstances* visible, uint32 row, uint32 firstCandidate,
                 bool movingOnly) noexcept;

    // 그릴 수 있는 인스턴스가 있을 수 있는가다. 거짓이면 Count는 모두 0이다.
    bool HasRows() const noexcept {
        return rows_.count != 0;
    }

    bool IsGroup() const noexcept {
        return group_ != nullptr;
    }

    // 그릴 인스턴스 수다. 낱개 행은 늘 Any로 센다.
    uint32 Count(InstanceFacing facing) const noexcept;

    // 앞에서부터 count개의 GPU 행을 indices 끝에 붙인다. count는 Count(facing)을 넘지 않는다(다시
    // 세지 않는다). candidates가 있으면 후보 번호 | candidateGroup을 나란히 붙인다. 오류: 할당
    // 실패(둘 다 그대로).
    Result<void> Append(InstanceFacing facing, uint32 count, uint32 candidateGroup,
                        Array<uint32>& indices, Array<uint32>* candidates) const noexcept;

private:
    // chunk의 wanted 자리 가운데 그릴 자리의 bit다.
    uint64 SlotsOf(uint32 chunk, uint64 wanted, InstanceFacing facing) const noexcept;

    const RenderInstanceGroup* group_ = nullptr;
    const VisibleInstances* visible_ = nullptr;
    // 이 행의 GPU 행이다.
    ElementRange rows_;
    uint32 row_ = 0;
    uint32 firstCandidate_ = 0;
    // 이 프레임에 움직인 자리만 그린다.
    bool movingSlotsOnly_ = false;
};

} // namespace rocks::render
