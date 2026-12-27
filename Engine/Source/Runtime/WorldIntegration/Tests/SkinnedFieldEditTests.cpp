#include "SkinnedMeshTestSupport.h"

#include <Base/Compiler.h>
#include <World/Tests/ComponentEditTestSupport.h>

// SkinnedMesh·SkeletalMesh 컴포넌트의 필드 편집 시험이다(Docs/Design/EngineRuntime 38.15절 — CR8).
#if ROCKS_WITH_EDITOR_DATA
namespace skinned_field_edit_tests_file {

using namespace rocks;
using namespace component_edit_test_support;
using rocks::test::skinned_mesh_component_tests_file::ClipAsset;
using rocks::test::skinned_mesh_component_tests_file::Fixture;
using rocks::test::skinned_mesh_component_tests_file::HeroAsset;
using rocks::test::skinned_mesh_component_tests_file::MakeAnimatedClip;
using rocks::test::skinned_mesh_component_tests_file::OtherClipAsset;
using rocks::test::skinned_mesh_component_tests_file::SettingsFixture;
using rocks::test::skinned_mesh_component_tests_file::SkeletonAsset;
using rocks::test::skinned_mesh_component_tests_file::SkinnedAssets;
using rocks::test::skinned_mesh_component_tests_file::VillainAsset;

namespace {

constexpr AssetId RagdollAsset{Guid{0x5048595300000000ull, 1}};
constexpr AssetId OtherRagdollAsset{Guid{0x5048595300000000ull, 2}};
constexpr uint32 EditLods = 3;
// SkinnedAssets 메시의 최소 LOD다. 강제한 LOD도 이보다 낮아지지 않는다.
constexpr int32 MeshMinLod = 1;
// MakeAnimatedClip의 arm 본은 1초에 x가 10에서 40으로 간다.
constexpr double ArmStart = 10.0;
constexpr double ArmPerSecond = 30.0;
constexpr double ArmTolerance = 1.0e-3;

// 쓸 때 읽는 필드다.
constexpr const char* FieldsWithoutApply[] = {"canCharacterStepUpOn_", "ignoreRadialImpulse_",
                                              "ignoreRadialForce_",    "returnMaterialOnMove_",
                                              "traceComplexOnMove_",   "rootMotionMode_"};

// 편집 World의 메시 컴포넌트 하나다. 메시는 LOD 셋과 시험 스켈레톤을 쓴다.
struct SkinnedEditRig {
    SkinnedEditRig() noexcept : fixture(WorldKind::Editor), settings(fixture), assets(fixture) {
        if (!fixture.registered || !settings.ready || !assets.ready ||
            !fixture.world->Initialize()) {
            return;
        }

        shared = assets.ReadWithLods(fixture.allocator, EditLods, 0, SkeletonAsset);
        target.world = fixture.world.Get();
        target.types = &fixture.types;
        target.allocator = &fixture.allocator;
        target.component = fixture.AddMesh();
        target.type = GeneratedType<SkeletalMeshComponent>::Id();
        SoftObjectRef<SkinnedAsset> hero(fixture.allocator);
        ready = shared && !target.component.IsNull() && hero.TryAssign(HeroAsset, {}) &&
                target.Of<SkeletalMeshComponent>([&](SkeletalMeshComponent& c) noexcept {
                    return c.SetSkinnedAsset(hero).IsOk() &&
                           c.ApplyLoadedSkinnedMesh(HeroAsset, shared).IsOk();
                });
    }

    void Flush() noexcept {
        fixture.world->FlushDeferredEditEffects();
    }

    bool HasMesh() noexcept {
        return target.Of<SkeletalMeshComponent>([](const SkeletalMeshComponent& c) noexcept {
            return c.LoadedSkinnedMesh() != nullptr;
        });
    }

    AssetId Mesh() noexcept {
        return target.Of<SkeletalMeshComponent>(
            [](const SkeletalMeshComponent& c) noexcept { return c.GetSkinnedAsset().asset; });
    }

