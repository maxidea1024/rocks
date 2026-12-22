#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <MaterialSchema/MaterialNodeLibrary.h>
#include <MaterialSchema/MaterialNodeLibraryListener.h>
#include <MaterialSchema/MaterialSchemaModule.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 머티리얼 노드 라이브러리 시험이다(Docs/Design/Terrain 14.6.1절): 등록 오류와 번호, 스냅숏의
// 불변성과 lease, 할당 실패, 구독.
namespace rocks::material::node_library_tests {

namespace {

constexpr MaterialPinDefinition LibraryPins[] = {
    MaterialInput("A", MaterialPinType::Numeric, "A", MaterialPinDefault::Scalar(0.0f)),
    MaterialOutput("Result", MaterialPinType::Numeric, "Result"),
};

constexpr MaterialNodeDefinition LibraryNode(StringView type) noexcept {
    return MaterialNode(type).Pins(LibraryPins).Menu("Library", "Test", "", "A test node.");
}

constexpr MaterialNodeDefinition FirstNodes[] = {LibraryNode("Test.LibraryA"),
                                                 LibraryNode("Test.LibraryB")};
constexpr MaterialNodeDefinition SecondNodes[] = {LibraryNode("Test.LibraryC")};
constexpr MaterialNodeDefinition CaseClashNodes[] = {LibraryNode("test.LIBRARYa")};
constexpr MaterialNodeDefinition BuiltinPrefixNodes[] = {LibraryNode("material.Library")};
constexpr MaterialNodeDefinition RepeatedNodes[] = {LibraryNode("Test.LibraryD"),
                                                    LibraryNode("Test.LibraryD")};
// 버전 2에 migrate가 없어 정의 검사를 지나지 못한다.
constexpr MaterialNodeDefinition BrokenNodes[] = {LibraryNode("Test.LibraryE").Version(2, nullptr)};

constexpr Span<const MaterialNodeDefinition> FirstLists[] = {FirstNodes};
constexpr Span<const MaterialNodeDefinition> SecondLists[] = {SecondNodes};
constexpr Span<const MaterialNodeDefinition> CaseClashLists[] = {CaseClashNodes};
constexpr Span<const MaterialNodeDefinition> BuiltinPrefixLists[] = {BuiltinPrefixNodes};
constexpr Span<const MaterialNodeDefinition> RepeatedLists[] = {RepeatedNodes};
constexpr Span<const MaterialNodeDefinition> BrokenLists[] = {BrokenNodes};

// 사본 수를 세는 lease다.
struct CountedLease {
    ModuleLease Acquire() noexcept {
        auto lease = ModuleLease::Acquire(
            this, [](void* context) noexcept { ++static_cast<CountedLease*>(context)->count; },
            [](void* context) noexcept { --static_cast<CountedLease*>(context)->count; });
        return lease ? Move(lease.Value()) : ModuleLease();
    }

    int32 count = 0;
};

MaterialNodeGroup Group(StringView name, Span<const Span<const MaterialNodeDefinition>> lists,
                        ModuleLease lease = {}) noexcept {
    return MaterialNodeGroup{name, lists, nullptr, Move(lease)};
}

// 알림 수와 알림 안에서 읽은 번호다.
struct LibraryProbe {
    explicit LibraryProbe(MaterialNodeLibrary& source) noexcept : library(&source) {
    }

    static void OnChanged(void* context) noexcept {
        auto& self = *static_cast<LibraryProbe*>(context);
        ++self.calls;
        auto current = self.library->Current();
        self.revision = current ? current.Value()->Revision() : 0;
    }

