#include <TestSupport/Test.h>
#include <VoiceChat/VoicePacket.h>

// 음성 묶음 형식의 시험이다(Docs/Design/AudioSystem 3.69.3절).
using namespace rocks;
namespace voice_packet_tests_file {

using namespace rocks::voicechat;

TEST(VoicePacket_HeaderRoundTripsAtTheWrapPoints) {
    const VoicePacketHeader headers[] = {
        {0, 0, false}, {65535, 31, true}, {0x1234, 17, false}, {255, 1, true}};
    for (const VoicePacketHeader& header : headers) {
        uint8 bytes[VoicePacketHeaderBytes + 2] = {};
        WriteVoicePacketHeader(header, Span<uint8>(bytes));
        bytes[VoicePacketHeaderBytes] = 7;
        bytes[VoicePacketHeaderBytes + 1] = 9;
        const auto packet = ParseVoicePacket(Span<const uint8>(bytes));
        REQUIRE(packet);
        CHECK(packet.Value().header.frame == header.frame);
        CHECK(packet.Value().header.talk == header.talk);
        CHECK(packet.Value().header.last == header.last);
        REQUIRE(packet.Value().payload.Size() == 2);
        CHECK(packet.Value().payload[0] == 7);
        CHECK(packet.Value().payload[1] == 9);
    }
}

TEST(VoicePacket_RejectsWrongLengthAndVersion) {
    uint8 bytes[MaxVoicePacketBytes + 1] = {};
    const Span<const uint8> all(bytes);
    CHECK(ParseVoicePacket(Span<const uint8>()).Error() == ErrorCode::CorruptData);
    CHECK(ParseVoicePacket(all.Left(VoicePacketHeaderBytes)).Error() == ErrorCode::CorruptData);
    CHECK(ParseVoicePacket(all.Left(VoicePacketHeaderBytes + 1)).IsOk());
    CHECK(ParseVoicePacket(all.Left(MaxVoicePacketBytes)).IsOk());
    CHECK(ParseVoicePacket(all).Error() == ErrorCode::CorruptData);

    for (uint32 version = 1; version < 4; ++version) {
        bytes[0] = static_cast<uint8>(version << 6);
        CHECK(ParseVoicePacket(all.Left(8)).Error() == ErrorCode::CorruptData);
    }
}

} // namespace voice_packet_tests_file
