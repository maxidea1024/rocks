#include "ExchangeRigCurveProperty.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Curves/CurveTypes.generated.h>
#include <Curves/TangentCurve.generated.h>
#include <Meta/GeneratedType.h>

#include "ExchangeCurve.h"
#include "ExchangeJsonRead.h"

namespace rocks::exchange_detail {

namespace exchange_rig_curve_property {

Result<void> SetConstant(double value, TangentCurve& out) noexcept {
    if (!math::IsFinite(static_cast<float>(value))) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const auto added = out.TryAddKey(0.0f, static_cast<float>(value));
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

Result<Array<uint8>> WriteKey(const TangentCurveKey& key, Allocator& allocator) noexcept {
    nodegraph::NodePropertyWriter writer(allocator, GeneratedType<TangentCurveKey>::Schema());
    auto done = writer.WriteFloat("time", key.time);
    done = done ? writer.WriteFloat("value", key.value) : Move(done);
    done = done ? writer.WriteEnum("interp", key.interp) : Move(done);
    done = done ? writer.WriteEnum("tangentMode", key.tangentMode) : Move(done);
    done = done ? writer.WriteEnum("tangentWeight", key.tangentWeight) : Move(done);
    done = done ? writer.WriteFloat("arriveTangent", key.arriveTangent) : Move(done);
    done = done ? writer.WriteFloat("arriveTangentWeight", key.arriveTangentWeight) : Move(done);
    done = done ? writer.WriteFloat("leaveTangent", key.leaveTangent) : Move(done);
    done = done ? writer.WriteFloat("leaveTangentWeight", key.leaveTangentWeight) : Move(done);
    return done ? writer.Finish() : Result<Array<uint8>>::Failure(done.Error());
}

Result<void> ReadCurve(JsonValue value, Allocator& allocator, TangentCurve& out) noexcept {
    if (value.IsNumber()) {
        const auto number = value.TryGetDouble();
        return number ? SetConstant(number.Value(), out)
                      : Result<void>::Failure(ErrorCode::CorruptData);
    }

    auto read = ReadExchangeCurve(DumpedMember(value, "EditorCurveData"), allocator, out,
                                  ExchangeCurveNames::Dumped);
    // UE는 키가 없는 곡선에서만 기본값을 쓴다.
    return read && out.KeyCount() == 0 && out.defaultValue.HasValue()
               ? SetConstant(*out.defaultValue, out)
               : Move(read);
}

} // namespace exchange_rig_curve_property

Result<void> WriteExchangeRigCurve(nodegraph::NodePropertyWriter& writer, StringView field,
                                   JsonValue value, Allocator& allocator) noexcept {
    using namespace exchange_rig_curve_property;

    TangentCurve curve(allocator);
    if (auto read = ReadCurve(value, allocator, curve); !read) {
        return read;
    }

    Array<Array<uint8>> keys(allocator);
    for (const TangentCurveKey& key : curve.Keys()) {
        auto record = WriteKey(key, allocator);
        if (!record) {
            return Result<void>::Failure(record.Error());
        }

        if (auto kept = keys.TryPushBack(Move(record.Value())); !kept) {
            return kept;
        }
    }

    const TypeSchema& schema = GeneratedType<TangentCurve>::Schema();
    nodegraph::NodePropertyWriter record(allocator, schema);
    auto done =
        record.WriteRecordArray("keys_", GeneratedType<TangentCurveKey>::Schema(), keys.View());
    done = done ? record.WriteEnum("preExtrapolation", curve.preExtrapolation) : Move(done);
    done = done ? record.WriteEnum("postExtrapolation", curve.postExtrapolation) : Move(done);
    const auto bytes = done ? record.Finish() : Result<Array<uint8>>::Failure(done.Error());
    return bytes ? writer.WriteRecord(field, schema, bytes.Value().View())
                 : Result<void>::Failure(bytes.Error());
}

} // namespace rocks::exchange_detail
