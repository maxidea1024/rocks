#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <NetReplication/NetInputSchema.h>
#include <NetReplication/NetTypeSchema.h>

namespace rocks::net {

// 복제 타입에 짧은 번호를 매긴다(Docs/Design/GameNetworking 6.17절). 안정 타입 ID 순의 자리가
// 번호라, 양쪽이 같은 타입을 넣으면 넣은 순서와 무관하게 번호가 같다.
//
// 만든 뒤에는 바뀌지 않는다. 핫 리로드로 타입의 revision이 바뀌어도 번호는 그대로다.
//
// 사용 예:
//   const SharedPtr<const NetTypeSchema> types[] = {actor, mesh};
//   auto table = NetSchemaTable::TryMake(types);
//   const uint32 number = table.Value().Find(typeId);
//
// 입력 타입(NetInput)은 번호를 따로 매긴다. 조종하는 묶음의 구성을 알릴 때 쓴다.
class NetSchemaTable {
public:
    static constexpr uint32 NotFound = NumericLimits<uint32>::Max();

    // 오류: 빈 포인터나 같은 타입이 두 번 있으면 InvalidArgument, OutOfMemory.
    ROCKS_NETREPLICATION_API static Result<NetSchemaTable>
    TryMake(Span<const SharedPtr<const NetTypeSchema>> types,
            Span<const SharedPtr<const NetInputSchema>> inputs = {}) noexcept;

    ROCKS_NETREPLICATION_API NetSchemaTable() noexcept;

    uint32 Count() const noexcept {
        return static_cast<uint32>(types_.Size());
    }

    const SharedPtr<const NetTypeSchema>& At(uint32 number) const noexcept {
        return types_[number];
    }

    // 없으면 NotFound다.
    ROCKS_NETREPLICATION_API uint32 Find(TypeId type) const noexcept;

    // 안정 타입 ID 순이다.
    Span<const SharedPtr<const NetInputSchema>> Inputs() const noexcept {
        return inputs_.View();
    }

    // Inputs()에서의 자리다. 없으면 NotFound다.
    ROCKS_NETREPLICATION_API uint32 FindInputNumber(TypeId type) const noexcept;
    // 없으면 null이다.
    ROCKS_NETREPLICATION_API SharedPtr<const NetInputSchema> FindInput(TypeId type) const noexcept;

private:
    Array<SharedPtr<const NetTypeSchema>> types_;
    Array<SharedPtr<const NetInputSchema>> inputs_;
};

} // namespace rocks::net
