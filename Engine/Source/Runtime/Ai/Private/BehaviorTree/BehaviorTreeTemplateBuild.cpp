#include "../AiLog.h"

#include <Ai/BehaviorTree/BehaviorTree.generated.h>
#include <Ai/BehaviorTree/BehaviorTree.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplateSet.h>
#include <Ai/BehaviorTree/BtBuildContext.h>
#include <Ai/BehaviorTree/BtCompositeNode.generated.h>
#include <Ai/BehaviorTree/BtCompositeNode.h>
#include <Ai/BehaviorTree/BtDecorator.h>
#include <Ai/BehaviorTree/BtNode.generated.h>
#include <Ai/BehaviorTree/BtNode.h>
#include <Ai/BehaviorTree/BtService.h>
#include <Ai/BehaviorTree/BtTaskNode.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeAuxiliary.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeComposite.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeDecorator.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeService.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <Ai/Blackboard/BlackboardKeySelector.h>
#include <Ai/Eqs/EnvQueryTemplate.h>
#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Text/String.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>

// behavior tree template 만들기다(UE UBehaviorTreeManager::LoadTree·InitializeNodeHelper —
// Docs/Design/AiRuntime 3.7절).
namespace rocks {

namespace {

// decorator 연산이 한 식 나무로 맞는지다(3.7절): Test 번호는 가지 decorator 수 미만, And·Or·Not은
// 자식 수(number)가 1 이상이고 그만큼 뒤따르며, 끝에 빈 자리가 남지 않는다. Invalid 연산은 틀렸다.
bool BtDecoratorOpsWellFormed(Span<const BtDecoratorLogic> ops, usize decoratorCount) noexcept {
    // 열린 논리 연산마다 남은 자식 수다(깊이는 연산 수 이하 — MaxBtDecoratorOps는 따로 본다).
    uint32 remaining[MaxBtDecoratorOps];
    usize depth = 0;
    bool finished = false;
    for (const BtDecoratorLogic& op : ops) {
        if (finished) {
            return false;
        }

        switch (op.operation) {
        case BtDecoratorLogicOp::Test:
            if (op.number >= decoratorCount) {
                return false;
            }

            break;
        case BtDecoratorLogicOp::And:
        case BtDecoratorLogicOp::Or:
        case BtDecoratorLogicOp::Not:
            if (op.number == 0 || depth >= MaxBtDecoratorOps) {
                return false;
            }

            remaining[depth++] = op.number;
            continue;
        case BtDecoratorLogicOp::Invalid:
            return false;
        }

        // 끝난 식 하나를 부모 논리 연산의 자식으로 센다(다 차면 그 연산도 끝난 식이다).
        bool closed = true;
        while (closed) {
            if (depth == 0) {
                finished = true;
                break;
            }

            closed = --remaining[depth - 1] == 0;
            if (closed) {
                --depth;
            }
        }
    }

    return finished && depth == 0;
}

// 빠진(null) decorator를 건너뛴 뒤 Test 번호를 남은 decorator 번호로 옮긴다(3.7절). 빠진
// decorator를 시험하는 Test가 있으면 거짓이다. 범위 밖 번호는 그대로 두어
// BtDecoratorOpsWellFormed가 거른다.
template <class DecoratorList>
bool BtRemapDecoratorTests(Array<BtDecoratorLogic>& ops, const DecoratorList& decorators) noexcept {
    for (usize at = 0; at < ops.Size(); ++at) {
        BtDecoratorLogic& op = ops[at];
        if (op.operation != BtDecoratorLogicOp::Test || op.number >= decorators.Size()) {
            continue;
        }

        if (decorators[op.number].IsNull()) {
            return false;
        }

        uint16 kept = 0;
        for (usize index = 0; index < op.number; ++index) {
            if (!decorators[index].IsNull()) {
                ++kept;
            }
        }

        op.number = kept;
    }

    return true;
}

constexpr StringView BtUnnamedTreeLabel = "(unnamed behavior tree)";
constexpr StringView BtNullTreeLabel = "None";

StringView BtFlowAbortModeName(BtFlowAbortMode mode) noexcept {
    switch (mode) {
    case BtFlowAbortMode::None:
        return "None";
    case BtFlowAbortMode::LowerPriority:
        return "LowerPriority";
    case BtFlowAbortMode::Self:
        return "Self";
    case BtFlowAbortMode::Both:
        return "Both";
    }

    return "Unknown";
}

// 부모 composite가 못 하는 중단을 뺀다(UE UBTDecorator::UpdateFlowAbortMode).
BtFlowAbortMode BtFixedFlowAbortMode(BtFlowAbortMode mode,
                                     const BtRuntimeComposite& parent) noexcept {
    const bool lowerPriority = parent.CanAbortLowerPriority();
    const bool self = parent.CanAbortSelf();
    if (!lowerPriority) {
        if (mode == BtFlowAbortMode::Both) {
            mode = self ? BtFlowAbortMode::Self : BtFlowAbortMode::None;
        } else if (mode == BtFlowAbortMode::LowerPriority) {
            mode = BtFlowAbortMode::None;
        }
    }

    if (!self) {
        if (mode == BtFlowAbortMode::Both) {
            mode = lowerPriority ? BtFlowAbortMode::LowerPriority : BtFlowAbortMode::None;
        } else if (mode == BtFlowAbortMode::Self) {
            mode = BtFlowAbortMode::None;
        }
    }

    return mode;
}

// decorator 클래스가 허용하지 않는 중단을 뺀다(UE 편집기 세부 창 bAllowAbort* — Docs/Design/
// AiRuntime 8.3절, AID38). 남은 모드가 허용되지 않으면 허용된 첫 모드(None → Self →
// LowerPriority)다.
BtFlowAbortMode BtAllowedFlowAbortMode(BtFlowAbortMode mode,
                                       const BtDecorator& decorator) noexcept {
    const bool allowNone = decorator.AllowsAbortNone();
    const bool allowLower = decorator.AllowsAbortLowerPriority();
    const bool allowSelf = decorator.AllowsAbortChildNodes();
    const bool lower =
        allowLower && (mode == BtFlowAbortMode::LowerPriority || mode == BtFlowAbortMode::Both);
    const bool self = allowSelf && (mode == BtFlowAbortMode::Self || mode == BtFlowAbortMode::Both);
    if (lower && self) {
        return BtFlowAbortMode::Both;
    }

    if (lower) {
        return BtFlowAbortMode::LowerPriority;
    }

    if (self) {
        return BtFlowAbortMode::Self;
    }

    if (allowNone) {
        return BtFlowAbortMode::None;
    }

    if (allowSelf) {
        return BtFlowAbortMode::Self;
    }

    return allowLower ? BtFlowAbortMode::LowerPriority : BtFlowAbortMode::None;
}

bool BtIsMemoryAlignment(usize alignment) noexcept {
    return alignment != 0 && (alignment & (alignment - 1)) == 0;
}

uint64 BtAlignOffset(uint64 offset, uint64 alignment) noexcept {
    return (offset + alignment - 1) & ~(alignment - 1);
}

} // namespace

// 템플릿 묶음을 채운다(BehaviorTreeTemplate·BehaviorTreeTemplateSet·실행 노드의 friend).
class BehaviorTreeTemplateBuilder {
public:
    BehaviorTreeTemplateBuilder(ObjectRegistry& assets, const ObjectAccessContext& access,
                                Allocator& allocator) noexcept
        : assets_(assets), access_(access), allocator_(allocator), trees_(allocator),
          boardAssets_(allocator), boardLayouts_(allocator), queries_(allocator) {
    }

