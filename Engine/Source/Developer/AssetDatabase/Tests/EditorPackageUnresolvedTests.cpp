#include "../../../Runtime/AssetRuntime/Tests/AssetCombination.h"
#include "AssetDatabaseTestSupport.h"
#include "EditorPackageSetTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorCopyFields.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <Core/Containers/OrderedMap.h>

// 고친 끊긴 참조의 저장 시험이다(Docs/Design/AssetSystem 7.1절 33): 로드가 비운 참조를 고치면 그냥
// 저장되고, 되돌리거나 남은 것이 있으면 거부하며, 승인한 대상만 버린다.
using namespace rocks;
namespace editor_package_unresolved_tests_file {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using asset_fixture::ComboAsset;
using asset_fixture::ComboRefLink;
using asset_fixture::ComboRequiredAsset;

namespace {

constexpr uint64 LinkId = 2871;
constexpr uint64 LinkCopyId = 2872;
constexpr int32 LinkKey = 5;
constexpr StringView LinkPath = "/Game/Links";

// 끊긴 참조가 놓일 자리다.
enum class LinkPlace : uint8 {
    Field,
    StructField,
    NestedField,
    RefArray,
    NestedRefArray,
    MapValue,
    NestedMapValue,
    StructArray,
    NestedStructArray,
    FixedArray
};

struct LinkPlaceCase {
    LinkPlace place;
    // 물음에 보일 자리다.
    StringView location;
};

constexpr LinkPlaceCase LinkPlaceCases[] = {
    {LinkPlace::Field, "fObjectRef"},
    {LinkPlace::StructField, "fLink.target"},
    {LinkPlace::NestedField, "refs.link.target"},
    {LinkPlace::RefArray, "fRefArray[0]"},
    {LinkPlace::NestedRefArray, "refs.array[0]"},
    {LinkPlace::MapValue, "fRefMap"},
    {LinkPlace::NestedMapValue, "refs.mapped"},
    {LinkPlace::StructArray, "fLinks[0].target"},
    {LinkPlace::NestedStructArray, "refs.links[0].target"},
    {LinkPlace::FixedArray, "fRefFixed[0]"},
};

ComboAsset* LinksOf(EditorPackageSet& set) noexcept {
    return Pointer<ComboAsset>(set.Registry(), RepresentativeOf(set, LinkId));
}

// links 자리에 target을 둔다. 컨테이너가 비었으면 원소를 하나 더하고, 있으면 첫 원소를 바꾼다.
bool Link(EditorPackageSet& set, LinkPlace place, ObjectHandle target) noexcept {
    ObjectRegistry& registry = set.Registry();
    const ObjectAccessContext access = set.Access();
    const ObjectHandle owner = RepresentativeOf(set, LinkId);
    const auto setArray = [&](ObjectRefArray<Object>& array) noexcept {
        return array.Size() == 0
                   ? static_cast<bool>(registry.AddReference(access, owner, array, target))
                   : static_cast<bool>(registry.SetReferenceAt(access, owner, array, 0, target));
    };
    const auto setLinks = [&](StructRefArray<ComboRefLink>& array) noexcept {
        return (array.Size() != 0 || registry.AddElement(access, owner, array)) &&
               registry.SetElementReference(access, owner, array, 0, array[0].target, target);
    };
    return WithBorrow<ComboAsset>(registry, owner, [&](ComboAsset& value) noexcept {
        switch (place) {
        case LinkPlace::Field:
            return static_cast<bool>(
                registry.SetReference(access, owner, value.fObjectRef, target));
        case LinkPlace::StructField:
            return static_cast<bool>(
                registry.SetReference(access, owner, value.fLink.target, target));
        case LinkPlace::NestedField:
            return static_cast<bool>(
                registry.SetReference(access, owner, value.refs.link.target, target));
        case LinkPlace::RefArray:
            return setArray(value.fRefArray);
        case LinkPlace::NestedRefArray:
            return setArray(value.refs.array);
        case LinkPlace::MapValue:
            return static_cast<bool>(
                registry.SetMapReference(access, owner, value.fRefMap, LinkKey, target));
        case LinkPlace::NestedMapValue:
            return static_cast<bool>(
                registry.SetMapReference(access, owner, value.refs.mapped, LinkKey, target));
        case LinkPlace::StructArray:
            return setLinks(value.fLinks);
        case LinkPlace::NestedStructArray:
            return setLinks(value.refs.links);
        case LinkPlace::FixedArray:
            // 정적 배열은 모든 칸을 본다.
            return registry.SetReference(access, owner, value.fRefFixed[0], target) &&
                   registry.SetReference(access, owner, value.fRefFixed[1], target);
        }

        return false;
    });
}

// Base·Derived·Leaf를 가리키는 에셋을 저장하고, 그 뒤 지울 것을 지운 프로젝트에서 다시 여는
// 장면이다.
struct UnresolvedScene {
    explicit UnresolvedScene(AssetEnv& env) noexcept
        : sources(env.allocator), made(MakeSources(env, sources)), scene(env, sources),
          reopened(env.allocator, scene.Config(env)) {
        auto path = ParseLogicalPath(env.allocator, LinkPath);
        ready = made && scene.ready && path &&
                scene.set.Create(path.Value(), IdOf<ComboAsset>(), FixedId(LinkId)) &&
                scene.set.Open(FixedId(BaseId)) && scene.set.Open(FixedId(DerivedId)) &&
                scene.set.Open(FixedId(LeafId));
    }

