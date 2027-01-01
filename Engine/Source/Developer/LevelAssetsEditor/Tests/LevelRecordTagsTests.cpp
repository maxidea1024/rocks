// 저장 기록의 색인 태그 모으기 시험이다(Docs/Design/Prefab 16.44절): hook 등록의 검사, 값 안의
// struct 기록마다 부르기, 읽지 못한 것의 표시, 배치 원소의 hook, "없음" 태그를 본다. 레벨과
// prefab의 저장은 PrefabEditor 시험(PrefabRecordTagsTests)이 본다.
#include "../../../Runtime/AssetRuntime/Tests/AssetTestSupport.h"
#include "LevelRecordTagsTestHook.h"

#include <AssetRuntime/PackageTags.h>
#include <Core/Move.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelNodeTagSink.h>
#include <LevelAssetsEditor/LevelNodeTags.h>
#include <LevelAssetsEditor/LevelRecordTags.h>
#include <Object/InstancedStruct.h>
#include <Serialization/Archive.h>
#include <Serialization/Record.h>
#include <TestSupport/Test.h>
#include <World/World.h>
#include <WorldTestFixtures/CommandContainerFixture.generated.h>
#include <WorldTestFixtures/PrefabOverrideFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

namespace rocks::record_tags_test {

namespace level_record_tags_tests_file {

namespace {

using namespace rocks::asset_test;
using world_fixture::CommandContainerEntry;
using world_fixture::PrefabOverridePoint;

constexpr uint32 UnknownWire = 999;
constexpr StringView OtherKey = "Fixture.Other";
constexpr StringView OtherUnreadableKey = "Fixture.OtherUnreadable";

// 다른 struct의 hook이다. 값을 내지 않는다.
Result<bool> ReadNothing(Allocator&, Span<const uint8>, Array<String>&) noexcept {
    return Result<bool>::Success(true);
}

constexpr LevelRecordTagsHook OtherHook{OtherKey, NoNumberValue, OtherUnreadableKey, &ReadNothing};

struct RecordTagsScene {
    RecordTagsScene() noexcept : hooks(env.allocator, env.types) {
        ready = env.Ready() && RegisterWorldTypes(env.modules).IsOk() &&
                generated::WorldTestFixtures::RegisterModuleTypes(env.modules).IsOk();
    }

    // weight를 적은 CommandContainerEntry의 기록이다. 버전은 지금보다 옛것이어도 된다.
    Result<Array<uint8>> Entry(int64 weight, uint32 version) noexcept {
        ArchiveWriter value(env.allocator);
        RecordBuilder record(env.allocator, GeneratedType<CommandContainerEntry>::Id(), version);
        if (!value.WriteI64(weight) ||
            !record.AddField(NumberField<CommandContainerEntry>(), WireType::I64, value.View())) {
            return Result<Array<uint8>>::Failure(ErrorCode::OutOfMemory);
        }

        return record.Build();
    }

    Result<void> Collect(WireType wire, Span<const uint8> payload,
                         LevelNodeTagSink& sink) noexcept {
        return CollectLevelRecordTags(env.allocator, hooks, static_cast<uint32>(wire), payload,
                                      sink);
    }

