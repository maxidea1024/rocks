#pragma once

#include "SkeletonState.h"
#include "SkeletonViewOptions.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <SkeletonView/SkeletonTreeSource.h>

namespace rocks::editor {

// 스킨 메시 창의 상태와 보기 옵션을 스켈레톤 트리가 읽는 모양으로 묶는다(Docs/Design/AnimationGraph
// 23.8.2절). 둘을 함께 쥐므로 창을 닫은 뒤에도 트리가 물을 수 있다. 소유 스레드 전용이다.
class MeshSkeletonTreeSource final : public SkeletonTreeSource {
public:
    MeshSkeletonTreeSource(SharedPtr<SkeletonState> state,
                           SharedPtr<SkeletonViewOptions> options) noexcept
        : state_(Move(state)), options_(Move(options)) {
    }

    const SkeletonModel& Model() const noexcept override {
        return state_->Model();
    }

    SkeletonSelection& Selection() noexcept override {
        return state_->Selection();
    }

    SkeletonSocketFilter SocketFilter() const noexcept override {
        return state_->SocketFilter();
    }

    void SetSocketFilter(SkeletonSocketFilter filter) noexcept override {
        state_->SetSocketFilter(filter);
    }

    SkeletonViewSettings Options() const noexcept override {
        return options_->Value();
    }

    bool CanEditOptions() const noexcept override {
        return options_->CanEdit();
    }

    void ToggleOption(SkeletonViewFlag flag) noexcept override {
        // 실패는 옵션이 Warning으로 남긴다.
        (void)options_->Toggle(flag);
    }

    uint64 ItemsRevision() const noexcept override {
        return state_->ItemsRevision();
    }

    MulticastDelegate<void()>& OnModelChanged() noexcept override {
        return state_->OnModelChanged();
    }

private:
    SharedPtr<SkeletonState> state_;
    SharedPtr<SkeletonViewOptions> options_;
};

} // namespace rocks::editor
