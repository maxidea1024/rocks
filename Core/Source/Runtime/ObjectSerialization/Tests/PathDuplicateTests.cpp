#include <ReflectionTestFixtures/ArrayFixture.generated.h>
#include <ReflectionTestFixtures/PathFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/StaticArrayFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/PropertyPath.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>

// 배열 원소 복제 PathDuplicateElement 시험이다(Docs/Design/ReflectionExtensions.ko.md 27절 —
// Strata ST6b3b4). MetaCompiler 생성 경로 thunk(ArrayFixture·PathFixture·StaticArrayFixture)로:
// 단일 값 원소(정수·String·enum)는 같은 값을 바로 뒤에 넣고, struct 원소(String·Array 멤버)는
// 깊은 사본이라 사본을 고쳐도 원본이 그대로이며, 용량 안·용량 성장 두 게시 경로가 같은 결과다.
// 오류(IndexRequired·IndexOutOfRange·FixedLength·ReadOnly·TooManyElements·NotCopyable)와 할당
// 실패 때 대상 불변, PathElementDuplicable의 판정, ObjectRefArray 원소 복제(같은 대상을 한 번 더 —
// Registry 간선)를 본다. InstancedStruct 원소·런타임 배열·검증
// hook struct 원소는 InstancedStructPathTests·ErasedExternalFieldTests·ValidateHookPathTests에
// 있다.
using namespace rocks;
namespace path_duplicate_tests_file {

using reflection_fixture::ArrayOwner;
using reflection_fixture::ArrayTag;
using reflection_fixture::FixedOwner;
using reflection_fixture::PathOwner;
using reflection_fixture::TextureGroup;

namespace {

ErrorCode ErrorOf(const Result<void>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 정한 번째 할당을 실패시키는 allocator다(0이면 실패시키지 않는다).
class FailingAllocator final : public Allocator {
public:
    explicit FailingAllocator(Allocator& inner) noexcept : inner_(inner) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        ++allocations;
        if (failAt != 0 && allocations == failAt) {
            return Result<void*>::Failure(ErrorCode::OutOfMemory);
        }

        return inner_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return inner_.Deallocate(address);
    }

    uint64 allocations = 0;
    uint64 failAt = 0;

private:
    Allocator& inner_;
};

// 생성 fixture 모듈을 등록한 타입·객체 Registry다(소멸 때 해제·Shutdown).
struct World {
    explicit World(Allocator& objectAllocator) noexcept
        : types(system), registration(types, system), objects(objectAllocator, types, {0x5044, 1}),
          access(objects.OwnerAccess()) {
        REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    }

    ~World() {
        CHECK(objects.Shutdown(access));
        REQUIRE(registration.Unregister());
        CHECK(types.Shutdown());
    }

    template <class T>
    RootRef<T> Make() noexcept {
        auto created = objects.NewObject<T>(access, TypeIdOf<T>());
        if (!created) {
            platform::Fatal("test object creation failed");
        }

        return Move(created.Value());
    }

    // 문자열 경로를 객체 문맥으로 해석한다(실패하면 시험 실패).
    PropertyPathBuffer Parse(ObjectHandle handle, const char* text) noexcept {
        PropertyPathBuffer path;
        CHECK(ParsePropertyPath(objects, access, handle, StringView(text), path));
        return path;
    }

    Result<void> Duplicate(ObjectHandle handle, const char* text,
                           PropertyPathFailure* failure = nullptr) noexcept {
        const PropertyPathBuffer path = Parse(handle, text);
        return PathDuplicateElement(objects, access, handle, path.View(), failure);
    }

    // 해석한 필드 끝의 PathElementDuplicable 판정이다(스키마는 등록이 쥔다 — 경로 lease는 판정
    // 뒤 놓는다).
    bool Duplicable(ObjectHandle handle, const char* text) noexcept {
        const PropertyPathBuffer path = Parse(handle, text);
        PathFieldChain chain;
        if (!ResolvePathFields(objects, access, handle, path.View(), chain)) {
            CHECK(false);
            return false;
        }

        auto result = PathElementDuplicable(types, *chain.fields[chain.count - 1]);
        CHECK(result);
        return result && result.Value();
    }

