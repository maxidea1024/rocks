#include "AttributeFollow.h"
#include "MeshScriptTestSupport.h"

#include <Animation/AnimationAttributeLookup.generated.h>
#include <Animation/AnimationAttributeLookup.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>

#include <Base/InitializerList.h>

// 게임과 스크립트가 보이는 자세의 애니메이션 속성을 읽는다(Docs/Design/AnimationRuntime 10.5절).
namespace rocks::test {
namespace skeletal_mesh_attribute_read_tests_file {

using namespace attribute_follow;

using Lookup = AnimationAttributeLookup;
using Type = AnimationAttributeType;

constexpr int32 ComboStep = 7;
// 문자열 안에 담기지 않아 복사할 때 할당한다.
constexpr StringView NoteText = "The left hand holds the rail until the second step of the combo.";
constexpr StringView Stranger = "NobodyEverNamedAnAttributeLikeThis";

// Follow 말고도 root에 타입마다 하나씩 속성이 있는 클립을 재생한다.
struct ReadRig : AttributeRig {
    explicit ReadRig(bool withNames = true) noexcept {
        ready = ready && (!withNames || mesh_script_fixture::UseWorldWithNames(*this));
        const ClipData clip = MovingClip();
        ready = ready && clip;
        if (!ready) {
            return;
        }

        // 방금 만든 것이라 원래 const가 아닌 객체다.
        ClipPlayback& playback = const_cast<AnimationClipShared&>(*clip).playback;
        ready = Add(playback, "Step", Type::Int, {}) &&
                Add(playback, "Aim", Type::Vector, {1.0f, 2.0f, 3.0f}) &&
                Add(playback, "Turn", Type::Quaternion, {0.0f, 0.0f, 1.0f, 0.0f}) &&
                Add(playback, "Grip", Type::Transform,
                    {4.0f, 5.0f, 6.0f, 0.0f, 0.0f, 0.0f, 1.0f, 2.0f, 2.0f, 2.0f}) &&
                Add(playback, "Note", Type::Text, {}) && AddEmptyText(playback) &&
                PlayFollowing(clip) && Tick(Step);
    }

    ~ReadRig() noexcept {
        // 이름 pool이 World보다 먼저 사라지지 않게 한다.
        fixture.world.Reset();
    }

    const AnimationAttributeValue* Find(StringView bone, StringView attribute, Type type,
                                        Lookup lookup = Lookup::BoneOnly) noexcept {
        const AnimationAttributeValue* found = nullptr;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            found = c.FindAnimationAttribute(N(bone), N(attribute), type, lookup);
            return true;
        });
        return found;
    }

    // Sparks 호스트처럼 부른 결과다. 부르지 못하면 시험이 실패한다.
    template <typename T, typename Check>
    bool Script(StringView function, StringView bone, StringView attribute, Lookup lookup,
                Check&& check) noexcept {
        bool passes = false;
        CHECK(mesh_script_fixture::InvokeScript(
                  fixture, component, function,
                  [&](const FunctionCall& call) noexcept {
                      const auto* const result = call.ResultValue<Optional<T>>();
                      CHECK(result != nullptr);
                      passes = result != nullptr && check(*result);
                  },
                  bone, attribute, lookup) == ErrorCode::None);
        return passes;
    }

    template <typename T>
    bool ScriptFindsNothing(StringView function, StringView bone, StringView attribute,
                            Lookup lookup = Lookup::ParentHierarchy) noexcept {
        return Script<T>(function, bone, attribute, lookup,
                         [](const Optional<T>& value) noexcept { return !value; });
    }

private:
    // 빈 글은 공유 문자열이 없다.
    bool AddEmptyText(ClipPlayback& playback) noexcept {
        ClipPlaybackAttribute attribute(fixture.allocator);
        attribute.bone = N("root");
        attribute.name = N("Blank");
        attribute.type = Type::Text;
        return attribute.texts.TryPushBack(SharedPtr<const String>()) &&
               attribute.times.TryPushBack(0.0f) &&
               playback.attributes.TryPushBack(Move(attribute));
    }

