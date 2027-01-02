// 편집 메시 컴포넌트의 편집·저장·경계·머티리얼 시험이다(Docs/Design/DynamicMesh 6.2·6.3·6.7절).
#include "../Private/DynamicMeshBlocks.h"
#include "DynamicMeshComponentTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Math/Quaternion.h>
#include <DynamicMesh/MeshNormals.h>
#include <DynamicMesh/MeshTransform.h>
#include <Material/MaterialBase.generated.h>
#include <Object/EditObjects.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/NFailAllocator.h>
#include <World/Level.generated.h>
#include <World/WorldCreationPermit.h>

namespace dynamic_mesh_component_tests_file {

using namespace dynamic_mesh_component_test;

constexpr AssetId RedMaterial{Guid{0x44594e4d41544c00ull, 1}};
constexpr AssetId BlueMaterial{Guid{0x44594e4d41544c00ull, 2}};

Result<void> Done() noexcept {
    return Result<void>::Success();
}

Result<void> BuildRock(DynamicMesh& mesh) noexcept {
    BuildGrid(mesh, 3, 2);
    // 번호에 빈자리가 있고 층이 여럿이다.
    CHECK(mesh.RemoveTriangle(4) == MeshEditStatus::Ok);
    CHECK(ComputeVertexNormals(mesh) && mesh.Attributes().SetUvLayerCount(2));
    CHECK(mesh.Attributes().EnableMaterialIds());
    CHECK(mesh.Attributes().MaterialIds()->Set(1, 3) == MeshEditStatus::Ok);
    return Done();
}

Result<void> Raise(DynamicMesh& mesh, uint32 vertex, double height) noexcept {
    const Vec3d at = mesh.Position(vertex);
    CHECK(mesh.SetPosition(vertex, Vec3d(at.x, at.y, height)) == MeshEditStatus::Ok);
    return Done();
}

SoftObjectRef<MaterialBase> MaterialRef(Allocator& allocator, AssetId asset) noexcept {
    SoftObjectRef<MaterialBase> material(allocator);
    material.asset = asset;
    return material;
}

// 바뀐 편집마다 한 번 알리고, 바꾸지 않은 편집은 알리지 않는다. 실패한 편집도 남은 메시에 맞춘다.
TEST(DynamicMeshComponent_EditsAreNoticed) {
    ComponentBench bench;
    REQUIRE(bench.ready);
    uint32 notices = 0;
    ObjectRegistry& objects = bench.world->Objects();
    auto subscribed = objects.TrySubscribe(
        bench.world->Access(), bench.component, NotifyTarget{FieldOf(bench.types, "mesh")},
        FieldChangeDelegate::CreateLambda([&notices](ObjectHandle, Guid) noexcept { ++notices; }));
    REQUIRE(subscribed);
    const auto revision = [&]() noexcept {
        uint64 value = 0;
        bench.Look(
            [&](const DynamicMeshComponent& mesh) noexcept { value = mesh.ContentRevision(); });
        return value;
    };
    const auto bounds = [&]() noexcept {
        ComponentBounds value;
        bench.Look([&](DynamicMeshComponent& mesh) noexcept { value = mesh.Bounds(); });
        return value;
    };
    CHECK(bounds().boxExtent == Vec3d());
    REQUIRE(bench.EditMesh(&BuildRock));
    CHECK(notices == 1 && revision() == 1);
    CHECK(bounds().boxExtent == Vec3d(1.5, 1.0, 0.0) && bounds().origin == Vec3d(1.5, 1.0, 0.0));

    REQUIRE(bench.EditMesh([](DynamicMesh&) noexcept { return Done(); }));
    CHECK(notices == 1 && revision() == 1);
    // 위치만, 속성만 바꾼 편집도 알아챈다.
    REQUIRE(bench.EditMesh([](DynamicMesh& mesh) noexcept { return Raise(mesh, 5, 4.0); }));
    CHECK(notices == 2 && bounds().boxExtent == Vec3d(1.5, 1.0, 2.0));
    REQUIRE(bench.EditMesh([](DynamicMesh& mesh) noexcept {
        CHECK(mesh.Attributes().MaterialIds()->Set(0, 7) == MeshEditStatus::Ok);
        return Done();
    }));
    CHECK(notices == 3 && revision() == 3);
    bench.Look([](const DynamicMeshComponent& mesh) noexcept { CHECK(mesh.NumMaterials() == 8); });

    const Result<void> failed = bench.EditMesh([](DynamicMesh& mesh) noexcept {
        (void)Raise(mesh, 5, 6.0);
        return Result<void>::Failure(ErrorCode::Cancelled);
    });
    CHECK(failed.Error() == ErrorCode::Cancelled);
    CHECK(notices == 4 && bounds().boxExtent.z == 3.0);
    const Result<void> untouched = bench.EditMesh(
        [](DynamicMesh&) noexcept { return Result<void>::Failure(ErrorCode::Cancelled); });
    CHECK(untouched.Error() == ErrorCode::Cancelled && notices == 4);
    REQUIRE(objects.Unsubscribe(bench.world->Access(), subscribed.Value()));
}

// 편집 안의 편집은 거부한다. 끝난 뒤에는 다시 고칠 수 있다.
TEST(DynamicMeshComponent_NestedEditsAreRefused) {
    ComponentBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Edit([&](DynamicMeshComponent& component) noexcept {
        return component.EditMesh([&](DynamicMesh& mesh) noexcept {
            BuildGrid(mesh, 1, 1);
            DynamicMesh other(bench.allocator);
            CHECK(component.SetMesh(Move(other)).Error() == ErrorCode::Busy);
            CHECK(component.EditMesh([](DynamicMesh&) noexcept { return Done(); }).Error() ==
                  ErrorCode::Busy);
            // 편집 중에도 읽을 수 있다.
            CHECK(&component.GetMesh() == &mesh && mesh.TriangleCount() == 2);
            return Done();
        });
    }));
    REQUIRE(bench.EditMesh([](DynamicMesh& mesh) noexcept { return Raise(mesh, 0, 1.0); }));
    CHECK(bench.Copy().TriangleCount() == 2);
}

