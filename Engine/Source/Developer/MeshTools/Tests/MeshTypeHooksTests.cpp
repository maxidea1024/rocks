#include <Animation/Skeleton.generated.h>
#include <AnimationTools/AnimationNameEditing.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/Package.generated.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMeshLodSettings.generated.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <MeshTools/MeshTypeHooks.h>
#include <MeshTools/MorphTargetEditing.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectRegistryOptions.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>

// 메시 정점 입력 태그 hook 시험이다(Docs/Design/MeshAnimationAssets 5.6절 MA8): 정적 메시 태그,
// 스킨 메시(morph 없음·Morph-만·MorphNormal-만·baked에만·쓰지 않는 원본의 morph는 무시), 부모 hook
// 연쇄, 이름 pool 없는 Registry, 다시 등록 AlreadyExists.
using namespace rocks;
namespace mesh_type_hooks_tests_file {

namespace {

AssetId MeshId(uint64 seed) noexcept {
    return AssetId{Guid{0x4d54484b00000000ull, seed}};
}

// 부모 hook 연쇄 시험의 표지 태그다(Asset 타입에 건다).
constexpr StringView BaseTagKey = "BaseHook";

Result<void> BaseTags(const AssetTypeHookContext&, AssetTagSink& sink) noexcept {
    return sink.Add(BaseTagKey, "Asset");
}

// 실패하는 부모 hook이다(오류 전파 시험).
Result<void> FailingTags(const AssetTypeHookContext&, AssetTagSink&) noexcept {
    return Result<void>::Failure(ErrorCode::Busy);
}

// Mesh 타입을 등록한 패키지 정책 Registry와 hook 표다.
struct HookScene {
    explicit HookScene(bool withNames = true) noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          table(allocator, types), tokens(allocator) {
        ready = RegisterMeshTypes(registration).IsOk() && names.Initialize().IsOk();
        RegistryOptions options;
        options.names = withNames ? &names : nullptr;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{0x4d54484bull, 1}, options);
        if (made) {
            registry = Move(made.Value());
        }

        ready = ready && registry.Get() != nullptr &&
                RegisterMeshTypeHooks(nullptr, table, tokens).IsOk();
    }

    ~HookScene() noexcept {
        tokens.Clear();
        packages.Clear();
        registry.Reset();
        CHECK(registration.Unregister());
    }

    ObjectAccessContext Access() const noexcept {
        return registry->OwnerAccess();
    }

    // 새 에디터 패키지에 T 객체를 만든다(실패하면 null handle).
    template <class T>
    ObjectHandle Make(uint64 seed) noexcept {
        auto package = NewPackage(*registry, Access(), MeshId(seed), PackageKind::Editor);
        if (!package) {
            return ObjectHandle{};
        }

        auto created =
            registry->NewObject<T>(Access(), TypeIdOf<T>(), package.Value().Handle(), "");
        if (!created || !packages.TryPushBack(Move(package.Value()))) {
            return ObjectHandle{};
        }

        return created.Value().Handle();
    }

    // 스킨 메시에 원본 LOD 하나를 더한다(source·bakedSource 레코드 이름 목록, has 플래그).
    bool AddLod(ObjectHandle mesh, Span<const StringView> source, Span<const StringView> baked,
                bool hasSource = true, bool hasBaked = false) noexcept {
        auto borrowed = registry->ResolveForWrite<SkeletalMesh>(Access(), mesh);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return false;
        }

        SkeletalMeshSourceLod lod(allocator);
        lod.hasSource = hasSource;
        lod.hasBakedSource = hasBaked;
        return Records(source, lod.source) && Records(baked, lod.bakedSource) &&
               value.Value()->sourceLods.TryPushBack(Move(lod)).IsOk();
    }

    // 레코드 이름만 채운다(hook은 bulk를 읽지 않는다).
    bool Records(Span<const StringView> attributeNames, MeshSourceData& data) noexcept {
        for (StringView text : attributeNames) {
            auto name = names.TryIntern(text);
            if (!name) {
                return false;
            }

            MeshAttributeRecord record;
            record.name = name.Value();
            record.element = MeshElement::Vertex;
            record.type = MeshValueType::SparseVec3;
            if (!data.attributes.TryPushBack(record)) {
                return false;
            }
        }

        return true;
    }