    ObjectHandle Target(uint64 id) noexcept {
        return RepresentativeOf(scene.set, id);
    }

    // 지금 값을 저장하고, 지운 파일 없이 다시 연다.
    bool Reopen(std::initializer_list<StringView> removed) noexcept {
        if (!scene.set.Save(FixedId(LinkId), scene.lock, EditorSaveOptions{})) {
            return false;
        }

        for (const StringView file : removed) {
            scene.project.files.Remove(file);
        }

        return scene.project.Rebuild() && reopened.Initialize() && reopened.Open(FixedId(LinkId)) &&
               reopened.Open(FixedId(LeafId));
    }

    const EditorPackageInfo& Info() noexcept {
        return *reopened.Find(FixedId(LinkId));
    }

    // 고침에 쓰는 대상이다.
    ObjectHandle Leaf() noexcept {
        return RepresentativeOf(reopened, LeafId);
    }

    Result<void> Save(const EditorSaveOptions& options = {}, AssetDiagnostic* failure = nullptr,
                      Array<EditorWarning>* warnings = nullptr) noexcept {
        return reopened.Save(FixedId(LinkId), scene.lock, options, warnings, failure);
    }

    // 끊긴 참조 때문에 target을 짚어 거부하고 아무것도 쓰지 않는지다.
    bool Refuses(uint64 target, const EditorSaveOptions& options = {}) noexcept {
        const usize replaces = scene.project.files.replaces;
        AssetDiagnostic failure;
        auto saved = Save(options, &failure);
        return !saved && saved.Error() == ErrorCode::InvalidArgument &&
               failure.code == AssetDiagnosticCode::MissingDependency &&
               failure.asset == FixedId(LinkId) && failure.related == FixedId(target) &&
               scene.project.files.replaces == replaces && !HasTemporary(scene.project.files);
    }

