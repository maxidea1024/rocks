#pragma once

#include <NetBase/NetBitReader.h>
#include <NetBase/NetBitWriter.h>

namespace rocks::net {

// Message frame의 내용 앞에 붙는 머리다(Docs/Design/GameNetworking 3.6·7.64절). byte 경계까지
// 채운다. 신뢰 메시지 흐름, 캡처의 가림, 캡처를 읽는 도구가 함께 쓴다.
//
// 사용 예:
//   NetBitReader content(frame.content);
//   NetMessageHead head;
//   if (head.Read(content)) { Show(head.sequence, head.fragment, content.RemainingBits() / 8); }
struct NetMessageHead {
    static constexpr uint32 SequenceBits = 10;
    static constexpr uint32 FragmentBits = 8;
    static constexpr uint32 MaxFragments = 1U << FragmentBits;

    // 메시지 순번의 하위 SequenceBits bit다.
    uint32 sequence = 0;
    // 나눈 조각의 번호와 수다.
    uint32 fragment = 0;
    uint32 fragmentCount = 1;
    // 내용에 비밀(토큰, 증명)이 있다. 양쪽의 캡처가 내용을 남기지 않는다. 모든 조각이 같다.
    bool isSecret = false;

    void Write(NetBitWriter& bits) const noexcept {
        bits.WriteBits(sequence & ((1U << SequenceBits) - 1), SequenceBits);
        bits.WriteBool(isSecret);
        bits.WriteBool(fragmentCount != 1);
        if (fragmentCount != 1) {
            bits.WriteBits(fragment, FragmentBits);
            bits.WriteBits(fragmentCount - 1, FragmentBits);
        }

        bits.AlignToByte();
    }

    // reader가 내용의 첫 byte에 선다. 잘렸거나 조각 번호가 어긋나면 거짓이다.
    bool Read(NetBitReader& reader) noexcept {
        *this = NetMessageHead();
        sequence = static_cast<uint32>(reader.ReadBits(SequenceBits));
        isSecret = reader.ReadBool();
        if (reader.ReadBool()) {
            fragment = static_cast<uint32>(reader.ReadBits(FragmentBits));
            fragmentCount = static_cast<uint32>(reader.ReadBits(FragmentBits)) + 1;
            // 나누지 않은 것을 나눴다고 적지 않는다.
            if (fragmentCount == 1) {
                return false;
            }
        }

        reader.AlignToByte();
        return !reader.HasFailed() && fragment < fragmentCount;
    }
};

} // namespace rocks::net