    // 단일 노드로 clip을 재생한다.
    bool PlaySingleNode() noexcept {
        clip = MakeAnimatedClip(fixture.allocator, assets.skeleton, assets.Intern("m0"));
        SoftObjectRef<AnimationAsset> reference(fixture.allocator);
        return clip && reference.TryAssign(ClipAsset, {}) &&
               target.Of<SkeletalMeshComponent>([&](SkeletalMeshComponent& c) noexcept {
                   if (!c.SetAnimationToPlay(reference)) {
                       return false;
                   }

                   c.SetAnimationMode(AnimationMode::AnimationSingleNode);
                   return c.ApplyLoadedClip(ClipAsset, clip).IsOk();
               });
    }

    AssetId Clip() noexcept {
        return target.Of<SkeletalMeshComponent>(
            [](const SkeletalMeshComponent& c) noexcept { return c.CurrentClip().asset; });
    }

    float Position() noexcept {
        return target.Of<SkeletalMeshComponent>(
            [](const SkeletalMeshComponent& c) noexcept { return c.Position(); });
    }

    // arm 본의 component 공간 x다.
    double ArmX() noexcept {
        return target.Of<SkeletalMeshComponent>([](const SkeletalMeshComponent& c) noexcept {
            auto bone = c.BoneComponentTransform(1);
            return bone ? bone.Value().translation.x : -1.0;
        });
    }

    bool ArmAt(double seconds) noexcept {
        return math::Abs(ArmX() - (ArmStart + ArmPerSecond * seconds)) < ArmTolerance;
    }

    bool IsActive() noexcept {
        return target.Of<SkeletalMeshComponent>(
            [](const SkeletalMeshComponent& c) noexcept { return c.IsSingleNodeActive(); });
    }

    int32 Lod() noexcept {
        return target.Of<SkeletalMeshComponent>(
            [](const SkeletalMeshComponent& c) noexcept { return c.PredictedLod(); });
    }

    Fixture fixture;
    SettingsFixture settings;
    SkinnedAssets assets;
    SharedPtr<const SkinnedMeshShared> shared;
    SharedPtr<const AnimationClipShared> clip;
    ComponentEditTarget target;
    bool ready = false;
};

} // namespace

TEST(SkinnedFieldEdit_EveryEditFieldHasASetter) {
    SkinnedEditRig rig;
    REQUIRE(rig.ready);
    CHECK(BrokenEditFields<SkeletalMeshComponent>(rig.target, FieldsWithoutApply) == 0);
    CHECK(BrokenEditFields<PoseableMeshComponent>(rig.target, FieldsWithoutApply) == 0);
}

TEST(SkinnedFieldEdit_MeshReloadsAfterTheFlush) {
    SkinnedEditRig rig;
    REQUIRE(rig.ready);
    EditRecorder recorder(rig.target);
    REQUIRE(recorder.ready && rig.target.EditAsset("skinnedAsset", VillainAsset));
    CHECK(rig.Mesh() == VillainAsset && rig.HasMesh());
    rig.Flush();
    CHECK(!rig.HasMesh());
    REQUIRE(rig.target.Of<SkeletalMeshComponent>([&](SkeletalMeshComponent& c) noexcept {
        return c.ApplyLoadedSkinnedMesh(VillainAsset, rig.shared).IsOk();
    }));

    // 다른 편집의 효과는 메시를 다시 요청하지 않는다.
    REQUIRE(rig.target.Edit("overrideMinLod", true));
    rig.Flush();
    CHECK(rig.HasMesh());
    REQUIRE(rig.target.Edit("overrideMinLod", false));
    REQUIRE(rig.target.EditAsset("skinnedAsset", HeroAsset));
    rig.Flush();
    REQUIRE(rig.target.Of<SkeletalMeshComponent>([&](SkeletalMeshComponent& c) noexcept {
        return c.ApplyLoadedSkinnedMesh(HeroAsset, rig.shared).IsOk();
    }));
    REQUIRE(recorder.Undo());
    CHECK(rig.Mesh() == VillainAsset);
    rig.Flush();
    CHECK(!rig.HasMesh());
}

TEST(SkinnedFieldEdit_RuntimeSetterTakesOverTheReload) {
    SkinnedEditRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.target.EditAsset("skinnedAsset", VillainAsset));
    SoftObjectRef<SkinnedAsset> hero(rig.fixture.allocator);
    REQUIRE(hero.TryAssign(HeroAsset, {}));
    REQUIRE(rig.target.Of<SkeletalMeshComponent>([&](SkeletalMeshComponent& c) noexcept {
        return c.SetSkinnedAsset(hero).IsOk() && c.LoadedSkinnedMesh() == nullptr &&
               c.ApplyLoadedSkinnedMesh(HeroAsset, rig.shared).IsOk();
    }));
    rig.Flush();
    CHECK(rig.HasMesh());

