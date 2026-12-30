#include "BenchBody.h"

#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::pose_bench {

namespace {

constexpr usize BoneNameBytes = 32;
constexpr uint32 SpineBones = 5;
constexpr uint32 NeckBones = 2;
constexpr uint32 FingerJoints = 3;

} // namespace

BenchBody::BenchBody(NamePool& names, Allocator& allocator, float limbScale) noexcept
    : names_(names), allocator_(allocator), boneNames_(allocator), parents_(allocator),
      local_(allocator), limbScale_(limbScale) {
    AddSpine();
    for (const double side : {-1.0, 1.0}) {
        AddArm(side);
        AddLeg(side);
    }

    AddIkBones();
}

IkHierarchyInput BenchBody::Input() const noexcept {
    IkHierarchyInput input;
    input.names = boneNames_.View();
    input.parents = parents_.View();
    input.referenceLocal = local_.View();
    input.rawBoneCount = static_cast<uint32>(parents_.Size());
    return input;
}

Name BenchBody::Intern(StringView text) noexcept {
    auto name = names_.TryIntern(text);
    isReady_ = isReady_ && name.IsOk();
    return name ? name.Value() : Name{};
}

uint32 BenchBody::Find(StringView name) noexcept {
    const Name wanted = Intern(name);
    for (usize bone = 0; bone < boneNames_.Size(); ++bone) {
        if (boneNames_[bone] == wanted) {
            return static_cast<uint32>(bone);
        }
    }

    isReady_ = false;
    return 0;
}

int32 BenchBody::Add(StringView name, StringView side, int32 parent, const Vec3& offset) noexcept {
    StringBuilder<BoneNameBytes> text(allocator_);
    text.AppendFormat("{}{}", name, side);
    isReady_ = isReady_ && boneNames_.TryPushBack(Intern(text.View())).IsOk() &&
               parents_.TryPushBack(parent).IsOk() &&
               local_.TryPushBack(Transform3f(Quat::Identity(), offset, Vec3::One())).IsOk();
    return static_cast<int32>(parents_.Size()) - 1;
}

void BenchBody::AddSpine() noexcept {
    const int32 root = Add("root", "", -1, Vec3::Zero());
    pelvis_ = Add("pelvis", "", root, Vec3(0.0f, 0.0f, 95.0f));
    chest_ = pelvis_;
    for (uint32 bone = 1; bone <= SpineBones; ++bone) {
        StringBuilder<BoneNameBytes> name(allocator_);
        name.AppendFormat("spine_0{}", bone);
        // 곧게 펴면 어느 쪽으로 굽힐지 정해지지 않으므로 조금씩 어긋나게 둔다.
        chest_ = Add(name.View(), "", chest_, Vec3(bone % 2 == 0 ? 1.5f : -1.5f, 0.0f, 9.0f));
    }

    int32 neck = chest_;
    for (uint32 bone = 1; bone <= NeckBones; ++bone) {
        StringBuilder<BoneNameBytes> name(allocator_);
        name.AppendFormat("neck_0{}", bone);
        neck = Add(name.View(), "", neck, Vec3(1.0f, 0.0f, 6.0f));
    }

    (void)Add("head", "", neck, Vec3(1.0f, 0.0f, 8.0f));
}

void BenchBody::AddArm(double side) noexcept {
    const StringView suffix = side < 0.0 ? "_l" : "_r";
    const float out = static_cast<float>(side) * limbScale_;
    const int32 clavicle = Add("clavicle", suffix, chest_, Vec3(0.0f, 2.0f * out, 8.0f));
    const int32 upper = Add("upperarm", suffix, clavicle, Vec3(0.0f, 15.0f * out, 0.0f));
    (void)Add("upperarm_twist", suffix, upper, Vec3(0.0f, 14.0f * out, -6.0f));
    const int32 lower = Add("lowerarm", suffix, upper, Vec3(-1.0f, 26.0f * out, -11.0f));
    (void)Add("lowerarm_twist", suffix, lower, Vec3(0.0f, 13.0f * out, -5.0f));
    const int32 hand = Add("hand", suffix, lower, Vec3(2.0f, 24.0f * out, -10.0f));
    float across = 4.0f;
    for (const StringView finger : {"thumb", "index", "middle", "ring", "pinky"}) {
        int32 joint = hand;
        for (uint32 bone = 1; bone <= FingerJoints; ++bone) {
            StringBuilder<BoneNameBytes> name(allocator_);
            name.AppendFormat("{}_0{}", finger, bone);
            joint =
                Add(name.View(), suffix, joint,
                    bone == 1 ? Vec3(across, 8.0f * out, -1.0f) : Vec3(0.0f, 3.0f * out, -1.0f));
        }

        across -= 2.0f;
    }
}

void BenchBody::AddLeg(double side) noexcept {
    const StringView suffix = side < 0.0 ? "_l" : "_r";
    const float out = static_cast<float>(side);
    const int32 thigh = Add("thigh", suffix, pelvis_, Vec3(0.0f, 9.0f * out, -3.0f));
    (void)Add("thigh_twist", suffix, thigh, Vec3(0.0f, 0.0f, -22.0f * limbScale_));
    const int32 calf = Add("calf", suffix, thigh, Vec3(2.0f, 0.0f, -43.0f * limbScale_));
    (void)Add("calf_twist", suffix, calf, Vec3(0.0f, 0.0f, -20.0f * limbScale_));
    const int32 foot = Add("foot", suffix, calf, Vec3(-3.0f, 0.0f, -40.0f * limbScale_));
    (void)Add("ball", suffix, foot, Vec3(15.0f, 0.0f, -7.0f));
}

void BenchBody::AddIkBones() noexcept {
    const int32 feet = Add("ik_foot_root", "", 0, Vec3::Zero());
    (void)Add("ik_foot", "_l", feet, Vec3(0.0f, -9.0f, 8.0f));
    (void)Add("ik_foot", "_r", feet, Vec3(0.0f, 9.0f, 8.0f));
    const int32 hands = Add("ik_hand_root", "", 0, Vec3::Zero());
    (void)Add("ik_hand", "_l", hands, Vec3(0.0f, -70.0f, 125.0f));
    (void)Add("ik_hand", "_r", hands, Vec3(0.0f, 70.0f, 125.0f));
}

} // namespace rocks::pose_bench
