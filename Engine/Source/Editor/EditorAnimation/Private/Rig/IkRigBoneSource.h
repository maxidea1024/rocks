#pragma once

#include "IkRigMesh.h"

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <SkeletonView/SkeletonModel.h>
#include <SkeletonView/SkeletonModelSource.h>

namespace rocks::editor {

// 본 고르는 판에 rig의 미리 보기 메시를 보인다(Docs/Design/IkRig 6.10절). 메시가 없으면 빈
// 모델이다. 판이 창보다 오래 남아도 되게 메시를 함께 쥔다. UI 스레드 전용이다.
//
// 사용 예:
//   bones->Show(state.Mesh());   // IkRigState::Update 뒤, 프레임마다
class IkRigBoneSource final : public SkeletonModelSource {
public:
    explicit IkRigBoneSource(Allocator& allocator) noexcept
        : empty_(allocator), changed_(allocator) {
    }

    // mesh의 본으로 바꾼다. 같은 메시면 아무 일도 하지 않는다.
    void Show(const SharedPtr<const IkRigMesh>& mesh) noexcept {
        if (mesh_.Get() != mesh.Get()) {
            mesh_ = mesh;
            changed_.Broadcast();
        }
    }

    const SkeletonModel& Model() const noexcept override {
        return mesh_ ? mesh_->Model() : empty_;
    }

    MulticastDelegate<void()>& OnModelChanged() noexcept override {
        return changed_;
    }

private:
    SkeletonModel empty_;
    SharedPtr<const IkRigMesh> mesh_;
    MulticastDelegate<void()> changed_;
};

} // namespace rocks::editor
