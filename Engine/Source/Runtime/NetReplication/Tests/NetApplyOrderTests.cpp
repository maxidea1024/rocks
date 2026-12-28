#include "NetApplyTestSupport.h"

#include <Base/InitializerList.h>

// 받는 쪽이 객체를 만들고, 쓰고, 끝내고, 알리는 순서의 시험이다(Docs/Design/GameNetworking 6.19절).
namespace rocks::net::test {
namespace net_apply_order_tests_file {

using namespace reflection_fixture;

// 한 frame에 파괴, 갱신, 역할, 생성이 섞여 온다. 서로 가리키는 새 객체와 있던 객체는 통지에서
// 서로를 본다.
TEST(NetApply_OneFrameGoesInOrder) {
    ReplicationTypes types;
    ApplyRig rig(types);
    const NetObjectId gone = rig.Add();
    const NetObjectId kept = rig.Add();
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("spawn:1 spawn:2 finish:1 finish:2 "));

    rig.server.replication.Unregister(gone);
    const NetObjectId made = rig.Add();
    REQUIRE(rig.Server(kept).SetPower(5));
    REQUIRE(rig.Server(kept).SetCharge(7));
    rig.Server(kept).leader = WeakObjectRef<Object>(rig.ServerHandle(made));
    rig.server.Mark(rig.ServerHandle(kept), "leader");
    REQUIRE(rig.server.replication.SetOwner(kept, rig.connection));
    REQUIRE(rig.Server(made).SetPower(3));
    rig.Server(made).leader = WeakObjectRef<Object>(rig.ServerHandle(kept));
    bool whole = true;
    rig.onEvent = ApplyRig::Hook::CreateLambda([&](const ApplyEvent& event) noexcept {
        if (event.self == nullptr) {
            return;
        }

        // 어느 통지에서 보아도 frame의 모든 값이 들어 있다.
        whole = whole && rig.client.replication.IsOwned(kept) && rig.Client(2)->power == 5 &&
                rig.Client(2)->charge == 7 &&
                rig.Client(2)->leader.Handle() == rig.ClientHandle(3) &&
                rig.Client(3)->power == 3 && rig.Client(3)->leader.Handle() == rig.ClientHandle(2);
    });
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("destroy:1 spawn:3 role:2 finish:3 *On.power:3 *On.leader:3 "
                     "Apply.power:2 Heard.power:2 On.power:2 Heard.charge:2 On.charge:2 "
                     "On.leader:2 told:2 "));
    CHECK(whole);
    CHECK(rig.client.replication.ApplyPending(rig.client.context, 0) == 0);
    CHECK(rig.Traced(""));
}

// 새 부분은 있던 객체의 것이라도 첫 값이다. 뺀 부분은 새 부분을 만들기 전에 없앤다.
TEST(NetApply_AddedPartsStartWithTheirValues) {
    ReplicationTypes types;
    ApplyRig rig(types);
    const NetObjectId id = rig.Add();
    ApplyRig::Listener& first = rig.AddPart(id);
    REQUIRE(first.SetPower(2));
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("spawn:1 part:11 finish:1 finishPart:1 *On.power:11 "));

    const ObjectHandle old = first.Handle();
    ApplyRig::Listener& second = rig.AddPart(id);
    REQUIRE(second.SetCharge(4));
    REQUIRE(rig.Server(id).SetCharge(6));
    REQUIRE(rig.server.replication.RemoveSubobject(old));
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("destroyPart:1 part:12 finishPart:1 *On.charge:12 Heard.charge:1 "
                     "On.charge:1 "));
}

