#include "ExchangeCookedAssetsTestSupport.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Animation/ClipAttributes.h>
#include <Animation/ClipPlaybackAttribute.h>
#include <Animation/ClipSource.h>
#include <Animation/Skeleton.h>
#include <AnimationRuntime/Attributes/AnimationAttributeSet.h>
#include <AnimationRuntime/Attributes/ClipAttributeEvaluation.h>
#include <AnimationRuntime/ClipBinding.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>
#include <AnimationTools/AnimationClipCook.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <stdio.h>

// golden 묶음 GoldenAttributes.rxbundle의 애니메이션 속성 시험이다(Docs/Design/UnrealExchange 7.2절
// 9번): UE에서 만든 속성 여섯이 든 클립을 임포트 → 쿠킹 → 로드한 뒤, 여러 시각의 값을 UE가 낸 값과
// 비교한다.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_animation_attribute_golden_tests_file {

namespace {

constexpr StringView Bundle = "GoldenAttributes.rxbundle";
constexpr StringView ClipAsset =
    "/Game/Unreal/Game/RxGoldenAttributes/SK_Column/SkeletalMeshes/SK_Column_Anim";
constexpr StringView CookProfile = "AnimationAttributeGolden";
constexpr const char* LoadSite = "animation-attribute-golden-test";
// 두 엔진이 float으로 보간하는 차이가 들어가는 폭이다.
constexpr double Tolerance = 1.0e-5;
constexpr usize MaxNumbers = 10;

enum BoneIndex : uint16 {
    Root,
    Tip
};

// UE가 낸 값 하나다(make_golden_content.py attributes의 로그 "RXGOLDEN attribute <본> <이름> <시각>
// <값>"). 글이면 numbers를 쓰지 않는다.
struct UnrealValue {
    BoneIndex bone;
    const char* name;
    AnimationAttributeType type;
    double seconds;
    double numbers[MaxNumbers];
    const char* text = "";
};

constexpr usize AttributeCount = 6;
constexpr UnrealValue UnrealValues[] = {
    {Root, "Step", AnimationAttributeType::Int, 0.0, {-3.0}},
    {Root, "Step", AnimationAttributeType::Int, 0.125, {-3.0}},
    {Root, "Step", AnimationAttributeType::Int, 0.25, {-3.0}},
    {Root, "Step", AnimationAttributeType::Int, 0.375, {-3.0}},
    {Root, "Step", AnimationAttributeType::Int, 0.5, {5.0}},
    {Root, "Step", AnimationAttributeType::Int, 0.625, {5.0}},
    {Root, "Step", AnimationAttributeType::Int, 0.75, {5.0}},
    {Root, "Step", AnimationAttributeType::Int, 0.875, {12.0}},
    {Root, "Step", AnimationAttributeType::Int, 1.0, {12.0}},
    {Root, "Note", AnimationAttributeType::Text, 0.0, {}, "left"},
    {Root, "Note", AnimationAttributeType::Text, 0.125, {}, "left"},
    {Root, "Note", AnimationAttributeType::Text, 0.25, {}, "left"},
    {Root, "Note", AnimationAttributeType::Text, 0.375, {}, "left"},
    {Root, "Note", AnimationAttributeType::Text, 0.5, {}, "left"},
    {Root, "Note", AnimationAttributeType::Text, 0.625, {}, "right"},
    {Root, "Note", AnimationAttributeType::Text, 0.75, {}, "right"},
    {Root, "Note", AnimationAttributeType::Text, 0.875, {}, "right"},
    {Root, "Note", AnimationAttributeType::Text, 1.0, {}, "right"},
    {Root, "Weight", AnimationAttributeType::Float, 0.0, {0.25}},
    {Root, "Weight", AnimationAttributeType::Float, 0.125, {0.137500003}},
    {Root, "Weight", AnimationAttributeType::Float, 0.25, {-0.425000012}},
    {Root, "Weight", AnimationAttributeType::Float, 0.375, {-0.987500012}},
    {Root, "Weight", AnimationAttributeType::Float, 0.5, {-1.55000007}},
    {Root, "Weight", AnimationAttributeType::Float, 0.625, {-1.50000048}},
    {Root, "Weight", AnimationAttributeType::Float, 0.75, {1.0}},
    {Root, "Weight", AnimationAttributeType::Float, 0.875, {3.50000048}},
    {Root, "Weight", AnimationAttributeType::Float, 1.0, {4.0}},
    {Tip, "Aim", AnimationAttributeType::Vector, 0.0, {1.0, 2.0, 3.0}},
    {Tip, "Aim", AnimationAttributeType::Vector, 0.125, {0.375, 2.75, 2.6875}},
    {Tip, "Aim", AnimationAttributeType::Vector, 0.25, {-0.25, 3.5, 2.375}},
    {Tip, "Aim", AnimationAttributeType::Vector, 0.375, {-0.875, 4.25, 2.0625}},
    {Tip, "Aim", AnimationAttributeType::Vector, 0.5, {-1.5, 5.0, 1.75}},
    {Tip, "Aim", AnimationAttributeType::Vector, 0.625, {-2.125, 5.75, 1.4375}},
    {Tip, "Aim", AnimationAttributeType::Vector, 0.75, {-2.75, 6.5, 1.125}},
    {Tip, "Aim", AnimationAttributeType::Vector, 0.875, {-3.375, 7.25, 0.8125}},
    {Tip, "Aim", AnimationAttributeType::Vector, 1.0, {-4.0, 8.0, 0.5}},
    {Tip, "Turn", AnimationAttributeType::Quaternion, 0.0, {0.0, 0.0, 0.0, 1.0}},
    {Tip,
     "Turn",
     AnimationAttributeType::Quaternion,
     0.125,
     {0.0898139931, 0.179627986, -0.0449069966, 0.978596237}},
    {Tip,
     "Turn",
     AnimationAttributeType::Quaternion,
     0.25,
     {0.184445731, 0.368891462, -0.0922228655, 0.906307787}},
    {Tip,
     "Turn",
     AnimationAttributeType::Quaternion,
     0.375,
     {0.269441979, 0.538883959, -0.13472099, 0.786673601}},
    {Tip,
     "Turn",
     AnimationAttributeType::Quaternion,
     0.5,
     {-0.334329204, -0.668658409, 0.167164602, -0.64278761}},
    {Tip,
     "Turn",
     AnimationAttributeType::Quaternion,
     0.625,
     {-0.290277888, -0.463175618, 0.262519102, -0.795167162}},
    {Tip,
     "Turn",
     AnimationAttributeType::Quaternion,
     0.75,
     {-0.20552071, -0.161721155, 0.35208062, -0.898691684}},
    {Tip,
     "Turn",
     AnimationAttributeType::Quaternion,
     0.875,
     {-0.0967592959, 0.158621881, 0.400520121, -0.897251565}},
    {Tip,
     "Turn",
     AnimationAttributeType::Quaternion,
     1.0,
     {0.0, 0.405579788, 0.405579788, -0.819152044}},
    {Tip,
     "Grip",
     AnimationAttributeType::Transform,
     0.0,
     {1.0, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0, 1.0, 1.0, 1.0}},
    {Tip,
     "Grip",
     AnimationAttributeType::Transform,
     0.125,
     {1.0, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0, 1.0, 1.0, 1.0}},
    {Tip,
     "Grip",
     AnimationAttributeType::Transform,
     0.25,
     {1.29999998, -0.599999964, 0.199999988, 0.034562533, 0.0691250659, -0.0172812665, 0.996859325,
      1.09999999, 1.0, 0.950000003}},
    {Tip,
     "Grip",
     AnimationAttributeType::Transform,
     0.375,
     {2.04999998, -2.09999996, 0.699999988, 0.127866903, 0.255733806, -0.0639334515, 0.956118606,
      1.34999999, 1.0, 0.825000003}},
    {Tip,
     "Grip",
     AnimationAttributeType::Transform,
     0.5,
     {2.80000007, -3.60000014, 1.20000005, 0.220378566, 0.440757131, -0.110189283, 0.863148169,
      1.60000002, 1.0, 0.699999988}},
    {Tip,
     "Grip",
     AnimationAttributeType::Transform,
     0.625,
     {3.55000007, -5.10000014, 1.70000005, 0.298079843, 0.596159685, -0.149039921, 0.73043079,
      1.85000002, 1.0, 0.574999988}},
    {Tip,
     "Grip",
     AnimationAttributeType::Transform,
     0.75,
     {4.0, -6.0, 2.0, 0.334329204, 0.668658409, -0.167164602, 0.64278761, 2.0, 1.0, 0.5}},
    {Tip,
     "Grip",
     AnimationAttributeType::Transform,
     0.875,
     {4.0, -6.0, 2.0, 0.334329204, 0.668658409, -0.167164602, 0.64278761, 2.0, 1.0, 0.5}},
    {Tip,
     "Grip",
     AnimationAttributeType::Transform,
     1.0,
     {4.0, -6.0, 2.0, 0.334329204, 0.668658409, -0.167164602, 0.64278761, 2.0, 1.0, 0.5}},
};

struct ClipCook {
    static Result<void> Register(void* state, CookProcessorTable& table) noexcept {
        return RegisterAnimationClipCookProcessors(&static_cast<ClipCook*>(state)->clip, table);
    }