TEST(DynamicMeshComponent_WholeMeshOperations) {
    ComponentBench bench;
    REQUIRE(bench.ready);
    DynamicMesh rock(bench.allocator);
    REQUIRE(BuildRock(rock));
    DynamicMesh expected(bench.allocator);
    REQUIRE(expected.CopyFrom(rock));

    // World의 allocator와 다르면 복사하고, 같으면 가져간다.
    SystemAllocator elsewhere;
    DynamicMesh foreign(elsewhere);
    REQUIRE(foreign.CopyFrom(rock));
    REQUIRE(bench.Edit(
        [&](DynamicMeshComponent& mesh) noexcept { return mesh.SetMesh(Move(foreign)); }));
    CHECK(IsSameMesh(foreign, expected) && IsSameMesh(bench.Copy(), expected));

    // 기록을 적용하고 되돌리면 번호까지 같다.
    REQUIRE(Raise(rock, 2, 9.0));
    REQUIRE(rock.RemoveTriangle(0) == MeshEditStatus::Ok);
    MeshChange change(bench.allocator);
    REQUIRE(change.Capture(expected, rock));
    REQUIRE(
        bench.Edit([&](DynamicMeshComponent& mesh) noexcept { return mesh.ApplyChange(change); }));
    CHECK(IsSameMesh(bench.Copy(), rock));
    CHECK(bench.Edit([&](DynamicMeshComponent& mesh) noexcept { return mesh.ApplyChange(change); })
              .Error() == ErrorCode::InvalidArgument);
    REQUIRE(
        bench.Edit([&](DynamicMeshComponent& mesh) noexcept { return mesh.RevertChange(change); }));
    CHECK(IsSameMesh(bench.Copy(), expected));

    const Transform transform(Quatd::Identity(), Vec3d(4.0, 0.0, 0.0), Vec3d(2.0, -2.0, 2.0));
    REQUIRE(TransformMesh(expected, transform));
    REQUIRE(bench.Edit(
        [&](DynamicMeshComponent& mesh) noexcept { return mesh.TransformMesh(transform); }));
    CHECK(IsSameMesh(bench.Copy(), expected));
    REQUIRE(InverseTransformMesh(expected, transform));
    REQUIRE(bench.Edit(
        [&](DynamicMeshComponent& mesh) noexcept { return mesh.InverseTransformMesh(transform); }));
    CHECK(IsSameMesh(bench.Copy(), expected));
}

