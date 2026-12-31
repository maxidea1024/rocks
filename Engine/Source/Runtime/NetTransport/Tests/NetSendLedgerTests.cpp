#include <TestSupport/Test.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <NetBase/NetMemory.h>
#include <NetTransport/NetSendLedger.h>
#include <TestSupport/NFailAllocator.h>

namespace rocks::net::test {
namespace net_send_ledger_tests_file {
namespace {

struct FateRecorder final : public NetPacketFateSink {
    struct Row {
        uint64 number = 0;
        bool delivered = false;
        uint32 firstItem = 0;
        usize itemCount = 0;
    };

    void OnPacketFate(const NetPacketFate& fate) noexcept override {
        if (count < 4096) {
            for (const NetPacketItem& item : fate.items) {
                areItemsRight = areItemsRight && item.first == static_cast<uint32>(fate.number);
            }

            rows[count] = {fate.number, fate.delivered,
                           fate.items.IsEmpty() ? 0 : fate.items[0].first, fate.items.Size()};
        }

        ++count;
        ownPathCount += fate.isMeasured ? 1 : 0;
    }

    usize CountOf(bool delivered) const noexcept {
        usize total = 0;
        for (usize index = 0; index < count; ++index) {
            total += rows[index].delivered == delivered ? 1 : 0;
        }

        return total;
    }

