#pragma once

#include <Core/Delegate.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <SkeletonView/BoneDrawSizeControl.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class TransactionHistory;

// 메시가 없을 때의 값이다(SkeletalMesh::boneDrawSize의 처음 값).
inline constexpr double BoneDrawSizeDefault = 1.0;

// 미리 보기에 보이는 메시의 본 크기다(Docs/Design/AnimationGraph 23.8.1절 —
// SkeletalMesh::boneDrawSize). 창의 에셋이 아니라 메시를 고친다. 끄는 동안의 값은 이 창에만 보이고,
// 확정하면 창의 실행 취소 한 단계로 메시에 쓴다. UI 스레드 전용이다.
//
// 사용 예:
//   size.Start({.packages = &packages, .history = &history, .onChanged = redraw});
//   size.Follow(mesh, value.boneDrawSize);   // 메시를 읽을 때마다
//   size.SetLocked(preview.IsFollowing());
class AnimationBoneDrawSize final : public BoneDrawSizeControl {
public:
    // 포인터는 Release까지 산다. onChanged는 조작으로 보일 값이 바뀔 때 부른다.
    struct StartArgs {
        EditorPackageSet* packages = nullptr;
        TransactionHistory* history = nullptr;
        Delegate<void()> onChanged{};
    };

    // 재료가 모자라면 고칠 수 없다.
    void Start(StartArgs&& args) noexcept;
    void Release() noexcept;

    // 보이는 메시와 그 값이다. 메시가 바뀌면 끌던 값은 버린다. 빈 mesh면 처음 값이고 고칠 수 없다.
    void Follow(ObjectHandle mesh, double saved) noexcept;

    // 참인 동안 고칠 수 없다.
    void SetLocked(bool locked) noexcept {
        isLocked_ = locked;
    }

    bool IsLocked() const noexcept {
        return isLocked_;
    }

    // --- BoneDrawSizeControl ---
    ObjectHandle Mesh() const noexcept override {
        return mesh_;
    }

    double Value() const noexcept override {
        return preview_.ValueOr(saved_);
    }

    bool CanEdit() const noexcept override;
    void Preview(double size) noexcept override;
    void CancelPreview() noexcept override;
    void Commit(double size) noexcept override;

private:
    Result<void> Write(float size) noexcept;
    void ShowPreview(const Optional<double>& size) noexcept;

    StartArgs args_{};
    ObjectHandle mesh_{};
    double saved_ = BoneDrawSizeDefault;
    Optional<double> preview_{};
    bool isLocked_ = false;
};

} // namespace rocks::editor