// 있던 객체의 새 부분을 모두 끝낸 뒤에 새 객체를 끝낸다. 레코드의 순서와 무관하다.
TEST(NetApply_NewPartsStartBeforeNewObjects) {
    ReplicationTypes types;
    for (const bool partFirst : {false, true}) {
        ApplyRig rig(types);
        const NetObjectId id = rig.Add();
        CHECK(rig.Exchange() == ErrorCode::None);
        (void)rig.Traced("spawn:1 finish:1 ");
        if (partFirst) {
            (void)rig.AddPart(id);
            (void)rig.Add();
        } else {
            (void)rig.Add();
            (void)rig.AddPart(id);
        }

        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK(rig.trace.View().EndsWith("finishPart:1 finish:2 "));
    }
}

// 만든 직후와 같은 값은 알리지 않는다. 다시 온 같은 값도 그렇다.
TEST(NetApply_EqualValuesAreNotTold) {
    ReplicationTypes types;
    ApplyRig rig(types);
    const NetObjectId id = rig.Add();
    REQUIRE(rig.Server(id).SetCharge(7));
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("spawn:1 finish:1 *On.charge:1 "));

    rig.server.replication.Resend(rig.connection, id);
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced(""));

    // 이쪽 코드가 먼저 고쳐 두었으면 그 값이 이전 값이다.
    int32 previous = -1;
    rig.onEvent = ApplyRig::Hook::CreateLambda([&](const ApplyEvent& event) noexcept {
        previous = event.Is("On.charge", 1) ? event.call->previous : previous;
    });
    REQUIRE(rig.Client(1)->SetCharge(8));
    CHECK(rig.Traced("~Heard.charge:1 "));
    REQUIRE(rig.Server(id).SetCharge(8));
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced(""));
    REQUIRE(rig.Client(1)->SetCharge(20));
    CHECK(rig.Traced("~Heard.charge:1 "));
    REQUIRE(rig.Server(id).SetCharge(9));
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("Heard.charge:1 On.charge:1 "));
    CHECK((previous == 20 && rig.Client(1)->charge == 9));
}

// 끝내는 동안 이쪽 코드가 덮은 첫 값은 되돌리고, 그것에서 나온 상태를 다시 맞추게 세 곳을 모두
// 부른다.
TEST(NetApply_OverwrittenFirstValuesAreWrittenAgain) {
    ReplicationTypes types;
    struct Case {
        int32 received;
        int32 written;
        StringView expected; // finish 뒤의 것
        uint32 overwritten;
    };
    const Case cases[] = {
        {5, 3, "~Apply.power:1 ~Heard.power:1 *Apply.power:1 *Heard.power:1 *On.power:1 ", 1},
        // 받은 값이 처음 값과 같아도 되돌렸으면 알린다.
        {0, 5, "~Apply.power:1 ~Heard.power:1 *Apply.power:1 *Heard.power:1 *On.power:1 ", 1},
        // 같은 값으로 덮었다. setter가 바뀐 것이 없다고 본다.
        {5, 5, "*On.power:1 ", 0},
    };
    for (const Case& tested : cases) {
        ApplyRig rig(types);
        const NetObjectId id = rig.Add();
        if (tested.received != 0) {
            REQUIRE(rig.Server(id).SetPower(tested.received));
        }

        rig.onEvent = ApplyRig::Hook::CreateLambda([&](const ApplyEvent& event) noexcept {
            if (event.name == "finish") {
                CHECK(rig.Client(1)->power == tested.received);
                REQUIRE(rig.Client(1)->SetPower(tested.written));
            }
        });
        LogCounter logs(types.allocator);
        CHECK(rig.Exchange() == ErrorCode::None);
        String expected(types.allocator);
        REQUIRE(expected.TryAppend("spawn:1 finish:1 "));
        REQUIRE(expected.TryAppend(tested.expected));
        CHECK(rig.Traced(expected.View()));
        CHECK(rig.Client(1)->power == tested.received);
        CHECK(rig.client.stats.Total(StatReplInitialOverwritten) == tested.overwritten);
        CHECK(logs.warnings == (IsReleaseBuild ? 0 : tested.overwritten));

        // 필드마다 한 번만 경고한다.
        (void)rig.Add();
        rig.onEvent = ApplyRig::Hook::CreateLambda([&](const ApplyEvent& event) noexcept {
            if (event.name == "finish") {
                REQUIRE(rig.Client(2)->SetPower(1));
            }
        });
        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK(rig.Client(2)->power == 0);
        CHECK(logs.warnings == (IsReleaseBuild ? 0 : 1));
    }
}

