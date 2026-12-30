#include "RigModuleScene.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>

// 모듈이 있는 계층의 이름 찾기와, 모듈마다 단 메타데이터를 시험한다(Docs/Design/ControlRig 18.3,
// 18.9절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_module_hierarchy_tests_file {

namespace {

constexpr uint32 NoModule = RigHierarchy::NoModule;
constexpr uint32 ModuleCount = 4;
constexpr RigElementKind Kinds[] = {RigElementKind::Bone, RigElementKind::Pivot,
                                    RigElementKind::Socket};
constexpr StringView Shorts[] = {"hand", "elbow", "twist", "m1"};
// 메시의 본에는 모듈의 전체 이름과 같은 모양의 이름도 있을 수 있다.
constexpr StringView Texts[] = {"hand",     "elbow",   "twist",    "m1",
                                "m0/hand",  "m1/hand", "m1/elbow", "m2/twist",
                                "m3/elbow", "m3/hand", "m2/other", "nowhere"};

// 표를 쓰지 않고 모두 훑어 찾는다.
uint32 FindSlowly(const RigHierarchy& hierarchy, uint32 module, const RigElementKey& key) noexcept {
    for (uint32 element = 0; module != NoModule && element < hierarchy.ElementCount(); ++element) {
        if (hierarchy.ModuleOf(element) == module && hierarchy.Kind(element) == key.kind &&
            hierarchy.ShortName(element) == key.name) {
            return element;
        }
    }

    for (uint32 element = 0; element < hierarchy.ElementCount(); ++element) {
        if (hierarchy.Key(element) == key) {
            return element;
        }
    }

    return NoElement;
}

struct RandomModules : RigScene {
    RandomModules() noexcept {
        for (uint32 module = 0; module < ModuleCount; ++module) {
            const auto added =
                builder.AddModule(Numbered("m", module), module == 0 ? NoModule : (module - 1) / 2);
            CHECK(added && added.Value() == module);
        }

        for (uint32& last : remembered) {
            last = NoElement;
        }
    }

    // 요소 하나를 더하거나 빼거나 이름을 바꾼다. 겹치는 이름이면 아무 일도 없다.
    void Change(RandomStream& random) noexcept {
        const uint32 count = hierarchy.ElementCount();
        const RigElementKind kind = Kinds[random.NextUInt32Below(3)];
        const uint32 choice = random.NextUInt32Below(10);
        const uint32 chosen = count == 0 ? 0 : random.NextUInt32Below(count);
        if (choice < 4) {
            const uint32 module = random.NextUInt32Below(ModuleCount);
            const StringView shortName = Shorts[random.NextUInt32Below(4)];
            StringBuilder<32> text(allocator);
            CHECK(text.TryAppendFormat("m{}/{}", module, shortName));
            if (const auto added = Add(kind, Text(text.View())); added) {
                CHECK(builder.SetModule(added.Value(), module, Text(shortName)));
            }
        } else if (choice < 7) {
            (void)Add(kind, Text(Texts[random.NextUInt32Below(11)]));
        } else if (count != 0 && choice < 9) {
            builder.Remove(chosen);
        } else if (count != 0) {
            const auto renamed = builder.Rename(chosen, Text(Texts[random.NextUInt32Below(11)]));
            // 모듈의 요소는 이름을 바꾸지 못한다.
            CHECK(!renamed || hierarchy.ModuleOf(chosen) == NoModule);
        }
    }

    Result<uint32> Add(RigElementKind kind, Name name) noexcept {
        const Transform3d place = Transform3d::Identity();
        return kind == RigElementKind::Bone    ? builder.AddBone(name, NoElement, place)
               : kind == RigElementKind::Pivot ? builder.AddPivot(name, NoElement, place)
                                               : builder.AddSocket(name, NoElement, place);
    }

    // 모듈과 키마다 기억한 번호로 찾은 것이 모두 훑은 것과 같은지다. 기억은 앞의 계층의 것이다.
    void CheckAll(const RigHierarchy& tested) noexcept {
        uint32 slot = 0;
        for (uint32 module = 0; module <= ModuleCount; ++module) {
            const uint32 from = module == ModuleCount ? NoModule : module;
            for (const RigElementKind kind : Kinds) {
                for (const StringView text : Texts) {
                    const RigElementKey key{kind, Text(text)};
                    const uint32 expected = FindSlowly(tested, from, key);
                    uint32& last = remembered[slot++];
                    CHECK(!tested.IsKnownAs(last, from, key) || last == expected);
                    last = tested.FindFrom(from, key);
                    CHECK(last == expected);
                    // 방금 찾은 번호를 못 알아보는 것은 가려진 이름일 때뿐이다.
                    CHECK(last == NoElement || tested.IsKnownAs(last, from, key) ||
                          from != NoModule);
                }
            }
        }
    }

    uint32 remembered[(ModuleCount + 1) * 3 * 12];
};

} // namespace

TEST(RigModules_RememberedElementsAreRight) {
    RandomStream random(1804);
    RandomModules scene;
    RigHierarchy copy(scene.allocator);
    for (uint32 round = 0; round < 1500; ++round) {
        scene.Change(random);
        scene.CheckAll(scene.hierarchy);
        if (round % 50 == 0) {
            // 사본도 같다. 앞의 사본이 차지하던 자리를 다시 쓴다.
            CHECK(copy.CopyFrom(scene.hierarchy));
            CHECK(copy.ModuleCount() == ModuleCount);
            scene.CheckAll(copy);
        }
    }
}

