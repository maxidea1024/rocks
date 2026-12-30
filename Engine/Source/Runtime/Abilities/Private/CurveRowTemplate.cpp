#include <Abilities/CurveRowTemplate.h>
#include <Core/Move.h>
#include <CurveAssets/CurveTableAsset.h>

namespace rocks {

Result<SharedPtr<const CurveRowTemplate>>
CurveRowTemplate::Copy(const CurveTableAsset& table, Name row, Allocator& allocator) noexcept {
    using Copied = Result<SharedPtr<const CurveRowTemplate>>;
    const PlainCurve* const plain = table.FindPlainRow(row);
    const TangentCurve* const tangent = table.FindTangentRow(row);
    if (plain == nullptr && tangent == nullptr) {
        return Copied::Failure(ErrorCode::NotFound);
    }

    auto made = SharedPtr<CurveRowTemplate>::TryMake(allocator);
    if (!made) {
        return Copied::Failure(made.Error());
    }

    CurveRowTemplate& copy = *made.Value();
    const auto copied = plain != nullptr ? copy.plain_.Emplace(allocator).TryCopyFrom(*plain)
                                         : copy.tangent_.Emplace(allocator).TryCopyFrom(*tangent);
    if (!copied) {
        return Copied::Failure(copied.Error());
    }

    return Copied::Success(SharedPtr<const CurveRowTemplate>(Move(made.Value())));
}

} // namespace rocks
