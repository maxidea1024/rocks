#pragma once

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Crypto/Bytes.h>
#include <NetBase/NetMemory.h>

namespace rocks::net {

// 비밀번호 같은 글의 사본이다. 없앨 때 메모리를 지운다.
class NetSecretText {
public:
    NetSecretText() noexcept = default;

    ~NetSecretText() noexcept {
        if (!bytes_.IsEmpty()) {
            crypto::SecureZero(Span<uint8>(bytes_.Data(), bytes_.Size()));
        }
    }

    NetSecretText(const NetSecretText&) = delete;
    NetSecretText& operator=(const NetSecretText&) = delete;

    // 한 번만 부른다. 오류: OutOfMemory.
    Result<void> TryAssign(StringView text) noexcept {
        return bytes_.TryAppend(
            Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
    }

    bool IsEmpty() const noexcept {
        return bytes_.IsEmpty();
    }

    StringView View() const noexcept {
        return StringView(reinterpret_cast<const char*>(bytes_.Data()), bytes_.Size());
    }

private:
    Array<uint8> bytes_{NetAllocator()};
};

} // namespace rocks::net
