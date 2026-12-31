#pragma once

#include <AnimationGraph/AnimationLayerResult.h>
#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Object/AssetId.h>
#include <WorldIntegration/Components/AnimationGraphShared.h>
#include <WorldIntegration/Components/AnimationLayerPlacement.h>

namespace rocks {

class AnimationGraphBinding;
class NamePool;

// 레이어 하나에 고를 그래프다. graph가 null이면 노드의 기본 그래프다.
struct SkeletalMeshLayerChange {
    Name path;
    AssetId graph;
};

// 고른 레이어를 넣지 못한 까닭이다. 편집기가 보인다.
struct SkeletalMeshLayerFailure {
    Name path;
    // 넣지 못한 그래프다.
    AssetId graph;
    // Rejected나 LoadFailed다.
    AnimationLayerPlacement placement = AnimationLayerPlacement::Rejected;
    AnimationLayerResult result{};
    ErrorCode error = ErrorCode::None;
};

// 게임이 고른 레이어 하나다.
struct SkeletalMeshAnimationLayer {
    static constexpr uint32 NoSlot = NumericLimits<uint32>::Max();

    Name path;
    // null이면 기본 그래프로 되돌리는 것이고 isShown이 거짓이다.
    AssetId graph;
    // 로드한 자료다. 로드 전이면 비어 있다.
    SharedPtr<const AnimationGraphShared> data;
    // data를 지금 메시와 연결한 것이다. 거부된 것도 쥐어, 다시 넣어 볼 때 또 연결하지 않는다.
    SharedPtr<const AnimationGraphBinding> binding;
    // 거부된 새 판과 그 연결이다. 바깥이 바뀌면 data보다 먼저 넣어 본다.
    SharedPtr<const AnimationGraphShared> rejectedData;
    SharedPtr<const AnimationGraphBinding> rejectedBinding;
    // 로드 자리의 차례다. graph가 null이면 NoSlot이다.
    uint32 slot = NoSlot;
    // 함께 바뀌는 묶음이다.
    uint32 group = 0;
    // 경로가 지나는 부르는 노드의 수다(SortByDepth).
    uint32 depth = 0;
    // 묶음의 로드가 끝나 쓰고 있는 것이다. 거짓이면 로드나 묶음을 기다린다.
    bool isShown = false;
    // 인스턴스가 받아들인 적이 있다. 뒤에 거부해도 기억해 둔다.
    bool wasPlaced = false;
    bool isRequested = false;
    bool isRejectionReported = false;
    // 자기나 함께 기다리는 것의 로드가 끝나지 않았다(MarkBlocked).
    mutable bool isBlocked = false;

    // loader의 통지를 기다린다.
    bool IsPending() const noexcept {
        return isRequested && !IsLoaded();
    }

    bool IsLoaded() const noexcept {
        return graph.IsNull() || data;
    }

    // 로드한 자료다. 새 판이면 거부됐던 판은 쓸 일이 없다.
    void SetData(SharedPtr<const AnimationGraphShared> loaded,
                 SharedPtr<const AnimationGraphBinding> bound = {}) noexcept {
        data = Move(loaded);
        binding = Move(bound);
        rejectedData = nullptr;
        rejectedBinding = nullptr;
    }
};

// SkeletalMeshComponent가 고른 레이어의 목록이다(Docs/Design/AnimationGraph 19.8절). 경로마다 쓰고
// 있는 것과 기다리는 것이 하나씩까지 있다. 로드를 부탁하거나 인스턴스에 넣는 일은 하지 않는다.
//
// 사용 예:
//   if (auto chosen = layers.Choose(changes); !chosen) { return chosen; }
//   ...                                       // 로드한 자료를 data에 넣는다
//   layers.SortByDepth(names);
//   layers.MarkBlocked(&names);
//   while (SkeletalMeshAnimationLayer* layer = layers.FirstReady()) {
//       /* 넣어 보고 */ layers.Show(*layer);   // 또는 Remove
//   }
//
// 스레드: 게임 스레드에서만 쓴다.
class SkeletalMeshAnimationLayers {
public:
    // 자리의 사용 여부를 bit 하나로 적는다.
    using SlotMask = uint64;