// 뒤에 끝난 객체의 코드가 앞에 끝난 새 객체를 덮어도 되돌린다. 있던 객체를 고친 것은 그대로다.
TEST(NetApply_LaterObjectsCannotOverwriteFirstValues) {
    ReplicationTypes types;
    ApplyRig rig(types);
    const NetObjectId old = rig.Add();
    CHECK(rig.Exchange() == ErrorCode::None);
    const NetObjectId first = rig.Add();
    (void)rig.Add();
    REQUIRE(rig.Server(first).SetCharge(4));
    rig.trace.Clear();
    rig.onEvent = ApplyRig::Hook::CreateLambda([&](const ApplyEvent& event) noexcept {
        if (event.Is("finish", 3)) {
            REQUIRE(rig.Client(2)->SetCharge(40));
            REQUIRE(rig.Client(1)->SetCharge(10));
        }
    });
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("spawn:2 spawn:3 finish:2 finish:3 ~Heard.charge:2 ~Heard.charge:1 "
                     "*Heard.charge:2 *On.charge:2 "));
    CHECK((rig.Client(2)->charge == 4 && rig.Client(1)->charge == 10));
    CHECK(rig.Server(old).charge == 0);
}

// 시작하지 못한 객체는 다시 만들지 않는다. 그것을 가리키던 필드는 통지 전에 null이 된다.
TEST(NetApply_ObjectsThatFailToStartAreDropped) {
    ReplicationTypes types;
    ApplyRig rig(types);
    const NetObjectId owner = rig.Add();
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.trace.Clear();
    const NetObjectId bad = rig.Add();
    ApplyRig::Listener& part = rig.AddPart(bad);
    REQUIRE(rig.Server(bad).SetPower(3));
    REQUIRE(part.SetPower(4));
    rig.Server(owner).leader = WeakObjectRef<Object>(rig.ServerHandle(bad));
    rig.server.Mark(rig.ServerHandle(owner), "leader");
    REQUIRE(rig.Server(owner).SetCharge(2));
    rig.client.host.finishError = ErrorCode::OutOfMemory; // 메모리 오류라도 다시 하지 않는다
    LogCounter logs(types.allocator);
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("spawn:2 part:21 finish:2 Heard.charge:1 On.charge:1 "));
    CHECK(rig.Client(1)->leader.Handle().IsNull());
    CHECK((rig.client.replication.Find(bad).IsNull() && rig.Client(2) == nullptr));
    CHECK((rig.client.stats.Total(StatReplFinishFailed) == 1 && logs.errors == 1));
    CHECK(rig.client.replication.UnresolvedReferences() == 1);

    // 뒤의 값과 파괴는 host에 가지 않는다.
    rig.client.host.finishError = ErrorCode::None;
    REQUIRE(rig.Server(bad).SetPower(9));
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.client.replication.ApplyPending(rig.client.context, 0) == 0);
    rig.server.replication.Unregister(bad);
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced(""));
    CHECK((rig.client.replication.ObjectCount() == 1 && logs.errors == 1));
}