    Result<void> Collect(ObjectHandle object, TypeId type, AssetTagSink& sink) noexcept {
        return table.CollectTags(*registry, Access(), object, type, MeshId(0), sink);
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    UniquePtr<ObjectRegistry> registry;
    AssetTypeHookTable table;
    Array<AssetTypeHookRegistration> tokens;
    Array<RootRef<Package>> packages{allocator};
    bool ready = false;
};

// sink의 VertexInputType 값들이 expected(byte 순)와 같은지다.
bool SameInputs(const AssetTagSink& sink, Span<const StringView> expected) noexcept {
    usize at = 0;
    for (const PackageTag& tag : sink.Tags()) {
        if (!(tag.key.View() == material::VertexInputTypeTagKey)) {
            continue;
        }

        if (at >= expected.Size() || !(tag.value.View() == expected[at])) {
            return false;
        }

        ++at;
    }

    return at == expected.Size();
}

} // namespace

TEST(MeshTypeHooks_StaticMeshTag) {
    HookScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle mesh = scene.Make<StaticMesh>(1);
    REQUIRE(!mesh.IsNull());
    AssetTagSink sink(scene.allocator);
    REQUIRE(scene.Collect(mesh, TypeIdOf<StaticMesh>(), sink));
    REQUIRE(sink.Tags().Size() == 1);
    const StringView expected[] = {material::StaticMeshVertexInputName};
    CHECK(SameInputs(sink, expected));
}

// PhysicsModule 7.1.30절 PH6e5a: StaticMesh는 다른 패키지의 complex 충돌 메시를 Build 의존 하나로
// 선언한다. 비었거나 자기 자신·같은 패키지의 다른 메시이거나 complex 삼각형을 쓰지 않는 메시면
// 없다.
TEST(MeshTypeHooks_StaticMeshComplexCollisionDependency) {
    HookScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle mesh = scene.Make<StaticMesh>(2);
    const ObjectHandle other = scene.Make<StaticMesh>(3);
    REQUIRE(!mesh.IsNull() && !other.IsNull());
    auto collect = [&](usize& count, AssetId& first) noexcept {
        AssetDependencySink sink(scene.allocator);
        const bool collected =
            scene.table
                .CollectBuildDependencies(*scene.registry, scene.Access(), mesh,
                                          TypeIdOf<StaticMesh>(), MeshId(2), sink)
                .IsOk();
        count = sink.Dependencies().Size();
        first = count != 0 ? sink.Dependencies()[0].asset : AssetId{};
        return collected;
    };
    usize count = 0;
    AssetId first{};
    REQUIRE(collect(count, first));
    CHECK(count == 0);
    auto setComplex = [&](ObjectHandle target) noexcept {
        auto borrowed = scene.registry->ResolveForWrite<StaticMesh>(scene.Access(), mesh);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        return value &&
               scene.registry
                   ->SetReference(scene.Access(), mesh, value.Value()->complexCollisionMesh, target)
                   .IsOk();
    };
    REQUIRE(setComplex(other));
    REQUIRE(collect(count, first));
    CHECK(count == 1 && first == MeshId(3));
    REQUIRE(setComplex(mesh));
    REQUIRE(collect(count, first));
    CHECK(count == 0);

    // 같은 패키지의 다른 메시(대표 메시의 하위 객체)는 의존이 아니다(쿠킹이 이 패키지 bulk로
    // 읽는다).
    auto sibling = scene.registry->NewObject<StaticMesh>(scene.Access(), TypeIdOf<StaticMesh>(),
                                                         mesh, "Collision");
    REQUIRE(sibling);
    REQUIRE(setComplex(sibling.Value().Handle()));
    REQUIRE(collect(count, first));
    CHECK(count == 0);

    // complex 삼각형을 쓰지 않는 메시(SimpleAsComplex + 상자)는 다른 패키지 대상도 의존이 아니다.
    REQUIRE(setComplex(other));
    {
        auto borrowed = scene.registry->ResolveForWrite<StaticMesh>(scene.Access(), mesh);
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        value.Value()->complexity = CollisionComplexity::SimpleAsComplex;
        REQUIRE(value.Value()->simpleCollision.boxes.TryPushBack(CollisionBox{}));
    }

    REQUIRE(collect(count, first));
    CHECK(count == 0);
}

