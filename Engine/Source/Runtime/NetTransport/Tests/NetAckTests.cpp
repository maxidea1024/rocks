#include <TestSupport/Test.h>
#include <NetTransport/NetAck.h>

namespace rocks::net::test {
namespace net_ack_tests_file {
namespace {

constexpr uint64 Millisecond = 1'000'000;

bool Receive(NetReceiveHistory& history, uint64 number, uint64 timeNs = Millisecond,
             bool eliciting = true) noexcept {
    if (!history.TryBegin(number)) {
        if (eliciting) {
            history.CountLate();
        }

        return false;
    }

    history.Confirm(number, timeNs, eliciting);
    return true;
}

bool MaskHas(const NetAckFrame& frame, uint32 distance) noexcept {
    const uint32 bit = distance - 1;
    return ((frame.mask[bit / NetAckMaskWordBits] >> (bit % NetAckMaskWordBits)) & 1) != 0;
}

} // namespace

TEST(NetAck_FrameRoundTripsEveryField) {
    for (uint8 words = 1; words <= NetAckMaxMaskWords; ++words) {
        NetAckFrame written;
        written.largest = 0xBEEF;
        written.late = 9;
        written.maskWords = words;
        written.delayUs = 123'456;
        written.stallCount = words % NetAckStallCounts;
        for (uint32 word = 0; word < words; ++word) {
            written.mask[word] = 0x8000'0000'0000'0001ULL + word;
        }

        uint8 bytes[64] = {};
        NetBitWriter writer{Span<uint8>(bytes)};
        written.Write(writer);
        CHECK(writer.View().Size() * NetBitsPerByte == writer.BitPosition());
        NetBitReader reader(writer.View());
        const NetAckFrame read = NetAckFrame::Read(reader);
        CHECK(!reader.HasFailed() && reader.RemainingBits() == 0);
        CHECK(read.largest == written.largest && read.late == written.late);
        CHECK(read.maskWords == words && read.delayUs == written.delayUs);
        CHECK(read.stallCount == written.stallCount);
        for (uint32 word = 0; word < words; ++word) {
            CHECK(read.mask[word] == written.mask[word]);
        }

        // 어디서 잘려도 실패로 읽는다.
        for (usize size = 0; size < writer.View().Size(); ++size) {
            NetBitReader cut(Span<const uint8>(bytes, size));
            (void)NetAckFrame::Read(cut);
            CHECK(cut.HasFailed());
        }
    }
}

TEST(NetAck_HistoryMarksReceivedAndMissing) {
    NetReceiveHistory history;
    CHECK(!history.HasReceived());
    CHECK(Receive(history, 5));
    CHECK(Receive(history, 6));
    CHECK(Receive(history, 9));
    const NetAckFrame frame = history.MakeAck(3 * Millisecond);
    CHECK(frame.largest == 9);
    CHECK(frame.delayUs == 2000);
    CHECK(!MaskHas(frame, 1) && !MaskHas(frame, 2));
    CHECK(MaskHas(frame, 3) && MaskHas(frame, 4));
    CHECK(!MaskHas(frame, 5));
}

TEST(NetAck_HistoryDropsLateNumbersAndCountsThem) {
    NetReceiveHistory history;
    CHECK(Receive(history, 10));
    CHECK(!Receive(history, 9));
    CHECK(!Receive(history, 10));
    CHECK(history.MakeAck(Millisecond).late == 2);
    history.MarkAcked();
    CHECK(history.MakeAck(Millisecond).late == 0);
    // 상대가 손실로 세지 않는 것은 알리지 않는다.
    CHECK(!Receive(history, 4, Millisecond, false));
    CHECK(history.MakeAck(Millisecond).late == 0);
    for (uint32 count = 0; count < 40; ++count) {
        CHECK(!Receive(history, 3));
    }

    CHECK(history.MakeAck(Millisecond).late == NetAckMaxLate);
}

TEST(NetAck_FailedPacketIsNotAcknowledgedAndIsNotRetried) {
    NetReceiveHistory history;
    CHECK(Receive(history, 1));
    // 2번은 읽다 실패했다. Confirm하지 않는다.
    CHECK(history.TryBegin(2));
    CHECK(Receive(history, 3));
    const NetAckFrame frame = history.MakeAck(Millisecond);
    CHECK(frame.largest == 3 && !MaskHas(frame, 1) && MaskHas(frame, 2));
    CHECK(!history.TryBegin(2));
}

TEST(NetAck_MaskCoversLongGapsUntilTheAckIsConfirmed) {
    NetReceiveHistory history;
    for (uint64 number = 0; number < 200; ++number) {
        CHECK(Receive(history, number));
    }

    // 상대가 우리 ACK를 하나도 받지 않았으므로 네 묶음을 모두 쓴다.
    NetAckFrame frame = history.MakeAck(Millisecond);
    CHECK(frame.maskWords == NetAckMaxMaskWords);
    for (uint32 distance = 1; distance < 200; ++distance) {
        CHECK(MaskHas(frame, distance));
    }

    CHECK(!MaskHas(frame, 200));
    history.ConfirmAck(190);
    frame = history.MakeAck(Millisecond);
    CHECK(frame.maskWords == 1);
    // 이보다 작은 확인은 되돌리지 않는다.
    history.ConfirmAck(10);
    CHECK(history.MakeAck(Millisecond).maskWords == 1);
}

TEST(NetAck_MaskSurvivesJumpsLargerThanItself) {
    NetReceiveHistory history;
    CHECK(Receive(history, 0));
    CHECK(Receive(history, 64));
    CHECK(MaskHas(history.MakeAck(Millisecond), 64));
    CHECK(Receive(history, 320));
    NetAckFrame frame = history.MakeAck(Millisecond);
    CHECK(MaskHas(frame, 256));
    CHECK(Receive(history, 100'000));
    frame = history.MakeAck(Millisecond);
    CHECK(frame.largest == static_cast<uint16>(100'000));
    for (uint32 distance = 1; distance <= NetAckMaxMaskWords * NetAckMaskWordBits; ++distance) {
        if (distance <= uint32{frame.maskWords} * NetAckMaskWordBits) {
            CHECK(!MaskHas(frame, distance));
        }
    }
}

// 보내지 않는 사이에 여러 번 멈춰도 한 번만 오른다. 네 번이 제자리로 돌아와 숨지 않는다.
TEST(NetAck_StallsAreToldOneByOne) {
    NetReceiveHistory history;
    CHECK(Receive(history, 0));
    const auto tell = [&history]() noexcept {
        const uint8 told = history.MakeAck(Millisecond).stallCount;
        history.MarkAcked();
        return told;
    };
    CHECK(tell() == 0);
    for (uint32 round = 1; round <= 9; ++round) {
        for (uint32 stall = 0; stall < NetAckStallCounts; ++stall) {
            history.NoteStall();
        }

        CHECK(tell() == round % NetAckStallCounts);
        CHECK(tell() == round % NetAckStallCounts);
    }

    // ACK를 낸 적이 없어도 0은 상대가 처음부터 안다.
    NetReceiveHistory fresh;
    fresh.NoteStall();
    fresh.NoteStall();
    CHECK(Receive(fresh, 0));
    CHECK(fresh.MakeAck(Millisecond).stallCount == 1);
}

TEST(NetAck_IsDueAfterTwoPacketsOrTheDelay) {
    constexpr uint64 Delay = 25 * Millisecond;
    NetReceiveHistory history;
    CHECK(!history.IsAckDue(Delay * 100, Delay));
    // ACK를 부르지 않는 패킷은 아무리 와도 답을 만들지 않는다.
    for (uint64 number = 0; number < 5; ++number) {
        CHECK(Receive(history, number, Millisecond, false));
    }

    CHECK(!history.IsAckDue(Delay * 100, Delay));
    CHECK(Receive(history, 5, 10 * Millisecond));
    CHECK(!history.IsAckDue(10 * Millisecond + Delay - 1, Delay));
    CHECK(history.IsAckDue(10 * Millisecond + Delay, Delay));
    CHECK(Receive(history, 6, 11 * Millisecond));
    CHECK(history.IsAckDue(11 * Millisecond, Delay));
    history.MarkAcked();
    CHECK(!history.IsAckDue(Delay * 100, Delay));
}

} // namespace net_ack_tests_file
} // namespace rocks::net::test
