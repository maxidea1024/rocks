#include "StateTreeExecutionCore.h"

#include <Core/Move.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/StateTreeInstanceData.h>

// 다른 실행을 host로 두는 실행이다(Docs/Design/StateTree 11.16절).
namespace rocks {

Result<void> StateTreeInstanceData::Initialize(SharedPtr<const StateTreeTemplate> templ,
                                               const StateTreeExecutionContext& parent) noexcept {
    StateTreeInstanceData& host = parent.InstanceData();
    // 비우기 전에 본다. 자기 위의 실행을 비우면 parent가 돌던 tree가 사라진다.
    for (const StateTreeInstanceData* data = &host; data != nullptr; data = data->host_) {
        if (data == this) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (host.template_.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto made = Initialize(Move(templ)); !made) {
        return made;
    }

    host_ = &host;
    hostTree_ = parent.core_ != nullptr ? parent.core_->CurrentTreeId() : 0;
    return Result<void>::Success();
}

bool StateTreeInstanceData::IsHostedBy(ObjectHandle asset) const noexcept {
    uint32 tree = hostTree_;
    for (const StateTreeInstanceData* data = host_; data != nullptr; data = data->host_) {
        const StateTreeInstanceTree* running = data->FindTree(tree);
        if (running == nullptr && !data->trees_.IsEmpty()) {
            running = data->trees_[0].Get();
        }

        while (running != nullptr) {
            if (running->templ->Asset() == asset) {
                return true;
            }

            running = data->FindTree(running->callerTreeId);
        }

        tree = data->hostTree_;
    }

    return false;
}

} // namespace rocks