    Result<SharedPtr<const BehaviorTreeTemplateSet>> Build(ObjectHandle tree) noexcept;

private:
    // template text_ 안 노드 이름·클래스 이름 위치다.
    struct NodeText {
        uint32 nameBegin = 0;
        uint32 nameSize = 0;
        uint32 typeBegin = 0;
        uint32 typeSize = 0;
    };

    // composite·task 실행 노드가 가리킬 template 배열 범위다(만들기 끝에 Span으로 바꾼다).
    struct NodeRanges {
        BtExecutionIndex node = InvalidBtExecutionIndex;
        uint32 childBegin = 0;
        uint32 childCount = 0;
        uint32 decoratorBegin = 0;
        uint32 decoratorCount = 0;
        uint32 operationBegin = 0;
        uint32 operationCount = 0;
        uint32 serviceBegin = 0;
        uint32 serviceCount = 0;
    };

    // 실행 노드의 자리다(부모 composite·깊이·가지 번호·주입 표지).
    struct NodePlacement {
        BtExecutionIndex parent = InvalidBtExecutionIndex;
        uint32 depth = 0;
        uint8 childIndex = BtChildOwnedByComposite;
        bool injected = false;
    };

    // template 하나를 만드는 동안의 상태다.
    struct TreeBuild {
        TreeBuild(BehaviorTreeTemplate& made, ObjectRegistry& assets,
                  const ObjectAccessContext& access, Allocator& allocator,
                  const Array<ObjectHandle>& trees,
                  Array<BtBuildContext::BuiltQuery>& queries) noexcept
            : output(made), context(assets, access, allocator, trees, queries), texts(allocator),
              ranges(allocator) {
        }

        BehaviorTreeTemplate& output;
        BtBuildContext context;
        Array<NodeText> texts;
        Array<NodeRanges> ranges;
    };

    // composite 하나의 가지·decorator·연산·service다(끝나면 template 배열에 붙인다 — 자손이 먼저
    // 붙으므로 따로 모은다).
    struct CompositeLists {
        explicit CompositeLists(Allocator& allocator) noexcept
            : children(allocator), decorators(allocator), operations(allocator),
              services(allocator) {
        }

        Array<BtRuntimeChild> children;
        Array<BtExecutionIndex> decorators;
        Array<BtDecoratorLogic> operations;
        Array<BtExecutionIndex> services;
    };

    Result<BtTemplateIndex> AddTree(ObjectHandle tree) noexcept;
    Result<void> BuildTemplate(usize index) noexcept;
    Result<SharedPtr<const BlackboardLayout>> TreeBlackboard(ObjectHandle board) noexcept;
    Result<BtExecutionIndex> AddBranchNode(TreeBuild& build, ObjectHandle handle,
                                           const BtNode& node,
                                           const NodePlacement& placement) noexcept;
    Result<void> AddBranch(TreeBuild& build, BtExecutionIndex self, uint32 depth,
                           ObjectHandle childHandle, usize assetBranch,
                           CompositeLists& lists) noexcept;
    Result<void> InjectSubtreeDecorators(TreeBuild& build, ObjectHandle subtree,
                                         BtExecutionIndex self, uint32 depth, uint8 branch,
                                         usize firstDecorator, CompositeLists& lists,
                                         Array<BtDecoratorLogic>& linkOps,
                                         bool& opsMismatch) noexcept;
    Result<BtExecutionIndex> AddAuxiliary(TreeBuild& build, ObjectHandle handle,
                                          BtRuntimeNodeKind kind,
                                          const NodePlacement& placement) noexcept;
    Result<BtRuntimeNode*> CreateNode(TreeBuild& build, ObjectHandle handle, const BtNode& node,
                                      BtRuntimeNodeKind kind,
                                      const NodePlacement& placement) noexcept;
    Result<void> CopyBaseFields(TreeBuild& build, const BtNode& node, BtRuntimeNode& runtime,
                                const NodePlacement& placement) noexcept;
    Result<void> PlaceMemory(TreeBuild& build) noexcept;
    void Finish(TreeBuild& build) noexcept;
    Result<void> AppendNodeLabel(ObjectHandle handle, const BtNode& node, String& out) noexcept;
    void AppendTreeLabel(ObjectHandle tree, String& out) noexcept;

    static StringView TextView(const BehaviorTreeTemplate& output, uint32 begin,
                               uint32 size) noexcept {
        return StringView(output.text_.Data() + begin, size);
    }

    static StringView NodeNameView(const TreeBuild& build, BtExecutionIndex node) noexcept {
        const NodeText& text = build.texts[node];
        return TextView(build.output, text.nameBegin, text.nameSize);
    }

