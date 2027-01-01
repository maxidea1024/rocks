#include "../../../Runtime/AssetRuntime/Tests/AssetTestSupport.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Material/Material.generated.h>
#include <Material/MaterialBase.generated.h>
#include <Material/Material.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialModule.h>
#include <Mesh/Common/MeshAssembly.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/EditObjects.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

// 메시 재임포트가 고치는 에셋 형이 모두 통째로 기록되는지 본다(Docs/Design/MeshEditor 10.9절 2·4).
// 필드를 더해 기록할 수 없게 되면 재임포트의 undo가 막히므로 여기서 먼저 깨진다.
namespace mesh_record_object_tests_file {

using namespace rocks;
using asset_test::AssetEnv;
using asset_test::FixedId;
using editor::RegistryEditing;
using editor::TransactionHistory;
using editor::TransactionScope;

namespace {

struct Fixture {
    explicit Fixture(AssetEnv& env_) noexcept
        : env(env_), registry(*env_.source), access(registry.OwnerAccess()),
          editing(env_.allocator, registry, registry.OwnerAccess()) {
    }

    bool Start() noexcept {
        return RegisterTextureTypes(env.modules).IsOk() &&
               RegisterMaterialTypes(env.modules).IsOk() &&
               RegisterAnimationTypes(env.modules).IsOk() &&
               RegisterMeshTypes(env.modules).IsOk() && editing.Start().IsOk();
    }

    // 새 패키지의 대표 에셋이다(에셋 Registry는 패키지 밖 객체를 만들지 않는다).
    template <class T>
    Result<RootRef<T>> Make() noexcept {
        auto package = NewPackage(registry, access, FixedId(++packages), PackageKind::Editor);
        if (!package) {
            return Result<RootRef<T>>::Failure(package.Error());
        }

        return registry.NewObject<T>(access, TypeIdOf<T>(), package.Value().Handle(), "");
    }

    template <class T>
    ErrorCode Records() noexcept {
        auto made = Make<T>();
        if (!made) {
            return made.Error();
        }

        TransactionScope scope(History(), "Record");
        auto recorded = History().RecordObject(made.Value().Handle());
        return recorded ? ErrorCode::None : recorded.Error();
    }

    // object를 기록하고 edit(value)로 고친 뒤 undo·redo가 is(value, 고쳤는지)를 오가는지 본다.
    template <class T, class Edit, class Is>
    bool RoundTrips(ObjectHandle object, Edit&& edit, Is&& is) noexcept {
        const auto matches = [&](bool edited) noexcept {
            const T* value = asset_test::Pointer<T>(registry, object);
            return value != nullptr && is(*value, edited);
        };
        if (!matches(false)) {
            return false;
        }

        {
            TransactionScope scope(History(), "Reimport");
            if (!History().RecordObject(object) ||
                !asset_test::WithBorrow<T>(registry, object, edit)) {
                return false;
            }
        }

        for (uint32 round = 0; round < 2; ++round) {
            if (!matches(true) || !History().Undo() || !matches(false) ||
                !registry.Collect(access) || !History().Redo()) {
                return false;
            }
        }

        return matches(true) && registry.Collect(access).IsOk();
    }

    TransactionHistory& History() noexcept {
        return editing.History();
    }

    AssetEnv& env;
    ObjectRegistry& registry;
    ObjectAccessContext access;
    RegistryEditing editing;
    uint64 packages = 0;
};

} // namespace

TEST(MeshRecordObject_ImportedTypesAreRecordable) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Fixture fixture(env);
    REQUIRE(fixture.Start());
    CHECK(fixture.Records<StaticMesh>() == ErrorCode::None);
    CHECK(fixture.Records<SkeletalMesh>() == ErrorCode::None);
    CHECK(fixture.Records<Skeleton>() == ErrorCode::None);
    CHECK(fixture.Records<AnimationClip>() == ErrorCode::None);
    CHECK(fixture.Records<Material>() == ErrorCode::None);
    CHECK(fixture.Records<Texture2D>() == ErrorCode::None);
    CHECK(fixture.Records<MaterialInstance>() == ErrorCode::None);
}

