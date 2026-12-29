#pragma once

#include <Base/Types.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Result.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks::animation_nodes {

// 속성 여러 칸을 차례로 읽는다. 처음 난 오류를 기억하고 그 뒤로는 읽지 않는다. 적히지 않은 칸은
// 받은 값 그대로다.
//
// 사용 예:
//   AnimationPropertyFields fields(reader.Properties());
//   fields.Float("scale", out.scale);
//   fields.Count("inputCount", 1, MaxIndexedPins, out.inputCount);
//   return fields.Finish();
class AnimationPropertyFields {
public:
    explicit AnimationPropertyFields(nodegraph::NodePropertyReader& properties) noexcept
        : properties_(properties) {
    }

    void Bool(StringView field, bool& value) noexcept {
        if (error_ == ErrorCode::None) {
            Take(properties_.ReadBool(field, value), value);
        }
    }

    // 유한하지 않으면 InvalidArgument다.
    void Float(StringView field, float& value) noexcept {
        if (error_ == ErrorCode::None) {
            Take(properties_.ReadFloat(field, value), value);
            Check(math::IsFinite(value));
        }
    }

    // [minimum, maximum] 밖이면 InvalidArgument다.
    void Count(StringView field, uint32 minimum, uint32 maximum, uint32& value) noexcept {
        int64 read = value;
        Integer(field, read);
        Check(read >= minimum && read <= maximum);
        if (error_ == ErrorCode::None) {
            value = static_cast<uint32>(read);
        }
    }

    // [minimum, maximum] 밖이면 InvalidArgument다.
    void Integer32(StringView field, int32 minimum, int32 maximum, int32& value) noexcept {
        int64 read = value;
        Integer(field, read);
        Check(read >= minimum && read <= maximum);
        if (error_ == ErrorCode::None) {
            value = static_cast<int32>(read);
        }
    }

    // 0에서 count−1까지의 번호가 아니면 InvalidArgument다.
    template <typename T>
    void Enum(StringView field, uint32 count, T& value) noexcept {
        int64 read = static_cast<int64>(value);
        Integer(field, read);
        Check(read >= 0 && read < count);
        if (error_ == ErrorCode::None) {
            value = static_cast<T>(read);
        }
    }

    Result<void> Finish() const noexcept {
        return error_ == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error_);
    }

private:
    void Integer(StringView field, int64& value) noexcept {
        if (error_ == ErrorCode::None) {
            Take(properties_.ReadInteger(field, value), value);
        }
    }

    template <typename T>
    void Take(const Result<T>& read, T& value) noexcept {
        if (read) {
            value = read.Value();
        } else {
            error_ = read.Error();
        }
    }

    void Check(bool valid) noexcept {
        if (error_ == ErrorCode::None && !valid) {
            error_ = ErrorCode::InvalidArgument;
        }
    }

    nodegraph::NodePropertyReader& properties_;
    ErrorCode error_ = ErrorCode::None;
};

} // namespace rocks::animation_nodes
