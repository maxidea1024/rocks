#pragma once

#include "ControlRigComponentScene.h"

#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AnimationRuntime/PoseChannels.h>
#include <ControlRig/RigTransformMath.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkinnedAsset.generated.h>
#include <Object/ObjectRegistry.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkeletalMeshPoseView.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>
#include <string.h>

// 스켈레탈 메시와 잇는 시험이 함께 쓰는 World다(Docs/Design/ControlRig 12.2, 12.4절).
namespace rocks::test::control_rig_mesh_fixture {

using namespace control_rig_component_fixture;

inline constexpr AssetId HeroMesh{Guid{0x4352474d00000000ull, 1}};
inline constexpr AssetId OtherMesh{Guid{0x4352474d00000000ull, 2}};

// 메시의 본 하나다. 부모는 바로 앞의 본이다.
struct MeshBoneSpec {
    StringView name;
    Transform3d local;
};

// 본의 자리는 float라 이만큼 다를 수 있다.
inline constexpr double PlaceTolerance = 1.0e-3;

inline bool IsNear(const Transform3d& left, const Transform3d& right) noexcept {
    return NearTransform(left, right, PlaceTolerance);
}

// 시험의 메시 하나와 그 스켈레톤이다. 이름은 rig와 같은 풀의 것이다.
class MeshKit {
public:
    MeshKit(Allocator& allocator, TypeRegistry& types, NamePool& names) noexcept
        : allocator_(&allocator), names_(&names),
          registry_(allocator, types, {0x4352474dull, 1}, WithNames(names)) {
    }

    ~MeshKit() noexcept {
        CHECK(registry_.Shutdown(registry_.OwnerAccess()));
    }

    MeshKit(const MeshKit&) = delete;
    MeshKit& operator=(const MeshKit&) = delete;

    // 커브는 smile(morph)과 tint다. 소켓 grip은 마지막 본에 있다. 앞의 evaluated개 본만
    // 평가한다(0이면 모두). 소켓이 있는 본은 LOD가 빼지 못하므로 그때는 소켓을 두지 않는다.
    SharedPtr<const SkinnedMeshShared> Make(Span<const MeshBoneSpec> bones,
                                            uint32 evaluated = 0) noexcept {
        Skeleton skeleton(*allocator_);
        auto made = SharedPtr<SkinnedMeshShared>::TryMake(*allocator_, *allocator_);
        auto root =
            registry_.NewObject<SkeletalMesh>(registry_.OwnerAccess(), TypeIdOf<SkeletalMesh>());
        if (!made || !root) {
            return {};
        }

        auto borrowed =
            registry_.ResolveForWrite<SkeletalMesh>(registry_.OwnerAccess(), root.Value().Handle());
        auto mesh =
            borrowed ? borrowed.Value().Get() : Result<SkeletalMesh*>::Failure(borrowed.Error());
        if (!mesh) {
            return {};
        }

        SkeletalMesh& source = *mesh.Value();
        BoneHierarchy* const hierarchies[] = {&source.bones, &skeleton.bones};
        for (usize index = 0; index < bones.Size(); ++index) {
            for (BoneHierarchy* const hierarchy : hierarchies) {
                BoneInfo bone(*allocator_);
                bone.name = Intern(bones[index].name);
                bone.parentIndex = static_cast<int32>(index) - 1;
                if (!hierarchy->bones.TryPushBack(Move(bone)) ||
                    !hierarchy->referencePose.TryPushBack(bones[index].local.ToTransform())) {
                    return {};
                }
            }

            if (!skeleton.retargetModes.TryPushBack(BoneTranslationRetarget::Animation)) {
                return {};
            }
        }

        BoneSocket grip;
        grip.name = Intern("grip");
        grip.boneName = Intern(bones[bones.Size() - 1].name);
        source.renderData.box = Box<double>{Vec3d(-50.0, -50.0, 0.0), Vec3d(50.0, 50.0, 100.0)};
        SkinnedMeshShared& shared = *made.Value();
        if ((evaluated == 0 && !source.sockets.TryPushBack(grip)) ||
            !AddCurve(skeleton, "smile", true) || !AddCurve(skeleton, "tint", false) ||
            !ReadSkinnedMeshShared(source, skeleton, nullptr, &registry_, shared) ||
            !AddLod(shared, evaluated == 0 ? static_cast<uint32>(bones.Size()) : evaluated)) {
            return {};
        }

        return SharedPtr<const SkinnedMeshShared>(Move(made.Value()));
    }

private:
    static RegistryOptions WithNames(NamePool& names) noexcept {
        RegistryOptions options;
        options.names = &names;
        return options;
    }

