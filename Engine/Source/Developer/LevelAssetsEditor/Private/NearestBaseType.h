#pragma once

#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>

namespace rocks::level_detail {

// base 사슬을 따라 올라가는 최대 단계다(등록이 순환을 막는다 — 넘으면 깨진 레코드다).
inline constexpr usize MaxBaseTypeDepth = 256;

// type부터 base로 올라가며 matches(TypeId)가 처음 참인 타입이다. 없으면 빈 타입이다. 오류: 타입
// 조회 오류(사슬 중간 타입이 등록되지 않음 등), 사슬이 MaxBaseTypeDepth를 넘음 CorruptData.
template <class Matches>
Result<TypeId> NearestBaseType(TypeRegistry& types, TypeId type, Matches&& matches) noexcept {
    TypeId current = type;
    for (usize depth = 0; depth < MaxBaseTypeDepth; ++depth) {
        if (current == TypeId{} || matches(current)) {
            return Result<TypeId>::Success(current);
        }

        auto lease = types.Acquire(current);
        if (!lease) {
            return Result<TypeId>::Failure(lease.Error());
        }

        current = lease.Value().Schema().baseType;
    }

    return Result<TypeId>::Failure(ErrorCode::CorruptData);
}

} // namespace rocks::level_detail
