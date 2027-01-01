#pragma once

#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include "GraphTestSupport.h"

// 되돌리기 시험(ClassDefaultsRevertTests·WholeValueRevertTests)이 함께 쓰는 도구다.
namespace rocks::test::revert {

struct RevertFixture {
    // ReflectionTestFixtures의 타입을 등록한다(생성 헤더는 RevertTestSupport.cpp만 포함한다).
    explicit RevertFixture(Allocator& allocator) noexcept;

    ~RevertFixture() noexcept {
        CHECK(registration.Unregister());
        CHECK(types.Shutdown());
    }

    TypeLease Lease(TypeId type) noexcept {
        auto acquired = types.Acquire(type);
        if (!acquired) {
            platform::Fatal("test type lease failed");
        }

        return Move(acquired.Value());
    }

    // type 스키마로 해석한 경로다(해석 실패는 시험 오류).
    PropertyPathBuffer Path(TypeId type, StringView text) noexcept {
        const TypeLease lease = Lease(type);
        PropertyPathBuffer path;
        if (!ParsePropertyPath(lease, text, path)) {
            platform::Fatal("test path parse failed");
        }

        return path;
    }

    TypeRegistry types;
    ModuleRegistration registration;
};

// struct T의 name 필드 ID다(RevertFixture::Path는 클래스만 받는다).
template <class T>
Guid StructFieldId(StringView name) noexcept {
    for (const FieldSchema& field : GeneratedType<T>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    platform::Fatal("test struct field is missing");
}

// 노드 하나짜리 저장 그래프의 노드 Record다(NodeTable을 건너뛴다 — GraphTestSupport.h).
inline Span<const uint8> NodeRecord(Span<const uint8> graph) noexcept {
    return test::graph::NodeRecordAt(graph, 0);
}

// 객체 하나를 기본 정책(전부 — 기준 없음)으로 저장한 그래프다.
inline Array<uint8> SaveAll(Allocator& allocator, ObjectRegistry& objects,
                            ObjectHandle handle) noexcept {
    auto saved = SaveObjectGraph(allocator, objects, objects.OwnerAccess(), handle, {});
    if (!saved) {
        platform::Fatal("test graph save failed");
    }

    return Move(saved.Value());
}

// 객체의 네이티브 값을 바로 읽고 고친다(edit에 T&).
template <class T, class Edit>
void EditNative(ObjectRegistry& objects, ObjectHandle handle, Edit&& edit) noexcept {
    auto borrowed = objects.Resolve<T>(objects.OwnerAccess(), handle);
    REQUIRE(borrowed);
    auto value = borrowed.Value().Get();
    REQUIRE(value);
    edit(*value.Value());
}

// 그 객체의 저장 Record가 클래스 기본값 editor 레코드와 byte가 같은지다.
inline bool MatchesDefaults(Allocator& allocator, RevertFixture& fixture, ObjectRegistry& objects,
                            ObjectHandle handle, TypeId type) noexcept {
    const TypeLease lease = fixture.Lease(type);
    auto defaults = AcquireClassDefaults(lease, allocator);
    if (!defaults) {
        return false;
    }

    const Array<uint8> graph = SaveAll(allocator, objects, handle);
    return test::graph::SameBytes(defaults.Value()->Record(ClassDefaultsConfiguration::Editor),
                                  NodeRecord(graph.View()));
}

inline Result<void> Revert(Allocator& allocator, RevertFixture& fixture, ObjectRegistry& objects,
                           ObjectHandle handle, TypeId type, StringView text) noexcept {
    const PropertyPathBuffer path = fixture.Path(type, text);
    return RevertToDefault(objects, objects.OwnerAccess(), handle, path, allocator);
}

// 기준 Record에서 path(필드 ID 사슬)의 값을 찾아 PlanRevertTo + ApplyRevert로 되돌린다(key가 있으면
// 마지막 단계를 그 key 단계로).
inline Result<void> RevertTo(Allocator& allocator, ObjectRegistry& objects, ObjectHandle handle,
                             Span<const uint8> record, Span<const Guid> fields,
                             RevertReferenceResolver resolve = nullptr, void* user = nullptr,
                             const PathKey* key = nullptr) noexcept {
    RecordUnit unit;
    bool found = false;
    if (auto read = FindRecordUnit(allocator, record, fields, unit, found); !read) {
        return read;
    }

    if (!found) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    PathStep steps[MaxPropertyPathSteps];
    for (usize index = 0; index < fields.Size(); ++index) {
        steps[index] = PathStep{fields[index]};
    }

    if (key != nullptr) {
        steps[fields.Size() - 1].selector = PathSelector::Key;
    }

    const PropertyPath path{Span<const PathStep>(steps, fields.Size()),
                            key != nullptr ? Span<const PathKey>(key, 1) : Span<const PathKey>()};
    RevertPlan plan(allocator);
    const RevertBaseline baseline{unit.wireType, unit.payload, resolve, user};
    if (auto planned =
            PlanRevertTo(objects, objects.OwnerAccess(), handle, path, baseline, allocator, plan);
        !planned) {
        return planned;
    }

    return ApplyRevert(objects, objects.OwnerAccess(), plan);
}

// 참조 번호 1을 user가 가리키는 handle로 푸는 resolver다(그 밖의 번호는 CorruptData).
inline Result<ObjectHandle> ResolveFirst(void* user, uint32 local) noexcept {
    if (local != 1) {
        return Result<ObjectHandle>::Failure(ErrorCode::CorruptData);
    }

    return Result<ObjectHandle>::Success(*static_cast<const ObjectHandle*>(user));
}

// int32 key의 PathKey 정규형 byte(I64 little-endian)다.
struct Int32Key {
    explicit Int32Key(int32 value) noexcept {
        const uint64 bits = static_cast<uint64>(static_cast<int64>(value));
        for (usize index = 0; index < sizeof(bytes); ++index) {
            bytes[index] = static_cast<uint8>(bits >> (index * 8));
        }
    }

    PathKey Key() const noexcept {
        return PathKey{ValueKind::Int32, Span<const uint8>(bytes, sizeof(bytes))};
    }

    uint8 bytes[sizeof(int64)]{};
};

} // namespace rocks::test::revert
