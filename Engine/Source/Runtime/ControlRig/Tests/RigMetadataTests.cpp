#include "RigTestHierarchy.h"

#include <TestSupport/NFailAllocator.h>

using namespace rocks;
using namespace rocks::rig_test;
using rocks::test::NFailAllocator;

namespace rig_metadata_tests_file {

namespace {

void SetNumber(RigHierarchy& rig, uint32 element, Name name, double value) noexcept {
    auto slot = rig.EnsureMetadata(element, name, RigValueType::Float, false);
    CHECK(slot);
    if (slot) {
        slot.Value().Get<double>() = value;
    }
}

// 없거나 타입이 다르면 -1이다.
double NumberOf(const RigHierarchy& rig, uint32 element, Name name) noexcept {
    RigValueView value;
    return rig.FindMetadata(element, name, value) && !value.IsArray() &&
                   value.Type() == RigValueType::Float
               ? value.Get<double>()
               : -1.0;
}

} // namespace

TEST(RigMetadata_StoresValuesByName) {
    RigScene scene;
    RigHierarchy& rig = scene.hierarchy;
    const uint32 left = scene.Bone("left", NoElement, At(0.0, 0.0, 0.0));
    const uint32 right = scene.Bone("right", NoElement, At(0.0, 0.0, 0.0));
    const Name length = scene.Text("length");
    const Name weights = scene.Text("weights");
    CHECK(NumberOf(rig, left, length) == -1.0);
    SetNumber(rig, left, length, 3.0);
    CHECK(NumberOf(rig, left, length) == 3.0 && NumberOf(rig, right, length) == -1.0);
    auto list = rig.EnsureMetadata(left, weights, RigValueType::Float, true);
    REQUIRE(list);
    CHECK(list.Value().AsArray().Count() == 0);
    REQUIRE(list.Value().Resize(2));
    list.Value().Values<double>()[1] = 0.5;
    // 있는 것을 다시 부르면 값이 그대로다.
    auto again = rig.EnsureMetadata(left, weights, RigValueType::Float, true);
    REQUIRE(again);
    CHECK(again.Value().Values<double>().Size() == 2 && again.Value().Values<double>()[1] == 0.5);
    CHECK(rig.MetadataCount(left) == 2 && rig.MetadataCount(right) == 0);
    CHECK(rig.MetadataName(left, 0) == weights && rig.MetadataName(left, 1) == length);
    CHECK(rig.EnsureMetadata(left, Name(), RigValueType::Float, false).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(rig.EnsureMetadata(left, length, static_cast<RigValueType>(RigValueTypeCount), false)
              .Error() == ErrorCode::InvalidArgument);
}

TEST(RigMetadata_ChangesTheType) {
    RigScene scene;
    RigHierarchy& rig = scene.hierarchy;
    const uint32 bone = scene.Bone("bone", NoElement, At(0.0, 0.0, 0.0));
    const Name name = scene.Text("value");
    SetNumber(rig, bone, name, 3.0);
    auto place = rig.EnsureMetadata(bone, name, RigValueType::Transform, false);
    REQUIRE(place);
    CHECK(IsIdentity(place.Value().Get<Transform3d>()));
    auto list = rig.EnsureMetadata(bone, name, RigValueType::Transform, true);
    REQUIRE(list);
    CHECK(list.Value().AsArray().Count() == 0 && rig.MetadataCount(bone) == 1);
    SetNumber(rig, bone, name, 4.0);
    CHECK(NumberOf(rig, bone, name) == 4.0);
}

// 배열을 쓰다가 메모리가 모자라면 앞의 값이 남고, 없던 이름은 생기지 않는다.
TEST(RigMetadata_FailedArraysKeepTheOldValue) {
    RigScene scene;
    NFailAllocator failing(scene.allocator);
    RigHierarchy rig(failing);
    RigHierarchyBuilder builder(rig);
    REQUIRE(builder.AddBone(scene.Text("bone"), NoElement, At(0.0, 0.0, 0.0)));
    const Name name = scene.Text("value");
    RigArray places(RigValueType::Vec3, scene.allocator);
    REQUIRE(places.Resize(2));
    places.Values<Vec3d>()[1] = Vec3d(1.0, 2.0, 3.0);
    REQUIRE(rig.SetMetadataArray(0, name, places));
    RigArray numbers(RigValueType::Float, scene.allocator);
    REQUIRE(numbers.Resize(100));
    numbers.Values<double>()[99] = 7.0;
    const Name other = scene.Text("other");
    failing.FailFromAttempt(1);
    CHECK(rig.SetMetadataArray(0, name, numbers).Error() == ErrorCode::OutOfMemory);
    CHECK(rig.SetMetadataArray(0, other, numbers).Error() == ErrorCode::OutOfMemory);
    RigValueView value;
    REQUIRE(rig.FindMetadata(0, name, value) && value.Type() == RigValueType::Vec3);
    CHECK(value.Values<Vec3d>().Size() == 2 && value.Values<Vec3d>()[1] == Vec3d(1.0, 2.0, 3.0));
    CHECK(!rig.HasMetadata(0, other) && rig.MetadataCount(0) == 1);

    failing.DisableFailure();
    REQUIRE(rig.SetMetadataArray(0, name, numbers) && rig.SetMetadataArray(0, other, places));
    REQUIRE(rig.FindMetadata(0, name, value) && value.Type() == RigValueType::Float);
    CHECK(value.IsArray() && value.Values<double>().Size() == 100 &&
          value.Values<double>()[99] == 7.0);
    CHECK(rig.MetadataCount(0) == 2);
    CHECK(rig.SetMetadataArray(0, Name(), places).Error() == ErrorCode::InvalidArgument);
    // 값 하나였던 이름도 배열이 된다.
    SetNumber(rig, 0, name, 1.0);
    REQUIRE(rig.SetMetadataArray(0, name, numbers) && rig.FindMetadata(0, name, value));
    CHECK(value.IsArray() && value.Values<double>().Size() == 100);
}

TEST(RigMetadata_RemovesAndReuses) {
    RigScene scene;
    RigHierarchy& rig = scene.hierarchy;
    const uint32 first = scene.Bone("first", NoElement, At(0.0, 0.0, 0.0));
    const uint32 second = scene.Bone("second", NoElement, At(0.0, 0.0, 0.0));
    const Name a = scene.Text("a");
    const Name b = scene.Text("b");
    SetNumber(rig, first, a, 1.0);
    SetNumber(rig, first, b, 2.0);
    SetNumber(rig, second, a, 3.0);
    CHECK(rig.RemoveMetadata(first, a) && !rig.RemoveMetadata(first, a));
    CHECK(NumberOf(rig, first, b) == 2.0 && NumberOf(rig, first, a) == -1.0);
    // 다시 쓰는 자리에 앞의 값이 남지 않는다.
    auto fresh = rig.EnsureMetadata(second, b, RigValueType::Float, false);
    REQUIRE(fresh);
    CHECK(fresh.Value().Get<double>() == 0.0);
    // 자세를 되돌려도 남고, 요소를 빼면 없어진다.
    rig.ResetToInitial();
    CHECK(NumberOf(rig, first, b) == 2.0);
    scene.builder.Remove(first);
    CHECK(rig.MetadataCount(0) == 2 && NumberOf(rig, 0, a) == 3.0);
    rig.ClearMetadata(0);
    CHECK(rig.MetadataCount(0) == 0);
    scene.builder.Clear();
    const uint32 next = scene.Bone("next", NoElement, At(0.0, 0.0, 0.0));
    CHECK(rig.MetadataCount(next) == 0);
}

TEST(RigMetadata_IsCopiedWithTheHierarchy) {
    RigScene scene;
    const Name a = scene.Text("a");
    const Name b = scene.Text("b");
    const uint32 bone = scene.Bone("bone", NoElement, At(0.0, 0.0, 0.0));
    SetNumber(scene.hierarchy, bone, a, 1.0);
    auto list = scene.hierarchy.EnsureMetadata(bone, b, RigValueType::Vec3, true);
    REQUIRE(list);
    REQUIRE(list.Value().Resize(5));
    list.Value().Values<Vec3d>()[4] = Vec3d(1.0, 2.0, 3.0);

    // 대상에는 다른 타입의 메타데이터가 더 많이 있다.
    RigHierarchy target(scene.allocator);
    RigHierarchyBuilder builder(target);
    for (uint32 index = 0; index < 3; ++index) {
        auto added = builder.AddBone(scene.Numbered("t", index), NoElement, At(0.0, 0.0, 0.0));
        REQUIRE(added);
        SetNumber(target, added.Value(), a, 10.0);
        SetNumber(target, added.Value(), b, 20.0);
    }

    REQUIRE(target.CopyFrom(scene.hierarchy));
    CHECK(target.MetadataCount(0) == 2 && NumberOf(target, 0, a) == 1.0);
    RigValueView value;
    REQUIRE(target.FindMetadata(0, b, value));
    CHECK(value.Values<Vec3d>().Size() == 5 && value.Values<Vec3d>()[4] == Vec3d(1.0, 2.0, 3.0));
    // 남은 자리를 다시 쓸 수 있고 원본과 나뉘어 있다.
    for (uint32 index = 0; index < 8; ++index) {
        SetNumber(target, 0, scene.Numbered("n", index), index);
    }

    SetNumber(target, 0, a, 5.0);
    CHECK(NumberOf(scene.hierarchy, bone, a) == 1.0 && NumberOf(target, 0, a) == 5.0);
    CHECK(NumberOf(target, 0, scene.Text("n7")) == 7.0 && target.MetadataCount(0) == 10);
    RigHierarchy moved(Move(target));
    CHECK(moved.MetadataCount(0) == 10 && target.ElementCount() == 0);
    target = Move(moved);
    CHECK(NumberOf(target, 0, scene.Text("n3")) == 3.0);
}

// 모듈과 rig 자신의 목록은 요소의 것과 섞이지 않고, 사본과 옮긴 것에도 있다.
TEST(RigMetadata_ModulesHaveTheirOwn) {
    RigScene scene;
    RigHierarchy& rig = scene.hierarchy;
    const uint32 bone = scene.Bone("bone", NoElement, At(0.0, 0.0, 0.0));
    const auto spine = scene.builder.AddModule(scene.Text("spine"), RigHierarchy::NoModule);
    REQUIRE(spine);
    const auto arm = scene.builder.AddModule(scene.Text("arm"), spine.Value());
    REQUIRE(arm);
    const uint32 modules[] = {RigHierarchy::NoModule, spine.Value(), arm.Value()};
    const Name length = scene.Text("length");
    const Name list = scene.Text("list");
    RigArray numbers(RigValueType::Float, scene.allocator);
    REQUIRE(numbers.Resize(3));
    SetNumber(rig, bone, length, 9.0);
    RigValueView value;
    for (const uint32 module : modules) {
        CHECK(!rig.FindModuleMetadata(module, length, value));
    }

    for (uint32 index = 0; index < 3; ++index) {
        auto slot = rig.EnsureModuleMetadata(modules[index], length, RigValueType::Float, false);
        REQUIRE(slot);
        slot.Value().Get<double>() = 1.0 + index;
        numbers.Values<double>()[2] = 10.0 + index;
        CHECK(rig.SetModuleMetadataArray(modules[index], list, numbers));
    }

    const auto holds = [&](const RigHierarchy& checked) noexcept {
        for (uint32 index = 0; index < 3; ++index) {
            RigValueView found;
            CHECK(checked.FindModuleMetadata(modules[index], length, found) && !found.IsArray() &&
                  found.Get<double>() == 1.0 + index);
            CHECK(checked.FindModuleMetadata(modules[index], list, found) && found.IsArray() &&
                  found.Values<double>()[2] == 10.0 + index);
        }

        CHECK(checked.MetadataCount(0) == 1 && NumberOf(checked, 0, length) == 9.0);
    };
    holds(rig);
    CHECK(rig.EnsureModuleMetadata(arm.Value(), Name(), RigValueType::Float, false).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(rig.SetModuleMetadataArray(arm.Value(), Name(), numbers).Error() ==
          ErrorCode::InvalidArgument);

    RigHierarchy copy(scene.allocator);
    REQUIRE(copy.CopyFrom(rig));
    // 다른 타입으로 바꿔도 원본과 다른 모듈은 그대로다.
    auto changed = copy.EnsureModuleMetadata(arm.Value(), length, RigValueType::Vec3, false);
    REQUIRE(changed);
    CHECK(changed.Value().Get<Vec3d>() == Vec3d(0.0, 0.0, 0.0));
    CHECK(copy.FindModuleMetadata(spine.Value(), length, value) && value.Get<double>() == 2.0);
    holds(rig);
    RigHierarchy moved(Move(rig));
    holds(moved);
    CHECK(rig.ModuleCount() == 0 && !rig.FindModuleMetadata(RigHierarchy::NoModule, length, value));
    copy = Move(moved);
    holds(copy);
    CHECK(!moved.FindModuleMetadata(RigHierarchy::NoModule, length, value));
    RigHierarchyBuilder(copy).Clear();
    CHECK(!copy.FindModuleMetadata(RigHierarchy::NoModule, length, value));
}

TEST(RigMetadata_KeepsContentWhenMemoryRunsOut) {
    RigScene scene;
    const Name a = scene.Text("a");
    const uint32 bone = scene.Bone("bone", NoElement, At(0.0, 0.0, 0.0));
    auto list = scene.hierarchy.EnsureMetadata(bone, a, RigValueType::Vec3, true);
    REQUIRE(list);
    REQUIRE(list.Value().Resize(100));
    NFailAllocator failing(scene.allocator);
    uint64 attempt = 1;
    for (;; ++attempt) {
        failing.DisableFailure();
        RigHierarchy target(failing);
        RigHierarchyBuilder builder(target);
        REQUIRE(builder.AddBone(scene.Text("other"), NoElement, At(0.0, 0.0, 0.0)));
        SetNumber(target, 0, a, 7.0);
        failing.FailOnAttempt(attempt);
        // 더 큰 타입으로 바꾸기와 새 이름이다.
        const auto grown = target.EnsureMetadata(0, a, RigValueType::Transform, false);
        CHECK(grown || NumberOf(target, 0, a) == 7.0);
        if (grown) {
            SetNumber(target, 0, a, 7.0);
        }

        const auto copied = target.CopyFrom(scene.hierarchy);
        failing.DisableFailure();
        if (!copied) {
            CHECK(copied.Error() == ErrorCode::OutOfMemory);
            CHECK(NumberOf(target, 0, a) == 7.0 && target.MetadataCount(0) == 1);
            CHECK(target.Key(0).name == scene.Text("other"));
        } else if (grown) {
            break;
        }
    }

    CHECK(attempt > 1);
}

} // namespace rig_metadata_tests_file
