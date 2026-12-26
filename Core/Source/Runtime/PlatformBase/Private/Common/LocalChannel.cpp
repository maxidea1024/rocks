#include "LocalChannelInternal.h"

#include <Platform/Memory.h>

namespace rocks::platform {
namespace detail {

bool IsLocalChannelPrefix(const char* prefix, usize bytes) noexcept {
    if (prefix == nullptr || bytes == 0 || bytes > MaxLocalChannelPrefixBytes) {
        return false;
    }

    for (usize i = 0; i < bytes; ++i) {
        const char c = prefix[i];
        const bool allowed = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                             (c >= '0' && c <= '9') || c == '-' || c == '_';
        if (!allowed) {
            return false;
        }
    }

    return true;
}

LocalChannelName MakeLocalChannelName(const char* prefix, usize prefixBytes,
                                      uint32 processId) noexcept {
    LocalChannelName name;
    MemoryCopy(name.text, prefix, prefixBytes);
    name.bytes = prefixBytes;
    name.text[name.bytes++] = '-';

    char digits[10];
    usize digitCount = 0;
    do {
        digits[digitCount++] = static_cast<char>('0' + processId % 10u);
        processId /= 10u;
    } while (processId != 0);

    while (digitCount != 0) {
        name.text[name.bytes++] = digits[--digitCount];
    }

    return name;
}

uint32 ParseLocalChannelName(const char* prefix, usize prefixBytes, const char* name,
                             usize nameBytes) noexcept {
    if (nameBytes < prefixBytes + 2u || nameBytes >= LocalChannelNameCapacity ||
        MemoryCompare(name, prefix, prefixBytes) != 0 || name[prefixBytes] != '-' ||
        name[prefixBytes + 1u] == '0') {
        return 0;
    }

    uint64 value = 0;
    for (usize i = prefixBytes + 1u; i < nameBytes; ++i) {
        if (name[i] < '0' || name[i] > '9') {
            return 0;
        }

        value = value * 10u + static_cast<uint64>(name[i] - '0');
        if (value > NumericLimits<uint32>::Max()) {
            return 0;
        }
    }

    return static_cast<uint32>(value);
}

} // namespace detail

LocalConnection::~LocalConnection() noexcept {
    Close();
}

LocalConnection::LocalConnection(LocalConnection&& other) noexcept : state_(other.state_) {
    other.state_ = nullptr;
}

LocalConnection& LocalConnection::operator=(LocalConnection&& other) noexcept {
    if (this != &other) {
        Close();
        state_ = other.state_;
        other.state_ = nullptr;
    }

    return *this;
}

LocalListener::~LocalListener() noexcept {
    Close();
}

} // namespace rocks::platform