    explicit SkeletalMeshAnimationLayers(Allocator& allocator) noexcept
        : layers_(allocator), failures_(allocator) {
    }

    // changes를 한 묶음으로 고른다. 이미 쓰고 있는 그래프면 기다리던 다른 것만 취소한다. 오류:
    // 자리가 모자람 CapacityExceeded, 할당 실패. 그때는 그대로다. 계약: 경로가 겹치지 않는다.
    Result<void> Choose(Span<const SkeletalMeshLayerChange> changes) noexcept;

    // 기다리던 것을 쓰는 것으로 한다. 같은 경로에 쓰던 것은 없앤다. 되돌리는 것이면 둘 다 없앤다.
    void Show(SkeletalMeshAnimationLayer& layer) noexcept;
    // 없앤다. 아래의 모든 함수가 준 포인터를 못 쓰게 된다.
    void Remove(SkeletalMeshAnimationLayer& layer) noexcept;
    void Clear() noexcept;
    // 자료를 놓고 다시 로드하게 한다. 경로마다 마지막에 고른 것만 남는다(등록을 해제했을 때).
    void ForgetData() noexcept;

    // 바깥 레이어가 앞에 오게 한다. 같은 깊이의 순서는 그대로다.
    void SortByDepth(NamePool& names) noexcept;

    // 고른 것마다 isBlocked를 적는다. 묶음의 하나라도 로드가 끝나지 않았으면 묶음이 모두 기다린다.
    // 바깥 레이어가 기다리는 동안에는 그 안의 것도 기다린다. 옛 바깥 레이어에 넣었다가 거부되지
    // 않게 하기 위해서다. names가 nullptr이면 묶음만 본다.
    void MarkBlocked(NamePool* names) const noexcept;
    // 기다리는 것 가운데 막히지 않은 첫 것이다. 없으면 nullptr이다. MarkBlocked 뒤에 부른다.
    SkeletalMeshAnimationLayer* FirstReady() noexcept;
    // 메시와의 연결을 모두 놓는다(재생을 멈췄을 때).
    void ReleaseBindings() noexcept;
    SkeletalMeshAnimationLayer* Find(Name path, bool isShown) noexcept;
    const SkeletalMeshAnimationLayer* Find(Name path, bool isShown) const noexcept;
    // 로드 자리를 가진 것이다. 없으면 nullptr이다.
    SkeletalMeshAnimationLayer* FindSlot(uint32 slot) noexcept;

    Span<SkeletalMeshAnimationLayer> All() noexcept {
        return layers_.View();
    }

    Span<const SkeletalMeshAnimationLayer> All() const noexcept {
        return layers_.View();
    }

    // --- 넣지 못한 것(편집기의 빌드에서만 적는다) ---

    // 경로마다 마지막 것 하나다. 같은 경로를 다시 고르거나 Clear하면 지운다. 버린 레이어의 것도
    // 남는다.
    void NoteFailure(const SkeletalMeshLayerFailure& failure) noexcept;
    // path에 graph를 넣었다. 다른 그래프를 넣지 못한 까닭은 남는다.
    void ForgetFailure(Name path, AssetId graph) noexcept;
    // 없으면 nullptr이다. 다음 변경까지 유효하다.
    const SkeletalMeshLayerFailure* FindFailure(Name path) const noexcept;

    // 앞의 호출 뒤로 쓰지 않게 된 로드 자리다. 새로 쓰기 시작했어도 들어 있으므로, 놓은 다음에
    // 부탁한다.
    SlotMask TakeReleasedSlots() noexcept {
        const SlotMask released = released_;
        released_ = 0;
        return released;
    }

private:
    // 쓰고 있는 그래프다. 기본 그래프면 null이다.
    AssetId ShownGraph(Name path) const noexcept;

    static_assert(ComponentAnimationLayerAssetSlotCount == sizeof(SlotMask) * 8);

    Array<SkeletalMeshAnimationLayer> layers_;
    // Choose가 자리를 잡아 두어 NoteFailure는 실패하지 않는다.
    Array<SkeletalMeshLayerFailure> failures_;
    SlotMask used_ = 0;
    SlotMask released_ = 0;
    uint32 lastGroup_ = 0;
};

} // namespace rocks
