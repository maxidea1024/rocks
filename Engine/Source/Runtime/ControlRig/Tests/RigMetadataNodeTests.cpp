#include "RigNodeCase.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigElementFilter.h>

// 메타데이터와 태그의 노드를 시험한다(Docs/Design/ControlRig 9.8절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_metadata_node_tests_file {

namespace {

using Type = RigValueType;

constexpr StringView MetadataNodes[] = {
    "Rig.GetMetadata",       "Rig.SetMetadata",
    "Rig.GetMetadataArray",  "Rig.SetMetadataArray",
    "Rig.HasMetadata",       "Rig.RemoveMetadata",
    "Rig.RemoveAllMetadata", "Rig.GetItemsWithMetadata",
    "Rig.AddTags",           "Rig.RemoveTags",
    "Rig.HasTags",           "Rig.GetTags",
    "Rig.GetItemsWithTags",  "Rig.FilterItemsByTags",
};

struct MetadataScene : RigNodeProbe {
    explicit MetadataScene(StringView key, const RigNodeSettings& settings = {}) noexcept
        : RigNodeProbe(key, Type::Float, settings) {
        CHECK(builder.AddCurve(Text("smile")));
        curve = hierarchy.Find({RigElementKind::Curve, Text("smile")});
    }

    void Tag(uint32 element, StringView tag) noexcept {
        CHECK(hierarchy.AddTag(element, Text(tag)));
    }

