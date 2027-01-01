#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/WholeValueFixture.generated.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include "GraphTestSupport.h"
#include "RevertTestSupport.h"

// 값 통째 되돌리기 시험이다(Docs/Design/WholeValueRevert.ko.md 4절, fixture
// ReflectionTestFixtures/WholeValueFixture.h): 배열·정적 배열·Set·Map·InstancedStruct·PropertyBag을
// 다른 객체 Record나 클래스 기본값으로 되돌린다. 되돌린 객체의 저장 Record가 기준과 byte가 같은지
// 본다.
using namespace rocks;
namespace whole_value_revert_tests_file {

using namespace test::revert;
using reflection_fixture::WholeHolder;
using reflection_fixture::WholeItem;
using reflection_fixture::WholeMode;
using reflection_fixture::WholePoint;

namespace {

// 원소 안 ReadOnly·Transient 멤버에 넣는 값이다(기본값은 5와 6).
constexpr int32 WholeSealed = 50;
constexpr int32 WholeScratch = 60;

// Name 풀이 있는 Registry 하나와 형식들이다.
struct WholeWorld {
    WholeWorld(Allocator& allocator, uint64 id) noexcept
        : types(allocator), names(allocator),
          objects(allocator, types.types, {0x57484F4C45, id}, Options(names)) {
    }

    static RegistryOptions Options(NamePool& names) noexcept {
        if (!names.Initialize()) {
            platform::Fatal("test name pool failed");
        }

        RegistryOptions options;
        options.names = &names;
        return options;
    }

    template <class T>
    RootRef<T> New() noexcept {
        auto made = objects.NewObject<T>(objects.OwnerAccess(), TypeIdOf<T>());
        if (!made) {
            platform::Fatal("test object creation failed");
        }

        return Move(made.Value());
    }

    Name Tag(StringView text) noexcept {
        auto name = names.TryIntern(text);
        if (!name) {
            platform::Fatal("test name intern failed");
        }

        return name.Value();
    }

    RevertFixture types;
    NamePool names;
    ObjectRegistry objects;
};

WholePoint MakePoint(int32 seed) noexcept {
    WholePoint point;
    point.x = seed;
    point.y = seed + 1;
    point.sealed = WholeSealed;
    point.scratch = WholeScratch;
    return point;
}

// 멤버를 모두 기본값이 아닌 값으로 채운 원소다(weak 참조는 target).
WholeItem MakeItem(WholeWorld& world, int32 seed, ObjectHandle target) noexcept {
    Allocator& storage = world.objects.ObjectAllocator();
    WholeItem item(storage);
    item.count = seed;
    CHECK(item.label.TryAssign("an item label long enough to live on the heap"));
    item.tag = world.Tag(seed % 2 == 0 ? StringView("Even") : StringView("Odd"));
    item.mode = WholeMode::Loud;
    item.leaf.value = seed * 2;
    for (int32 index = 0; index < 2; ++index) {
        CHECK(item.leaf.numbers.TryPushBack(seed + index));
        CHECK(item.points.TryPushBack(MakePoint(seed + index)));
        CHECK(item.spots.Insert(seed - index, MakePoint(seed - index)));
    }

    item.maybe.Emplace(MakePoint(seed));
    item.target = WeakObjectRef<Object>(target);
    return item;
}

} // namespace

// struct 원소 배열(안쪽 struct·배열·Map·문자열·Name·enum·Optional·weak 참조 포함)을 다른 객체
// Record로 되돌린다: 원소가 늘 때, 줄 때, 기준이 빈 배열일 때. 저장 Record가 기준과 같고, 저장하지
// 않는 멤버는 옛 값이 아니라 기본값이다.
TEST(ClassDefaultsRevert_WholeValueStructArray) {
    SystemAllocator allocator;
    WholeWorld world(allocator, 1);
    {
        const Guid items[] = {world.types.Path(TypeIdOf<WholeHolder>(), "items").steps[0].fieldId};
        struct Counts {
            int32 baseline;
            int32 current;
        };

        for (const Counts counts : {Counts{3, 1}, Counts{1, 3}, Counts{0, 2}}) {
            auto source = world.New<WholeHolder>();
            auto target = world.New<WholeHolder>();
            ObjectHandle handle = target.Handle();
            const auto fill = [&](ObjectHandle owner, int32 count, int32 seed) noexcept {
                EditNative<WholeHolder>(world.objects, owner, [&](WholeHolder& value) noexcept {
                    for (int32 index = 0; index < count; ++index) {
                        REQUIRE(value.items.TryPushBack(MakeItem(world, seed + index, owner)));
                    }
                });
            };
            fill(source.Handle(), counts.baseline, 10);
            fill(handle, counts.current, 70);
            const Array<uint8> graph = SaveAll(allocator, world.objects, source.Handle());
            const Span<const uint8> record = NodeRecord(graph.View());
            const auto reverted =
                RevertTo(allocator, world.objects, handle, record, items, &ResolveFirst, &handle);
            CHECK(reverted);
            const Array<uint8> after = SaveAll(allocator, world.objects, handle);
            CHECK(test::graph::SameBytes(NodeRecord(after.View()), record));
            EditNative<WholeHolder>(world.objects, handle, [&](WholeHolder& value) noexcept {
                CHECK(value.items.Size() == static_cast<usize>(counts.baseline));
                for (const WholeItem& item : value.items) {
                    CHECK(item.points.Size() == 2 && item.points[0].sealed == WholeSealed);
                    CHECK(item.points.Size() == 2 &&
                          item.points[0].scratch == WholePoint{}.scratch);
                    CHECK(item.target.Handle() == handle);
                }
            });
        }

        CHECK(world.objects.Shutdown(world.objects.OwnerAccess()));
    }
}

} // namespace whole_value_revert_tests_file
