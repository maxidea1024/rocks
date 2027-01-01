#include "../../../Runtime/MeshSource/Tests/MeshSourceTestSupport.h"

#include <AssetRuntime/AssetBoundsExtension.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <MeshTools/MeshAssemblyBuilder.h>
#include <MeshTools/MeshTypeHooks.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <MeshTools/StaticMeshSourceBounds.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectRegistryOptions.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 메시 원본에서 지역 bounds를 구하는 확장 시험이다(Docs/Design/WorldStreaming 2.5.1절): 빌드 크기,
// bounds 확장, 구운 원본, 원본 없음, 스킨 메시, 할당 실패. 원본은 XY 100 × 100 사각형이다.
namespace mesh_source_bounds_tests_file {

using namespace rocks;

namespace {

constexpr double QuadSize = 100.0;
constexpr usize MaxFailedAllocations = 4096;

// 편집용 패키지의 저장하지 않은 bulk다.
class MemoryStore final : public PackageBulkStore {
public:
    explicit MemoryStore(Allocator& allocator) noexcept : source(allocator) {
    }

    Result<Span<const uint8>> Read(const BulkDataRef& ref, AssetDiagnostic*) noexcept override {
        return source.ReadBulk(ref);
    }

    MemoryBulkSource source;
};

struct SourceBoundsScene {
    SourceBoundsScene() noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          table(allocator, types), tokens(allocator) {
        ready = RegisterMeshTypes(registration).IsOk() && names.Initialize().IsOk();
        RegistryOptions options;
        options.names = &names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{0x4d534244ull, 1}, options);
        if (made) {
            registry = Move(made.Value());
        }

        ready = ready && registry.Get() != nullptr &&
                RegisterMeshTypeHooks(nullptr, table, tokens).IsOk() && MakePackage();
    }

    ~SourceBoundsScene() noexcept {
        tokens.Clear();
        package.Reset();
        registry.Reset();
        CHECK(registration.Unregister());
    }

    ObjectAccessContext Access() const noexcept {
        return registry->OwnerAccess();
    }

    bool MakePackage() noexcept {
        auto made =
            NewPackage(*registry, Access(), AssetId{Guid{0x4d534244ull, 1}}, PackageKind::Editor);
        auto memory = UniquePtr<MemoryStore>::TryMake(allocator, allocator);
        if (!made || !memory) {
            return false;
        }

        package = Move(made.Value());
        store = memory.Value().Get();
        UniquePtr<PackageBulkStore> attached(Move(memory.Value()));
        auto borrowed = registry->ResolveForWrite<Package>(Access(), package.Handle());
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        return value && AttachBulkStore(*value.Value(), attached).IsOk();
    }

    template <class T>
    ObjectHandle Make(StringView name) noexcept {
        auto created = registry->NewObject<T>(Access(), TypeIdOf<T>(), package.Handle(), name);
        return created ? created.Value().Handle() : ObjectHandle{};
    }

    template <class T, class Fn>
    bool Edit(ObjectHandle mesh, Fn&& fn) noexcept {
        auto borrowed = registry->ResolveForWrite<T>(Access(), mesh);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        return value && fn(*value.Value());
    }

    // 사각형의 위치에 scale을 곱해 data에 담는다.
    bool StoreQuad(float scale, MeshSourceData& data) noexcept {
        MeshSource quad(allocator);
        if (!mesh_source_test::BuildQuad(quad)) {
            return false;
        }

        for (Vec3& position : quad.Positions()) {
            position = position * scale;
        }

        return quad.Store(store->source, names, data).IsOk();
    }

