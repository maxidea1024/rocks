#pragma once

#include "MeshToolsTestSupport.h"
#include "StaticMeshCookScene.h"

#include <MeshTools/MeshAssemblyBuilder.h>

// 조립 메시 쿠킹 시험이 함께 쓰는 장면이다(Docs/Design/Polyte 11.7절): 쿠킹하는 메시와, 저마다 다른
// 패키지에 든 부품 메시들.
//
// 사용 예:
//   AssemblyScene scene;
//   REQUIRE(scene.ready && scene.MakeRoot(1));
//   const ObjectHandle part = scene.AddMesh(2, PartRadius);
//   REQUIRE(scene.Attach(scene.mesh, part, At(100.0)));
//   REQUIRE(scene.Cook(processor, out, nullptr, false, &scene.opener));
namespace rocks::test::static_mesh_cook_test {

inline constexpr float RootRadius = 50.0f;
inline constexpr float PartRadius = 10.0f;
inline constexpr uint32 RootSegments = 48;
inline constexpr uint32 PartSegments = 24;

// segments × (segments / 2)칸인 구의 삼각형 수다.
constexpr uint32 SphereTriangleCount(uint32 segments) noexcept {
    return segments * (segments / 2 - 1) * 2;
}

inline Transform At(double x, double y = 0.0, double z = 0.0) noexcept {
    Transform transform;
    transform.translation = Vec3d(x, y, z);
    return transform;
}

inline Transform Scaled(const Vec3d& scale, double x) noexcept {
    Transform transform = At(x);
    transform.scale = scale;
    return transform;
}

// 부품 메시 하나의 패키지다.
struct PartAsset {
    explicit PartAsset(Allocator& allocator) noexcept : bulk(allocator) {
    }

    RootRef<Package> package;
    ObjectHandle mesh{};
    AssetId asset{};
    MemoryBulkSource bulk;
    bool opened = false;
};

struct AssemblyScene : CookScene {
    // 부품 패키지와 높이 텍스처(MakeHeightTexture)의 패키지를 연다. bulk는 연 뒤에만 준다.
    class Opener final : public CookDependencyOpener {
    public:
        explicit Opener(AssemblyScene& scene) noexcept : scene_(scene) {
        }

        Result<ObjectHandle> Open(AssetId id, AssetDiagnostic* failure) noexcept override {
            (void)failure;
            if (PartAsset* part = scene_.Find(id)) {
                part->opened = true;
                return Result<ObjectHandle>::Success(part->package.Handle());
            }

            textureOpened_ = textureOpened_ || id == scene_.otherAsset;
            return id == scene_.otherAsset
                       ? Result<ObjectHandle>::Success(scene_.otherPackage.Handle())
                       : Result<ObjectHandle>::Failure(ErrorCode::NotFound);
        }

        PackageBulkSource* BulkSource(AssetId id) noexcept override {
            if (PartAsset* part = scene_.Find(id)) {
                return part->opened ? &part->bulk : nullptr;
            }

            return textureOpened_ && id == scene_.otherAsset ? &scene_.otherBulk : nullptr;
        }

    private:
        AssemblyScene& scene_;
        bool textureOpened_ = false;
    };