    uint32 root = Bone("root", NoElement, At(0.0, 0.0, 0.0));
    uint32 hand = Bone("hand", root, At(1.0, 0.0, 0.0));
    uint32 grip = Control("grip", hand, RigControlType::Transform);
    uint32 curve = NoElement;
};

// type의 값에 서로 다른 수를 채운다. seed가 다르면 값도 다르다.
void Fill(RigNodeProbe& probe, Type type, uint32 seed, void* data) noexcept {
    double numbers[10];
    for (uint32 index = 0; index < 10; ++index) {
        numbers[index] = 0.5 * index + seed;
    }

    if (type == Type::Name || type == Type::Element) {
        numbers[0] = 1.0 + seed % 2;
        numbers[1] = 1.0 + seed % 2;
    }

    (void)probe.WriteValue(type, numbers, data);
}

bool IsSameValue(Type type, const void* left, const void* right) noexcept {
    if (type == Type::Name) {
        return *static_cast<const Name*>(left) == *static_cast<const Name*>(right);
    }

    if (type == Type::Element) {
        return static_cast<const RigElementRef*>(left)->key ==
               static_cast<const RigElementRef*>(right)->key;
    }

    double first[10] = {};
    double second[10] = {};
    const uint32 count = RigNodeProbe::ReadValue(type, left, first);
    (void)RigNodeProbe::ReadValue(type, right, second);
    for (uint32 index = 0; index < count; ++index) {
        if (first[index] != second[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

} // namespace rig_metadata_node_tests_file

namespace rocks::rig_test {

Span<const StringView> MetadataNodeTests() noexcept {
    return rig_metadata_node_tests_file::MetadataNodes;
}

} // namespace rocks::rig_test

namespace rig_metadata_node_tests_file {

TEST(RigMetadataNodes_EveryTypeComesBack) {
    for (uint32 number = 0; number < RigMetadataTypeCount; ++number) {
        const auto chosen = static_cast<RigMetadataType>(number);
        const Type type = RigPinValueTypeOf(chosen);
        MetadataScene set("Rig.SetMetadata", chosen);
        set.Aim(0, set.hand);
        set.Input(1).Get<Name>() = set.Text("length");
        Fill(set, type, 1, set.Input(2).Data());
        CHECK(set.Run().failureCount == 0);
        RigValueView stored;
        CHECK(set.hierarchy.FindMetadata(set.hand, set.Text("length"), stored));
        CHECK(stored.Type() == type && !stored.IsArray() &&
              IsSameValue(type, stored.Data(), set.Input(2).Data()));

        MetadataScene get("Rig.GetMetadata", chosen);
        get.Aim(0, get.hand);
        get.Input(1).Get<Name>() = get.Text("length");
        Fill(get, type, 2, get.Input(2).Data());
        // 없으면 Default이고 알리지 않는다.
        CHECK(get.Run().failureCount == 0 && !get.Output(1).Get<bool>() &&
              IsSameValue(type, get.Output(0).Data(), get.Input(2).Data()));
        auto slot = get.hierarchy.EnsureMetadata(get.hand, get.Text("length"), type, false);
        REQUIRE(slot);
        Fill(get, type, 1, slot.Value().Data());
        CHECK(get.Run().failureCount == 0 && get.Output(1).Get<bool>() &&
              IsSameValue(type, get.Output(0).Data(), slot.Value().Data()));

        MetadataScene setMany("Rig.SetMetadataArray", chosen);
        MetadataScene getMany("Rig.GetMetadataArray", chosen);
        setMany.Aim(0, setMany.hand);
        setMany.Input(1).Get<Name>() = setMany.Text("chain");
        getMany.Aim(0, getMany.hand);
        getMany.Input(1).Get<Name>() = getMany.Text("chain");
        CHECK(setMany.Input(2).Resize(3) && getMany.Input(2).Resize(2));
        for (uint32 item = 0; item < 3; ++item) {
            Fill(setMany, type, item, setMany.Input(2).Item(item));
        }

        CHECK(setMany.Run().failureCount == 0);
        CHECK(setMany.hierarchy.FindMetadata(setMany.hand, setMany.Text("chain"), stored) &&
              stored.IsArray() && stored.AsArray().Count() == 3);
        CHECK(getMany.Run().failureCount == 0 && !getMany.Output(1).Get<bool>() &&
              getMany.Output(0).AsArray().Count() == 2);
        slot = getMany.hierarchy.EnsureMetadata(getMany.hand, getMany.Text("chain"), type, true);
        REQUIRE(slot);
        CHECK(slot.Value().Resize(3));
        for (uint32 item = 0; item < 3; ++item) {
            Fill(getMany, type, item, slot.Value().Item(item));
        }

        CHECK(getMany.Run().failureCount == 0 && getMany.Output(1).Get<bool>() &&
              getMany.Output(0).AsArray().Count() == 3);
        for (uint32 item = 0; item < 3 && getMany.Output(0).AsArray().Count() == 3; ++item) {
            CHECK(IsSameValue(type, stored.AsArray().At(item), setMany.Input(2).Item(item)));
            CHECK(IsSameValue(type, getMany.Output(0).Item(item), slot.Value().Item(item)));
        }
    }
}

// 핀을 이을 때 저절로 바뀌는 타입끼리만 바꿔 읽는다.
TEST(RigMetadataNodes_ReadsConvertLikePins) {
    const auto converts = [](Type from, Type to) noexcept {
        return from == to || (from == Type::Bool && (to == Type::Int || to == Type::Float)) ||
               (from == Type::Int && to == Type::Float) ||
               (from == Type::Enum && to == Type::Int) ||
               (from == Type::Rotator && to == Type::Quaternion) ||
               (from == Type::Quaternion && to == Type::Rotator);
    };
    for (const bool isArray : {false, true}) {
        for (uint32 number = 0; number < RigMetadataTypeCount; ++number) {
            const auto chosen = static_cast<RigMetadataType>(number);
            for (uint32 stored = 0; stored < RigValueTypeCount; ++stored) {
                MetadataScene scene(isArray ? "Rig.GetMetadataArray" : "Rig.GetMetadata", chosen);
                scene.Aim(0, scene.hand);
                scene.Input(1).Get<Name>() = scene.Text("value");
                const Type from = static_cast<Type>(stored);
                auto slot =
                    scene.hierarchy.EnsureMetadata(scene.hand, scene.Text("value"), from, isArray);
                REQUIRE(slot);
                if (isArray) {
                    CHECK(slot.Value().Resize(2));
                }

                const RigExecuteResult result = scene.Run();
                if (converts(from, RigPinValueTypeOf(chosen))) {
                    CHECK(result.failureCount == 0 && scene.Output(1).Get<bool>());
                } else {
                    CHECK(IsFailure(result, RigNodeError::InvalidValue,
                                    scene.hierarchy.Key(scene.hand)) &&
                          !scene.Output(1).Get<bool>());
                }
            }

            // 배열과 값 하나는 서로 읽지 않는다.
            MetadataScene scene(isArray ? "Rig.GetMetadataArray" : "Rig.GetMetadata", chosen);
            scene.Aim(0, scene.hand);
            scene.Input(1).Get<Name>() = scene.Text("value");
            CHECK(scene.hierarchy.EnsureMetadata(scene.hand, scene.Text("value"),
                                                 RigPinValueTypeOf(chosen), !isArray));
            CHECK(IsFailure(scene.Run(), RigNodeError::InvalidValue,
                            scene.hierarchy.Key(scene.hand)));
        }
    }

    MetadataScene scene("Rig.GetMetadataArray", RigMetadataType::Float);
    scene.Aim(0, scene.hand);
    scene.Input(1).Get<Name>() = scene.Text("order");
    auto slot = scene.hierarchy.EnsureMetadata(scene.hand, scene.Text("order"), Type::Int, true);
    REQUIRE(slot);
    CHECK(slot.Value().Resize(3));
    slot.Value().Values<int32>()[2] = -7;
    CHECK(scene.Run().failureCount == 0 && scene.Output(0).Values<double>()[2] == -7.0);

    MetadataScene turn("Rig.GetMetadata", RigMetadataType::Quaternion);
    turn.Aim(0, turn.hand);
    turn.Input(1).Get<Name>() = turn.Text("turn");
    slot = turn.hierarchy.EnsureMetadata(turn.hand, turn.Text("turn"), Type::Rotator, false);
    REQUIRE(slot);
    slot.Value().Get<Rotator<double>>() = Rotator<double>(0.0, 90.0, 0.0);
    CHECK(turn.Run().failureCount == 0 &&
          NearRotation(turn.Output(0).Get<Quatd>(), Turned(0.0, 90.0, 0.0).rotation));
}

TEST(RigMetadataNodes_WritesReplaceTheType) {
    MetadataScene scene("Rig.SetMetadata", RigMetadataType::Vec3);
    scene.Aim(0, scene.hand);
    scene.Input(1).Get<Name>() = scene.Text("value");
    scene.Input(2).Get<Vec3d>() = Vec3d(1.0, 2.0, 3.0);
    CHECK(scene.hierarchy.EnsureMetadata(scene.hand, scene.Text("value"), Type::Name, true));
    CHECK(scene.Run().failureCount == 0);
    RigValueView stored;
    CHECK(scene.hierarchy.FindMetadata(scene.hand, scene.Text("value"), stored) &&
          stored.Type() == Type::Vec3 && !stored.IsArray() &&
          stored.Get<Vec3d>() == Vec3d(1.0, 2.0, 3.0));

    scene.Input(1).Get<Name>() = Name();
    CHECK(IsFailure(scene.Run(), RigNodeError::InvalidValue, scene.hierarchy.Key(scene.hand)));
    scene.Aim(0, NoElement);
    CHECK(scene.Run().firstFailure.error == RigNodeError::MissingElement);
    CHECK(scene.hierarchy.MetadataCount(scene.hand) == 1);

    // 없는 요소를 읽으면 알리고 Default다.
    MetadataScene get("Rig.GetMetadata", RigMetadataType::Float);
    get.Input(2).Get<double>() = 4.0;
    CHECK(get.Run().firstFailure.error == RigNodeError::MissingElement &&
          get.Output(0).Get<double>() == 4.0);
}

TEST(RigMetadataNodes_RemoveAndSearch) {
    MetadataScene remove("Rig.RemoveMetadata");
    for (const StringView name : {"one", "two"}) {
        CHECK(remove.hierarchy.EnsureMetadata(remove.hand, remove.Text(name), Type::Int, false));
    }

    remove.Aim(0, remove.hand);
    remove.Input(1).Get<Name>() = remove.Text("one");
    CHECK(remove.Run().failureCount == 0 && remove.Output(0).Get<bool>());
    CHECK(remove.Run().failureCount == 0 && !remove.Output(0).Get<bool>());
    CHECK(remove.hierarchy.HasMetadata(remove.hand, remove.Text("two")));

    MetadataScene removeAll("Rig.RemoveAllMetadata");
    removeAll.Tag(removeAll.hand, "kept");
    removeAll.Aim(0, removeAll.hand);
    CHECK(removeAll.Run().failureCount == 0 && !removeAll.Output(0).Get<bool>());
    CHECK(removeAll.hierarchy.EnsureMetadata(removeAll.hand, removeAll.Text("one"), Type::Int,
                                             false));
    CHECK(removeAll.Run().failureCount == 0 && removeAll.Output(0).Get<bool>());
    CHECK(removeAll.hierarchy.MetadataCount(removeAll.hand) == 0 &&
          removeAll.hierarchy.HasTag(removeAll.hand, removeAll.Text("kept")));

    MetadataScene has("Rig.HasMetadata");
    has.Aim(0, has.hand);
    has.Input(1).Get<Name>() = has.Text("one");
    CHECK(has.Run().failureCount == 0 && !has.Output(0).Get<bool>());
    CHECK(has.hierarchy.EnsureMetadata(has.hand, has.Text("one"), Type::Color, true));
    CHECK(has.Run().failureCount == 0 && has.Output(0).Get<bool>());

    MetadataScene find("Rig.GetItemsWithMetadata");
    for (const uint32 element : {find.root, find.grip, find.curve}) {
        CHECK(find.hierarchy.EnsureMetadata(element, find.Text("one"), Type::Int, false));
    }

    find.Input(0).Get<Name>() = find.Text("one");
    CHECK(find.Run().failureCount == 0 && find.Gives(0, find.root, find.grip, find.curve));
    find.Input(1).Get<int32>() = static_cast<int32>(RigElementFilter::Control);
    CHECK(find.Run().failureCount == 0 && find.Gives(0, find.grip));
}

TEST(RigTagNodes_AddRemoveAndRead) {
    MetadataScene add("Rig.AddTags");
    add.Aim(0, add.hand);
    add.NameAll(1, "left", "arm", "LEFT");
    CHECK(add.Run().failureCount == 0 && add.hierarchy.TagCount(add.hand) == 2);
    Name tags[2];
    add.hierarchy.CopyTags(add.hand, tags);
    CHECK(tags[0] == add.Text("left") && tags[1] == add.Text("arm"));
    // 빈 이름은 달지 않고 나머지를 한다.
    add.NameAll(1, "", "tip");
    CHECK(IsFailure(add.Run(), RigNodeError::InvalidValue, add.hierarchy.Key(add.hand)));
    CHECK(add.hierarchy.TagCount(add.hand) == 3);

    MetadataScene remove("Rig.RemoveTags");
    for (const StringView tag : {"a", "b", "c"}) {
        remove.Tag(remove.hand, tag);
    }

    remove.Aim(0, remove.hand);
    remove.NameAll(1, "b", "missing");
    CHECK(remove.Run().failureCount == 0 && remove.hierarchy.TagCount(remove.hand) == 2);
    remove.hierarchy.CopyTags(remove.hand, tags);
    CHECK(tags[0] == remove.Text("a") && tags[1] == remove.Text("c"));
    // 하나라도 있었으면 지운 것이다.
    CHECK(remove.Output(0).Get<bool>());
    remove.NameAll(1, "missing");
    CHECK(remove.Run().failureCount == 0 && !remove.Output(0).Get<bool>());
    // 지운 자리를 다시 써도 뒤에 붙는다.
    remove.Tag(remove.hand, "d");
    Name after[3];
    remove.hierarchy.CopyTags(remove.hand, after);
    CHECK(after[0] == remove.Text("a") && after[1] == remove.Text("c") &&
          after[2] == remove.Text("d"));

    MetadataScene get("Rig.GetTags");
    get.Aim(0, get.hand);
    CHECK(get.Run().failureCount == 0 && get.Output(0).AsArray().Count() == 0);
    get.Tag(get.hand, "z");
    get.Tag(get.hand, "a");
    CHECK(get.Run().failureCount == 0);
    const Span<const Name> found = get.Output(0).AsArray().Values<Name>();
    CHECK(found.Size() == 2 && found[0] == get.Text("z") && found[1] == get.Text("a"));

    MetadataScene has("Rig.HasTags");
    has.Aim(0, has.hand);
    CHECK(has.Run().failureCount == 0 && has.Output(0).Get<bool>());
    has.Tag(has.hand, "a");
    has.NameAll(1, "a", "b");
    CHECK(has.Run().failureCount == 0 && !has.Output(0).Get<bool>());
    has.Tag(has.hand, "b");
    CHECK(has.Run().failureCount == 0 && has.Output(0).Get<bool>());
}

TEST(RigTagNodes_SearchAndFilter) {
    MetadataScene find("Rig.GetItemsWithTags");
    find.Tag(find.root, "a");
    find.Tag(find.hand, "a");
    find.Tag(find.hand, "b");
    find.Tag(find.curve, "b");
    find.NameAll(0, "a");
    CHECK(find.Run().failureCount == 0 && find.Gives(0, find.root, find.hand));
    find.NameAll(0, "b", "a");
    CHECK(find.Run().failureCount == 0 && find.Gives(0, find.hand));
    find.NameAll(0);
    find.Input(1).Get<int32>() = static_cast<int32>(RigElementFilter::Bone);
    CHECK(find.Run().failureCount == 0 && find.Gives(0, find.root, find.hand));

    MetadataScene filter("Rig.FilterItemsByTags");
    filter.Tag(filter.root, "a");
    filter.Tag(filter.hand, "a");
    filter.Tag(filter.hand, "b");
    filter.AimAll(0, filter.curve, filter.hand, filter.root, filter.hand);
    filter.NameAll(1, "a", "b");
    CHECK(filter.Run().failureCount == 0 && filter.Gives(0, filter.hand, filter.hand));
    // 거짓이면 하나라도 가진 것을 모두 뺀다.
    filter.Input(2).Get<bool>() = false;
    CHECK(filter.Run().failureCount == 0 && filter.Gives(0, filter.curve));
    filter.NameAll(1);
    CHECK(filter.Run().failureCount == 0 &&
          filter.Gives(0, filter.curve, filter.hand, filter.root, filter.hand));

    filter.AimAll(0, NoElement, filter.root);
    CHECK(filter.Run().firstFailure.error == RigNodeError::MissingElement &&
          filter.Gives(0, filter.root));
}

} // namespace rig_metadata_node_tests_file