    // 편집한 값과 같은 값을 주어도 다시 요청한다.
    REQUIRE(rig.target.EditAsset("skinnedAsset", VillainAsset));
    SoftObjectRef<SkinnedAsset> villain(rig.fixture.allocator);
    REQUIRE(villain.TryAssign(VillainAsset, {}));
    REQUIRE(rig.target.Of<SkeletalMeshComponent>([&](SkeletalMeshComponent& c) noexcept {
        return c.SetSkinnedAsset(villain).IsOk() && c.LoadedSkinnedMesh() == nullptr &&
               c.ApplyLoadedSkinnedMesh(VillainAsset, rig.shared).IsOk();
    }));
    rig.Flush();
    CHECK(rig.HasMesh());
}

TEST(SkinnedFieldEdit_PhysicsAssetReloadsAfterTheFlush) {
    SkinnedEditRig rig;
    REQUIRE(rig.ready);
    auto made =
        SharedPtr<PhysicsAssetShared>::TryMake(rig.fixture.allocator, rig.fixture.allocator);
    REQUIRE(made);
    const SharedPtr<const PhysicsAssetShared> ragdoll(Move(made.Value()));
    REQUIRE(rig.target.EditAsset("physicsAssetOverride", RagdollAsset));
    rig.Flush();
    const auto asset = [](const SkeletalMeshComponent& c) noexcept {
        return c.GetPhysicsAsset() != nullptr;
    };
    REQUIRE(rig.target.Of<SkeletalMeshComponent>([&](SkeletalMeshComponent& c) noexcept {
        return c.ApplyLoadedPhysicsAsset(RagdollAsset, ragdoll).IsOk();
    }));
    CHECK(rig.target.Of<SkeletalMeshComponent>(asset));
    REQUIRE(rig.target.EditAsset("physicsAssetOverride", OtherRagdollAsset));
    CHECK(rig.target.Of<SkeletalMeshComponent>(asset));
    rig.Flush();
    CHECK(!rig.target.Of<SkeletalMeshComponent>(asset));
    CHECK(rig.HasMesh());
}

TEST(SkinnedFieldEdit_LodIsPickedAfterTheFlush) {
    SkinnedEditRig rig;
    REQUIRE(rig.ready);
    const int32 before = rig.Lod();
    EditRecorder recorder(rig.target);
    REQUIRE(recorder.ready && rig.target.Edit("forcedLodModel", static_cast<int32>(EditLods)));
    CHECK(rig.Lod() == before);
    rig.Flush();
    CHECK(rig.Lod() == static_cast<int32>(EditLods) - 1);
    REQUIRE(rig.target.Edit("forcedLodModel", 1));
    rig.Flush();
    CHECK(rig.Lod() == MeshMinLod);
    REQUIRE(recorder.Undo());
    CHECK(rig.Lod() == MeshMinLod);
    rig.Flush();
    CHECK(rig.Lod() == static_cast<int32>(EditLods) - 1);
}

