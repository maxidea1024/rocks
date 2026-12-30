#pragma once

#include <AssetRuntime/BulkData.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class AnimationClip;
class AssetDatabaseLock;
class AssetService;
struct ClipRetargetItem;
} // namespace rocks

namespace rocks::clip_retarget {

struct LoadedClip;

// 계산한 클립을 에셋으로 쓴다(Docs/Design/PoseRetarget 6.3절). 한 클립은 온전히 쓰이거나 전혀
// 쓰이지 않는다.
class ClipAssetWriter {
public:
    // skeleton은 열린 대상 뼈대다.
    ClipAssetWriter(AssetService& service, const AssetDatabaseLock& lock, ObjectHandle skeleton,
                    Allocator& allocator) noexcept;

    // item.targetPath에 새 클립을 만들거나 덮어쓸 클립을 열고, 새 클립이 가리킬 기준 클립
    // base(없으면 null)를 연다. 있던 에셋은 아직 바꾸지 않는다. 오류(item.diagnostic, 까닭은
    // item.issue): 자리를 쓸 수 없음 AlreadyExists, 기준 클립을 쓸 수 없음 DependencyFailed,
    // 만들기·여는 오류, OutOfMemory.
    Result<void> Open(ClipRetargetItem& item, AssetId base) noexcept;

    // Open한 클립에 값을 넣고 저장한다. 성공하면 item.target이 그 id다. clip.fields는 쓰고 난 뒤
    // 정하지 않는다. 실패하면 덮어쓰려던 클립은 앞의 값이고, 새 클립은 저장하지 않은 채 열려 있다
    // (부르는 쪽의 OpenedPackages가 닫는다). 오류(item.diagnostic): 검증, 저장, OutOfMemory.
    Result<void> Store(ClipRetargetItem& item, LoadedClip& clip) noexcept;

private:
    // 새 클립을 만들거나 덮어쓸 클립을 연다.
    Result<void> OpenTarget(ClipRetargetItem& item) noexcept;
    Result<void> OpenBase(ClipRetargetItem& item, AssetId base) noexcept;
    // 본 트랙을 패키지의 저장 전 bulk로 더하고 clip.fields에 그 ref를 적는다.
    Result<void> StageTracks(ClipRetargetItem& item, LoadedClip& clip) noexcept;
    // 참조를 바꾸고 값을 맞바꾸고 검증한다.
    Result<void> StoreFields(ClipRetargetItem& item, LoadedClip& clip) noexcept;
    // 이벤트의 설정이 새 스켈레톤에 없는 본을 가리키면 알린다. 클립은 저장되지만 쿠킹이 거부한다.
    void WarnEventSettings(const ClipRetargetItem& item) noexcept;
    Result<void> SetReferences(AnimationClip& clip, ObjectHandle skeleton,
                               ObjectHandle base) noexcept;
    // 덮어쓰려던 클립을 쓰기 전으로 되돌린다.
    void Undo(ClipRetargetItem& item, LoadedClip& clip) noexcept;
    Result<void> Restore(LoadedClip& clip) noexcept;

    AssetService* service_;
    const AssetDatabaseLock* lock_;
    ObjectHandle skeleton_;
    Allocator* allocator_;

    // 쓰고 있는 클립이다.
    AssetId id_;
    ObjectHandle asset_;
    ObjectHandle base_;
    bool isNew_ = false;
    // 덮어쓸 클립이 앞에서 열려 있었는지다.
    bool wasOpen_ = false;
    bool isExchanged_ = false;
    bool hasReferences_ = false;
    ObjectHandle oldSkeleton_;
    ObjectHandle oldBase_;
    Array<BulkDataRef> staged_;
};

} // namespace rocks::clip_retarget
