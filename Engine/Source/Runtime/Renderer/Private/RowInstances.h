#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Graphics/PipelineState.h>
#include <Platform/PlatformMath.h>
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

    // 이 행의 첫 GPU 행이다. 묶음은 자리 번호만큼 뒤에 있다. HasRows일 때만 뜻이 있다.
    uint32 FirstRow() const noexcept {
        return rows_.first;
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

    // 그릴 인스턴스마다 body(GPU 행, 이 프레임에 velocity를 쓰는가)를 자리 순으로 부른다. 부르는
    // 수는 Count(InstanceFacing::Any)다. 컬 방향을 나누지 않는 Polyte가 쓴다.
    template <typename Body>
    void ForEach(Body&& body) const noexcept {
        ForEach(InstanceFacing::Any, body);
    }

    // facing인 인스턴스만 부른다. 부르는 수는 Count(facing)이지만, 낱개 행은 Mirrored로 부르지
    // 않는다(그 행의 컬 방향이 이미 부호를 담는다).
    template <typename Body>
    void ForEach(InstanceFacing facing, Body&& body) const noexcept {
        if (group_ == nullptr) {
            if (rows_.count != 0 && facing != InstanceFacing::Mirrored) {
                body(rows_.first, everyMoving_);
            }

            return;
        }

        ForEachDrawnChunk(
            *group_, visible_, row_, [&](uint32 chunk, uint32, uint64 wanted) noexcept {
                const uint64 moving = everyMoving_ ? AllChunkSlots : group_->MovingMask(chunk);
                const uint32 firstRow = rows_.first + chunk * InstanceChunkSlots;
                for (uint64 slots = SlotsOf(chunk, wanted, facing); slots != 0;
                     slots &= slots - 1) {
                    const uint32 bit =
                        static_cast<uint32>(platform::PlatformMath::CountTrailingZeros64(slots));
                    body(firstRow + bit, (moving >> bit & 1) != 0);
                }
            });
    }

private:
    // chunk의 wanted 자리 가운데 그릴 자리의 bit다.
    uint64 SlotsOf(uint32 chunk, uint64 wanted, InstanceFacing facing) const noexcept;

    const RenderInstanceGroup* group_ = nullptr;
    const VisibleInstances* visible_ = nullptr;
    // 이 행의 GPU 행이다.
    ElementRange rows_;
    uint32 row_ = 0;
    uint32 firstCandidate_ = 0;
    // 모든 인스턴스가 velocity를 쓴다(EveryInstanceHasVelocity).
    bool everyMoving_ = false;
    // 이 프레임에 움직인 자리만 그린다.
    bool movingSlotsOnly_ = false;
};

// 행 하나를 컬 방향마다 나눈 부분이다. 낱개 행과 양면은 부분 하나다.
struct FacingPart {
    InstanceFacing facing = InstanceFacing::Any;
    graphics::CullMode cull = graphics::CullMode::None;
    uint32 count = 0;
};

struct FacingParts {
    FacingPart parts[2];
    usize count = 0;

    Span<const FacingPart> View() const noexcept {
        return Span<const FacingPart>(parts, count);
    }

    void Add(const FacingPart& part) noexcept {
        if (part.count != 0) {
            parts[count++] = part;
        }
    }
};

// 뒤집힌 인스턴스를 그리는 컬 방향이다.
graphics::CullMode FlippedCull(graphics::CullMode cull) noexcept;

// cull로 그리는 행을 컬 방향마다 나눈다. 그릴 인스턴스가 없는 부분은 빠진다.
FacingParts SplitFacing(const RowInstances& drawn, graphics::CullMode cull) noexcept;

// indices가 maxIndices가 될 때까지 더 붙일 수 있는 수다.
uint32 IndexRoom(const Array<uint32>& indices, usize maxIndices) noexcept;

} // namespace rocks::render
