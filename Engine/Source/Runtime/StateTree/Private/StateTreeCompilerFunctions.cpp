#include "StateTreeCompilerInternal.h"
#include "StateTreeLog.h"

#include <Core/Guid.h>
#include <StateTree/StateTreePropertyFunction.generated.h>

// StateTree 컴파일의 property function이다(UE
// CreatePropertyFunctionsForStruct·CreatePropertyFunction — Docs/Design/StateTree 10.7절).
namespace rocks {

namespace {

constexpr StringView StateTreeUnnamedFunctionLabel = "(unnamed property function)";

// 대상 하나가 쓰는 함수 상한이다(SRD78 — 실행기가 건너뛴 함수를 64 bit에 적고, 여기의 재귀 깊이도
// 묶는다).
constexpr uint32 StateTreeMaxFunctionsPerTarget = 64;

} // namespace

Result<void> StateTreeCompiler::CreatePropertyFunctions() noexcept {
    if (tree_.object->propertyFunctions.IsEmpty()) {
        return Result<void>::Success();
    }

    auto opened = OpenPropertyFunctions();
    if (!opened) {
        return opened;
    }

    auto linked = LinkPropertyFunctions();
    if (!linked) {
        return linked;
    }

    // 함수를 만들면 노드가 늘어난다. 함수 자신은 여기의 주인이 아니다(재귀가 만든다).
    const usize ownerCount = template_->nodes_.Size();
    for (usize index = 0; index < ownerCount; ++index) {
        const NodeBuild& build = nodeBuilds_[index];
        FunctionRoot root;
        root.state = build.state;
        root.transition = build.transition;
        root.node = StateTreeIndex16{static_cast<uint16>(index)};
        uint16 begin = 0;
        uint16 end = 0;
        auto created = CreateFunctionsOf(template_->nodes_[index]->nodeId_, root, begin, end);
        if (!created) {
            return created;
        }

        nodeBuilds_[index].functionsBegin = begin;
        nodeBuilds_[index].functionsEnd = end;
    }

    for (usize index = 0; index < stateBuilds_.Size(); ++index) {
        StateBuild& build = stateBuilds_[index];
        FunctionRoot root;
        root.state = static_cast<uint16>(index);
        auto created = CreateFunctionsOf(build.source.object->parametersId, root,
                                         build.functionsBegin, build.functionsEnd);
        if (!created) {
            return created;
        }
    }

    ReportUncreatedFunctions();
    return EndStage();
}

Result<void> StateTreeCompiler::OpenPropertyFunctions() noexcept {
    for (const ObjectHandle handle : tree_.object->propertyFunctions.View()) {
        if (handle.IsNull()) {
            Log::Error(LogStateTree, "State Tree ({Asset}) has a missing property function",
                       AssetName());
            Fail(ErrorCode::InvalidArgument);
            continue;
        }

        auto opened = Open<StateTreePropertyFunction>(handle);
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }

        const Guid id = opened.Value().object->id;
        if (id == Guid{}) {
            const String name = ObjectLabel(handle, StateTreeUnnamedFunctionLabel);
            Log::Error(LogStateTree, "State Tree ({Asset}) {Kind} ({Name}) has an empty id",
                       AssetName(), "property function", name.View());
            Fail(ErrorCode::InvalidArgument);
            continue;
        }

        auto pushedId = functionIds_.TryPushBack(
            StateTreeTemplate::IdEntry{id, static_cast<uint16>(functionBuilds_.Size())});
        if (!pushedId) {
            return pushedId;
        }

        FunctionBuild build;
        build.handle = handle;
        build.source = Move(opened.Value());
        auto pushed = functionBuilds_.TryPushBack(Move(build));
        if (!pushed) {
            return pushed;
        }

        // 노드 번호를 줄 수 없는 수면 열기부터 멈춘다.
        if (functionBuilds_.Size() > StateTreeMaxNodes) {
            Log::Error(LogStateTree, "State Tree ({Asset}) has more than {Limit} nodes",
                       AssetName(), StateTreeMaxNodes);
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }
    }

    functionIds_.Sort([](const StateTreeTemplate::IdEntry& left,
                         const StateTreeTemplate::IdEntry& right) noexcept {
        return left.id == right.id ? left.index < right.index : GuidLess(left.id, right.id);
    });
    // 겹친 id는 여기서 알린다: 쓰이지 않는 쪽은 노드가 되지 않아 뒤의 id 검사가 보지 못한다.
    for (usize at = 1; at < functionIds_.Size(); ++at) {
        if (functionIds_[at].id == functionIds_[at - 1].id) {
            const String name = FunctionLabel(functionBuilds_[functionIds_[at].index]);
            Log::Error(LogStateTree, "State Tree ({Asset}) {Kind} ({Name}) id {Id} is used twice",
                       AssetName(), "property function", name.View(), functionIds_[at].id);
            Fail(ErrorCode::InvalidArgument);
        }
    }

    return EndStage();
}