// follower는 leader의 LOD와 bounds 필드를 읽으므로 편집이 둘 다 맞춘다.
TEST(SkinnedFieldEdit_FollowersSeeTheEdit) {
    SkinnedEditRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle leader = rig.target.component;
    const ObjectHandle follower = rig.fixture.AddMesh();
    SoftObjectRef<SkinnedAsset> hero(rig.fixture.allocator);
    REQUIRE(!follower.IsNull() && hero.TryAssign(HeroAsset, {}));
    REQUIRE(rig.fixture.world->With<SkeletalMeshComponent>(
        follower, [&](SkeletalMeshComponent& c) noexcept {
            CHECK(c.SetSkinnedAsset(hero) && c.ApplyLoadedSkinnedMesh(HeroAsset, rig.shared) &&
                  c.SetLeaderPoseComponent(leader));
        }));
    REQUIRE(rig.target.Edit("forcedLodModel", static_cast<int32>(EditLods)));
    rig.Flush();
    const auto followerLod = [&]() noexcept {
        auto lod = rig.fixture.world->With<SkeletalMeshComponent>(
            follower, [](SkeletalMeshComponent& c) noexcept { return c.PredictedLod(); });
        return lod ? lod.Value() : -1;
    };
    CHECK(followerLod() == static_cast<int32>(EditLods) - 1);

    // follower가 leader를 따르지 않다가 다시 따르면 leader의 LOD를 바로 쓴다.
    rig.target.component = follower;
    REQUIRE(rig.target.Edit("ignoreLeaderPoseComponentLod", true) &&
            rig.target.Edit("forcedLodModel", 1));
    rig.Flush();
    CHECK(followerLod() == MeshMinLod);
    REQUIRE(rig.target.Edit("forcedLodModel", 0) &&
            rig.target.Edit("ignoreLeaderPoseComponentLod", false));
    rig.Flush();
    CHECK(followerLod() == static_cast<int32>(EditLods) - 1);
}

TEST(SkinnedFieldEdit_ValuesClamp) {
    SkinnedEditRig rig;
    REQUIRE(rig.ready);
    using Mesh = SkeletalMeshComponent;
    ComponentEditTarget& target = rig.target;
    REQUIRE(target.Edit("forcedLodModel", 1));
    CHECK(Settles<Mesh>(target, "forcedLodModel", -4, 0,
                        [](const Mesh& c) noexcept { return c.ForcedLodModel(); }));
    REQUIRE(target.Edit("overrideMinLod", true) && target.Edit("minLodModel", 2));
    CHECK(Settles<Mesh>(target, "minLodModel", -1, 0,
                        [](const Mesh& c) noexcept { return c.MinLodModel(); }));
    CHECK(Settles<Mesh>(target, "streamingDistanceMultiplier", -1.0f, 0.0f,
                        [](const Mesh& c) noexcept { return c.StreamingDistanceMultiplier(); }));
    CHECK(Settles<Mesh>(
        target, "capsuleIndirectShadowMinVisibility", 3.0f, 1.0f,
        [](const Mesh& c) noexcept { return c.CapsuleIndirectShadowMinVisibility(); }));
    CHECK(Settles<Mesh>(
        target, "worldPositionOffsetDisableDistance", -5, 0,
        [](const Mesh& c) noexcept { return c.WorldPositionOffsetDisableDistance(); }));
    CHECK(
        Settles<Mesh>(target, "nanitePixelProgrammableDistance", -5.0f, 0.0f,
                      [](const Mesh& c) noexcept { return c.NanitePixelProgrammableDistance(); }));
    CHECK(Settles<Mesh>(target, "clothVelocityScale", -3.0f, 0.0f,
                        [](const Mesh& c) noexcept { return c.ClothVelocityScale(); }));
    CHECK(Settles<Mesh>(target, "clothGeometryScale", 2.0f * Mesh::MaxClothScale,
                        Mesh::MaxClothScale,
                        [](const Mesh& c) noexcept { return c.ClothGeometryScale(); }));
    CHECK(Settles<Mesh>(target, "globalAnimRateScale", -1.0f, 0.0f,
                        [](const Mesh& c) noexcept { return c.GlobalAnimRateScale(); }));
}

TEST(SkinnedFieldEdit_StartClipPlaysAfterTheFlush) {
    SkinnedEditRig rig;
    REQUIRE(rig.ready && rig.PlaySingleNode());
    EditRecorder recorder(rig.target);
    REQUIRE(recorder.ready && rig.target.EditAsset("animationToPlay", OtherClipAsset));
    CHECK(rig.Clip() == ClipAsset);
    rig.Flush();
    CHECK(rig.Clip() == OtherClipAsset);
    REQUIRE(recorder.Undo());
    rig.Flush();
    CHECK(rig.Clip() == ClipAsset);
}

