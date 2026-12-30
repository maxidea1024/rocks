#include "WorldConditionsLog.h"

#include <Base/NumericLimits.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <WorldConditions/WorldCondition.generated.h>
#include <WorldConditions/WorldCondition.h>
#include <WorldConditions/WorldConditionBuildContext.h>
#include <WorldConditions/WorldConditionLimits.h>
#include <WorldConditions/WorldConditionQuery.h>
#include <WorldConditions/WorldConditionSchema.h>
#include <WorldConditions/WorldConditionTemplate.h>

// 조건 식 만들기다(UE FWorldConditionQueryDefinition::Initialize — Docs/Design/SmartObject 2.3절).
namespace rocks {

// 식 하나를 만드는 동안의 상태다. 데이터 오류는 기록하고 이어 가며, 할당 실패는 바로 멈춘다.
class WorldConditionBuilder {
public:
    WorldConditionBuilder(ObjectRegistry& assets, const ObjectAccessContext& access,
                          const WorldConditionSchema& schema,
                          const SharedPtr<const WorldConditionContextLayout>& layout,
                          StringView owner, Allocator& allocator) noexcept
        : assets_(assets), access_(access), schema_(schema), layout_(layout), owner_(owner),
          allocator_(allocator), context_(assets, access, *layout, owner, allocator) {
    }

    Result<SharedPtr<const WorldConditionTemplate>>
    Build(const WorldConditionQuery& query) noexcept;

private:
    // 첫 오류를 남긴다.
    void Fail(ErrorCode code) noexcept {
        if (error_ == ErrorCode::None) {
            error_ = code;
        }
    }

    // 조건 index를 output 뒤에 붙인다. 실패는 할당 실패처럼 이어 갈 수 없는 오류뿐이다.
    Result<void> AddCondition(ObjectHandle handle, usize index,
                              WorldConditionTemplate& output) noexcept;
    Result<void> PlaceState(WorldConditionTemplate::Item& item,
                            WorldConditionTemplate& output) noexcept;