Result<void> StateTreeCompiler::LinkPropertyFunctions() noexcept {
    const Span<const StateTreePropertyBinding> bindings = tree_.object->bindings.View();
    for (usize index = 0; index < bindings.Size(); ++index) {
        const FunctionBuild* const found = FindFunction(bindings[index].source.structId);
        if (found == nullptr) {
            continue;
        }

        const usize function = static_cast<usize>(found - functionBuilds_.Data());
        const Guid owner = bindings[index].target.structId;
        FunctionBuild& build = functionBuilds_[function];
        if (build.owner != Guid{} && build.owner != owner) {
            const String name = FunctionLabel(build);
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) property function ({Name}) is used by more than one "
                       "binding target",
                       AssetName(), name.View());
            Fail(ErrorCode::InvalidArgument);
            continue;
        }

        build.owner = owner;
        auto pushed = functionLinks_.TryPushBack(
            FunctionLink{owner, static_cast<uint32>(index), static_cast<uint32>(function)});
        if (!pushed) {
            return pushed;
        }
    }

    functionLinks_.Sort([](const FunctionLink& left, const FunctionLink& right) noexcept {
        return left.owner == right.owner ? left.order < right.order
                                         : GuidLess(left.owner, right.owner);
    });
    return EndStage();
}

Result<void> StateTreeCompiler::CreateFunctionsOf(const Guid& owner, FunctionRoot root,
                                                  uint16& begin, uint16& end) noexcept {
    begin = static_cast<uint16>(template_->nodes_.Size());
    auto created = CreateFunctionInputs(owner, root);
    end = static_cast<uint16>(template_->nodes_.Size());
    return created;
}

Result<void> StateTreeCompiler::CreateFunctionInputs(const Guid& owner,
                                                     FunctionRoot& root) noexcept {
    usize low = 0;
    usize high = functionLinks_.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (GuidLess(functionLinks_[middle].owner, owner)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    for (; low < functionLinks_.Size() && functionLinks_[low].owner == owner; ++low) {
        FunctionBuild& build = functionBuilds_[functionLinks_[low].function];
        // 안쪽에서 상한을 넘었으면 남은 형제도 만들지 않는다(한 번만 알린다).
        if (root.exceeded) {
            break;
        }

        // 같은 대상의 binding 둘이 한 함수의 결과를 나눠 읽으면 한 번만 만든다.
        if (build.created) {
            continue;
        }

        build.created = true;
        if (root.count == StateTreeMaxFunctionsPerTarget) {
            const String name = FunctionLabel(build);
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) property function ({Name}) exceeds the limit of "
                       "{Limit} functions for one binding target",
                       AssetName(), name.View(), StateTreeMaxFunctionsPerTarget);
            Fail(ErrorCode::CapacityExceeded);
            root.exceeded = true;
            break;
        }

        ++root.count;
        const StateTreePropertyFunction& function = *build.source.object;
        // 쓰이는 함수가 먼저 불려야 하므로 먼저 만든다.
        auto inputs = CreateFunctionInputs(function.id, root);
        if (!inputs) {
            return inputs;
        }

        if (root.exceeded) {
            break;
        }

        const StateTreeDataHandle slot{StateTreeDataSourceType::EvaluationScopeInstanceData,
                                       evaluationSlotCount_, StateTreeStateHandle::Invalid()};
        nodeRole_ = NodeRole::PropertyFunction;
        nodeState_ = root.state;
        auto created =
            CreateNode(build.handle, function, StateTreeNodeKind::PropertyFunction, slot);
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        if (created.Value() == nullptr) {
            continue;
        }

        NodeBuild& node = nodeBuilds_[created.Value()->nodeIndex_];
        node.transition = root.transition;
        node.owner = owner;
        node.rootNode = root.node;
        if (created.Value()->instanceDataHandle_.IsValid()) {
            ++evaluationSlotCount_;
        }
    }

    return Result<void>::Success();
}

void StateTreeCompiler::ReportUncreatedFunctions() noexcept {
    for (const FunctionBuild& build : functionBuilds_.View()) {
        if (build.created) {
            continue;
        }

        if (build.owner == Guid{}) {
            const String name = FunctionLabel(build);
            Log::Warning(LogStateTree,
                         "State Tree ({Asset}) property function ({Name}) is not used", AssetName(),
                         name.View());
            continue;
        }

        // 주인을 거슬러 올라가 자기에게 되돌아오면 순환이다. 쓰이지 않는 함수나 없는 대상에서
        // 끝나면 그쪽이 알린다.
        const Guid self = build.source.object->id;
        const FunctionBuild* at = &build;
        for (usize step = 0; step < functionBuilds_.Size() && at != nullptr; ++step) {
            if (at->owner == self) {
                const String name = FunctionLabel(build);
                Log::Error(LogStateTree,
                           "State Tree ({Asset}) property function ({Name}) uses its own result",
                           AssetName(), name.View());
                Fail(ErrorCode::InvalidArgument);
                break;
            }

            at = FindFunction(at->owner);
        }
    }
}

String StateTreeCompiler::FunctionLabel(const FunctionBuild& build) const noexcept {
    return ObjectLabel(build.handle, StateTreeUnnamedFunctionLabel);
}

const StateTreeCompiler::FunctionBuild*
StateTreeCompiler::FindFunction(const Guid& id) const noexcept {
    usize low = 0;
    usize high = functionIds_.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (GuidLess(functionIds_[middle].id, id)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < functionIds_.Size() && functionIds_[low].id == id
               ? &functionBuilds_[functionIds_[low].index]
               : nullptr;
}

} // namespace rocks