TEST(RigModules_ModulesHaveParents) {
    RigScene scene;
    const auto spine = scene.builder.AddModule(scene.Text("spine"), NoModule);
    REQUIRE(spine);
    const auto arm = scene.builder.AddModule(scene.Text("arm"), spine.Value());
    REQUIRE(arm);
    CHECK(scene.hierarchy.ParentModule(spine.Value()) == NoModule &&
          scene.hierarchy.ParentModule(arm.Value()) == spine.Value());
    CHECK(scene.hierarchy.FindModule(scene.Text("arm")) == arm.Value() &&
          scene.hierarchy.FindModule(scene.Text("leg")) == NoModule);
    CHECK(scene.builder.AddModule(scene.Text("arm"), NoModule).Error() == ErrorCode::AlreadyExists);
    CHECK(scene.builder.AddModule(Name(), NoModule).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.builder.AddModule(scene.Text("leg"), 7).Error() == ErrorCode::InvalidArgument);
    scene.builder.Clear();
    CHECK(scene.hierarchy.ModuleCount() == 0);
}

TEST(RigModules_FailedOwnerLeavesNoElement) {
    RigScene scene;
    const auto arm = scene.builder.AddModule(scene.Text("arm"), NoModule);
    REQUIRE(arm);
    const uint32 hand =
        AddOwned(scene, arm.Value(), RigElementKind::Bone, "hand", NoElement, At(0.0, 0.0, 0.0));
    // 이미 모듈의 것이다. 요소를 빼지 않으면 두 이름의 요소가 하나가 된다.
    CHECK(scene.hierarchy.ModuleOf(hand) == arm.Value());
    const uint32 other = scene.Bone("arm/other", NoElement, At(0.0, 0.0, 0.0));
    CHECK(scene.builder.SetModule(other, arm.Value(), scene.Text("hand")).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(scene.hierarchy.ElementCount() == 1 &&
          scene.hierarchy.Find({RigElementKind::Bone, scene.Text("arm/other")}) == NoElement);
    CHECK(scene.hierarchy.FindFrom(arm.Value(), {RigElementKind::Bone, scene.Text("hand")}) ==
          hand);
}

TEST(RigModules_MetadataAndTagsAreSeparate) {
    RigScene scene;
    const auto left = scene.builder.AddModule(scene.Text("left"), NoModule);
    const auto right = scene.builder.AddModule(scene.Text("right"), NoModule);
    REQUIRE(left && right);
    const uint32 root = scene.Bone("root", NoElement, At(0.0, 0.0, 0.0));
    const Name length = scene.Text("length");
    const Name tag = scene.Text("limb");
    RigHierarchy& rig = scene.hierarchy;
    const uint32 owners[] = {NoModule, left.Value(), right.Value()};
    for (uint32 index = 0; index < 3; ++index) {
        auto slot = rig.EnsureMetadata(root, length, RigValueType::Float, false, owners[index]);
        REQUIRE(slot);
        slot.Value().Get<double>() = index + 1.0;
        CHECK(rig.AddTag(root, tag, owners[index]));
        CHECK(rig.AddTag(root, scene.Numbered("only", index), owners[index]));
    }

    CHECK(rig.MetadataCount(root) == 3);
    RigHierarchy copy(scene.allocator);
    CHECK(copy.CopyFrom(rig));
    for (const RigHierarchy* const each : {&rig, &copy}) {
        for (uint32 index = 0; index < 3; ++index) {
            RigValueView value;
            CHECK(each->FindMetadata(root, length, value, owners[index]) &&
                  value.Get<double>() == index + 1.0);
            Name tags[2];
            CHECK(each->TagCount(root, owners[index]) == 2);
            each->CopyTags(root, tags, owners[index]);
            CHECK(tags[0] == tag && tags[1] == scene.Numbered("only", index));
        }
    }

    // 하나를 지워도 나머지는 남는다.
    CHECK(rig.RemoveMetadata(root, length, left.Value()) &&
          !rig.RemoveMetadata(root, length, left.Value()));
    CHECK(rig.RemoveTag(root, tag, left.Value()) && !rig.HasTag(root, tag, left.Value()));
    CHECK(rig.HasMetadata(root, length) && rig.HasMetadata(root, length, right.Value()));
    CHECK(rig.HasTag(root, tag) && rig.HasTag(root, tag, right.Value()));
    CHECK(!rig.ClearMetadata(root, left.Value()) && rig.ClearMetadata(root, right.Value()));
    CHECK(rig.MetadataCount(root) == 1 && rig.HasMetadata(root, length));

    // 요소를 빼면 누가 달았든 없어지고, 그 자리를 다음 요소가 다시 쓴다.
    scene.builder.Remove(root);
    const uint32 next = scene.Bone("next", NoElement, At(0.0, 0.0, 0.0));
    CHECK(rig.MetadataCount(next) == 0);
    for (const uint32 owner : owners) {
        CHECK(rig.TagCount(next, owner) == 0 && !rig.HasMetadata(next, length, owner));
    }
}

} // namespace rig_module_hierarchy_tests_file
