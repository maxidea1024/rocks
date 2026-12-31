#pragma once

#include "SkeletalMeshReductionScene.h"

#include <Core/Memory/UniquePtr.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <MeshTools/MeshAssemblyBuilder.h>

// 스킨 조립 메시 쿠킹 시험이 함께 쓰는 장면이다(Docs/Design/Polyte 11.6절): 쿠킹하는 스킨 메시와,
// 저마다 다른 패키지에 든 정적·스킨 부품.
//
// 사용 예:
//   AssemblyScene scene;
//   REQUIRE(scene.ready && scene.MakeRoot(1));
//   const ObjectHandle part = scene.AddStatic(2);
//   REQUIRE(scene.Attach(scene.mesh, part, At(200.0), {{2, 1.0f}}));
//   const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
namespace rocks::test::skeletal_mesh_assembly_test {

using namespace rocks::skinned_mesh_test;
using namespace rocks::test::skeletal_mesh_cook_test;

inline constexpr float RootRadius = 50.0f;
inline constexpr float PartRadius = 10.0f;
inline constexpr uint32 RootSegments = 48;
inline constexpr uint32 PartSegments = 24;
// 본은 사슬이다. 바탕의 정점은 모두 본 0에 붙는다.
inline constexpr uint32 RootBones = 10;

constexpr uint32 SphereTriangleCount(uint32 segments) noexcept {
    return segments * (segments / 2 - 1) * 2;
}

inline constexpr uint32 RootTriangles = SphereTriangleCount(RootSegments);
inline constexpr uint32 PartTriangles = SphereTriangleCount(PartSegments);

inline Transform At(double x, double y = 0.0, double z = 0.0) noexcept {
    Transform transform;
    transform.translation = Vec3d(x, y, z);
    return transform;
}

// 붙임이 따라갈 본 하나다(번호는 고치는 메시의 것).
struct BoneUse {
    uint32 bone = 0;
    float weight = 1.0f;
};

// 부품 메시 하나의 패키지다.
struct PartAsset {
    explicit PartAsset(Allocator& allocator) noexcept : bulk(allocator) {
    }

    RootRef<Package> package;
    AssetId asset{};
    MemoryBulkSource bulk;
    bool opened = false;
};

struct AssemblyScene : CookScene {
    // 부품 패키지를 열고, 모르는 것은 next에 넘긴다. bulk는 연 뒤에만 준다.
    class Opener final : public CookDependencyOpener {
    public:
        explicit Opener(AssemblyScene& scene) noexcept : scene_(scene) {
        }

        Result<ObjectHandle> Open(AssetId id, AssetDiagnostic* failure) noexcept override {
            if (PartAsset* part = scene_.Find(id)) {
                part->opened = true;
                return Result<ObjectHandle>::Success(part->package.Handle());
            }

            return next != nullptr ? next->Open(id, failure)
                                   : Result<ObjectHandle>::Failure(ErrorCode::NotFound);
        }

        PackageBulkSource* BulkSource(AssetId id) noexcept override {
            if (PartAsset* part = scene_.Find(id)) {
                return part->opened ? &part->bulk : nullptr;
            }

            return next != nullptr ? next->BulkSource(id) : nullptr;
        }

        CookDependencyOpener* next = nullptr;

    private:
        AssemblyScene& scene_;
    };

    explicit AssemblyScene(StringView backend = "D3D12") noexcept
        : CookScene(backend), parts(allocator), opener(*this) {
        profile.polyte = true;
        dependencies = &opener;
    }

    ~AssemblyScene() noexcept {
        parts.Clear();
    }

    PartAsset* Find(AssetId id) noexcept {
        for (UniquePtr<PartAsset>& part : parts) {
            if (part->asset == id) {
                return part.Get();
            }
        }

        return nullptr;
    }

    // 쿠킹하는 메시다: 본 RootBones개, 본 0에 붙은 반지름 50의 구. 뒤 LOD는 바로 앞 LOD의 절반이다.
    // 붙인 부품은 더 줄이지 않는다.
    bool MakeRoot(uint64 id, uint32 lods = 1, uint32 slots = 1) noexcept {
        return Make(id, lods, slots) && Edit([&](SkeletalMesh& value) noexcept {
                   KeepParts(value.virtualGeometry);
                   for (uint32 bone = TestBones; bone < RootBones; ++bone) {
                       if (!AddBone(names, value.bones, static_cast<int32>(bone) - 1,
                                    animation_test::PoseFor(bone))) {
                           return false;
                       }
                   }

                   for (uint32 lod = 1; lod < lods; ++lod) {
                       SkeletalMeshSourceLod& source = value.sourceLods[lod];
                       source.hasSource = false;
                       source.source = MeshSourceData(allocator);
                       source.reduction.percentTriangles = 0.5f;
                       source.reduction.baseLod = static_cast<int32>(lod) - 1;
                   }

                   return StoreSkinned(sourceBulk, RootRadius, RootSegments,
                                       value.sourceLods[0].source);
               });
    }

