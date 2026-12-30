#include "RigModuleScene.h"
#include "RigNodeCase.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigConnectionProperties.generated.h>
#include <ControlRig/RigElementFilter.h>
#include <ControlRig/RigModuleLevelProperties.generated.h>

// 커넥터와 모듈을 읽는 노드와 모듈의 메타데이터를 시험한다(Docs/Design/ControlRig 18.9절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_module_read_node_tests_file {

namespace {

using Type = RigValueType;

constexpr uint32 NoModule = RigHierarchy::NoModule;
constexpr auto Connector = RigElementKind::Connector;
constexpr RigModuleLevel Levels[] = {RigModuleLevel::This, RigModuleLevel::Parent,
                                     RigModuleLevel::Root};

constexpr StringView ModuleNodes[] = {
    "Rig.GetConnection",          "Rig.GetConnections",         "Rig.GetModuleName",
    "Rig.GetItemModule",          "Rig.GetModuleItems",         "Rig.IsInThisModule",
    "Rig.GetModuleMetadata",      "Rig.GetModuleMetadataArray", "Rig.SetModuleMetadata",
    "Rig.SetModuleMetadataArray",
};

RigNodeSettings SkipSocket() noexcept {
    return RigNodeSettings::With<RigConnectionProperties>(
        [](auto& writer) noexcept { CHECK(writer.WriteBool("skipsSocket", true)); });
}

RigNodeSettings LevelOf(RigModuleLevel level) noexcept {
    return RigNodeSettings::With<RigModuleLevelProperties>(
        [level](auto& writer) noexcept { CHECK(writer.WriteEnum("module", level)); });
}

// spine 아래의 left 아래에 모듈 하나가 더 있다.
struct DeepScene : RigModuleScene {
    explicit DeepScene(StringView key, const RigNodeSettings& settings = {}) noexcept
        : RigModuleScene(key, Type::Float, settings) {
    }

    // module에서 level이 고르는 모듈이다. 없으면 found가 거짓이다.
    uint32 TargetOf(uint32 module, RigModuleLevel level, bool& found) const noexcept {
        found = true;
        if (level == RigModuleLevel::This || module == NoModule) {
            found = level != RigModuleLevel::Parent;
            return module;
        }

        if (level == RigModuleLevel::Root) {
            return spine;
        }

        found = module != spine;
        return module == nail ? left : found ? spine : uint32(NoModule);
    }

    uint32 nail = Module("nail", left);
};

} // namespace

} // namespace rig_module_read_node_tests_file

namespace rocks::rig_test {

Span<const StringView> ModuleNodeTests() noexcept {
    return rig_module_read_node_tests_file::ModuleNodes;
}

} // namespace rocks::rig_test

