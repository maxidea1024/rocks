#include <ReflectionTestFixtures/AssignFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Platform/Fatal.h>
#include <Serialization/Archive.h>
#include <Serialization/Record.h>
#include <TestSupport/Test.h>
#include "GraphTestSupport.h"

// 컨테이너 안쪽 형 바꿈 시험이다(Docs/Design/ScriptRuntime/39-EI6f3c.ko.md 32.131절 c2-D8·c2-D9):
// 바깥 wire(ValueArray·Optional·Map·Set)가 같아도 저장 안쪽 tag가 지금 스키마와 다르면 형이 바뀐
// 필드다 — Reject는 TypeMismatch(진단 하나·정책 기록 자리), SkipAndReport는 건너뛰고 진단 하나.
// unset Optional·같은 안쪽 tag는 판정 밖이다.
using namespace rocks;
using rocks::reflection_fixture::AssignHolder;
namespace codec_retyped_container_tests_file {

namespace {

// RetypedField 진단을 센다(마지막 것의 필드·저장 tag를 남긴다).
class RetypedHooks final : public FieldCodecHooks {
public:
    Result<void> Report(const FieldDiagnostic& diagnostic) noexcept override {
        if (diagnostic.kind == FieldDiagnosticKind::RetypedField) {
            ++count;
            field = diagnostic.field;
            value = diagnostic.value;
        }

        return Result<void>::Success();
    }

    uint32 count = 0;
    Guid field{};
    int64 value = 0;
};

// 타입 등록과 객체 Registry다(소멸: 객체 → Registry → 등록).
struct Scene {
    explicit Scene(Allocator& allocator_) noexcept
        : allocator(allocator_), types(allocator_), registration(types, allocator_),
          registry(allocator_, types, {0x52545943, 1}), access(registry.OwnerAccess()) {
    }

    ~Scene() {
        CHECK(registry.Collect(access));
        CHECK(registry.Shutdown(access));
    }

    // AssignHolder 하나에 필드 하나(field, wire, payload)만 담은 그래프를 정책대로 읽는다.
    Result<void> Load(Guid field, WireType wire, const ArchiveWriter& payload,
                      RetypedFieldPolicy policy, RetypedHooks& hooks,
                      RetypedFieldNote* note = nullptr) noexcept {
        RecordBuilder record(allocator, TypeIdOf<AssignHolder>(), 1);
        if (auto added = record.AddField(field, wire, payload.View()); !added) {
            return added;
        }

        auto built = record.Build();
        if (!built) {
            return Result<void>::Failure(built.Error());
        }

        auto graph = test::graph::Single(allocator, TypeIdOf<AssignHolder>(), built.Value().View());
        if (!graph) {
            return Result<void>::Failure(graph.Error());
        }

        ObjectGraphLoadOptions options;
        options.hooks = &hooks;
        options.policy.retypedField = policy;
        options.policy.rejectedRetype = note;
        auto loaded =
            LoadObjectGraph(allocator, registry, types, access, graph.Value().View(), options);
        if (!loaded) {
            return Result<void>::Failure(loaded.Error());
        }

        return Result<void>::Success();
    }

    Allocator& allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    ObjectRegistry registry;
    ObjectAccessContext access;
};

// AssignHolder 필드 이름의 FieldId다(없으면 Fatal — 고정 fixture).
Guid HolderField(StringView name) noexcept {
    for (const FieldSchema& field : TypeOf<AssignHolder>().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    platform::Fatal("fixture field missing");
}

// 컨테이너 필드 하나의 저장 값과 그 안쪽 저장 tag다.
struct RetypedCase {
    StringView field;
    WireType wire;
    WireType inner;
};

// payload를 case대로 쓴다: 원소·값은 안쪽 tag 하나(F32 1.5 원소 하나 또는 빈 컨테이너).
bool WriteRetyped(ArchiveWriter& out, const RetypedCase& entry) noexcept {
    const uint32 inner = static_cast<uint32>(entry.inner);
    switch (entry.wire) {
    case WireType::ValueArray:
        return out.WriteU32(inner) && out.WriteU32(1) && out.WriteF32(1.5f);
    case WireType::Optional:
        return out.WriteU8(1) && out.WriteU32(inner) && out.WriteF32(1.5f);
    case WireType::Map:
        return out.WriteU32(static_cast<uint32>(WireType::String)) && out.WriteU32(inner) &&
               out.WriteU32(0);
    case WireType::Set:
        return out.WriteU32(inner) && out.WriteU32(0);
    default:
        return false;
    }
}

} // namespace

// 바깥 wire가 같고 안쪽 tag만 다른 네 컨테이너: Reject는 TypeMismatch·진단 하나(value = 안쪽
// tag)·정책 기록 자리, SkipAndReport는 성공·진단 하나다.
TEST(Codec_RetypedContainerElement) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(scene.registration));
    const RetypedCase cases[] = {
        {"numbers", WireType::ValueArray, WireType::F32},
        {"limit", WireType::Optional, WireType::F32},
        {"scores", WireType::Map, WireType::F32},
        {"tags", WireType::Set, WireType::Guid},
    };
    for (const RetypedCase& entry : cases) {
        ArchiveWriter payload(allocator);
        REQUIRE(WriteRetyped(payload, entry));
        const Guid field = HolderField(entry.field);

        RetypedHooks rejected;
        RetypedFieldNote note;
        CHECK(scene.Load(field, entry.wire, payload, RetypedFieldPolicy::Reject, rejected, &note)
                  .Error() == ErrorCode::TypeMismatch);
        CHECK(rejected.count == 1);
        CHECK(rejected.field == field);
        CHECK(rejected.value == static_cast<int64>(entry.inner));
        CHECK(note.found);
        CHECK(note.field == field);
        CHECK(note.storedWire == static_cast<uint32>(entry.inner));
        CHECK(note.objectType == TypeIdOf<AssignHolder>());

        RetypedHooks skipped;
        CHECK(scene.Load(field, entry.wire, payload, RetypedFieldPolicy::SkipAndReport, skipped));
        CHECK(skipped.count == 1);
        CHECK(skipped.value == static_cast<int64>(entry.inner));
    }
}

// 판정 밖: unset Optional과 지금과 같은 안쪽 tag(빈 int 배열)는 Reject에서도 읽고 진단이 없다.
TEST(Codec_RetypedContainerSameInnerLoads) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(scene.registration));

    ArchiveWriter unset(allocator);
    REQUIRE(unset.WriteU8(0));
    RetypedHooks quiet;
    CHECK(scene.Load(HolderField("limit"), WireType::Optional, unset, RetypedFieldPolicy::Reject,
                     quiet));

    ArchiveWriter empty(allocator);
    REQUIRE(empty.WriteU32(static_cast<uint32>(WireType::I64)));
    REQUIRE(empty.WriteU32(0));
    CHECK(scene.Load(HolderField("numbers"), WireType::ValueArray, empty,
                     RetypedFieldPolicy::Reject, quiet));
    CHECK(quiet.count == 0);
}

} // namespace codec_retyped_container_tests_file