// 시작하지 못한 부분만 없어지고 나머지는 그대로다. 있던 참조가 null이 되는 것도 한 번 알린다.
TEST(NetApply_PartsThatFailToStartAreDropped) {
    ReplicationTypes types;
    for (const bool base : {true, false}) {
        ApplyRig rig(types);
        const NetObjectId id = rig.Add();
        const NetObjectId owner = base ? rig.Add(2) : id;
        if (!base) {
            (void)rig.Exchange();
            rig.trace.Clear();
        }

        ApplyRig::Listener* part = base ? nullptr : &rig.AddPart(owner);
        const ObjectHandle target =
            base ? rig.server.replication.Parts(owner)[1].object : part->Handle();
        rig.Server(id).leader = WeakObjectRef<Object>(target);
        rig.server.Mark(rig.ServerHandle(id), "leader");
        REQUIRE(rig.Server(id).SetPower(1));
        if (base) {
            rig.client.host.lost.Set(1);
        } else {
            rig.client.host.finishSubobjectError = ErrorCode::InvalidArgument;
        }

        LogCounter logs(types.allocator);
        rig.onEvent = ApplyRig::Hook::CreateLambda([&](const ApplyEvent& event) noexcept {
            CHECK((event.self == nullptr || rig.Client(1)->leader.Handle().IsNull()));
        });
        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK(rig.Traced(base ? "spawn:1 spawn:2 finish:1 finish:2 *On.power:1 "
                              : "part:11 finishPart:1 Apply.power:1 Heard.power:1 On.power:1 "));
        // 객체 1은 부분이 없으므로 lost는 2에만 든다.
        CHECK(logs.errors == 1);
        CHECK(rig.client.stats.Total(StatReplFinishFailed) == 1);
        CHECK(!rig.client.replication.Find(owner).IsNull());
        CHECK(rig.client.host.subobjectsDestroyed == 0); // host가 이미 없앴다
        CHECK(rig.client.replication.Find(NetObjectReference{.object = owner, .part = 1}).IsNull());
        if (base) {
            CHECK(!rig.client.replication.Find(NetObjectReference{.object = owner, .part = 2})
                       .IsNull());
        }

        rig.Settle();
        CHECK(rig.Traced(""));
    }
}

// 끝내는 동안 자기를 없앤 객체는 실패가 아니다. 남은 통지와 역할 알림이 없다.
TEST(NetApply_ObjectsMayEndThemselvesWhileStarting) {
    ReplicationTypes types;
    ApplyRig rig(types);
    const NetObjectId id = rig.Add();
    REQUIRE(rig.Server(id).SetPower(3));
    LogCounter logs(types.allocator);
    rig.onEvent = ApplyRig::Hook::CreateLambda([&](const ApplyEvent& event) noexcept {
        if (event.name == "finish") {
            rig.client.host.Lose(rig.ClientHandle(1));
        }
    });
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("spawn:1 finish:1 "));
    REQUIRE(rig.server.replication.SetOwner(id, rig.connection));
    REQUIRE(rig.Server(id).SetPower(4));
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("role:1 "));
    CHECK((rig.client.stats.Total(StatReplFinishFailed) == 0 && logs.errors == 0));
    rig.server.replication.Unregister(id);
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("destroy:1 "));
}

// 이쪽 코드가 없앤 객체에는 부분을 만들지도, 만들어 둔 부분을 시작하지도 않는다.
TEST(NetApply_EndedObjectsGetNoParts) {
    ReplicationTypes types;
    ApplyRig rig(types);
    const NetObjectId id = rig.Add();
    (void)rig.AddPart(id);
    LogCounter logs(types.allocator);
    rig.onEvent = ApplyRig::Hook::CreateLambda([&](const ApplyEvent& event) noexcept {
        if (event.Is("finish", 1)) {
            rig.client.host.Lose(rig.ClientHandle(1));
        }
    });
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("spawn:1 part:11 finish:1 "));
    REQUIRE(rig.AddPart(id).SetPower(3));
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.client.replication.ApplyPending(rig.client.context, 0) == 0);
    CHECK((rig.Traced("") && logs.errors == 0));
    rig.Settle();
}

