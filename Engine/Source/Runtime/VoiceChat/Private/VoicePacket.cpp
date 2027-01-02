#include <VoiceChat/VoicePacket.h>

#include <Core/Assert.h>

namespace rocks::voicechat {

namespace {

constexpr uint8 TalkMask = VoiceTalkNumberCount - 1;
constexpr uint8 LastBit = 1u << 5;
constexpr uint32 VersionShift = 6;

static_assert((VoiceTalkNumberCount & TalkMask) == 0);

} // namespace

Result<VoicePacketView> ParseVoicePacket(Span<const uint8> bytes) noexcept {
    if (bytes.Size() <= VoicePacketHeaderBytes || bytes.Size() > MaxVoicePacketBytes ||
        (bytes[0] >> VersionShift) != VoicePacketVersion) {
        return Result<VoicePacketView>::Failure(ErrorCode::CorruptData);
    }

    VoicePacketView view;
    view.header.talk = bytes[0] & TalkMask;
    view.header.last = (bytes[0] & LastBit) != 0;
    view.header.frame = static_cast<uint16>(bytes[1] | (bytes[2] << 8));
    view.payload = bytes.RightChop(VoicePacketHeaderBytes);
    return Result<VoicePacketView>::Success(view);
}

void WriteVoicePacketHeader(const VoicePacketHeader& header, Span<uint8> out) noexcept {
    ROCKS_ASSERT(out.Size() >= VoicePacketHeaderBytes && header.talk < VoiceTalkNumberCount);
    out[0] = static_cast<uint8>((VoicePacketVersion << VersionShift) | (header.last ? LastBit : 0) |
                                (header.talk & TalkMask));
    out[1] = static_cast<uint8>(header.frame & 0xFF);
    out[2] = static_cast<uint8>(header.frame >> 8);
}

} // namespace rocks::voicechat
