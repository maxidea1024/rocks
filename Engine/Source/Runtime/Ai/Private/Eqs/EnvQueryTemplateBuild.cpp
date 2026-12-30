#include "../AiLog.h"

#include <Ai/Eqs/Contexts/EnvQueryContext.generated.h>
#include <Ai/Eqs/Contexts/EnvQueryContext.h>
#include <Ai/Eqs/Contexts/EnvQueryContextItem.generated.h>
#include <Ai/Eqs/Contexts/EnvQueryContextItem.h>
#include <Ai/Eqs/Contexts/EnvQueryContextRegistry.h>
#include <Ai/Eqs/EnvQuery.generated.h>
#include <Ai/Eqs/EnvQuery.h>
#include <Ai/Eqs/EnvQueryBuildContext.h>
#include <Ai/Eqs/EnvQueryGenerator.generated.h>
#include <Ai/Eqs/EnvQueryGenerator.h>
#include <Ai/Eqs/EnvQueryOption.generated.h>
#include <Ai/Eqs/EnvQueryOption.h>
#include <Ai/Eqs/EnvQueryTemplate.h>
#include <Ai/Eqs/EnvQueryTest.generated.h>
#include <Ai/Eqs/EnvQueryTest.h>
#include <Ai/Eqs/Items/EnvQueryItemType.h>
#include <Ai/Eqs/Script/EnvQueryScriptContext.generated.h>
#include <Ai/Eqs/Script/EnvQueryScriptContext.h>
#include <Core/Move.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>

// EQS template 만들기다(UE UEnvQueryManager::CreateQueryInstance — Docs/Design/AiRuntime 11.7절).
namespace rocks {

// 만들기 상태다(에셋 범위 한 번 — 노드 Borrow·이름·기반 설정 복사).
class EnvQueryTemplateBuilder {
public:
    EnvQueryTemplateBuilder(ObjectRegistry& assets, const ObjectAccessContext& access,
                            Allocator& allocator) noexcept
        : assets_(assets), access_(access), allocator_(allocator),
          context_(*this, assets, access, allocator) {
    }

    Result<SharedPtr<const EnvQueryTemplate>> Build(ObjectHandle query) noexcept;

    Result<UniquePtr<EnvQueryRuntimeGenerator>> CreateGenerator(ObjectHandle handle) noexcept;

    Result<void> CheckContextType(const Guid& context, StringView field) noexcept;

    Result<void> CheckActorClass(const Guid& actorClass, StringView field) noexcept;
    Result<void> CheckDerivedClass(const Guid& type, const Guid& base, StringView field) noexcept;

private:
    using TestList = Array<UniquePtr<EnvQueryRuntimeTest>>;

    Result<void> AppendNodeLabel(ObjectHandle handle, String& out) noexcept;
    Result<UniquePtr<EnvQueryRuntimeTest>> CreateTest(ObjectHandle handle) noexcept;
    Result<void> BuildOption(EnvQueryTemplate& output, ObjectHandle option,
                             int32 sourceIndex) noexcept;
    Result<void> SortTests(EnvQueryTemplate::Option& option) noexcept;
    void ReportInvalid(StringView field, StringView reason) const noexcept;