// 스킨 메시는 본을 빼며 pose를 굽는 LOD가 있을 때만 클립과 스켈레톤에 Build 의존을 건다
// (MeshAnimationAssets 6.8.7절 5). 자기 패키지와 같은 클립은 한 번이다.
TEST(MeshTypeHooks_SkeletalMeshBakePoseDependencies) {
    HookScene scene;
    REQUIRE(scene.ready);
    constexpr uint64 MeshSeed = 50;
    constexpr uint64 SkeletonSeed = 51;
    constexpr uint64 ClipSeed = 52;
    constexpr uint64 OtherSeed = 53;
    const ObjectHandle mesh = scene.Make<SkeletalMesh>(MeshSeed);
    const ObjectHandle skeleton = scene.Make<Skeleton>(SkeletonSeed);
    REQUIRE(!mesh.IsNull() && !skeleton.IsNull());
    const StringView plain[] = {"Position"};
    REQUIRE(scene.AddLod(mesh, plain, {}) && scene.AddLod(mesh, plain, {}));
    const auto edit = [&](auto&& fn) noexcept {
        auto borrowed = scene.registry->ResolveForWrite<SkeletalMesh>(scene.Access(), mesh);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        return value && fn(*value.Value());
    };
    const auto depends = [&](Span<const uint64> seeds) noexcept {
        AssetDependencySink sink(scene.allocator);
        if (!scene.table.CollectBuildDependencies(*scene.registry, scene.Access(), mesh,
                                                  TypeIdOf<SkeletalMesh>(), MeshId(MeshSeed),
                                                  sink) ||
            sink.Dependencies().Size() != seeds.Size()) {
            return false;
        }

        for (const uint64 seed : seeds) {
            bool found = false;
            for (const auto& dependency : sink.Dependencies()) {
                found = found || dependency.asset == MeshId(seed);
            }

            if (!found) {
                return false;
            }
        }

        return true;
    };
    REQUIRE(edit([&](SkeletalMesh& value) noexcept {
        for (const int32 parent : {NoParentBone, 0}) {
            BoneInfo bone(scene.allocator);
            bone.name = scene.names.TryIntern(parent == 0 ? "tip" : "root").Value();
            bone.parentIndex = parent;
            if (!value.bones.bones.TryPushBack(Move(bone)) ||
                !value.bones.referencePose.TryPushBack(Transform())) {
                return false;
            }
        }

        return scene.registry->SetReference(scene.Access(), mesh, value.skeleton, skeleton)
                   .IsOk() &&
               value.sourceLods[1].bakePose.TryAssign(MeshId(ClipSeed), "").IsOk();
    }));
    // 뺄 본이 없으면 클립이 있어도 의존이 없다.
    CHECK(depends({}));
    REQUIRE(edit([](SkeletalMesh& value) noexcept {
        return value.sourceLods[1].bonesToRemove.TryPushBack(value.bones.bones[1].name).IsOk();
    }));
    const uint64 one[] = {SkeletonSeed, ClipSeed};
    CHECK(depends(one));
    REQUIRE(edit([](SkeletalMesh& value) noexcept {
        return value.sourceLods[1].bakePoseOverride.TryAssign(MeshId(OtherSeed), "").IsOk() &&
               value.sourceLods[0].bakePose.TryAssign(MeshId(ClipSeed), "").IsOk() &&
               value.sourceLods[0].bonesToRemove.TryPushBack(value.bones.bones[1].name).IsOk();
    }));
    const uint64 two[] = {SkeletonSeed, ClipSeed, OtherSeed};
    CHECK(depends(two));
    REQUIRE(edit([](SkeletalMesh& value) noexcept {
        for (SkeletalMeshSourceLod& lod : value.sourceLods) {
            CHECK(lod.bakePose.TryAssign(MeshId(MeshSeed), "Pose"));
            CHECK(lod.bakePoseOverride.TryAssign(AssetId{}, ""));
        }

        return true;
    }));
    const uint64 own[] = {SkeletonSeed};
    CHECK(depends(own));
}