    ObjectRegistry& assets_;
    const ObjectAccessContext& access_;
    Allocator& allocator_;
    BehaviorTreeTemplateSet* set_ = nullptr;
    // 묶음 template 번호 순 트리 에셋이다(너비 우선 — 3.7절 1).
    Array<ObjectHandle> trees_;
    // 묶음 안에서 한 번만 만든 blackboard 사본이다(3.7절 2).
    Array<ObjectHandle> boardAssets_;
    Array<SharedPtr<const BlackboardLayout>> boardLayouts_;
    // 묶음 안에서 한 번만 만든 질의 template이다(Docs/Design/AiRuntime 13.4절).
    Array<BtBuildContext::BuiltQuery> queries_;
};

void BehaviorTreeTemplateBuilder::AppendTreeLabel(ObjectHandle tree, String& out) noexcept {
    if (tree.IsNull()) {
        (void)out.TryAppend(BtNullTreeLabel);
        return;
    }

    const usize before = out.ByteCount();
    auto named = assets_.GetName(access_, tree, out);
    if (!named || out.ByteCount() == before) {
        (void)out.TryAppend(BtUnnamedTreeLabel);
    }
}

Result<void> BehaviorTreeTemplateBuilder::AppendNodeLabel(ObjectHandle handle, const BtNode& node,
                                                          String& out) noexcept {
    if (!node.nodeName.IsEmpty()) {
        return out.TryAppend(node.nodeName.View());
    }

    auto type = assets_.AcquireType(access_, handle);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    const TypeSchema& schema = type.Value().Schema();
    const Span<const char> name = schema.toolName.Size() != 0 ? schema.toolName : schema.name;
    return out.TryAppend(StringView(name.Data(), name.Size()));
}

Result<BtTemplateIndex> BehaviorTreeTemplateBuilder::AddTree(ObjectHandle tree) noexcept {
    for (usize index = 0; index < trees_.Size(); ++index) {
        if (trees_[index] == tree) {
            return Result<BtTemplateIndex>::Success(static_cast<BtTemplateIndex>(index));
        }
    }

    if (trees_.Size() >= MaxBehaviorTreeTemplates) {
        String label(allocator_);
        AppendTreeLabel(trees_[0], label);
        Log::Error(LogBehaviorTree, "Behavior tree ({Asset}) reaches more than {Limit} subtrees",
                   label.View(), MaxBehaviorTreeTemplates);
        return Result<BtTemplateIndex>::Failure(ErrorCode::CapacityExceeded);
    }

    auto pushed = trees_.TryPushBack(tree);
    if (!pushed) {
        return Result<BtTemplateIndex>::Failure(pushed.Error());
    }

    return Result<BtTemplateIndex>::Success(static_cast<BtTemplateIndex>(trees_.Size() - 1));
}

Result<SharedPtr<const BlackboardLayout>>
BehaviorTreeTemplateBuilder::TreeBlackboard(ObjectHandle board) noexcept {
    using Built = Result<SharedPtr<const BlackboardLayout>>;
    if (board.IsNull()) {
        return Built::Success(SharedPtr<const BlackboardLayout>());
    }

    for (usize index = 0; index < boardAssets_.Size(); ++index) {
        if (boardAssets_[index] == board) {
            return Built::Success(boardLayouts_[index]);
        }
    }

    auto built = BuildBlackboardLayout(assets_, access_, board, allocator_);
    if (!built) {
        return built;
    }

    auto pushedAsset = boardAssets_.TryPushBack(board);
    if (!pushedAsset) {
        return Built::Failure(pushedAsset.Error());
    }

    auto pushedLayout = boardLayouts_.TryPushBack(built.Value());
    if (!pushedLayout) {
        (void)boardAssets_.TryPopBack();
        return Built::Failure(pushedLayout.Error());
    }

    return built;
}

Result<SharedPtr<const BehaviorTreeTemplateSet>>
BehaviorTreeTemplateBuilder::Build(ObjectHandle tree) noexcept {
    using Built = Result<SharedPtr<const BehaviorTreeTemplateSet>>;
    auto made = SharedPtr<BehaviorTreeTemplateSet>::TryMake(allocator_, allocator_);
    if (!made) {
        return Built::Failure(made.Error());
    }

    set_ = made.Value().Get();
    auto added = AddTree(tree);
    if (!added) {
        return Built::Failure(added.Error());
    }

    // 만드는 동안 하위 트리가 trees_ 끝에 붙는다(너비 우선).
    for (usize index = 0; index < trees_.Size(); ++index) {
        auto built = BuildTemplate(index);
        if (!built) {
            return Built::Failure(built.Error());
        }
    }

    return Built::Success(SharedPtr<const BehaviorTreeTemplateSet>(Move(made.Value())));
}

Result<void> BehaviorTreeTemplateBuilder::BuildTemplate(usize index) noexcept {
    auto made = UniquePtr<BehaviorTreeTemplate>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    BehaviorTreeTemplate& output = *made.Value();
    auto pushed = set_->templates_.TryPushBack(Move(made.Value()));
    if (!pushed) {
        return pushed;
    }

    const ObjectHandle treeHandle = trees_[index];
    output.asset_ = treeHandle;
    AppendTreeLabel(treeHandle, output.assetName_);
    if (treeHandle.IsNull()) {
        Log::Error(LogBehaviorTree, "Behavior tree ({Asset}) has no root node", output.AssetName());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ObjectHandle rootHandle;
    ObjectHandle boardHandle;
    {
        auto borrowed = assets_.Resolve<BehaviorTree>(access_, treeHandle);
        if (!borrowed) {
            Log::Error(LogBehaviorTree, "Behavior tree ({Asset}) can't be borrowed ({Code})",
                       output.AssetName(), ErrorCodeName(borrowed.Error()));
            return Result<void>::Failure(borrowed.Error());
        }

        auto data = borrowed.Value().Get();
        if (!data) {
            Log::Error(LogBehaviorTree, "Behavior tree ({Asset}) can't be borrowed ({Code})",
                       output.AssetName(), ErrorCodeName(data.Error()));
            return Result<void>::Failure(data.Error());
        }

        rootHandle = data.Value()->rootNode.Handle();
        boardHandle = data.Value()->blackboardAsset.Handle();
    }

    auto board = TreeBlackboard(boardHandle);
    if (!board) {
        return Result<void>::Failure(board.Error());
    }

    output.blackboard_ = Move(board.Value());
    if (rootHandle.IsNull()) {
        // 요청 트리는 실행할 수 없다(UE LoadTree false). 하위 트리는 실행할 수 없는 template으로
        // 남는다(실행 때 실패 — AI2d).
        if (index == 0) {
            Log::Error(LogBehaviorTree, "Behavior tree ({Asset}) has no root node",
                       output.AssetName());
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        Log::Warning(LogBehaviorTree, "Behavior tree ({Asset}) has no root node",
                     output.AssetName());
        return Result<void>::Success();
    }

    TreeBuild build(output, assets_, access_, allocator_, trees_, queries_);
    build.context.blackboard_ = output.blackboard_.Get();
    build.context.treeName_ = output.AssetName();
    {
        auto borrowed = assets_.Resolve<BtNode>(access_, rootHandle);
        if (!borrowed) {
            Log::Error(LogBehaviorTree,
                       "Behavior tree ({Asset}) root node can't be borrowed ({Code})",
                       output.AssetName(), ErrorCodeName(borrowed.Error()));
            return Result<void>::Failure(borrowed.Error());
        }

        auto root = borrowed.Value().Get();
        if (!root) {
            Log::Error(LogBehaviorTree,
                       "Behavior tree ({Asset}) root node can't be borrowed ({Code})",
                       output.AssetName(), ErrorCodeName(root.Error()));
            return Result<void>::Failure(root.Error());
        }

        // 뿌리 decorator 수(빈 참조 포함 — UE RootDecorators.Num())는 동적 하위 트리 실행이 본다
        // (6.3절). 이 template 안에는 들지 않는다(정적 하위 트리는 부모 가지에 주입한다).
        if (const BtCompositeNode* rootComposite = root.Value()->AsComposite()) {
            output.rootDecoratorCount_ = static_cast<uint32>(rootComposite->decorators.Size());
        }

        const NodePlacement placement;
        auto added = AddBranchNode(build, rootHandle, *root.Value(), placement);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }
    }

    auto placed = PlaceMemory(build);
    if (!placed) {
        return placed;
    }

    Finish(build);

    // 자식을 이은 뒤 composite가 자식 모양을 본다(5.6절 — AID21).
    for (usize index = 0; index < output.NodeCount(); ++index) {
        const BtRuntimeNode& node = *output.Node(index);
        if (node.Kind() != BtRuntimeNodeKind::Composite) {
            continue;
        }

        auto checked =
            static_cast<const BtRuntimeComposite&>(node).CheckChildren(output.AssetName());
        if (!checked) {
            return checked;
        }
    }

    return Result<void>::Success();
}

Result<BtExecutionIndex>
BehaviorTreeTemplateBuilder::AddBranchNode(TreeBuild& build, ObjectHandle handle,
                                           const BtNode& node,
                                           const NodePlacement& placement) noexcept {
    using Added = Result<BtExecutionIndex>;
    const BtCompositeNode* composite = node.AsComposite();
    const BtRuntimeNodeKind kind =
        composite != nullptr ? BtRuntimeNodeKind::Composite : BtRuntimeNodeKind::Task;
    auto created = CreateNode(build, handle, node, kind, placement);
    if (!created) {
        return Added::Failure(created.Error());
    }

    const BtExecutionIndex self = created.Value()->executionIndex_;
    if (composite == nullptr) {
        return Added::Success(self);
    }

    BehaviorTreeTemplate& output = build.output;
    CompositeLists lists(allocator_);
    // composite service(UE: 가지 번호 없음 — OwnedByComposite).
    for (usize index = 0; index < composite->services.Size(); ++index) {
        const ObjectHandle service = composite->services[index];
        if (service.IsNull()) {
            Log::Warning(LogBehaviorTree, "{Asset} has missing service node! (parent: {Parent})",
                         output.AssetName(), NodeNameView(build, self));
            continue;
        }

        NodePlacement servicePlacement;
        servicePlacement.parent = self;
        servicePlacement.depth = placement.depth;
        auto added = AddAuxiliary(build, service, BtRuntimeNodeKind::Service, servicePlacement);
        if (!added) {
            return Added::Failure(added.Error());
        }

        auto pushed = lists.services.TryPushBack(added.Value());
        if (!pushed) {
            return Added::Failure(pushed.Error());
        }
    }

    for (usize index = 0; index < composite->children.Size(); ++index) {
        auto branch =
            AddBranch(build, self, placement.depth, composite->children[index], index, lists);
        if (!branch) {
            return Added::Failure(branch.Error());
        }
    }

    auto* runtime = static_cast<BtRuntimeComposite*>(output.nodes_[self].Get());
    runtime->lastExecutionIndex_ = static_cast<BtExecutionIndex>(output.nodes_.Size() - 1);

    NodeRanges ranges;
    ranges.node = self;
    ranges.childBegin = static_cast<uint32>(output.children_.Size());
    ranges.childCount = static_cast<uint32>(lists.children.Size());
    ranges.decoratorBegin = static_cast<uint32>(output.auxiliaries_.Size());
    ranges.decoratorCount = static_cast<uint32>(lists.decorators.Size());
    ranges.serviceBegin = ranges.decoratorBegin + ranges.decoratorCount;
    ranges.serviceCount = static_cast<uint32>(lists.services.Size());
    ranges.operationBegin = static_cast<uint32>(output.operations_.Size());
    ranges.operationCount = static_cast<uint32>(lists.operations.Size());
    Result<void> appended = output.children_.TryAppend(lists.children.View());
    if (appended) {
        appended = output.auxiliaries_.TryAppend(lists.decorators.View());
    }

    if (appended) {
        appended = output.auxiliaries_.TryAppend(lists.services.View());
    }

    if (appended) {
        appended = output.operations_.TryAppend(lists.operations.View());
    }

    if (appended) {
        appended = build.ranges.TryPushBack(ranges);
    }

    if (!appended) {
        return Added::Failure(appended.Error());
    }

    return Added::Success(self);
}

Result<void> BehaviorTreeTemplateBuilder::AddBranch(TreeBuild& build, BtExecutionIndex self,
                                                    uint32 depth, ObjectHandle childHandle,
                                                    usize assetBranch,
                                                    CompositeLists& lists) noexcept {
    BehaviorTreeTemplate& output = build.output;
    if (childHandle.IsNull()) {
        Log::Warning(LogBehaviorTree,
                     "{Asset} has missing child node! (parent: {Parent}, branch: {Branch})",
                     output.AssetName(), NodeNameView(build, self), assetBranch);
        return Result<void>::Success();
    }

    auto borrowed = assets_.Resolve<BtNode>(access_, childHandle);
    if (!borrowed) {
        Log::Error(LogBehaviorTree, "Behavior tree ({Asset}) node can't be borrowed ({Code})",
                   output.AssetName(), ErrorCodeName(borrowed.Error()));
        return Result<void>::Failure(borrowed.Error());
    }

    auto childNode = borrowed.Value().Get();
    if (!childNode) {
        Log::Error(LogBehaviorTree, "Behavior tree ({Asset}) node can't be borrowed ({Code})",
                   output.AssetName(), ErrorCodeName(childNode.Error()));
        return Result<void>::Failure(childNode.Error());
    }

    const BtNode& child = *childNode.Value();
    const BtTaskNode* task = child.AsTask();
    const BtCompositeNode* childComposite = child.AsComposite();
    if (task == nullptr && childComposite == nullptr) {
        String label(allocator_);
        (void)AppendNodeLabel(childHandle, child, label);
        Log::Warning(LogBehaviorTree,
                     "{Asset} has child node ({Node}) that is not a composite or task! (parent: "
                     "{Parent}, branch: {Branch})",
                     output.AssetName(), label.View(), NodeNameView(build, self), assetBranch);
        return Result<void>::Success();
    }

    if (lists.children.Size() >= MaxBehaviorTreeChildren) {
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) composite ({Node}) has more than {Limit} children",
                   output.AssetName(), NodeNameView(build, self), MaxBehaviorTreeChildren);
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (depth + 1 > MaxBehaviorTreeDepth) {
        Log::Error(LogBehaviorTree, "Behavior tree ({Asset}) has more than {Limit} levels",
                   output.AssetName(), MaxBehaviorTreeDepth);
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    const uint8 branch = static_cast<uint8>(lists.children.Size());
    BtRuntimeChild link;
    const usize firstDecorator = lists.decorators.Size();
    const ObjectRefArray<BtDecorator>& decorators =
        task != nullptr ? task->decorators : childComposite->decorators;
    const Array<BtDecoratorLogic>& ops =
        task != nullptr ? task->decoratorOps : childComposite->decoratorOps;
    NodePlacement auxiliary;
    auxiliary.parent = self;
    auxiliary.depth = depth;
    auxiliary.childIndex = branch;
    for (usize index = 0; index < decorators.Size(); ++index) {
        const ObjectHandle decorator = decorators[index];
        if (decorator.IsNull()) {
            Log::Warning(LogBehaviorTree,
                         "{Asset} has missing decorator node! (parent: {Parent}, branch: {Branch})",
                         output.AssetName(), NodeNameView(build, self),
                         static_cast<uint32>(branch));
            continue;
        }

        auto added = AddAuxiliary(build, decorator, BtRuntimeNodeKind::Decorator, auxiliary);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        auto pushed = lists.decorators.TryPushBack(added.Value());
        if (!pushed) {
            return pushed;
        }
    }

    Array<BtDecoratorLogic> linkOps(allocator_);
    auto copied = linkOps.TryAppend(ops.View());
    if (!copied) {
        return copied;
    }

    // 빠진 decorator 뒤 번호를 당긴다. 빠진 것을 시험하면 가지를 만들지 않는다(주입 쪽은 주입이
    // 본다).
    bool opsMismatch = !BtRemapDecoratorTests(linkOps, decorators);

    const ObjectHandle subtree = task != nullptr ? task->StaticSubtree() : ObjectHandle{};
    if (!subtree.IsNull()) {
        // 하위 트리를 묶음에 먼저 넣는다(실행 노드가 번호를 찾는다 — 3.6절).
        auto collected = AddTree(subtree);
        if (!collected) {
            return Result<void>::Failure(collected.Error());
        }

        if (task->InjectsSubtreeDecorators()) {
            auto injected = InjectSubtreeDecorators(build, subtree, self, depth, branch,
                                                    firstDecorator, lists, linkOps, opsMismatch);
            if (!injected) {
                return injected;
            }
        }
    }

    // task service(UE: 부모는 composite, 깊이는 composite 깊이, 가지 번호는 이 가지).
    Array<BtExecutionIndex> taskServices(allocator_);
    if (task != nullptr) {
        for (usize index = 0; index < task->services.Size(); ++index) {
            const ObjectHandle service = task->services[index];
            if (service.IsNull()) {
                String label(allocator_);
                (void)AppendNodeLabel(childHandle, child, label);
                Log::Warning(LogBehaviorTree,
                             "{Asset} has missing service node! (parent: {Parent})",
                             output.AssetName(), label.View());
                continue;
            }

            auto added = AddAuxiliary(build, service, BtRuntimeNodeKind::Service, auxiliary);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            auto pushed = taskServices.TryPushBack(added.Value());
            if (!pushed) {
                return pushed;
            }
        }
    }

    NodePlacement childPlacement;
    childPlacement.parent = self;
    childPlacement.depth = depth + 1;
    auto childAdded = AddBranchNode(build, childHandle, child, childPlacement);
    if (!childAdded) {
        return Result<void>::Failure(childAdded.Error());
    }

    if (task != nullptr) {
        NodeRanges ranges;
        ranges.node = childAdded.Value();
        ranges.serviceBegin = static_cast<uint32>(output.auxiliaries_.Size());
        ranges.serviceCount = static_cast<uint32>(taskServices.Size());
        auto appended = output.auxiliaries_.TryAppend(taskServices.View());
        if (appended) {
            appended = build.ranges.TryPushBack(ranges);
        }

        if (!appended) {
            return appended;
        }
    }

    // 실행기의 decorator 연산 stack은 고정 크기다(4.5절 — 3.7절 3).
    if (linkOps.Size() > MaxBtDecoratorOps) {
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) composite ({Node}) branch {Branch} has more than "
                   "{Limit} decorator operations",
                   output.AssetName(), NodeNameView(build, self), static_cast<uint32>(branch),
                   MaxBtDecoratorOps);
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    // decorator 연산이 가지 decorator와 맞는지 본다(3.7절 — 연산이 있는 쪽(원래·주입)에 빠진
    // decorator가 있으면 Test 번호가 밀리므로 가지를 만들지 않는다. UE는 검사하지 않아 엉뚱한
    // decorator를 시험하거나 범위 밖을 읽는다).
    const usize branchDecorators = lists.decorators.Size() - firstDecorator;
    if (opsMismatch ||
        (!linkOps.IsEmpty() && !BtDecoratorOpsWellFormed(linkOps.View(), branchDecorators))) {
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) composite ({Node}) branch {Branch} has decorator "
                   "operations that do not match its decorators",
                   output.AssetName(), NodeNameView(build, self), static_cast<uint32>(branch));
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    link.node = childAdded.Value();
    link.firstDecorator = static_cast<uint16>(firstDecorator);
    link.decoratorCount = static_cast<uint16>(lists.decorators.Size() - firstDecorator);
    link.firstOperation = static_cast<uint16>(lists.operations.Size());
    link.operationCount = static_cast<uint16>(linkOps.Size());
    auto appended = lists.operations.TryAppend(linkOps.View());
    if (appended) {
        appended = lists.children.TryPushBack(link);
    }