    template <class T, class Visit>
    void With(ObjectHandle handle, Visit&& visit) noexcept {
        auto borrowed = objects.Resolve<T>(access, handle);
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        visit(*value.Value());
    }

    SystemAllocator system;
    TypeRegistry types;
    ModuleRegistration registration;
    ObjectRegistry objects;
    ObjectAccessContext access;
};

// 고정 길이 label을 담은 tag다(긴 label은 heap 버퍼가 필요하다 — 깊은 복사가 할당한다).
void PushTag(ArrayOwner& owner, uint32 id, const char* label, uint16 code) noexcept {
    ArrayTag tag(owner.tags.GetAllocator());
    tag.id = id;
    REQUIRE(tag.label.TryAssign(StringView(label)));
    REQUIRE(tag.codes.TryPushBack(code));
    REQUIRE(owner.tags.TryPushBack(Move(tag)));
}

constexpr const char* LongLabel = "a tag label long enough to need its own heap buffer";

} // namespace

// 단일 값 원소(정수·String·enum)는 같은 값을 바로 뒤에 넣는다(용량 안·용량 성장 모두). 결과
// 배열은 UE DuplicateArrayEntry와 같다(같은 값이 index·index + 1).
TEST(PathDuplicate_SingleValueElements) {
    SystemAllocator objectAllocator;
    World world(objectAllocator);
    RootRef<ArrayOwner> owner = world.Make<ArrayOwner>();
    const ObjectHandle handle = owner.Handle();
    world.With<ArrayOwner>(handle, [](ArrayOwner& value) noexcept {
        REQUIRE(value.ints.TryReserve(8));
        REQUIRE(value.ints.TryPushBack(5));
        REQUIRE(value.ints.TryPushBack(7));
        REQUIRE(value.names.TryPushBack(String(value.names.GetAllocator())));
        REQUIRE(value.names[value.names.Size() - 1].TryAssign(StringView(LongLabel)));
        REQUIRE(value.groups.TryPushBack(TextureGroup::World));
        REQUIRE(value.groups.TryPushBack(static_cast<TextureGroup>(7)));
    });

    // 용량 안(ints는 8칸 예약) — 가운데 원소.
    REQUIRE(world.Duplicate(handle, "ints[0]"));
    // 용량 성장(names는 1칸 — 끝 원소), enum 끝 원소.
    REQUIRE(world.Duplicate(handle, "names[0]"));
    REQUIRE(world.Duplicate(handle, "groups[1]"));
    world.With<ArrayOwner>(handle, [](ArrayOwner& value) noexcept {
        CHECK(value.ints.Size() == 3 && value.ints[0] == 5 && value.ints[1] == 5 &&
              value.ints[2] == 7);
        CHECK(value.ints.Capacity() == 8);
        REQUIRE(value.names.Size() == 2);
        CHECK(value.names[0].View() == StringView(LongLabel) &&
              value.names[1].View() == StringView(LongLabel));
        CHECK(value.names[0].Data() != value.names[1].Data());
        CHECK(value.groups.Size() == 3 && value.groups[1] == static_cast<TextureGroup>(7) &&
              value.groups[2] == static_cast<TextureGroup>(7));
    });
}

// struct 원소는 깊은 사본이다: String·Array 멤버가 새 저장소라 사본을 고쳐도 원본이 그대로다.
TEST(PathDuplicate_StructElementsAreDeepCopies) {
    SystemAllocator objectAllocator;
    World world(objectAllocator);
    RootRef<ArrayOwner> owner = world.Make<ArrayOwner>();
    const ObjectHandle handle = owner.Handle();
    world.With<ArrayOwner>(handle, [](ArrayOwner& value) noexcept {
        PushTag(value, 3, LongLabel, 11);
        PushTag(value, 4, "short", 12);
    });

    REQUIRE(world.Duplicate(handle, "tags[0]"));
    FieldValue label(world.system);
    label.kind = ValueKind::Utf8String;
    REQUIRE(label.string.TryAssign(StringView("changed copy")));
    const PropertyPathBuffer copyLabel = world.Parse(handle, "tags[1].label");
    REQUIRE(PathWrite(world.objects, world.access, handle, copyLabel.View(), label));
    FieldValue code(world.system);
    code.kind = ValueKind::UInt16;
    code.unsignedInteger = 99;
    const PropertyPathBuffer copyCode = world.Parse(handle, "tags[1].codes[0]");
    REQUIRE(PathWrite(world.objects, world.access, handle, copyCode.View(), code));
    world.With<ArrayOwner>(handle, [](ArrayOwner& value) noexcept {
        REQUIRE(value.tags.Size() == 3);
        CHECK(value.tags[0].id == 3 && value.tags[1].id == 3 && value.tags[2].id == 4);
        CHECK(value.tags[0].label.View() == StringView(LongLabel));
        CHECK(value.tags[1].label.View() == StringView("changed copy"));
        CHECK(value.tags[0].codes.Size() == 1 && value.tags[0].codes[0] == 11);
        CHECK(value.tags[1].codes.Size() == 1 && value.tags[1].codes[0] == 99);
        CHECK(value.tags[2].label.View() == StringView("short"));
    });
}

// 오류: index 없는 끝 IndexRequired, 원소 없는 index(길이와 같은 index 포함) IndexOutOfRange,
// 정적 배열 FixedLength, ReadOnly 배열 ReadOnly, MaxElements 초과 TooManyElements, StructRefArray
// 원소 NotCopyable. 실패하면 배열은 그대로다. ObjectRefArray 원소는 같은 대상을 바로 뒤에 넣는다.
TEST(PathDuplicate_Rejections) {
    SystemAllocator objectAllocator;
    World world(objectAllocator);
    RootRef<ArrayOwner> owner = world.Make<ArrayOwner>();
    RootRef<ArrayOwner> peer = world.Make<ArrayOwner>();
    RootRef<PathOwner> paths = world.Make<PathOwner>();
    RootRef<FixedOwner> fixed = world.Make<FixedOwner>();
    const ObjectHandle handle = owner.Handle();
    world.With<ArrayOwner>(handle, [](ArrayOwner& value) noexcept {
        REQUIRE(value.ints.TryPushBack(1));
        for (uint32 index = 0; index < 4; ++index) {
            REQUIRE(value.names.TryPushBack(String(value.names.GetAllocator())));
        }
    });

    const PropertyPathBuffer link = world.Parse(handle, "links[0]");
    FieldValue target(world.system);
    target.kind = ValueKind::ObjectReference;
    target.reference = peer.Handle();
    REQUIRE(PathInsertElement(world.objects, world.access, handle, link.View(), &target));
    const PropertyPathBuffer slot = world.Parse(handle, "slots[0]");
    REQUIRE(PathInsertElement(world.objects, world.access, handle, slot.View(), nullptr));
    world.With<PathOwner>(paths.Handle(),
                          [](PathOwner& value) noexcept { REQUIRE(value.locked.TryPushBack(2)); });

    struct Case {
        ObjectHandle object;
        const char* path;
        ErrorCode error;
        PropertyPathError reason;
    };
    const Case cases[] = {
        {handle, "ints", ErrorCode::InvalidArgument, PropertyPathError::IndexRequired},
        {handle, "ints[1]", ErrorCode::InvalidArgument, PropertyPathError::IndexOutOfRange},
        {handle, "ints[5]", ErrorCode::InvalidArgument, PropertyPathError::IndexOutOfRange},
        {fixed.Handle(), "ints[0]", ErrorCode::Unsupported, PropertyPathError::FixedLength},
        {paths.Handle(), "locked[0]", ErrorCode::Unsupported, PropertyPathError::ReadOnly},
        {handle, "names[0]", ErrorCode::CapacityExceeded, PropertyPathError::TooManyElements},
        {handle, "slots[0]", ErrorCode::Unsupported, PropertyPathError::NotCopyable},
    };
    for (const Case& item : cases) {
        PropertyPathFailure failure;
        CHECK(ErrorOf(world.Duplicate(item.object, item.path, &failure)) == item.error);
        CHECK(failure.reason == item.reason);
    }

    world.With<ArrayOwner>(handle, [](ArrayOwner& value) noexcept {
        CHECK(value.ints.Size() == 1 && value.names.Size() == 4);
        CHECK(value.links.Size() == 1 && value.slots.Size() == 1);
    });

    // ObjectRefArray: 같은 대상을 바로 뒤에 한 번 더 넣는다(UE CopyCompleteValue — 포인터 복사).
    REQUIRE(world.Duplicate(handle, "links[0]"));
    PropertyPathFailure outside;
    CHECK(ErrorOf(world.Duplicate(handle, "links[2]", &outside)) == ErrorCode::InvalidArgument);
    CHECK(outside.reason == PropertyPathError::IndexOutOfRange);
    const ObjectHandle peerHandle = peer.Handle();
    world.With<ArrayOwner>(handle, [&](ArrayOwner& value) noexcept {
        REQUIRE(value.links.Size() == 2);
        CHECK(value.links[0] == peerHandle && value.links[1] == peerHandle);
    });
    world.With<PathOwner>(paths.Handle(),
                          [](PathOwner& value) noexcept { CHECK(value.locked.Size() == 1); });

    // 편집기가 연산 전에 거르는 판정이다(Registry 컨테이너 원소만 거짓, 배열이 아니면 거짓).
    const auto duplicable = [&](ObjectHandle object, const char* text) noexcept {
        return world.Duplicable(object, text);
    };
    CHECK(duplicable(handle, "ints") && duplicable(handle, "names") && duplicable(handle, "tags"));
    CHECK(duplicable(handle, "groups") && duplicable(handle, "points"));
    CHECK(duplicable(handle, "links") && duplicable(handle, "required"));
    CHECK(!duplicable(handle, "slots") && !duplicable(fixed.Handle(), "ints"));
    CHECK(!duplicable(handle, "bundle"));
}

// 연산 안의 할당을 차례로 하나씩 실패시킨다: 실패마다 OutOfMemory이고 배열과 원본 원소는
// 그대로다. 끝내 성공하면 사본이 하나 늘어 있다. 용량 안(4칸 예약)과 용량 성장(1칸) 둘 다 본다.
TEST(PathDuplicate_AllocationFailureLeavesTargetUnchanged) {
    constexpr uint64 MaxAttempts = 64;
    const usize reserves[] = {4, 1};
    for (const usize reserve : reserves) {
        SystemAllocator inner;
        FailingAllocator objectAllocator(inner);
        World world(objectAllocator);
        RootRef<ArrayOwner> owner = world.Make<ArrayOwner>();
        const ObjectHandle handle = owner.Handle();
        world.With<ArrayOwner>(handle, [&](ArrayOwner& value) noexcept {
            REQUIRE(value.tags.TryReserve(reserve));
            PushTag(value, 8, LongLabel, 21);
        });

        const PropertyPathBuffer path = world.Parse(handle, "tags[0]");
        uint64 failures = 0;
        for (uint64 attempt = 1;; ++attempt) {
            REQUIRE(attempt <= MaxAttempts);
            objectAllocator.failAt = objectAllocator.allocations + attempt;
            auto duplicated =
                PathDuplicateElement(world.objects, world.access, handle, path.View());
            objectAllocator.failAt = 0;
            if (duplicated) {
                break;
            }

            ++failures;
            CHECK(duplicated.Error() == ErrorCode::OutOfMemory);
            world.With<ArrayOwner>(handle, [](ArrayOwner& value) noexcept {
                REQUIRE(value.tags.Size() == 1);
                CHECK(value.tags[0].id == 8 && value.tags[0].label.View() == StringView(LongLabel));
                CHECK(value.tags[0].codes.Size() == 1 && value.tags[0].codes[0] == 21);
            });
        }

        CHECK(failures > 0);
        world.With<ArrayOwner>(handle, [](ArrayOwner& value) noexcept {
            REQUIRE(value.tags.Size() == 2);
            CHECK(value.tags[1].id == 8 && value.tags[1].label.View() == StringView(LongLabel));
            CHECK(value.tags[1].codes.Size() == 1 && value.tags[1].codes[0] == 21);
        });
    }
}

} // namespace path_duplicate_tests_file