// 재정의한 슬롯과 메시가 쓰는 번호 가운데 큰 쪽까지가 슬롯이다.
TEST(DynamicMeshComponent_MaterialSlots) {
    ComponentBench bench;
    REQUIRE(bench.ready);
    Array<SoftObjectRef<MaterialBase>> materials(bench.allocator);
    for (const AssetId asset :
         {RedMaterial, BlueMaterial, RedMaterial, BlueMaterial, RedMaterial, BlueMaterial}) {
        REQUIRE(materials.TryPushBack(MaterialRef(bench.allocator, asset)));
    }

    REQUIRE(bench.Edit([&](DynamicMeshComponent& mesh) noexcept {
        CHECK(mesh.NumMaterials() == 0);
        return mesh.ConfigureMaterials(materials.View());
    }));
    REQUIRE(bench.EditMesh(&BuildRock));
    bench.Look([&](DynamicMeshComponent& mesh) noexcept {
        CHECK(mesh.NumMaterials() == 6 && mesh.RenderMaterial(5) == SceneMaterialRef(BlueMaterial));
        // 메시는 0번과 3번을 쓴다.
        CHECK(mesh.FitMaterialSlots());
        CHECK(mesh.NumOverrideMaterials() == 4 && mesh.NumMaterials() == 4);
        CHECK(mesh.RenderMaterial(3) == SceneMaterialRef(BlueMaterial) &&
              mesh.RenderMaterial(4).IsNull());
        // 짧은 목록은 뒤 슬롯을 없앤다. 메시가 쓰는 번호는 그대로 센다.
        CHECK(mesh.ConfigureMaterials(materials.View().Left(2)));
        CHECK(mesh.NumOverrideMaterials() == 2 && mesh.NumMaterials() == 4);
        CHECK(mesh.FitMaterialSlots() && mesh.NumOverrideMaterials() == 2);
    });

    // 빈 메시도 슬롯 하나는 남긴다.
    REQUIRE(bench.Edit([&](DynamicMeshComponent& mesh) noexcept {
        return mesh.SetMesh(DynamicMesh(bench.allocator));
    }));
    bench.Look([](DynamicMeshComponent& mesh) noexcept {
        CHECK(mesh.FitMaterialSlots());
        CHECK(mesh.NumOverrideMaterials() == 1 && mesh.NumMaterials() == 1);
    });
}

// 1 MiB보다 큰 메시는 조각으로 나눠 담는다. 조각이 빠지거나 바뀌면 읽지 않는다.
TEST(DynamicMeshBlocks_LargeMeshesAreSplit) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 100, 100);
    REQUIRE(ComputeVertexNormals(mesh));
    Array<uint8> bytes(allocator);
    REQUIRE(WriteDynamicMesh(mesh, bytes));
    Array<DynamicMeshBlock> blocks(allocator);
    REQUIRE(detail::WriteMeshBlocks(mesh, blocks));
    const usize full = DynamicMeshBlock::MaxBytes;
    REQUIRE(bytes.Size() > full);
    REQUIRE(blocks.Size() == (bytes.Size() - 1) / full + 1);
    for (usize index = 0; index < blocks.Size(); ++index) {
        const Span<const uint8> part = blocks[index].bytes.View();
        const usize left = bytes.Size() - index * full;
        REQUIRE(part.Size() == (left < full ? left : full));
        CHECK(platform::MemoryEquals(part.Data(), bytes.Data() + index * full, part.Size()));
    }

    DynamicMesh read(allocator);
    REQUIRE(detail::ReadMeshBlocks(blocks.View(), read));
    CHECK(IsSameMesh(read, mesh));

    DynamicMesh kept(allocator);
    BuildGrid(kept, 1, 1);
    const Span<const DynamicMeshBlock> all = blocks.View();
    CHECK(detail::ReadMeshBlocks(all.Left(all.Size() - 1), kept).Error() == ErrorCode::CorruptData);
    CHECK(kept.TriangleCount() == 2);
    REQUIRE(detail::ReadMeshBlocks({}, kept));
    CHECK(kept.VertexCount() == 0);

    // 작은 메시는 한 조각이고, 앞 조각을 남기지 않는다.
    REQUIRE(detail::WriteMeshBlocks(kept, blocks));
    REQUIRE(blocks.Size() == 1);
    REQUIRE(detail::ReadMeshBlocks(blocks.View(), read));
    CHECK(read.VertexCount() == 0);
}