    return appended;
}

Result<void> BehaviorTreeTemplateBuilder::InjectSubtreeDecorators(
    TreeBuild& build, ObjectHandle subtree, BtExecutionIndex self, uint32 depth, uint8 branch,
    usize firstDecorator, CompositeLists& lists, Array<BtDecoratorLogic>& linkOps,
    bool& opsMismatch) noexcept {
    BehaviorTreeTemplate& output = build.output;
    ObjectHandle rootHandle;
    {
        auto borrowed = assets_.Resolve<BehaviorTree>(access_, subtree);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto data = borrowed.Value().Get();
        if (!data) {
            return Result<void>::Failure(data.Error());
        }

        rootHandle = data.Value()->rootNode.Handle();
    }

    // 뿌리가 없으면 root decorator도 없다.
    if (rootHandle.IsNull()) {
        return Result<void>::Success();
    }

    auto borrowed = assets_.Resolve<BtCompositeNode>(access_, rootHandle);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto root = borrowed.Value().Get();
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    const ObjectRefArray<BtDecorator>& rootDecorators = root.Value()->decorators;
    if (rootDecorators.IsEmpty()) {
        return Result<void>::Success();
    }

    // 이 가지의 원래 decorator는 firstDecorator부터 지금 끝까지다.
    const usize linkOriginal = lists.decorators.Size();
    const usize numOriginal = linkOriginal - firstDecorator;
    NodePlacement injected;
    injected.parent = self;
    injected.depth = depth;
    injected.childIndex = branch;
    injected.injected = true;
    for (usize index = 0; index < rootDecorators.Size(); ++index) {
        const ObjectHandle decorator = rootDecorators[index];
        if (decorator.IsNull()) {
            String subtreeLabel(allocator_);
            AppendTreeLabel(subtree, subtreeLabel);
            Log::Warning(LogBehaviorTree,
                         "{Asset} can't inject decorator from {Subtree}! (parent: {Parent}, "
                         "branch: {Branch})",
                         output.AssetName(), subtreeLabel.View(), NodeNameView(build, self),
                         static_cast<uint32>(branch));
            continue;
        }

        auto added = AddAuxiliary(build, decorator, BtRuntimeNodeKind::Decorator, injected);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        auto pushed = lists.decorators.TryPushBack(added.Value());
        if (!pushed) {
            return pushed;
        }
    }

    const usize numInjected = lists.decorators.Size() - linkOriginal;
    Array<BtDecoratorLogic> injectedOps(allocator_);
    auto injectedCopied = injectedOps.TryAppend(root.Value()->decoratorOps.View());
    if (!injectedCopied) {
        return injectedCopied;
    }

    if (!BtRemapDecoratorTests(injectedOps, rootDecorators)) {
        opsMismatch = true;
    }

    // UE MergeDecoratorOpsHelper.
    if (linkOps.IsEmpty() && injectedOps.IsEmpty()) {
        return Result<void>::Success();
    }

    const usize numOriginalOps = linkOps.Size();
    if (numOriginal > 0) {
        BtDecoratorLogic mainAnd;
        mainAnd.operation = BtDecoratorLogicOp::And;
        mainAnd.number = static_cast<uint16>(numOriginalOps != 0 ? 2 : numOriginal + 1);
        auto inserted = linkOps.TryInsert(mainAnd, 0);
        if (!inserted) {
            return inserted;
        }

        if (numOriginalOps == 0) {
            for (usize index = 0; index < numOriginal; ++index) {
                BtDecoratorLogic test;
                test.operation = BtDecoratorLogicOp::Test;
                test.number = static_cast<uint16>(index);
                auto pushed = linkOps.TryPushBack(test);
                if (!pushed) {
                    return pushed;
                }
            }
        }
    }

    if (injectedOps.IsEmpty()) {
        BtDecoratorLogic injectedAnd;
        injectedAnd.operation = BtDecoratorLogicOp::And;
        injectedAnd.number = static_cast<uint16>(numInjected);
        auto pushed = linkOps.TryPushBack(injectedAnd);
        if (!pushed) {
            return pushed;
        }

        for (usize index = 0; index < numInjected; ++index) {
            BtDecoratorLogic test;
            test.operation = BtDecoratorLogicOp::Test;
            test.number = static_cast<uint16>(numOriginal + index);
            auto pushedTest = linkOps.TryPushBack(test);
            if (!pushedTest) {
                return pushedTest;
            }
        }

        return Result<void>::Success();
    }

    for (const BtDecoratorLogic& op : injectedOps) {
        BtDecoratorLogic copy = op;
        if (copy.operation == BtDecoratorLogicOp::Test) {
            copy.number = static_cast<uint16>(copy.number + numOriginal);
        }

        auto pushed = linkOps.TryPushBack(copy);
        if (!pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<BtExecutionIndex>
BehaviorTreeTemplateBuilder::AddAuxiliary(TreeBuild& build, ObjectHandle handle,
                                          BtRuntimeNodeKind kind,
                                          const NodePlacement& placement) noexcept {
    using Added = Result<BtExecutionIndex>;
    auto borrowed = assets_.Resolve<BtNode>(access_, handle);
    if (!borrowed) {
        Log::Error(LogBehaviorTree, "Behavior tree ({Asset}) node can't be borrowed ({Code})",
                   build.output.AssetName(), ErrorCodeName(borrowed.Error()));
        return Added::Failure(borrowed.Error());
    }

    auto node = borrowed.Value().Get();
    if (!node) {
        Log::Error(LogBehaviorTree, "Behavior tree ({Asset}) node can't be borrowed ({Code})",
                   build.output.AssetName(), ErrorCodeName(node.Error()));
        return Added::Failure(node.Error());
    }

    auto created = CreateNode(build, handle, *node.Value(), kind, placement);
    if (!created) {
        return Added::Failure(created.Error());
    }

    return Added::Success(created.Value()->executionIndex_);
}

Result<BtRuntimeNode*>
BehaviorTreeTemplateBuilder::CreateNode(TreeBuild& build, ObjectHandle handle, const BtNode& node,
                                        BtRuntimeNodeKind kind,
                                        const NodePlacement& placement) noexcept {
    using Created = Result<BtRuntimeNode*>;
    BehaviorTreeTemplate& output = build.output;
    if (output.nodes_.Size() >= MaxBehaviorTreeNodes) {
        Log::Error(LogBehaviorTree, "Behavior tree ({Asset}) has more than {Limit} nodes",
                   output.AssetName(), MaxBehaviorTreeNodes);
        return Created::Failure(ErrorCode::CapacityExceeded);
    }

    auto type = assets_.AcquireType(access_, handle);
    if (!type) {
        return Created::Failure(type.Error());
    }

    // 이름 글자: 클래스 이름 뒤 노드 이름(비면 클래스 이름을 같이 쓴다).
    NodeText text;
    const TypeSchema& schema = type.Value().Schema();
    const Span<const char> typeName = schema.toolName.Size() != 0 ? schema.toolName : schema.name;
    text.typeBegin = static_cast<uint32>(output.text_.ByteCount());
    auto appended = output.text_.TryAppend(StringView(typeName.Data(), typeName.Size()));
    if (!appended) {
        return Created::Failure(appended.Error());
    }

    text.typeSize = static_cast<uint32>(output.text_.ByteCount()) - text.typeBegin;
    text.nameBegin = text.typeBegin;
    text.nameSize = text.typeSize;
    if (!node.nodeName.IsEmpty()) {
        text.nameBegin = static_cast<uint32>(output.text_.ByteCount());
        appended = output.text_.TryAppend(node.nodeName.View());
        if (!appended) {
            return Created::Failure(appended.Error());
        }

        text.nameSize = static_cast<uint32>(output.text_.ByteCount()) - text.nameBegin;
    }

    const StringView nodeLabel = TextView(output, text.nameBegin, text.nameSize);
    build.context.nodeName_ = nodeLabel;
    auto created = node.CreateRuntimeNode(build.context);
    build.context.nodeName_ = StringView();
    if (!created || created.Value().Get() == nullptr) {
        const ErrorCode code = created ? ErrorCode::InvalidArgument : created.Error();
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) node ({Node}) can't be created: {Error}",
                   output.AssetName(), nodeLabel, ErrorCodeName(code));
        return Created::Failure(code);
    }

    if (created.Value()->Kind() != kind) {
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) node ({Node}) created a runtime node of another kind",
                   output.AssetName(), nodeLabel);
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    BtRuntimeNode* runtime = created.Value().Get();
    runtime->executionIndex_ = static_cast<BtExecutionIndex>(output.nodes_.Size());
    runtime->parent_ = placement.parent;
    runtime->treeDepth_ = static_cast<uint8>(placement.depth);
    runtime->nodeType_ = type.Value().Id();
    auto pushedText = build.texts.TryPushBack(text);
    if (!pushedText) {
        return Created::Failure(pushedText.Error());
    }

    auto pushedNode = output.nodes_.TryPushBack(Move(created.Value()));
    if (!pushedNode) {
        (void)build.texts.TryPopBack();
        return Created::Failure(pushedNode.Error());
    }

    auto copied = CopyBaseFields(build, node, *runtime, placement);
    if (!copied) {
        return Created::Failure(copied.Error());
    }

    return Created::Success(runtime);
}

