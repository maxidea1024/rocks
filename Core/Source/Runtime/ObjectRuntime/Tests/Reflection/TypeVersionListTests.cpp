#include <ReflectionTestFixtures/ArrayFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Thread.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// TypeRegistry 타입 목록 시험이다(Docs/Design/AssetSystem 10.2절 "A4c 구현 세부" 기반 보강
// 1): 빈 Registry, 종류마다(클래스·struct·enum — enum 버전 0) TypeId 순, 해제 뒤 빠짐, 다른 스레드
// WrongThread, Shutdown 뒤 ShuttingDown, 할당 실패(out은 빈다), out을 비우고 채움.
using namespace rocks;
using namespace rocks::reflection_fixture;

namespace type_version_list_tests_file {

namespace {

// 스크립트 표지 시험의 클래스와 struct다.
struct ScriptFlagObject final : Object {};

struct ScriptFlagValue {
    int32 value = 0;
};

bool Sorted(const Array<TypeVersionEntry>& list) noexcept {
    for (usize index = 1; index < list.Size(); ++index) {
        if (!GuidLess(list[index - 1].type, list[index].type)) {
            return false;
        }
    }

    return true;
}

const TypeVersionEntry* Find(const Array<TypeVersionEntry>& list, TypeId type) noexcept {
    for (const TypeVersionEntry& entry : list) {
        if (entry.type == type) {
            return &entry;
        }
    }

    return nullptr;
}

ErrorCode ListOnWorker(const TypeRegistry& types, Array<TypeVersionEntry>& out) noexcept {
    struct Foreign {
        const TypeRegistry* types;
        Array<TypeVersionEntry>* out;
        ErrorCode error = ErrorCode::None;
    } foreign{&types, &out};
    platform::Thread thread;
    auto entry = [](void* context) noexcept {
        auto* state = static_cast<Foreign*>(context);
        auto listed = state->types->ListTypeVersions(*state->out);
        state->error = listed ? ErrorCode::None : listed.Error();
    };
    if (thread.Start(entry, &foreign) != platform::ThreadStatus::Success) {
        return ErrorCode::DependencyFailed;
    }

    if (thread.Join() != platform::ThreadStatus::Success) {
        return ErrorCode::DependencyFailed;
    }

    return foreign.error;
}

} // namespace

// 목록: 빈 Registry는 빈 목록, 클래스·struct·enum이 TypeId 순으로 종류·스키마 버전과 함께 나온다
// (enum은 0). 해제한 타입은 빠지고 out은 비우고 채운다.
TEST(TypeRegistry_ListTypeVersions) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    Array<TypeVersionEntry> list(allocator);
    REQUIRE(list.TryPushBack(TypeVersionEntry{Guid{9, 9}, TypeKind::Struct, 3}));
    REQUIRE(types.ListTypeVersions(list));
    CHECK(list.IsEmpty());

    auto group = GeneratedType<TextureGroup>::Register(types);
    auto bias = GeneratedType<Bias>::Register(types);
    auto channels = GeneratedType<Channels>::Register(types);
    auto owner = GeneratedType<EnumFields>::Register(types);
    auto tag = GeneratedType<ArrayTag>::Register(types);
    REQUIRE(group && bias && channels && owner && tag);
    REQUIRE(types.ListTypeVersions(list));
    REQUIRE(list.Size() == 5);
    CHECK(Sorted(list));
    const TypeVersionEntry* enumEntry = Find(list, TypeIdOf<TextureGroup>());
    const TypeVersionEntry* classEntry = Find(list, TypeIdOf<EnumFields>());
    const TypeVersionEntry* structEntry = Find(list, TypeIdOf<ArrayTag>());
    REQUIRE(enumEntry != nullptr && classEntry != nullptr && structEntry != nullptr);
    CHECK(enumEntry->kind == TypeKind::Enum && enumEntry->version == 0);
    CHECK(classEntry->kind == TypeKind::Class &&
          classEntry->version == GeneratedType<EnumFields>::Schema().version);
    CHECK(structEntry->kind == TypeKind::Struct &&
          structEntry->version == GeneratedType<ArrayTag>::Schema().version);

    REQUIRE(types.Unregister(tag.Value()));
    REQUIRE(types.ListTypeVersions(list));
    CHECK(list.Size() == 4 && Find(list, TypeIdOf<ArrayTag>()) == nullptr && Sorted(list));
    CHECK(types.Shutdown());
}