// 정적 메시: 값 목록(원본 LOD)·참조를 담은 원소 배열(슬롯)·정수를 함께 고친다.
TEST(MeshRecordObject_StaticMeshRoundTrip) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Fixture fixture(env);
    REQUIRE(fixture.Start());
    ObjectRegistry& registry = fixture.registry;
    auto mesh = fixture.Make<StaticMesh>();
    auto material = fixture.Make<Material>();
    REQUIRE(mesh && material);
    const ObjectHandle object = mesh.Value().Handle();
    const ObjectHandle surface = material.Value().Handle();
    CHECK(fixture.RoundTrips<StaticMesh>(
        object,
        [&](StaticMesh& value) noexcept {
            StaticMeshSourceLod lod(env.allocator);
            lod.hasSource = true;
            lod.screenSize.defaultValue = 0.5f;
            value.lightMapResolution = 256;
            auto slot = registry.AddElement(fixture.access, object, value.materialSlots);
            return slot && value.sourceLods.TryPushBack(Move(lod)) &&
                   registry.SetElementReference(fixture.access, object, value.materialSlots,
                                                slot.Value(), value.materialSlots[0].material,
                                                surface);
        },
        [&](const StaticMesh& value, bool edited) noexcept {
            if (!edited) {
                return value.sourceLods.IsEmpty() && value.materialSlots.Size() == 0 &&
                       value.lightMapResolution == StaticMeshDefaultLightMapResolution;
            }

            return value.sourceLods.Size() == 1 && value.sourceLods[0].hasSource &&
                   value.sourceLods[0].screenSize.defaultValue == 0.5f &&
                   value.materialSlots.Size() == 1 &&
                   value.materialSlots[0].material.Handle() == surface &&
                   value.lightMapResolution == 256;
        }));
}

// 조립 메시의 부품(struct 안의 참조 배열)과 붙이는 자리다(RocksStrata 17.11절 ST4c3a4).
TEST(MeshRecordObject_AssemblyRoundTrip) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Fixture fixture(env);
    REQUIRE(fixture.Start());
    auto mesh = fixture.Make<StaticMesh>();
    auto part = fixture.Make<StaticMesh>();
    REQUIRE(mesh && part);
    const ObjectHandle object = mesh.Value().Handle();
    const ObjectHandle source = part.Value().Handle();
    CHECK(fixture.RoundTrips<StaticMesh>(
        object,
        [&](StaticMesh& value) noexcept {
            MeshAssembly& assembly = value.assembly;
            MeshAssemblyAttachment attachment(env.allocator);
            attachment.space = MeshAssemblySpace::BoneRelative;
            auto added = fixture.registry.AddElement(fixture.access, object, assembly.parts);
            return added && assembly.parts[0].materialSlots.TryPushBack(3) &&
                   assembly.attachments.TryPushBack(Move(attachment)) &&
                   fixture.registry.SetElementReference(fixture.access, object, assembly.parts,
                                                        added.Value(), assembly.parts[0].staticMesh,
                                                        source);
        },
        [&](const StaticMesh& value, bool edited) noexcept {
            const MeshAssembly& assembly = value.assembly;
            if (!edited) {
                return assembly.parts.Size() == 0 && assembly.attachments.IsEmpty();
            }

            return assembly.parts.Size() == 1 && assembly.attachments.Size() == 1 &&
                   assembly.parts[0].staticMesh.Handle() == source &&
                   assembly.parts[0].materialSlots.Size() == 1 &&
                   assembly.parts[0].materialSlots[0] == 3 &&
                   assembly.attachments[0].space == MeshAssemblySpace::BoneRelative;
        }));
}

// 머티리얼의 텍스처 표(참조 배열)와 텍스처의 원본 정보(값 struct)·bit 필드다.
TEST(MeshRecordObject_MaterialAndTextureRoundTrip) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Fixture fixture(env);
    REQUIRE(fixture.Start());
    ObjectRegistry& registry = fixture.registry;
    auto material = fixture.Make<Material>();
    auto texture = fixture.Make<Texture2D>();
    REQUIRE(material && texture);
    const ObjectHandle surface = material.Value().Handle();
    const ObjectHandle image = texture.Value().Handle();
    CHECK(fixture.RoundTrips<Material>(
        surface,
        [&](Material& value) noexcept {
            return registry.AddReference(fixture.access, surface, value.referencedTextures, image)
                .IsOk();
        },
        [&](const Material& value, bool edited) noexcept {
            return edited ? value.referencedTextures.Size() == 1 &&
                                value.referencedTextures[0] == image
                          : value.referencedTextures.Size() == 0;
        }));
    CHECK(fixture.RoundTrips<Texture2D>(
        image,
        [](Texture2D& value) noexcept {
            value.source.sizeX = 64;
            value.compressionForceAlpha = 1;
            return true;
        },
        [](const Texture2D& value, bool edited) noexcept {
            return value.source.sizeX == (edited ? 64u : 0u) &&
                   value.compressionForceAlpha == (edited ? 1u : 0u);
        }));
}