    AnimationClipCookProcessor clip;
};

// 클립의 속성을 본 둘인 메시에 묶어 값을 낸다.
struct AttributeScene {
    AttributeScene(Allocator& allocator, NamePool& names) noexcept
        : names(names), mesh(allocator), skeleton(allocator), bones(allocator), playback(allocator),
          binding(allocator), required(allocator), values(allocator) {
    }

    Name Id(StringView text) noexcept {
        const auto name = names.TryIntern(text);
        return name ? name.Value() : Name();
    }

    bool AddBone(BoneHierarchy& hierarchy, StringView text, int32 parent) noexcept {
        BoneInfo bone(mesh.bones.bones.GetAllocator());
        bone.name = Id(text);
        bone.parentIndex = parent;
        return hierarchy.bones.TryPushBack(Move(bone)) &&
               hierarchy.referencePose.TryPushBack(Transform());
    }

    bool Bind(const AnimationClip& clip) noexcept {
        playback.sampleRate = clip.playback.sampleRate;
        playback.sampleCount = clip.playback.sampleCount;
        for (BoneHierarchy* hierarchy : {&mesh.bones, &skeleton.bones}) {
            if (!AddBone(*hierarchy, "Root", NoParentBone) || !AddBone(*hierarchy, "Tip", Root) ||
                hierarchy->bones.Size() != 2) {
                return false;
            }
        }

        for (uint32 bone = 0; bone < 2; ++bone) {
            if (!skeleton.retargetModes.TryPushBack(BoneTranslationRetarget::Animation)) {
                return false;
            }
        }

        constexpr uint16 Bones[] = {Root, Tip};
        RequiredBonesInput input;
        input.lodRequiredBones = Bones;
        Allocator& allocator = mesh.bones.bones.GetAllocator();
        PoseSkeletonReport boneReport(allocator);
        ClipBindingReport report(allocator);
        return ReadClipPlaybackAttributes(clip.playback.attributes.View(), playback.attributes) &&
               BuildPoseSkeleton(mesh, skeleton, bones, boneReport) &&
               BuildClipBinding(bones, skeleton, playback, Name(), binding, report) &&
               BuildRequiredBones(bones, input, required);
    }