TEST(DynamicMeshBlocks_OutOfMemoryChangesNothing) {
    SystemAllocator system;
    DynamicMesh mesh(system);
    BuildGrid(mesh, 100, 100);
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt < 64; ++attempt) {
        rocks::test::NFailAllocator failing(system);
        Array<DynamicMeshBlock> blocks(failing);
        REQUIRE(blocks.TryPushBack(DynamicMeshBlock(failing)));
        failing.FailOnAttempt(attempt);
        const Result<void> written = detail::WriteMeshBlocks(mesh, blocks);
        failing.DisableFailure();
        if (written) {
            CHECK(blocks.Size() > 1);
            break;
        }

        ++failures;
        CHECK(written.Error() == ErrorCode::OutOfMemory);
        CHECK(blocks.Size() == 1 && blocks[0].bytes.IsEmpty());
    }

    CHECK(failures >= 3);
}

#if ROCKS_WITH_EDITOR_DATA
ObjectHandle FindMesh(World& world, ObjectHandle level) noexcept {
    ObjectHandle found;
    CHECK(world.With<Level>(level, [&](Level& loaded) noexcept {
        for (const ObjectHandle actor : loaded.Actors()) {
            (void)world.With<Actor>(actor, [&](Actor& owner) noexcept {
                for (const ObjectHandle candidate : owner.Components()) {
                    if (world.With<DynamicMeshComponent>(candidate,
                                                         [](DynamicMeshComponent&) noexcept {})) {
                        found = candidate;
                    }
                }
            });
        }
    }));
    return found;
}

// source의 레벨을 저장해 target에 읽는다. target.component가 읽은 컴포넌트다.
bool CopyLevel(ComponentBench& source, ComponentBench& target) noexcept {
    SystemAllocator allocator;
    World& from = *source.world;
    if (!from.NotifyLevelSaving(source.level)) {
        return false;
    }

    auto bytes = SaveObjectGraph(allocator, from.Objects(), from.Access(), source.level);
    World& world = *target.world;
    auto permit = world.BeginExternalCreation();
    if (!bytes || !permit) {
        return false;
    }

    ObjectGraphLoadOptions load;
    load.worldOnlyCreationKey = permit.Value().CreationKey();
    auto root = LoadObjectGraph(allocator, world.Objects(), target.types, world.Access(),
                                bytes.Value().View(), load);
    if (!root) {
        return false;
    }

    auto adopted = world.AdoptLevel(Move(root.Value()), LevelAdoptOptions{});
    permit.Value().Release();
    if (!adopted) {
        return false;
    }

    target.component = FindMesh(world, adopted.Value().level);
    return !target.component.IsNull();
}

// 저장하고 읽은 World의 메시는 번호까지 같고, 앞서 만든 기록을 적용할 수 있다. 설정도 남는다.
TEST(DynamicMeshComponent_SaveRoundTrip) {
    ComponentBench source(WorldKind::Editor);
    REQUIRE(source.ready);
    REQUIRE(source.EditMesh(&BuildRock));
    source.Look([](DynamicMeshComponent& mesh) noexcept {
        mesh.SetTangents(DynamicMeshTangentMode::Computed);
        mesh.SetFlatShading(true);
        mesh.SetTwoSided(true);
        mesh.SetColorOverride(DynamicMeshColorMode::Constant);
        mesh.SetConstantColor(Color(1, 2, 3));
        mesh.SetVertexColorSpace(DynamicMeshVertexColorSpace::LinearToSrgb);
    });
    const DynamicMesh rock = source.Copy();
    DynamicMesh dug(source.allocator);
    REQUIRE(dug.CopyFrom(rock));
    REQUIRE(dug.RemoveTriangle(6) == MeshEditStatus::Ok);
    MeshChange change(source.allocator);
    REQUIRE(change.Capture(rock, dug));

    ComponentBench target;
    REQUIRE(target.ready && CopyLevel(source, target));
    CHECK(IsSameMesh(target.Copy(), rock));
    target.Look([](DynamicMeshComponent& mesh) noexcept {
        CHECK(mesh.Bounds().boxExtent == Vec3d(1.5, 1.0, 0.0));
        CHECK(mesh.NumMaterials() == 4);
        CHECK(mesh.Tangents() == DynamicMeshTangentMode::Computed && mesh.UsesFlatShading() &&
              mesh.IsTwoSided() && mesh.ColorOverride() == DynamicMeshColorMode::Constant &&
              mesh.ConstantColor() == Color(1, 2, 3) &&
              mesh.VertexColorSpace() == DynamicMeshVertexColorSpace::LinearToSrgb);
    });
    REQUIRE(
        target.Edit([&](DynamicMeshComponent& mesh) noexcept { return mesh.ApplyChange(change); }));
    CHECK(IsSameMesh(target.Copy(), dug));
}

