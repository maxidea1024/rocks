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

    // 새 기준 클립 base(없으면 null)를 가리키는 클립을 item.targetPath에 쓰고 저장한다. 성공하면
    // item.target이 그 id다. clip.fields는 쓰고 난 뒤 정하지 않는다. 오류(item.diagnostic, 자리의
    // 문제는 item.issue): 자리를 쓸 수 없음 AlreadyExists, 만들기·여는 오류, 검증, 저장,
    // OutOfMemory.
    Result<void> Write(ClipRetargetItem& item, LoadedClip& clip, AssetId base) noexcept;

private:
    // 새 클립을 만들거나 덮어쓸 클립을 연다.
    Result<void> OpenTarget(ClipRetargetItem& item) noexcept;
    Result<void> OpenBase(ClipRetargetItem& item, AssetId base) noexcept;
    // 본 트랙을 패키지의 저장 전 bulk로 더하고 clip.fields에 그 ref를 적는다.
    Result<void> StageTracks(ClipRetargetItem& item, LoadedClip& clip) noexcept;
    // 참조를 바꾸고 값을 맞바꾸고 검증한다.
    Result<void> StoreFields(ClipRetargetItem& item, LoadedClip& clip) noexcept;
    Result<void> SetReferences(AnimationClip& clip, ObjectHandle skeleton,
                               ObjectHandle base) noexcept;
    // 쓰기를 시작하기 전으로 되돌린다.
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
    bool isOpen_ = false;
    bool isExchanged_ = false;
    bool hasReferences_ = false;
    ObjectHandle oldSkeleton_;
    ObjectHandle oldBase_;
    Array<BulkDataRef> staged_;
};

} // namespace rocks::clip_retarget