// LOD 설정 에셋은 preset의 클립에, 그것을 쓰는 메시는 에셋과 자기 클립에 Build 의존을 건다. 뺄 본은
// 쿠킹이 에셋에서 다시 정하므로 메시의 목록이 비어도 덮어쓰는 클립을 건다(MeshAnimationAssets
// 6.9.1절).
TEST(MeshTypeHooks_LodSettingsDependencies) {
    HookScene scene;
    REQUIRE(scene.ready);
    constexpr uint64 MeshSeed = 60;
    constexpr uint64 SettingsSeed = 61;
    constexpr uint64 ClipSeed = 62;
    constexpr uint64 OverrideSeed = 63;
    const ObjectHandle mesh = scene.Make<SkeletalMesh>(MeshSeed);
    const ObjectHandle settings = scene.Make<SkeletalMeshLodSettings>(SettingsSeed);
    REQUIRE(!mesh.IsNull() && !settings.IsNull());
    const StringView plain[] = {"Position"};
    REQUIRE(scene.AddLod(mesh, plain, {}));
    const auto depends = [&](ObjectHandle object, TypeId type, uint64 self,
                             Span<const uint64> seeds) noexcept {
        AssetDependencySink sink(scene.allocator);
        if (!scene.table.CollectBuildDependencies(*scene.registry, scene.Access(), object, type,
                                                  MeshId(self), sink) ||
            sink.Dependencies().Size() != seeds.Size()) {
            return false;
        }

        for (const uint64 seed : seeds) {
            bool found = false;
            for (const auto& dependency : sink.Dependencies()) {
                found = found || dependency.asset == MeshId(seed);
            }

            if (!found) {
                return false;
            }
        }

        return true;
    };
    const TypeId settingsType = TypeIdOf<SkeletalMeshLodSettings>();
    CHECK(depends(settings, settingsType, SettingsSeed, {}));
    {
        auto borrowed =
            scene.registry->ResolveForWrite<SkeletalMeshLodSettings>(scene.Access(), settings);
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        for (const uint64 seed : {ClipSeed, uint64{0}, ClipSeed}) {
            SkeletalMeshLodPreset preset(scene.allocator);
            const AssetId clip = seed != 0 ? MeshId(seed) : AssetId{};
            REQUIRE(preset.bakePose.TryAssign(clip, "") &&
                    value.Value()->lods.TryPushBack(Move(preset)));
        }
    }

    const uint64 clips[] = {ClipSeed};
    CHECK(depends(settings, settingsType, SettingsSeed, clips));
    {
        auto borrowed = scene.registry->ResolveForWrite<SkeletalMesh>(scene.Access(), mesh);
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        SkeletalMesh& target = *value.Value();
        REQUIRE(target.sourceLods[0].bakePoseOverride.TryAssign(MeshId(OverrideSeed), "") &&
                scene.registry->SetReference(scene.Access(), mesh, target.lodSettings, settings));
    }

    const uint64 both[] = {SettingsSeed, OverrideSeed};
    CHECK(depends(mesh, TypeIdOf<SkeletalMesh>(), MeshSeed, both));
}

// 스킨 메시는 커브 정보와 morph target의 이름을 태그로 남긴다(MeshEditor 17.12절 MX9h1 2).
// 대소문자만 다른 morph는 하나다.
TEST(MeshTypeHooks_SkeletalMeshNameTags) {
    HookScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle mesh = scene.Make<SkeletalMesh>(40);
    REQUIRE(!mesh.IsNull());
    const StringView first[] = {"Position", "Morph-Smile", "Morph-Blink"};
    const StringView second[] = {"Morph-smile"};
    const StringView unused[] = {"Morph-Frown"};
    REQUIRE(scene.AddLod(mesh, first, {}) && scene.AddLod(mesh, second, {}) &&
            scene.AddLod(mesh, unused, {}));
    {
        auto borrowed = scene.registry->ResolveForWrite<SkeletalMesh>(scene.Access(), mesh);
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        SkeletonCurveInfo curve(scene.allocator);
        curve.name = scene.names.TryIntern("Jaw").Value();
        REQUIRE(value.Value()->curves.TryPushBack(Move(curve)));
        // 쿠킹이 읽지 않는 원본의 morph도 이름을 바꿀 때 함께 바뀌므로 태그에 남는다.
        value.Value()->sourceLods[2].hasSource = false;
    }

    AssetTagSink sink(scene.allocator);
    REQUIRE(scene.Collect(mesh, TypeIdOf<SkeletalMesh>(), sink));
    const auto has = [&sink](StringView key, StringView value) noexcept {
        usize count = 0;
        for (const PackageTag& tag : sink.Tags()) {
            count += tag.key.View() == key && tag.value.View() == value ? 1 : 0;
        }

        return count == 1;
    };
    CHECK(has(AnimationNameTagKey(AnimationNameKind::Curve), "Jaw"));
    CHECK(has(MorphTargetTagKey, "Smile") && has(MorphTargetTagKey, "Blink") &&
          has(MorphTargetTagKey, "Frown"));
    // 정점 입력 둘과 이름 넷이다.
    CHECK(sink.Tags().Size() == 6u);
}