// 되돌리기는 편집 함수를 거치지 않는다. 메시, 경계, 슬롯 수가 되돌린 값을 따른다.
TEST(DynamicMeshComponent_UndoRestoresTheMesh) {
    ComponentBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.EditMesh(&BuildRock));
    const DynamicMesh rock = bench.Copy();
    const Guid fields[] = {FieldOf(bench.types, "mesh")};
    World& world = *bench.world;
    DetachedValue before(world.Objects().ObjectAllocator());
    REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), bench.component, fields[0], before));
    REQUIRE(bench.EditMesh([](DynamicMesh& mesh) noexcept {
        CHECK(mesh.Attributes().MaterialIds()->Set(0, 9) == MeshEditStatus::Ok);
        return Raise(mesh, 1, 50.0);
    }));

    DetachedValue* const boxes[] = {&before};
    const UndoTarget targets[] = {
        {bench.component, Span<const Guid>(fields), Span<DetachedValue* const>(boxes)}};
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(targets)));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(IsSameMesh(bench.Copy(), rock));
    bench.Look([](DynamicMeshComponent& mesh) noexcept {
        CHECK(mesh.Bounds().boxExtent == Vec3d(1.5, 1.0, 0.0) && mesh.NumMaterials() == 4);
        CHECK(mesh.ContentRevision() == 3);
    });
    // 되돌린 메시를 이어서 고친다.
    REQUIRE(bench.EditMesh([](DynamicMesh& mesh) noexcept { return Raise(mesh, 1, 2.0); }));
    CHECK(bench.Copy().Position(1).z == 2.0);
}

// 저장하지 않는 컴포넌트는 그리는 메시만 갖는다. 다시 켜면 지금 메시가 저장 값이 된다.
TEST(DynamicMeshComponent_CanKeepTheMeshOutOfStorage) {
    ComponentBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.EditMesh(&BuildRock));
    World& world = *bench.world;
    const Guid field = FieldOf(bench.types, "mesh");
    uint32 notices = 0;
    auto subscribed = world.Objects().TrySubscribe(
        world.Access(), bench.component, NotifyTarget{field},
        FieldChangeDelegate::CreateLambda([&notices](ObjectHandle, Guid) noexcept { ++notices; }));
    REQUIRE(subscribed);

    REQUIRE(bench.Edit([](DynamicMeshComponent& mesh) noexcept {
        CHECK(mesh.StoresMesh());
        return mesh.SetStoresMesh(false);
    }));
    CHECK(notices == 1 && bench.Copy().TriangleCount() == 11);
    REQUIRE(bench.EditMesh([](DynamicMesh& mesh) noexcept { return Raise(mesh, 5, 4.0); }));
    CHECK(notices == 1);
    bench.Look([](DynamicMeshComponent& mesh) noexcept {
        CHECK(mesh.Bounds().boxExtent == Vec3d(1.5, 1.0, 2.0) && mesh.ContentRevision() == 2);
    });
    REQUIRE(bench.Edit([](DynamicMeshComponent& component) noexcept {
        return component.EditMesh([&](DynamicMesh&) noexcept {
            CHECK(component.SetStoresMesh(true).Error() == ErrorCode::Busy);
            return Done();
        });
    }));

    const auto restore = [&](DetachedValue& value) noexcept -> Result<void> {
        DetachedValue* const boxes[] = {&value};
        const UndoTarget targets[] = {
            {bench.component, Span<const Guid>(&field, 1), Span<DetachedValue* const>(boxes)}};
        auto applied = ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(targets));
        return applied ? Done() : Result<void>::Failure(applied.Error());
    };
    DetachedValue empty(world.Objects().ObjectAllocator());
    REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), bench.component, field, empty));
    REQUIRE(
        bench.Edit([](DynamicMeshComponent& mesh) noexcept { return mesh.SetStoresMesh(true); }));
    DetachedValue full(world.Objects().ObjectAllocator());
    REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), bench.component, field, full));
    REQUIRE(restore(empty));
    CHECK(bench.Copy().TriangleCount() == 0);
    REQUIRE(restore(full));
    CHECK(bench.Copy().TriangleCount() == 11 && bench.Copy().Position(5).z == 4.0);
}

