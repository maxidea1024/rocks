#pragma once

#include <Core/Guid.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

// 임포터가 만드는 그래프, 노드, 주석의 식별자다. 같은 에셋을 다시 가져와도 같은 값이어야 편집기의
// 선택과 되돌리기가 이어진다.
namespace rocks::exchange_detail {

// 주 그래프의 종류 문자열이다.
inline constexpr StringView MainGraphRole = "graph:main";

// parts를 \0으로 이어 Hasher로 해시한 값의 앞 128비트다. 0이면 1이다(NodeGraph GI11은 0을 빈 값으로
// 본다).
template <typename Hasher>
Guid HashGuid(Span<const StringView> parts) noexcept {
    constexpr usize HalfBytes = 8;
    constexpr uint32 ByteBits = 8;

    Hasher hasher;
    const uint8 separator = 0;
    for (usize index = 0; index < parts.Size(); ++index) {
        if (index != 0) {
            hasher.Update(Span<const uint8>(&separator, 1));
        }

        const StringView part = parts[index];
        hasher.Update(
            Span<const uint8>(reinterpret_cast<const uint8*>(part.Data()), part.ByteCount()));
    }

    const auto digest = hasher.Finish();
    uint64 high = 0;
    uint64 low = 0;
    for (usize index = 0; index < HalfBytes; ++index) {
        high = (high << ByteBits) | digest.bytes[index];
        low = (low << ByteBits) | digest.bytes[HalfBytes + index];
    }

    Guid id{high, low};
    if (id == Guid{}) {
        id.low = 1;
    }

    return id;
}

// owner(에셋의 UE 경로) 안에서 role과 name으로 정해지는 식별자다. Control Rig 함수의 id만 다른
// 에셋이 가리키므로, 해시 함수나 이름의 규칙을 바꾸면 함수를 부르는 rig도 다시 임포트해야 한다.
inline Guid ContentGuid(StringView owner, StringView role, StringView name) noexcept {
    const StringView parts[] = {owner, role, name};
    return HashGuid<ContentHasher>(Span<const StringView>(parts));
}

} // namespace rocks::exchange_detail
