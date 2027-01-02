#pragma once

#include <AssetRuntime/PackageAssetRemap.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <PoseRetargetTools/RetargetSlot.h>

namespace rocks {
class AssetDatabaseLock;
struct AssetDiagnostic;
class AssetService;
struct ClipRetargetItem;
} // namespace rocks

namespace rocks::clip_retarget {

struct OpenedRetarget;

// 컴포지션 하나를 대상 뼈대의 새 에셋으로 복제한다(Docs/Design/PoseRetarget 6.4절). 하나를 만들 때
// 한 번만 쓴다. 부르는 차례는 AddRemap(클립마다), Open, SaveSlots, Store, Check다. 연 패키지는
// 부르는 쪽의 OpenedPackages가 닫는다.
class CompositionAssetWriter {
public:
    CompositionAssetWriter(AssetService& service, const AssetDatabaseLock& lock,
                           const OpenedRetarget& assets, Allocator& allocator) noexcept;

    // 새 경로를 다시 보고 원본을 연다. 계획한 뒤에 원본의 뼈대나 클립이 바뀌었으면 만들지 않는다.
    // 오류(item.diagnostic, 까닭은 item.issue): 자리를 쓸 수 없음 AlreadyExists, 원본이 바뀜
    // DependencyFailed, 여는 오류, OutOfMemory.
    Result<void> Open(ClipRetargetItem& item) noexcept;

    // 원본이 쓰는데 대상 뼈대에 없는 슬롯을 더하고 저장한다. 오류(failure 진단): SaveMissingSlots의
    // 것. 이 뼈대를 저장할 수 없으면 다른 컴포지션도 만들 수 없다.
    Result<void> SaveSlots(AssetDiagnostic* failure) noexcept;

    // 원본에서 새 에셋으로 바꿀 참조를 더한다. from이 null이거나 to와 같으면 아무것도 하지 않는다.
    // 오류: OutOfMemory.
    Result<void> AddRemap(AssetId from, AssetId to) noexcept;

    // 참조를 바꿔 복제한다. 파생 컴포지션은 부모와 합친 것을 복제한다. 성공하면 item.target이 그
    // id다. 실패하면 덮어쓰려던 파일은 그대로다. 오류(item.diagnostic):
    // EditorPackageSet::Duplicate의 것, MergedCompositionCopy::Make의 것, OutOfMemory.
    Result<void> Store(ClipRetargetItem& item) noexcept;

    // 만든 컴포지션을 열어 어긴 규칙을 item.compositionIssues에 적고 경고한다. 오류
    // (item.diagnostic): 여는 오류, CollectAnimationCompositionIssues의 것.
    Result<void> Check(ClipRetargetItem& item) noexcept;

private:
    Result<void> CheckTarget(ClipRetargetItem& item) noexcept;

    AssetService* service_;
    const AssetDatabaseLock* lock_;
    const OpenedRetarget* assets_;
    Allocator* allocator_;
    Array<PackageAssetRemap> remap_;
    ObjectHandle source_;
    // 원본이 파생 컴포지션이다. 새 에셋은 부모와 합친 독립 컴포지션이 된다.
    bool isChild_ = false;
};

} // namespace rocks::clip_retarget
