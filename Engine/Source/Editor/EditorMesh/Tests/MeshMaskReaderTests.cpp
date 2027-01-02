#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../../Runtime/AssetRuntime/Tests/ManagerTestSupport.h"
#include "../Private/Preview/MeshPreview.h"
#include "../Private/Viewport/MeshMaskReader.h"
#include "../Private/Viewport/MeshMaterialMasks.h"

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <GraphicsTypes/VertexFormat.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialModule.h>
#include <Mesh/Common/MeshMaterialSlot.generated.h>
#include <Mesh/Common/MeshMaterialSlot.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/NativeClass.h>
#include <PhysicsAssets/PhysicalMaterialMask.generated.h>
#include <PhysicsAssets/PhysicalMaterialMask.h>
#include <PhysicsAssets/PhysicsAssetsTypes.h>
#include <TestSupport/Test.h>

// 메시의 머티리얼에서 물리 재질 마스크를 읽는 시험이다(Docs/Design/MeshEditor 21.4절).
namespace mesh_mask_reader_tests_file {

using namespace rocks;
using namespace rocks::asset_test;
using editor::MeshMaterialMasks;
using editor::PreviewStaticMesh;
using editor::ReadMeshMaterialMasks;

namespace {

constexpr uint64 FirstMask = 1;
constexpr uint64 SecondMask = 2;
// 그림이 없는 마스크다.
constexpr uint64 EmptyMask = 3;
constexpr uint64 MeshPackage = 4;
constexpr usize SlotCount = 6;

// 마스크 셋은 쿠킹해 로드하고, 그것을 쓰는 머티리얼과 메시는 로드한 곳에 바로 만든다.
struct MaskMesh {
    MaskMesh() noexcept : rig(env) {
        ready = env.Ready() && RegisterPhysicsAssetsTypes(env.modules) &&
                RegisterMaterialTypes(env.modules) && RegisterMeshTypes(env.modules) &&
                AddMask(FirstMask, 0) && AddMask(SecondMask, 1) && AddMask(EmptyMask, 0) &&
                rig.Cook() && rig.Start() && Load() && MakeMesh();
    }

    bool AddMask(uint64 id, uint32 uvChannel) noexcept {
        ObjectRegistry& source = *env.source;
        auto made = NewPackage(source, source.OwnerAccess(), FixedId(id), PackageKind::Cooked);
        if (!made) {
            return false;
        }

        const ObjectHandle asset = Make<PhysicalMaterialMask>(
            source, ObjectTypeIdOf<PhysicalMaterialMask>(), made.Value().Handle(), "");
        // 빨강과 초록이다.
        const uint8 cells[] = {0x10};
        TestBulkSource bulk;
        const bool filled = WithBorrow<PhysicalMaterialMask>(
            source, asset, [&](PhysicalMaterialMask& mask) noexcept {
                mask.uvChannel = uvChannel;
                if (id != EmptyMask) {
                    mask.width = 2;
                    mask.height = 1;
                    mask.cells = bulk.Add(1, cells);
                }

                return true;
            });
        PackageWriteOptions options = CookedOptions();
        options.bulkSource = &bulk;
        Array<uint8>& file = files[id - 1];
        file = Write(env.allocator, source, made.Value().Handle(), options);
        if (!filled || file.IsEmpty()) {
            return false;
        }

        rig.scene.Add(id).cookedPackage = file.View();
        return true;
    }

    bool Load() noexcept {
        for (const uint64 id : {FirstMask, SecondMask, EmptyMask}) {
            tickets[id - 1] = rig.Request(id);
        }

        return rig.Settle() && rig.IsLoaded(FirstMask) && rig.IsLoaded(SecondMask) &&
               rig.IsLoaded(EmptyMask);
    }

    // 마스크가 mask인 머티리얼이나 머티리얼 인스턴스다.
    template <typename T>
    ObjectHandle MakeMaterial(StringView name, ObjectHandle mask,
                              ObjectHandle parent = {}) noexcept {
        ObjectRegistry& registry = rig.manager->Registry();
        const ObjectHandle made = Make<T>(registry, ObjectTypeIdOf<T>(), package.Handle(), name);
        const bool filled = WithBorrow<T>(registry, made, [&](T& value) noexcept {
            const auto access = registry.OwnerAccess();
            if constexpr (requires { value.parent; }) {
                if (!parent.IsNull() &&
                    !registry.SetReference(access, made, value.parent, parent)) {
                    return false;
                }
            }

            return mask.IsNull() ||
                   registry.SetReference(access, made, value.physicalMaterialMask, mask).IsOk();
        });
        return filled ? made : ObjectHandle{};
    }