// 깨진 저장 값은 한 번 알리고 빈 메시로 다룬다. 다시 채울 수 있다.
TEST(DynamicMeshComponent_CorruptStorageIsEmpty) {
    ErrorLogs logs;
    ComponentBench bench;
    REQUIRE(logs.ready && bench.ready);
    REQUIRE(bench.EditMesh(&BuildRock));
    const uint32 before = logs.Count();
    World& world = *bench.world;
    {
        auto lease = bench.types.Acquire(ObjectTypeIdOf<DynamicMeshComponent>());
        PropertyPathBuffer path;
        REQUIRE(lease && ParsePropertyPath(lease.Value(), "mesh[0].bytes[0]", path));
        FieldValue value(bench.allocator);
        value.kind = ValueKind::UInt8;
        value.unsignedInteger = 0xFF;
        REQUIRE(PathWrite(world.Objects(), world.Access(), bench.component, path.View(), value));
    }

    bench.Look([](DynamicMeshComponent& mesh) noexcept {
        CHECK(mesh.GetMesh().VertexCount() == 0 && mesh.NumMaterials() == 0);
        CHECK(mesh.Bounds().boxExtent == Vec3d());
    });
    CHECK(logs.Count() == before + 1);
    // 비어 보이는 메시를 기준으로 슬롯을 없애지 않는다.
    CHECK(bench.Edit([](DynamicMeshComponent& mesh) noexcept { return mesh.FitMaterialSlots(); })
              .Error() == ErrorCode::CorruptData);
    REQUIRE(bench.EditMesh(&BuildRock));
    CHECK(bench.Copy().TriangleCount() == 11 && logs.Count() == before + 1);
    CHECK(bench.Edit([](DynamicMeshComponent& mesh) noexcept { return mesh.FitMaterialSlots(); }));
}

// 저장 값을 만들지 못했으면 아무것도 바꾸지 않은 편집도 다시 만들어 본다.
TEST(DynamicMeshComponent_EmptyEditsRetryTheStorage) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ErrorLogs logs;
    ComponentBench bench(WorldKind::Editor, &failing);
    REQUIRE(logs.ready && bench.ready && bench.EditMesh(&BuildRock));
    failing.FailFromAttempt(1);
    CHECK(bench.EditMesh([](DynamicMesh& mesh) noexcept { return Raise(mesh, 5, 8.0); }));
    failing.DisableFailure();
    uint64 revision = 0;
    bench.Look([&](DynamicMeshComponent& mesh) noexcept { revision = mesh.ContentRevision(); });
    REQUIRE(bench.EditMesh([](DynamicMesh&) noexcept { return Result<void>::Success(); }));
    bench.Look(
        [&](DynamicMeshComponent& mesh) noexcept { CHECK(mesh.ContentRevision() == revision); });

    // 필드에 든 값을 복제로 읽는다. 레벨 저장의 다시 쓰기를 거치지 않는다.
    World& world = *bench.world;
    DetachedValue stored(world.Objects().ObjectAllocator());
    const Guid field = FieldOf(bench.types, "mesh");
    REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), bench.component, field, stored));
    REQUIRE(bench.EditMesh([](DynamicMesh& mesh) noexcept { return Raise(mesh, 5, 1.0); }));
    DetachedValue* const boxes[] = {&stored};
    const UndoTarget targets[] = {
        {bench.component, Span<const Guid>(&field, 1), Span<DetachedValue* const>(boxes)}};
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(targets)));
    CHECK(bench.Copy().Position(5).z == 8.0);
    bench.world.Reset();
}