    template <class T>
    Result<bool> Read(Allocator& used, ObjectHandle mesh, Box<double>& box) noexcept {
        const auto* hook = static_cast<const AssetBoundsHook*>(
            table.FindExtension(TypeIdOf<T>(), AssetBoundsExtension));
        return hook != nullptr ? hook->read(used, *registry, Access(), mesh, box)
                               : Result<bool>::Failure(ErrorCode::NotFound);
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    UniquePtr<ObjectRegistry> registry;
    AssetTypeHookTable table;
    Array<AssetTypeHookRegistration> tokens;
    RootRef<Package> package;
    MemoryStore* store = nullptr;
    bool ready = false;
};

bool SameBox(const Box<double>& box, const Vec3d& min, const Vec3d& max) noexcept {
    return box.min == min && box.max == max;
}

} // namespace

TEST(MeshSourceBounds_StaticMesh) {
    SourceBoundsScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle mesh = scene.Make<StaticMesh>("Static");
    REQUIRE(!mesh.IsNull());
    Box<double> box;
    auto empty = scene.Read<StaticMesh>(scene.allocator, mesh, box);
    CHECK(empty && !empty.Value());

    REQUIRE(scene.Edit<StaticMesh>(mesh, [&](StaticMesh& value) noexcept {
        StaticMeshSourceLod lod(scene.allocator);
        lod.hasSource = true;
        return scene.StoreQuad(1.0f, lod.source) && value.sourceLods.TryPushBack(Move(lod)).IsOk();
    }));
    auto read = scene.Read<StaticMesh>(scene.allocator, mesh, box);
    REQUIRE(read && read.Value());
    CHECK(SameBox(box, Vec3d(0.0, 0.0, 0.0), Vec3d(QuadSize, QuadSize, 0.0)));

    // 음수 크기는 뒤집힌 상자를 바로잡는다. 확장은 크기를 곱한 뒤에 더한다.
    REQUIRE(scene.Edit<StaticMesh>(mesh, [](StaticMesh& value) noexcept {
        value.sourceLods[0].build.buildScale = Vec3d(2.0, -1.0, 3.0);
        value.positiveBoundsExtension = Vec3d(1.0, 2.0, 3.0);
        value.negativeBoundsExtension = Vec3d(4.0, 5.0, 6.0);
        return true;
    }));
    read = scene.Read<StaticMesh>(scene.allocator, mesh, box);
    REQUIRE(read && read.Value());
    CHECK(SameBox(box, Vec3d(-4.0, -QuadSize - 5.0, -6.0), Vec3d(2.0 * QuadSize + 1.0, 2.0, 3.0)));
}

// 다른 에셋의 확장이 부르는 함수는 정적 메시의 확장과 같은 상자를 주고, 정적 메시가 아니면
// 실패한다.
TEST(MeshSourceBounds_ReadForOtherAssets) {
    SourceBoundsScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle mesh = scene.Make<StaticMesh>("Static");
    const ObjectHandle skinned = scene.Make<SkeletalMesh>("Skinned");
    REQUIRE(!mesh.IsNull() && !skinned.IsNull());
    const auto read = [&scene](ObjectHandle object, Box<double>& box) noexcept {
        return ReadStaticMeshSourceBounds(scene.allocator, *scene.registry, scene.Access(), object,
                                          box);
    };
    Box<double> box;
    auto empty = read(mesh, box);
    CHECK(empty && !empty.Value());
    REQUIRE(scene.Edit<StaticMesh>(mesh, [&](StaticMesh& value) noexcept {
        StaticMeshSourceLod lod(scene.allocator);
        lod.hasSource = true;
        value.positiveBoundsExtension = Vec3d(1.0, 2.0, 3.0);
        return scene.StoreQuad(1.0f, lod.source) && value.sourceLods.TryPushBack(Move(lod)).IsOk();
    }));
    auto found = read(mesh, box);
    REQUIRE(found && found.Value());
    CHECK(SameBox(box, Vec3d(0.0, 0.0, 0.0), Vec3d(QuadSize + 1.0, QuadSize + 2.0, 3.0)));
    CHECK(!read(skinned, box) && !read(ObjectHandle{}, box));
}

// 교환으로 구운 LOD는 구운 원본을 쓰고 빌드 크기를 다시 곱하지 않는다(쿠킹과 같다).
TEST(MeshSourceBounds_BakedStaticMesh) {
    constexpr float bakedScale = 4.0f;
    SourceBoundsScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle mesh = scene.Make<StaticMesh>("Baked");
    REQUIRE(!mesh.IsNull() && scene.Edit<StaticMesh>(mesh, [&](StaticMesh& value) noexcept {
        StaticMeshSourceLod lod(scene.allocator);
        lod.hasBakedSource = true;
        lod.build.buildScale = Vec3d(2.0, 2.0, 2.0);
        return scene.StoreQuad(bakedScale, lod.bakedSource) &&
               value.sourceLods.TryPushBack(Move(lod)).IsOk();
    }));
    Box<double> box;
    auto read = scene.Read<StaticMesh>(scene.allocator, mesh, box);
    REQUIRE(read && read.Value());
    CHECK(SameBox(box, Vec3d(0.0, 0.0, 0.0),
                  Vec3d(QuadSize * bakedScale, QuadSize * bakedScale, 0.0)));
}

// 조립 메시는 바탕과, 놓은 자리마다의 부품 상자를 감싼다. 바탕이 없거나 부품이 조립 메시여도 된다.
TEST(MeshSourceBounds_AssembledStaticMesh) {
    SourceBoundsScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle leaf = scene.Make<StaticMesh>("Leaf");
    const ObjectHandle branch = scene.Make<StaticMesh>("Branch");
    const ObjectHandle tree = scene.Make<StaticMesh>("Tree");
    REQUIRE(!leaf.IsNull() && !branch.IsNull() && !tree.IsNull());
    const auto fill = [&](StaticMesh& value) noexcept {
        StaticMeshSourceLod lod(scene.allocator);
        lod.hasSource = true;
        return scene.StoreQuad(1.0f, lod.source) && value.sourceLods.TryPushBack(Move(lod)).IsOk();
    };
    REQUIRE(scene.Edit<StaticMesh>(leaf, fill) && scene.Edit<StaticMesh>(tree, fill));
    const auto attach = [&](ObjectHandle owner, ObjectHandle part, const Vec3d& place,
                            double scale) noexcept {
        MeshAssemblyBuilder builder(*scene.registry, scene.Access(), owner);
        Transform transform;
        transform.translation = place;
        transform.scale = Vec3d(scale, scale, scale);
        auto number = builder.AddPart(part, MeshAssemblySlotMerge::SameIndex);
        return number && builder.AddAttachment(number.Value(), transform).IsOk();
    };
    REQUIRE(attach(branch, leaf, Vec3d(0.0, 0.0, 50.0), 1.0));
    Box<double> box;
    auto read = scene.Read<StaticMesh>(scene.allocator, branch, box);
    REQUIRE(read && read.Value());
    CHECK(SameBox(box, Vec3d(0.0, 0.0, 50.0), Vec3d(QuadSize, QuadSize, 50.0)));

    REQUIRE(attach(tree, branch, Vec3d(1000.0, 0.0, 0.0), 2.0) &&
            attach(tree, leaf, Vec3d(0.0, -500.0, 0.0), 1.0) &&
            attach(tree, branch, Vec3d(0.0, 0.0, 0.0), -1.0));
    read = scene.Read<StaticMesh>(scene.allocator, tree, box);
    REQUIRE(read && read.Value());
    CHECK(SameBox(box, Vec3d(-QuadSize, -500.0, -50.0),
                  Vec3d(1000.0 + 2.0 * QuadSize, 2.0 * QuadSize, 100.0)));

    // 자신을 담으면 끝나지 않으므로 오류다.
    REQUIRE(attach(branch, tree, Vec3d(0.0, 0.0, 0.0), 1.0));
    CHECK(!scene.Read<StaticMesh>(scene.allocator, tree, box));
}

TEST(MeshSourceBounds_SkeletalMesh) {
    SourceBoundsScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle mesh = scene.Make<SkeletalMesh>("Skinned");
    REQUIRE(!mesh.IsNull());
    Box<double> box;
    auto empty = scene.Read<SkeletalMesh>(scene.allocator, mesh, box);
    CHECK(empty && !empty.Value());
    REQUIRE(scene.Edit<SkeletalMesh>(mesh, [&](SkeletalMesh& value) noexcept {
        SkeletalMeshSourceLod lod(scene.allocator);
        lod.hasSource = true;
        value.negativeBoundsExtension = Vec3d(10.0, 0.0, 0.0);
        return scene.StoreQuad(1.0f, lod.source) && value.sourceLods.TryPushBack(Move(lod)).IsOk();
    }));
    auto read = scene.Read<SkeletalMesh>(scene.allocator, mesh, box);
    REQUIRE(read && read.Value());
    CHECK(SameBox(box, Vec3d(-10.0, 0.0, 0.0), Vec3d(QuadSize, QuadSize, 0.0)));
}

// 스킨 조립 메시는 바탕과 부품을 감싼다. BoneRelative면 본의 bind pose에서 놓는다. 부품은 정적
// 메시도 스킨 메시도 된다. 바탕은 없어도 된다.
TEST(MeshSourceBounds_AssembledSkeletalMesh) {
    SourceBoundsScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle leaf = scene.Make<StaticMesh>("Leaf");
    const ObjectHandle limb = scene.Make<SkeletalMesh>("Limb");
    const ObjectHandle body = scene.Make<SkeletalMesh>("Body");
    REQUIRE(!leaf.IsNull() && !limb.IsNull() && !body.IsNull());
    const auto fill = [&](auto& value, auto lod) noexcept {
        lod.hasSource = true;
        return scene.StoreQuad(1.0f, lod.source) && value.sourceLods.TryPushBack(Move(lod)).IsOk();
    };
    REQUIRE(scene.Edit<StaticMesh>(leaf, [&](StaticMesh& value) noexcept {
        return fill(value, StaticMeshSourceLod(scene.allocator));
    }) && scene.Edit<SkeletalMesh>(limb, [&](SkeletalMesh& value) noexcept {
        return fill(value, SkeletalMeshSourceLod(scene.allocator));
    }));
    const Name bones[] = {scene.names.TryIntern("root").Value(),
                          scene.names.TryIntern("tip").Value()};
    REQUIRE(scene.Edit<SkeletalMesh>(body, [&](SkeletalMesh& value) noexcept {
        for (uint32 number = 0; number < 2; ++number) {
            BoneInfo bone(scene.allocator);
            bone.name = bones[number];
            bone.parentIndex = number == 0 ? NoParentBone : 0;
            Transform pose;
            pose.translation = Vec3d(0.0, 0.0, number == 0 ? 10.0 : 200.0);
            if (!value.bones.bones.TryPushBack(Move(bone)) ||
                !value.bones.referencePose.TryPushBack(pose)) {
                return false;
            }
        }

        return true;
    }));
    MeshAssemblyBuilder builder(*scene.registry, scene.Access(), body);
    const auto attach = [&](ObjectHandle part, const Vec3d& place, MeshAssemblySpace space,
                            Name name) noexcept {
        Transform transform;
        transform.translation = place;
        MeshAssemblyBone bone;
        bone.name = name;
        auto number = builder.AddPart(part, MeshAssemblySlotMerge::SameIndex);
        return number && builder
                             .AddAttachment(number.Value(), transform, space,
                                            Span<const MeshAssemblyBone>(&bone, 1))
                             .IsOk();
    };
    Box<double> box;
    REQUIRE(attach(limb, Vec3d(5.0, 0.0, 1.0), MeshAssemblySpace::BoneRelative, bones[1]));
    auto read = scene.Read<SkeletalMesh>(scene.allocator, body, box);
    REQUIRE(read && read.Value());
    CHECK(SameBox(box, Vec3d(5.0, 0.0, 211.0), Vec3d(5.0 + QuadSize, QuadSize, 211.0)));

    REQUIRE(attach(leaf, Vec3d(0.0, 300.0, 0.0), MeshAssemblySpace::Local, bones[1]) &&
            scene.Edit<SkeletalMesh>(body, [&](SkeletalMesh& value) noexcept {
                return fill(value, SkeletalMeshSourceLod(scene.allocator));
            }));
    read = scene.Read<SkeletalMesh>(scene.allocator, body, box);
    REQUIRE(read && read.Value());
    CHECK(SameBox(box, Vec3d(0.0, 0.0, 0.0), Vec3d(5.0 + QuadSize, 300.0 + QuadSize, 211.0)));
}

// 쿠킹이 버리는 정점(삼각형이 쓰지 않는 정점, 퇴화 삼각형)은 상자에 들지 않는다. 같은 원본을 실제로
// 빌드한 상자와 같다.
TEST(MeshSourceBounds_MatchesBuiltMesh) {
    SourceBoundsScene scene;
    REQUIRE(scene.ready);
    MeshSource source(scene.allocator);
    REQUIRE(mesh_source_test::BuildSharedMesh(source));
    const uint32 shared = source.Count(MeshElement::Vertex);
    REQUIRE(source.AddVertex(Vec3(9000.0f, -9000.0f, 9000.0f)));
    REQUIRE(source.Count(MeshElement::Vertex) == shared + 1);

    StaticMeshBuildInput input;
    input.source = &source;
    input.settings.buildScale = Vec3d(0.3, 0.7, 1.0);
    input.settings.generateLightmapUVs = false;
    input.positiveBoundsExtension = Vec3d(1.0, 2.0, 3.0);
    StaticMeshBuildResult built(scene.allocator);
    REQUIRE(BuildStaticMeshLod(input, built));

    const ObjectHandle mesh = scene.Make<StaticMesh>("Loose");
    REQUIRE(!mesh.IsNull() && scene.Edit<StaticMesh>(mesh, [&](StaticMesh& value) noexcept {
        StaticMeshSourceLod lod(scene.allocator);
        lod.hasSource = true;
        lod.build = input.settings;
        value.positiveBoundsExtension = input.positiveBoundsExtension;
        return source.Store(scene.store->source, scene.names, lod.source).IsOk() &&
               value.sourceLods.TryPushBack(Move(lod)).IsOk();
    }));
    Box<double> box;
    auto read = scene.Read<StaticMesh>(scene.allocator, mesh, box);
    REQUIRE(read && read.Value());
    CHECK(SameBox(box, built.bounds.boxMin, built.bounds.boxMax));
}

// 원본 없는 첫 LOD는 쿠킹처럼 건너뛰고 다음 LOD를 쓴다.
TEST(MeshSourceBounds_SkeletalMeshSkipsEmptyLod) {
    constexpr float secondScale = 0.5f;
    SourceBoundsScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle mesh = scene.Make<SkeletalMesh>("Skipped");
    REQUIRE(!mesh.IsNull() && scene.Edit<SkeletalMesh>(mesh, [&](SkeletalMesh& value) noexcept {
        SkeletalMeshSourceLod second(scene.allocator);
        second.hasSource = true;
        // 기본 축소 설정은 LOD 0을 줄인다. 끄면 제 원본을 빌드한다.
        second.reduction.percentTriangles = 1.0f;
        second.reduction.percentVertices = 1.0f;
        return value.sourceLods.TryPushBack(SkeletalMeshSourceLod(scene.allocator)).IsOk() &&
               scene.StoreQuad(secondScale, second.source) &&
               value.sourceLods.TryPushBack(Move(second)).IsOk();
    }));
    Box<double> box;
    auto read = scene.Read<SkeletalMesh>(scene.allocator, mesh, box);
    REQUIRE(read && read.Value());
    CHECK(SameBox(box, Vec3d(0.0, 0.0, 0.0),
                  Vec3d(QuadSize * secondScale, QuadSize * secondScale, 0.0)));
}

// 할당이 하나라도 실패하면 OutOfMemory이고, 다시 읽으면 성공한다.
TEST(MeshSourceBounds_AllocationFailures) {
    SourceBoundsScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle mesh = scene.Make<StaticMesh>("Static");
    REQUIRE(!mesh.IsNull() && scene.Edit<StaticMesh>(mesh, [&](StaticMesh& value) noexcept {
        StaticMeshSourceLod lod(scene.allocator);
        lod.hasSource = true;
        return scene.StoreQuad(1.0f, lod.source) && value.sourceLods.TryPushBack(Move(lod)).IsOk();
    }));
    test::NFailAllocator failing(scene.allocator);
    bool finished = false;
    for (usize fail = 1; fail <= MaxFailedAllocations && !finished; ++fail) {
        failing.FailOnAttempt(fail);
        Box<double> box;
        auto read = scene.Read<StaticMesh>(failing, mesh, box);
        finished = read.IsOk();
        CHECK(finished || read.Error() == ErrorCode::OutOfMemory);
        CHECK(!finished || (fail > 1 && read.Value()));
    }

    CHECK(finished);
}

} // namespace mesh_source_bounds_tests_file
