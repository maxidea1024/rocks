#include "InspectorTestFixture.h"

#include <Base/Compiler.h>
#include <Core/Memory/UniquePtr.h>
#include <Inspector/InspectorRowCompanion.h>
#include <Inspector/InspectorValueEditors.h>

// 행의 짝(InspectorRowCompanion) 시험이다(Docs/Design/RocksStrata 29.8절 ST6d23 STD418 — 창 없이):
// 한 행에 하나, 다시 지어도 남음, 대상·문서·행이 바뀌면 부숨, 값을 읽을 때마다 다시 보이기.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_companion_tests_file {

using editor::ContainerOp;
using editor::FieldHandle;
using editor::InspectorRowCompanion;
using editor::InspectorSource;
using editor::InspectorValueArgs;
using inspector_test_fixture::Fixture;
using world_fixture::InspectorHolderComponent;

namespace {

constexpr StringView HolderRow = "InspectorHolderComponent/Holder/holder";
constexpr StringView HoldersRow = "InspectorHolderComponent/Holder/holders";
constexpr StringView FirstHolderRow = "InspectorHolderComponent/Holder/holders/0";

struct Counts {
    uint32 refreshed = 0;
    uint32 destroyed = 0;
    // 마지막으로 다시 보인 행이다.
    bool isValid = false;
};

class CountingCompanion final : public InspectorRowCompanion {
public:
    explicit CountingCompanion(Counts& counts) noexcept : counts_(counts) {
    }

    ~CountingCompanion() override {
        ++counts_.destroyed;
    }

    StringView Kind() const noexcept override {
        return "Counting";
    }

    Result<void> Refresh(const InspectorValueArgs& args) noexcept override {
        ++counts_.refreshed;
        counts_.isValid = args.handle.IsValid();
        return Result<void>::Success();
    }

private:
    Counts& counts_;
};

UniquePtr<InspectorRowCompanion> Make(Fixture& fixture, Counts& counts) noexcept {
    auto made = UniquePtr<CountingCompanion>::TryMake(fixture.allocator, counts);
    CHECK(made.IsOk());
    return made ? UniquePtr<InspectorRowCompanion>(Move(made.Value()))
                : UniquePtr<InspectorRowCompanion>();
}

} // namespace

// 행 하나에 하나이고, 같은 대상을 다시 지어도 같은 객체다.
TEST(InspectorCompanion_StaysWithTheRow) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorHolderComponent>();
    REQUIRE(!probe.IsNull());
    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());

    Counts counts;
    Counts refused;
    const FieldHandle holder = source.Handle(source.FindKey(HolderRow));
    CHECK(holder.Companion() == nullptr);
    CHECK(holder.SetCompanion({}).Error() == ErrorCode::InvalidArgument);
    CHECK(FieldHandle().SetCompanion(Make(fixture, refused)).Error() == ErrorCode::NotFound);
    CHECK(refused.destroyed == 1);
    REQUIRE(holder.SetCompanion(Make(fixture, counts)).IsOk());
    CHECK(holder.SetCompanion(Make(fixture, refused)).Error() == ErrorCode::AlreadyExists);
    CHECK(refused.destroyed == 2);
    InspectorRowCompanion* const companion = holder.Companion();
    REQUIRE(companion != nullptr);
    CHECK(companion->Kind() == StringView("Counting"));
    // 다른 행에는 없다.
    CHECK(source.Handle(source.FindKey(HoldersRow)).Companion() == nullptr);

    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    CHECK(source.Handle(source.FindKey(HolderRow)).Companion() == companion);
    REQUIRE(source.Rebuild().IsOk());
    CHECK(source.Handle(source.FindKey(HolderRow)).Companion() == companion);
    CHECK(counts.destroyed == 0);
    CHECK(counts.refreshed == 2 && counts.isValid);
}

// 값을 다시 읽으면 칸이 없어도 부르고, 그 행을 끄는 동안에는 부르지 않는다.
TEST(InspectorCompanion_RefreshesAfterValues) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorHolderComponent>();
    REQUIRE(!probe.IsNull());
    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    Counts counts;
    const FieldHandle holder = source.Handle(source.FindKey(HolderRow));
    REQUIRE(holder.SetCompanion(Make(fixture, counts)).IsOk());

    source.SyncCells(nullptr);
    CHECK(counts.refreshed == 1);
    auto begun = holder.BeginEdit();
    REQUIRE(begun.IsOk() && begun.Value().IsSuccess());
    source.SyncCells(nullptr);
    CHECK(counts.refreshed == 1);
    CHECK(holder.EndEdit(false).IsOk());
    source.SyncCells(nullptr);
    CHECK(counts.refreshed == 2);
}