namespace rig_module_read_node_tests_file {

TEST(RigModuleReadNodes_ConnectionsGiveWholeItems) {
    RigModuleScene one("Rig.GetConnection");
    one.Write(0, "grip", Connector);
    CHECK(one.RunIn(one.left).failureCount == 0 && one.GivesOne(0, one.rightHand) &&
          one.Output(0).Get<RigElementRef>().lastFound == one.rightHand &&
          one.Output(1).Get<bool>());
    // 이은 것이 없는 것은 잘못이 아니다.
    const auto isEmpty = [&one]() noexcept {
        return one.RunIn(one.left).failureCount == 0 &&
               one.Output(0).Get<RigElementRef>().key.name.IsNone() && !one.Output(1).Get<bool>();
    };
    one.Write(0, "none", Connector);
    CHECK(isEmpty());
    one.Input(0).Get<RigElementRef>() = RigElementRef{{Connector, Name()}};
    CHECK(isEmpty());
    one.Write(0, "both", Connector);
    CHECK(
        IsFailure(one.RunIn(one.left), RigNodeError::InvalidValue, {Connector, one.Text("both")}) &&
        !one.Output(1).Get<bool>());
    one.Write(0, "hand");
    CHECK(IsFailure(one.RunIn(one.left), RigNodeError::WrongElementKind,
                    {RigElementKind::Bone, one.Text("hand")}));
    // 이은 요소가 없어졌다.
    one.Write(0, "grip", Connector);
    one.builder.Remove(one.rightHand);
    CHECK(isEmpty());
    one.input.connections = nullptr;
    CHECK(isEmpty());

    RigModuleScene many("Rig.GetConnections");
    many.Write(0, "both", Connector);
    CHECK(many.RunIn(many.left).failureCount == 0 && many.Gives(0, many.leftHand, many.rightHand));
    many.Write(0, "grip", Connector);
    CHECK(many.RunIn(many.left).failureCount == 0 && many.Gives(0, many.rightHand));
    many.Write(0, "none", Connector);
    CHECK(many.RunIn(many.left).failureCount == 0 && many.GivesNothing(0));
    many.Write(0, "hand");
    CHECK(many.RunIn(many.left).firstFailure.error == RigNodeError::WrongElementKind);
    // 있는 것만 준다.
    many.Write(0, "both", Connector);
    const RigElementKey kept = many.hierarchy.Key(many.rightHand);
    many.builder.Remove(many.leftHand);
    CHECK(many.RunIn(many.left).failureCount == 0 && many.Gives(0, many.hierarchy.Find(kept)));
    many.input.connections = nullptr;
    CHECK(many.RunIn(many.left).failureCount == 0 && many.GivesNothing(0));
}

TEST(RigModuleReadNodes_SkipSocketGivesTheParent) {
    for (const bool isSkipped : {false, true}) {
        for (const StringView key : {"Rig.GetConnection", "Rig.GetConnections"}) {
            RigModuleScene scene(key, Type::Float, isSkipped ? SkipSocket() : RigNodeSettings());
            const uint32 socket = AddOwned(scene, scene.right, RigElementKind::Socket, "palm",
                                           scene.rightHand, At(0.0, 0.0, 1.0));
            const uint32 loose = AddOwned(scene, scene.right, RigElementKind::Socket, "loose",
                                          NoElement, At(0.0, 0.0, 1.0));
            const RigElementKey keys[] = {scene.hierarchy.Key(socket), scene.hierarchy.Key(loose)};
            CHECK(scene.connections.Add(scene.Text("palm"), Span<const RigElementKey>(keys, 1)));
            CHECK(
                scene.connections.Add(scene.Text("loose"), Span<const RigElementKey>(keys + 1, 1)));
            const auto gives = [&](StringView connector, uint32 expected) noexcept {
                scene.Write(0, connector, Connector);
                CHECK(scene.RunIn(scene.left).failureCount == 0);
                return key == "Rig.GetConnection" ? scene.GivesOne(0, expected)
                                                  : scene.Gives(0, expected);
            };
            CHECK(gives("palm", isSkipped ? scene.rightHand : socket));
            // 부모가 없는 소켓과 소켓이 아닌 것은 그대로다.
            CHECK(gives("loose", loose));
            CHECK(gives("grip", scene.rightHand));
        }
    }
}

// 만드는 동안 읽을 수 없는 커넥터는 이은 것이 없는 것과 다르다.
TEST(RigModuleReadNodes_LateConnectorsAreReported) {
    for (const StringView key : {"Rig.GetConnection", "Rig.GetConnections"}) {
        RigModuleScene scene(key);
        const RigElementKey target = scene.hierarchy.Key(scene.rightHand);
        CHECK(
            scene.connections.Add(scene.Text("late"), Span<const RigElementKey>(&target, 1), true));
        scene.connections.SetConstructed(false);
        scene.Write(0, "late", Connector);
        CHECK(IsFailure(scene.RunIn(scene.left), RigNodeError::NotAllowed,
                        {Connector, scene.Text("late")}));
        scene.connections.SetConstructed(true);
        CHECK(scene.RunIn(scene.left).failureCount == 0);
    }
}

TEST(RigModuleReadNodes_NamesOfModules) {
    for (const RigModuleLevel level : Levels) {
        DeepScene scene("Rig.GetModuleName", LevelOf(level));
        for (const uint32 module : {scene.spine, scene.left, scene.right, scene.nail, NoModule}) {
            bool isFound = false;
            const uint32 expected = scene.TargetOf(module, level, isFound);
            CHECK(scene.RunIn(module).failureCount == 0);
            CHECK(
                scene.Output(0).Get<Name>() ==
                (isFound && expected != NoModule ? scene.hierarchy.ModuleName(expected) : Name()));
            CHECK(scene.Output(1).Get<bool>() == (module != NoModule));
        }
    }

    RigModuleScene item("Rig.GetItemModule");
    RigModuleScene own("Rig.IsInThisModule");
    struct Case {
        StringView name;
        StringView owner;
    };

    for (const Case& each :
         {Case{"hand", "arm_l"}, Case{"arm_r/hand", "arm_r"}, Case{"root", ""}}) {
        item.Write(0, each.name);
        own.Write(0, each.name);
        CHECK(item.RunIn(item.left).failureCount == 0 && own.RunIn(own.left).failureCount == 0);
        CHECK(item.Output(0).Get<Name>() ==
                  (each.owner.IsEmpty() ? Name() : item.Text(each.owner)) &&
              item.Output(1).Get<bool>() == !each.owner.IsEmpty());
        CHECK(own.Output(0).Get<bool>() == (each.owner == "arm_l"));
    }

    // 밖에서 부르면 요소의 모듈은 알지만 자기 모듈은 없다.
    item.Write(0, "arm_r/hand");
    own.Write(0, "arm_r/hand");
    CHECK(item.RunIn(NoModule).failureCount == 0 &&
          item.Output(0).Get<Name>() == item.Text("arm_r"));
    CHECK(own.RunIn(NoModule).failureCount == 0 && !own.Output(0).Get<bool>());
    own.Write(0, "root");
    CHECK(own.RunIn(NoModule).failureCount == 0 && !own.Output(0).Get<bool>());
    for (RigModuleScene* scene : {&item, &own}) {
        scene->Write(0, "nowhere");
        CHECK(scene->RunIn(scene->left).firstFailure.error == RigNodeError::MissingElement);
    }
}

TEST(RigModuleReadNodes_ItemsOfModules) {
    RigModuleScene scene("Rig.GetModuleItems");
    const uint32 ring = AddOwned(scene, scene.left, RigElementKind::Pivot, "ring", scene.leftHand,
                                 At(0.0, 0.0, 0.0));
    CHECK(scene.RunIn(scene.left).failureCount == 0 &&
          scene.Gives(0, scene.leftHand, scene.leftFinger, scene.leftOther, ring));
    CHECK(scene.RunIn(scene.spine).failureCount == 0 && scene.GivesNothing(0));
    scene.Input(1).Get<int32>() = static_cast<int32>(RigElementFilter::Pivot);
    CHECK(scene.RunIn(scene.left).failureCount == 0 && scene.Gives(0, ring));
    scene.Input(1).Get<int32>() = static_cast<int32>(RigElementFilter::All);
    scene.Input(0).Get<Name>() = scene.Text("arm_r");
    CHECK(scene.RunIn(scene.left).failureCount == 0 &&
          scene.Gives(0, scene.rightHand, scene.rightFinger));
    scene.Input(0).Get<Name>() = scene.Text("arm");
    CHECK(scene.RunIn(scene.left).firstFailure.error == RigNodeError::InvalidValue &&
          scene.GivesNothing(0));
    // 모듈이 아닌 rig에서는 묻는 것이 잘못은 아니다.
    CHECK(scene.RunIn(NoModule).failureCount == 0 && scene.GivesNothing(0));
}

TEST(RigModuleReadNodes_ModuleMetadataLevels) {
    for (const RigModuleLevel level : Levels) {
        const RigNodeSettings settings(RigMetadataType::Float, level);
        DeepScene set("Rig.SetModuleMetadata", settings);
        DeepScene setMany("Rig.SetModuleMetadataArray", settings);
        DeepScene get("Rig.GetModuleMetadata", settings);
        DeepScene getMany("Rig.GetModuleMetadataArray", settings);
        for (DeepScene* scene : {&set, &setMany, &get, &getMany}) {
            scene->Input(0).Get<Name>() = scene->Text("length");
        }

        CHECK(setMany.Input(1).Resize(2) && getMany.Input(1).Resize(1));
        double number = 0.0;
        for (const uint32 module : {set.spine, set.left, set.right, set.nail, NoModule}) {
            number += 1.0;
            bool isFound = false;
            const uint32 target = set.TargetOf(module, level, isFound);
            set.Input(1).Get<double>() = number;
            setMany.Input(1).Values<double>()[1] = number;
            get.Input(1).Get<double>() = -number;
            RigValueView value;
            // 아직 없거나, 뿌리의 부모다.
            if (!isFound) {
                CHECK(IsFailure(set.RunIn(module), RigNodeError::NotAllowed, RigElementKey()));
                CHECK(IsFailure(setMany.RunIn(module), RigNodeError::NotAllowed, RigElementKey()));
                CHECK(get.RunIn(module).failureCount == 0 && !get.Output(1).Get<bool>() &&
                      get.Output(0).Get<double>() == -number);
                CHECK(getMany.RunIn(module).failureCount == 0 && !getMany.Output(1).Get<bool>() &&
                      getMany.Output(0).AsArray().Count() == 1);
                continue;
            }

            CHECK(set.RunIn(module).failureCount == 0);
            CHECK(set.hierarchy.FindModuleMetadata(target, set.Text("length"), value) &&
                  value.Get<double>() == number);
            CHECK(setMany.RunIn(module).failureCount == 0);
            CHECK(setMany.hierarchy.FindModuleMetadata(target, setMany.Text("length"), value) &&
                  value.IsArray() && value.Values<double>().Size() == 2 &&
                  value.Values<double>()[1] == number);

            auto slot =
                get.hierarchy.EnsureModuleMetadata(target, get.Text("length"), Type::Float, false);
            REQUIRE(slot);
            slot.Value().Get<double>() = number;
            CHECK(get.RunIn(module).failureCount == 0 && get.Output(1).Get<bool>() &&
                  get.Output(0).Get<double>() == number);
            slot = getMany.hierarchy.EnsureModuleMetadata(target, getMany.Text("length"),
                                                          Type::Float, true);
            REQUIRE(slot && slot.Value().Resize(3));
            slot.Value().Values<double>()[2] = number;
            CHECK(getMany.RunIn(module).failureCount == 0 && getMany.Output(1).Get<bool>() &&
                  getMany.Output(0).AsArray().Count() == 3 &&
                  getMany.Output(0).Values<double>()[2] == number);
        }

        // 요소의 것과는 섞이지 않는다.
        for (uint32 element = 0; element < set.hierarchy.ElementCount(); ++element) {
            CHECK(set.hierarchy.MetadataCount(element) == 0);
        }
    }
}

TEST(RigModuleReadNodes_ModuleMetadataTypes) {
    // 저절로 바뀌는 타입은 바꿔 읽고, 아니면 알린다.
    RigModuleScene get("Rig.GetModuleMetadata", Type::Float,
                       RigNodeSettings(RigMetadataType::Float, RigModuleLevel::This));
    const Name length = get.Text("length");
    get.Input(0).Get<Name>() = length;
    get.Input(1).Get<double>() = 2.0;
    auto slot = get.hierarchy.EnsureModuleMetadata(get.left, length, Type::Int, false);
    REQUIRE(slot);
    slot.Value().Get<int32>() = 7;
    CHECK(get.RunIn(get.left).failureCount == 0 && get.Output(0).Get<double>() == 7.0);
    CHECK(get.hierarchy.EnsureModuleMetadata(get.left, length, Type::Vec3, false));
    CHECK(IsFailure(get.RunIn(get.left), RigNodeError::InvalidValue, RigElementKey()) &&
          !get.Output(1).Get<bool>() && get.Output(0).Get<double>() == 2.0);
    CHECK(get.hierarchy.EnsureModuleMetadata(get.left, length, Type::Float, true));
    CHECK(get.RunIn(get.left).firstFailure.error == RigNodeError::InvalidValue);

    // 담은 요소는 다른 모듈이 읽어도 같은 요소다.
    const RigNodeSettings items(RigMetadataType::Element, RigModuleLevel::Parent);
    RigModuleScene one("Rig.SetModuleMetadata", Type::Float, items);
    one.Input(0).Get<Name>() = one.Text("target");
    one.Write(1, "hand");
    CHECK(one.RunIn(one.left).failureCount == 0);
    RigValueView value;
    CHECK(one.hierarchy.FindModuleMetadata(one.spine, one.Text("target"), value) &&
          value.Get<RigElementRef>().key == one.hierarchy.Key(one.leftHand));
    one.Input(0).Get<Name>() = Name();
    CHECK(one.RunIn(one.left).firstFailure.error == RigNodeError::InvalidValue);

    RigModuleScene many("Rig.SetModuleMetadataArray", Type::Float, items);
    many.Input(0).Get<Name>() = many.Text("targets");
    many.WriteAll(1, many.Written("hand"), many.Written("grip", Connector));
    CHECK(many.RunIn(many.left).failureCount == 0);
    REQUIRE(many.hierarchy.FindModuleMetadata(many.spine, many.Text("targets"), value) &&
            value.AsArray().Count() == 2);
    CHECK(value.Values<RigElementRef>()[0].key == many.hierarchy.Key(many.leftHand) &&
          value.Values<RigElementRef>()[1].key == many.hierarchy.Key(many.rightHand));
    CHECK(many.Input(1).Resize(0));
    CHECK(many.RunIn(many.left).failureCount == 0 &&
          many.hierarchy.FindModuleMetadata(many.spine, many.Text("targets"), value) &&
          value.AsArray().Count() == 0);
}

// 두 팔이 만든 소켓은 이름이 섞이지 않고, 색은 어느 모듈에서나 읽는다.
TEST(RigModuleReadNodes_SocketsBelongToTheModule) {
    RigModuleScene scene("Rig.AddSocket", Type::Float, {}, RigEvent::Construction);
    scene.Write(0, "hand");
    scene.Input(1).Get<Name>() = scene.Text("palm");
    scene.Input(5).Get<Name>() = scene.Text("hold");
    for (const uint32 module : {scene.left, scene.right}) {
        CHECK(scene.RunIn(module).failureCount == 0);
        const uint32 added = scene.hierarchy.Find(scene.Output(0).Get<RigElementRef>().key);
        REQUIRE(added != NoElement);
        CHECK(scene.hierarchy.Kind(added) == RigElementKind::Socket &&
              scene.hierarchy.ModuleOf(added) == module &&
              scene.hierarchy.ShortName(added) == scene.Text("palm") &&
              scene.hierarchy.FirstParent(added) ==
                  (module == scene.left ? scene.leftHand : scene.rightHand));
        CHECK(scene.hierarchy.HasMetadata(added, scene.Text("Color")) &&
              scene.hierarchy.HasMetadata(added, scene.Text("Description")) &&
              scene.hierarchy.MetadataCount(added) == 2);
    }
}

} // namespace rig_module_read_node_tests_file