Result<void> BehaviorTreeTemplateBuilder::CopyBaseFields(TreeBuild& build, const BtNode& node,
                                                         BtRuntimeNode& runtime,
                                                         const NodePlacement& placement) noexcept {
    switch (runtime.Kind()) {
    case BtRuntimeNodeKind::Composite: {
        auto& composite = static_cast<BtRuntimeComposite&>(runtime);
        composite.applyDecoratorScope_ = node.AsComposite()->applyDecoratorScope;
        break;
    }

    case BtRuntimeNodeKind::Task: {
        auto& task = static_cast<BtRuntimeTask&>(runtime);
        task.ignoreRestartSelf_ = node.AsTask()->ignoreRestartSelf;
        break;
    }

    case BtRuntimeNodeKind::Decorator: {
        const BtDecorator& asset = *node.AsDecorator();
        auto& decorator = static_cast<BtRuntimeDecorator&>(runtime);
        decorator.childIndex_ = placement.childIndex;
        decorator.inverseCondition_ = asset.inverseCondition;
        decorator.injected_ = placement.injected;
        // 부모 composite가 못 하는 중단을 뺀다(UE 편집기 UpdateFlowAbortMode — 3.7절 4).
        const auto& parent =
            static_cast<const BtRuntimeComposite&>(*build.output.nodes_[placement.parent]);
        // 먼저 decorator 클래스가 허용하지 않는 중단을 고친다(UE 편집기 bAllowAbort* — 8.3절,
        // AID38).
        const BtFlowAbortMode allowed = BtAllowedFlowAbortMode(asset.flowAbortMode, asset);
        if (allowed != asset.flowAbortMode) {
            Log::Warning(LogBehaviorTree,
                         "Behavior tree ({Asset}) decorator ({Node}) doesn't allow flow abort "
                         "mode ({Mode}); using ({Fixed})",
                         build.output.AssetName(), NodeNameView(build, runtime.executionIndex_),
                         BtFlowAbortModeName(asset.flowAbortMode), BtFlowAbortModeName(allowed));
        }

        const BtFlowAbortMode fixed = BtFixedFlowAbortMode(allowed, parent);
        if (fixed != allowed) {
            Log::Warning(
                LogBehaviorTree,
                "Behavior tree ({Asset}) decorator ({Node}) can't use abort mode {Mode} under "
                "{Parent}",
                build.output.AssetName(), NodeNameView(build, runtime.executionIndex_),
                BtFlowAbortModeName(allowed), NodeNameView(build, placement.parent));
        }

        decorator.flowAbortMode_ = fixed;
        break;
    }

    case BtRuntimeNodeKind::Service: {
        const BtService& asset = *node.AsService();
        auto& service = static_cast<BtRuntimeService&>(runtime);
        service.childIndex_ = placement.childIndex;
        service.interval_ = asset.interval;
        service.randomDeviation_ = asset.randomDeviation;
        service.callTickOnSearchStart_ = asset.callTickOnSearchStart;
        if (asset.callTickOnSearchStart && !asset.CanTickOnSearchStart()) {
            Log::Warning(LogBehaviorTree,
                         "Behavior tree ({Asset}) service ({Node}) can't tick on search start; "
                         "ignoring it",
                         build.output.AssetName(), NodeNameView(build, runtime.executionIndex_));
            service.callTickOnSearchStart_ = false;
        }

        service.restartTimerOnEachActivation_ = asset.restartTimerOnEachActivation;
        break;
    }
    }

    return Result<void>::Success();
}