    MaterialNodeLibrary* library;
    uint32 calls = 0;
    uint64 revision = 0;
};

} // namespace

// 엔진 노드만 있는 첫 스냅숏과, 등록 오류마다 번호와 스냅숏이 그대로인 것을 본다.
TEST(MaterialNodeLibrary_RegisterRejects) {
    SystemAllocator allocator;
    MaterialNodeLibrary library(allocator);
    const uint64 start = library.Revision();
    auto initial = library.Current();
    REQUIRE(initial);
    CHECK(initial.Value()->Revision() == start);
    CHECK(initial.Value()->Groups().Size() == 1);
    CHECK(initial.Value()->RegisteredGroups().IsEmpty());
    CHECK(initial.Value()->Groups()[0].definitions.Data() == BuiltinMaterialNodeGroups().Data());
    const MaterialNodeDefinition* add = initial.Value()->Find("material.ADD");
    REQUIRE(add != nullptr);
    CHECK(add->type == StringView("Material.Add"));

    CHECK(library.Register(Group("", FirstLists)).Error() == ErrorCode::InvalidArgument);
    CHECK(library.Register(Group("Empty", {})).Error() == ErrorCode::InvalidArgument);
    CHECK(library.Register(Group("Prefix", BuiltinPrefixLists)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(library.Register(Group("Repeated", RepeatedLists)).Error() == ErrorCode::InvalidArgument);
    CHECK(library.Register(Group("Broken", BrokenLists)).Error() == ErrorCode::InvalidArgument);
    CHECK(library.Revision() == start);

    auto first = library.Register(Group("First", FirstLists));
    REQUIRE(first);
    CHECK(library.Revision() == start + 1);
    CHECK(library.Register(Group("Clash", CaseClashLists)).Error() == ErrorCode::AlreadyExists);
    CHECK(library.Revision() == start + 1);

    // 바뀌지 않으면 같은 스냅숏을 준다. 옛 스냅숏은 그대로다.
    auto current = library.Current();
    auto again = library.Current();
    REQUIRE(current && again);
    CHECK(current.Value().Get() == again.Value().Get());
    CHECK(current.Value()->Find("Test.LibraryB") == &FirstNodes[1]);
    CHECK(initial.Value()->Find("Test.LibraryB") == nullptr);

    first.Value().Reset();
    CHECK(library.Revision() == start + 2);
    first.Value().Reset();
    CHECK(library.Revision() == start + 2);
    // 뺀 이름은 다시 쓸 수 있다.
    auto clash = library.Register(Group("Clash", CaseClashLists));
    CHECK(clash.IsOk());
}

// 등록 순서로 묶음이 나오고, 이동한 등록은 한 번만 뺀다.
TEST(MaterialNodeLibrary_OrderAndMove) {
    SystemAllocator allocator;
    MaterialNodeLibrary library(allocator);
    auto first = library.Register(Group("First", FirstLists));
    auto second = library.Register(Group("Second", SecondLists));
    REQUIRE(first && second);
    {
        auto nodes = library.Current();
        REQUIRE(nodes);
        REQUIRE(nodes.Value()->RegisteredGroups().Size() == 2);
        CHECK(nodes.Value()->RegisteredGroups()[0].name == StringView("First"));
        CHECK(nodes.Value()->RegisteredGroups()[1].name == StringView("Second"));
    }

    const uint64 before = library.Revision();
    MaterialNodeRegistration moved = Move(first.Value());
    CHECK(!first.Value());
    CHECK(static_cast<bool>(moved));
    CHECK(library.Revision() == before);
    // 대입은 쥐고 있던 묶음을 뺀다.
    moved = Move(second.Value());
    CHECK(library.Revision() == before + 1);
    auto nodes = library.Current();
    REQUIRE(nodes);
    REQUIRE(nodes.Value()->RegisteredGroups().Size() == 1);
    CHECK(nodes.Value()->RegisteredGroups()[0].name == StringView("Second"));
}

// 해제한 뒤에도 스냅숏을 쥔 쪽이 있으면 lease가 남고, 마지막 사본이 없어질 때 모두 돌아온다.
TEST(MaterialNodeLibrary_SnapshotKeepsLease) {
    SystemAllocator allocator;
    MaterialNodeLibrary library(allocator);
    CountedLease lease;
    auto registered = library.Register(Group("First", FirstLists, lease.Acquire()));
    REQUIRE(registered);
    CHECK(lease.count == 1);
    auto held = library.Current();
    REQUIRE(held);
    CHECK(lease.count == 2);

    registered.Value().Reset();
    CHECK(lease.count == 1);
    CHECK(held.Value()->Find("Test.LibraryA") == &FirstNodes[0]);
    auto after = library.Current();
    REQUIRE(after);
    CHECK(after.Value()->Find("Test.LibraryA") == nullptr);
    CHECK(lease.count == 1);
    held.Value().Reset();
    CHECK(lease.count == 0);

    // 등록에 실패하면 lease를 갖지 않는다.
    CHECK(!library.Register(Group("Broken", BrokenLists, lease.Acquire())));
    CHECK(lease.count == 0);
}

// 등록의 할당 실패는 아무것도 바꾸지 않는다. 해제는 할당하지 않는다. 스냅숏을 만들지 못하면 다시
// 부를 수 있다.
TEST(MaterialNodeLibrary_AllocationFailures) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    MaterialNodeLibrary library(allocator);
    const uint64 start = library.Revision();
    allocator.FailFromAttempt(1);
    CHECK(library.Register(Group("First", FirstLists)).Error() == ErrorCode::OutOfMemory);
    CHECK(library.Current().Error() == ErrorCode::OutOfMemory);
    CHECK(library.Revision() == start);
    allocator.DisableFailure();

    auto first = library.Register(Group("First", FirstLists));
    auto second = library.Register(Group("Second", SecondLists));
    REQUIRE(first && second);
    // 스냅숏 할당의 모든 자리에서 실패해 본다.
    for (uint64 attempt = 1;; ++attempt) {
        allocator.FailOnAttempt(attempt);
        auto nodes = library.Current();
        const bool reached = allocator.Attempts() >= attempt;
        allocator.DisableFailure();
        if (!reached) {
            CHECK(nodes.IsOk());
            break;
        }

        CHECK(nodes.Error() == ErrorCode::OutOfMemory);
    }

    allocator.FailFromAttempt(1);
    first.Value().Reset();
    CHECK(allocator.Attempts() == 0);
    CHECK(library.Revision() == start + 3);
    allocator.DisableFailure();
    auto nodes = library.Current();
    REQUIRE(nodes);
    CHECK(nodes.Value()->Find("Test.LibraryA") == nullptr);
    CHECK(nodes.Value()->Find("Test.LibraryC") == &SecondNodes[0]);
}

// 구독은 등록과 해제마다 한 번 불리고, 콜백 안의 Current는 새 번호다. 실패한 등록은 알리지 않는다.
// 가운데 구독을 먼저 없애도 나머지가 이어진다.
TEST(MaterialNodeLibrary_Listeners) {
    SystemAllocator allocator;
    MaterialNodeLibrary library(allocator);
    LibraryProbe probes[] = {LibraryProbe(library), LibraryProbe(library), LibraryProbe(library)};
    MaterialNodeLibraryListener first(library, &probes[0], &LibraryProbe::OnChanged);
    {
        MaterialNodeLibraryListener second(library, &probes[1], &LibraryProbe::OnChanged);
        MaterialNodeLibraryListener third(library, &probes[2], &LibraryProbe::OnChanged);
        CHECK(!library.Register(Group("Broken", BrokenLists)));
        CHECK(probes[0].calls == 0);
        auto registered = library.Register(Group("First", FirstLists));
        REQUIRE(registered);
        for (const LibraryProbe& probe : probes) {
            CHECK(probe.calls == 1);
            CHECK(probe.revision == library.Revision());
        }
    }

    // 등록 객체가 블록 끝에서 먼저 없어지며 세 구독 모두에 알렸다.
    CHECK(probes[0].calls == 2);
    CHECK(probes[1].calls == 2);
    CHECK(probes[2].calls == 2);
    auto registered = library.Register(Group("Second", SecondLists));
    REQUIRE(registered);
    CHECK(probes[0].calls == 3);
    CHECK(probes[1].calls == 2);
    CHECK(probes[2].calls == 2);
}

} // namespace rocks::material::node_library_tests