    Sources sources;
    bool made = false;
    SaveScene scene;
    EditorPackageSet reopened;
    bool ready = false;
};

} // namespace

// 자리마다: 열면 거부되고 자리 이름이 나온다. 고치면 경고 없이 저장되고, 저장한 뒤 되돌려도(undo)
// 다시 거부한다.
TEST(EditorPackageUnresolved_RepairEveryPlace) {
    for (const LinkPlaceCase& row : LinkPlaceCases) {
        AssetEnv env;
        REQUIRE(env.Ready());
        UnresolvedScene test(env);
        REQUIRE(test.ready && Link(test.scene.set, row.place, test.Target(BaseId)));
        REQUIRE(test.Reopen({"Base.rasset"}));
        EditorPackageSet& set = test.reopened;
        CHECK(test.Info().openUnresolved.Size() == 1);
        CHECK(test.Info().openUnresolvedSites.Size() ==
              (row.place == LinkPlace::FixedArray ? 2u : 1u));

        Array<EditorUnresolvedReference> listed(env.allocator);
        REQUIRE(set.ListUnresolved(test.Info(), listed));
        REQUIRE(!listed.IsEmpty());
        CHECK(listed[0].record.target == FixedId(BaseId) && !listed[0].isRequired);
        CHECK(listed[0].object == RepresentativeOf(set, LinkId));
        CHECK(listed[0].location.View().StartsWith(row.location));
        CHECK(test.Refuses(BaseId));

        // 고친 뒤 저장하고, undo로 다시 비면 다시 거부한다.
        REQUIRE(Link(set, row.place, test.Leaf()));
        CHECK(set.FirstUnresolved(test.Info()) == nullptr);
        Array<EditorWarning> warnings(env.allocator);
        CHECK(test.Save({}, nullptr, &warnings));
        CHECK(warnings.IsEmpty() && test.Info().openUnresolved.Size() == 1);
        REQUIRE(Link(set, row.place, ObjectHandle{}));
        CHECK(test.Refuses(BaseId));
        REQUIRE(Link(set, row.place, test.Leaf()));
        CHECK(test.Save());
    }
}

// 배열을 고쳐 순번이 달라져도 원소의 값으로 판정한다.
TEST(EditorPackageUnresolved_ContainerEdits) {
    AssetEnv env;
    REQUIRE(env.Ready());
    UnresolvedScene test(env);
    REQUIRE(test.ready && Link(test.scene.set, LinkPlace::StructArray, test.Target(BaseId)) &&
            Link(test.scene.set, LinkPlace::RefArray, test.Target(BaseId)) &&
            Link(test.scene.set, LinkPlace::MapValue, test.Target(BaseId)));
    REQUIRE(test.Reopen({"Base.rasset"}));
    EditorPackageSet& set = test.reopened;
    ObjectRegistry& registry = set.Registry();
    const ObjectAccessContext access = set.Access();
    const ObjectHandle owner = RepresentativeOf(set, LinkId);
    CHECK(test.Info().openUnresolved.Size() == 1 && test.Info().openUnresolvedSites.Size() == 3);

    // 앞에 채운 원소를 넣으면 끊긴 것은 뒤로 밀린다.
    REQUIRE(WithBorrow<ComboAsset>(registry, owner, [&](ComboAsset& value) noexcept {
        return registry.InsertElementAt(access, owner, value.fLinks, 0) &&
               registry.SetElementReference(access, owner, value.fLinks, 0, value.fLinks[0].target,
                                            test.Leaf()) &&
               registry.InsertReferenceAt(access, owner, value.fRefArray, 0, test.Leaf());
    }));
    Array<EditorUnresolvedReference> listed(env.allocator);
    REQUIRE(set.ListUnresolved(test.Info(), listed));
    REQUIRE(listed.Size() == 3);
    const auto lists = [&](StringView location) noexcept {
        for (const EditorUnresolvedReference& reference : listed) {
            if (reference.location.View() == location) {
                return true;
            }
        }

        return false;
    };
    CHECK(lists("fLinks[1].target") && lists("fRefArray[1]"));

    // 끊긴 원소를 지우거나 컨테이너를 비우면 남은 것이 없다.
    REQUIRE(WithBorrow<ComboAsset>(registry, owner, [&](ComboAsset& value) noexcept {
        return static_cast<bool>(registry.RemoveElementAt(access, owner, value.fLinks, 1));
    }));
    CHECK(test.Refuses(BaseId));
    REQUIRE(WithBorrow<ComboAsset>(registry, owner, [&](ComboAsset& value) noexcept {
        return static_cast<bool>(registry.ClearReferences(access, owner, value.fRefArray));
    }));
    CHECK(test.Refuses(BaseId));
    REQUIRE(WithBorrow<ComboAsset>(registry, owner, [&](ComboAsset& value) noexcept {
        return static_cast<bool>(registry.EraseMapReference(access, owner, value.fRefMap, LinkKey));
    }));
    CHECK(set.FirstUnresolved(test.Info()) == nullptr);
    CHECK(test.Save());
}

// 대상이 둘이면 대상마다 판정하고, 승인한 대상만 버린다.
TEST(EditorPackageUnresolved_ApprovedDrops) {
    AssetEnv env;
    REQUIRE(env.Ready());
    UnresolvedScene test(env);
    REQUIRE(test.ready && Link(test.scene.set, LinkPlace::Field, test.Target(BaseId)) &&
            Link(test.scene.set, LinkPlace::StructField, test.Target(DerivedId)) &&
            Link(test.scene.set, LinkPlace::NestedField, test.Target(DerivedId)));
    REQUIRE(test.Reopen({"Base.rasset", "Derived.rasset"}));
    EditorPackageSet& set = test.reopened;
    const EditorApprovedDrop drops[] = {
        {.package = FixedId(LinkId), .target = FixedId(BaseId)},
        {.package = FixedId(LinkId), .target = FixedId(DerivedId)},
    };

    // 다른 패키지에 한 승인은 이 패키지에 쓰지 않는다.
    const EditorApprovedDrop other[] = {
        {.package = FixedId(LinkCopyId), .target = FixedId(BaseId)}};
    EditorSaveOptions options;
    options.approvedDrops = other;
    CHECK(test.Refuses(BaseId, options));
    options.approvedDrops = Span<const EditorApprovedDrop>(drops, 1);
    CHECK(test.Refuses(DerivedId, options));
    const PackageUnresolvedImport* left = set.FirstUnresolved(test.Info(), options.approvedDrops);
    REQUIRE(left != nullptr);
    CHECK(left->target == FixedId(DerivedId));

    // 한 대상을 가리킨 두 칸 가운데 하나만 고치면 그 대상은 남아 있다.
    REQUIRE(Link(set, LinkPlace::StructField, test.Leaf()));
    CHECK(test.Refuses(DerivedId, options));
    REQUIRE(Link(set, LinkPlace::NestedField, test.Leaf()));
    CHECK(set.FirstUnresolved(test.Info(), options.approvedDrops) == nullptr);

    // 승인한 대상만 버리고 경고한다. 고친 대상의 기록은 undo를 위해 남는다.
    Array<EditorWarning> warnings(env.allocator);
    REQUIRE(test.Save(options, nullptr, &warnings));
    REQUIRE(warnings.Size() == 1);
    CHECK(warnings[0].kind == EditorWarningKind::DroppedUnresolvedImport &&
          warnings[0].diagnostic.related == FixedId(BaseId));
    CHECK(test.Info().openUnresolved.Size() == 1 &&
          test.Info().openUnresolved[0].target == FixedId(DerivedId));
    CHECK(test.Info().openUnresolvedSites.Size() == 2);
    CHECK(test.Save());
    REQUIRE(Link(set, LinkPlace::StructField, ObjectHandle{}));
    CHECK(test.Refuses(DerivedId));

    // 남은 칸을 버리면 더 묻지 않는다. 같은 대상이라도 고쳐 둔 칸은 승인에 들지 않아, 다시 비면
    // 묻는다.
    options.approvedDrops = drops;
    REQUIRE(test.Save(options));
    CHECK(test.Info().openUnresolvedSites.Size() == 1);
    CHECK(test.Save());
    REQUIRE(Link(set, LinkPlace::NestedField, ObjectHandle{}));
    CHECK(test.Refuses(DerivedId));
    REQUIRE(test.Save(options));
    CHECK(test.Info().openUnresolved.IsEmpty() && test.Info().openUnresolvedSites.IsEmpty());
    CHECK(test.Save());
}

// 한 배열에서 잃은 여럿은 저마다 제 순번으로 보인다. 일부를 고치고 나머지를 버린 뒤, 고친 것을
// 되돌리면 다시 거부한다. 버린 것을 채워 저장한 뒤 비워도 그렇다.
TEST(EditorPackageUnresolved_DroppedArrayItems) {
    AssetEnv env;
    REQUIRE(env.Ready());
    UnresolvedScene test(env);
    REQUIRE(test.ready);
    const auto edit = [&](EditorPackageSet& set, auto change) noexcept {
        const ObjectHandle owner = RepresentativeOf(set, LinkId);
        return WithBorrow<ComboAsset>(set.Registry(), owner, [&](ComboAsset& value) noexcept {
            return static_cast<bool>(change(set.Registry(), set.Access(), owner, value.fRefArray));
        });
    };
    for (const uint64 target : {BaseId, BaseId, DerivedId}) {
        REQUIRE(edit(test.scene.set, [&](auto& registry, const auto& access, ObjectHandle owner,
                                         auto& array) noexcept {
            return registry.AddReference(access, owner, array, test.Target(target));
        }));
    }

    REQUIRE(test.Reopen({"Base.rasset", "Derived.rasset"}));
    EditorPackageSet& set = test.reopened;
    const auto put = [&](usize index, ObjectHandle target) noexcept {
        return edit(
            set, [&](auto& registry, const auto& access, ObjectHandle owner, auto& array) noexcept {
                return registry.SetReferenceAt(access, owner, array, index, target);
            });
    };
    Array<EditorUnresolvedReference> listed(env.allocator);
    REQUIRE(set.ListUnresolved(test.Info(), listed));
    REQUIRE(listed.Size() == 3);
    for (usize index = 0; index < 3; ++index) {
        const bool isBase = listed[index].record.target == FixedId(BaseId);
        const StringView location = listed[index].location.View();
        CHECK(isBase
                  ? location == StringView("fRefArray[0]") || location == StringView("fRefArray[1]")
                  : location == StringView("fRefArray[2]"));
    }

    // Base의 한 칸을 고치면 Base는 남은 칸 하나로만 보인다.
    REQUIRE(put(0, test.Leaf()));
    REQUIRE(set.ListUnresolved(test.Info(), listed));
    CHECK(listed.Size() == 2);

    const EditorApprovedDrop drops[] = {
        {.package = FixedId(LinkId), .target = FixedId(BaseId)},
        {.package = FixedId(LinkId), .target = FixedId(DerivedId)},
    };
    EditorSaveOptions options;
    options.approvedDrops = drops;
    REQUIRE(test.Save(options));
    CHECK(set.FirstUnresolved(test.Info()) == nullptr && test.Save());
    REQUIRE(put(0, ObjectHandle{}));
    CHECK(set.FirstUnresolved(test.Info()) != nullptr);

    // 모두 채워 저장하면 버린 수도 없어진다.
    REQUIRE(put(0, test.Leaf()) && put(1, test.Leaf()) && put(2, test.Leaf()));
    CHECK(test.Save());
    REQUIRE(put(1, ObjectHandle{}));
    CHECK(set.FirstUnresolved(test.Info()) != nullptr && !test.Save());
}

// 비울 수 없는 칸은 승인해도 저장할 수 없고, 그 사실이 목록에 보인다. 담은 객체를 버린 자리는
// 이름 없이 남는다.
TEST(EditorPackageUnresolved_RequiredAndLostObject) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SaveScene scene(env, sources);
    REQUIRE(scene.ready);
    auto path = ParseLogicalPath(env.allocator, LinkPath);
    REQUIRE(path && scene.set.Create(path.Value(), IdOf<TestRequiredAsset>(), FixedId(LinkId)) &&
            scene.set.Open(FixedId(BaseId)));
    const ObjectHandle asset = RepresentativeOf(scene.set, LinkId);
    REQUIRE(WithBorrow<TestRequiredAsset>(
        scene.set.Registry(), asset, [&](TestRequiredAsset& value) noexcept {
            return static_cast<bool>(scene.set.Registry().SetReference(
                scene.set.Access(), asset, value.target, RepresentativeOf(scene.set, BaseId)));
        }));
    REQUIRE(scene.set.Save(FixedId(LinkId), scene.lock, EditorSaveOptions{}));
    scene.project.files.Remove("Base.rasset");
    REQUIRE(scene.project.Rebuild());

