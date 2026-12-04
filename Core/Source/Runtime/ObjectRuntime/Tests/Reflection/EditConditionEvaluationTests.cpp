#include <Base/Compiler.h>
#include <ReflectionTestFixtures/EditorMetaFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Platform/Memory.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/EditCondition.h>
#include <Object/EditOptions.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// 편집 조건 평가 시험이다(Docs/Design/EditorMetadata 3.4·3.4.1절 CU1c2): MetaCompiler가 만든
// EditorMetaHolder의 EnableIf·ShowIf 표를 실제 객체에 평가한다 — 연산마다(bool·enum·Flags 비트·
// 정수 부호·Float32 리터럴·참조 null·멤버·static 함수), 여러 대상(같음·Indeterminate), 실패(오류
// 코드와 (필드, 원인)마다 한 번 남는 Error 로그).
using namespace rocks;
namespace edit_condition_evaluation_tests_file {

#if ROCKS_WITH_EDITOR_DATA
namespace {

using reflection_fixture::EditorMetaFeatures;
using reflection_fixture::EditorMetaHolder;
using reflection_fixture::EditorMetaMode;

class EditConditionLogSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        errors +=
            event.category == StringView("Object.EditCondition") && event.level == LogLevel::Error
                ? 1u
                : 0u;
        return Result<void>::Success();
    }

    Result<void> Flush() noexcept override {
        return Result<void>::Success();
    }

    uint32 errors = 0;
};

const FieldSchema* FieldNamed(const TypeSchema& schema, StringView name) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return &field;
        }
    }

    return nullptr;
}

// 시험 하나의 문맥이다: 모듈 타입 등록, EditorMetaHolder 둘(first·second), 평가 문맥.
struct ConditionFixture {
    explicit ConditionFixture(SystemAllocator& allocator) noexcept
        : types(allocator), registration(types, allocator),
          registry(allocator, types, {0x45434e44, 1}), access(registry.OwnerAccess()),
          allocator_(&allocator) {
    }

    bool Start() noexcept {
        if (!generated::ReflectionTestFixtures::RegisterModuleTypes(registration)) {
            return false;
        }

        auto a = registry.NewObject<EditorMetaHolder>(access, TypeIdOf<EditorMetaHolder>(), {}, {});
        auto b = registry.NewObject<EditorMetaHolder>(access, TypeIdOf<EditorMetaHolder>(), {}, {});
        if (!a || !b) {
            return false;
        }

        first = a.Value().Handle();
        second = b.Value().Handle();
        schema = &GeneratedType<EditorMetaHolder>::Schema();
        return true;
    }

    template <class Edit>
    bool Change(ObjectHandle handle, Edit edit) noexcept {
        auto borrow = registry.ResolveForWrite<EditorMetaHolder>(access, handle);
        if (!borrow) {
            return false;
        }

        auto object = borrow.Value().Get();
        if (!object) {
            return false;
        }

        edit(*object.Value());
        return true;
    }

    const FieldEditorMeta& Meta(StringView name) const noexcept {
        return *FieldNamed(*schema, name)->editor;
    }

    Result<EditConditionResult> Evaluate(StringView name, const EditConditionProgram& program,
                                         ObjectHandle only = ObjectHandle{}) noexcept {
        EditConditionOwner owners[2] = {{PathTarget(first)}, {PathTarget(second)}};
        if (only != ObjectHandle{}) {
            owners[0] = EditConditionOwner{PathTarget(only)};
        }

        EditConditionTarget target{
            &registry,
            &access,
            &types,
            allocator_,
            Span<const EditConditionOwner>(owners, only != ObjectHandle{} ? 1 : 2),
            schema->id,
            FieldNamed(*schema, name)->id};
        return EvaluateEditCondition(target, program);
    }

    TypeRegistry types;
    ModuleRegistration registration;
    ObjectRegistry registry;
    ObjectAccessContext access;
    ObjectHandle first{};
    ObjectHandle second{};
    const TypeSchema* schema = nullptr;

private:
    Allocator* allocator_;
};