    bool Add(ClipPlayback& playback, StringView name, Type type,
             std::initializer_list<float> numbers) noexcept {
        ClipPlaybackAttribute attribute(fixture.allocator);
        attribute.bone = N("root");
        attribute.name = N(name);
        attribute.type = type;
        if (type == Type::Int && !attribute.integers.TryPushBack(ComboStep)) {
            return false;
        }

        if (type == Type::Text) {
            String text(fixture.allocator);
            if (!text.TryAssign(NoteText)) {
                return false;
            }

            auto shared = SharedPtr<String>::TryMake(fixture.allocator, Move(text));
            if (!shared ||
                !attribute.texts.TryPushBack(SharedPtr<const String>(Move(shared.Value())))) {
                return false;
            }
        }

        for (const float number : numbers) {
            if (!attribute.numbers.TryPushBack(number)) {
                return false;
            }
        }

        return attribute.times.TryPushBack(0.0f) &&
               playback.attributes.TryPushBack(Move(attribute));
    }
};

TEST(SkeletalMeshAttributeRead_FindsWhatIsShown) {
    ReadRig rig(false);
    REQUIRE(rig.ready);
    const AnimationAttributeValue* const follow = rig.Find("arm", "Follow", Type::Float);
    REQUIRE(follow != nullptr);
    CHECK(follow->Get<float>() == rig.Shown(Arm) && rig.FollowsPose());

    const AnimationAttributeValue* const step = rig.Find("root", "Step", Type::Int);
    REQUIRE(step != nullptr);
    CHECK(step->Get<int32>() == ComboStep);

    // 이름, 타입, 본이 모두 맞아야 한다.
    CHECK(rig.Find("root", "Step", Type::Float) == nullptr);
    CHECK(rig.Find("root", "Other", Type::Int) == nullptr);
    CHECK(rig.Find("tail", "Step", Type::Int, Lookup::ParentHierarchy) == nullptr);
    CHECK(rig.Find("arm", "Step", Type::Int) == nullptr);
    for (const Lookup lookup : {Lookup::ImmediateParent, Lookup::ParentHierarchy}) {
        CHECK(rig.Find("arm", "Step", Type::Int, lookup) != nullptr);
    }

    // 자세가 비면 속성도 없다.
    REQUIRE(rig.SetMesh(AssetId{}));
    CHECK(rig.Find("root", "Step", Type::Int) == nullptr);
}

// 다른 메시의 자세를 따르는 메시에는 속성이 없다. 따르기 전에 재생한 것도 보이지 않는다.
TEST(SkeletalMeshAttributeRead_FollowersHaveNone) {
    ReadRig rig(false);
    REQUIRE(rig.ready);
    const ObjectHandle leader = rig.component;
    rig.component = rig.fixture.AddMesh();
    REQUIRE(!rig.component.IsNull() && rig.SetMesh(HeroAsset) && rig.ApplyMesh(HeroAsset));
    REQUIRE(rig.PlayFollowing() && rig.Tick(Step));
    CHECK(rig.Find("root", "Follow", Type::Float) != nullptr);
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.SetLeaderPoseComponent(leader).IsOk();
    }));
    REQUIRE(rig.Tick(Step));
    CHECK(rig.Find("root", "Follow", Type::Float) == nullptr);
    rig.component = leader;
    CHECK(rig.Find("root", "Step", Type::Int) != nullptr);
}