    Row rows[4096];
    usize count = 0;
    usize ownPathCount = 0;
    bool areItemsRight = true;
};

void Send(NetSendLedger& ledger, uint64 number, uint64 sentNs = 0, usize itemCount = 0,
          bool eliciting = true) noexcept {
    NetPacketItem items[32];
    for (NetPacketItem& item : items) {
        item.first = static_cast<uint32>(number);
    }

    NetSendLedger::Packet packet;
    packet.number = number;
    packet.sentNs = sentNs == 0 ? number + 1 : sentNs;
    packet.datagramBytes = 100;
    packet.eliciting = eliciting;
    ledger.Record(packet, Span<const NetPacketItem>(items, itemCount));
}

NetAckFrame AckOf(uint64 largest, uint64 mask = 0) noexcept {
    NetAckFrame frame;
    frame.largest = static_cast<uint16>(largest);
    frame.mask[0] = mask;
    return frame;
}

} // namespace

TEST(NetSendLedger_RejectsUnusableCapacities) {
    NetSendLedger ledger;
    CHECK(ledger.TryInitialize({.packetCapacity = 0}).Error() == ErrorCode::InvalidArgument);
    CHECK(ledger.TryInitialize({.packetCapacity = 1000}).Error() == ErrorCode::InvalidArgument);
    CHECK(ledger.TryInitialize({.packetCapacity = 65'536}).Error() == ErrorCode::InvalidArgument);
    CHECK(ledger.TryInitialize({.packetCapacity = 8, .itemCapacity = 8}));
    CHECK(ledger.TryInitialize({.firstItems = 0}).Error() == ErrorCode::InvalidArgument);
}

TEST(NetSendLedger_ConfirmsInAscendingOrderWithItems) {
    NetSendLedger ledger;
    FateRecorder fates;
    REQUIRE(ledger.TryInitialize({.packetCapacity = 64, .itemCapacity = 64}));
    for (uint64 number = 0; number < 4; ++number) {
        Send(ledger, number, 0, number);
    }

    CHECK(ledger.InFlightCount() == 4 && ledger.InFlightBytes() == 400);
    const NetAckResult result = ledger.ProcessAck(AckOf(3, 0b111), 4, fates);
    CHECK(result.outcome == NetAckOutcome::Accepted);
    CHECK(result.hasRttSample && result.largestSentNs == 4);
    REQUIRE(fates.count == 4);
    for (uint64 number = 0; number < 4; ++number) {
        CHECK(fates.rows[number].number == number && fates.rows[number].delivered);
        CHECK(fates.rows[number].itemCount == number);
        CHECK(number == 0 || fates.rows[number].firstItem == number);
    }

    CHECK(ledger.InFlightCount() == 0 && ledger.InFlightBytes() == 0);
    // 같은 ACK가 다시 와도 결말은 한 번뿐이고 표본도 뜨지 않는다.
    const NetAckResult again = ledger.ProcessAck(AckOf(3, 0b111), 4, fates);
    CHECK(fates.count == 4 && !again.hasRttSample && again.unknownCount == 0);
}

TEST(NetSendLedger_ThreeLaterPacketsMakeALoss) {
    NetSendLedger ledger;
    FateRecorder fates;
    REQUIRE(ledger.TryInitialize({.packetCapacity = 64, .itemCapacity = 64}));
    for (uint64 number = 0; number < 5; ++number) {
        Send(ledger, number);
    }

    // 2번까지 받았고 0·1번이 빠졌다. 아직 순서가 바뀐 것일 수 있다.
    (void)ledger.ProcessAck(AckOf(2), 5, fates);
    CHECK(fates.count == 1);
    (void)ledger.ProcessAck(AckOf(3, 0b1), 5, fates);
    REQUIRE(fates.count == 3);
    CHECK(fates.CountOf(false) == 1);
    for (usize index = 0; index < fates.count; ++index) {
        CHECK(fates.rows[index].delivered == (fates.rows[index].number != 0));
    }

    // 손실로 정한 뒤 도착이 확인되면 모르는 ACK로 센다. 결말은 바뀌지 않는다.
    const NetAckResult late = ledger.ProcessAck(AckOf(3, 0b111), 5, fates);
    CHECK(late.unknownCount == 1);
    CHECK(fates.count == 4 && fates.rows[3].number == 1 && fates.rows[3].delivered);
}

// 봉인한 뒤 소켓에 낸 때로 고치면 시한과 왕복 시간이 그때부터다.
TEST(NetSendLedger_TheSentTimeCanBeSetLater) {
    SystemAllocator system;
    NetSendLedger ledger;
    REQUIRE(ledger.TryInitialize({.packetCapacity = 8, .itemCapacity = 8}));
    Send(ledger, 0, 10);
    Send(ledger, 1, 10);
    ledger.SetSentTime(0, 50);
    ledger.SetSentTime(1, 60);
    ledger.SetSentTime(2, 70); // 적지 않은 번호다
    FateRecorder fates;
    ledger.ExpireBefore(49, fates);
    CHECK((fates.count == 0 && ledger.InFlightCount() == 2));
    ledger.ExpireBefore(50, fates);
    CHECK((fates.count == 1 && !fates.rows[0].delivered));
    const NetAckResult result = ledger.ProcessAck({.largest = 1}, 2, fates);
    CHECK((result.hasRttSample && result.largestSentNs == 60 && fates.count == 2));
}

TEST(NetSendLedger_RejectsNumbersNeverSent) {
    NetSendLedger ledger;
    FateRecorder fates;
    REQUIRE(ledger.TryInitialize({.packetCapacity = 64, .itemCapacity = 64}));
    CHECK(ledger.ProcessAck(AckOf(0), 0, fates).outcome == NetAckOutcome::Invalid);
    Send(ledger, 0);
    // 다음에 보낼 번호가 1이므로 5는 하위 16 bit로 풀 수 없다.
    CHECK(ledger.ProcessAck(AckOf(5), 1, fates).outcome == NetAckOutcome::Invalid);
    CHECK(fates.count == 0);
}

TEST(NetSendLedger_RestoresNumbersAcrossThe16BitWrap) {
    NetSendLedger ledger;
    FateRecorder fates;
    REQUIRE(ledger.TryInitialize({.packetCapacity = 64, .itemCapacity = 64}));
    constexpr uint64 Base = (uint64{3} << 16) - 2;
    for (uint64 number = Base; number < Base + 4; ++number) {
        Send(ledger, number);
    }

    const NetAckResult result = ledger.ProcessAck(AckOf(Base + 3, 0b111), Base + 4, fates);
    CHECK(result.outcome == NetAckOutcome::Accepted);
    REQUIRE(fates.count == 4 && fates.CountOf(true) == 4);
    CHECK(fates.rows[0].number == Base && fates.rows[3].number == Base + 3);
}

TEST(NetSendLedger_ExpiresByTimeAndDropsEverythingAtTheEnd) {
    NetSendLedger ledger;
    FateRecorder fates;
    REQUIRE(ledger.TryInitialize({.packetCapacity = 64, .itemCapacity = 64}));
    Send(ledger, 0, 100, 2);
    Send(ledger, 1, 200, 2);
    Send(ledger, 2, 300, 2);
    ledger.ExpireBefore(99, fates);
    CHECK(fates.count == 0);
    ledger.ExpireBefore(200, fates);
    CHECK(fates.count == 2 && fates.CountOf(false) == 2);
    ledger.DropAll(fates);
    CHECK(fates.count == 3 && fates.CountOf(false) == 3);
    CHECK(ledger.InFlightCount() == 0);
    ledger.DropAll(fates);
    CHECK(fates.count == 3);
}

TEST(NetSendLedger_ReportsAConfirmedAck) {
    NetSendLedger ledger;
    FateRecorder fates;
    REQUIRE(ledger.TryInitialize({.packetCapacity = 64, .itemCapacity = 64}));
    NetSendLedger::Packet packet;
    packet.number = 0;
    packet.hasAck = true;
    packet.ackLargest = 77;
    ledger.Record(packet, {});
    const NetAckResult result = ledger.ProcessAck(AckOf(0), 1, fates);
    CHECK(result.hasConfirmedAck && result.confirmedAck == 77);
    // ACK만 든 패킷은 왕복 시간의 표본이 아니다.
    CHECK(!result.hasRttSample);
}

// 지연이 손실 시한보다 길어지면 모든 ACK가 이렇게 온다. 결말은 바뀌지 않지만 왕복 시간은 재야 한다.
TEST(NetSendLedger_LateAcksBelongToTheirPath) {
    NetSendLedger ledger;
    FateRecorder fates;
    REQUIRE(ledger.TryInitialize({.packetCapacity = 64, .itemCapacity = 64}));
    for (uint64 number = 0; number < 6; ++number) {
        if (number == 3) {
            ledger.StartMeasuring(false);
        }

        Send(ledger, number, 10 + number);
    }

    ledger.ExpireBefore(100, fates);
    REQUIRE(fates.CountOf(false) == 6);
    CHECK(fates.ownPathCount == 3);
    // 옛 경로의 0–2와 새 경로의 3–5가 함께 확인된다.
    const NetAckResult late = ledger.ProcessAck(AckOf(5, 0b11111), 6, fates);
    CHECK((late.unknownCount == 6 && late.lateCount == 3 && late.hasConfirmation &&
           late.earliestSentNs == 13));
    CHECK((late.hasRttSample && late.isSampleMeasured && !late.isForgotten && fates.count == 6));

    // 옮긴 때와 보낸 때가 같은 시각이어도 번호로 가른다.
    NetSendLedger same;
    REQUIRE(same.TryInitialize({.packetCapacity = 64, .itemCapacity = 64}));
    Send(same, 0, 10);
    same.StartMeasuring(false);
    Send(same, 1, 10);
    CHECK(!same.ProcessAck(AckOf(0), 2, fates).isSampleMeasured);
    CHECK(same.ProcessAck(AckOf(1), 2, fates).isSampleMeasured);
    CHECK(fates.ownPathCount == 4);
}

// 상대가 멈췄다 풀린 것이면 확인에 걸린 시간은 이어서 잰다.
TEST(NetSendLedger_ConfirmationsCanOutliveTheMeasuring) {
    for (const bool keeps : {false, true}) {
        NetSendLedger ledger;
        FateRecorder fates;
        REQUIRE(ledger.TryInitialize({.packetCapacity = 64, .itemCapacity = 64}));
        Send(ledger, 0, 10);
        Send(ledger, 1, 11);
        ledger.StartMeasuring(keeps);
        Send(ledger, 2, 12);
        const NetAckResult first = ledger.ProcessAck(AckOf(1, 0b1), 3, fates);
        CHECK((first.hasNewlyConfirmed && first.hasRttSample && !first.isSampleMeasured));
        CHECK((first.hasConfirmation == keeps && fates.ownPathCount == 0));
        CHECK((!keeps || first.earliestSentNs == 10));
        const NetAckResult second = ledger.ProcessAck(AckOf(2, 0b11), 3, fates);
        CHECK((second.isSampleMeasured && second.hasConfirmation && second.earliestSentNs == 12));
        CHECK(fates.ownPathCount == 1);

        // 다른 경로로 옮기면 붙잡아 둔 것도 버린다.
        Send(ledger, 3, 13);
        ledger.StartMeasuring(true);
        ledger.StartMeasuring(false);
        CHECK(!ledger.ProcessAck(AckOf(3, 0b111), 4, fates).hasConfirmation);
    }
}

// 소식이 이어지는지는 처음 확인된 것이 있는지로 본다. ACK를 부르지 않는 것과 손실로 처리한 것도
// 소식이다.
TEST(NetSendLedger_TellsWhenSomethingIsNewlyConfirmed) {
    NetSendLedger ledger;
    FateRecorder fates;
    REQUIRE(ledger.TryInitialize({.packetCapacity = 64, .itemCapacity = 64}));
    Send(ledger, 0, 10, 0, false);
    Send(ledger, 1, 11);
    CHECK(ledger.ProcessAck(AckOf(0), 2, fates).hasNewlyConfirmed);
    CHECK(!ledger.ProcessAck(AckOf(0), 2, fates).hasNewlyConfirmed);
    ledger.ExpireBefore(100, fates);
    CHECK(ledger.ProcessAck(AckOf(1, 0b1), 2, fates).hasNewlyConfirmed);
    CHECK(!ledger.ProcessAck(AckOf(1, 0b1), 2, fates).hasNewlyConfirmed);
}

TEST(NetSendLedger_ReportsAcksOlderThanItsPlaces) {
    NetSendLedger ledger;
    FateRecorder fates;
    REQUIRE(ledger.TryInitialize({.packetCapacity = 8, .itemCapacity = 8}));
    for (uint64 number = 0; number < 20; ++number) {
        Send(ledger, number);
        ledger.ExpireBefore(number + 1, fates);
    }

    const NetAckResult old = ledger.ProcessAck(AckOf(3), 20, fates);
    CHECK((old.isForgotten && !old.hasRttSample && old.lateCount == 0));
    // 같은 ACK가 거듭 와도 한 번이다. 자리가 남은 것은 표본이 된다.
    CHECK(!ledger.ProcessAck(AckOf(3), 20, fates).isForgotten);
    const NetAckResult kept = ledger.ProcessAck(AckOf(12), 20, fates);
    CHECK((!kept.isForgotten && kept.hasRttSample && kept.lateCount == 1));

    // 경로를 옮기기 전의 것은 새 경로의 시한을 늘리지 않는다.
    NetSendLedger moved;
    REQUIRE(moved.TryInitialize({.packetCapacity = 8, .itemCapacity = 8}));
    for (uint64 number = 0; number < 20; ++number) {
        if (number == 5) {
            moved.StartMeasuring(false);
        }

        Send(moved, number);
        moved.ExpireBefore(number + 1, fates);
    }

    CHECK(!moved.ProcessAck(AckOf(4), 20, fates).isForgotten);
    CHECK(moved.ProcessAck(AckOf(5), 20, fates).isForgotten);
}

TEST(NetSendLedger_LateAcksStillMeasureTheRoundTrip) {
    NetSendLedger ledger;
    FateRecorder fates;
    REQUIRE(ledger.TryInitialize({.packetCapacity = 64, .itemCapacity = 64}));
    NetSendLedger::Packet packet;
    packet.number = 0;
    packet.sentNs = 5;
    packet.eliciting = true;
    packet.hasAck = true;
    packet.ackLargest = 77;
    ledger.Record(packet, {});
    ledger.ExpireBefore(10, fates);
    REQUIRE((fates.count == 1 && fates.CountOf(false) == 1));
    const NetAckResult late = ledger.ProcessAck(AckOf(0), 1, fates);
    CHECK((late.unknownCount == 1 && late.hasRttSample && late.largestSentNs == 5));
    CHECK((late.hasConfirmedAck && late.confirmedAck == 77 && fates.count == 1));
    const NetAckResult again = ledger.ProcessAck(AckOf(0), 1, fates);
    CHECK((again.unknownCount == 0 && !again.hasRttSample && !again.hasConfirmedAck));

    // ACK만 든 패킷은 손실로 센 적이 없다. 도착했다고 손실에서 빼면 진짜 손실이 가려진다.
    Send(ledger, 1, 20, 0, false);
    ledger.ExpireBefore(30, fates);
    const NetAckResult quiet = ledger.ProcessAck(AckOf(1), 2, fates);
    CHECK((quiet.unknownCount == 0 && !quiet.hasRttSample));
}

TEST(NetSendLedger_StopsWhenFullAndRecovers) {
    NetSendLedger ledger;
    FateRecorder fates;
    REQUIRE(ledger.TryInitialize({.packetCapacity = 4, .itemCapacity = 10}));
    CHECK(ledger.FreeItemCount() == 10);
    Send(ledger, 0, 0, 6);
    CHECK(ledger.FreeItemCount() == 4);
    CHECK(ledger.CanSend(1, 4) && !ledger.CanSend(1, 5));
    Send(ledger, 1, 0, 3);
    Send(ledger, 2);
    Send(ledger, 3);
    CHECK(!ledger.CanSend(4, 0));
    (void)ledger.ProcessAck(AckOf(0), 4, fates);
    CHECK(ledger.CanSend(4, 0));
    // 끝에 1칸, 앞에 6칸이 비었다. 이어 쓸 수 있는 것은 6칸이다.
    CHECK(ledger.FreeItemCount() == 6);
    CHECK(ledger.CanSend(4, 6) && !ledger.CanSend(4, 7));
    Send(ledger, 4, 0, 6);
    (void)ledger.ProcessAck(AckOf(4, 0b111), 5, fates);
    REQUIRE(fates.count == 5 && fates.CountOf(true) == 5);
    CHECK(fates.rows[4].itemCount == 6 && fates.rows[4].firstItem == 4);
    CHECK(ledger.FreeItemCount() == 10);
}

TEST(NetSendLedger_ToleratesNumbersWithoutARecord) {
    NetSendLedger ledger;
    FateRecorder fates;
    REQUIRE(ledger.TryInitialize({.packetCapacity = 16, .itemCapacity = 16}));
    Send(ledger, 0);
    Send(ledger, 5); // 1–4번은 기록 없이 보낸 것이다
    const NetAckResult result = ledger.ProcessAck(AckOf(5, 0b11111), 6, fates);
    CHECK(result.outcome == NetAckOutcome::Accepted);
    CHECK(fates.count == 2 && fates.CountOf(true) == 2);
    // 기록 없는 번호가 largest여도 그 앞의 것은 확인된다.
    Send(ledger, 6);
    CHECK(ledger.ProcessAck(AckOf(7, 0b1), 8, fates).outcome == NetAckOutcome::Accepted);
    CHECK(fates.count == 3);
}

TEST(NetSendLedger_ItemsGrowWhenAQuarterIsUsed) {
    NetSendLedger ledger;
    FateRecorder fates;
    REQUIRE(ledger.TryInitialize({.packetCapacity = 64, .itemCapacity = 40, .firstItems = 16}));
    CHECK(ledger.FreeItemCount() == 16);
    Send(ledger, 0, 0, 4);
    REQUIRE(ledger.TryGrowItems());
    CHECK(ledger.FreeItemCount() == 12); // 4분의 1까지는 그대로다
    Send(ledger, 1, 0, 1);
    REQUIRE(ledger.TryGrowItems());
    CHECK(ledger.FreeItemCount() == 27);
    Send(ledger, 2, 0, 20);
    // 두 배가 상한을 넘으면 상한까지다. 배수가 아니어도 놓인 것은 그대로다.
    REQUIRE(ledger.TryGrowItems());
    CHECK(ledger.FreeItemCount() == 15);
    REQUIRE(ledger.TryGrowItems());
    CHECK(ledger.FreeItemCount() == 15);
    (void)ledger.ProcessAck(AckOf(2, 0b11), 3, fates);
    REQUIRE(fates.count == 3);
    CHECK(fates.areItemsRight && fates.rows[0].itemCount == 4 && fates.rows[1].itemCount == 1 &&
          fates.rows[2].itemCount == 20);
    CHECK(ledger.FreeItemCount() == 40);
    REQUIRE(ledger.TryGrowItems());
    CHECK(ledger.FreeItemCount() == 40); // 줄이지 않는다
}

// 앞으로 돌아간 것과 사이에서 이미 정해진 것이 있어도 남은 것의 항목만 그대로 옮긴다.
TEST(NetSendLedger_GrowingKeepsWhatIsInFlight) {
    NetSendLedger ledger;
    FateRecorder fates;
    REQUIRE(ledger.TryInitialize({.packetCapacity = 64, .itemCapacity = 64, .firstItems = 16}));
    Send(ledger, 0, 0, 7);
    Send(ledger, 1, 0, 3);
    Send(ledger, 2, 0, 4);
    (void)ledger.ProcessAck(AckOf(0), 3, fates);
    Send(ledger, 3, 0, 5); // 끝의 두 칸을 건너뛰고 앞에 놓인다
    Send(ledger, 4);
    CHECK(ledger.FreeItemCount() == 2);
    (void)ledger.ProcessAck(AckOf(2), 5, fates);
    REQUIRE(ledger.TryGrowItems());
    CHECK(ledger.InFlightCount() == 3 && ledger.FreeItemCount() == 24); // 3 + 5 + 0
    Send(ledger, 5, 0, 24);
    CHECK(ledger.FreeItemCount() == 0);
    (void)ledger.ProcessAck(AckOf(5, 0b11111), 6, fates);
    REQUIRE(fates.count == 6);
    CHECK(fates.areItemsRight && fates.CountOf(true) == 6);
    CHECK(fates.rows[2].number == 1 && fates.rows[2].itemCount == 3);
    CHECK(fates.rows[3].number == 3 && fates.rows[3].itemCount == 5);
    CHECK(fates.rows[4].itemCount == 0 && fates.rows[5].itemCount == 24);
    CHECK(ledger.FreeItemCount() == 32);
}

TEST(NetSendLedger_StaysWhenItCannotGrow) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride memory(failing);
    NetSendLedger ledger;
    FateRecorder fates;
    REQUIRE(ledger.TryInitialize({.packetCapacity = 64, .itemCapacity = 64, .firstItems = 16}));
    Send(ledger, 0, 0, 6);
    failing.FailFromAttempt(1);
    CHECK(ledger.TryGrowItems().Error() == ErrorCode::OutOfMemory);
    CHECK(ledger.FreeItemCount() == 10);
    failing.DisableFailure();
    REQUIRE(ledger.TryGrowItems());
    CHECK(ledger.FreeItemCount() == 26);
    (void)ledger.ProcessAck(AckOf(0), 1, fates);
    CHECK(fates.count == 1 && fates.areItemsRight && fates.rows[0].itemCount == 6);
}

TEST(NetSendLedger_EveryPacketGetsExactlyOneFate) {
    NetSendLedger ledger;
    FateRecorder fates;
    REQUIRE(ledger.TryInitialize({.packetCapacity = 128, .itemCapacity = 512, .firstItems = 8}));
    uint64 state = 7;
    uint64 sent = 0;
    uint64 received = 0; // 상대가 받은 가장 큰 번호의 mask를 흉내 낸다
    uint64 mask = 0;
    bool any = false;
    for (uint32 step = 0; step < 3000; ++step) {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        if ((state >> 33) % 16 == 0) {
            REQUIRE(ledger.TryGrowItems());
        }

        if (ledger.CanSend(sent, 3)) {
            Send(ledger, sent, 1000 + step, (state >> 60) % 4);
            if ((state >> 40) % 10 != 0) {
                const uint64 distance = any ? sent - received : 1;
                mask = distance >= 64 ? 0 : mask << distance;
                if (any && distance <= 64) {
                    mask |= uint64{1} << (distance - 1);
                }

                received = sent;
                any = true;
            }

            ++sent;
        }

        if (any && (state >> 50) % 3 == 0) {
            CHECK(ledger.ProcessAck(AckOf(received, mask), sent, fates).outcome ==
                  NetAckOutcome::Accepted);
        }
    }

    ledger.DropAll(fates);
    CHECK(fates.count == sent);
    REQUIRE(fates.count <= 4096);
    static bool seen[4096];
    for (bool& value : seen) {
        value = false;
    }

    for (usize index = 0; index < fates.count; ++index) {
        CHECK(!seen[fates.rows[index].number]);
        seen[fates.rows[index].number] = true;
    }

    CHECK(ledger.InFlightCount() == 0 && ledger.InFlightBytes() == 0);
    CHECK(fates.areItemsRight);
    CHECK((ledger.FreeItemCount() > 8 && ledger.FreeItemCount() <= 512));
}

} // namespace net_send_ledger_tests_file
} // namespace rocks::net::test