// 통지를 받은 코드가 객체를 없애면 그 객체의 남은 통지는 버린다. 다른 객체와 다른 부분의 것은 간다.
TEST(NetApply_NoticesStopAtTheEndOfTheObject) {
    ReplicationTypes types;
    enum class Lost {
        Itself,
        Other,
        PartOnly
    };
    struct Case {
        Lost lost;
        StringView expected;
    };
    const Case cases[] = {
        {Lost::Itself, "role:1 Apply.power:1 Apply.power:2 Heard.power:2 On.power:2 "},
        {Lost::Other, "role:1 Apply.power:1 Heard.power:1 On.power:1 Heard.charge:1 On.charge:1 "
                      "Apply.power:11 Heard.power:11 On.power:11 told:1 "},
        {Lost::PartOnly, "role:1 Apply.power:1 Heard.power:1 On.power:1 Heard.charge:1 "
                         "On.charge:1 Apply.power:2 Heard.power:2 On.power:2 told:1 "},
    };
    for (const Case& tested : cases) {
        ApplyRig rig(types);
        const NetObjectId first = rig.Add();
        const NetObjectId second = rig.Add();
        ApplyRig::Listener& part = rig.AddPart(first);
        CHECK(rig.Exchange() == ErrorCode::None);
        rig.trace.Clear();
        REQUIRE(rig.Server(first).SetPower(1));
        REQUIRE(rig.Server(first).SetCharge(2));
        REQUIRE(part.SetPower(3));
        REQUIRE(rig.Server(second).SetPower(4));
        REQUIRE(rig.server.replication.SetOwner(first, rig.connection));
        const Lost lost = tested.lost;
        rig.onEvent = ApplyRig::Hook::CreateLambda([&rig, lost](const ApplyEvent& event) noexcept {
            if (!event.Is("Apply.power", 1)) {
                return;
            }

            if (lost == Lost::PartOnly) {
                rig.client.host.LosePart(rig.ClientHandle(1), rig.ClientHandle(11));
            } else {
                rig.client.host.Lose(rig.ClientHandle(lost == Lost::Itself ? 1 : 2));
            }
        });
        CHECK(rig.Exchange() == ErrorCode::None);
        CHECK(rig.Traced(tested.expected));
        rig.Settle();
    }
}

// 앞의 통지를 받은 코드가 목록에 남은 필드를 고쳐도 그 통지는 한 번 간다. 이전 값은 frame이 쓰기
// 전의 것이고, setter의 통지는 받은 값의 것이 아니다.
TEST(NetApply_SettersInsideNoticesKeepTheOrder) {
    ReplicationTypes types;
    ApplyRig rig(types);
    const NetObjectId id = rig.Add();
    REQUIRE(rig.Server(id).SetCharge(1));
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.trace.Clear();
    REQUIRE(rig.Server(id).SetPower(5));
    REQUIRE(rig.Server(id).SetCharge(2));
    int32 previous = 0;
    int32 seen = 0;
    rig.onEvent = ApplyRig::Hook::CreateLambda([&](const ApplyEvent& event) noexcept {
        if (event.Is("Heard.power", 1)) {
            REQUIRE(event.self->SetCharge(99));
        } else if (event.Is("On.charge", 1)) {
            previous = event.call->previous;
            seen = event.self->charge;
            REQUIRE(event.self->SetPower(6));
        }
    });
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("Apply.power:1 Heard.power:1 ~Heard.charge:1 On.power:1 Heard.charge:1 "
                     "On.charge:1 ~Apply.power:1 ~Heard.power:1 "));
    CHECK((previous == 1 && seen == 99));
}

