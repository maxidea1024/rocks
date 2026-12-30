#pragma once

#include <ReflectionTestFixtures/ReplicatedFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/NetDirtySink.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// 변경 표시 시험이 함께 쓰는 Registry와 표시를 적어 두는 sink다(NetDirtyTests·NetContainersTests).
namespace rocks::net_dirty_test {

using reflection_fixture::ReplicatedHit;
using reflection_fixture::ReplicatedInventory;
using reflection_fixture::ReplicatedLinks;
using reflection_fixture::ReplicatedSlot;
using reflection_fixture::ReplicatedWriter;
using reflection_fixture::ReplicatedWriterChild;

class Recording final : public NetDirtySink {
public:
    static constexpr uint32 Capacity = 32;

    void OnNetFieldDirty(ObjectHandle object, uint32 field) noexcept override {
        REQUIRE(marks < Capacity);
        objects[marks] = object;
        fields[marks++] = field;
    }

    void OnNetObjectReclaimed(ObjectHandle object) noexcept override {
        ++reclaimed;
        last = object;
    }

    void OnNetTypeReplaced(ObjectHandle object) noexcept override {
        ++replaced;
        last = object;
    }

    ObjectHandle objects[Capacity]{};
    uint32 fields[Capacity]{};
    uint32 marks = 0;
    uint32 reclaimed = 0;
    uint32 replaced = 0;
    ObjectHandle last{};
};

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 수학 타입을 등록한다(NetDirtyTests.cpp).
void RegisterNetDirtyCoreTypes(ModuleRegistration& bindings) noexcept;

struct Scene {
    explicit Scene(Allocator& allocator_) noexcept
        : allocator(allocator_), types(allocator_), bindings(types, allocator_),
          registry(allocator_, types, {0x4e444952, 1}) {
        RegisterNetDirtyCoreTypes(bindings);
        REQUIRE(GeneratedType<ReplicatedHit>::Register(types));
        REQUIRE(GeneratedType<ReplicatedWriter>::Register(types));
        auto child = GeneratedType<ReplicatedWriterChild>::Register(types);
        REQUIRE(child);
        childToken = child.Value();
        REQUIRE(GeneratedType<ReplicatedSlot>::Register(types));
        REQUIRE(GeneratedType<ReplicatedLinks>::Register(types));
        auto inventory = GeneratedType<ReplicatedInventory>::Register(types);
        REQUIRE(inventory);
        inventoryToken = inventory.Value();
    }

    ~Scene() {
        // 등록한 객체가 회수된 뒤 sink를 뗀다.
        CHECK(registry.Shutdown(access));
        CHECK(registry.SetNetDirtySink(access, nullptr));
    }

    template <class T>
    RootRef<T> Make() noexcept {
        auto created = registry.NewObject<T>(access, TypeIdOf<T>(), {}, {});
        CHECK(created);
        return created ? Move(created.Value()) : RootRef<T>();
    }

    // 시험은 한 스레드이고 root가 객체를 붙들므로 빌린 뒤에도 주소를 쓴다.
    template <class T>
    T& Get(const RootRef<T>& root) noexcept {
        auto borrow = registry.Resolve<T>(access, root.Handle());
        CHECK(borrow);
        return *borrow.Value().Get().Value();
    }

    uint32 Number(TypeId type, StringView name) noexcept {
        auto lease = types.Acquire(type);
        CHECK(lease);
        return lease.Value().NetFieldIndex(IdOf(lease.Value(), name));
    }

    static Guid IdOf(const TypeLease& lease, StringView name) noexcept {
        for (const FieldSchema& field : lease.Schema().fields) {
            if (StringView(field.name.Data(), field.name.Size()) == name) {
                return field.id;
            }
        }

        CHECK(false);
        return Guid{};
    }

    Result<void> Write(ObjectHandle object, TypeId type, StringView text,
                       const FieldValue& value) noexcept {
        auto lease = types.Acquire(type);
        CHECK(lease);
        PropertyPathBuffer path;
        CHECK(ParsePropertyPath(lease.Value(), text, path));
        return PathWrite(registry, access, object, path.View(), value);
    }

    // 등록된 write를 경로 없이 바로 부른다.
    Result<void> WriteField(ObjectHandle object, TypeId type, StringView name,
                            const FieldValue& value) noexcept {
        auto lease = types.Acquire(type);
        CHECK(lease);
        const usize index = lease.Value().FieldIndex(IdOf(lease.Value(), name));
        return lease.Value().FieldOps(index)->write(registry, access, object, value);
    }

    FieldValue Int(int64 number) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Int32;
        value.signedInteger = number;
        return value;
    }

    // 표시가 name 하나만, 그 객체에 한 번 이상 섰는지 보고 지운다.
    bool TookOnly(ObjectHandle object, TypeId type, StringView name) noexcept {
        const uint32 number = Number(type, name);
        bool only = sink.marks != 0 && number != NetFieldIndexNone;
        for (uint32 index = 0; index < sink.marks; ++index) {
            only = only && sink.objects[index] == object && sink.fields[index] == number;
        }

        sink.marks = 0;
        return only;
    }

    bool TookNothing() noexcept {
        const bool nothing = sink.marks == 0;
        sink.marks = 0;
        return nothing;
    }

    Allocator& allocator;
    Recording sink;
    TypeRegistry types;
    ModuleRegistration bindings;
    ObjectRegistry registry;
    ObjectAccessContext access = registry.OwnerAccess();
    TypeRegistrationToken childToken{};
    TypeRegistrationToken inventoryToken{};
};

} // namespace rocks::net_dirty_test
