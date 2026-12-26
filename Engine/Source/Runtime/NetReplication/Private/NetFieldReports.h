#pragma once

#include <Core/Containers/Array.h>
#include <Core/Guid.h>
#include <Meta/TypeSchema.h>
#include <NetBase/NetMemory.h>

namespace rocks::net {

// 타입의 필드마다 한 번만 로그로 알리게 한다.
class NetFieldReports {
public:
    NetFieldReports() noexcept : reported_(NetAllocator()) {
    }

    // 처음이면 참이고 적어 둔다. 적어 둘 자리나 메모리가 없으면 거짓이다.
    bool TakeFirst(TypeId type, const Guid& field) noexcept {
        for (const Entry& known : reported_) {
            if (known.type == type && known.field == field) {
                return false;
            }
        }

        return reported_.Size() < MaxEntries &&
               static_cast<bool>(reported_.TryPushBack(Entry{type, field}));
    }

private:
    // 고칠 것이 이보다 많으면 로그를 더 읽지 않는다. 훑는 시간도 여기서 묶인다.
    static constexpr usize MaxEntries = 256;

    struct Entry {
        TypeId type{};
        Guid field{};
    };

    Array<Entry> reported_;
};

} // namespace rocks::net