// 저장 값만 바꾸는 API의 통지 안에서 한 편집은 다시 맞춘다.
TEST(SkinnedFieldEdit_KeepsAnEditMadeInsideANotification) {
    using Mesh = SkeletalMeshComponent;
    SkinnedEditRig rig;
    REQUIRE(rig.ready && rig.PlaySingleNode());
    const auto changeLooping = [](Mesh& c) noexcept {
        c.SetInitialLooping(!c.InitialLooping());
        return true;
    };
    {
        NotifiedEdit nested(rig.target, "initialLooping",
                            [&]() noexcept { return rig.target.Edit("initialPosition", 0.5f); });
        REQUIRE(rig.target.Of<Mesh>(changeLooping));
        CHECK(nested.Edited());
    }

    const bool looping = rig.target.Of<Mesh>([](const Mesh& c) noexcept { return c.IsLooping(); });
    rig.Flush();
    CHECK(rig.Position() == 0.5f);
    // 저장 값만 바꾼 반복은 재생에 들어가지 않는다.
    CHECK(rig.target.Of<Mesh>([](const Mesh& c) noexcept { return c.IsLooping(); }) == looping);

    // 같은 표지를 쓰는 필드의 편집이다. 시작 값을 다시 맞춘다.
    const bool playing =
        rig.target.Of<Mesh>([](const Mesh& c) noexcept { return c.InitialPlaying(); });
    {
        NotifiedEdit nested(rig.target, "initialLooping",
                            [&]() noexcept { return rig.target.Edit("initialPlaying", !playing); });
        REQUIRE(rig.target.Of<Mesh>(changeLooping));
        CHECK(nested.Edited());
    }

    rig.Flush();
    CHECK(rig.target.Of<Mesh>([](const Mesh& c) noexcept { return c.IsPlaying(); }) != playing);
}

TEST(SkinnedFieldEdit_StartPositionMovesThePose) {
    SkinnedEditRig rig;
    REQUIRE(rig.ready && rig.PlaySingleNode());
    REQUIRE(rig.target.Edit("initialPosition", 0.5f));
    CHECK(rig.Position() == 0.0f && rig.ArmAt(0.0));
    rig.Flush();
    CHECK(rig.Position() == 0.5f && rig.ArmAt(0.5));

    // 클립 길이(1초)를 넘는 값은 끝으로 옮긴다.
    CHECK(Settles<SkeletalMeshComponent>(
        rig.target, "initialPosition", 9.0f, 1.0f,
        [](const SkeletalMeshComponent& c) noexcept { return c.InitialPosition(); }));
    rig.Flush();
    CHECK(rig.Position() == 1.0f);

    // 실행 중 setter는 저장 값만 바꾼다.
    REQUIRE(rig.target.Of<SkeletalMeshComponent>(
        [](SkeletalMeshComponent& c) noexcept { return c.SetInitialPosition(0.25f).IsOk(); }));
    REQUIRE(rig.target.Edit("overrideMinLod", true));
    rig.Flush();
    CHECK(rig.Position() == 1.0f);
}

// UE는 편집마다 InitAnim(true)로 다시 시작한다. 클립이 그대로면 읽은 사본을 바로 쓴다.
TEST(SkinnedFieldEdit_PlaybackValuesRestartTheClip) {
    SkinnedEditRig rig;
    REQUIRE(rig.ready && rig.PlaySingleNode());
    REQUIRE(rig.target.Of<SkeletalMeshComponent>([](SkeletalMeshComponent& c) noexcept {
        return c.SetPosition(0.5f, false).IsOk() && c.IsPlaying();
    }));
    REQUIRE(rig.target.Edit("initialPlaying", false));
    rig.Flush();
    CHECK(rig.target.Of<SkeletalMeshComponent>(
        [](const SkeletalMeshComponent& c) noexcept { return !c.IsPlaying(); }));
    CHECK(rig.Position() == 0.0f && rig.ArmAt(0.0));
    REQUIRE(rig.target.Edit("initialPlayRate", 2.0f));
    rig.Flush();
    CHECK(rig.target.Of<SkeletalMeshComponent>(
        [](const SkeletalMeshComponent& c) noexcept { return c.PlayRate() == 2.0f; }));

    // 실행 중 setter는 저장 값만 바꾼다.
    REQUIRE(rig.target.Of<SkeletalMeshComponent>(
        [](SkeletalMeshComponent& c) noexcept { return c.SetInitialPlayRate(3.0f).IsOk(); }));
    REQUIRE(rig.target.Edit("overrideMinLod", true));
    rig.Flush();
    CHECK(rig.target.Of<SkeletalMeshComponent>(
        [](const SkeletalMeshComponent& c) noexcept { return c.PlayRate() == 2.0f; }));
}