    EditorPackageSet set(env.allocator, scene.Config(env));
    REQUIRE(set.Initialize() && set.Open(FixedId(LinkId)));
    const EditorPackageInfo* info = set.Find(FixedId(LinkId));
    REQUIRE(info != nullptr);
    Array<EditorUnresolvedReference> listed(env.allocator);
    REQUIRE(set.ListUnresolved(*info, listed));
    REQUIRE(listed.Size() == 1);
    CHECK(listed[0].isRequired && listed[0].location.View() == StringView("target"));
    const EditorApprovedDrop drop[] = {{.package = FixedId(LinkId), .target = FixedId(BaseId)}};
    EditorSaveOptions options;
    options.approvedDrops = drop;
    const usize replaces = scene.project.files.replaces;
    AssetDiagnostic failure;
    CHECK(!set.Save(FixedId(LinkId), scene.lock, options, nullptr, &failure));
    CHECK(failure.code != AssetDiagnosticCode::MissingDependency);
    CHECK(scene.project.files.replaces == replaces && info->openUnresolved.Size() == 1);

    REQUIRE(set.Registry().Discard(set.Access(), RepresentativeOf(set, LinkId)));
    CHECK(set.FirstUnresolved(*info) != nullptr);
    REQUIRE(set.ListUnresolved(*info, listed));
    REQUIRE(listed.Size() == 1);
    CHECK(listed[0].location.IsEmpty() && !listed[0].isRequired);
}