    // value의 수를 out에 적고 개수를 돌려준다. 글은 0이다.
    static usize Numbers(const AnimationAttributeValue& value, double* out) noexcept {
        if (const float* number = value.TryGet<float>()) {
            out[0] = static_cast<double>(*number);
            return 1;
        }

        if (const int32* number = value.TryGet<int32>()) {
            out[0] = static_cast<double>(*number);
            return 1;
        }

        if (const Vec3* vector = value.TryGet<Vec3>()) {
            return Put(*vector, out);
        }

        if (const Quat* rotation = value.TryGet<Quat>()) {
            return Put(*rotation, out);
        }

        if (const Transform3f* transform = value.TryGet<Transform3f>()) {
            usize count = Put(transform->translation, out);
            count += Put(transform->rotation, out + count);
            return count + Put(transform->scale, out + count);
        }

        return 0;
    }

    static usize Put(const Vec3& value, double* out) noexcept {
        out[0] = static_cast<double>(value.x);
        out[1] = static_cast<double>(value.y);
        out[2] = static_cast<double>(value.z);
        return 3;
    }

    static usize Put(const Quat& value, double* out) noexcept {
        out[0] = static_cast<double>(value.x);
        out[1] = static_cast<double>(value.y);
        out[2] = static_cast<double>(value.z);
        out[3] = static_cast<double>(value.w);
        return 4;
    }

