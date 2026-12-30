#include "../Private/PrefabContentHash.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabCookFlatten.h>
#include <TestSupport/Test.h>

// 게임 서버와 클라이언트가 같은 prefab을 쿠킹했는지 가리는 해시의 시험이다
// (Docs/Design/GameNetworking 6.69·6.70절). 놓친 칸이 있으면 접속한 뒤에 다른 객체가 만들어지므로
// 칸마다 바꿔 본다. 저장한 prefab에서 쿠킹까지는 PrefabCookTests가 본다.
namespace rocks::prefab_content_hash_tests_file {

using prefab_cook::HashPrefabContent;

namespace {

constexpr Guid IdOf(uint64 value) noexcept {
    return Guid{0x7d02, value};
}

// 해시의 입력을 손으로 만든 것이다. 값은 서로 다르기만 하면 된다.
struct HandMade {
    explicit HandMade(Allocator& allocator) noexcept : fields(allocator) {
        const uint8 body[] = {1, 2, 3};
        REQUIRE(fields.body.TryAppend(Span<const uint8>(body)));
        PrefabNodeInfo node;
        node.node = IdOf(1);
        node.subobject = IdOf(2);
        REQUIRE(fields.nodeInfo.TryPushBack(node));
        WorldBodyType type;
        type.type = IdOf(3);
        type.schemaVersion = 3;
        type.classDefaults.bytes[0] = 7;
        REQUIRE(fields.bodyTypes.TryPushBack(type));
        WorldBodySubobject subobject;
        subobject.owner = IdOf(4);
        subobject.subobject = IdOf(5);
        subobject.defaults.bytes[0] = 9;
        REQUIRE(fields.bodySubobjects.TryPushBack(subobject));
        fields.objectCount = 1;
        PrefabCookedPath path(allocator);
        REQUIRE((path.path.TryPushBack(IdOf(6)) && path.entityPath.TryPushBack(IdOf(7))));
        REQUIRE(path.transforms.TryPushBack(Transform{}));
        path.prefab = AssetId{IdOf(8)};
        REQUIRE(fields.cookedPaths.TryPushBack(Move(path)));
        REQUIRE(fields.cookedNodePaths.TryPushBack(uint32{0}));
        PrefabCookedAlias alias(allocator);
        REQUIRE((alias.from.instancePath.TryPushBack(IdOf(9)) &&
                 alias.to.instancePath.TryPushBack(IdOf(10))));
        alias.from.node = IdOf(11);
        alias.to.node = IdOf(12);
        REQUIRE(fields.cookedAliases.TryPushBack(Move(alias)));
        PrefabCookedPathAlias pathAlias(allocator);
        REQUIRE((pathAlias.from.TryPushBack(IdOf(13)) && pathAlias.to.TryPushBack(IdOf(14))));
        REQUIRE(fields.cookedPathAliases.TryPushBack(Move(pathAlias)));
        PrefabCookedGraph graph(allocator);
        graph.byteCount = 3;
        graph.nodeCount = 1;
        REQUIRE(graph.imports.TryPushBack(uint32{4}));
        REQUIRE(fields.cookedGraphs.TryPushBack(Move(graph)));
    }