// Required 컨테이너의 원소도 비운 채로 저장할 수 없다. 배열, 맵, 정적 배열이 모두 그렇게 보인다.
TEST(EditorPackageUnresolved_RequiredContainers) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SaveScene scene(env, sources);
    REQUIRE(scene.ready);
    auto path = ParseLogicalPath(env.allocator, LinkPath);
    REQUIRE(path && scene.set.Create(path.Value(), IdOf<ComboRequiredAsset>(), FixedId(LinkId)) &&
            scene.set.Open(FixedId(BaseId)) && scene.set.Open(FixedId(LeafId)));
    const ObjectHandle owner = RepresentativeOf(scene.set, LinkId);
    const ObjectHandle base = RepresentativeOf(scene.set, BaseId);
    const ObjectHandle leaf = RepresentativeOf(scene.set, LeafId);
    ObjectRegistry& registry = scene.set.Registry();
    const ObjectAccessContext access = scene.set.Access();
    REQUIRE(
        WithBorrow<ComboRequiredAsset>(registry, owner, [&](ComboRequiredAsset& value) noexcept {
            const ClassRef<Asset> kind(IdOf<ComboAsset>());
            value.classRef = kind;
            value.classFixed[0] = kind;
            value.classFixed[1] = kind;
            value.need.kind = kind;
            return registry.SetReference(access, owner, value.ref, leaf) &&
                   registry.AddReference(access, owner, value.refArray, leaf) &&
                   registry.AddReference(access, owner, value.refArray, base) &&
                   registry.SetReference(access, owner, value.refFixed[0], leaf) &&
                   registry.SetReference(access, owner, value.refFixed[1], base) &&
                   registry.SetMapReference(access, owner, value.refMap, LinkKey, base) &&
                   registry.SetReference(access, owner, value.needLink.target, leaf) &&
                   value.soft.TryAssign(FixedId(LeafId), "") &&
                   value.softFixed[0].TryAssign(FixedId(LeafId), "") &&
                   value.softFixed[1].TryAssign(FixedId(LeafId), "") &&
                   value.need.asset.TryAssign(FixedId(LeafId), "");
        }));
    REQUIRE(scene.set.Save(FixedId(LinkId), scene.lock, EditorSaveOptions{}));
    scene.project.files.Remove("Base.rasset");
    REQUIRE(scene.project.Rebuild());

    EditorPackageSet set(env.allocator, scene.Config(env));
    REQUIRE(set.Initialize() && set.Open(FixedId(LinkId)));
    const EditorPackageInfo* info = set.Find(FixedId(LinkId));
    REQUIRE(info != nullptr);
    Array<EditorUnresolvedReference> listed(env.allocator);
    REQUIRE(set.ListUnresolved(*info, listed));
    CHECK(listed.Size() == 3);
    for (const EditorUnresolvedReference& reference : listed) {
        CHECK(reference.isRequired && !reference.location.IsEmpty());
    }

    const EditorApprovedDrop drop[] = {{.package = FixedId(LinkId), .target = FixedId(BaseId)}};
    EditorSaveOptions options;
    options.approvedDrops = drop;
    CHECK(!set.Save(FixedId(LinkId), scene.lock, options));
    CHECK(set.FirstUnresolved(*info) != nullptr);
}

