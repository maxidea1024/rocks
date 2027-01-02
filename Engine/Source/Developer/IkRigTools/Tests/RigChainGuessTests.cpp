#include "../../../Runtime/IkRig/Tests/IkTestRig.h"

#include <Base/InitializerList.h>
#include <IkRigTools/RigChainGuess.h>
#include <TestSupport/Test.h>

// 고른 본에서 사슬을 찾고 이름을 짐작하고 뒤집는 일의 시험이다(Docs/Design/IkRig 6.15절).

namespace rocks {
namespace {

using ik_test::TestRig;

// X가 왼쪽(+)과 오른쪽인 윗몸이다. 팔의 이름에는 left와 right가 없고, 왼손 자리에는 돕는 본이 하나
// 더 있다.
struct ArmsRig : TestRig {
    enum : uint32 {
        Pelvis,
        Spine1,
        Spine2,
        ClavicleL,
        UpperArmL,
        LowerArmL,
        HandL,
        HelperL,
        ClavicleR,
        UpperArmR,
        LowerArmR,
        HandR,
        HelperR,
        Head,
        Tail
    };

    ArmsRig() noexcept {
        Add("pelvis", -1, Vec3(0.0f, 0.0f, 100.0f));
        Add("spine_01", Pelvis, Vec3(0.0f, 0.0f, 20.0f));
        Add("spine_02", Spine1, Vec3(0.0f, 0.0f, 20.0f));
        AddArm(1.0f, "clavicle_l", "upperarm_l", "lowerarm_l", "hand_l", "ik_helper_l");
        AddArm(-1.0f, "clavicle_r", "upperarm_r", "lowerarm_r", "hand_r", "ik_helper_r");
        Add("head", Spine2, Vec3(0.0f, 0.0f, 30.0f));
        Add("widget", Pelvis, Vec3(0.0f, -20.0f, 0.0f));
    }

    void AddArm(float side, StringView clavicle, StringView upper, StringView lower,
                StringView hand, StringView helper) noexcept {
        const uint32 first =
            Add(clavicle, static_cast<int32>(Spine2), Vec3(5.0f * side, 0.0f, 15.0f));
        Add(upper, static_cast<int32>(first), Vec3(15.0f * side, 0.0f, 0.0f));
        Add(lower, static_cast<int32>(first + 1), Vec3(25.0f * side, 0.0f, 0.0f));
        Add(hand, static_cast<int32>(first + 2), Vec3(25.0f * side, 0.0f, 0.0f));
        // 손과 거의 같은 자리다. 가까운 것만 보면 이것을 고를 수 있다.
        Add(helper, static_cast<int32>(first + 2), Vec3(25.0f * side, 0.0f, 0.0f));
    }

