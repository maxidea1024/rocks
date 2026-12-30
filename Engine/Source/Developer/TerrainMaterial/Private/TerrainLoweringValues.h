#pragma once

#include <Core/Error.h>
#include <Core/Result.h>
#include <MaterialCompiler/MaterialIrValue.h>

namespace rocks::terrain_material {

// lowering 함수가 계산을 이어 쓰게 하는 도우미다. 시스템 오류는 첫 것만 남기고 NoIrValue로 잇는다
// (NoIrValue가 든 계산은 진단 없이 NoIrValue다).
//
// 사용 예:
//   LoweringValues values;
//   const IrValueId mask = values.Take(context.Subtract(one, weight));
//   if (values.Failed()) { return values.Failure(); }
class LoweringValues {
public:
    material::IrValueId Take(const Result<material::IrValueId>& value) noexcept {
        if (value) {
            return value.Value();
        }

        if (error_ == ErrorCode::None) {
            error_ = value.Error();
        }

        return material::NoIrValue;
    }

    bool Failed() const noexcept {
        return error_ != ErrorCode::None;
    }

    Result<void> Failure() const noexcept {
        return Result<void>::Failure(error_);
    }

private:
    ErrorCode error_ = ErrorCode::None;
};

} // namespace rocks::terrain_material