    static void KeepParts(VirtualGeometrySettings& settings) noexcept {
        settings.enabled = true;
        settings.fallbackTarget = VirtualGeometryFallbackTarget::PercentTriangles;
        settings.fallbackPercentTriangles = 1.0f;
    }

    // 새 패키지에 구 하나인 정적 메시를 만든다. 슬롯은 하나다. radius가 0이면 원본이 없다.
    ObjectHandle AddStatic(uint64 id, float radius = PartRadius) noexcept {
        return Add<StaticMesh>(
            id, [&](StaticMesh& value, ObjectHandle handle, PartAsset& part) noexcept {
                if (!editor->AddElement(EditorAccess(), handle, value.materialSlots)) {
                    return false;
                }

                StaticMeshSourceLod lod(allocator);
                lod.hasSource = true;
                MeshSource sphere(allocator);
                return radius == 0.0f ||
                       (BuildUvSphere(sphere, radius, PartSegments, PartSegments / 2) &&
                        sphere.Store(part.bulk, names, lod.source) &&
                        value.sourceLods.TryPushBack(Move(lod)));
            });
    }

    // 스킨 부품이다: 본 TestBones개, 본 0에 붙은 구. 이름이 쿠킹하는 메시의 본과 같다.
    ObjectHandle AddSkinned(uint64 id, float radius = PartRadius) noexcept {
        return Add<SkeletalMesh>(
            id, [&](SkeletalMesh& value, ObjectHandle handle, PartAsset& part) noexcept {
                SkeletalMeshSourceLod lod(allocator);
                lod.hasSource = true;
                lod.reduction.percentTriangles = 1.0f;
                lod.reduction.percentVertices = 1.0f;
                return editor->AddElement(EditorAccess(), handle, value.materialSlots).IsOk() &&
                       ChainBones(names, TestBones, value.bones) &&
                       StoreSkinned(part.bulk, radius, PartSegments, lod.source) &&
                       value.sourceLods.TryPushBack(Move(lod)).IsOk();
            });
    }

    bool StoreSkinned(MemoryBulkSource& bulk, float radius, uint32 segments,
                      MeshSourceData& out) noexcept {
        MeshSource sphere(allocator);
        return BuildUvSphere(sphere, radius, segments, segments / 2) &&
               RigidWeights(sphere, 0) != MeshNoAttribute && sphere.Store(bulk, names, out).IsOk();
    }

    template <class T, class Fn>
    bool EditAs(ObjectHandle handle, Fn&& fn) noexcept {
        auto borrowed = editor->ResolveForWrite<T>(EditorAccess(), handle);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        return value && fn(*value.Value());
    }

    // 스킨 메시 owner에 part를 한 번 더 놓고 uses를 따라가게 한다. owner의 Polyte도 켠다.
    bool Attach(ObjectHandle owner, ObjectHandle part, const Transform& transform,
                Span<const BoneUse> uses,
                MeshAssemblySpace space = MeshAssemblySpace::Local) noexcept {
        Array<MeshAssemblyBone> bones(allocator);
        const bool named = EditAs<SkeletalMesh>(owner, [&](SkeletalMesh& value) noexcept {
            value.virtualGeometry.enabled = true;
            for (const BoneUse& use : uses) {
                MeshAssemblyBone bone;
                bone.name = value.bones.bones[use.bone].name;
                bone.weight = use.weight;
                if (!bones.TryPushBack(bone)) {
                    return false;
                }
            }

            return true;
        });
        MeshAssemblyBuilder builder(*editor, EditorAccess(), owner);
        auto number = builder.AddPart(part, MeshAssemblySlotMerge::SameIndex);
        return named && number &&
               builder.AddAttachment(number.Value(), transform, space, bones.View()).IsOk();
    }

    bool Attach(ObjectHandle owner, ObjectHandle part, const Transform& transform,
                uint32 bone) noexcept {
        const BoneUse use{bone, 1.0f};
        return Attach(owner, part, transform, Span<const BoneUse>(&use, 1));
    }

    Array<UniquePtr<PartAsset>> parts;
    Opener opener;

private:
    // 새 패키지에 대표 객체 T를 만들고 fill(값, handle, 패키지)로 채운다.
    template <class T, class Fn>
    ObjectHandle Add(uint64 id, Fn&& fill) noexcept {
        auto created = UniquePtr<PartAsset>::TryMake(allocator, allocator);
        auto made = NewPackage(*editor, EditorAccess(), MeshId(id), PackageKind::Editor);
        if (!created || !made) {
            return ObjectHandle{};
        }

        PartAsset& part = *created.Value();
        part.asset = MeshId(id);
        part.package = Move(made.Value());
        auto object =
            editor->NewObject<T>(EditorAccess(), TypeIdOf<T>(), part.package.Handle(), "");
        if (!object) {
            return ObjectHandle{};
        }

        const ObjectHandle handle = object.Value().Handle();
        const bool filled =
            EditAs<T>(handle, [&](T& value) noexcept { return fill(value, handle, part); });
        return filled && parts.TryPushBack(Move(created.Value())) ? handle : ObjectHandle{};
    }
};

} // namespace rocks::test::skeletal_mesh_assembly_test