// 같은 Transaction에서 먼저 편집한 필드(loop)는 그 첫 기록이 남고, RecordObject는 나머지만 더한다.
TEST(MeshRecordObject_KeepsEarlierFieldRecord) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Fixture fixture(env);
    REQUIRE(fixture.Start());
    auto clip = fixture.Make<AnimationClip>();
    REQUIRE(clip);
    const ObjectHandle object = clip.Value().Handle();
    TransactionHistory& history = fixture.History();
    usize whole = 0;
    {
        TransactionScope scope(history, "Whole");
        REQUIRE(history.RecordObject(object));
        whole = history.BoxCount();
    }

    REQUIRE(whole > 1);
    PropertyPathBuffer path;
    {
        auto lease = env.types.Acquire(TypeIdOf<AnimationClip>());
        REQUIRE(lease && ParsePropertyPath(lease.Value(), StringView("loop"), path));
    }

    FieldValue on(env.allocator);
    on.kind = ValueKind::Bool;
    on.boolean = true;
    const ObjectHandle objects[] = {object};
    const usize before = history.BoxCount();
    {
        TransactionScope scope(history, "Edit And Record");
        REQUIRE(EditField(fixture.registry, fixture.access, objects, path.View(), on,
                          EditChangeKind::Committed, EditOrigin::User));
        REQUIRE(history.RecordObject(object));
        CHECK(history.BoxCount() == before + whole);
        REQUIRE(asset_test::WithBorrow<AnimationClip>(fixture.registry, object,
                                                      [](AnimationClip& value) noexcept {
                                                          value.additive.basePoseFrame = 3;
                                                          return true;
                                                      }));
    }

    REQUIRE(history.Undo());
    const AnimationClip* value = asset_test::Pointer<AnimationClip>(fixture.registry, object);
    REQUIRE(value != nullptr);
    CHECK(!value->loop && value->additive.basePoseFrame == 0);
}

// 강한 참조를 담은 struct 필드(additive)와 값 필드를 함께 고친 애니메이션이 undo·redo로 오간다.
TEST(MeshRecordObject_AnimationAdditiveRoundTrip) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Fixture fixture(env);
    REQUIRE(fixture.Start());
    auto clip = fixture.Make<AnimationClip>();
    auto base = fixture.Make<AnimationClip>();
    REQUIRE(clip && base);
    const ObjectHandle object = clip.Value().Handle();
    const auto is = [&](bool edited) noexcept {
        const AnimationClip* value = asset_test::Pointer<AnimationClip>(fixture.registry, object);
        const ObjectHandle reference = edited ? base.Value().Handle() : ObjectHandle{};
        return value != nullptr && value->loop == edited &&
               value->additive.basePoseClip.Handle() == reference &&
               value->additive.basePoseFrame == (edited ? 3 : 0);
    };
    REQUIRE(is(false));
    TransactionHistory& history = fixture.History();
    {
        TransactionScope scope(history, "Reimport");
        REQUIRE(history.RecordObject(object));
        REQUIRE(asset_test::WithBorrow<AnimationClip>(
            fixture.registry, object, [&](AnimationClip& value) noexcept {
                value.loop = true;
                value.additive.basePoseFrame = 3;
                return fixture.registry
                    .SetReference(fixture.access, object, value.additive.basePoseClip,
                                  base.Value().Handle())
                    .IsOk();
            }));
    }

    CHECK(is(true));
    REQUIRE(history.Undo());
    CHECK(is(false));
    REQUIRE(history.Redo());
    CHECK(is(true));
    REQUIRE(fixture.registry.Collect(fixture.access));
}

} // namespace mesh_record_object_tests_file