Result<void> BehaviorTreeTemplateBuilder::PlaceMemory(TreeBuild& build) noexcept {
    BehaviorTreeTemplate& output = build.output;
    const usize count = output.nodes_.Size();
    Array<BtExecutionIndex> order(allocator_);
    auto reserved = order.TryReserve(count);
    if (!reserved) {
        return reserved;
    }

    for (usize index = 0; index < count; ++index) {
        const BtRuntimeNode& node = *output.nodes_[index];
        const usize instanceAlignment = node.InstanceMemoryAlignment();
        const usize specialAlignment = node.SpecialMemoryAlignment();
        if (!BtIsMemoryAlignment(instanceAlignment) || !BtIsMemoryAlignment(specialAlignment)) {
            Log::Error(
                LogBehaviorTree,
                "Behavior tree ({Asset}) node ({Node}) has invalid memory alignment "
                "{Alignment}",
                output.AssetName(), NodeNameView(build, static_cast<BtExecutionIndex>(index)),
                BtIsMemoryAlignment(instanceAlignment) ? specialAlignment : instanceAlignment);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        (void)order.TryPushBack(static_cast<BtExecutionIndex>(index));
    }

    // 노드 블록 = special(instance 정렬로 올림) + instance, 블록 정렬 = 둘의 큰 정렬이다.
    const auto blockAlignment = [&output](BtExecutionIndex index) noexcept -> uint64 {
        const BtRuntimeNode& node = *output.nodes_[index];
        const usize special = node.SpecialMemorySize();
        const usize alignment = node.InstanceMemoryAlignment();
        return special != 0 && node.SpecialMemoryAlignment() > alignment
                   ? node.SpecialMemoryAlignment()
                   : alignment;
    };
    const auto instanceStart = [&output](BtExecutionIndex index) noexcept -> uint64 {
        const BtRuntimeNode& node = *output.nodes_[index];
        return BtAlignOffset(node.SpecialMemorySize(), node.InstanceMemoryAlignment());
    };
    const auto blockSize = [&output, &instanceStart](BtExecutionIndex index) noexcept -> uint64 {
        return instanceStart(index) + output.nodes_[index]->InstanceMemorySize();
    };

    // (정렬 내림차순, 크기 내림차순, 실행 순번 오름차순) — 3.7절 7(AID15).
    algo::Sort(order.View(), [&](BtExecutionIndex left, BtExecutionIndex right) noexcept {
        const uint64 leftAlignment = blockAlignment(left);
        const uint64 rightAlignment = blockAlignment(right);
        if (leftAlignment != rightAlignment) {
            return leftAlignment > rightAlignment;
        }

        const uint64 leftSize = blockSize(left);
        const uint64 rightSize = blockSize(right);
        if (leftSize != rightSize) {
            return leftSize > rightSize;
        }

        return left < right;
    });

    uint64 offset = 0;
    uint64 maxAlignment = 1;
    for (const BtExecutionIndex index : order) {
        const uint64 alignment = blockAlignment(index);
        const uint64 start = BtAlignOffset(offset, alignment);
        BtRuntimeNode& node = *output.nodes_[index];
        node.specialMemoryOffset_ = static_cast<uint32>(start);
        node.memoryOffset_ = static_cast<uint32>(start + instanceStart(index));
        offset = start + blockSize(index);
        maxAlignment = alignment > maxAlignment ? alignment : maxAlignment;
        if (offset > NumericLimits<uint32>::Max()) {
            Log::Error(LogBehaviorTree,
                       "Behavior tree ({Asset}) needs more than {Limit} bytes of node memory",
                       output.AssetName(), NumericLimits<uint32>::Max());
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }
    }

    output.memorySize_ = static_cast<uint32>(offset);
    output.memoryAlignment_ = static_cast<usize>(maxAlignment);
    return Result<void>::Success();
}

void BehaviorTreeTemplateBuilder::Finish(TreeBuild& build) noexcept {
    BehaviorTreeTemplate& output = build.output;
    for (usize index = 0; index < output.nodes_.Size(); ++index) {
        const NodeText& text = build.texts[index];
        BtRuntimeNode& node = *output.nodes_[index];
        node.ownerTemplate_ = &output;
        node.nodeName_ = TextView(output, text.nameBegin, text.nameSize);
        node.nodeTypeName_ = TextView(output, text.typeBegin, text.typeSize);
    }

    for (const NodeRanges& ranges : build.ranges) {
        BtRuntimeNode& node = *output.nodes_[ranges.node];
        const Span<const BtExecutionIndex> services(
            output.auxiliaries_.Data() + ranges.serviceBegin, ranges.serviceCount);
        if (node.Kind() == BtRuntimeNodeKind::Task) {
            static_cast<BtRuntimeTask&>(node).services_ = services;
            continue;
        }

        auto& composite = static_cast<BtRuntimeComposite&>(node);
        composite.services_ = services;
        composite.children_ = Span<const BtRuntimeChild>(
            output.children_.Data() + ranges.childBegin, ranges.childCount);
        composite.decorators_ = Span<const BtExecutionIndex>(
            output.auxiliaries_.Data() + ranges.decoratorBegin, ranges.decoratorCount);
        composite.decoratorOps_ = Span<const BtDecoratorLogic>(
            output.operations_.Data() + ranges.operationBegin, ranges.operationCount);
    }
}

TypeRegistry& BtBuildContext::Types() const noexcept {
    return assets_.Types();
}

Result<void> BtBuildContext::ResolveKeySelector(const BlackboardKeySelector& selector,
                                                BlackboardKeySelector& resolved) const noexcept {
    auto copied = resolved.TryCopyFrom(selector);
    if (!copied) {
        return copied;
    }

    if (blackboard_ == nullptr) {
        // UE InitializeFromAsset: 트리 blackboard가 없으면 InvalidateResolvedKey(편집기 오류
        // BlackboardNotSet).
        resolved.InvalidateResolvedKey();
        Log::Warning(LogBehaviorTree,
                     "Behavior tree ({Tree}) node ({Node}) uses a blackboard key but the tree has "
                     "no blackboard",
                     treeName_, nodeName_);
        return Result<void>::Success();
    }

    (void)resolved.ResolveSelectedKey(*blackboard_, Types());
    return Result<void>::Success();
}

Result<SharedPtr<const EnvQueryTemplate>>
BtBuildContext::AcquireEnvQueryTemplate(ObjectHandle query) noexcept {
    using Acquired = Result<SharedPtr<const EnvQueryTemplate>>;
    if (query.IsNull()) {
        return Acquired::Failure(ErrorCode::InvalidArgument);
    }

    for (const BuiltQuery& built : queries_) {
        if (built.query == query) {
            return Acquired::Success(built.made);
        }
    }

    auto made = BuildEnvQueryTemplate(assets_, access_, query, allocator_);
    if (!made) {
        // 이름을 얻지 못하면 빈 이름으로 남긴다(원인은 오류 이름이다).
        String name(allocator_);
        (void)assets_.GetName(access_, query, name);
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Tree}) node ({Node}): EQS query {Query} can't be built: "
                   "{Error}",
                   treeName_, nodeName_, name.View(), ErrorCodeName(made.Error()));
        return Acquired::Failure(made.Error());
    }

    if (auto kept = queries_.TryPushBack(BuiltQuery{query, made.Value()}); !kept) {
        return Acquired::Failure(kept.Error());
    }

    return Acquired::Success(Move(made.Value()));
}

BtTemplateIndex BtBuildContext::TemplateIndex(ObjectHandle tree) const noexcept {
    if (tree.IsNull()) {
        return InvalidBtTemplateIndex;
    }

    for (usize index = 0; index < trees_.Size(); ++index) {
        if (trees_[index] == tree) {
            return static_cast<BtTemplateIndex>(index);
        }
    }

    return InvalidBtTemplateIndex;
}

BtTemplateIndex BehaviorTreeTemplateSet::Find(ObjectHandle tree) const noexcept {
    for (usize index = 0; index < templates_.Size(); ++index) {
        if (templates_[index]->Asset() == tree) {
            return static_cast<BtTemplateIndex>(index);
        }
    }

    return InvalidBtTemplateIndex;
}

Result<SharedPtr<const BehaviorTreeTemplateSet>>
BuildBehaviorTreeTemplates(ObjectRegistry& assets, const ObjectAccessContext& access,
                           ObjectHandle tree, Allocator& allocator) noexcept {
    BehaviorTreeTemplateBuilder builder(assets, access, allocator);
    return builder.Build(tree);
}

} // namespace rocks