    PrefabCookedFields fields;
};

// 한 칸을 바꾼 해시가 바꾸지 않은 것과 다른지다.
template <class Edit>
bool Matters(Edit&& edit) noexcept {
    SystemAllocator allocator;
    HandMade base(allocator);
    HandMade changed(allocator);
    edit(changed.fields);
    auto before = HashPrefabContent(base.fields);
    auto after = HashPrefabContent(changed.fields);
    CHECK((before && after));
    return before && after && before.Value() != after.Value();
}

} // namespace

TEST(PrefabContentHash_CoversTheBodyAndItsTables) {
    using Fields = PrefabCookedFields;
    CHECK(!Matters([](Fields&) noexcept {}));
    CHECK(Matters([](Fields& value) noexcept { value.body[2] = 0; }));
    CHECK(Matters([](Fields& value) noexcept { value.body.Clear(); }));
    // 저장한 byte에 없는 기본값이다. 코드만 다른 두 쪽을 가린다.
    CHECK(Matters([](Fields& value) noexcept { value.bodyTypes[0].type = {}; }));
    CHECK(Matters([](Fields& value) noexcept { value.bodyTypes[0].schemaVersion = 4; }));
    CHECK(Matters([](Fields& value) noexcept { value.bodyTypes[0].classDefaults.bytes[31] = 1; }));
    CHECK(Matters([](Fields& value) noexcept { value.bodyTypes.Clear(); }));
    CHECK(Matters([](Fields& value) noexcept { value.bodySubobjects[0].owner = {}; }));
    CHECK(Matters([](Fields& value) noexcept { value.bodySubobjects[0].subobject = {}; }));
    CHECK(Matters([](Fields& value) noexcept { value.bodySubobjects[0].defaults.bytes[31] = 1; }));
    CHECK(Matters([](Fields& value) noexcept { value.bodySubobjects.Clear(); }));
    CHECK(Matters([](Fields& value) noexcept { value.nodeInfo[0].node = {}; }));
    CHECK(Matters(
        [](Fields& value) noexcept { value.nodeInfo[0].kind = PrefabNodeKind::ClassSubobject; }));
    CHECK(Matters([](Fields& value) noexcept { value.nodeInfo[0].subobject = {}; }));
    CHECK(Matters([](Fields& value) noexcept { value.nodeInfo.Clear(); }));
}

TEST(PrefabContentHash_CoversGraphsAndPaths) {
    using Fields = PrefabCookedFields;
    CHECK(Matters([](Fields& value) noexcept { value.cookedGraphs[0].byteCount = 2; }));
    CHECK(Matters([](Fields& value) noexcept { value.cookedGraphs[0].nodeCount = 2; }));
    CHECK(Matters([](Fields& value) noexcept { value.cookedGraphs[0].imports[0] = 5; }));
    CHECK(Matters([](Fields& value) noexcept { value.cookedGraphs[0].imports.Clear(); }));
    CHECK(Matters([](Fields& value) noexcept { value.cookedGraphs.Clear(); }));

    CHECK(Matters([](Fields& value) noexcept { value.cookedPaths[0].path[0] = {}; }));
    CHECK(Matters([](Fields& value) noexcept { value.cookedPaths[0].entityPath[0] = {}; }));
    // 같은 ID가 다른 칸에 있으면 다른 것이다.
    CHECK(Matters([](Fields& value) noexcept {
        PrefabCookedPath& row = value.cookedPaths[0];
        REQUIRE(row.path.TryPushBack(row.entityPath[0]));
        row.entityPath.Clear();
    }));
    CHECK(Matters([](Fields& value) noexcept { value.cookedPaths[0].prefab = {}; }));
    CHECK(Matters([](Fields& value) noexcept { value.cookedPaths[0].transforms.Clear(); }));
    CHECK(Matters([](Fields& value) noexcept { value.cookedPaths.Clear(); }));
    CHECK(Matters([](Fields& value) noexcept { value.cookedNodePaths[0] = 1; }));
    CHECK(Matters([](Fields& value) noexcept { value.cookedNodePaths.Clear(); }));
}

TEST(PrefabContentHash_CoversEveryNumberOfAPlace) {
    double Quatd::* const rotation[] = {&Quatd::x, &Quatd::y, &Quatd::z, &Quatd::w};
    for (double Quatd::* const number : rotation) {
        CHECK(Matters([number](PrefabCookedFields& value) noexcept {
            value.cookedPaths[0].transforms[0].rotation.*number = 0.5;
        }));
    }

    double Vec3d::* const axes[] = {&Vec3d::x, &Vec3d::y, &Vec3d::z};
    for (double Vec3d::* const axis : axes) {
        CHECK(Matters([axis](PrefabCookedFields& value) noexcept {
            value.cookedPaths[0].transforms[0].translation.*axis = 0.5;
        }));
        CHECK(Matters([axis](PrefabCookedFields& value) noexcept {
            value.cookedPaths[0].transforms[0].scale.*axis = 0.5;
        }));
    }
}

TEST(PrefabContentHash_CoversAliases) {
    using Fields = PrefabCookedFields;
    CHECK(Matters([](Fields& value) noexcept { value.cookedAliases[0].from.node = {}; }));
    CHECK(
        Matters([](Fields& value) noexcept { value.cookedAliases[0].from.instancePath[0] = {}; }));
    CHECK(Matters([](Fields& value) noexcept { value.cookedAliases[0].to.node = {}; }));
    CHECK(Matters([](Fields& value) noexcept { value.cookedAliases[0].to.instancePath[0] = {}; }));
    CHECK(Matters([](Fields& value) noexcept { value.cookedAliases.Clear(); }));
    CHECK(Matters([](Fields& value) noexcept { value.cookedPathAliases[0].from[0] = {}; }));
    CHECK(Matters([](Fields& value) noexcept { value.cookedPathAliases[0].to[0] = {}; }));
    CHECK(Matters([](Fields& value) noexcept { value.cookedPathAliases.Clear(); }));
}

// 편집 원본에서 나온 개정이다. EditorOnly 값을 고쳐도 달라진다.
TEST(PrefabContentHash_LeavesOutTheRevision) {
    CHECK(!Matters([](PrefabCookedFields& value) noexcept { value.cookedRevision.bytes[0] = 1; }));
}

} // namespace rocks::prefab_content_hash_tests_file