// 스크립트 표지(Docs/Design/ScriptRuntime/54-EI11.ko.md 54.6절 11b-D7): 클래스·struct·enum이
// 표지를 받고 목록 항목의 script가 그것만 참이다. enum의 모르는 표지는 여전히 거부한다.
TEST(TypeRegistry_ScriptTypes) {
    constexpr TypeId ScriptClassId{0x5343524950544c53ull, 1};
    constexpr TypeId ScriptStructId{0x5343524950544c53ull, 2};
    constexpr TypeId ScriptEnumId{0x5343524950544c53ull, 3};
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    // Enum 필드가 가리키는 enum을 먼저 등록한다.
    auto group = GeneratedType<TextureGroup>::Register(types);
    auto bias = GeneratedType<Bias>::Register(types);
    auto channels = GeneratedType<Channels>::Register(types);
    REQUIRE(group && bias && channels);
    auto native = GeneratedType<EnumFields>::Register(types);
    REQUIRE(native);

    TypeSchema classSchema{ScriptClassId, 1, {}, {"ScriptClass", 11}};
    classSchema.flags = static_cast<uint32>(TypeFlags::Script);
    auto scriptClass = types.Register(classSchema, MakeRuntimeTypeOps<ScriptFlagObject>());
    REQUIRE(scriptClass);
    TypeSchema structSchema{ScriptStructId, 1, {}, {"ScriptStruct", 12}};
    structSchema.flags = static_cast<uint32>(TypeFlags::Script);
    auto scriptStruct = types.RegisterStruct(structSchema, MakeRuntimeStructOps<ScriptFlagValue>());
    REQUIRE(scriptStruct);
    static const char Marker = 0;
    const EnumeratorSchema values[] = {{{"One", 3}, {}, {}, 0, 0}};
    EnumSchema enumSchema{ScriptEnumId,
                          {"ScriptEnum", 10},
                          ValueKind::UInt8,
                          static_cast<uint32>(EnumFlags::Script) << 1,
                          Span<const EnumeratorSchema>(values, 1),
                          {}};
    CHECK(types.RegisterEnum(enumSchema, RuntimeEnumOps{&Marker, {}}).Error() ==
          ErrorCode::InvalidArgument);
    enumSchema.flags = static_cast<uint32>(EnumFlags::Script);
    auto scriptEnum = types.RegisterEnum(enumSchema, RuntimeEnumOps{&Marker, {}});
    REQUIRE(scriptEnum);

    Array<TypeVersionEntry> list(allocator);
    REQUIRE(types.ListTypeVersions(list));
    REQUIRE(list.Size() == 7);
    CHECK(Sorted(list));
    for (const TypeVersionEntry& entry : list) {
        const bool script = entry.type == ScriptClassId || entry.type == ScriptStructId ||
                            entry.type == ScriptEnumId;
        CHECK(entry.script == script);
    }

    REQUIRE(types.Unregister(scriptEnum.Value()));
    REQUIRE(types.Unregister(scriptStruct.Value()));
    REQUIRE(types.Unregister(scriptClass.Value()));
    CHECK(types.Shutdown());
}

// 거부: 다른 스레드 WrongThread, Shutdown 뒤 ShuttingDown, 할당 실패 OutOfMemory — 셋 다 out은
// 빈다.
TEST(TypeRegistry_ListTypeVersionsRejects) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(GeneratedType<TextureGroup>::Register(types));
    Array<TypeVersionEntry> list(allocator);
    REQUIRE(list.TryPushBack(TypeVersionEntry{}));
    CHECK(ListOnWorker(types, list) == ErrorCode::WrongThread);
    CHECK(list.IsEmpty());

    test::NFailAllocator failing(allocator);
    Array<TypeVersionEntry> failed(failing);
    failing.FailOnAttempt(1);
    CHECK(types.ListTypeVersions(failed).Error() == ErrorCode::OutOfMemory);
    failing.DisableFailure();
    CHECK(failed.IsEmpty());
    REQUIRE(types.ListTypeVersions(failed));
    CHECK(failed.Size() == 1);

    REQUIRE(types.Shutdown());
    REQUIRE(list.TryPushBack(TypeVersionEntry{}));
    CHECK(types.ListTypeVersions(list).Error() == ErrorCode::ShuttingDown);
    CHECK(list.IsEmpty());
}

} // namespace type_version_list_tests_file