// 거리장 대체 메시(Renderer 37.5a절)도 다른 패키지면 Build 의존이고, 자신과 같은 패키지의 메시는
// 아니다.
TEST(MeshTypeHooks_StaticMeshDistanceFieldDependency) {
    HookScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle mesh = scene.Make<StaticMesh>(2);
    const ObjectHandle other = scene.Make<StaticMesh>(3);
    REQUIRE(!mesh.IsNull() && !other.IsNull());
    auto sibling = scene.registry->NewObject<StaticMesh>(scene.Access(), TypeIdOf<StaticMesh>(),
                                                         mesh, "Replacement");
    REQUIRE(sibling);
    const struct {
        ObjectHandle target;
        usize count;
    } cases[] = {{ObjectHandle{}, 0}, {other, 1}, {mesh, 0}, {sibling.Value().Handle(), 0}};
    for (const auto& item : cases) {
        {
            auto borrowed = scene.registry->ResolveForWrite<StaticMesh>(scene.Access(), mesh);
            REQUIRE(borrowed);
            auto value = borrowed.Value().Get();
            REQUIRE(value);
            REQUIRE(scene.registry->SetReference(
                scene.Access(), mesh, value.Value()->distanceFieldReplacementMesh, item.target));
        }

        AssetDependencySink sink(scene.allocator);
        REQUIRE(scene.table.CollectBuildDependencies(*scene.registry, scene.Access(), mesh,
                                                     TypeIdOf<StaticMesh>(), MeshId(2), sink));
        REQUIRE(sink.Dependencies().Size() == item.count);
        CHECK(item.count == 0 || sink.Dependencies()[0].asset == MeshId(3));
    }
}

// 메시를 미는 높이 그림(Polyte 9.8.4절)도 Build 의존이다. 같은 텍스처는 한 번만 적고, 가상 기하를
// 끄면 쿠킹이 읽지 않으므로 의존이 아니다.
TEST(MeshTypeHooks_StaticMeshDisplacementDependency) {
    HookScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle mesh = scene.Make<StaticMesh>(2);
    const ObjectHandle first = scene.Make<Texture2D>(3);
    const ObjectHandle second = scene.Make<Texture2D>(4);
    REQUIRE(!mesh.IsNull() && !first.IsNull() && !second.IsNull());
    const auto edit = [&](auto&& fn) noexcept {
        auto borrowed = scene.registry->ResolveForWrite<StaticMesh>(scene.Access(), mesh);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        return value && fn(*value.Value());
    };
    const ObjectHandle textures[] = {second, ObjectHandle{}, first, second};
    REQUIRE(edit([&](StaticMesh& value) noexcept {
        for (const ObjectHandle texture : textures) {
            auto added = scene.registry->AddElement(scene.Access(), mesh, value.displacementMaps);
            if (!added || !scene.registry->SetElementReference(
                              scene.Access(), mesh, value.displacementMaps, added.Value(),
                              value.displacementMaps[added.Value()].texture, texture)) {
                return false;
            }
        }

        return true;
    }));
    for (const bool enabled : {false, true}) {
        REQUIRE(edit([&](StaticMesh& value) noexcept {
            value.virtualGeometry.enabled = enabled;
            return true;
        }));
        AssetDependencySink sink(scene.allocator);
        REQUIRE(scene.table.CollectBuildDependencies(*scene.registry, scene.Access(), mesh,
                                                     TypeIdOf<StaticMesh>(), MeshId(2), sink));
        REQUIRE(sink.Dependencies().Size() == (enabled ? usize{2} : usize{0}));
        CHECK(!enabled || (sink.Dependencies()[0].asset == MeshId(3) &&
                           sink.Dependencies()[1].asset == MeshId(4)));
    }
}

