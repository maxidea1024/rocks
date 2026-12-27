#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Skeleton/SkeletonNameHighlight.h"
#include "../Private/Skeleton/SkeletonVirtualBones.h"
#include "SkeletonModelTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// 가상 본 배열의 규칙 시험이다(Docs/Design/MeshEditor 17.9절 MX9e1): 이름 바꾸기와 지우기가 이어진
// 가상 본에 미치는 것, 겹치는 쌍, 이름의 접두사. 끝난 배열은 스켈레톤 검증을 지난다.
namespace skeleton_virtual_bones_tests_file {

using namespace rocks;
using namespace rocks::skeleton_model_test;

namespace {

// root → spine → hand, root → tail인 스켈레톤이다.
struct BoneRig : ModelRig {
    explicit BoneRig(Allocator& owner) noexcept : ModelRig(owner) {
        constexpr BoneSpec bones[] = {{"root"}, {"spine", 0}, {"hand", 1}, {"tail", 0}};
        ready = ready && SkeletonBones(bones) && skeleton.retargetModes.TryResize(4).IsOk();
    }

    bool IsValid() noexcept {
        return ValidateSkeleton(skeleton, names, allocator).IsOk();
    }

    // at번째 가상 본이 그 이름과 두 본인지다.
    bool Is(usize at, StringView name, StringView source, StringView target) noexcept {
        const Span<const VirtualBone> bones = Bones();
        return at < bones.Size() && bones[at].name == Of(name) &&
               bones[at].sourceBone == Of(source) && bones[at].targetBone == Of(target);
    }