// 저장 값을 읽을 메모리가 없으면 비어 보이지만, 다음 편집이 읽고 경계까지 맞춘다.
TEST(DynamicMeshComponent_RecoversWhenMemoryReturns) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ErrorLogs logs;
    ComponentBench bench(WorldKind::Editor, &failing);
    REQUIRE(logs.ready && bench.ready && bench.EditMesh(&BuildRock));
    const uint32 before = logs.Count();
    World& world = *bench.world;
    const Guid field = FieldOf(bench.types, "mesh");
    DetachedValue stored(world.Objects().ObjectAllocator());
    REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), bench.component, field, stored));
    DetachedValue* const boxes[] = {&stored};
    const UndoTarget targets[] = {
        {bench.component, Span<const Guid>(&field, 1), Span<DetachedValue* const>(boxes)}};
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(targets)));
    failing.FailFromAttempt(1);
    bench.Look([](DynamicMeshComponent& mesh) noexcept {
        CHECK(mesh.GetMesh().VertexCount() == 0 && mesh.Bounds().boxExtent == Vec3d());
        CHECK(mesh.FitMaterialSlots().Error() == ErrorCode::OutOfMemory);
        CHECK(
            mesh.EditMesh([](DynamicMesh&) noexcept { return Result<void>::Success(); }).Error() ==
            ErrorCode::OutOfMemory);
    });
    failing.DisableFailure();
    CHECK(logs.Count() == before + 1);
    REQUIRE(bench.EditMesh([](DynamicMesh&) noexcept { return Result<void>::Success(); }));
    bench.Look([](DynamicMeshComponent& mesh) noexcept {
        CHECK(mesh.GetMesh().VertexCount() == 12);
        CHECK(mesh.Bounds().boxExtent == Vec3d(1.5, 1.0, 0.0));
    });
    bench.world.Reset();
}

// 저장 값을 만들지 못해도 편집은 남고, 레벨을 저장하기 앞에서 다시 만든다.
TEST(DynamicMeshComponent_StorageIsWrittenAgainBeforeSaving) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ErrorLogs logs;
    ComponentBench bench(WorldKind::Editor, &failing);
    REQUIRE(logs.ready && bench.ready);
    REQUIRE(bench.EditMesh(&BuildRock));
    const uint32 before = logs.Count();
    failing.FailFromAttempt(1);
    // 층을 바꾸지 않는 편집은 할당하지 않는다. 처음 실패하는 것이 저장 값이다.
    CHECK(bench.EditMesh([](DynamicMesh& mesh) noexcept { return Raise(mesh, 5, 8.0); }));
    CHECK(bench.EditMesh([](DynamicMesh& mesh) noexcept { return Raise(mesh, 6, 9.0); }));
    // 저장 값의 실패는 한 번 알린다.
    CHECK(logs.Count() == before + 1);
    // World가 레벨의 목록을 만드는 할당 뒤부터 실패시켜 컴포넌트의 실패에 닿는다. 나머지 하나는
    // 거부한 레벨 저장이다.
    for (uint32 attempt = 1; attempt < 20 && logs.Count() == before + 1; ++attempt) {
        failing.FailFromAttempt(attempt);
        const bool refused = !bench.world->NotifyLevelSaving(bench.level);
        failing.DisableFailure();
        REQUIRE(refused);
    }

    CHECK(logs.Count() == before + 2);
    CHECK(bench.Copy().Position(6).z == 9.0);

    ComponentBench target;
    REQUIRE(target.ready && CopyLevel(bench, target));
    const DynamicMesh read = target.Copy();
    CHECK(read.VertexCount() == 12 && read.Position(5).z == 8.0 && read.Position(6).z == 9.0);
    bench.world.Reset();
}
#endif

} // namespace dynamic_mesh_component_tests_file