// 조립 메시의 부품도 Build 의존이다. 같은 부품은 한 번만 적고, 가상 기하를 끄면 쿠킹이 읽지
// 않으므로 의존이 아니다. 스킨 메시는 스킨 부품도 갖는다.
TEST(MeshTypeHooks_AssemblyPartDependencies) {
    HookScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle owner = scene.Make<StaticMesh>(2);
    const ObjectHandle skinned = scene.Make<SkeletalMesh>(3);
    const ObjectHandle first = scene.Make<StaticMesh>(4);
    const ObjectHandle second = scene.Make<SkeletalMesh>(5);
    REQUIRE(!owner.IsNull() && !skinned.IsNull() && !first.IsNull() && !second.IsNull());
    const auto edit = [&]<class T>(ObjectHandle mesh, auto&& fn) noexcept {
        auto borrowed = scene.registry->ResolveForWrite<T>(scene.Access(), mesh);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        return value && fn(*value.Value());
    };
    const auto add = [&](ObjectHandle mesh, MeshAssembly& assembly, ObjectHandle part,
                         bool skeletal) noexcept {
        auto added = scene.registry->AddElement(scene.Access(), mesh, assembly.parts);
        if (!added) {
            return false;
        }

        MeshAssemblyPart& made = assembly.parts[added.Value()];
        return skeletal ? scene.registry
                              ->SetElementReference(scene.Access(), mesh, assembly.parts,
                                                    added.Value(), made.skeletalMesh, part)
                              .IsOk()
                        : scene.registry
                              ->SetElementReference(scene.Access(), mesh, assembly.parts,
                                                    added.Value(), made.staticMesh, part)
                              .IsOk();
    };
    REQUIRE(edit.operator()<StaticMesh>(owner, [&](StaticMesh& value) noexcept {
        return add(owner, value.assembly, first, false) &&
               add(owner, value.assembly, ObjectHandle{}, false) &&
               add(owner, value.assembly, first, false);
    }));
    REQUIRE(edit.operator()<SkeletalMesh>(skinned, [&](SkeletalMesh& value) noexcept {
        return add(skinned, value.assembly, second, true) &&
               add(skinned, value.assembly, first, false) &&
               add(skinned, value.assembly, second, true);
    }));
    for (const bool enabled : {false, true}) {
        const auto enable = [&](auto& value) noexcept {
            value.virtualGeometry.enabled = enabled;
            return true;
        };
        REQUIRE(edit.operator()<StaticMesh>(owner, enable) &&
                edit.operator()<SkeletalMesh>(skinned, enable));
        AssetDependencySink statics(scene.allocator);
        AssetDependencySink skeletals(scene.allocator);
        REQUIRE(scene.table.CollectBuildDependencies(*scene.registry, scene.Access(), owner,
                                                     TypeIdOf<StaticMesh>(), MeshId(2), statics) &&
                scene.table.CollectBuildDependencies(*scene.registry, scene.Access(), skinned,
                                                     TypeIdOf<SkeletalMesh>(), MeshId(3),
                                                     skeletals));
        REQUIRE(statics.Dependencies().Size() == (enabled ? usize{1} : usize{0}) &&
                skeletals.Dependencies().Size() == (enabled ? usize{2} : usize{0}));
        CHECK(!enabled || (statics.Dependencies()[0].asset == MeshId(4) &&
                           skeletals.Dependencies()[0].asset == MeshId(4) &&
                           skeletals.Dependencies()[1].asset == MeshId(5)));
    }
}