    Name Intern(StringView text) noexcept {
        const auto name = names_->TryIntern(text);
        return name ? name.Value() : Name();
    }

    bool AddCurve(Skeleton& skeleton, StringView text, bool isMorph) noexcept {
        SkeletonCurveInfo curve(*allocator_);
        curve.name = Intern(text);
        curve.isMorphTarget = isMorph;
        curve.isMaterial = !isMorph;
        return skeleton.curves.TryPushBack(Move(curve)).IsOk();
    }

    // 쿠킹한 자료 대신 LOD 하나를 직접 채운다.
    bool AddLod(SkinnedMeshShared& shared, uint32 evaluated) noexcept {
        SkinnedMeshLodInfo lod(*allocator_);
        const uint32 count = shared.bones.RawBoneCount();
        for (uint32 bone = 0; bone < evaluated; ++bone) {
            if (!lod.requiredBones.TryPushBack(static_cast<uint16>(bone)) ||
                !lod.boneMap.TryPushBack(static_cast<uint16>(bone))) {
                return false;
            }
        }

        lod.hasData = true;
        const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        if (!shared.inverseBindMatrices.TryResize(count * sizeof(identity))) {
            return false;
        }

        for (uint32 bone = 0; bone < count; ++bone) {
            memcpy(shared.inverseBindMatrices.Data() + bone * sizeof(identity), identity,
                   sizeof(identity));
        }

        return shared.lodThresholds.TryPushBack(SkinnedMeshLodThreshold{1.0f, 0.05f}) &&
               shared.lods.TryPushBack(Move(lod));
    }

    Allocator* allocator_;
    NamePool* names_;
    ObjectRegistry registry_;
};

// 본 root, spine, arm, hand가 이어진 메시를 컴포넌트에 넣는다.
//
//   MeshScene scene;
//   scene.Bone("arm", NoElement, At(0.0, 0.0, 50.0));
//   REQUIRE(scene.Start());
//   const ObjectHandle body = scene.AddMesh(scene.actor, "Body");
//   scene.LinkMesh(scene.MeshOutput("Body"));
//   scene.Step();
//   CHECK(IsNear(scene.MeshBone(body, "arm"), At(0.0, 0.0, 50.0)));
struct MeshScene : ComponentScene {
    MeshScene() noexcept : kit(allocator, types, names) {
    }

    static Span<const MeshBoneSpec> Bones() noexcept {
        static const MeshBoneSpec bones[] = {
            {"root", At(0.0, 0.0, 0.0)},
            {"spine", Turned(0.0, 30.0, 0.0, 40.0)},
            {"arm", Turned(20.0, 0.0, 0.0, 20.0)},
            {"hand", At(10.0, 0.0, 0.0)},
        };
        return Span<const MeshBoneSpec>(bones);
    }

    // 기준 자세에서 bone번째 본의 메시 기준 자리다.
    static Transform3d Reference(usize bone) noexcept {
        Transform3d place = Bones()[0].local;
        for (usize index = 1; index <= bone; ++index) {
            place = PlaceRigTransform(Bones()[index].local, place);
        }

        return place;
    }

    // 메시를 아직 읽지 못한 컴포넌트다. parent가 null이면 루트에 붙인다.
    ObjectHandle AddEmptyMesh(ObjectHandle owner, StringView name,
                              ObjectHandle parent = {}) noexcept {
        return Add(owner, ObjectTypeIdOf<SkeletalMeshComponent>(), name,
                   parent.IsNull() ? RootOf(owner) : parent);
    }

    ObjectHandle AddMesh(ObjectHandle owner, StringView name, ObjectHandle parent = {}) noexcept {
        const ObjectHandle added = AddEmptyMesh(owner, name, parent);
        CHECK(UseMesh(added, HeroMesh, kit.Make(Bones())));
        return added;
    }

    bool UseMesh(ObjectHandle mesh, AssetId asset,
                 const SharedPtr<const SkinnedMeshShared>& shared) noexcept {
        SoftObjectRef<SkinnedAsset> reference(allocator);
        bool isUsed = false;
        WithMesh(mesh, [&](SkeletalMeshComponent& component) noexcept {
            isUsed = shared && reference.TryAssign(asset, {}) &&
                     component.SetSkinnedAsset(reference) &&
                     component.ApplyLoadedSkinnedMesh(asset, shared);
        });
        return isUsed;
    }

    template <class Body>
    void WithMesh(ObjectHandle mesh, Body&& body) noexcept {
        CHECK(world->With<SkeletalMeshComponent>(mesh, body));
    }