TEST(SkeletalMeshAttributeRead_FromScripts) {
    ReadRig rig;
    REQUIRE(rig.ready);
    CHECK(rig.Script<float>(
        "ScriptAnimationAttributeFloat", "arm", "Follow", Lookup::BoneOnly,
        [&](const Optional<float>& value) noexcept { return value && *value == rig.Shown(Arm); }));
    const auto isStep = [](const Optional<int32>& value) noexcept {
        return value && *value == ComboStep;
    };
    CHECK(
        rig.Script<int32>("ScriptAnimationAttributeInt", "root", "Step", Lookup::BoneOnly, isStep));
    CHECK(rig.Script<int32>("ScriptAnimationAttributeInt", "arm", "Step", Lookup::ParentHierarchy,
                            isStep));
    CHECK(rig.ScriptFindsNothing<int32>("ScriptAnimationAttributeInt", "arm", "Step",
                                        Lookup::BoneOnly));
    CHECK(rig.Script<Vec3>("ScriptAnimationAttributeVector", "root", "Aim", Lookup::BoneOnly,
                           [](const Optional<Vec3>& value) noexcept {
                               return value && *value == Vec3(1.0f, 2.0f, 3.0f);
                           }));
    CHECK(rig.Script<Quat>("ScriptAnimationAttributeQuaternion", "root", "Turn", Lookup::BoneOnly,
                           [](const Optional<Quat>& value) noexcept {
                               return value && *value == Quat(0.0f, 0.0f, 1.0f, 0.0f);
                           }));
    CHECK(
        rig.Script<Transform3f>("ScriptAnimationAttributeTransform", "root", "Grip",
                                Lookup::BoneOnly, [](const Optional<Transform3f>& value) noexcept {
                                    return value && value->translation == Vec3(4.0f, 5.0f, 6.0f) &&
                                           value->scale == Vec3(2.0f, 2.0f, 2.0f);
                                }));
    CHECK(rig.Script<String>(
        "ScriptAnimationAttributeText", "root", "Note", Lookup::BoneOnly,
        [](const Optional<String>& value) noexcept { return value && value->View() == NoteText; }));
}

// 빈 글은 없는 것이 아니다.
TEST(SkeletalMeshAttributeRead_ScriptsReadEmptyText) {
    ReadRig rig;
    REQUIRE(rig.ready);
    CHECK(rig.Script<String>(
        "ScriptAnimationAttributeText", "root", "Blank", Lookup::BoneOnly,
        [](const Optional<String>& value) noexcept { return value && value->View().IsEmpty(); }));
}

// 글을 복사하지 못하면 값이 없다. 다음에는 다시 읽힌다.
TEST(SkeletalMeshAttributeRead_TextAllocationFailure) {
    ReadRig rig;
    REQUIRE(rig.ready);
    NFailAllocator& allocator = rig.fixture.worldAllocator;
    allocator.FailFromAttempt(1);
    const bool isMissing = rig.ScriptFindsNothing<String>("ScriptAnimationAttributeText", "root",
                                                          "Note", Lookup::BoneOnly);
    allocator.DisableFailure();
    CHECK(isMissing);
    CHECK(!rig.ScriptFindsNothing<String>("ScriptAnimationAttributeText", "root", "Note",
                                          Lookup::BoneOnly));
}

// 타입이 다르거나 없는 것은 비어 있고, 모르는 이름을 만들지 않는다.
TEST(SkeletalMeshAttributeRead_ScriptsFindNothing) {
    ReadRig rig;
    REQUIRE(rig.ready);
    CHECK(rig.ScriptFindsNothing<float>("ScriptAnimationAttributeFloat", "root", "Step"));
    CHECK(rig.ScriptFindsNothing<int32>("ScriptAnimationAttributeInt", "root", "Follow"));
    CHECK(rig.ScriptFindsNothing<Vec3>("ScriptAnimationAttributeVector", "root", "Step"));
    CHECK(rig.ScriptFindsNothing<Quat>("ScriptAnimationAttributeQuaternion", "root", "Step"));
    CHECK(rig.ScriptFindsNothing<Transform3f>("ScriptAnimationAttributeTransform", "root", "Step"));
    CHECK(rig.ScriptFindsNothing<String>("ScriptAnimationAttributeText", "root", "Step"));
    CHECK(rig.ScriptFindsNothing<int32>("ScriptAnimationAttributeInt", "root", Stranger));
    CHECK(rig.ScriptFindsNothing<int32>("ScriptAnimationAttributeInt", Stranger, "Step"));
    CHECK(rig.ScriptFindsNothing<int32>("ScriptAnimationAttributeInt", "", ""));
    CHECK(!rig.assets.names.TryFind(Stranger));
}

} // namespace skeletal_mesh_attribute_read_tests_file
} // namespace rocks::test
