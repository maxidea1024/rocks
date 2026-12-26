#pragma once

#include "../MeshEditTarget.h"

#include <Core/Delegate.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <EditorBackend/Documents/DocumentListener.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class EditCommands;
class EditDocument;

// 본 크기의 가장 작은 값이다(UE SetBoneDrawSize).
inline constexpr double MinBoneDrawSize = 0.001;

// 스킨 메시 에셋에 있는 본 크기다(Docs/Design/MeshEditor 17.5절 5 — SkeletalMesh::boneDrawSize).
// 숫자 칸을 끄는 동안의 값은 화면에만 있고, 확정할 때 실행 취소 기록 하나로 메시에 쓴다. 문서가
// 바뀌면 다시 읽는다. 소유 스레드 전용이다.
//
// 사용 예:
//   size.Start({.document = document, .commands = commands, .mesh = mesh, .packages = packages,
//               .onChanged = redraw});
//   spin->SetOnChanged(...size.Preview(value)...);
//   spin->SetOnCommitted(...size.Commit(value)...);
class BoneDrawSize final : private DocumentListener {
public:
    // 포인터는 Release까지 산다. packages가 null이면 고칠 수 없다. onChanged는 보일 값이 바뀔
    // 때마다 부른다.
    struct StartArgs {
        EditDocument* document = nullptr;
        EditCommands* commands = nullptr;
        ObjectHandle mesh{};
        EditorPackageSet* packages = nullptr;
        Delegate<void()> onChanged{};
    };

    BoneDrawSize() noexcept = default;
    ~BoneDrawSize() noexcept;

    BoneDrawSize(const BoneDrawSize&) = delete;
    BoneDrawSize& operator=(const BoneDrawSize&) = delete;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists, 듣기의 할당 실패.
    Result<void> Start(StartArgs&& args) noexcept;
    void Release() noexcept;

    // 그릴 크기(cm)다.
    double Value() const noexcept {
        return preview_.ValueOr(saved_);
    }

    // 메시를 고칠 수 있는지다.
    bool CanEdit() const noexcept;

    // 메시를 고치지 않고 화면에만 보인다. MinBoneDrawSize보다 작으면 그 값이다.
    void Preview(double size) noexcept;
    // 메시의 값으로 돌아간다.
    void CancelPreview() noexcept;
    // 메시에 쓴다. 지금 값과 같으면 아무것도 쓰지 않는다. 실패하면 Warning을 남기고 메시의 값으로
    // 돌아간다.
    void Commit(double size) noexcept;

private:
    void OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept override;
    // 메시의 값을 다시 읽는다. 읽지 못하면 Warning을 남기고 앞 값을 둔다.
    void Read() noexcept;
    Result<void> Write(float size) noexcept;

    StartArgs args_{};
    MeshEditTarget target_;
    double saved_ = 1.0;
    Optional<double> preview_{};
};

} // namespace rocks::editor