// 사본 쓰기는 저장 필드를 채운 뒤의 값으로 본다: 필드가 끊긴 원소를 없애면 쓰고, 남기면 거부하고
// 필드를 되돌린다.
class LinkCopyFields final : public EditorCopyFields {
public:
    explicit LinkCopyFields(bool clears) noexcept : clears_(clears) {
    }

    Result<void> Write(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle asset) noexcept override {
        ComboAsset* value = Pointer<ComboAsset>(registry, asset);
        if (value == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        ++writes;
        return clears_ ? Clear(registry, access, asset) : Result<void>::Success();
    }

    void Restore(ObjectRegistry& registry, const ObjectAccessContext& access,
                 ObjectHandle asset) noexcept override {
        ++restores;
        if (clears_) {
            (void)WithBorrow<ComboAsset>(registry, asset, [&](ComboAsset& value) noexcept {
                return static_cast<bool>(
                    registry.InsertReferenceAt(access, asset, value.fRefArray, 0, {}));
            });
        }
    }

    uint32 writes = 0;
    uint32 restores = 0;

private:
    static Result<void> Clear(ObjectRegistry& registry, const ObjectAccessContext& access,
                              ObjectHandle asset) noexcept {
        const bool cleared =
            WithBorrow<ComboAsset>(registry, asset, [&](ComboAsset& value) noexcept {
                return static_cast<bool>(registry.ClearReferences(access, asset, value.fRefArray));
            });
        return cleared ? Result<void>::Success() : Result<void>::Failure(ErrorCode::NotReady);
    }

    bool clears_ = false;
};

TEST(EditorPackageUnresolved_CopyJudgesWrittenFields) {
    AssetEnv env;
    REQUIRE(env.Ready());
    UnresolvedScene test(env);
    REQUIRE(test.ready && Link(test.scene.set, LinkPlace::RefArray, test.Target(BaseId)));
    REQUIRE(test.Reopen({"Base.rasset"}));
    String copy(env.allocator);
    REQUIRE(copy.TryAssign(test.scene.project.layout.SavedDirectory()) &&
            copy.TryAppend("/Autosaves/Game/Links.rasset"));

    AssetDiagnostic failure;
    CHECK(!test.reopened.WriteCopy(FixedId(LinkId), copy.View(), nullptr, nullptr, &failure));
    CHECK(failure.code == AssetDiagnosticCode::MissingDependency);
    for (const bool clears : {false, true}) {
        LinkCopyFields fields(clears);
        auto written =
            test.reopened.WriteCopy(FixedId(LinkId), copy.View(), &fields, nullptr, &failure);
        CHECK(static_cast<bool>(written) == clears);
        CHECK(fields.writes == 1 && fields.restores == 1);
        CHECK(LinksOf(test.reopened)->fRefArray.Size() == 1);
    }

    CHECK(test.Refuses(BaseId));
}

// 판정하다 할당이 실패하면 끊긴 참조가 아니라 할당 실패로 알린다. 고친 참조라 다시 하면 저장된다.
TEST(EditorPackageUnresolved_JudgingAllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    UnresolvedScene test(env);
    REQUIRE(test.ready && Link(test.scene.set, LinkPlace::MapValue, test.Target(BaseId)));
    REQUIRE(test.Reopen({"Base.rasset"}));
    TaggedFailAllocator failing(env.allocator);
    EditorPackageSet set(failing, test.scene.Config(env));
    REQUIRE(set.Initialize() && set.Open(FixedId(LinkId)) && set.Open(FixedId(LeafId)));
    REQUIRE(Link(set, LinkPlace::MapValue, RepresentativeOf(set, LeafId)));
    const auto countFailures = [&](auto run) noexcept {
        uint32 failures = 0;
        for (uint64 attempt = 1;; ++attempt) {
            AssetDiagnostic failure;
            failing.FailOnAttempt(attempt);
            auto done = run(failure);
            const bool failed = failing.Failed();
            failing.DisableFailure();
            if (done && !failed) {
                return failures;
            }

            if (!done) {
                CHECK(done.Error() == ErrorCode::OutOfMemory &&
                      failure.code == AssetDiagnosticCode::None &&
                      failure.error == ErrorCode::OutOfMemory && failure.asset == FixedId(LinkId));
                ++failures;
            }
        }
    };
    CHECK(countFailures([&](AssetDiagnostic& failure) noexcept {
              return set.CheckWritable(FixedId(LinkId), &failure);
          }) > 0);
    CHECK(countFailures([&](AssetDiagnostic& failure) noexcept {
              return set.Save(FixedId(LinkId), test.scene.lock, {}, nullptr, &failure);
          }) > 0);

    // 오류를 돌려주지 않는 물음은 판정하지 못한 것을 남은 것으로 본다.
    failing.FailOnAttempt(1);
    const PackageUnresolvedImport* left = set.FirstUnresolved(*set.Find(FixedId(LinkId)));
    failing.DisableFailure();
    CHECK(left != nullptr && set.FirstUnresolved(*set.Find(FixedId(LinkId))) == nullptr);
}

} // namespace editor_package_unresolved_tests_file
