#include "ControlRigComponentScene.h"

#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/RotatingMovementComponent.generated.h>
#include <World/Movement/RotatingMovementComponent.h>

#include <Base/InitializerList.h>

// ControlRigComponent의 한 프레임, 이벤트, 순서, 함수다(Docs/Design/ControlRig 12.3, 12.6절).
namespace rocks::test {
namespace control_rig_component_run_tests_file {

using namespace control_rig_component_fixture;
using ComponentRef = WeakObjectRef<ControlRigComponent>;

constexpr int32 MoveUp = 1;

// arm을 지금 자리에서 위로 옮긴다. 실행한 수를 센다.
struct ArmScene : ComponentScene {
    ArmScene() noexcept {
        Bone("arm", NoElement, At(0.0, 0.0, 0.0));
        action = [](ComponentScene& scene, RigExecutionContext& context, int32) noexcept {
            auto& self = static_cast<ArmScene&>(scene);
            ++self.runs;
            RigHierarchy& rig = context.Hierarchy();
            Transform3d place = rig.Transform(0, RigSpace::Global);
            place.translation.z += 10.0;
            CHECK(rig.SetTransform(0, place, RigSpace::Global));
        };
    }

    bool Start(WorldKind kind = WorldKind::Game) noexcept {
        if (!ComponentScene::Start(kind)) {
            return false;
        }

        part = AddPart(actor, "Part");
        (void)Link(Output("Part", RigElementKind::Bone, "arm"));
        return true;
    }

    double Height() noexcept {
        return Place(part).translation.z;
    }

    RigElementKey Arm() noexcept {
        return {RigElementKind::Bone, Text("arm")};
    }