// program의 ops[begin, begin + count) 조각이다(원문은 그대로 — 진단용).
EditConditionProgram Slice(const EditConditionProgram& program, usize begin, usize count) noexcept {
    return {Span<const EditConditionOp>(program.ops.Data() + begin, count), program.text};
}

bool Is(const Result<EditConditionResult>& result, EditConditionResult expected) noexcept {
    return result && result.Value() == expected;
}

} // namespace

// 인라인 토글 bool 하나(limit EnableIf "useLimit")와 여러 대상: 같으면 그 값, 갈리면 Indeterminate.
TEST(EditCondition_SingleBoolAndMultipleOwners) {
    SystemAllocator allocator;
    {
        ConditionFixture fixture(allocator);
        REQUIRE(fixture.Start());
        const EditConditionProgram& enableIf = fixture.Meta("limit").enableIf;
        CHECK(Is(fixture.Evaluate("limit", enableIf), EditConditionResult::False));
        REQUIRE(fixture.Change(fixture.first,
                               [](EditorMetaHolder& holder) { holder.useLimit = true; }));
        CHECK(Is(fixture.Evaluate("limit", enableIf), EditConditionResult::Indeterminate));
        CHECK(Is(fixture.Evaluate("limit", enableIf, fixture.first), EditConditionResult::True));
        REQUIRE(fixture.Change(fixture.second,
                               [](EditorMetaHolder& holder) { holder.useLimit = true; }));
        CHECK(Is(fixture.Evaluate("limit", enableIf), EditConditionResult::True));

        // 조건 없는 표는 참이다.
        CHECK(Is(fixture.Evaluate("limit", EditConditionProgram{}), EditConditionResult::True));

        // bool == false(fallback EnableIf "advancedMode == false").
        const EditConditionProgram& fallback = fixture.Meta("fallback").enableIf;
        CHECK(Is(fixture.Evaluate("fallback", fallback), EditConditionResult::True));
        REQUIRE(fixture.Change(fixture.first,
                               [](EditorMetaHolder& holder) { holder.advancedMode = true; }));
        CHECK(
            Is(fixture.Evaluate("fallback", fallback, fixture.first), EditConditionResult::False));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// enum 같음과 Flags 비트 시험(strength EnableIf "mode == Fast && features & Fog").
TEST(EditCondition_EnumAndFlags) {
    SystemAllocator allocator;
    {
        ConditionFixture fixture(allocator);
        REQUIRE(fixture.Start());
        const EditConditionProgram& enableIf = fixture.Meta("strength").enableIf;
        const ObjectHandle only = fixture.first;
        CHECK(Is(fixture.Evaluate("strength", enableIf, only), EditConditionResult::False));
        REQUIRE(fixture.Change(only, [](EditorMetaHolder& holder) {
            holder.mode = EditorMetaMode::Fast;
            holder.features = EditorMetaFeatures::Shadows;
        }));
        CHECK(Is(fixture.Evaluate("strength", enableIf, only), EditConditionResult::False));
        REQUIRE(fixture.Change(only, [](EditorMetaHolder& holder) {
            holder.features =
                static_cast<EditorMetaFeatures>(static_cast<uint32>(EditorMetaFeatures::Shadows) |
                                                static_cast<uint32>(EditorMetaFeatures::Fog));
        }));
        CHECK(Is(fixture.Evaluate("strength", enableIf, only), EditConditionResult::True));
        REQUIRE(fixture.Change(
            only, [](EditorMetaHolder& holder) { holder.mode = EditorMetaMode::Slow; }));
        CHECK(Is(fixture.Evaluate("strength", enableIf, only), EditConditionResult::False));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 숫자·참조·함수 연산(strength ShowIf의 조각들 — 생성 표 순서는
// EditorMeta_GeneratedBlocksCarrySpecifiers가 본다): Float32 리터럴 반올림, 음수 정수, 부호 없는
// 정수, 참조 null, 멤버·static 함수.
TEST(EditCondition_NumbersReferencesAndFunctions) {
    SystemAllocator allocator;
    {
        ConditionFixture fixture(allocator);
        REQUIRE(fixture.Start());
        const EditConditionProgram& show = fixture.Meta("strength").showIf;
        REQUIRE(show.ops.Size() == 19);
        const ObjectHandle only = fixture.first;

        // ratio > 0.1: 0.1f는 0.1f로 반올림한 리터럴보다 크지 않다.
        const EditConditionProgram ratio = Slice(show, 0, 3);
        REQUIRE(fixture.Change(only, [](EditorMetaHolder& holder) { holder.ratio = 0.1f; }));
        CHECK(Is(fixture.Evaluate("strength", ratio, only), EditConditionResult::False));
        REQUIRE(fixture.Change(only, [](EditorMetaHolder& holder) { holder.ratio = 0.2f; }));
        CHECK(Is(fixture.Evaluate("strength", ratio, only), EditConditionResult::True));

        // limit >= -2
        const EditConditionProgram limit = Slice(show, 3, 3);
        REQUIRE(fixture.Change(only, [](EditorMetaHolder& holder) { holder.limit = -3; }));
        CHECK(Is(fixture.Evaluate("strength", limit, only), EditConditionResult::False));
        REQUIRE(fixture.Change(only, [](EditorMetaHolder& holder) { holder.limit = -2; }));
        CHECK(Is(fixture.Evaluate("strength", limit, only), EditConditionResult::True));

        // bytes != 7
        const EditConditionProgram bytes = Slice(show, 7, 3);
        REQUIRE(fixture.Change(only, [](EditorMetaHolder& holder) { holder.bytes = 7; }));
        CHECK(Is(fixture.Evaluate("strength", bytes, only), EditConditionResult::False));
        REQUIRE(fixture.Change(only, [](EditorMetaHolder& holder) { holder.bytes = 8; }));
        CHECK(Is(fixture.Evaluate("strength", bytes, only), EditConditionResult::True));

        // link == null — 참조를 쓰면 거짓이다.
        const EditConditionProgram link = Slice(show, 11, 3);
        CHECK(Is(fixture.Evaluate("strength", link, only), EditConditionResult::True));
        FieldValue target(allocator);
        target.kind = ValueKind::ObjectReference;
        target.reference = fixture.second;
        const PathStep linkStep{FieldNamed(*fixture.schema, "link")->id, 0, PathSelector::None};
        REQUIRE(PathWrite(fixture.registry, fixture.access, only,
                          PropertyPath{Span<const PathStep>(&linkStep, 1)}, target));
        CHECK(Is(fixture.Evaluate("strength", link, only), EditConditionResult::False));

        // IsTunable()(멤버 — delay > 0)과 AlwaysShown()(static — 참).
        const EditConditionProgram tunable = Slice(show, 15, 1);
        CHECK(Is(fixture.Evaluate("strength", tunable, only), EditConditionResult::True));
        REQUIRE(fixture.Change(only, [](EditorMetaHolder& holder) { holder.delay = 0; }));
        CHECK(Is(fixture.Evaluate("strength", tunable, only), EditConditionResult::False));
        CHECK(
            Is(fixture.Evaluate("strength", Slice(show, 17, 1), only), EditConditionResult::True));

        // 전체 ShowIf는 static 함수 항 때문에 늘 참이다.
        CHECK(Is(fixture.Evaluate("strength", show), EditConditionResult::True));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 숫자로 시작하는 열거자 도구 이름(boost ShowIf "mode == EditorMetaMode::2x"), 참조 null(Class·Weak
// — 소멸한 Weak 대상은 null), NaN, Float32 대 Float64 필드, 함수 결과가 갈리면 Indeterminate,
// struct 주인의 static 호출.
TEST(EditCondition_ReferencesNanAndMixedOwners) {
    SystemAllocator allocator;
    {
        ConditionFixture fixture(allocator);
        REQUIRE(fixture.Start());
        const ObjectHandle only = fixture.first;
        // Collect가 두 대상을 회수하지 않게 붙잡는다(NewObject의 RootRef는 Start에서 놓았다).
        auto pinned = fixture.registry.TryPin<EditorMetaHolder>(fixture.access, only);
        auto pinnedSecond =
            fixture.registry.TryPin<EditorMetaHolder>(fixture.access, fixture.second);
        REQUIRE(pinned && pinnedSecond);

        const EditConditionProgram& boost = fixture.Meta("boost").showIf;
        CHECK(Is(fixture.Evaluate("boost", boost, only), EditConditionResult::False));
        REQUIRE(fixture.Change(
            only, [](EditorMetaHolder& holder) { holder.mode = EditorMetaMode::Double; }));
        CHECK(Is(fixture.Evaluate("boost", boost, only), EditConditionResult::True));

        const auto nullTest = [&](StringView name, EditConditionOp(&ops)[3]) noexcept {
            ops[0].code = EditConditionOpCode::LoadField;
            ops[0].field = FieldNamed(*fixture.schema, name)->id;
            ops[1].code = EditConditionOpCode::PushNull;
            ops[2].code = EditConditionOpCode::Equal;
            return EditConditionProgram{Span<const EditConditionOp>(ops, 3),
                                        Span<const char>("x == null", 9)};
        };
        const auto writeField = [&](StringView name, const FieldValue& value) noexcept {
            const PathStep step{FieldNamed(*fixture.schema, name)->id, 0, PathSelector::None};
            return PathWrite(fixture.registry, fixture.access, only,
                             PropertyPath{Span<const PathStep>(&step, 1)}, value)
                .IsOk();
        };

        // ClassRef null은 TypeId로 본다.
        EditConditionOp classOps[3];
        const EditConditionProgram classNull = nullTest("kind", classOps);
        CHECK(Is(fixture.Evaluate("kind", classNull, only), EditConditionResult::True));
        FieldValue kind(allocator);
        kind.kind = ValueKind::ClassReference;
        kind.guid = TypeIdOf<EditorMetaHolder>();
        REQUIRE(writeField("kind", kind));
        CHECK(Is(fixture.Evaluate("kind", classNull, only), EditConditionResult::False));

        // Weak 대상이 회수되면 null이다.
        EditConditionOp weakOps[3];
        const EditConditionProgram weakNull = nullTest("watch", weakOps);
        CHECK(Is(fixture.Evaluate("watch", weakNull, only), EditConditionResult::True));
        auto doomed = fixture.registry.NewObject<EditorMetaHolder>(
            fixture.access, TypeIdOf<EditorMetaHolder>(), {}, {});
        REQUIRE(doomed);
        const ObjectHandle doomedHandle = doomed.Value().Handle();
        FieldValue watch(allocator);
        watch.kind = ValueKind::WeakObjectReference;
        watch.reference = doomedHandle;
        REQUIRE(writeField("watch", watch));
        CHECK(Is(fixture.Evaluate("watch", weakNull, only), EditConditionResult::False));
        doomed.Value().Reset();
        REQUIRE(fixture.registry.RequestDestroy(fixture.access, doomedHandle));
        REQUIRE(fixture.registry.Collect(fixture.access));
        CHECK(Is(fixture.Evaluate("watch", weakNull, only), EditConditionResult::True));

        // NaN은 어느 순서 비교도 참이 아니다.
        const EditConditionProgram& show = fixture.Meta("strength").showIf;
        REQUIRE(fixture.Change(only, [](EditorMetaHolder& holder) {
            holder.ratio = platform::BitCast<float>(0x7fc00000u);
        }));
        CHECK(
            Is(fixture.Evaluate("strength", Slice(show, 0, 3), only), EditConditionResult::False));

        // Float32 필드와 Float64 필드는 double로 넓혀 비교한다(ratio < offset).
        EditConditionOp mixed[3];
        mixed[0].code = EditConditionOpCode::LoadField;
        mixed[0].field = FieldNamed(*fixture.schema, "ratio")->id;
        mixed[1].code = EditConditionOpCode::LoadField;
        mixed[1].field = FieldNamed(*fixture.schema, "offset")->id;
        mixed[2].code = EditConditionOpCode::Less;
        const EditConditionProgram ratioBelowOffset{Span<const EditConditionOp>(mixed, 3),
                                                    Span<const char>("ratio < offset", 14)};
        REQUIRE(fixture.Change(only, [](EditorMetaHolder& holder) {
            holder.ratio = 0.25f;
            holder.offset = 0.5;
        }));
        CHECK(Is(fixture.Evaluate("strength", ratioBelowOffset, only), EditConditionResult::True));

        // 함수 결과가 대상마다 갈리면 Indeterminate다(IsTunable — delay > 0).
        REQUIRE(fixture.Change(fixture.first, [](EditorMetaHolder& holder) { holder.delay = 0; }));
        REQUIRE(fixture.Change(fixture.second, [](EditorMetaHolder& holder) { holder.delay = 5; }));
        CHECK(Is(fixture.Evaluate("strength", Slice(show, 15, 1)),
                 EditConditionResult::Indeterminate));

        // struct 주인(경로가 있는 주인)도 static 함수는 부른다.
        const PathStep entryStep{FieldNamed(*fixture.schema, "entries")->id, 0,
                                 PathSelector::Index};
        EditConditionOwner structOwner{PathTarget(only),
                                       PropertyPath{Span<const PathStep>(&entryStep, 1)}};
        EditConditionTarget target{&fixture.registry,
                                   &fixture.access,
                                   &fixture.types,
                                   &allocator,
                                   Span<const EditConditionOwner>(&structOwner, 1),
                                   fixture.schema->id,
                                   FieldNamed(*fixture.schema, "strength")->id};
        CHECK(Is(EvaluateEditCondition(target, Slice(show, 17, 1)), EditConditionResult::True));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 후보 함수(Options — CU1e1): 대상마다 부르고 첫 대상 순서의 교집합, 후보 함수 없음 NotFound,
// struct 주인의 멤버 함수 InvalidArgument.
TEST(EditCondition_CallEditOptions) {
    SystemAllocator allocator;
    {
        ConditionFixture fixture(allocator);
        REQUIRE(fixture.Start());
        REQUIRE(
            fixture.Change(fixture.second, [](EditorMetaHolder& holder) { holder.delay = 200; }));
        const FieldEditorMeta& preset = fixture.Meta("preset");
        EditConditionOwner owners[2] = {{PathTarget(fixture.first)}, {PathTarget(fixture.second)}};
        EditConditionTarget target{&fixture.registry,
                                   &fixture.access,
                                   &fixture.types,
                                   &allocator,
                                   Span<const EditConditionOwner>(owners + 1, 1),
                                   fixture.schema->id,
                                   FieldNamed(*fixture.schema, "preset")->id};
        Array<String> choices(allocator);
        REQUIRE(CallEditOptions(target, preset, choices));
        REQUIRE(choices.Size() == 3);
        CHECK(choices[0].View() == StringView("Low") && choices[2].View() == StringView("Ultra"));

        target.owners = Span<const EditConditionOwner>(owners, 2);
        REQUIRE(CallEditOptions(target, preset, choices));
        REQUIRE(choices.Size() == 2);
        CHECK(choices[0].View() == StringView("Low") && choices[1].View() == StringView("High"));

        CHECK(CallEditOptions(target, fixture.Meta("delay"), choices).Error() ==
              ErrorCode::NotFound);
        CHECK(choices.Size() == 0);
        const PathStep entryStep{FieldNamed(*fixture.schema, "entries")->id, 0,
                                 PathSelector::Index};
        EditConditionOwner structOwner{PathTarget(fixture.first),
                                       PropertyPath{Span<const PathStep>(&entryStep, 1)}};
        target.owners = Span<const EditConditionOwner>(&structOwner, 1);
        CHECK(CallEditOptions(target, preset, choices).Error() == ErrorCode::InvalidArgument);

        // 반환 형식이 문자열·Name 배열이 아니면 TypeMismatch(IsTunable — bool), 문맥 누락은
        // InvalidArgument다.
        FieldEditorMeta wrong = preset;
        wrong.options = fixture.Meta("strength").showIf.ops[15].function;
        target.owners = Span<const EditConditionOwner>(owners, 1);
        CHECK(CallEditOptions(target, wrong, choices).Error() == ErrorCode::TypeMismatch);
        target.types = nullptr;
        CHECK(CallEditOptions(target, preset, choices).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 실패: 모르는 필드(PathRead NotFound)·struct 주인의 멤버 호출(InvalidArgument)·문맥 누락. Error
// 로그는 (필드, 원인)마다 한 번이다.
TEST(EditCondition_FailuresLogOncePerFieldAndCause) {
    SystemAllocator allocator;
    SystemAllocator logAllocator;
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    config.globalMinimum = LogLevel::Trace;
    EditConditionLogSink sink;
    LogSystem logs(logAllocator, config);
    REQUIRE(logs.AddSink(sink));
    REQUIRE(logs.Start());
    {
        LogInstallScope installed(logs);
        ConditionFixture fixture(allocator);
        REQUIRE(fixture.Start());
        // 다른 시험과 겹치지 않는 진단 필드 ID다(로그 한 번 표는 프로세스 전체).
        const Guid field{0x45434e4446414931ull, 0x0000000000000001ull};
        EditConditionOp unknown[1];
        unknown[0].code = EditConditionOpCode::LoadField;
        unknown[0].field = Guid{0x1234ull, 0x5678ull};
        const EditConditionProgram missing{Span<const EditConditionOp>(unknown, 1),
                                           Span<const char>("x", 1)};
        EditConditionOwner owner{PathTarget(fixture.first)};
        EditConditionTarget target{&fixture.registry,
                                   &fixture.access,
                                   &fixture.types,
                                   &allocator,
                                   Span<const EditConditionOwner>(&owner, 1),
                                   fixture.schema->id,
                                   field};
        auto first = EvaluateEditCondition(target, missing);
        auto again = EvaluateEditCondition(target, missing);
        CHECK(!first && first.Error() == ErrorCode::NotFound);
        CHECK(!again && again.Error() == ErrorCode::NotFound);

        // struct 주인(경로가 있는 주인)에 멤버 함수 호출은 계약 위반이다.
        const EditConditionProgram& show = fixture.Meta("strength").showIf;
        const PathStep entryStep{FieldNamed(*fixture.schema, "entries")->id, 0,
                                 PathSelector::Index};
        EditConditionOwner structOwner{PathTarget(fixture.first),
                                       PropertyPath{Span<const PathStep>(&entryStep, 1)}};
        target.owners = Span<const EditConditionOwner>(&structOwner, 1);
        auto member = EvaluateEditCondition(target, Slice(show, 15, 1));
        CHECK(!member && member.Error() == ErrorCode::InvalidArgument);

        // 문맥 누락은 InvalidArgument다(같은 필드·표·원인이라 로그는 더 늘지 않는다).
        target.types = nullptr;
        auto noTypes = EvaluateEditCondition(target, Slice(show, 15, 1));
        CHECK(!noTypes && noTypes.Error() == ErrorCode::InvalidArgument);

        logs.Pump();
        CHECK(sink.errors == 2);
    }

    logs.Stop();
    CHECK(allocator.Stats().liveAllocations == 0);
}
#endif

} // namespace edit_condition_evaluation_tests_file