TEST(MeshTypeHooks_SkeletalMeshTags) {
    HookScene scene;
    REQUIRE(scene.ready);
    const StringView skinned[] = {material::SkinnedMeshVertexInputName};
    // AssetTagSink는 (키, 값) byte 순이라 SkinnedMesh가 SkinnedMeshMorph 앞이다.
    const StringView morphed[] = {material::SkinnedMeshVertexInputName,
                                  material::SkinnedMeshMorphVertexInputName};
    const StringView plain[] = {"Position", "SkinWeights-Cloth"};
    const StringView position[] = {"Position", "Morph-Smile"};
    const StringView normal[] = {"MorphNormal-Blink"};
    // 접두만 있고 뒤가 빈 이름은 morph가 아니다(MatchesMeshAttributePrefix).
    const StringView bare[] = {"Morph-", "MorphNormal-"};

    struct Case {
        Span<const StringView> source;
        Span<const StringView> baked;
        bool hasSource;
        bool hasBaked;
        bool morph;
    };
    const Case cases[] = {
        {{}, {}, true, false, false},          // LOD 원본에 속성 없음
        {plain, {}, true, false, false},       // 가중치 프로필은 morph가 아니다
        {position, {}, true, false, true},     // Morph- 위치
        {normal, {}, true, false, true},       // MorphNormal-만
        {plain, position, true, true, true},   // baked에만
        {plain, position, true, false, false}, // 쓰지 않는 baked의 morph는 무시
        {position, plain, false, true, false}, // 쓰지 않는 원본의 morph는 무시
        {bare, {}, true, false, false},        // 접두 뒤가 빔
    };
    uint64 seed = 10;
    for (const Case& one : cases) {
        const ObjectHandle mesh = scene.Make<SkeletalMesh>(seed++);
        REQUIRE(!mesh.IsNull());
        REQUIRE(scene.AddLod(mesh, one.source, one.baked, one.hasSource, one.hasBaked));
        AssetTagSink sink(scene.allocator);
        REQUIRE(scene.Collect(mesh, TypeIdOf<SkeletalMesh>(), sink));
        CHECK(SameInputs(sink, one.morph ? Span<const StringView>(morphed)
                                         : Span<const StringView>(skinned)));
    }

    // LOD가 없어도 SkinnedMesh를 낸다. 둘째 LOD의 morph도 본다.
    const ObjectHandle empty = scene.Make<SkeletalMesh>(seed++);
    AssetTagSink none(scene.allocator);
    REQUIRE(scene.Collect(empty, TypeIdOf<SkeletalMesh>(), none));
    CHECK(SameInputs(none, skinned));
    REQUIRE(scene.AddLod(empty, plain, {}));
    REQUIRE(scene.AddLod(empty, normal, {}));
    AssetTagSink second(scene.allocator);
    REQUIRE(scene.Collect(empty, TypeIdOf<SkeletalMesh>(), second));
    CHECK(SameInputs(second, morphed));

    // 천 바인딩이 있는 LOD가 하나라도 있으면 SkinnedMeshCloth도 낸다(Renderer 38.5e절 RS12e — byte
    // 순 SkinnedMesh·SkinnedMeshCloth·SkinnedMeshMorph). morph와 무관하다.
    const auto bindCloth = [&scene](ObjectHandle target, usize lod) {
        auto borrowed = scene.registry->ResolveForWrite<SkeletalMesh>(scene.Access(), target);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        return value &&
               value.Value()->sourceLods[lod].clothBindings.TryPushBack(SkeletalMeshClothBinding{});
    };
    const StringView clothed[] = {material::SkinnedMeshVertexInputName,
                                  material::SkinnedMeshClothVertexInputName};
    const StringView clothedMorphed[] = {material::SkinnedMeshVertexInputName,
                                         material::SkinnedMeshClothVertexInputName,
                                         material::SkinnedMeshMorphVertexInputName};
    REQUIRE(bindCloth(empty, 1));
    AssetTagSink clothMorph(scene.allocator);
    REQUIRE(scene.Collect(empty, TypeIdOf<SkeletalMesh>(), clothMorph));
    CHECK(SameInputs(clothMorph, clothedMorphed));
    const ObjectHandle clothOnly = scene.Make<SkeletalMesh>(seed++);
    REQUIRE(scene.AddLod(clothOnly, plain, {}));
    REQUIRE(bindCloth(clothOnly, 0));
    AssetTagSink clothSink(scene.allocator);
    REQUIRE(scene.Collect(clothOnly, TypeIdOf<SkeletalMesh>(), clothSink));
    CHECK(SameInputs(clothSink, clothed));
}