    Span<const VirtualBone> Bones() const noexcept {
        return skeleton.virtualBones.View();
    }
};

} // namespace

// 이름과 쌍으로 찾는다. 쌍의 방향도 본다.
TEST(SkeletonVirtualBones_Find) {
    SystemAllocator allocator;
    BoneRig rig(allocator);
    REQUIRE(rig.ready && rig.AddVirtual("VB a", "spine", "hand"));
    CHECK(editor::FindVirtualBone(rig.Bones(), rig.Of("vb A")) == &rig.Bones()[0] &&
          editor::FindVirtualBone(rig.Bones(), rig.Of("hand")) == nullptr);
    CHECK(editor::HasVirtualBone(rig.Bones(), rig.Of("spine"), rig.Of("hand")) &&
          !editor::HasVirtualBone(rig.Bones(), rig.Of("hand"), rig.Of("spine")));
}

// 이름을 바꾸면 그것을 소스나 타깃으로 쓰는 가상 본이 따른다.
TEST(SkeletonVirtualBones_Rename) {
    SystemAllocator allocator;
    BoneRig rig(allocator);
    REQUIRE(rig.ready && rig.AddVirtual("VB a", "spine", "hand") &&
            rig.AddVirtual("VB b", "VB a", "tail") && rig.AddVirtual("VB c", "root", "VB a"));
    REQUIRE(rig.IsValid());
    editor::RenameVirtualBone(rig.skeleton.virtualBones.View(), rig.Of("VB a"), rig.Of("VB wrist"));
    CHECK(rig.Bones().Size() == 3 && rig.Is(0, "VB wrist", "spine", "hand") &&
          rig.Is(1, "VB b", "VB wrist", "tail") && rig.Is(2, "VB c", "root", "VB wrist") &&
          rig.IsValid());

    editor::RenameVirtualBone(rig.skeleton.virtualBones.View(), rig.Of("VB none"), rig.Of("VB x"));
    CHECK(rig.Is(0, "VB wrist", "spine", "hand") && rig.IsValid());
}

// 지우면 이어진 것이 지운 것의 소스와 타깃을 물려받는다. 차례는 그대로다.
TEST(SkeletonVirtualBones_Remove) {
    SystemAllocator allocator;
    BoneRig rig(allocator);
    REQUIRE(rig.ready && rig.AddVirtual("VB a", "spine", "hand") &&
            rig.AddVirtual("VB b", "VB a", "tail") && rig.AddVirtual("VB c", "root", "VB a"));
    const Optional<VirtualBone> removed =
        editor::RemoveVirtualBone(rig.skeleton.virtualBones, rig.Of("VB a"));
    REQUIRE(removed.HasValue());
    CHECK(removed.Value().name == rig.Of("VB a") && removed.Value().targetBone == rig.Of("hand"));
    CHECK(rig.Bones().Size() == 2 && rig.Is(0, "VB b", "spine", "tail") &&
          rig.Is(1, "VB c", "root", "hand") && rig.IsValid());
    CHECK(!editor::RemoveVirtualBone(rig.skeleton.virtualBones, rig.Of("VB a")).HasValue() &&
          rig.Bones().Size() == 2);
}

// 줄줄이 이어진 것을 어느 차례로 함께 지워도 남은 것은 본에 이어진다.
TEST(SkeletonVirtualBones_RemoveChain) {
    SystemAllocator allocator;
    for (const bool forward : {true, false}) {
        BoneRig rig(allocator);
        REQUIRE(rig.ready && rig.AddVirtual("VB a", "spine", "hand") &&
                rig.AddVirtual("VB b", "VB a", "tail") && rig.AddVirtual("VB c", "VB b", "root"));
        for (const StringView name : {forward ? StringView("VB a") : StringView("VB b"),
                                      forward ? StringView("VB b") : StringView("VB a")}) {
            REQUIRE(editor::RemoveVirtualBone(rig.skeleton.virtualBones, rig.Of(name)).HasValue());
        }

        CHECK(rig.Bones().Size() == 1 && rig.Is(0, "VB c", "spine", "root") && rig.IsValid());
    }
}

// 물려받은 결과로 같은 두 본을 잇는 것이 둘이 될 수 있다. 스켈레톤 검증이 거절하는 배열이다.
TEST(SkeletonVirtualBones_RepeatedPair) {
    SystemAllocator allocator;
    BoneRig rig(allocator);
    REQUIRE(rig.ready && rig.AddVirtual("VB a", "spine", "hand") &&
            rig.AddVirtual("VB b", "VB a", "tail") && rig.AddVirtual("VB c", "spine", "tail"));
    CHECK(!editor::HasRepeatedVirtualBone(rig.Bones()) && rig.IsValid());
    REQUIRE(editor::RemoveVirtualBone(rig.skeleton.virtualBones, rig.Of("VB a")).HasValue());
    CHECK(editor::HasRepeatedVirtualBone(rig.Bones()) && !rig.IsValid());
}

// 접두사는 대소문자를 가리지 않고 쓴 그대로 보인다.
TEST(SkeletonVirtualBones_SplitName) {
    const auto splits = [](StringView name, StringView prefix, StringView rest) noexcept {
        const editor::VirtualBoneNameParts parts = editor::SplitVirtualBoneName(name);
        return parts.prefix == prefix && parts.rest == rest;
    };
    CHECK(splits("VB hand", "VB", "hand") && splits("vb a b", "vb", "a b"));
    CHECK(splits("hand", "", "hand") && splits("VBhand", "", "VBhand") && splits("", "", ""));
}

// 찾는 글이 접두사와 이름에 걸치면 두 부분 모두에서 맞은 곳을 찾는다.
TEST(SkeletonNameHighlight_AcrossParts) {
    SystemAllocator allocator;
    const StringView name = "VB hand_hand";
    const auto marks = [&](StringView part, StringView search,
                           Span<const ui::TextByteRange> expected) noexcept {
        Array<ui::TextByteRange> found(allocator);
        if (!editor::FindSkeletonNameHighlights(name, part, search, found) ||
            found.Size() != expected.Size()) {
            return false;
        }

        for (usize index = 0; index < expected.Size(); ++index) {
            if (!(found[index] == expected[index])) {
                return false;
            }
        }

        return true;
    };
    const StringView prefix = name.SliceBytes(0, 2);
    const StringView rest = name.SliceBytes(3, name.ByteCount() - 3);
    constexpr ui::TextByteRange Tail[] = {{1, 2}};
    constexpr ui::TextByteRange Head[] = {{0, 1}};
    constexpr ui::TextByteRange Both[] = {{0, 4}, {5, 9}};
    CHECK(marks(prefix, " b h ", Tail) && marks(rest, " b h ", Head));
    CHECK(marks(prefix, "HAND", {}) && marks(rest, "HAND", Both));
    CHECK(marks(prefix, "", {}) && marks(rest, "nothing", {}));
}

} // namespace skeleton_virtual_bones_tests_file

#endif
