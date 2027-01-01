#include "../Private/NetTokenTable.h"

#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <NetBase/NetMemory.h>
#include <Object/NameField.h>

// 토큰 하나의 문법과 양쪽 표의 시험이다(Docs/Design/GameNetworking 6.17절). 연결을 지난 토큰은
// NetReferenceTests가 본다.
namespace rocks::net::test {
namespace net_token_tests_file {

// 자리 하나를 손으로 쓴다.
struct Bits {
    Bits() noexcept : writer(Span<uint8>(bytes)) {
    }

    Bits& Form(NetTokenForm form) noexcept {
        writer.WriteBits(static_cast<uint8>(form), NetTokenFormBits);
        return *this;
    }

    Bits& Number(uint64 number) noexcept {
        writer.WriteVarUInt(number);
        return *this;
    }

    Bits& Text(StringView text) noexcept {
        WriteTokenContent(writer, NetToken{.kind = NetTokenKind::Name}, text);
        return *this;
    }

    Bits& Id(const Guid& id) noexcept {
        WriteTokenContent(writer, NetToken{.kind = NetTokenKind::Asset, .id = id}, {});
        return *this;
    }

    uint8 bytes[MaxNameFieldBytes + 64]{};
    NetBitWriter writer;
};

struct Peer {
    Peer() noexcept : names(allocator) {
        REQUIRE(names.Initialize());
    }

    // 문법이 틀렸으면 CorruptData다.
    ErrorCode Read(const Bits& bits, NetTokenKind kind) noexcept {
        NetBitReader reader(bits.writer.View());
        auto read = ReadToken(reader, kind, usesNames ? &names : nullptr, tokens);
        if (!read) {
            CHECK(!reader.HasFailed());
            return read.Error();
        }

        last = read.Value();
        CHECK(reader.HasFailed() || reader.BitPosition() == bits.writer.BitPosition());
        return reader.HasFailed() ? ErrorCode::CorruptData : ErrorCode::None;
    }

    StringView LastText() noexcept {
        auto text = names.Acquire(last.name);
        CHECK(text);
        lease = Move(text.Value());
        return lease.View();
    }