TEST(MeshTypeHooks_BaseHookAndRegistration) {
    HookScene scene;
    REQUIRE(scene.ready);
    // 부모(Asset) 태그 hook이 먼저 불린다.
    auto base = scene.table.Register(TypeIdOf<Asset>(), AssetTypeHooks{&BaseTags});
    REQUIRE(base);
    const ObjectHandle fixed = scene.Make<StaticMesh>(30);
    const ObjectHandle skinned = scene.Make<SkeletalMesh>(31);
    const TypeId types[] = {TypeIdOf<StaticMesh>(), TypeIdOf<SkeletalMesh>()};
    const ObjectHandle objects[] = {fixed, skinned};
    for (usize at = 0; at < 2; ++at) {
        AssetTagSink sink(scene.allocator);
        REQUIRE(scene.Collect(objects[at], types[at], sink));
        bool found = false;
        for (const PackageTag& tag : sink.Tags()) {
            found = found || (tag.key.View() == BaseTagKey && tag.value.View() == "Asset");
        }

        CHECK(found && sink.Tags().Size() == 2);
    }

    // 다시 등록하면 AlreadyExists이고 tokens는 그대로다.
    const usize before = scene.tokens.Size();
    CHECK(RegisterMeshTypeHooks(nullptr, scene.table, scene.tokens).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(scene.tokens.Size() == before);
    base.Value().Release();
}

TEST(MeshTypeHooks_RegistryWithoutNames) {
    // 이름 pool이 없으면 스킨 메시 hook은 레코드 이름을 읽을 수 없다(InvalidArgument). 정적 메시는
    // 이름을 읽지 않아 그대로 낸다.
    HookScene scene(false);
    REQUIRE(scene.ready);
    const ObjectHandle skinned = scene.Make<SkeletalMesh>(40);
    REQUIRE(!skinned.IsNull());
    AssetTagSink sink(scene.allocator);
    CHECK(scene.Collect(skinned, TypeIdOf<SkeletalMesh>(), sink).Error() ==
          ErrorCode::InvalidArgument);
    const ObjectHandle fixed = scene.Make<StaticMesh>(41);
    AssetTagSink fixedSink(scene.allocator);
    CHECK(scene.Collect(fixed, TypeIdOf<StaticMesh>(), fixedSink));
}

TEST(MeshTypeHooks_Failures) {
    HookScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle fixed = scene.Make<StaticMesh>(50);
    const ObjectHandle skinned = scene.Make<SkeletalMesh>(51);
    REQUIRE(!fixed.IsNull() && !skinned.IsNull());

    // 다른 타입 객체를 스킨 메시 타입으로 넘기면 Resolve 오류가 그대로 나온다.
    AssetTagSink mismatch(scene.allocator);
    CHECK(!scene.Collect(fixed, TypeIdOf<SkeletalMesh>(), mismatch));
    CHECK(mismatch.Tags().IsEmpty());

    // 다른 pool의 이름(레코드 이름을 이 Registry의 pool로 읽을 수 없음)은 그 pool 오류다.
    NamePool foreign(scene.allocator);
    REQUIRE(foreign.Initialize());
    auto stray = foreign.TryIntern("Morph-Foreign");
    REQUIRE(stray);
    REQUIRE(scene.AddLod(skinned, {}, {}));
    {
        auto borrowed = scene.registry->ResolveForWrite<SkeletalMesh>(scene.Access(), skinned);
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        MeshAttributeRecord record;
        record.name = stray.Value();
        record.element = MeshElement::Vertex;
        REQUIRE(value.Value()->sourceLods[0].source.attributes.TryPushBack(record));
    }

    AssetTagSink staleSink(scene.allocator);
    CHECK(scene.Collect(skinned, TypeIdOf<SkeletalMesh>(), staleSink).Error() ==
          ErrorCode::StaleHandle);

    // 부모 hook 오류는 두 hook 모두 그대로 돌려주고 태그를 더하지 않는다.
    auto base = scene.table.Register(TypeIdOf<Asset>(), AssetTypeHooks{&FailingTags});
    REQUIRE(base);
    const ObjectHandle objects[] = {fixed, skinned};
    const TypeId types[] = {TypeIdOf<StaticMesh>(), TypeIdOf<SkeletalMesh>()};
    for (usize at = 0; at < 2; ++at) {
        AssetTagSink sink(scene.allocator);
        CHECK(scene.Collect(objects[at], types[at], sink).Error() == ErrorCode::Busy);
        CHECK(sink.Tags().IsEmpty());
    }

    base.Value().Release();
    CHECK(foreign.Shutdown());
}

TEST(MeshTypeHooks_RegisterIsAtomic) {
    // 스킨 메시 타입이 이미 등록된 표: 둘째 등록이 실패하면 정적 메시 등록도 풀리고 tokens는
    // 그대로다.
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(RegisterMeshTypes(registration));
    {
        AssetTypeHookTable table(allocator, types);
        auto taken = table.Register(TypeIdOf<SkeletalMesh>(), AssetTypeHooks{&BaseTags});
        REQUIRE(taken);
        Array<AssetTypeHookRegistration> tokens(allocator);
        CHECK(RegisterMeshTypeHooks(nullptr, table, tokens).Error() == ErrorCode::AlreadyExists);
        CHECK(tokens.IsEmpty() && table.Count() == 1);
        taken.Value().Release();
        // 자리가 비면 다시 등록된다.
        REQUIRE(RegisterMeshTypeHooks(nullptr, table, tokens));
        // 메시 타입마다 hook과 bounds 확장이고, LOD 설정 에셋은 hook 하나다.
        CHECK(tokens.Size() == 5 && table.Count() == 5);
        tokens.Clear();
    }

    CHECK(registration.Unregister());
}

} // namespace mesh_type_hooks_tests_file
