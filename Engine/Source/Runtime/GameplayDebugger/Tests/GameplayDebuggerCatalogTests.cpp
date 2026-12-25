#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <GameplayDebugger/GameplayDebuggerCatalog.h>
#include <GameplayDebugger/GameplayDebuggerCategoryOffer.h>
#include <GameplayDebugger/GameplayDebuggerReport.h>
#include <ModuleLoader/HostServices.h>
#include <TestSupport/Test.h>

// 디버거 항목 목록 시험이다(Docs/Design/GameplayDebugger 1.3절).
namespace rocks::test::gameplay_debugger_catalog_tests_file {

namespace {

class PlainCategory final : public GameplayDebuggerCategory {
public:
    void Collect(const GameplayDebuggerContext&, GameplayDebuggerReport& out) noexcept override {
        out.Line().Text("plain");
    }
};

class ListCategory final : public GameplayDebuggerCategory {
public:
    explicit ListCategory(Allocator& allocator) noexcept : rows_(allocator) {
    }

    void Collect(const GameplayDebuggerContext&, GameplayDebuggerReport&) noexcept override {
    }

private:
    Array<int32> rows_;
};

using Types = Span<const GameplayDebuggerCategoryType>;

} // namespace

// 올린 차례로 모이고, 뺀 묶음만 사라진다.
TEST(GameplayDebuggerCatalog_CollectsInOrder) {
    const GameplayDebuggerCategoryType first[] = {
        MakeGameplayDebuggerCategoryType<PlainCategory>("A"),
        MakeGameplayDebuggerCategoryType<ListCategory>("B")};
    const GameplayDebuggerCategoryType second[] = {
        MakeGameplayDebuggerCategoryType<PlainCategory>("C")};
    SystemAllocator allocator;
    GameplayDebuggerCatalog catalog(allocator);
    REQUIRE(catalog.Add("One", Types(first)) && catalog.Add("Two", Types(second)));
    Array<GameplayDebuggerCategoryType> types(allocator);
    REQUIRE(catalog.Collect(types));
    REQUIRE(types.Size() == 3);
    CHECK(types[0].name == "A" && types[1].name == "B" && types[2].name == "C");
    for (const GameplayDebuggerCategoryType& type : types) {
        auto made = type.create(allocator);
        CHECK(made && made.Value());
    }

    catalog.Remove(Types(first));
    catalog.Remove(Types(first));
    types.Clear();
    REQUIRE(catalog.Collect(types));
    REQUIRE(types.Size() == 1);
    CHECK(types[0].name == "C");
    catalog.Remove(Types(second));
}

// 이름이 없거나 겹치면 하나도 올리지 않는다.
TEST(GameplayDebuggerCatalog_RejectsBadNames) {
    const GameplayDebuggerCategoryType health[] = {
        MakeGameplayDebuggerCategoryType<PlainCategory>("Health")};
    const GameplayDebuggerCategoryType same[] = {
        MakeGameplayDebuggerCategoryType<PlainCategory>("Other"),
        MakeGameplayDebuggerCategoryType<PlainCategory>("HEALTH")};
    const GameplayDebuggerCategoryType twice[] = {
        MakeGameplayDebuggerCategoryType<PlainCategory>("New"),
        MakeGameplayDebuggerCategoryType<PlainCategory>("new")};
    const GameplayDebuggerCategoryType unnamed[] = {
        MakeGameplayDebuggerCategoryType<PlainCategory>("")};
    // 이름은 설정의 쉼표 목록에 적힌다.
    const GameplayDebuggerCategoryType spaced[] = {
        MakeGameplayDebuggerCategoryType<PlainCategory>("Two Words")};
    GameplayDebuggerCategoryType outside[] = {
        MakeGameplayDebuggerCategoryType<PlainCategory>("Outside")};
    outside[0].slot = GameplayDebuggerMaxSlots;
    GameplayDebuggerCategoryType empty[1];
    empty[0].name = "Empty";
    SystemAllocator allocator;
    GameplayDebuggerCatalog catalog(allocator);
    REQUIRE(catalog.Add("One", Types(health)));
    CHECK(catalog.Add("Two", Types(same)).Error() == ErrorCode::AlreadyExists);
    CHECK(catalog.Add("Two", Types(twice)).Error() == ErrorCode::AlreadyExists);
    CHECK(catalog.Add("Two", Types(unnamed)).Error() == ErrorCode::InvalidArgument);
    CHECK(catalog.Add("Two", Types(spaced)).Error() == ErrorCode::InvalidArgument);
    CHECK(catalog.Add("Two", Types(outside)).Error() == ErrorCode::InvalidArgument);
    CHECK(catalog.Add("Two", Types(empty)).Error() == ErrorCode::InvalidArgument);
    Array<GameplayDebuggerCategoryType> types(allocator);
    REQUIRE(catalog.Collect(types));
    CHECK(types.Size() == 1);
    catalog.Remove(Types(health));
}

// 도우미는 한 번만 올리고, 소멸할 때 내린다.
TEST(GameplayDebuggerCatalog_OfferWithdraws) {
    const GameplayDebuggerCategoryType types[] = {
        MakeGameplayDebuggerCategoryType<PlainCategory>("A")};
    SystemAllocator allocator;
    HostServices services(allocator);
    GameplayDebuggerCatalog catalog(allocator);
    Array<GameplayDebuggerCategoryType> found(allocator);
    {
        GameplayDebuggerCategoryOffer offer;
        CHECK(offer.Offer(services, "One", Types(types)).Error() == ErrorCode::NotFound);
        REQUIRE(services.Register(catalog));
        REQUIRE(offer.Offer(services, "One", Types(types)));
        CHECK(offer.Offer(services, "One", Types(types)).Error() == ErrorCode::AlreadyExists);
        REQUIRE(catalog.Collect(found));
        CHECK(found.Size() == 1);
    }

    found.Clear();
    REQUIRE(catalog.Collect(found));
    CHECK(found.IsEmpty());
    REQUIRE(services.Unregister(catalog));
}

} // namespace rocks::test::gameplay_debugger_catalog_tests_file