    bool HasName(const RigChainBones& chain, StringView expected) noexcept {
        auto name = GuessRigChainName(hierarchy, chain, names);
        if (!name) {
            return false;
        }

        auto text = names.Acquire(name.Value());
        return text && text.Value().View() == expected;
    }
};

} // namespace

TEST(RigChainGuess_FindsAChainForEveryEndBone) {
    ArmsRig rig;
    REQUIRE(rig.Finish());
    Array<RigChainBones> chains(rig.allocator);
    const uint32 selected[] = {ArmsRig::HandL,  ArmsRig::UpperArmL, ArmsRig::LowerArmL,
                               ArmsRig::Spine1, ArmsRig::Spine2,    ArmsRig::Head,
                               ArmsRig::HandR};
    REQUIRE(FindRigChains(rig.hierarchy, selected, chains));
    REQUIRE(chains.Size() == 3);
    CHECK((chains[0] == RigChainBones{ArmsRig::UpperArmL, ArmsRig::HandL}));
    CHECK((chains[1] == RigChainBones{ArmsRig::HandR, ArmsRig::HandR}));
    CHECK((chains[2] == RigChainBones{ArmsRig::Spine1, ArmsRig::Head}));

    // 갈라지는 곳의 위는 두 사슬이 함께 쓴다.
    chains.Clear();
    const uint32 forked[] = {ArmsRig::Spine2, ArmsRig::ClavicleL, ArmsRig::ClavicleR};
    REQUIRE(FindRigChains(rig.hierarchy, forked, chains));
    REQUIRE(chains.Size() == 2);
    CHECK(chains[0].start == ArmsRig::Spine2);
    CHECK(chains[1].start == ArmsRig::Spine2);

    chains.Clear();
    const uint32 missing[] = {rig.hierarchy.BoneCount()};
    CHECK(!FindRigChains(rig.hierarchy, missing, chains));
    CHECK(FindRigChains(rig.hierarchy, {}, chains));
    CHECK(chains.IsEmpty());
}

TEST(RigChainGuess_NamesChainsByTheirBones) {
    ArmsRig rig;
    REQUIRE(rig.Finish());
    CHECK(rig.HasName({ArmsRig::UpperArmL, ArmsRig::HandL}, "LeftArm"));
    CHECK(rig.HasName({ArmsRig::ClavicleR, ArmsRig::ClavicleR}, "RightArm"));
    CHECK(rig.HasName({ArmsRig::Spine1, ArmsRig::Spine2}, "Spine"));
    CHECK(rig.HasName({ArmsRig::Head, ArmsRig::Head}, "Head"));
    CHECK(rig.HasName({ArmsRig::Tail, ArmsRig::Tail}, "NewRetargetChain"));
    CHECK(!GuessRigChainName(rig.hierarchy, {ArmsRig::HandL, ArmsRig::HandR}, rig.names));
    CHECK(!GuessRigChainName(rig.hierarchy, {ArmsRig::HandL, 1000}, rig.names));
}

TEST(RigChainGuess_TheNameOfTheSideWinsOverThePlace) {
    TestRig rig;
    rig.Add("root", -1, Vec3(0.0f, 0.0f, 0.0f));
    // 이름은 오른쪽인데 왼쪽(+X)에 있다.
    rig.Add("RightFoot", 0, Vec3(10.0f, 0.0f, 0.0f));
    REQUIRE(rig.Finish());
    auto name = GuessRigChainName(rig.hierarchy, {1, 1}, rig.names);
    REQUIRE(name);
    CHECK(name.Value() == rig.Intern("RightLeg"));
}

TEST(RigChainGuess_MirrorsAnArmPastTheHelperBone) {
    ArmsRig rig;
    REQUIRE(rig.Finish());
    RigChainBones mirrored;
    auto found = MirrorRigChain(rig.hierarchy, {ArmsRig::ClavicleL, ArmsRig::HandL}, rig.names,
                                rig.allocator, mirrored);
    REQUIRE(found);
    CHECK(found.Value());
    CHECK((mirrored == RigChainBones{ArmsRig::ClavicleR, ArmsRig::HandR}));

    found = MirrorRigChain(rig.hierarchy, {ArmsRig::UpperArmR, ArmsRig::HandR}, rig.names,
                           rig.allocator, mirrored);
    CHECK((found && found.Value()));
    CHECK((mirrored == RigChainBones{ArmsRig::UpperArmL, ArmsRig::HandL}));
}

TEST(RigChainGuess_DoesNotMirrorWithoutAnotherSide) {
    ArmsRig rig;
    REQUIRE(rig.Finish());
    RigChainBones mirrored{7, 8};
    auto found = MirrorRigChain(rig.hierarchy, {ArmsRig::Spine1, ArmsRig::Spine2}, rig.names,
                                rig.allocator, mirrored);
    CHECK((found && !found.Value()));

    TestRig oneArm;
    oneArm.Add("spine", -1, Vec3(0.0f, 0.0f, 100.0f));
    oneArm.Add("upperarm_l", 0, Vec3(20.0f, 0.0f, 0.0f));
    oneArm.Add("hand_l", 1, Vec3(40.0f, 0.0f, 0.0f));
    REQUIRE(oneArm.Finish());
    found = MirrorRigChain(oneArm.hierarchy, {1, 2}, oneArm.names, oneArm.allocator, mirrored);
    CHECK((found && !found.Value()));
    CHECK((mirrored == RigChainBones{7, 8}));
}

TEST(RigChainGuess_SwapsTheSideInAName) {
    TestRig rig;
    struct Case {
        StringView from;
        StringView to;
    };
    const Case cases[] = {
        {"LeftArm", "RightArm"},
        {"RIGHT_ARM", "LEFT_ARM"},
        {"hand_left", "hand_right"},
        {"hand_l", "hand_r"},
        {"Hand_R", "Hand_L"},
        {"L_Hand", "R_Hand"},
        {"Spine", ""},
        {"_l", ""},
        {"LeftArmLeftHand", "RightArmRightHand"},
    };
    for (const Case& item : cases) {
        auto swapped = MirrorRigName(rig.Intern(item.from), rig.names, rig.allocator);
        REQUIRE(swapped);
        if (item.to.IsEmpty()) {
            CHECK(swapped.Value() == Name{});
            continue;
        }

        auto text = rig.names.Acquire(swapped.Value());
        REQUIRE(text);
        CHECK(text.Value().View() == item.to);
    }
}

} // namespace rocks