    bool MakeMesh() noexcept {
        ObjectRegistry& registry = rig.manager->Registry();
        auto made =
            NewPackage(registry, registry.OwnerAccess(), FixedId(MeshPackage), PackageKind::Cooked);
        if (!made) {
            return false;
        }

        package = Move(made.Value());
        const ObjectHandle first = rig.AssetObject(FirstMask);
        const ObjectHandle masked = MakeMaterial<Material>("Masked", first);
        // 슬롯 1은 비고, 2는 같은 마스크, 3은 UV 1의 마스크, 4는 그림이 없는 마스크, 5는 부모만
        // 마스크를 가진 인스턴스다.
        const ObjectHandle materials[SlotCount] = {
            masked,
            {},
            MakeMaterial<MaterialInstance>("SameMask", first),
            MakeMaterial<Material>("SecondUv", rig.AssetObject(SecondMask)),
            MakeMaterial<Material>("NoPicture", rig.AssetObject(EmptyMask)),
            MakeMaterial<MaterialInstance>("ParentMask", {}, masked)};
        // 이름 있는 객체가 든 패키지에는 이름 없는 대표 객체를 만들 수 없다.
        mesh = Make<StaticMesh>(registry, ObjectTypeIdOf<StaticMesh>(), package.Handle(), "Mesh");
        return !mesh.IsNull() &&
               WithBorrow<StaticMesh>(registry, mesh, [&](StaticMesh& value) noexcept {
                   const auto access = registry.OwnerAccess();
                   for (usize slot = 0; slot < SlotCount; ++slot) {
                       if (!registry.AddElement(access, mesh, value.materialSlots)) {
                           return false;
                       }

                       if (slot == 1) {
                           continue;
                       }

                       if (materials[slot].IsNull() ||
                           !registry.SetElementReference(access, mesh, value.materialSlots, slot,
                                                         value.materialSlots[slot].material,
                                                         materials[slot])) {
                           return false;
                       }
                   }

                   // LOD 0은 UV가 둘, LOD 1은 하나다.
                   return AddLod(value, graphics::VertexFormat::Half4) &&
                          AddLod(value, graphics::VertexFormat::Half2);
               });
    }

    static bool AddLod(StaticMesh& value, graphics::VertexFormat format) noexcept {
        auto added = value.renderData.lods.TryEmplaceBack(value.renderData.lods.GetAllocator());
        MeshRenderStream stream;
        stream.vertexFormat = static_cast<uint32>(format);
        return added && added.Value()->texCoords.TryPushBack(stream);
    }

    bool Read(MeshMaterialMasks& out) noexcept {
        ObjectRegistry& registry = rig.manager->Registry();
        return WithBorrow<Package>(registry, package.Handle(), [&](const Package& owner) noexcept {
            return WithBorrow<StaticMesh>(registry, mesh, [&](const StaticMesh& value) noexcept {
                return ReadMeshMaterialMasks(
                           {.handle = mesh, .value = value, .package = owner, .registry = registry},
                           out)
                    .IsOk();
            });
        });
    }

    AssetEnv env;
    Array<uint8> files[3] = {Array<uint8>(env.allocator), Array<uint8>(env.allocator),
                             Array<uint8>(env.allocator)};
    ManagerRig rig;
    LoadTicket tickets[3];
    RootRef<Package> package;
    ObjectHandle mesh{};
    bool ready = false;
};

} // namespace

// 같은 마스크를 쓰는 슬롯은 하나를 나눠 쓴다. 그림이 없는 마스크와 부모의 마스크는 빠지고, UV
// 채널이 없는 LOD가 있으면 그 슬롯이 빠진다.
TEST(MeshMaskReader_ReadsSlots) {
    MaskMesh scene;
    REQUIRE(scene.ready);
    MeshMaterialMasks masks(scene.env.allocator);
    REQUIRE(scene.Read(masks));
    REQUIRE(masks.masks.Size() == 1 && masks.slots.Size() == 2);
    CHECK(masks.slots[0].slot == 0 && masks.slots[0].mask == 0);
    CHECK(masks.slots[1].slot == 2 && masks.slots[1].mask == 0);
    CHECK(masks.masks[0]->width == 2 && masks.masks[0]->height == 1);
    REQUIRE(masks.masks[0]->cells.Size() == 1);
    CHECK(masks.masks[0]->cells[0] == 0x10);

    // LOD 1에 UV를 더하면 슬롯 3의 마스크도 보인다. 앞의 결과는 남지 않는다.
    REQUIRE(WithBorrow<StaticMesh>(
        scene.rig.manager->Registry(), scene.mesh, [](StaticMesh& value) noexcept {
            MeshRenderStream stream;
            stream.vertexFormat = static_cast<uint32>(graphics::VertexFormat::Half2);
            return value.renderData.lods[1].texCoords.TryPushBack(stream).IsOk();
        }));
    REQUIRE(scene.Read(masks));
    REQUIRE(masks.masks.Size() == 2 && masks.slots.Size() == 3);
    CHECK(masks.slots[2].slot == 3 && masks.slots[2].mask == 1);
    CHECK(masks.masks[1]->uvChannel == 1);
}

} // namespace mesh_mask_reader_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
