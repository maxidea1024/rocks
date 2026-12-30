#include <Base/Compiler.h>
#include <ReflectionTestFixtures/ReflectionFixture.generated.h>
#include <TestSupport/Test.h>
#include <Core/Memory/SystemAllocator.h>
#include <ObjectSerialization/ObjectGraph.h>

using namespace rocks;
namespace class_property_tests_file {

using reflection_fixture::AbstractBase;
using reflection_fixture::AbstractByPolicy;
using reflection_fixture::PropertyNode;

namespace {
constexpr Guid PropertyId(uint64 low) noexcept {
    return {0xad10000000000000ull, low};
}

// 모르는 필드 진단만 세는 hook이다.
class UnknownFieldHooks final : public FieldCodecHooks {
public:
    Result<void> Report(const FieldDiagnostic& diagnostic) noexcept override {
        if (diagnostic.kind == FieldDiagnosticKind::UnknownField) {
            ++count;
            field = diagnostic.field;
        }

        return Result<void>::Success();
    }

    uint32 count = 0;
    Guid field{};
};

bool RegisterProperties(TypeRegistry& types) noexcept {
    return GeneratedType<AbstractBase>::Register(types).IsOk() &&
           GeneratedType<PropertyNode>::Register(types).IsOk() &&
           GeneratedType<AbstractByPolicy>::Register(types).IsOk();
}

const RuntimeFieldOps& Property(const TypeLease& lease, uint64 low) noexcept {
    for (usize index = 0; index < lease.Ops().fields.Size(); ++index) {
        if (lease.Ops().fields[index].fieldId == PropertyId(low))
            return lease.Ops().fields[index];
    }
    platform::Fatal("Missing generated property");
}

Result<Array<uint8>> SingleRecordGraph(Allocator& allocator, TypeId type,
                                       Span<const uint8> record) noexcept {
    ArchiveWriter writer(allocator);
    const uint8 magic[] = {'R', 'O', 'C', 'K', 'S', 'G', 'R', 'F'};
    // 테스트는 wire 명세(graph v2 — Docs/Design/ObjectFoundations.ko.md 5.1절)로 직접 구성한다.
    // Save 구현의 판단을 재사용하지 않는다: header(formatVersion 2, flags 1 = NodeTable, 노드 1개,
    // 외부 참조 0), NodeTable 항목(타입, outer 0, 빈 이름), Bytes(Record).
    // graph 형식 3: NodeTable 항목 앞에 노드 종류 byte(0 객체)가 온다.
    if (!writer.WriteRaw({magic, 8}) || !writer.WriteU32(ObjectGraphFormatVersion) ||
        !writer.WriteU32(1) || !writer.WriteU32(1) || !writer.WriteU32(0) || !writer.WriteU8(0) ||
        !writer.WriteGuid(type) || !writer.WriteU32(0) || !writer.WriteString({}) ||
        !writer.WriteBytes(record)) {
        return Result<Array<uint8>>::Failure(ErrorCode::OutOfMemory);
    }
    return Result<Array<uint8>>::Success(writer.TakeBytes());
}
} // namespace

TEST(ReflectionClassPropertiesPrivateInheritanceAndReadOnlyStagedPolicy) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        REQUIRE(RegisterProperties(types));
        ObjectRegistry objects(allocator, types, {711, 1});
        auto lease = types.Acquire(GeneratedType<PropertyNode>::Id());
        REQUIRE(lease);
        CHECK(lease.Value().IsA(GeneratedType<AbstractBase>::Id()));
        CHECK(!HasFlag(lease.Value().Schema().flags, TypeFlags::Abstract));
        const auto& field = lease.Value().Schema().fields[0];
        CHECK(field.id == PropertyId(0x31));
        CHECK(HasFlag(field.flags, FieldFlags::ReadOnly));
#if ROCKS_WITH_EDITOR_DATA
        // 범주는 편집 메타데이터 블록에 있다(Docs/Design/EditorMetadata 1.1절).
        const Span<const char> category = FieldCategory(field);
        CHECK(StringView(category.Data(), category.Size()) == StringView("Stats"));
#else
        CHECK(field.editor == nullptr);
#endif
        CHECK(StringView(field.displayName.Data(), field.displayName.Size()) ==
              StringView("\xEC\xB2\xB4\xEB\xA0\xA5"));
        FieldValue value(allocator);
        value.kind = ValueKind::Int32;
        value.signedInteger = 123;
        ConstructionContext construction(objects, objects.OwnerAccess());
        auto staged = construction.Create<PropertyNode>(GeneratedType<PropertyNode>::Id());
        REQUIRE(staged);
        REQUIRE(Property(lease.Value(), 0x31).WriteStaged(construction, staged.Value(), value));
        auto root = construction.Commit();
        REQUIRE(root);
        value.signedInteger = 456;
        CHECK(Property(lease.Value(), 0x31)
                  .write(objects, objects.OwnerAccess(), root.Value().Handle(), value)
                  .Error() == ErrorCode::Unsupported);
        CHECK(Property(lease.Value(), 0x31)
                  .write(objects, ObjectAccessContext{{999, 1}}, root.Value().Handle(), value)
                  .Error() == ErrorCode::WrongContext);
        FieldValue output(allocator);
        REQUIRE(Property(lease.Value(), 0x31)
                    .Read(objects, objects.OwnerAccess(), root.Value().Handle(), output));
        CHECK(output.signedInteger == 123);
        auto saved =
            SaveObjectGraph(allocator, objects, objects.OwnerAccess(), root.Value().Handle());
        REQUIRE(saved);
        ObjectRegistry restored(allocator, types, {711, 2});
        auto loaded = LoadObjectGraph(allocator, restored, types, restored.OwnerAccess(),
                                      {saved.Value().Data(), saved.Value().Size()});
        REQUIRE(loaded);
        REQUIRE(Property(lease.Value(), 0x31)
                    .Read(restored, restored.OwnerAccess(), loaded.Value().Handle(), output));
        CHECK(output.signedInteger == 123);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(ReflectionDisplayNamePreservesUtf8QuotesAndBackslashes) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        REQUIRE(RegisterProperties(types));
        auto lease = types.Acquire(GeneratedType<PropertyNode>::Id());
        REQUIRE(lease);
        const FieldSchema* found = nullptr;
        for (usize index = 0; index < lease.Value().Schema().fields.Size(); ++index) {
            const auto& field = lease.Value().Schema().fields[index];
            if (field.id == PropertyId(0x43)) {
                found = &field;
            }
        }
        REQUIRE(found);
        const char expected[] = "한글\"\\7";
        CHECK(found->displayName.Size() == sizeof(expected) - 1);
        CHECK(StringView(found->displayName.Data(), found->displayName.Size()) ==
              StringView(expected, sizeof(expected) - 1));
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(ReflectionTransientReferenceTracesButIsNotSavedAndDefaultsSurviveLoad) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        REQUIRE(RegisterProperties(types));
        ObjectRegistry objects(allocator, types, {712, 1});
        auto lease = types.Acquire(GeneratedType<PropertyNode>::Id());
        auto root = objects.NewObject<PropertyNode>(objects.OwnerAccess(),
                                                    GeneratedType<PropertyNode>::Id());
        auto child = objects.NewObject<PropertyNode>(objects.OwnerAccess(),
                                                     GeneratedType<PropertyNode>::Id());
        REQUIRE(lease && root && child);
        const auto childHandle = child.Value().Handle();
        FieldValue value(allocator);
        value.kind = ValueKind::ObjectReference;
        value.reference = childHandle;
        REQUIRE(Property(lease.Value(), 0x41)
                    .write(objects, objects.OwnerAccess(), root.Value().Handle(), value));
        value.kind = ValueKind::Int32;
        value.signedInteger = 999;
        REQUIRE(Property(lease.Value(), 0x43)
                    .write(objects, objects.OwnerAccess(), root.Value().Handle(), value));
        child.Value().Reset();
        REQUIRE(objects.Collect(objects.OwnerAccess()));
        CHECK(objects.Stats().liveObjects ==
              2); // Transient라도 strong edge는 GC에 반드시 참여한다.
        auto saved =
            SaveObjectGraph(allocator, objects, objects.OwnerAccess(), root.Value().Handle());
        REQUIRE(saved);
        ObjectRegistry restored(allocator, types, {712, 2});
        auto loaded = LoadObjectGraph(allocator, restored, types, restored.OwnerAccess(),
                                      {saved.Value().Data(), saved.Value().Size()});
        REQUIRE(loaded);
        CHECK(restored.Stats().liveObjects ==
              1); // 저장 도달성에서는 transient-only 자식이 제외된다.
        FieldValue output(allocator);
        REQUIRE(Property(lease.Value(), 0x41)
                    .Read(restored, restored.OwnerAccess(), loaded.Value().Handle(), output));
        CHECK(output.reference.IsNull());
        REQUIRE(Property(lease.Value(), 0x43)
                    .Read(restored, restored.OwnerAccess(), loaded.Value().Handle(), output));
        CHECK(output.signedInteger == 73);
        value.kind = ValueKind::ObjectReference;
        value.reference = {};
        REQUIRE(Property(lease.Value(), 0x41)
                    .write(objects, objects.OwnerAccess(), root.Value().Handle(), value));
        REQUIRE(objects.Collect(objects.OwnerAccess()));
        CHECK(objects.Stats().liveObjects == 1);
        CHECK(!objects.TryPin(objects.OwnerAccess(), childHandle));
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(ReflectionTransientWireAndAbstractGraphAreRejectedBeforeConstructors) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        REQUIRE(RegisterProperties(types));
        ObjectRegistry objects(allocator, types, {713, 1});
        AbstractBase::constructions = 0;
        AbstractByPolicy::constructions = 0;
        CHECK(objects
                  .NewObject<AbstractBase>(objects.OwnerAccess(), GeneratedType<AbstractBase>::Id())
                  .Error() == ErrorCode::Unsupported);
        CHECK(objects
                  .NewObject<AbstractByPolicy>(objects.OwnerAccess(),
                                               GeneratedType<AbstractByPolicy>::Id())
                  .Error() == ErrorCode::Unsupported);
        CHECK(AbstractBase::constructions == 0 && AbstractByPolicy::constructions == 0);
        const TypeId abstractTypes[] = {GeneratedType<AbstractBase>::Id(),
                                        GeneratedType<AbstractByPolicy>::Id()};
        for (TypeId type : abstractTypes) {
            RecordBuilder builder(allocator, type, 1);
            auto record = builder.Build();
            REQUIRE(record);
            auto graph =
                SingleRecordGraph(allocator, type, {record.Value().Data(), record.Value().Size()});
            REQUIRE(graph);
            CHECK(LoadObjectGraph(allocator, objects, types, objects.OwnerAccess(),
                                  {graph.Value().Data(), graph.Value().Size()})
                      .Error() == ErrorCode::Unsupported);
        }
        RecordBuilder transient(allocator, GeneratedType<PropertyNode>::Id(), 1);
        ArchiveWriter payload(allocator);
        REQUIRE(payload.WriteI64(777));
        REQUIRE(transient.AddField(PropertyId(0x43), WireType::I64, payload.View()));
        auto record = transient.Build();
        REQUIRE(record);
        auto graph = SingleRecordGraph(allocator, GeneratedType<PropertyNode>::Id(),
                                       {record.Value().Data(), record.Value().Size()});
        REQUIRE(graph);
        CHECK(LoadObjectGraph(allocator, objects, types, objects.OwnerAccess(),
                              {graph.Value().Data(), graph.Value().Size()})
                  .Error() == ErrorCode::Unsupported);
        CHECK(AbstractBase::constructions == 0 && AbstractByPolicy::constructions == 0);
        CHECK(objects.Stats().liveObjects == 0 && objects.Stats().reservedObjects == 0);
        // 건너뛰는 정책이면 모르는 필드로 보고하고 나머지를 복원한다(Docs/Design/SaveGame.ko.md
        // 5절). 진단을 받을 곳이 없으면 거부한다.
        {
            ObjectGraphLoadOptions options;
            options.policy.transientField = TransientFieldPolicy::SkipAndReport;
            CHECK(LoadObjectGraph(allocator, objects, types, objects.OwnerAccess(),
                                  {graph.Value().Data(), graph.Value().Size()}, options)
                      .Error() == ErrorCode::InvalidArgument);
            UnknownFieldHooks hooks;
            options.hooks = &hooks;
            CHECK(LoadObjectGraph(allocator, objects, types, objects.OwnerAccess(),
                                  {graph.Value().Data(), graph.Value().Size()}, options)
                      .IsOk());
            CHECK(hooks.count == 1);
            CHECK(hooks.field == PropertyId(0x43));
        }

