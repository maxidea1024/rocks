#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks::rig_nodes {

// 노드의 속성 여럿을 차례로 읽는다. 적지 않은 필드는 준 값을 그대로 둔다. 하나가 틀리면 그 뒤는
// 읽지 않고 Finish가 그 오류를 돌려준다.
//
// 사용 예:
//   return RigPropertyFields(properties)
//       .Bool("keepsOffset", out.keepsOffset)
//       .Enum("rotationOrder", RigRotationOrder::ZYX, out.rotationOrder)
//       .Finish();
class RigPropertyFields {
public:
    explicit RigPropertyFields(nodegraph::NodePropertyReader& properties) noexcept
        : properties_(properties) {
    }

    RigPropertyFields(const RigPropertyFields&) = delete;
    RigPropertyFields& operator=(const RigPropertyFields&) = delete;

    RigPropertyFields& Bool(StringView field, bool& value) noexcept {
        if (isRight_) {
            auto read = properties_.ReadBool(field, value);
            if (read) {
                value = read.Value();
            } else {
                Stop(read.Error());
            }
        }

        return *this;
    }

    // last는 E의 마지막 값이다. 그보다 크거나 음수인 값은 InvalidArgument다.
    template <typename E>
    RigPropertyFields& Enum(StringView field, E last, E& value) noexcept {
        if (isRight_) {
            auto read = properties_.ReadInteger(field, static_cast<int64>(value));
            if (!read) {
                Stop(read.Error());
            } else if (read.Value() < 0 || read.Value() > static_cast<int64>(last)) {
                Stop(ErrorCode::InvalidArgument);
            } else {
                value = static_cast<E>(read.Value());
            }
        }

        return *this;
    }

    Result<void> Finish() const noexcept {
        return isRight_ ? Result<void>::Success() : Result<void>::Failure(error_);
    }

private:
    void Stop(ErrorCode error) noexcept {
        isRight_ = false;
        error_ = error;
    }

    nodegraph::NodePropertyReader& properties_;
    ErrorCode error_ = ErrorCode::InvalidArgument;
    bool isRight_ = true;
};

} // namespace rocks::rig_nodes
