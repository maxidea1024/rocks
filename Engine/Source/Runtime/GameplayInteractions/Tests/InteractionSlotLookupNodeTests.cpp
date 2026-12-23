#include "InteractionNodeTestSupport.h"

#include <Base/InitializerList.h>
#include <GameplayInteractions/InteractionSlotLookup.h>
#include <GameplayInteractions/Tasks/FindSlotEntranceTask.generated.h>
#include <GameplayInteractions/Tasks/FindSlotEntranceTask.h>
#include <GameplayInteractions/Tasks/FindSlotTask.generated.h>
#include <GameplayInteractions/Tasks/FindSlotTask.h>
#include <GameplayInteractions/Tasks/GetSlotActorTask.generated.h>
#include <GameplayInteractions/Tasks/GetSlotActorTask.h>
#include <GameplayInteractions/Tasks/GetSlotEntranceTagsTask.generated.h>
#include <GameplayInteractions/Tasks/GetSlotEntranceTagsTask.h>
#include <SmartObjects/SmartObjectSlotEntrance.generated.h>
#include <SmartObjects/SmartObjectSlotEntrance.h>
#include <SmartObjects/SmartObjectSlotLink.generated.h>
#include <SmartObjects/SmartObjectSlotLink.h>

// 자리와 입구를 찾거나 읽는 노드의 시험이다(Docs/Design/SmartObject 6.5절).
namespace rocks::test {

namespace interaction_slot_lookup_tests_file {

namespace {

using namespace interaction_test;
using Status = StateTreeRunStatus;

constexpr double Tolerance = 0.01;
constexpr Vec3d FarEntrance(100.0, 0.0, 0.0);
// 사용자(0, 50, 0)에게 더 가깝다.
constexpr Vec3d NearEntrance(0.0, 70.0, 0.0);

void AddLink(InteractionScene& scene, SmartObjectSlotDefinition& from, StringView tag,
             uint64 target) noexcept {
    auto& link = scene.definition.AddData<SmartObjectSlotLink>(from);
    link.tag = scene.Tag(tag);
    link.linkedSlotId = InteractionDefinition::SlotId(target);
}

// 확인을 모두 끈 입구 찾기다. 확인의 뜻은 SmartObjects가 시험한다.
struct EntranceNodeScene : NodeScene<FindSlotEntranceTask> {
    EntranceNodeScene() noexcept : slot(definition.AddSlot()) {
        node.projectNavigation = false;
        node.traceGround = false;
        node.checkTransition = false;
        node.checkEntranceOverlap = false;
        node.checkSlotOverlap = false;
        ready = ready && OnOwnSlot("referenceSlot");
    }

    SmartObjectSlotEntrance& Entrance(const Vec3d& offset) noexcept {
        auto& entrance = definition.AddData<SmartObjectSlotEntrance>(slot);
        entrance.offset = offset;
        return entrance;
    }