    SystemAllocator allocator;
    NamePool names;
    NameLease lease;
    NetReceivedTokens tokens{1000};
    NetToken last{};
    bool usesNames = true;
};

TEST(NetToken_FormsRoundTrip) {
    Peer peer;
    CHECK(peer.Read(Bits().Form(NetTokenForm::Null), NetTokenKind::Name) == ErrorCode::None);
    CHECK(peer.last == NetToken{});
    CHECK(peer.Read(Bits().Form(NetTokenForm::Define).Number(3).Text("Sword_7"),
                    NetTokenKind::Name) == ErrorCode::None);
    CHECK((peer.last.kind == NetTokenKind::Name && peer.LastText() == "Sword_7"));
    CHECK(peer.Read(Bits().Form(NetTokenForm::Known).Number(3), NetTokenKind::Name) ==
          ErrorCode::None);
    CHECK(peer.LastText() == "Sword_7");

    // 내용만 온 것은 번호를 남기지 않는다.
    CHECK(peer.Read(Bits().Form(NetTokenForm::Literal).Text("Axe"), NetTokenKind::Name) ==
          ErrorCode::None);
    CHECK(peer.LastText() == "Axe");
    CHECK(peer.tokens.Find(1, NetTokenKind::Name) == nullptr);

    const Guid id{0x1234, 0xffff'0000'0000'0001};
    CHECK(peer.Read(Bits().Form(NetTokenForm::Define).Number(NetMaxTokens).Id(id),
                    NetTokenKind::Class) == ErrorCode::None);
    CHECK((peer.last.kind == NetTokenKind::Class && peer.last.id == id));
    // 정의가 두 번 와도 내용이 같으면 된다. 표기가 다른 이름은 내용이 다르다.
    CHECK(peer.Read(Bits().Form(NetTokenForm::Define).Number(3).Text("Sword_7"),
                    NetTokenKind::Name) == ErrorCode::None);
    CHECK(peer.Read(Bits().Form(NetTokenForm::Define).Number(3).Text("sword_7"),
                    NetTokenKind::Name) == ErrorCode::CorruptData);
    CHECK(peer.Read(Bits().Form(NetTokenForm::Known).Number(3), NetTokenKind::Name) ==
          ErrorCode::None);
    CHECK(peer.LastText() == "Sword_7");

    peer.tokens.Clear();
    CHECK(peer.Read(Bits().Form(NetTokenForm::Known).Number(3), NetTokenKind::Name) ==
          ErrorCode::CorruptData);
    CHECK(peer.Read(Bits().Form(NetTokenForm::Define).Number(3).Text("Bow"), NetTokenKind::Name) ==
          ErrorCode::None);
}

TEST(NetToken_BrokenTokensAreRejected) {
    Peer peer;
    const Guid id{5, 6};
    REQUIRE(peer.Read(Bits().Form(NetTokenForm::Define).Number(2).Id(id), NetTokenKind::Asset) ==
            ErrorCode::None);
    String longest(peer.allocator);
    for (usize byte = 0; byte <= MaxNameFieldBytes; ++byte) {
        REQUIRE(longest.TryAppend("a"));
    }

    const auto rejects = [&](const Bits& bits, NetTokenKind kind) noexcept {
        return peer.Read(bits, kind) == ErrorCode::CorruptData;
    };
    CHECK(rejects(Bits().Form(NetTokenForm::Known).Number(0), NetTokenKind::Asset));
    CHECK(rejects(Bits().Form(NetTokenForm::Known).Number(1), NetTokenKind::Asset));
    CHECK(rejects(Bits().Form(NetTokenForm::Known).Number(9'000), NetTokenKind::Asset));
    CHECK(rejects(Bits().Form(NetTokenForm::Known).Number(NetMaxTokens + 1), NetTokenKind::Asset));
    CHECK(
        rejects(Bits().Form(NetTokenForm::Known).Number(uint64{1} << 32 | 2), NetTokenKind::Asset));
    // 에셋으로 정의한 번호는 클래스나 이름이 아니다.
    CHECK(rejects(Bits().Form(NetTokenForm::Known).Number(2), NetTokenKind::Class));
    CHECK(rejects(Bits().Form(NetTokenForm::Known).Number(2), NetTokenKind::Name));
    CHECK(rejects(Bits().Form(NetTokenForm::Define).Number(2).Id(id), NetTokenKind::Class));
    CHECK(rejects(Bits().Form(NetTokenForm::Define).Number(0).Id(id), NetTokenKind::Asset));
    CHECK(rejects(Bits().Form(NetTokenForm::Define).Number(NetMaxTokens + 1).Id(id),
                  NetTokenKind::Asset));
    CHECK(rejects(Bits().Form(NetTokenForm::Define).Number(2).Id(Guid{5, 7}), NetTokenKind::Asset));
    CHECK(rejects(Bits().Form(NetTokenForm::Literal).Id(Guid{}), NetTokenKind::Asset));
    CHECK(rejects(Bits().Form(NetTokenForm::Literal).Text(""), NetTokenKind::Name));
    CHECK(rejects(Bits().Form(NetTokenForm::Literal).Text("None"), NetTokenKind::Name));
    CHECK(rejects(Bits().Form(NetTokenForm::Literal).Text("\xff\xfe"), NetTokenKind::Name));
    CHECK(rejects(Bits().Form(NetTokenForm::Literal).Text(longest.View()), NetTokenKind::Name));
    CHECK(rejects(Bits().Form(NetTokenForm::Literal).Number(12), NetTokenKind::Name));

    // 거절한 정의는 남지 않는다.
    CHECK(rejects(Bits().Form(NetTokenForm::Define).Number(4).Text("None"), NetTokenKind::Name));
    CHECK(rejects(Bits().Form(NetTokenForm::Known).Number(4), NetTokenKind::Name));
    CHECK(peer.Read(Bits().Form(NetTokenForm::Known).Number(2), NetTokenKind::Asset) ==
          ErrorCode::None);

    // 이쪽에 이름 표가 없는 것은 상대의 잘못이 아니다.
    peer.usesNames = false;
    CHECK(peer.Read(Bits().Form(NetTokenForm::Literal).Text("Axe"), NetTokenKind::Name) ==
          ErrorCode::Unsupported);
}

TEST(NetToken_AllocationFailuresCanBeReadAgain) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    Peer peer;
    const Bits& define = Bits().Form(NetTokenForm::Define).Number(700).Id(Guid{1, 2});
    failing.FailFromAttempt(1);
    CHECK(peer.Read(define, NetTokenKind::Asset) == ErrorCode::OutOfMemory);
    failing.DisableFailure();
    CHECK(peer.tokens.Find(700, NetTokenKind::Asset) == nullptr);
    CHECK(peer.Read(define, NetTokenKind::Asset) == ErrorCode::None);
    CHECK(peer.tokens.Find(700, NetTokenKind::Asset) != nullptr);

    // 이름의 정규화를 보다가 실패한 것은 상대의 잘못이 아니다.
    // 짧은 글자의 판정은 할당하지 않는다.
    StringBuilder<> longName(system);
    for (uint32 index = 0; index < 400; ++index) {
        longName.Append("x\xcc\x81");
    }

    Bits text;
    text.Form(NetTokenForm::Literal).Text(longName.View());
    failing.FailFromAttempt(1);
    CHECK(peer.Read(text, NetTokenKind::Name) == ErrorCode::OutOfMemory);
    CHECK(failing.Attempts() != 0);
    failing.DisableFailure();
    CHECK(peer.Read(text, NetTokenKind::Name) == ErrorCode::None);
}

// 이름 표는 넣은 이름을 놓지 않는다. 상대가 끝없이 채우지 못한다.
TEST(NetToken_NewNamesAreLimited) {
    Peer peer;
    REQUIRE(peer.names.TryIntern("Known"));
    peer.tokens = NetReceivedTokens(2);
    const auto read = [&](StringView text) noexcept {
        Bits bits;
        bits.Form(NetTokenForm::Literal).Text(text);
        return peer.Read(bits, NetTokenKind::Name);
    };
    CHECK((read("One") == ErrorCode::None && read("Two") == ErrorCode::None));
    CHECK(read("Three") == ErrorCode::CapacityExceeded);
    // 있는 이름은 언제나 읽는다. 표기만 달라도 표가 는다.
    CHECK((read("Known") == ErrorCode::None && read("One") == ErrorCode::None));
    CHECK((read("KNOWN") == ErrorCode::CapacityExceeded && peer.LastText() == "One"));
    peer.tokens.Clear();
    CHECK(read("Three") == ErrorCode::CapacityExceeded);
    const uint64 entries = peer.names.Stats().entryCount;
    CHECK(entries == 3);

    // 표가 찬 것도 다시 해서 될 일이 아니다.
    Peer full;
    REQUIRE(full.names.Shutdown());
    REQUIRE(full.names.Initialize({.maxEntries = 1}));
    REQUIRE(full.names.TryIntern("Only"));
    Bits other;
    other.Form(NetTokenForm::Define).Number(1).Text("Other");
    CHECK(full.Read(other, NetTokenKind::Name) == ErrorCode::CapacityExceeded);
    CHECK(full.tokens.Find(1, NetTokenKind::Name) == nullptr);
}

TEST(NetToken_NumbersStayUntilTheTableIsCleared) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    NamePool names(system);
    REQUIRE(names.Initialize());
    NetTokenTable table(3);
    const NetToken sword = NetToken::Of(names.TryIntern("Sword").Value());
    const NetToken spelled = NetToken::Of(names.TryIntern("SWORD").Value());
    CHECK(!(sword == spelled)); // 받는 쪽도 같은 표기를 보아야 한다
    failing.FailFromAttempt(1);
    CHECK((table.FindOrAdd(sword) == 0 && table.Find(sword) == 0));
    failing.DisableFailure();
    CHECK((table.FindOrAdd(sword) == 1 && table.FindOrAdd(spelled) == 2));
    CHECK((table.Find(sword) == 1 && table.Find(spelled) == 2 && table.Count() == 2));
    const NetToken asset = NetToken::Of(NetTokenKind::Asset, Guid{1, 1});
    const NetToken type = NetToken::Of(NetTokenKind::Class, Guid{1, 1});
    CHECK((table.FindOrAdd(asset) == 3 && table.FindOrAdd(type) == 0));
    CHECK((table.FindOrAdd(sword) == 1 && table.Count() == 3 && table.IsFull()));
    table.Clear();
    CHECK((!table.IsFull() && table.FindOrAdd(type) == 1));
    CHECK((NetToken::Of(Name{}).kind == NetTokenKind::None &&
           NetToken::Of(NetTokenKind::Asset, Guid{}).kind == NetTokenKind::None));
}

// 클라이언트가 보내는 방향이다. 번호가 없고, 모르는 이름을 이름 표에 넣지 않는다.
TEST(NetToken_LiteralsRoundTrip) {
    Peer peer;
    const auto name = peer.names.TryIntern("Sword");
    REQUIRE(name);
    const NetToken tokens[] = {
        NetToken{},
        NetToken::Of(name.Value()),
        NetToken::Of(NetTokenKind::Asset, Guid{1, 2}),
        NetToken::Of(NetTokenKind::Class, Guid{3, 4}),
        NetToken::Of(NetPlacedName{.entity = Guid{5, 6}, .index = 7, .layout = 8}),
    };
    for (const NetToken& token : tokens) {
        Bits bits;
        const bool named = token.kind == NetTokenKind::Name;
        WriteLiteralToken(bits.writer, token, named ? StringView("Sword") : StringView());
        const NetTokenKind kind =
            token.kind == NetTokenKind::None ? NetTokenKind::Asset : token.kind;
        NetBitReader reader(bits.writer.View());
        const auto read = ReadLiteralToken(reader, kind, &peer.names);
        REQUIRE(read);
        CHECK((!reader.HasFailed() && reader.BitPosition() == bits.writer.BitPosition()));
        CHECK((read.Value().token == token && !read.Value().unknown));
        // 잘린 것은 틀린 것이다.
        for (usize size = 0; size < bits.writer.View().Size(); ++size) {
            NetBitReader cut(Span<const uint8>(bits.bytes, size));
            const auto broken = ReadLiteralToken(cut, kind, &peer.names);
            CHECK((!broken || cut.HasFailed()));
        }
    }
}

TEST(NetToken_LiteralsDoNotAddNames) {
    Peer peer;
    const uint64 before = peer.names.Stats().entryCount;
    for (const bool withNames : {true, false}) {
        Bits bits;
        bits.Form(NetTokenForm::Literal).Text("NeverSeen");
        NetBitReader reader(bits.writer.View());
        const auto read =
            ReadLiteralToken(reader, NetTokenKind::Name, withNames ? &peer.names : nullptr);
        REQUIRE(read);
        CHECK((!reader.HasFailed() && read.Value().unknown));
        CHECK(read.Value().token.kind == NetTokenKind::None);
        CHECK(reader.BitPosition() == bits.writer.BitPosition());
    }

    CHECK(peer.names.Stats().entryCount == before);
    for (const NetTokenForm form : {NetTokenForm::Known, NetTokenForm::Define}) {
        Bits bits;
        bits.Form(form).Number(1).Text("NeverSeen");
        NetBitReader reader(bits.writer.View());
        CHECK((ReadLiteralToken(reader, NetTokenKind::Name, &peer.names) && reader.HasFailed()));
    }
}

} // namespace net_token_tests_file
} // namespace rocks::net::test