    ObjectRegistry& assets_;
    const ObjectAccessContext& access_;
    const WorldConditionSchema& schema_;
    const SharedPtr<const WorldConditionContextLayout>& layout_;
    StringView owner_;
    Allocator& allocator_;
    WorldConditionBuildContext context_;
    ErrorCode error_ = ErrorCode::None;
};

TypeRegistry& WorldConditionBuildContext::Types() const noexcept {
    return assets_.Types();
}

WorldConditionDataRef WorldConditionBuildContext::FindData(StringView name,
                                                           TypeId type) const noexcept {
    const WorldConditionDataRef found = layout_.Find(name);
    if (!found.IsValid() || layout_.TypeAt(found.index) == type) {
        return found;
    }

    // 클래스 data는 기반 클래스로도 읽는다.
    if (layout_.IsClassAt(found.index)) {
        auto lease = Types().Acquire(layout_.TypeAt(found.index));
        if (lease && lease.Value().IsA(type)) {
            return found;
        }
    }

    return WorldConditionDataRef{};
}

Result<WorldConditionDataRef> WorldConditionBuildContext::RequireData(StringView name,
                                                                      TypeId type) const noexcept {
    const WorldConditionDataRef found = FindData(name, type);
    if (found.IsValid()) {
        return Result<WorldConditionDataRef>::Success(found);
    }

    Log::Error(
        LogWorldConditions,
        "World conditions ({Owner}): condition ({Condition}) needs the context data ({Name}), "
        "but the schema has none of that name and type",
        owner_, conditionName_, name);
    return Result<WorldConditionDataRef>::Failure(ErrorCode::NotFound);
}

Result<void> WorldConditionBuilder::PlaceState(WorldConditionTemplate::Item& item,
                                               WorldConditionTemplate& output) noexcept {
    const usize size = item.condition->StateSize();
    if (size == 0) {
        return Result<void>::Success();
    }

    const usize alignment = item.condition->StateAlignment();
    const bool powerOfTwo = alignment != 0 && (alignment & (alignment - 1)) == 0;
    const usize offset =
        powerOfTwo ? (output.stateBlockSize_ + alignment - 1) & ~(alignment - 1) : usize{0};
    constexpr usize OffsetLimit = NumericLimits<uint32>::Max();
    if (!powerOfTwo || offset > OffsetLimit || size > OffsetLimit - offset) {
        Log::Error(
            LogWorldConditions,
            "World conditions ({Owner}): the state of condition ({Condition}) has an invalid "
            "size or alignment",
            owner_, context_.conditionName_);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    item.stateOffset = static_cast<uint32>(offset);
    output.stateBlockSize_ = offset + size;
    if (alignment > output.stateBlockAlignment_) {
        output.stateBlockAlignment_ = alignment;
    }

    return Result<void>::Success();
}

Result<void> WorldConditionBuilder::AddCondition(ObjectHandle handle, usize index,
                                                 WorldConditionTemplate& output) noexcept {
    if (handle.IsNull()) {
        Log::Error(LogWorldConditions, "World conditions ({Owner}): condition {Index} is empty",
                   owner_, index);
        Fail(ErrorCode::InvalidArgument);
        return Result<void>::Success();
    }

    // 파괴된 객체처럼 읽지 못하는 참조다. 뒤 조건의 잘못도 알리려고 이어 간다.
    const auto unreadable = [&](ErrorCode code) noexcept {
        Log::Error(LogWorldConditions,
                   "World conditions ({Owner}): condition {Index} can't be read: {Error}", owner_,
                   index, ErrorCodeName(code));
        Fail(code);
        return Result<void>::Success();
    };

    auto type = assets_.AcquireType(access_, handle);
    if (!type) {
        return unreadable(type.Error());
    }

    context_.conditionName_ = type.Value().Name();
    if (!schema_.IsConditionAllowed(type.Value())) {
        Log::Error(LogWorldConditions,
                   "World conditions ({Owner}): condition {Index} ({Condition}) is not allowed by "
                   "the schema",
                   owner_, index, context_.conditionName_);
        Fail(ErrorCode::InvalidArgument);
        return Result<void>::Success();
    }

    auto borrowed = assets_.Resolve<WorldCondition>(access_, handle);
    if (!borrowed) {
        return unreadable(borrowed.Error());
    }

    auto data = borrowed.Value().Get();
    if (!data) {
        return unreadable(data.Error());
    }

    // 첫 조건의 깊이와 연산은 읽지 않는다.
    const WorldCondition& condition = *data.Value();
    const uint8 depth = index == 0 ? uint8{0} : condition.expressionDepth;
    if (depth > WorldConditionMaxDepth) {
        Log::Error(LogWorldConditions,
                   "World conditions ({Owner}): condition {Index} ({Condition}) has the expression "
                   "depth {Depth}, but {Limit} is the deepest",
                   owner_, index, context_.conditionName_, depth, WorldConditionMaxDepth);
        Fail(ErrorCode::InvalidArgument);
        return Result<void>::Success();
    }

    auto created = condition.CreateRuntimeCondition(context_);
    if (!created && created.Error() == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(created.Error());
    }

    if (!created || created.Value().Get() == nullptr) {
        const ErrorCode code = created ? ErrorCode::InvalidArgument : created.Error();
        Log::Error(LogWorldConditions,
                   "World conditions ({Owner}): condition {Index} ({Condition}) can't be created: "
                   "{Error}",
                   owner_, index, context_.conditionName_, ErrorCodeName(code));
        Fail(code);
        return Result<void>::Success();
    }

    WorldConditionTemplate::Item item;
    item.condition = Move(created.Value());
    item.conditionOperator = condition.conditionOperator;
    item.invert = condition.invert;
    if (auto placed = PlaceState(item, output); !placed) {
        Fail(placed.Error());
        return Result<void>::Success();
    }

    // 앞 항목은 다음 깊이를 안다. 오류가 있던 식은 버리므로 사이가 비어도 된다.
    if (!output.items_.IsEmpty()) {
        output.items_[output.items_.Size() - 1].nextDepth = depth;
    }

    return output.items_.TryPushBack(Move(item));
}

Result<SharedPtr<const WorldConditionTemplate>>
WorldConditionBuilder::Build(const WorldConditionQuery& query) noexcept {
    using Made = Result<SharedPtr<const WorldConditionTemplate>>;
    const Span<const ObjectHandle> handles = query.conditions.View();
    if (handles.Size() > WorldConditionMaxConditions) {
        Log::Error(LogWorldConditions,
                   "World conditions ({Owner}): the expression has more than {Limit} conditions",
                   owner_, WorldConditionMaxConditions);
        return Made::Failure(ErrorCode::CapacityExceeded);
    }

    auto made = SharedPtr<WorldConditionTemplate>::TryMake(allocator_, allocator_);
    if (!made) {
        return Made::Failure(made.Error());
    }

    WorldConditionTemplate& output = *made.Value();
    output.layout_ = layout_;
    if (auto reserved = output.items_.TryReserve(handles.Size()); !reserved) {
        return Made::Failure(reserved.Error());
    }

    for (usize index = 0; index < handles.Size(); ++index) {
        if (auto added = AddCondition(handles[index], index, output); !added) {
            return Made::Failure(added.Error());
        }
    }

    if (error_ != ErrorCode::None) {
        return Made::Failure(error_);
    }

    return Made::Success(Move(made.Value()));
}

Result<SharedPtr<const WorldConditionTemplate>>
BuildWorldConditionTemplate(ObjectRegistry& assets, const ObjectAccessContext& access,
                            const WorldConditionQuery& query, const WorldConditionSchema& schema,
                            const SharedPtr<const WorldConditionContextLayout>& layout,
                            StringView owner, Allocator& allocator) noexcept {
    if (layout.Get() == nullptr) {
        return Result<SharedPtr<const WorldConditionTemplate>>::Failure(ErrorCode::InvalidArgument);
    }

    WorldConditionBuilder builder(assets, access, schema, layout, owner, allocator);
    return builder.Build(query);
}

} // namespace rocks