// 대상, 문서, 원본이 바뀌면 부순다. 같은 대상이라도 수가 다르면 다른 대상이다.
TEST(InspectorCompanion_EndsWithTheTargets) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe<InspectorHolderComponent>();
    const ObjectHandle second = fixture.MakeProbe<InspectorHolderComponent>();
    REQUIRE(!first.IsNull() && !second.IsNull());
    const ObjectHandle one[] = {first};
    const ObjectHandle other[] = {second};
    const ObjectHandle both[] = {first, second};
    Counts counts;
    {
        InspectorSource source(fixture.allocator);
        const auto attach = [&]() noexcept {
            return source.SetTargets(fixture.Targets(one)).IsOk() &&
                   source.Handle(source.FindKey(HolderRow))
                       .SetCompanion(Make(fixture, counts))
                       .IsOk();
        };
        REQUIRE(attach());
        REQUIRE(source.SetTargets(fixture.Targets(other)).IsOk());
        CHECK(counts.destroyed == 1);
        CHECK(source.Handle(source.FindKey(HolderRow)).Companion() == nullptr);

        REQUIRE(attach());
        REQUIRE(source.SetTargets(fixture.Targets(both)).IsOk());
        CHECK(counts.destroyed == 2);

        REQUIRE(attach());
        source.ForgetDocument();
        CHECK(counts.destroyed == 3);

        REQUIRE(attach());
    }

    CHECK(counts.destroyed == 4);
}

// 다시 지은 표에 그 행이 없으면 그것만 부순다.
TEST(InspectorCompanion_EndsWithTheLostRow) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorHolderComponent>();
    REQUIRE(!probe.IsNull());
    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    const auto edit = [&](ContainerOp op) noexcept {
        auto edited = source.Handle(source.FindKey(HoldersRow)).EditContainer(op);
        return edited && edited.Value().IsSuccess() &&
               source.SetTargets(fixture.Targets(one)).IsOk();
    };
    REQUIRE(edit(ContainerOp::Add));

    Counts element;
    Counts holder;
    REQUIRE(
        source.Handle(source.FindKey(FirstHolderRow)).SetCompanion(Make(fixture, element)).IsOk());
    REQUIRE(source.Handle(source.FindKey(HolderRow)).SetCompanion(Make(fixture, holder)).IsOk());
    REQUIRE(edit(ContainerOp::Clear));
    CHECK(element.destroyed == 1);
    CHECK(holder.destroyed == 0 && holder.refreshed == 1);
}

// 배열의 원소 수가 바뀌면 같은 번호의 행이 다른 원소일 수 있다. 그 배열 안의 짝은 부순다.
TEST(InspectorCompanion_EndsWhenTheArrayMoves) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorHolderComponent>();
    REQUIRE(!probe.IsNull());
    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    const auto edit = [&](StringView row, ContainerOp op) noexcept {
        auto edited = source.Handle(source.FindKey(row)).EditContainer(op);
        return edited && edited.Value().IsSuccess() &&
               source.SetTargets(fixture.Targets(one)).IsOk();
    };
    REQUIRE(edit(HoldersRow, ContainerOp::Add) && edit(HoldersRow, ContainerOp::Add));

    Counts element;
    Counts holder;
    const auto attach = [&](StringView row, Counts& counts) noexcept {
        return source.Handle(source.FindKey(row)).SetCompanion(Make(fixture, counts)).IsOk();
    };
    REQUIRE(attach(FirstHolderRow, element) && attach(HolderRow, holder));
    // 수가 그대로면 남는다.
    REQUIRE(source.Rebuild().IsOk());
    CHECK(element.destroyed == 0);
    REQUIRE(edit(FirstHolderRow, ContainerOp::Insert));
    CHECK(element.destroyed == 1);
    REQUIRE(attach(FirstHolderRow, element));
    REQUIRE(edit(FirstHolderRow, ContainerOp::Delete));
    CHECK(element.destroyed == 2 && holder.destroyed == 0);
}

} // namespace inspector_companion_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