    SmartObjectSlotDefinition& slot;
};

} // namespace

TEST(InteractionFindSlot_FindsByLinkOrActivity) {
    struct Case {
        InteractionSlotLookup lookup;
        const char* tag;
        // 찾는 자리다. 음수면 없다.
        int32 found;
    };

    const Case cases[] = {
        {InteractionSlotLookup::LinkTag, "Link.Partner", 2},
        {InteractionSlotLookup::LinkTag, "Link.Partner.Left", 2},
        {InteractionSlotLookup::LinkTag, "Activity.Sit", -1},
        {InteractionSlotLookup::ActivityTag, "Activity.Sit", 1},
        {InteractionSlotLookup::ActivityTag, "Activity.Sit.Bench", 1},
        {InteractionSlotLookup::ActivityTag, "Activity.Sleep", 2},
        {InteractionSlotLookup::ActivityTag, "Link.Partner", -1},
    };
    for (const Case& each : cases) {
        NodeScene<FindSlotTask> scene;
        REQUIRE(scene.ready && scene.OnOwnSlot("referenceSlot"));
        scene.node.lookup = each.lookup;
        scene.node.tag = scene.Tag(each.tag);
        SmartObjectSlotDefinition& own = scene.definition.AddSlot();
        SmartObjectSlotDefinition& bench = scene.definition.AddSlot(Vec3d(100.0, 0.0, 0.0));
        SmartObjectSlotDefinition& bed = scene.definition.AddSlot(Vec3d(200.0, 0.0, 0.0));
        AddLink(scene, own, "Link.Partner.Left", 3);
        AddLink(scene, own, "Link.Partner", 2);
        REQUIRE(bench.activityTags.tags.TryPushBack(scene.Tag("Activity.Sit.Bench")));
        REQUIRE(bed.activityTags.tags.TryPushBack(scene.Tag("Activity.Sit")) &&
                bed.activityTags.tags.TryPushBack(scene.Tag("Activity.Sleep")));
        REQUIRE(scene.Open());
        InteractionUser user(scene);
        REQUIRE(user.Sit(scene.Slot()));
        TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        if (each.found < 0) {
            // 없는 것은 오류가 아니라 실패다.
            CHECK(user.StartAndTick() == Status::Failed);
            CHECK(logs.Count(LogLevel::Error, NodeFailureError) == 0);
            continue;
        }

        REQUIRE(user.Start() == Status::Running);
        SmartObjectSlotHandle found;
        CHECK(scene.Read(
            user, [&](const FindSlotTaskInstanceData& data) noexcept { found = data.resultSlot; }));
        CHECK(found == scene.Slot(static_cast<uint16>(each.found)));
        CHECK(user.Stop());
    }
}

// 앞 노드가 찾은 상대 자리에서 상호작용하는 Actor를 읽는다.
TEST(InteractionGetSlotActor_ReadsTheUserOfTheSlot) {
    struct Case {
        bool partner;
        bool failIfNotFound;
        Status status;
    };

    const Case cases[] = {
        {true, true, Status::Running},
        {false, false, Status::Running},
        {false, true, Status::Failed},
    };
    for (const Case& each : cases) {
        NodeScene<FindSlotTask> scene;
        REQUIRE(scene.ready && scene.OnOwnSlot("referenceSlot"));
        scene.node.tag = scene.Tag("Link.Partner");
        auto& reader = scene.tree.Add<GetSlotActorTask>(scene.tree.root, "Reader");
        reader.failIfNotFound = each.failIfNotFound;
        const auto from = FieldSegment<FindSlotTaskInstanceData>(scene.tree, "resultSlot");
        const auto to = FieldSegment<GetSlotActorTaskInstanceData>(scene.tree, "targetSlot");
        REQUIRE(
            BindPath(scene.tree, scene.node.id, Segments(&from, 1), reader.id, Segments(&to, 1)));
        SmartObjectSlotDefinition& own = scene.definition.AddSlot();
        static_cast<void>(scene.definition.AddSlot(Vec3d(100.0, 0.0, 0.0)));
        AddLink(scene, own, "Link.Partner", 2);
        REQUIRE(scene.Open());

        // 상대는 tree를 돌리지 않고 자리에 적기만 한다.
        const SmartObjectClaimHandle held = scene.Claim(scene.Slot(1));
        const ObjectHandle partner = scene.world.SpawnAt(Vec3d(100.0, 0.0, 0.0));
        REQUIRE(held.IsSet() && !partner.IsNull());
        if (each.partner) {
            InstancedStruct<> written;
            REQUIRE(written.Emplace<InteractionSlotUser>(scene.world.Current().Objects().Types(),
                                                         scene.world.allocator));
            written.Get<InteractionSlotUser>()->actor = WeakObjectRef<Actor>(partner);
            REQUIRE(scene.Objects().SetSlotData(held, Move(written)));
        }

        InteractionUser user(scene);
        REQUIRE(user.Sit(scene.Slot()));
        REQUIRE(user.StartAndTick() == each.status);
        if (each.status != Status::Running) {
            continue;
        }

        ObjectHandle found = user.actor;
        CHECK(scene.ReadNode<GetSlotActorTaskInstanceData>(
            user, reader.id, [&](const GetSlotActorTaskInstanceData& data) noexcept {
                found = data.resultActor.Handle();
            }));
        CHECK(found == (each.partner ? partner : ObjectHandle{}));
        CHECK(user.Stop());
    }
}

TEST(InteractionFindSlotEntrance_GivesTheEntrance) {
    struct Case {
        SmartObjectLocationType type;
        SmartObjectEntranceSelection selection;
        uint32 found;
        Vec3d location;
        // 입구의 yaw 방향 단위 벡터다. 나올 때는 반대다.
        Vec3d forward;
    };

    constexpr Vec3d Ahead(1.0, 0.0, 0.0);
    const Case cases[] = {
        {SmartObjectLocationType::Entry, SmartObjectEntranceSelection::First, 0, FarEntrance,
         Ahead},
        {SmartObjectLocationType::Entry, SmartObjectEntranceSelection::NearestToSearchLocation, 1,
         NearEntrance, Ahead},
        {SmartObjectLocationType::Exit, SmartObjectEntranceSelection::First, 0, FarEntrance,
         Vec3d(-1.0, 0.0, 0.0)},
    };
    for (const Case& each : cases) {
        EntranceNodeScene scene;
        REQUIRE(scene.ready);
        scene.node.locationType = each.type;
        scene.node.selection = each.selection;
        REQUIRE(scene.Entrance(FarEntrance).tags.tags.TryPushBack(scene.Tag("Entrance.Left")));
        static_cast<void>(scene.Entrance(NearEntrance));
        REQUIRE(scene.Open());
        InteractionUser user(scene);
        REQUIRE(user.Sit(scene.Slot()) && user.Start() == Status::Running);
        SmartObjectEntranceHandle entrance;
        Transform place;
        usize tagCount = 0;
        CHECK(scene.Read(user, [&](const FindSlotEntranceTaskInstanceData& data) noexcept {
            entrance = data.entranceHandle;
            place = data.entranceTransform;
            tagCount = data.entranceTags.tags.Size();
        }));
        CHECK(entrance.slot == scene.Slot() && entrance.entrance == each.found);
        CHECK((place.translation - each.location).Length() < Tolerance);
        CHECK((place.TransformVector(Ahead) - each.forward).Length() < Tolerance);
        CHECK(tagCount == (each.found == 0 ? 1u : 0u));
        CHECK(user.Stop());
    }
}

// 쓸 입구가 없으면 알리지 않고 실패한다. 자리로 대신할 수 있다.
TEST(InteractionFindSlotEntrance_WithoutAnEntrance) {
    for (const bool fallback : {true, false}) {
        EntranceNodeScene scene;
        REQUIRE(scene.ready);
        scene.node.useSlotLocationAsFallback = fallback;
        REQUIRE(scene.Open());
        InteractionUser user(scene);
        REQUIRE(user.Sit(scene.Slot()));
        TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        CHECK(user.StartAndTick() == (fallback ? Status::Running : Status::Failed));
        CHECK(logs.Count(LogLevel::Error, NodeFailureError) == 0);
        if (fallback) {
            SmartObjectEntranceHandle entrance;
            CHECK(scene.Read(user, [&](const FindSlotEntranceTaskInstanceData& data) noexcept {
                entrance = data.entranceHandle;
            }));
            CHECK(entrance.slot == scene.Slot() && entrance.IsSlotItself());
            CHECK(user.Stop());
        }
    }
}

TEST(InteractionGetSlotEntranceTags_ReadsTheClaimedEntrance) {
    struct Case {
        uint32 entrance;
        Status status;
        usize tags;
    };

    const Case cases[] = {
        {0, Status::Running, 1},
        {1, Status::Running, 0},
        {SmartObjectEntranceHandle::SlotItself, Status::Running, 0},
        {2, Status::Failed, 0},
    };
    for (const Case& each : cases) {
        NodeScene<GetSlotEntranceTagsTask> scene;
        REQUIRE(scene.ready);
        const auto to = FieldSegment<GetSlotEntranceTagsTaskInstanceData>(scene.tree, "entrance");
        REQUIRE(BindPath(scene.tree,
                         scene.tree.ContextId(InteractionStateTreeSchema::EntranceHandleName),
                         Segments{}, scene.node.id, Segments(&to, 1)));
        SmartObjectSlotDefinition& slot = scene.definition.AddSlot();
        REQUIRE(scene.definition.AddData<SmartObjectSlotEntrance>(slot).tags.tags.TryPushBack(
            scene.Tag("Entrance.Left")));
        static_cast<void>(scene.definition.AddData<SmartObjectSlotEntrance>(slot));
        REQUIRE(scene.Open());
        InteractionUser user(scene);
        REQUIRE(user.Sit(scene.Slot()));
        user.setup.entrance.slot = scene.Slot();
        user.setup.entrance.entrance = each.entrance;
        TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        CHECK(user.StartAndTick() == each.status);
        CHECK(logs.Count(LogLevel::Error, NodeFailureError) ==
              (each.status == Status::Failed ? 1u : 0u));
        if (each.status == Status::Running) {
            usize count = IndexNone;
            CHECK(scene.Read(user, [&](const GetSlotEntranceTagsTaskInstanceData& data) noexcept {
                count = data.entranceTags.tags.Size();
            }));
            CHECK(count == each.tags && user.Stop());
        }
    }
}

} // namespace interaction_slot_lookup_tests_file

} // namespace rocks::test
