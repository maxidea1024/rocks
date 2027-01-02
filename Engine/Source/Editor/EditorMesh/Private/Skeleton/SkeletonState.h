#pragma once

#include "SkeletonSocketPreview.h"
#include "SkeletonWatch.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <EditorBackend/Documents/DocumentListener.h>
#include <Object/ObjectHandle.h>
#include <SkeletonView/SkeletonModel.h>
#include <SkeletonView/SkeletonModelSource.h>
#include <SkeletonView/SkeletonSelection.h>
#include <SkeletonView/SkeletonTreeFilter.h>

namespace rocks::editor {

class EditDocument;

// 스킨 메시 창의 스켈레톤 상태다(Docs/Design/MeshEditor 17.3절): 메시와 스켈레톤을 합친 모델과 고른
// 항목이다. Skeleton 탭과 viewport가 함께 본다. 메시 문서나 스켈레톤이 바뀌면 다시 읽고, 고른 것은
// 이름으로 남긴다. 소유 스레드 전용이다.
//
// 에셋을 읽지 못하면 모델을 비우고 Warning을 남긴다. 다시 읽을 때까지 되풀이하지 않는다.
//
// 사용 예:
//   auto state = SharedPtr<SkeletonState>::TryMake(allocator, allocator);
//   state.Value()->Start({.document = document, .mesh = mesh});
//   state.Value()->OnModelChanged().TryAddRaw(this, &SkeletonTree::Sync);
class SkeletonState final : public SkeletonModelSource, private DocumentListener {
public:
    // document는 Release까지 산다. mesh는 그 문서의 SkeletalMesh다.
    struct StartArgs {
        EditDocument* document = nullptr;
        ObjectHandle mesh{};
    };

    explicit SkeletonState(Allocator& allocator) noexcept;
    ~SkeletonState() noexcept override;

    SkeletonState(const SkeletonState&) = delete;
    SkeletonState& operator=(const SkeletonState&) = delete;

    // 에셋을 읽고 듣기 시작한다. 읽지 못해도 시작하고 모델이 비어 있다. 오류: 재료가 모자람
    // InvalidArgument, 두 번 AlreadyExists, 구독의 오류.
    Result<void> Start(const StartArgs& args) noexcept;
    // 문서를 놓는다. 모델과 고른 것은 마지막 값으로 남아서 아직 살아 있는 요소가 읽어도 된다.
    void Release() noexcept;

    const SkeletonModel& Model() const noexcept override {
        return model_;
    }

    SkeletonSelection& Selection() noexcept {
        return selection_;
    }

    const SkeletonSelection& Selection() const noexcept {
        return selection_;
    }

    // 화면의 LOD가 바뀌었을 때 그 LOD의 본 이름이다(SkeletonModel::SetLodBones). 에셋을 다시 읽은
    // 뒤에도 쓴다. 오류: 할당 실패(앞의 값이 남는다).
    Result<void> SetLodBones(Span<const Name> required, Span<const Name> weighted) noexcept;

    // 보일 소켓이다. Skeleton 탭의 거르기이고 viewport도 따른다(17.5절 6).
    SkeletonSocketFilter SocketFilter() const noexcept {
        return socketFilter_;
    }

    // OnModelChanged로 알린다.
    void SetSocketFilter(SkeletonSocketFilter filter) noexcept;

    // 모델의 보이는 값이나 소켓 거르기가 바뀔 때마다 부른다. 고른 것은 그 앞에 새 모델에 맞춰져
    // 있으므로, 듣는 쪽은 고른 것도 다시 읽는다(없어진 것을 뺀 것은 따로 알리지 않는다).
    MulticastDelegate<void()>& OnModelChanged() noexcept override {
        return modelChanged_;
    }

    // 블렌드 프로필 말고 보이는 값이나 소켓 거르기가 바뀔 때마다 오르는 번호다. OnModelChanged에서
    // 번호가 그대로면 프로필만 바뀐 것이라, 듣는 쪽이 행을 다시 만들지 않아도 된다.
    uint64 ItemsRevision() const noexcept {
        return itemsRevision_;
    }

    // 에셋을 다시 읽을 때마다 부른다. 모델에 없는 값(Force Always Animated 등)만 바뀌었어도 부른다.
    // 모델과 고른 것은 이미 새 값이고, 모델도 달라졌으면 OnModelChanged가 뒤따른다.
    MulticastDelegate<void()>& OnAssetsRead() noexcept {
        return assetsRead_;
    }

    // ---- 끄는 동안의 값 ----

    // 두 에셋은 그대로 두고 모델의 소켓 하나를 preview의 자리에 보인다. 앞의 미리 보기는 되돌린다.
    // 에셋을 다시 읽으면(누가 고치든) 끝난다. 없는 소켓이면 아무것도 바꾸지 않고 거짓이다.
    //
    // 사용 예(gizmo):
    //   state.PreviewSocket({.socket = socket, .value = moved});   // 움직일 때마다
    //   editing.CommitPreview("Translate Socket");                 // 놓을 때 한 번 쓴다
    bool PreviewSocket(const SkeletonSocketPreview& preview) noexcept;
    // 에셋의 자리로 되돌린다. 미리 보는 것이 없으면 아무것도 하지 않는다.
    void EndPreview() noexcept;

    const Optional<SkeletonSocketPreview>& Preview() const noexcept {
        return preview_;
    }

    // 미리 보는 소켓의 에셋 자리다.
    const SkeletonSocketPlace& PreviewStart() const noexcept {
        return previewStart_;
    }

    // 미리 보기가 바뀌거나 끝날 때마다 부른다. 끝나면서 모델도 달라졌으면 OnModelChanged만 부른다.
    MulticastDelegate<void()>& OnPreviewChanged() noexcept {
        return previewChanged_;
    }

private:
    // 모델의 자리를 되돌리고 미리 보기를 잊는다. 미리 보고 있었으면 참이다.
    bool DropPreview() noexcept;
    void OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept override;
    // 에셋을 다시 읽고, 달라졌으면 바꾸고 알린다.
    void Refresh() noexcept;
    void ReadInto(SkeletonModel& out) noexcept;
    Result<void> Read(SkeletonModel& out) noexcept;

    Allocator& allocator_;
    EditDocument* document_ = nullptr;
    ObjectHandle mesh_{};
    SkeletonWatch watch_;
    SkeletonModel model_;
    SkeletonSelection selection_;
    Array<Name> requiredBones_;
    Array<Name> weightedBones_;
    bool hasLodBones_ = false;
    SkeletonSocketFilter socketFilter_ = SkeletonSocketFilter::Active;
    // 마지막 읽기가 실패했고 이미 알렸다.
    bool readFailed_ = false;
    uint64 itemsRevision_ = 0;
    MulticastDelegate<void()> modelChanged_;
    MulticastDelegate<void()> assetsRead_;
    Optional<SkeletonSocketPreview> preview_{};
    SkeletonSocketPlace previewStart_{};
    MulticastDelegate<void()> previewChanged_;
};

} // namespace rocks::editor