    ObjectRegistry& assets_;
    const ObjectAccessContext& access_;
    Allocator& allocator_;
    EnvQueryBuildContext context_;
    StringView queryName_;
};

namespace {

// 노드 이름의 글자다(비면 형식 이름).
StringView TypeNameOf(const TypeLease& type) noexcept {
    const TypeSchema& schema = type.Schema();
    const Span<const char> name = schema.toolName.Size() != 0 ? schema.toolName : schema.name;
    return StringView(name.Data(), name.Size());
}

// UE FAllMatching: 거르는 시험(Score가 아님) 먼저, 같은 무리에서 비용 낮은 것 먼저.
bool EqsTestBefore(const EnvQueryRuntimeTest& a, const EnvQueryRuntimeTest& b) noexcept {
    const bool filterA = a.Purpose() != EnvTestPurpose::Score;
    const bool filterB = b.Purpose() != EnvTestPurpose::Score;
    if (filterA != filterB) {
        return filterA;
    }

    return static_cast<uint8>(a.Cost()) < static_cast<uint8>(b.Cost());
}

// order를 안정 정렬한다(UE StableSort — 삽입 정렬, 시험 수가 작다).
void StableSortEqsTests(Array<uint16>& order,
                        const Array<UniquePtr<EnvQueryRuntimeTest>>& tests) noexcept {
    for (usize index = 1; index < order.Size(); ++index) {
        const uint16 moving = order[index];
        usize at = index;
        while (at > 0 && EqsTestBefore(*tests[moving], *tests[order[at - 1]])) {
            order[at] = order[at - 1];
            --at;
        }

        order[at] = moving;
    }
}

} // namespace

TypeRegistry& EnvQueryBuildContext::Types() const noexcept {
    return assets_.Types();
}

Result<UniquePtr<EnvQueryRuntimeGenerator>>
EnvQueryBuildContext::CreateGenerator(ObjectHandle generator) noexcept {
    // 자식 만들기가 노드 이름을 바꾸므로 지금 이름을 되돌린다.
    const StringView saved = nodeName_;
    auto created = builder_.CreateGenerator(generator);
    nodeName_ = saved;
    return created;
}

Result<void> EnvQueryBuildContext::CheckContextType(const Guid& context,
                                                    StringView field) const noexcept {
    return builder_.CheckContextType(context, field);
}

Result<void> EnvQueryBuildContext::CheckActorClass(const Guid& actorClass,
                                                   StringView field) const noexcept {
    return builder_.CheckActorClass(actorClass, field);
}

Result<void> EnvQueryBuildContext::CheckDerivedClass(const Guid& type, const Guid& base,
                                                     StringView field) const noexcept {
    return builder_.CheckDerivedClass(type, base, field);
}

void EnvQueryTemplateBuilder::ReportInvalid(StringView field, StringView reason) const noexcept {
    Log::Error(LogEqs, "Query [{Query}] node [{Node}] {Field} is invalid: {Reason}", queryName_,
               context_.NodeName(), field, reason);
}

Result<void> EnvQueryTemplateBuilder::CheckContextType(const Guid& context,
                                                       StringView field) noexcept {
    if (context == Guid{}) {
        return Result<void>::Success();
    }

    TypeRegistry& types = assets_.Types();
    auto lease = types.AcquireValueType(context, TypeKind::Struct);
    if (!lease && lease.Error() == ErrorCode::NotFound) {
        // Sparks 클래스는 World의 script session이 등록한다 — 질의가 값을 준비할 때 푼다(AID114).
        return Result<void>::Success();
    }

    if (!lease && lease.Error() != ErrorCode::TypeMismatch) {
        return Result<void>::Failure(lease.Error());
    }

    // struct가 아니면 스크립트 context 클래스다(기반 자신은 안 된다).
    const TypeId scriptBase = GeneratedType<EnvQueryScriptContext>::Id();
    if (!lease && context != scriptBase && types.AcquireDerivedClass(context, scriptBase)) {
        return Result<void>::Success();
    }

    if (!lease || !lease.Value().IsA(GeneratedType<EnvQueryContext>::Id())) {
        ReportInvalid(field, "the type is neither an EnvQueryContext struct nor a Sparks class "
                             "derived from EnvQueryScriptContext");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (context != GeneratedType<EnvQueryContextItem>::Id() &&
        FindEnvQueryContext(context) == nullptr) {
        ReportInvalid(field, "the context type is not registered with RegisterEnvQueryContext");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<void> EnvQueryTemplateBuilder::CheckActorClass(const Guid& actorClass,
                                                      StringView field) noexcept {
    if (actorClass == Guid{}) {
        ReportInvalid(field, "no actor class is set");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto lease = assets_.Types().AcquireDerivedClass(actorClass, GeneratedType<Actor>::Id());
    if (!lease) {
        ReportInvalid(field, "the type is not a registered Actor class");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<void> EnvQueryTemplateBuilder::CheckDerivedClass(const Guid& type, const Guid& base,
                                                        StringView field) noexcept {
    if (type == Guid{} || !assets_.Types().AcquireDerivedClass(type, base)) {
        ReportInvalid(field, "the type is not a registered class derived from the required base");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<void> EnvQueryTemplateBuilder::AppendNodeLabel(ObjectHandle handle, String& out) noexcept {
    const usize before = out.ByteCount();
    if (assets_.GetName(access_, handle, out) && out.ByteCount() != before) {
        return Result<void>::Success();
    }

    auto type = assets_.AcquireType(access_, handle);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    return out.TryAppend(TypeNameOf(type.Value()));
}

Result<UniquePtr<EnvQueryRuntimeGenerator>>
EnvQueryTemplateBuilder::CreateGenerator(ObjectHandle handle) noexcept {
    using Created = Result<UniquePtr<EnvQueryRuntimeGenerator>>;
    if (handle.IsNull()) {
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    auto borrowed = assets_.Resolve<EnvQueryGenerator>(access_, handle);
    if (!borrowed) {
        return Created::Failure(borrowed.Error());
    }

    auto data = borrowed.Value().Get();
    if (!data) {
        return Created::Failure(data.Error());
    }

    const EnvQueryGenerator& generator = *data.Value();
    String label(allocator_);
    if (auto named = AppendNodeLabel(handle, label); !named) {
        return Created::Failure(named.Error());
    }

    context_.nodeName_ = label.View();
    auto created = generator.CreateRuntimeGenerator(context_);
    if (!created || created.Value().Get() == nullptr) {
        const ErrorCode code = created ? ErrorCode::InvalidArgument : created.Error();
        Log::Error(LogEqs, "Query [{Query}] generator [{Node}] can't be created: {Error}",
                   queryName_, label.View(), ErrorCodeName(code));
        return Created::Failure(code);
    }

    EnvQueryRuntimeGenerator& runtime = *created.Value();
    if (auto copied = runtime.optionName_.TryAssign(generator.optionName.View()); !copied) {
        return Created::Failure(copied.Error());
    }

    if (auto copied = runtime.nodeName_.TryAssign(label.View()); !copied) {
        return Created::Failure(copied.Error());
    }

    runtime.autoSortTests_ = generator.autoSortTests;
    runtime.normalization_ = generator.normalization;
    return created;
}

Result<UniquePtr<EnvQueryRuntimeTest>>
EnvQueryTemplateBuilder::CreateTest(ObjectHandle handle) noexcept {
    using Created = Result<UniquePtr<EnvQueryRuntimeTest>>;
    auto borrowed = assets_.Resolve<EnvQueryTest>(access_, handle);
    if (!borrowed) {
        return Created::Failure(borrowed.Error());
    }

    auto data = borrowed.Value().Get();
    if (!data) {
        return Created::Failure(data.Error());
    }

    const EnvQueryTest& test = *data.Value();
    String label(allocator_);
    if (auto named = AppendNodeLabel(handle, label); !named) {
        return Created::Failure(named.Error());
    }

    context_.nodeName_ = label.View();
    auto created = test.CreateRuntimeTest(context_);
    if (!created || created.Value().Get() == nullptr) {
        const ErrorCode code = created ? ErrorCode::InvalidArgument : created.Error();
        Log::Error(LogEqs, "Query [{Query}] test [{Node}] can't be created: {Error}", queryName_,
                   label.View(), ErrorCodeName(code));
        return Created::Failure(code);
    }

    // 기반 설정을 복사한다(UE 시험 복제).
    EnvQueryRuntimeTest& runtime = *created.Value();
    if (auto copied = runtime.nodeName_.TryAssign(label.View()); !copied) {
        return Created::Failure(copied.Error());
    }

    runtime.purpose_ = test.testPurpose;
    runtime.filterOperator_ = test.multipleContextFilterOp;
    runtime.scoreOperator_ = test.multipleContextScoreOp;
    runtime.filterType_ = test.filterType;
    runtime.scoringEquation_ = test.scoringEquation;
    test.ResolveValueKind(runtime.filterType_, runtime.scoringEquation_);
    runtime.clampMinType_ = test.clampMinType;
    runtime.clampMaxType_ = test.clampMaxType;
    runtime.normalizationType_ = test.normalizationType;
    runtime.defineReferenceValue_ = test.defineReferenceValue;
    Result<void> copied = runtime.boolValue_.TryCopyFrom(test.boolValue, allocator_);
    if (copied) {
        copied = runtime.floatValueMin_.TryCopyFrom(test.floatValueMin, allocator_);
    }

    if (copied) {
        copied = runtime.floatValueMax_.TryCopyFrom(test.floatValueMax, allocator_);
    }

    if (copied) {
        copied = runtime.scoreClampMin_.TryCopyFrom(test.scoreClampMin, allocator_);
    }

    if (copied) {
        copied = runtime.scoreClampMax_.TryCopyFrom(test.scoreClampMax, allocator_);
    }

    if (copied) {
        copied = runtime.scoringFactor_.TryCopyFrom(test.scoringFactor, allocator_);
    }

    if (copied) {
        copied = runtime.referenceValue_.TryCopyFrom(test.referenceValue, allocator_);
    }

    if (!copied) {
        return Created::Failure(copied.Error());
    }

    return created;
}

Result<void> EnvQueryTemplateBuilder::SortTests(EnvQueryTemplate::Option& option) noexcept {
    const usize count = option.tests.Size();
    if (auto reserved = option.defaultOrder.TryReserve(count); !reserved) {
        return reserved;
    }

    if (auto reserved = option.singleResultOrder.TryReserve(count); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < count; ++index) {
        (void)option.defaultOrder.TryPushBack(static_cast<uint16>(index));
    }

    const bool autoSort = option.generator->AutoSortTests();
    if (autoSort) {
        StableSortEqsTests(option.defaultOrder, option.tests);
    }

    // SingleResult(UE bOptionSingleResultSearch): 가장 비싼 Filter 하나를 빼고 정렬한 뒤 끝에
    // 붙인다. 뒤에서 앞으로 보며 처음이거나 비용이 더 큰 것 — 같은 비용이면 뒤의 것.
    usize expensive = count;
    if (autoSort) {
        for (usize index = count; index-- > 0;) {
            const EnvQueryRuntimeTest& test = *option.tests[index];
            if (test.Purpose() == EnvTestPurpose::Filter &&
                (expensive == count || static_cast<uint8>(option.tests[expensive]->Cost()) <
                                           static_cast<uint8>(test.Cost()))) {
                expensive = index;
            }
        }
    }

    for (usize index = 0; index < count; ++index) {
        if (index != expensive) {
            (void)option.singleResultOrder.TryPushBack(static_cast<uint16>(index));
        }
    }

    if (autoSort) {
        StableSortEqsTests(option.singleResultOrder, option.tests);
    }

    if (expensive != count) {
        (void)option.singleResultOrder.TryPushBack(static_cast<uint16>(expensive));
    }

    return Result<void>::Success();
}

Result<void> EnvQueryTemplateBuilder::BuildOption(EnvQueryTemplate& output, ObjectHandle option,
                                                  int32 sourceIndex) noexcept {
    ObjectHandle generatorHandle;
    Array<ObjectHandle> testHandles(allocator_);
    {
        auto borrowed = assets_.Resolve<EnvQueryOption>(access_, option);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto data = borrowed.Value().Get();
        if (!data) {
            return Result<void>::Failure(data.Error());
        }

        generatorHandle = data.Value()->generator.Handle();
        if (auto copied = testHandles.TryAppend(data.Value()->tests.View()); !copied) {
            return copied;
        }
    }

    if (generatorHandle.IsNull()) {
        Log::Error(LogEqs,
                   "Trying to spawn a query with broken Template (generator:MISSING): {Query}, "
                   "option {Option}",
                   queryName_, sourceIndex);
        return Result<void>::Success();
    }

    auto generator = CreateGenerator(generatorHandle);
    if (!generator) {
        return Result<void>::Failure(generator.Error());
    }

    if (!generator.Value()->IsValidGenerator()) {
        Log::Error(
            LogEqs,
            "Trying to spawn a query with broken Template (generator:invalid itemType:{Item}): "
            "{Query}, option {Option}",
            generator.Value()->ItemType() != nullptr ? StringView("ok") : StringView("MISSING"),
            queryName_, sourceIndex);
        return Result<void>::Success();
    }

    EnvQueryTemplate::Option made(allocator_);
    made.sourceOptionIndex = sourceIndex;
    made.generator = Move(generator.Value());
    const EnvQueryItemType* itemType = made.generator->ItemType();
    for (const ObjectHandle testHandle : testHandles) {
        if (testHandle.IsNull()) {
            Log::Warning(LogEqs,
                         "Query [{Query}] can't use test [None] in option {Option} [{OptionName}], "
                         "removing it",
                         queryName_, sourceIndex, made.generator->OptionName());
            continue;
        }

        auto test = CreateTest(testHandle);
        if (!test) {
            return Result<void>::Failure(test.Error());
        }

        if (!test.Value()->IsSupportedItem(itemType)) {
            Log::Warning(
                LogEqs,
                "Query [{Query}] can't use test [{Test}] in option {Option} [{OptionName}], "
                "removing it",
                queryName_, test.Value()->NodeName(), sourceIndex, made.generator->OptionName());
            continue;
        }

        if (auto pushed = made.tests.TryPushBack(Move(test.Value())); !pushed) {
            return pushed;
        }
    }

    if (auto sorted = SortTests(made); !sorted) {
        return sorted;
    }

    return output.options_.TryPushBack(Move(made));
}

Result<SharedPtr<const EnvQueryTemplate>>
EnvQueryTemplateBuilder::Build(ObjectHandle query) noexcept {
    using Built = Result<SharedPtr<const EnvQueryTemplate>>;
    auto made = SharedPtr<EnvQueryTemplate>::TryMake(allocator_, allocator_);
    if (!made) {
        return Built::Failure(made.Error());
    }

    EnvQueryTemplate& output = *made.Value();
    output.asset_ = query;
    output.names_ = assets_.Names();
    if (auto named = AppendNodeLabel(query, output.name_); !named) {
        return Built::Failure(named.Error());
    }

    queryName_ = output.name_.View();
    context_.queryName_ = queryName_;
    Array<ObjectHandle> options(allocator_);
    {
        auto borrowed = assets_.Resolve<EnvQuery>(access_, query);
        if (!borrowed) {
            Log::Error(LogEqs, "Query [{Query}] can't be borrowed: {Error}", queryName_,
                       ErrorCodeName(borrowed.Error()));
            return Built::Failure(borrowed.Error());
        }

        auto data = borrowed.Value().Get();
        if (!data) {
            Log::Error(LogEqs, "Query [{Query}] can't be borrowed: {Error}", queryName_,
                       ErrorCodeName(data.Error()));
            return Built::Failure(data.Error());
        }

        if (auto copied = options.TryAppend(data.Value()->options.View()); !copied) {
            return Built::Failure(copied.Error());
        }
    }

    for (usize index = 0; index < options.Size(); ++index) {
        const int32 sourceIndex = static_cast<int32>(index);
        if (options[index].IsNull()) {
            Log::Error(LogEqs,
                       "Trying to spawn a query with broken Template (null option): {Query}, "
                       "option {Option}",
                       queryName_, sourceIndex);
            continue;
        }

        if (auto built = BuildOption(output, options[index], sourceIndex); !built) {
            return Built::Failure(built.Error());
        }
    }

    if (output.options_.IsEmpty()) {
        Log::Warning(LogEqs, "Query [{Query}] doesn't have any valid options!", queryName_);
        return Built::Failure(ErrorCode::InvalidArgument);
    }

    return Built::Success(SharedPtr<const EnvQueryTemplate>(Move(made.Value())));
}

Result<SharedPtr<const EnvQueryTemplate>> BuildEnvQueryTemplate(ObjectRegistry& assets,
                                                                const ObjectAccessContext& access,
                                                                ObjectHandle query,
                                                                Allocator& allocator) noexcept {
    if (query.IsNull()) {
        Log::Warning(LogEqs, "Query [None] doesn't have any valid options!");
        return Result<SharedPtr<const EnvQueryTemplate>>::Failure(ErrorCode::InvalidArgument);
    }

    EnvQueryTemplateBuilder builder(assets, access, allocator);
    return builder.Build(query);
}

} // namespace rocks