    // 지금 보이는 자세에서 본의 메시 기준 자리다.
    Transform3d MeshBone(ObjectHandle mesh, StringView name) noexcept {
        Transform3d place;
        WithMesh(mesh, [&](const SkeletalMeshComponent& component) noexcept {
            const SkeletalMeshPoseView pose = component.PoseView();
            const int32 bone = pose.IsReady() ? pose.mesh->bones.FindBone(Text(name)) : -1;
            CHECK((bone >= 0 && static_cast<usize>(bone) < pose.component.Size()));
            if (bone >= 0 && static_cast<usize>(bone) < pose.component.Size()) {
                place = pose.component[bone].ToTransform3d();
            }
        });
        return place;
    }

    Transform3d MeshBoneInWorld(ObjectHandle mesh, StringView name) noexcept {
        return PlaceRigTransform(MeshBone(mesh, name), Place(mesh));
    }

    // 커브가 없으면 −1이다.
    float MeshCurve(ObjectHandle mesh, StringView name) noexcept {
        float value = -1.0f;
        WithMesh(mesh, [&](const SkeletalMeshComponent& component) noexcept {
            const SkeletalMeshPoseView pose = component.PoseView();
            if (pose.curves != nullptr && pose.curves->Contains(Text(name))) {
                value = pose.curves->Get(Text(name));
            }
        });
        return value;
    }

    // 보이는 애니메이션 속성의 수다.
    uint32 MeshAttributes(ObjectHandle mesh) noexcept {
        uint32 count = 0;
        WithMesh(mesh, [&](const SkeletalMeshComponent& component) noexcept {
            const SkeletalMeshPoseView pose = component.PoseView();
            count = pose.attributes != nullptr ? pose.attributes->Size() : 0;
        });
        return count;
    }

    bool IsAtReference(ObjectHandle mesh) noexcept {
        bool isSame = true;
        for (usize bone = 0; bone < Bones().Size(); ++bone) {
            isSame = isSame && IsNear(MeshBone(mesh, Bones()[bone].name), Reference(bone));
        }

        return isSame;
    }

    ObjectHandle SourceOf(ObjectHandle mesh) noexcept {
        ObjectHandle source;
        WithMesh(mesh, [&](const SkeletalMeshComponent& component) noexcept {
            source = component.PoseSource();
        });
        return source;
    }

    // rig가 읽을 메시의 자세를 정한다. 주는 쪽은 메시의 Actor에 있는 poser다. 본마다의 local이다.
    void Pose(ObjectHandle mesh, ObjectHandle poser, Span<const Transform3d> local,
              float smile = 0.0f) noexcept {
        Transform3f bones[8];
        CHECK(local.Size() <= 8);
        for (usize bone = 0; bone < local.Size(); ++bone) {
            bones[bone] = local[bone].RoundToTransform3f();
        }

        PoseChannels channels(allocator);
        CHECK(channels.curves.TrySet(Text("smile"), smile));
        CHECK(channels.attributes.TrySet(0, Text("Step"), AnimationAttributeValue(1.0f)));
        WithMesh(mesh, [&](SkeletalMeshComponent& component) noexcept {
            CHECK(component.TakePose(poser));
            CHECK(
                component.GivePose(poser, Span<const Transform3f>(bones, local.Size()), channels));
        });
    }

    // --- 잇기 ---

    ControlRigMeshLink MeshOutput(StringView part) noexcept {
        ControlRigMeshLink link;
        link.componentName = Text(part);
        return link;
    }

    ControlRigMeshLink MeshInput(StringView part) noexcept {
        ControlRigMeshLink link = MeshOutput(part);
        link.direction = ControlRigLinkDirection::Input;
        return link;
    }

    uint32 LinkMesh(const ControlRigMeshLink& link) noexcept {
        uint32 index = 0;
        With([&](ControlRigComponent& rig) noexcept {
            const auto added = rig.AddMeshLink(link);
            CHECK(added);
            index = added ? added.Value() : 0;
        });
        return index;
    }

    ControlRigLinkState MeshState(uint32 link) noexcept {
        ControlRigLinkState state = ControlRigLinkState::NotReady;
        With([&](const ControlRigComponent& rig) noexcept { state = rig.MeshLinkState(link); });
        return state;
    }

    double Curve(StringView name) noexcept {
        double value = 0.0;
        With([&](const ControlRigComponent& rig) noexcept {
            const RigHierarchy& hierarchy = rig.Instance()->Hierarchy();
            value = hierarchy.CurveValue(hierarchy.Find({RigElementKind::Curve, Text(name)}));
        });
        return value;
    }

    MeshKit kit;
};

} // namespace rocks::test::control_rig_mesh_fixture