    // 부호가 반대인 사원수는 같은 회전이다. expected의 부호에 맞춘다.
    static void FaceSame(const UnrealValue& expected, double* numbers) noexcept {
        if (expected.type != AnimationAttributeType::Quaternion &&
            expected.type != AnimationAttributeType::Transform) {
            return;
        }

        const usize first = expected.type == AnimationAttributeType::Transform ? 3 : 0;
        double dot = 0.0;
        for (usize index = first; index < first + 4; ++index) {
            dot += numbers[index] * expected.numbers[index];
        }

        for (usize index = first; dot < 0.0 && index < first + 4; ++index) {
            numbers[index] = -numbers[index];
        }
    }

    bool Matches(const UnrealValue& expected) noexcept {
        if (!EvaluateClipAttributes(binding, playback, required, expected.seconds, values)) {
            return false;
        }

        const AnimationAttributeValue* const found =
            values.Find({expected.bone, Id(expected.name), expected.type});
        if (found == nullptr) {
            printf("  %s is missing at %.4f\n", expected.name, expected.seconds);
            return false;
        }

        if (const AnimationAttributeText* text = found->TryGet<AnimationAttributeText>()) {
            return *text && (*text)->View() == StringView(expected.text);
        }

        double numbers[MaxNumbers] = {};
        const usize count = Numbers(*found, numbers);
        FaceSame(expected, numbers);
        bool isSame = count != 0;
        for (usize index = 0; index < count; ++index) {
            if (!(math::Abs(numbers[index] - expected.numbers[index]) <= Tolerance)) {
                printf("  %s[%zu] at %.4f: %.7f, expected %.7f\n", expected.name, index,
                       expected.seconds, numbers[index], expected.numbers[index]);
                isSame = false;
            }
        }

        return isSame;
    }

    NamePool& names;
    SkeletalMesh mesh;
    Skeleton skeleton;
    PoseSkeleton bones;
    ClipPlayback playback;
    ClipBinding binding;
    RequiredBones required;
    AnimationAttributeSet values;
};

} // namespace

TEST(UnrealExchange_GoldenAnimationAttributes) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "ar7-golden");
        REQUIRE(scene.ready);
        scene.bundle.Clear();
        REQUIRE(FixtureSourcePath(Bundle, scene.bundle));
        Tool tool(allocator);
        const StringView run[] = {scene.bundle.View(), scene.project.View()};
        const int32 imported = tool.Unreal(run);
        // 스켈레톤과 클립이다.
        const bool isImported =
            imported == 0 && tool.Out("2 created, 0 reimported, 0 failed, 0 skipped");
        if (!isImported) {
            tool.Print("asset-import-unreal");
        }

        REQUIRE(isImported);
        CHECK(!tool.Error("UnsupportedSetting"));

        Scene engine(allocator, "ar7-engine");
        ClipCook cook;
        REQUIRE(CookScene(tool, scene, engine, CookProfile, {&ClipCook::Register, &cook}));
        CookedAssets assets(allocator, CookProfile);
        REQUIRE(assets.Start(scene));
        AssetManager& manager = *assets.manager;
        const auto id = manager.FindByPath(ClipAsset);
        REQUIRE(id);
        AssetRequest request;
        request.id = id.Value();
        auto lease = manager.LoadBlocking(request, LoadSite);
        REQUIRE(lease);

        AttributeScene played(allocator, assets.types.Names());
        bool isBound = false;
        const Result<void> opened = manager.With(lease.Value(), [&](ObjectHandle object) noexcept {
            ObjectRegistry& registry = manager.Registry();
            auto borrow = registry.Resolve<AnimationClip>(registry.OwnerAccess(), object);
            if (!borrow) {
                return;
            }

            auto clip = borrow.Value().Get();
            isBound = clip && played.Bind(*clip.Value());
        });
        REQUIRE(opened && isBound);
        CHECK(played.playback.attributes.Size() == AttributeCount);
        for (const UnrealValue& expected : UnrealValues) {
            CHECK(played.Matches(expected));
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace exchange_animation_attribute_golden_tests_file