    ObjectHandle part;
    int runs = 0;
};

ErrorCode ErrorOf(const Result<void>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// --- 돌 때와 돌지 않을 때 ---

TEST(ControlRigComponent_ResetsBonesEachFrame) {
    ArmScene scene;
    scene.On(RigEvent::Forward, MoveUp);
    REQUIRE(scene.Start());
    scene.Step(3);
    CHECK((scene.runs == 3 && scene.Height() == 10.0));
    scene.With([](ControlRigComponent& rig) noexcept { rig.resetsToInitial = false; });
    scene.Step(2);
    CHECK(scene.Height() == 30.0);
}

TEST(ControlRigComponent_RunsOnlyWhenItCan) {
    ArmScene scene;
    scene.On(RigEvent::Forward, MoveUp);
    REQUIRE(scene.Start());
    scene.Step();
    REQUIRE(scene.runs == 1);
    const auto expectRest = [&](ErrorCode error) noexcept {
        const int before = scene.runs;
        scene.Step(2);
        CHECK(scene.runs == before);
        scene.With(
            [&](ControlRigComponent& rig) noexcept { CHECK(ErrorOf(rig.Update(0.1)) == error); });
    };
    // 끔.
    scene.With([](ControlRigComponent& rig) noexcept { CHECK(rig.SetEnabled(false)); });
    expectRest(ErrorCode::NotReady);
    scene.With([](ControlRigComponent& rig) noexcept { CHECK(rig.SetEnabled(true)); });
    scene.Step();
    CHECK(scene.runs == 2);
    // 크기 0.
    scene.WithScene(scene.component, [](SceneComponent& value) noexcept {
        CHECK(value.SetRelativeScale(Vec3d(1.0, 0.0, 1.0)));
    });
    expectRest(ErrorCode::NotReady);
    scene.WithScene(scene.component, [](SceneComponent& value) noexcept {
        CHECK(value.SetRelativeScale(Vec3d::One()));
    });
    scene.Step();
    CHECK(scene.runs == 3);
    // Update를 부를 때만 돈다.
    scene.With([](ControlRigComponent& rig) noexcept { rig.updatesOnTick = false; });
    scene.Step(2);
    CHECK(scene.runs == 3);
    scene.With([&](ControlRigComponent& rig) noexcept {
        CHECK(rig.Update(0.1));
        CHECK(ErrorOf(rig.Update(-0.1)) == ErrorCode::InvalidArgument);
    });
    CHECK(scene.runs == 4);
    // World가 멈추면 Tick이 없다.
    scene.With([](ControlRigComponent& rig) noexcept { rig.updatesOnTick = true; });
    scene.world->SetPaused(true);
    scene.Step(2);
    CHECK(scene.runs == 4);
    scene.world->SetPaused(false);
    // rig를 놓으면 출력은 마지막 자리에 남는다.
    scene.With([](ControlRigComponent& rig) noexcept {
        detail::ControlRigComponentTestAccess::Stop(rig);
        CHECK(rig.Instance() == nullptr);
        CHECK(rig.LinkState(0) == ControlRigLinkState::NotReady);
    });
    expectRest(ErrorCode::NotReady);
    CHECK(scene.Height() == 10.0);
}

TEST(ControlRigComponent_DoesNotRunInAnEditorWorld) {
    ArmScene scene;
    scene.On(RigEvent::Forward, MoveUp);
    REQUIRE(scene.Start(WorldKind::Editor));
    scene.Step(2);
    scene.With([](ControlRigComponent& rig) noexcept {
        CHECK(ErrorOf(rig.Update(0.1)) == ErrorCode::NotReady);
    });
    CHECK((scene.runs == 0 && scene.Height() == 0.0));
}

// 한도에 걸리면 앞의 출력이 남고, 이 컴포넌트가 움직이면 함께 움직인다.
TEST(ControlRigComponent_KeepsTheOutputOfAnUnfinishedSolve) {
    ArmScene scene;
    scene.OnStuck(RigEvent::Forward, MoveUp, "stuck");
    REQUIRE(scene.Start());
    int finished = 0;
    scene.With([&](ControlRigComponent& rig) noexcept {
        CHECK(rig.solveFinished.TryAddLambda([&finished](ComponentRef) noexcept { ++finished; }));
        rig.resetsToInitial = false;
    });
    scene.Step();
    REQUIRE((finished == 1 && scene.Height() == 10.0));
    const auto setStuck = [&](bool isStuck) noexcept {
        scene.With([&](ControlRigComponent& rig) noexcept {
            CHECK(rig.SetVariable(scene.Text("stuck"), RigValueView(RigValueType::Bool, &isStuck)));
        });
    };
    setStuck(true);
    scene.Put(scene.component, At(0.0, 0.0, 100.0));
    scene.Step();
    CHECK((finished == 1 && scene.Height() == 110.0));
    // 반만 풀린 본은 처음 자리로 돌아가 있다.
    setStuck(false);
    scene.Step();
    CHECK((finished == 2 && scene.Height() == 110.0));
}

// --- 이벤트 ---

// 이벤트 넷의 차례를 적고, 고른 이벤트에서 할 일을 한다.
struct EventScene : ArmScene {
    enum Moment : uint32 {
        BeforeConstruction,
        AfterConstruction,
        BeforeSolve,
        AfterSolve,
        Count
    };

    EventScene() noexcept {
        On(RigEvent::Construction, 0);
        On(RigEvent::Forward, MoveUp);
        On(RigEvent::Named, MoveUp, Text("Lift"));
        action = [](ComponentScene& scene, RigExecutionContext& context, int32 step) noexcept {
            if (step == 0) {
                static_cast<EventScene&>(scene).Note('C');
                return;
            }

            static_cast<EventScene&>(scene).Note('F');
            RigHierarchy& rig = context.Hierarchy();
            Transform3d place = rig.Transform(0, RigSpace::Global);
            place.translation.z += 10.0;
            CHECK(rig.SetTransform(0, place, RigSpace::Global));
        };
    }

    bool Start() noexcept {
        if (!ArmScene::Start()) {
            return false;
        }

        With([this](ControlRigComponent& rig) noexcept {
            Listen(rig.beforeConstruction, BeforeConstruction, 'b');
            Listen(rig.constructionFinished, AfterConstruction, 'c');
            Listen(rig.beforeSolve, BeforeSolve, 's');
            Listen(rig.solveFinished, AfterSolve, 'f');
        });
        return true;
    }

    void Listen(Event<ComponentRef>& event, Moment moment, char mark) noexcept {
        CHECK(event.TryAddLambda([this, moment, mark](ComponentRef sender) noexcept {
            CHECK(sender.Handle() == component);
            Note(mark);
            if (moment == chosen && body != nullptr) {
                CHECK(world->With<ControlRigComponent>(
                    component, [this](ControlRigComponent& rig) noexcept { body(*this, rig); }));
            }
        }));
    }

    void Note(char mark) noexcept {
        if (noted + 1 < sizeof(notes)) {
            notes[noted++] = mark;
        }
    }

    bool Took(StringView expected) noexcept {
        const bool isSame = StringView(notes, noted) == expected;
        noted = 0;
        return isSame;
    }

    using Body = void (*)(EventScene& scene, ControlRigComponent& rig);

    void RunAt(Moment moment, Body run) noexcept {
        chosen = moment;
        body = run;
    }

    Moment chosen = Count;
    Body body = nullptr;
    char notes[64] = {};
    usize noted = 0;
};

TEST(ControlRigComponentEvents_Order) {
    EventScene scene;
    REQUIRE(scene.Start());
    scene.Step(2);
    CHECK(scene.Took("bCcsFfsFf"));
    scene.With([](ControlRigComponent& rig) noexcept { rig.RequestConstruction(); });
    scene.Step(2);
    CHECK(scene.Took("bCcsFfsFf"));
}

// 이벤트 안에서 만들기를 요청하면 다음 프레임에 한다. 요소의 번호가 그 프레임 동안 그대로다.
TEST(ControlRigComponentEvents_ConstructionWaitsForTheNextFrame) {
    for (const EventScene::Moment moment :
         {EventScene::AfterConstruction, EventScene::BeforeSolve, EventScene::AfterSolve}) {
        EventScene scene;
        REQUIRE(scene.Start());
        scene.RunAt(moment, [](EventScene& self, ControlRigComponent& rig) noexcept {
            rig.RequestConstruction();
            self.body = nullptr;
        });
        scene.Step(3);
        CHECK(scene.Took("bCcsFfbCcsFfsFf"));
        CHECK(scene.Height() == 10.0);
    }
}

TEST(ControlRigComponentEvents_WhatIsAllowed) {
    for (uint32 index = 0; index < EventScene::Count; ++index) {
        const auto moment = static_cast<EventScene::Moment>(index);
        EventScene scene;
        REQUIRE(scene.Start());
        scene.Step();
        scene.RunAt(moment, [](EventScene& self, ControlRigComponent& rig) noexcept {
            self.body = nullptr;
            const ControlRigLink link;
            CHECK(ErrorOf(rig.SetRig(SoftObjectRef<ControlRig>(self.allocator))) ==
                  ErrorCode::Busy);
            CHECK(rig.AddLink(link).Error() == ErrorCode::Busy);
            CHECK(ErrorOf(rig.RemoveLink(0)) == ErrorCode::Busy);
            CHECK(ErrorOf(rig.SetLinks({})) == ErrorCode::Busy);
            CHECK(ErrorOf(rig.SetLinkWeight(0, 0.5f)) == ErrorCode::Busy);
            CHECK(ErrorOf(rig.Update(0.1)) == ErrorCode::Busy);
            const bool solves =
                self.chosen == EventScene::BeforeSolve || self.chosen == EventScene::AfterSolve;
            const auto lifted = rig.Execute(self.Text("Lift"), 0.1);
            CHECK((lifted ? ErrorCode::None : lifted.Error()) ==
                  (solves ? ErrorCode::None : ErrorCode::Busy));
            const auto current =
                rig.SetElementTransform(self.Arm(), Transform(), ControlRigSpace::Component);
            const auto initial =
                rig.SetElementTransform(self.Arm(), Transform(), ControlRigSpace::Component,
                                        {.pose = RigPoseKind::Initial});
            const ErrorCode expected = self.chosen == EventScene::BeforeConstruction
                                           ? ErrorCode::NotReady
                                           : ErrorCode::None;
            CHECK(ErrorOf(current) == expected);
            CHECK(ErrorOf(initial) == expected);
        });
        scene.With([](ControlRigComponent& rig) noexcept { rig.RequestConstruction(); });
        scene.Step();
        CHECK(scene.body == nullptr);
    }
}

// beforeSolve에서 바꾼 것은 풀이의 입력이고, solveFinished에서 바꾼 것은 그대로 나간다.
TEST(ControlRigComponentEvents_ChangesReachTheOutput) {
    const auto raise = [](EventScene& self, ControlRigComponent& rig) noexcept {
        CHECK(rig.SetElementTransform(self.Arm(), Placed(rig_test::At(0.0, 0.0, 200.0)),
                                      ControlRigSpace::World));
    };
    EventScene scene;
    REQUIRE(scene.Start());
    scene.RunAt(EventScene::BeforeSolve, raise);
    scene.Step();
    CHECK(scene.Height() == 210.0);
    scene.RunAt(EventScene::AfterSolve, raise);
    scene.Step();
    CHECK(scene.Height() == 200.0);
    // 처음 자세는 다음 만들기까지 남는다.
    scene.RunAt(EventScene::BeforeSolve, [](EventScene& self, ControlRigComponent& rig) noexcept {
        self.body = nullptr;
        CHECK(rig.SetElementTransform(self.Arm(), Placed(rig_test::At(0.0, 0.0, 30.0)),
                                      ControlRigSpace::Component, {.pose = RigPoseKind::Initial}));
    });
    scene.Step(2);
    CHECK(scene.Height() == 40.0);
    scene.With([](ControlRigComponent& rig) noexcept { rig.RequestConstruction(); });
    scene.Step();
    CHECK(scene.Height() == 10.0);
}

// 어느 이벤트에서 끄거나 놓거나 지워도 남은 일을 하지 않는다.
TEST(ControlRigComponentEvents_StoppingInsideStopsTheFrame) {
    const EventScene::Body stops[] = {
        [](EventScene&, ControlRigComponent& rig) noexcept { CHECK(rig.SetEnabled(false)); },
        [](EventScene&, ControlRigComponent& rig) noexcept {
            detail::ControlRigComponentTestAccess::Stop(rig);
        },
        [](EventScene& self, ControlRigComponent&) noexcept {
            CHECK(self.world->DestroyComponent(self.component));
        },
        [](EventScene& self, ControlRigComponent&) noexcept {
            CHECK(self.world->DestroyActor(self.actor));
        },
        [](EventScene& self, ControlRigComponent&) noexcept {
            CHECK(self.world->With<Actor>(
                self.actor, [](Actor& value) noexcept { CHECK(value.SetEnabled(false)); }));
        }};
    const StringView notes[] = {"b", "bCc", "bCcs", "bCcsFf"};
    for (uint32 index = 0; index < EventScene::Count; ++index) {
        for (const EventScene::Body stop : stops) {
            EventScene scene;
            REQUIRE(scene.Start());
            scene.RunAt(static_cast<EventScene::Moment>(index), stop);
            const ObjectHandle outside = scene.AddActor();
            ControlRigLink link = scene.Output("", RigElementKind::Bone, "arm");
            link.usesOtherActor = true;
            link.actor = WeakObjectRef<Actor>(outside);
            (void)scene.Link(link);
            scene.Step(2);
            CHECK(scene.Took(notes[index]));
            CHECK(scene.Place(scene.RootOf(outside)).translation.z == 0.0);
        }
    }
}

// 출력을 옮기며 난 알림에서 멈추면 뒤의 출력은 쓰지 않는다.
TEST(ControlRigComponentEvents_StoppingWhileWriting) {
    ArmScene scene;
    scene.On(RigEvent::Forward, MoveUp);
    REQUIRE(scene.Start());
    const ObjectHandle second = scene.AddPart(scene.actor, "Second");
    (void)scene.Link(scene.Output("Second", RigElementKind::Bone, "arm"));
    int moved = 0;
    scene.WithScene(scene.part, [&](SceneComponent& value) noexcept {
        CHECK(value.transformUpdated.TryAddLambda([&](auto&&...) noexcept {
            ++moved;
            scene.With([&](ControlRigComponent& rig) noexcept {
                CHECK(ErrorOf(rig.SetLinks({})) == ErrorCode::Busy);
                CHECK(rig.Execute(scene.Text("Lift"), 0.0).Error() == ErrorCode::Busy);
                detail::ControlRigComponentTestAccess::Stop(rig);
            });
        }));
    });
    scene.Step();
    CHECK((moved == 1 && scene.Height() == 10.0));
    CHECK(scene.Place(second).translation.z == 0.0);
}

// --- 순서 ---

// 입력을 옮기는 것이 먼저 Tick한다: 도는 이동 컴포넌트에 붙은 손을 따라간다.
TEST(ControlRigComponentOrder_ReadsAfterTheMovement) {
    for (const bool movementFirst : {false, true}) {
        ComponentScene scene;
        scene.Control("hook", NoElement, RigControlType::Transform);
        REQUIRE(scene.Start());
        ObjectHandle hand;
        ObjectHandle turned;
        const auto build = [&]() noexcept {
            turned = scene.AddActor();
            hand = scene.AddPart(turned, "Hand");
            scene.WithScene(hand, [](SceneComponent& value) noexcept {
                CHECK(value.SetRelativeLocation(Vec3d(100.0, 0.0, 0.0)));
            });
            const auto movement = scene.world->AddComponent<RotatingMovementComponent>(turned);
            REQUIRE(movement);
        };
        if (movementFirst) {
            // 이 Actor의 rig가 뒤에 등록된다.
            build();
            scene.actor = scene.AddActor();
            scene.component = scene.AddRig(scene.actor);
        } else {
            build();
        }

        ControlRigLink link = scene.Input("Hand", RigElementKind::Control, "hook");
        link.usesOtherActor = true;
        link.actor = WeakObjectRef<Actor>(turned);
        (void)scene.Link(link);
        scene.Step();
        Vec3d last = scene.Place(hand).translation;
        for (int frame = 0; frame < 4; ++frame) {
            scene.Step();
            const Transform3d place = scene.Place(hand);
            CHECK((place.translation - last).Length() > 1.0);
            CHECK(NearTransform(scene.Element(RigElementKind::Control, "hook"), place));
            last = place.translation;
        }
    }
}

// rig 하나의 출력이 다른 rig의 입력이면, 등록한 차례와 관계없이 같은 프레임에 이어진다.
TEST(ControlRigComponentOrder_ChainsTwoRigs) {
    for (const bool readerFirst : {false, true}) {
        ComponentScene scene;
        scene.Control("hook", NoElement, RigControlType::Transform, At(0.0, 0.0, 7.0));
        REQUIRE(scene.Start());
        const ObjectHandle other = scene.AddRig(scene.actor, "Other");
        const ObjectHandle writer = readerFirst ? other : scene.component;
        const ObjectHandle reader = readerFirst ? scene.component : other;
        const ObjectHandle part = scene.AddPart(scene.actor, "Part");
        const ObjectHandle end = scene.AddPart(scene.actor, "End");
        scene.WithRig(writer, [&](ControlRigComponent& rig) noexcept {
            CHECK(rig.AddLink(scene.Output("Part", RigElementKind::Control, "hook")));
        });
        scene.WithRig(reader, [&](ControlRigComponent& rig) noexcept {
            CHECK(rig.AddLink(scene.Input("Part", RigElementKind::Control, "hook")));
            CHECK(rig.AddLink(scene.Output("End", RigElementKind::Control, "hook")));
        });
        // 첫 프레임부터 앞의 rig가 쓴 것을 읽는다.
        scene.Step();
        CHECK(scene.Place(end).translation == Vec3d(0.0, 0.0, 7.0));
        for (int frame = 1; frame <= 3; ++frame) {
            const Vec3d target(0.0, 0.0, 10.0 * frame);
            scene.WithRig(writer, [&](ControlRigComponent& rig) noexcept {
                CHECK(rig.SetElementTransform({RigElementKind::Control, scene.Text("hook")},
                                              Placed(At(target.x, target.y, target.z)),
                                              ControlRigSpace::World));
            });
            scene.Step();
            CHECK(scene.Place(part).translation == target);
            CHECK(scene.Place(end).translation == target);
        }
    }
}

// --- 함수 ---

TEST(ControlRigComponent_ElementTransformInEverySpace) {
    ComponentScene scene;
    const uint32 root = scene.Bone("root", NoElement, At(0.0, 0.0, 10.0));
    (void)scene.Control("hook", root, RigControlType::Transform, At(0.0, 5.0, 0.0));
    REQUIRE(scene.Start());
    scene.Put(scene.RootOf(scene.actor), Turned(0.0, 90.0, 0.0, 10.0));
    scene.Put(scene.component, At(100.0, 0.0, 0.0));
    const RigElementKey hook{RigElementKind::Control, scene.Text("hook")};
    scene.With([&](ControlRigComponent& rig) noexcept {
        CHECK(rig.ElementTransform(hook, ControlRigSpace::World).Error() == ErrorCode::NotReady);
    });
    scene.Step();
    struct Case {
        ControlRigSpace space;
        Transform3d place;
    };

    // World의 (100, 5, 10)은 90도 돌고 (10, 0, 0)에 있는 루트에서 (5, -90, 10)이다.
    Transform3d fromRoot = Turned(0.0, -90.0, 0.0);
    fromRoot.translation = Vec3d(5.0, -90.0, 10.0);
    const Case cases[] = {{ControlRigSpace::World, At(100.0, 5.0, 10.0)},
                          {ControlRigSpace::Actor, fromRoot},
                          {ControlRigSpace::Component, At(0.0, 5.0, 10.0)},
                          {ControlRigSpace::Parent, At(0.0, 0.0, 0.0)}};
    scene.With([&](ControlRigComponent& rig) noexcept {
        for (const Case& each : cases) {
            const auto read = rig.ElementTransform(hook, each.space);
            REQUIRE(read);
            CHECK(NearTransform(read.Value().ToTransform3d(), each.place));
        }

        for (const Case& each : cases) {
            const Transform3d target = Turned(0.0, 30.0, 0.0, 3.0);
            CHECK(rig.SetElementTransform(hook, Placed(target), each.space));
            const auto read = rig.ElementTransform(hook, each.space);
            REQUIRE(read);
            CHECK(NearTransform(read.Value().ToTransform3d(), target));
        }

        CHECK(
            rig.ElementTransform({RigElementKind::Bone, scene.Text("none")}, ControlRigSpace::World)
                .Error() == ErrorCode::NotFound);
        Transform broken;
        broken.rotation = Quatd(0.0, 0.0, 0.0, 0.0);
        for (const Case& each : cases) {
            CHECK(ErrorOf(rig.SetElementTransform(hook, broken, each.space)) ==
                  ErrorCode::InvalidArgument);
        }

        // 가중은 지금 자리와 섞는다.
        CHECK(rig.SetElementTransform(hook, Placed(At(0.0, 0.0, 0.0)), ControlRigSpace::Parent));
        CHECK(rig.SetElementTransform(hook, Placed(At(8.0, 0.0, 0.0)), ControlRigSpace::Parent,
                                      {.weight = 0.25f}));
        const auto blended = rig.ElementTransform(hook, ControlRigSpace::Parent);
        CHECK((blended && NearTransform(blended.Value().ToTransform3d(), At(2.0, 0.0, 0.0))));
    });
}

TEST(ControlRigComponent_ValuesReportTheirErrors) {
    ComponentScene scene;
    (void)scene.Control("dial", NoElement, RigControlType::Float);
    (void)scene.tables.Variable(scene.Text("open"), scene.tables.Number(1.0), true);
    (void)scene.tables.Variable(scene.Text("hidden"), scene.tables.Number(1.0), false);
    REQUIRE(scene.Start());
    scene.Step();
    const double number = 4.0;
    const bool flag = true;
    const double infinite = platform::PlatformMath::Infinity<double>();
    scene.With([&](ControlRigComponent& rig) noexcept {
        const auto set = [&](StringView name, RigValueType type, const void* value) noexcept {
            return ErrorOf(rig.SetVariable(scene.Text(name), RigValueView(type, value)));
        };
        CHECK(set("open", RigValueType::Float, &number) == ErrorCode::None);
        CHECK(set("none", RigValueType::Float, &number) == ErrorCode::NotFound);
        CHECK(set("hidden", RigValueType::Float, &number) == ErrorCode::Unsupported);
        CHECK(set("open", RigValueType::Bool, &flag) == ErrorCode::TypeMismatch);
        CHECK(set("open", RigValueType::Float, &infinite) == ErrorCode::InvalidArgument);
        const auto dial = [&](StringView name, RigControlType type, double value) noexcept {
            return ErrorOf(
                rig.SetControlValue(scene.Text(name), type, RigControlValue::FromFloat(value)));
        };
        CHECK(dial("dial", RigControlType::Float, 2.0) == ErrorCode::None);
        CHECK(dial("none", RigControlType::Float, 2.0) == ErrorCode::NotFound);
        CHECK(dial("dial", RigControlType::Bool, 1.0) == ErrorCode::TypeMismatch);
        CHECK(dial("dial", RigControlType::Float, infinite) == ErrorCode::InvalidArgument);
        const auto none = rig.Execute(scene.Text("Nothing"), 0.1);
        CHECK(none.Error() == ErrorCode::NotFound);
        CHECK(rig.Execute(scene.Text("Nothing"), infinite).Error() == ErrorCode::InvalidArgument);
    });
    scene.With([&](ControlRigComponent& rig) noexcept {
        detail::ControlRigComponentTestAccess::Stop(rig);
        CHECK(ErrorOf(rig.SetVariable(scene.Text("open"),
                                      RigValueView(RigValueType::Float, &number))) ==
              ErrorCode::NotReady);
        CHECK(rig.Execute(scene.Text("Nothing"), 0.1).Error() == ErrorCode::NotReady);
        rig.RequestConstruction();
        rig.ResetSimulation();
    });
}

// 만들기를 기다리는 동안 준 컨트롤의 자리는 먼저 준 값을 이긴다.
TEST(ControlRigComponent_ControlPlaceSurvivesConstruction) {
    ComponentScene scene;
    (void)scene.Control("hook", NoElement, RigControlType::Position);
    REQUIRE(scene.Start());
    scene.Step();
    const RigElementKey hook{RigElementKind::Control, scene.Text("hook")};
    scene.With([&](ControlRigComponent& rig) noexcept {
        rig.RequestConstruction();
        CHECK(rig.SetControlValue(hook.name, RigControlType::Position,
                                  RigControlValue::FromVec3(Vec3d(1.0, 0.0, 0.0))));
        CHECK(rig.SetElementTransform(hook, Placed(At(0.0, 0.0, 7.0)), ControlRigSpace::Component));
    });
    scene.Step();
    CHECK(NearTransform(scene.Element(RigElementKind::Control, "hook"), At(0.0, 0.0, 7.0)));
}

// 두 번째 프레임부터 할당하지 않는다.
TEST(ControlRigComponent_DoesNotAllocateAfterTheFirstFrame) {
    ArmScene scene;
    scene.Control("hook", NoElement, RigControlType::Transform);
    scene.On(RigEvent::Forward, MoveUp);
    REQUIRE(scene.Start());
    (void)scene.AddPart(scene.actor, "Hand");
    (void)scene.Link(scene.Input("Hand", RigElementKind::Control, "hook"));
    (void)scene.Link(scene.Output("Missing", RigElementKind::Bone, "arm"));
    scene.Step(3);
    scene.With([](ControlRigComponent& rig) noexcept { rig.updatesOnTick = false; });
    scene.With([&](ControlRigComponent& rig) noexcept {
        const auto before = scene.objects.Attempts();
        for (int frame = 0; frame < 4; ++frame) {
            CHECK(rig.Update(0.1));
        }

        CHECK(scene.objects.Attempts() == before);
    });
}

} // namespace control_rig_component_run_tests_file
} // namespace rocks::test