// 다시 시작하며 낸 Ended의 처리기가 모드를 바꾸면 끝난 채로 둔다.
TEST(SkinnedFieldEdit_EndedHandlerKeepsItsMode) {
    SkinnedEditRig rig;
    REQUIRE(rig.ready && rig.PlaySingleNode());
    auto swinging =
        MakeAnimatedClip(rig.fixture.allocator, rig.assets.skeleton, rig.assets.Intern("m0"),
                         rig.assets.Intern("step"), rig.assets.Intern("swing"));
    REQUIRE(swinging);
    // swing 구간(0.5–0.7초) 안이다.
    constexpr float InsideSwing = 0.6f;
    uint32 ended = 0;
    REQUIRE(rig.target.Of<SkeletalMeshComponent>([&](SkeletalMeshComponent& c) noexcept {
        if (!c.ApplyLoadedClip(ClipAsset, swinging) || !c.SetPosition(InsideSwing, false)) {
            return false;
        }

        TickContext context;
        context.frameIndex = 1;
        c.OnTick(context);
        return c.clipEvent
            .TryAddLambda([&](WeakObjectRef<SkeletalMeshComponent>,
                              const SkeletalMeshClipEvent& event) noexcept {
                if (event.phase == ClipEventPhase::Ended) {
                    ++ended;
                    c.SetAnimationMode(AnimationMode::AnimationBlueprint);
                }
            })
            .IsOk();
    }));
    REQUIRE(rig.target.EditAsset("animationToPlay", OtherClipAsset));
    rig.Flush();
    CHECK(ended == 1 && !rig.IsActive());
}

TEST(SkinnedFieldEdit_DisabledAnimationWaits) {
    SkinnedEditRig rig;
    REQUIRE(rig.ready && rig.PlaySingleNode());
    EditRecorder recorder(rig.target);
    REQUIRE(recorder.ready && rig.target.EditAsset("animationToPlay", OtherClipAsset));
    rig.Flush();
    CHECK(rig.Clip() == OtherClipAsset);
    const auto enable = [&](bool on) noexcept {
        return rig.target.Of<SkeletalMeshComponent>([on](SkeletalMeshComponent& c) noexcept {
            c.SetEnableAnimation(on);
            return c.EnablesAnimation() == on;
        });
    };
    constexpr const char* AnimationFields[] = {"animationToPlay", "initialPosition",
                                               "initialLooping",  "initialPlaying",
                                               "initialPlayRate", "animationMode"};
    for (const char* field : AnimationFields) {
        CHECK(rig.target.CanEdit(field));
    }

    REQUIRE(enable(false));
    for (const char* field : AnimationFields) {
        CHECK(!rig.target.CanEdit(field));
    }

    // 꺼진 동안의 undo는 다시 켤 때 맞춘다.
    REQUIRE(recorder.Undo());
    rig.Flush();
    CHECK(rig.Clip() == OtherClipAsset);
    REQUIRE(enable(true));
    CHECK(rig.Clip() == ClipAsset);
}

TEST(SkinnedFieldEdit_AnimationModeSwitchesAfterTheFlush) {
    SkinnedEditRig rig;
    REQUIRE(rig.ready && rig.PlaySingleNode());
    EditRecorder recorder(rig.target);
    REQUIRE(recorder.ready &&
            rig.target.EditEnum("animationMode", AnimationMode::AnimationBlueprint));
    CHECK(rig.IsActive());
    rig.Flush();
    CHECK(!rig.IsActive());
    REQUIRE(recorder.Undo());
    rig.Flush();
    CHECK(rig.IsActive() && rig.Clip() == ClipAsset);
}

} // namespace skinned_field_edit_tests_file
#endif