    AssetEnv env;
    AssetTypeHookTable hooks;
    bool ready = false;
};

usize CountKey(const LevelNodeTagSink& sink, StringView key) noexcept {
    usize count = 0;
    for (const LevelNodeTag& tag : sink.Tags()) {
        count += tag.key.View() == key ? 1 : 0;
    }

    return count;
}

bool Holds(const LevelNodeTagSink& sink, StringView key, StringView value) noexcept {
    for (const LevelNodeTag& tag : sink.Tags()) {
        if (tag.key.View() == key && tag.value.View() == value) {
            return true;
        }
    }

    return false;
}

// 원소가 든 수를 기록처럼 걷는 배치 hook이다. 수가 음수면 실패한다.
Result<void> CollectEntryPlacement(Allocator& allocator, const AssetTypeHookTable&,
                                   const InstancedStruct<>& element,
                                   LevelNodeTagSink& sink) noexcept {
    (void)allocator;
    const auto* const entry = element.Get<CommandContainerEntry>();
    if (entry == nullptr || entry->weight < 0) {
        return Result<void>::Failure(ErrorCode::Cancelled);
    }

    return sink.Add(NumberTagKey, "placed");
}

constexpr LevelPlacementRecordTagsHook EntryPlacementHook{&CollectEntryPlacement};

} // namespace

// 빈 칸과 저장이 스스로 내는 키는 등록할 수 없고, 같은 타입은 한 번만 등록한다.
TEST(LevelRecordTags_RegisterChecksTheHook) {
    RecordTagsScene scene;
    REQUIRE(scene.ready);
    const TypeId type = GeneratedType<CommandContainerEntry>::Id();
    const LevelRecordTagsHook& valid = NumberTagsHook<CommandContainerEntry>;
    const auto refused = [&](TypeId target, const LevelRecordTagsHook& hook) noexcept {
        auto registered = RegisterLevelRecordTags(scene.hooks, target, hook);
        return !registered && registered.Error() == ErrorCode::InvalidArgument;
    };

    CHECK(refused(TypeId{}, valid));
    CHECK(
        refused(type, LevelRecordTagsHook{"", NoNumberValue, NumberUnreadableKey, valid.collect}));
    CHECK(refused(type, LevelRecordTagsHook{NumberTagKey, "", NumberUnreadableKey, valid.collect}));
    CHECK(refused(type, LevelRecordTagsHook{NumberTagKey, NoNumberValue, "", valid.collect}));
    CHECK(refused(type, LevelRecordTagsHook{NumberTagKey, NoNumberValue, NumberUnreadableKey}));

    const StringView reserved[] = {"Level.Mine",        "Prefab.Mine",
                                   "DerivedAsset.Mine", LevelLightingDataTagKey,
                                   LevelHlodDataTagKey, HlodLevelTagKey};
    for (const StringView key : reserved) {
        CHECK(refused(type,
                      LevelRecordTagsHook{key, NoNumberValue, NumberUnreadableKey, valid.collect}));
        CHECK(refused(type, LevelRecordTagsHook{NumberTagKey, NoNumberValue, key, valid.collect}));
    }

    auto first = RegisterLevelRecordTags(scene.hooks, type, valid);
    REQUIRE(first);
    CHECK(RegisterLevelRecordTags(scene.hooks, type, valid).Error() == ErrorCode::AlreadyExists);

    CHECK(RegisterLevelPlacementRecordTags(scene.hooks, TypeId{}, EntryPlacementHook).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(RegisterLevelPlacementRecordTags(scene.hooks, type, LevelPlacementRecordTagsHook{})
              .Error() == ErrorCode::InvalidArgument);
}

// 값 안의 기록마다 그 타입의 hook을 부른다. 같은 값은 태그 하나이고, 옛 버전의 기록도 읽는다.
// 필드가 없는 기록은 이름과 함께 "읽지 못함"을 낸다. hook이 없는 타입은 넘긴다.
TEST(LevelRecordTags_CollectReadsEveryRecord) {
    RecordTagsScene scene;
    REQUIRE(scene.ready);
    auto entries = RegisterNumberTags<CommandContainerEntry>(scene.hooks);
    REQUIRE(entries);
    Allocator& allocator = scene.env.allocator;
    const uint32 version = GeneratedType<CommandContainerEntry>::Schema().version;
    auto five = scene.Entry(5, version);
    auto again = scene.Entry(5, version);
    auto newer = scene.Entry(8, version + 1);
    RecordBuilder nothing(allocator, GeneratedType<CommandContainerEntry>::Id(), version);
    auto old = nothing.Build();
    RecordBuilder point(allocator, GeneratedType<PrefabOverridePoint>::Id(), version);
    auto other = point.Build();
    REQUIRE(five && again && newer && old && other);

    const auto write = [](ArchiveWriter& out, Span<const Array<uint8>* const> records) noexcept {
        bool written = out.WriteU32(static_cast<uint32>(records.Size())).IsOk();
        for (const Array<uint8>* record : records) {
            written = written && out.WriteU64(record->Size()) && out.WriteRaw(record->View());
        }

        return written;
    };

    const Array<uint8>* const readable[] = {&five.Value(), &again.Value(), &newer.Value(),
                                            &other.Value()};
    ArchiveWriter list(allocator);
    REQUIRE(write(list, readable));
    LevelNodeTagSink numbers(allocator);
    REQUIRE(scene.Collect(WireType::RecordList, list.View(), numbers));
    CHECK(numbers.Tags().Size() == 2);
    CHECK(Holds(numbers, NumberTagKey, "5") && Holds(numbers, NumberTagKey, "8"));

    const Array<uint8>* const mixed[] = {&old.Value(), &five.Value()};
    ArchiveWriter partly(allocator);
    REQUIRE(write(partly, mixed));
    LevelNodeTagSink both(allocator);
    REQUIRE(scene.Collect(WireType::RecordList, partly.View(), both));
    CHECK(both.Tags().Size() == 2 && Holds(both, NumberTagKey, "5"));
    CHECK(Holds(both, NumberUnreadableKey, LevelRecordUnreadableTagValue));

    // hook의 오류와 손상된 기록은 그대로 오류다.
    auto failing = scene.Entry(FailingNumber, version);
    REQUIRE(failing);
    LevelNodeTagSink none(allocator);
    CHECK(scene.Collect(WireType::Record, failing.Value().View(), none).Error() ==
          ErrorCode::Cancelled);
    const Span<const uint8> whole = five.Value().View();
    CHECK(scene.Collect(WireType::Record, Span<const uint8>(whole.Data(), whole.Size() - 1), none)
              .Error() == ErrorCode::CorruptData);
    CHECK(none.Tags().IsEmpty());
}

// 모르는 wire는 등록된 모든 hook의 "읽지 못함"이고 byte 배열은 아니다. "없음"은 그 키의 태그가
// 하나도 없는 hook에만 더한다.
TEST(LevelRecordTags_MarksTheUnseenAndTheUnused) {
    RecordTagsScene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    const uint8 bytes[] = {1, 2, 3, 4};
    LevelNodeTagSink unhooked(allocator);
    REQUIRE(FinishLevelRecordTags(allocator, scene.hooks, unhooked));
    CHECK(unhooked.Tags().IsEmpty());

    auto entries = RegisterNumberTags<CommandContainerEntry>(scene.hooks);
    auto points =
        RegisterLevelRecordTags(scene.hooks, GeneratedType<PrefabOverridePoint>::Id(), OtherHook);
    REQUIRE(entries && points);
    LevelNodeTagSink plain(allocator);
    REQUIRE(scene.Collect(WireType::Bytes, Span<const uint8>(bytes), plain));
    CHECK(plain.Tags().IsEmpty());

    LevelNodeTagSink sink(allocator);
    REQUIRE(CollectLevelRecordTags(allocator, scene.hooks, UnknownWire, Span<const uint8>(bytes),
                                   sink));
    CHECK(sink.Tags().Size() == 2);
    CHECK(Holds(sink, NumberUnreadableKey, LevelRecordUnreadableTagValue));
    CHECK(Holds(sink, OtherUnreadableKey, LevelRecordUnreadableTagValue));

    auto five = scene.Entry(5, GeneratedType<CommandContainerEntry>::Schema().version);
    REQUIRE((five && scene.Collect(WireType::Record, five.Value().View(), sink)));
    REQUIRE(FinishLevelRecordTags(allocator, scene.hooks, sink));
    CHECK(CountKey(sink, NumberTagKey) == 1 && Holds(sink, NumberTagKey, "5"));
    CHECK(CountKey(sink, OtherKey) == 1 && Holds(sink, OtherKey, NoNumberValue));
}

// 배치 원소는 타입의 hook이 걷는다. 빈 원소는 넘기고, hook이 없는 타입이 있으면 "읽지 못함"이다.
// 기록 태그 hook이 하나도 없으면 배치를 보지 않는다.
TEST(LevelRecordTags_PlacementsUseTheirHooks) {
    RecordTagsScene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    InstancedStruct<> placements[2];
    REQUIRE(placements[1].Emplace<CommandContainerEntry>(scene.env.types, allocator));
    LevelNodeTagSink unhooked(allocator);
    REQUIRE(CollectLevelPlacementRecordTags(allocator, scene.hooks, placements, unhooked));
    CHECK(unhooked.Tags().IsEmpty());

    auto entries = RegisterNumberTags<CommandContainerEntry>(scene.hooks);
    REQUIRE(entries);
    LevelNodeTagSink missing(allocator);
    REQUIRE(CollectLevelPlacementRecordTags(allocator, scene.hooks, placements, missing));
    CHECK(missing.Tags().Size() == 1);
    CHECK(Holds(missing, NumberUnreadableKey, LevelRecordUnreadableTagValue));

    auto placed = RegisterLevelPlacementRecordTags(
        scene.hooks, GeneratedType<CommandContainerEntry>::Id(), EntryPlacementHook);
    REQUIRE(placed);
    LevelNodeTagSink found(allocator);
    REQUIRE(CollectLevelPlacementRecordTags(allocator, scene.hooks, placements, found));
    CHECK(found.Tags().Size() == 1 && Holds(found, NumberTagKey, "placed"));

    placements[1].Get<CommandContainerEntry>()->weight = -1;
    CHECK(CollectLevelPlacementRecordTags(allocator, scene.hooks, placements, found).Error() ==
          ErrorCode::Cancelled);
}

} // namespace level_record_tags_tests_file

} // namespace rocks::record_tags_test