    explicit AssemblyScene(StringView backend = "D3D12") noexcept
        : CookScene(backend), parts(allocator), opener(*this) {
        profile.polyte = true;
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

    // 쿠킹하는 메시다: Polyte를 켠 반지름 50의 구. 대체 메시는 더 줄이지 않는다.
    bool MakeRoot(uint64 id) noexcept {
        return Make(id) && Edit([&](StaticMesh& value) noexcept {
                   value.virtualGeometry.enabled = true;
                   value.virtualGeometry.fallbackTarget =
                       VirtualGeometryFallbackTarget::PercentTriangles;
                   value.virtualGeometry.fallbackPercentTriangles = 1.0f;
                   return StoreSphere(sourceBulk, RootRadius, RootSegments, value.sourceLods[0]);
               });
    }

    // 새 패키지에 구 하나인 메시를 만든다. 슬롯은 하나다. radius가 0이면 원본이 없다.
    ObjectHandle AddMesh(uint64 id, float radius, uint32 segments = PartSegments) noexcept {
        auto created = UniquePtr<PartAsset>::TryMake(allocator, allocator);
        if (!created) {
            return ObjectHandle{};
        }

        PartAsset& part = *created.Value();
        part.asset = MeshId(id);
        auto made = NewPackage(*editor, EditorAccess(), part.asset, PackageKind::Editor);
        if (!made) {
            return ObjectHandle{};
        }

        part.package = Move(made.Value());
        auto object = editor->NewObject<StaticMesh>(EditorAccess(), TypeIdOf<StaticMesh>(),
                                                    part.package.Handle(), "");
        if (!object) {
            return ObjectHandle{};
        }

        const ObjectHandle handle = object.Value().Handle();
        part.mesh = handle;
        const bool filled = EditMesh(handle, [&](StaticMesh& value) noexcept {
            if (!editor->AddElement(EditorAccess(), handle, value.materialSlots)) {
                return false;
            }

            if (radius == 0.0f) {
                return true;
            }

            StaticMeshSourceLod lod(allocator);
            lod.hasSource = true;
            return StoreSphere(part.bulk, radius, segments, lod) &&
                   value.sourceLods.TryPushBack(Move(lod)).IsOk();
        });
        return filled && parts.TryPushBack(Move(created.Value())) ? handle : ObjectHandle{};
    }

    bool StoreSphere(MemoryBulkSource& bulk, float radius, uint32 segments,
                     StaticMeshSourceLod& lod) noexcept {
        MeshSource sphere(allocator);
        return mesh_tools_test::BuildUvSphere(sphere, radius, segments, segments / 2) &&
               sphere.Store(bulk, names, lod.source).IsOk();
    }

    template <class Fn>
    bool EditMesh(ObjectHandle handle, Fn&& fn) noexcept {
        auto borrowed = editor->ResolveForWrite<StaticMesh>(EditorAccess(), handle);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        return value && fn(*value.Value());
    }

    // owner에 part를 한 번 더 놓는다. owner의 Polyte도 켠다.
    bool Attach(ObjectHandle owner, ObjectHandle part, const Transform& transform) noexcept {
        MeshAssemblyBuilder builder(*editor, EditorAccess(), owner);
        auto number = builder.AddPart(part, MeshAssemblySlotMerge::SameIndex);
        return number && builder.AddAttachment(number.Value(), transform) &&
               EditMesh(owner, [](StaticMesh& value) noexcept {
                   value.virtualGeometry.enabled = true;
                   return true;
               });
    }

    // 메시의 첫 슬롯을 MakeHeightTexture의 높이 그림으로 민다.
    bool Displace(ObjectHandle target, int32 channel, float magnitude = 5.0f) noexcept {
        return EditMesh(target, [&](StaticMesh& value) noexcept {
            value.virtualGeometry.enabled = true;
            value.virtualGeometry.trimRelativeError = 0.02f;
            value.virtualGeometry.displacementUvChannel = channel;
            if (value.displacementMaps.IsEmpty() &&
                !editor->AddElement(EditorAccess(), target, value.displacementMaps)) {
                return false;
            }

            MeshDisplacementMap& map = value.displacementMaps[0];
            map.magnitude = magnitude;
            map.center = 0.0f;
            return editor
                ->SetElementReference(EditorAccess(), target, value.displacementMaps, 0,
                                      map.texture, otherTexture)
                .IsOk();
        });
    }

    // 쿠킹해 다시 로드한다(검증 포함). 실패하면 null이다.
    const StaticMesh* CookRoot(const StaticMeshCookProcessor& processor, CookOut& out,
                               Loaded& loaded) noexcept {
        if (!Cook(processor, out, nullptr, false, &opener) || !Load(out.sink.Bytes(), loaded)) {
            return nullptr;
        }

        const StaticMesh* value = LoadedMesh(loaded);
        const Package* owner = LoadedPackage(loaded);
        return value != nullptr && owner != nullptr && ValidateStaticMesh(*value, *owner, allocator)
                   ? value
                   : nullptr;
    }

    Array<UniquePtr<PartAsset>> parts;
    Opener opener;
};

} // namespace rocks::test::static_mesh_cook_test