        // 양성 대조: 같은 조립의 빈 PropertyNode Record는 복원된다(위 거부가 형식 오류로 거짓
        // 통과한 것이 아니다).
        RecordBuilder empty(allocator, GeneratedType<PropertyNode>::Id(), 1);
        auto emptyRecord = empty.Build();
        REQUIRE(emptyRecord);
        auto emptyGraph =
            SingleRecordGraph(allocator, GeneratedType<PropertyNode>::Id(),
                              {emptyRecord.Value().Data(), emptyRecord.Value().Size()});
        REQUIRE(emptyGraph);
        {
            auto loaded = LoadObjectGraph(allocator, objects, types, objects.OwnerAccess(),
                                          {emptyGraph.Value().Data(), emptyGraph.Value().Size()});
            CHECK(loaded.IsOk());
        }

        REQUIRE(objects.Collect(objects.OwnerAccess()));
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(ReflectionPropertyDisplayMetadataIsDeepCopiedAndUnknownFlagsAreRejected) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        REQUIRE(GeneratedType<AbstractBase>::Register(types));
        TypeSchema schema = GeneratedType<PropertyNode>::Schema();
        FieldSchema fields[4];
        for (usize index = 0; index < 4; ++index)
            fields[index] = schema.fields[index];
        char category[] = "Custom";
        char display[] = "Health";
        char help[] = "Hit points";
        Guid allowed[] = {GeneratedType<AbstractBase>::Id()};
        // 편집 블록과 그 안 문자열·목록도 등록이 깊게 복사한다(EditorMetadata 1.1절).
        FieldEditorMeta editor;
        editor.exposure = EditExposure::Edit;
        editor.category = {category, 6};
        editor.help = {help, 10};
        editor.allowedTypes = {allowed, 1};
        // 상속 필드(fields[0] — AbstractBase::baseValue)의 편집 블록은 기반 레코드와 같아야
        // 한다(깊게 대조 — EditorMetadata 1.1절). 자기 필드(fields[2] — label)에 둔다.
        fields[0].editor = &editor;
        schema.fields = {fields, 4};
        CHECK(types.Register(schema, GeneratedType<PropertyNode>::Ops()).Error() ==
              ErrorCode::TypeMismatch);
        fields[0] = GeneratedType<PropertyNode>::Schema().fields[0];
        fields[2].editor = &editor;
        fields[0].displayName = {display, 6};
        auto registration = types.Register(schema, GeneratedType<PropertyNode>::Ops());
        REQUIRE(registration);
        category[0] = 'X';
        display[0] = 'X';
        help[0] = 'X';
        allowed[0] = Guid{};
        editor.exposure = EditExposure::None;
        auto lease = types.Acquire(schema.id);
        REQUIRE(lease);
        const auto& copied = lease.Value().Schema().fields[0];
        const auto& edited = lease.Value().Schema().fields[2];
        REQUIRE(edited.editor != nullptr);
        CHECK(edited.editor != &editor);
        CHECK(edited.editor->exposure == EditExposure::Edit);
        CHECK(StringView(edited.editor->category.Data(), edited.editor->category.Size()) ==
              StringView("Custom"));
        CHECK(StringView(edited.editor->help.Data(), edited.editor->help.Size()) ==
              StringView("Hit points"));
        REQUIRE(edited.editor->allowedTypes.Size() == 1);
        CHECK(edited.editor->allowedTypes[0] == GeneratedType<AbstractBase>::Id());
        CHECK(StringView(copied.displayName.Data(), copied.displayName.Size()) ==
              StringView("Health"));
        lease.Value().Reset();
        REQUIRE(types.Unregister(registration.Value()));
        fields[0].flags |= 0x80000000u;
        CHECK(types.Register(schema, GeneratedType<PropertyNode>::Ops()).Error() ==
              ErrorCode::InvalidArgument);
        schema = GeneratedType<PropertyNode>::Schema();
        schema.flags = 0x80000000u;
        CHECK(types.Register(schema, GeneratedType<PropertyNode>::Ops()).Error() ==
              ErrorCode::InvalidArgument);
        schema.flags = static_cast<uint32>(TypeFlags::Abstract);
        CHECK(types.Register(schema, GeneratedType<PropertyNode>::Ops()).Error() ==
              ErrorCode::InvalidArgument);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(ReflectionAutomaticIdentityProvidesPrivateFieldOperations) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        REQUIRE(GeneratedType<reflection_fixture::AliasPrivate>::Register(types));
        ObjectRegistry objects(allocator, types, {714, 2});
        auto created = objects.NewObject<reflection_fixture::AliasPrivate>(
            objects.OwnerAccess(), GeneratedType<reflection_fixture::AliasPrivate>::Id());
        REQUIRE(created);
        auto lease = types.Acquire(GeneratedType<reflection_fixture::AliasPrivate>::Id());
        REQUIRE(lease);
        FieldValue value(allocator);
        REQUIRE(Property(lease.Value(), 0x51)
                    .Read(objects, objects.OwnerAccess(), created.Value().Handle(), value));
        CHECK(value.kind == ValueKind::Int32);
        CHECK(value.signedInteger == 41);
        value.signedInteger = 92;
        REQUIRE(Property(lease.Value(), 0x51)
                    .write(objects, objects.OwnerAccess(), created.Value().Handle(), value));
        auto borrowed = objects.Resolve<reflection_fixture::AliasPrivate>(objects.OwnerAccess(),
                                                                          created.Value().Handle());
        REQUIRE(borrowed);
        auto object = borrowed.Value().Get();
        REQUIRE(object);
        CHECK(object.Value()->Read() == 92);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(ReflectionPolymorphicDerivedResolvesThroughAbstractBase) {
    // AbstractBase는 가상 함수가 있고 Object는 없다. Object 하위 객체가 vptr 뒤에 놓이는 배치에서도
    // Borrow<AbstractBase>가 올바른 하위 객체를 가리켜 가상 호출이 파생 구현에 닿아야 한다.
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        REQUIRE(RegisterProperties(types));
        ObjectRegistry objects(allocator, types, {712, 1});
        auto created = objects.NewObject<AbstractBase>(objects.OwnerAccess(),
                                                       GeneratedType<PropertyNode>::Id());
        REQUIRE(created);
        {
            auto base =
                objects.Resolve<AbstractBase>(objects.OwnerAccess(), created.Value().Handle());
            REQUIRE(base);
            auto basePointer = base.Value().Get();
            REQUIRE(basePointer);
            CHECK(basePointer.Value()->ClassValue() == 21);
            auto exact =
                objects.Resolve<PropertyNode>(objects.OwnerAccess(), created.Value().Handle());
            REQUIRE(exact);
            auto exactPointer = exact.Value().Get();
            REQUIRE(exactPointer);
            CHECK(static_cast<AbstractBase*>(exactPointer.Value()) == basePointer.Value());
            auto object = objects.Resolve<Object>(objects.OwnerAccess(), created.Value().Handle());
            REQUIRE(object);
            CHECK(static_cast<Object*>(exactPointer.Value()) == object.Value().Get().Value());
            CHECK(objects.Resolve<AbstractByPolicy>(objects.OwnerAccess(), created.Value().Handle())
                      .Error() == ErrorCode::TypeMismatch);
        }
        created.Value().Reset();
        REQUIRE(objects.Collect(objects.OwnerAccess()));
        CHECK(objects.Stats().liveObjects == 0);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}
} // namespace class_property_tests_file
