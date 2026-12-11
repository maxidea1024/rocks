#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Tags/TagDictionaryBuilder.h>
#include <Tags/TagValues.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/Level.h>
#include <World/World.h>
#include <WorldTestFixtures/TagFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// World의 계층 태그 사전 시험이다(Docs/Design/TagDictionary.ko.md 7절·11.3절 TD2b): WorldDesc가 준
// 사전을 World::Tags()가 돌려주고(없으면 nullptr), Tag·TagSet 필드가 Level 그래프 저장·로드를
// 왕복하며 다시 읽은 값이 같은 사전에서 같은 실행 번호로 풀린다.
using namespace rocks;
namespace world_tag_dictionary_tests_file {

using namespace rocks::tags;
using world_fixture::TaggedActor;

namespace {

constexpr uint64 TagWorldContextHigh = 0x5441475744494354ull;
constexpr uint64 LoadedTagContextHigh = 0x5441474c4f414445ull;

struct DictionaryWorld {
    explicit DictionaryWorld(const TagDictionary* dictionary) noexcept
        : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "TagDictionary";
        desc.context = {TagWorldContextHigh, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.tags = dictionary;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~DictionaryWorld() {
        if (world) {
            CHECK(world->Shutdown().IsOk());
        }

        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    bool Ready() noexcept {
        return registered && world && world->Initialize().IsOk();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
    bool registered = false;
};

} // namespace

TEST(WorldTagDictionary_BorrowedDictionary) {
    SystemAllocator allocator;
    TagDictionary dictionary(allocator);
    {
        DictionaryWorld fixture(&dictionary);
        REQUIRE(fixture.Ready());
        CHECK(fixture.world->Tags() == &dictionary);
    }

    DictionaryWorld none(nullptr);
    REQUIRE(none.Ready());
    CHECK(none.world->Tags() == nullptr);
}

TEST(WorldTagDictionary_TagFieldsSaveRoundTrip) {
    SystemAllocator allocator;
    TagDictionaryBuilder builder(allocator);
    REQUIRE(builder.TryAddText(
        R"({ tags: [ { name: "Team.Red" }, { name: "Trait.Brave" }, { name: "Trait.Quick" } ] })",
        "Main.json5"));
    TagDictionary dictionary(allocator);
    StringBuilder<128> report(allocator);
    REQUIRE(builder.TryBuild(dictionary, report));
    const TagId red = dictionary.Find("Team.Red");
    const TagId brave = dictionary.Find("Trait.Brave");
    const TagId quick = dictionary.Find("Trait.Quick");

    DictionaryWorld fixture(&dictionary);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto actor = world.SpawnActor<TaggedActor>();
    REQUIRE(actor);
    {
        auto resolved = world.Objects().Resolve<TaggedActor>(world.Access(), actor.Value());
        REQUIRE(resolved);
        auto pointer = resolved.Value().Get();
        REQUIRE(pointer);
        TaggedActor& tagged = *pointer.Value();
        tagged.team = FromTagId(dictionary, red);
        TagIdSet traits(dictionary, allocator);
        REQUIRE(traits.TryAdd(quick));
        REQUIRE(traits.TryAdd(brave));
        REQUIRE(TryFromTagIdSet(traits, tagged.traits));
        // 사전에 없는 id도 그대로 저장된다(TDD7).
        REQUIRE(tagged.traits.tags.TryPushBack(Tag{Guid{5, 6}}));
    }

    Array<uint8> saved(allocator);
    {
        auto bytes =
            SaveObjectGraph(allocator, world.Objects(), world.Access(), world.PersistentLevel());
        REQUIRE(bytes);
        saved = Move(bytes.Value());
    }

    ObjectRegistry loaded(allocator, fixture.types, {LoadedTagContextHigh, 1});
    const auto access = loaded.OwnerAccess();
    auto root = LoadObjectGraph(allocator, loaded, fixture.types, access, saved.View());
    REQUIRE(root);
    bool checked = false;
    {
        auto level = loaded.Resolve<Level>(access, root.Value().Handle());
        REQUIRE(level);
        auto levelPointer = level.Value().Get();
        REQUIRE(levelPointer);
        for (const ObjectHandle handle : levelPointer.Value()->Actors()) {
            auto tagged = loaded.Resolve<TaggedActor>(access, handle);
            if (!tagged) {
                continue;
            }

            auto pointer = tagged.Value().Get();
            REQUIRE(pointer);
            CHECK(Resolve(dictionary, pointer.Value()->team) == red);
            REQUIRE(pointer.Value()->traits.tags.Size() == 3);
            CHECK((pointer.Value()->traits.tags[2] == Tag{Guid{5, 6}}));
            TagIdSet traits(dictionary, allocator);
            const auto unknown = TryToTagIdSet(dictionary, pointer.Value()->traits, traits);
            REQUIRE(unknown);
            CHECK(unknown.Value() == 1);
            CHECK(traits.HasExact(brave));
            CHECK(traits.HasExact(quick));
            CHECK(traits.Has(dictionary.Find("Trait")));
            checked = true;
        }
    }

    CHECK(checked);
    root.Value().Reset();
    CHECK(loaded.Shutdown(access).IsOk());
}

} // namespace world_tag_dictionary_tests_file