// 첫 역할과 끝내기 전의 변화는 알리지 않는다. 값은 끝내기 전에 새 것이다.
TEST(NetApply_RolesAreStoredBeforeTheyAreTold) {
    ReplicationTypes types;
    ApplyRig rig(types);
    const NetObjectId id = rig.Add();
    REQUIRE(rig.server.replication.SetController(id, rig.connection));
    rig.client.host.spawnError = ErrorCode::OutOfMemory;
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced(""));
    REQUIRE(rig.server.replication.SetOwner(id, rig.connection));
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced(""));
    rig.client.host.spawnError = ErrorCode::None;
    CHECK(rig.client.replication.ApplyPending(rig.client.context, 0) == 0);
    CHECK(rig.Traced("spawn:1 finish:1 "));
    CHECK(rig.client.host.givenUp == 0); // 메모리가 모자란 것은 다시 한다
    CHECK((rig.client.host.lastOwned && rig.client.host.lastRole == NetRole::Controlling));

    // 만들었지만 부분이 없어 끝내지 못한 동안이다.
    const NetObjectId late = rig.Add();
    (void)rig.AddPart(late);
    rig.client.host.subobjectError = ErrorCode::OutOfMemory;
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("spawn:2 "));
    REQUIRE(rig.server.replication.SetOwner(late, rig.connection));
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("role:2 "));
    rig.client.host.subobjectError = ErrorCode::None;
    CHECK(rig.client.replication.ApplyPending(rig.client.context, 0) == 0);
    CHECK(rig.Traced("part:21 finish:2 finishPart:2 "));

    // 끝난 뒤의 변화는 값이 먼저 가고 필드 통지 뒤에 알린다.
    REQUIRE(rig.server.replication.SetOwner(late, 0));
    REQUIRE(rig.Server(late).SetCharge(3));
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("role:2 Heard.charge:2 On.charge:2 told:2 "));
}

// 시작하기 전의 객체에도 알린다. 문맥이 그것을 말한다.
TEST(NetApply_NoticesTellWhetherPlayBegan) {
    ReplicationTypes types;
    ApplyRig rig(types);
    const NetObjectId id = rig.Add();
    REQUIRE(rig.Server(id).SetCharge(1));
    rig.client.host.playing = false;
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("spawn:1 finish:1 *On.charge:1^ "));
    REQUIRE(rig.Server(id).SetCharge(2));
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("Heard.charge:1^ On.charge:1^ "));
    rig.client.host.playing = true;
    REQUIRE(rig.Server(id).SetCharge(3));
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("Heard.charge:1 On.charge:1 "));
}

// 나뉜 필드는 멤버가 여럿 바뀌어도 한 번 알린다.
TEST(NetApply_SplitFieldsAreToldOnce) {
    ReplicationTypes types;
    ApplyRig rig(types);
    const NetObjectId id = rig.Add();
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.trace.Clear();
    rig.Server(id).hit.damage = 40;
    rig.Server(id).hit.point = Vec3(1.0f, 2.0f, 3.0f);
    rig.server.Mark(rig.ServerHandle(id), "hit");
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("On.hit:1 "));
    CHECK(rig.Client(1)->hit.damage == 40);
    // 정밀도 아래의 차이는 바뀐 것이 아니다.
    rig.Client(1)->hit.point = Vec3(1.1f, 2.0f, 3.0f);
    rig.Server(id).hit.damage = 41;
    rig.server.Mark(rig.ServerHandle(id), "hit");
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced("On.hit:1 "));
    rig.server.replication.Resend(rig.connection, id);
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK(rig.Traced(""));
}

// 떼어 낼 객체는 마지막 값을 알린 뒤에 놓는다.
TEST(NetApply_LastValuesAreToldBeforeTheEnd) {
    ReplicationTypes types;
    ApplyRig rig(types);
    const NetObjectId id = rig.Add();
    CHECK(rig.Exchange() == ErrorCode::None);
    rig.trace.Clear();
    REQUIRE(rig.Server(id).SetCharge(3));
    rig.server.replication.StopReplication(id, rig.server.context);
    for (uint32 round = 0; round < 3; ++round) {
        CHECK(rig.Exchange() == ErrorCode::None);
    }

    CHECK(rig.Traced("Heard.charge:1 On.charge:1 detach:1 "));
}

} // namespace net_apply_order_tests_file
} // namespace rocks::net::test
