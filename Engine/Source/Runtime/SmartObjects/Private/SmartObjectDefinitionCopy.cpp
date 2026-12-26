#include "SmartObjectDefinitionCopy.h"
#include "SmartObjectParameterWriter.h"
#include "SmartObjectsLog.h"

#include <AssetRuntime/Package.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <Object/AssetId.h>
#include <Object/ConstructionContext.h>
#include <Object/FieldCodecHooks.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <SmartObjects/SmartObjectDefinition.generated.h>
#include <SmartObjects/SmartObjectDefinition.h>
#include <SmartObjects/SmartObjectParameterBinding.h>

// 매개변수 값을 넣은 정의의 임시 사본이다(Docs/Design/SmartObject 7.3절).
namespace rocks {

namespace {

// 정의 밖의 객체는 복제하지 않고 그대로 가리킨다. 예: 행동이 돌리는 StateTree 에셋.
class ExternalReferenceHooks final : public FieldCodecHooks {
public:
    Result<ExternalAdmission>
    AdmitExternalReference(const ExternalReferenceInfo& info) noexcept override {
        (void)info;
        return Result<ExternalAdmission>::Success(ExternalAdmission::Import);
    }
};

// 두 binding의 대상이 같은 자리인지다.
bool HasSameTarget(const SmartObjectParameterBinding& left,
                   const SmartObjectParameterBinding& right) noexcept {
    if (left.target.Handle() != right.target.Handle() || left.path.Size() != right.path.Size()) {
        return false;
    }

    for (usize index = 0; index < left.path.Size(); ++index) {
        if (left.path[index].field != right.path[index].field ||
            left.path[index].arrayIndex != right.path[index].arrayIndex) {
            return false;
        }
    }

    return true;
}

} // namespace

SmartObjectDefinitionCopy::~SmartObjectDefinitionCopy() {
    if (package_.Handle().IsNull()) {
        return;
    }

    // 패키지에 든 객체는 Discard로만 없앤다. root는 그 뒤에 놓는다.
    if (auto discarded = assets_.Discard(access_, package_.Handle()); !discarded) {
        Log::Error(LogSmartObjects, "A temporary smart object definition stays in memory: {Error}",
                   ErrorCodeName(discarded.Error()));
    }
}

Result<void> SmartObjectDefinitionCopy::Make(ObjectHandle source, const PropertyBag& parameters,
                                             Array<SmartObjectDefinitionIssue>& issues) noexcept {
    Array<ObjectHandle> nodes(allocator_);
    if (auto pushed = nodes.TryPushBack(source); !pushed) {
        return pushed;
    }

    if (auto collected = assets_.CollectInners(access_, source, InnerOrder::DepthFirst, nodes);
        !collected) {
        return collected;
    }

    ExternalReferenceHooks hooks;
    ObjectGraphSaveOptions options;
    options.unsaveable = UnsaveablePolicy::Keep;
    options.hooks = &hooks;
    options.externals = GraphExternalPolicy::Admit;
    options.weakExternals = GraphWeakExternalPolicy::Import;
    options.writeNodeTable = true;
    // 자리가 많은 정의는 기본 한도를 넘는다. 자리의 수는 만들기가 따로 검사한다.
    if (nodes.Size() > options.limits.maxObjects) {
        options.limits.maxObjects = static_cast<uint32>(nodes.Size());
    }

    auto saved = SaveObjectGraphSet(allocator_, assets_, access_, nodes.View(), options);
    if (!saved) {
        return Result<void>::Failure(saved.Error());
    }

    Array<TypeId> importTypes(allocator_);
    Array<ObjectHandle> imports(allocator_);
    for (const GraphExternal& external : saved.Value().Externals()) {
        if (auto pushed = importTypes.TryPushBack(external.type); !pushed) {
            return pushed;
        }

        if (auto pushed = imports.TryPushBack(external.target); !pushed) {
            return pushed;
        }
    }

    auto id = AssetId::TryNew();
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    ConstructionContext transaction(assets_, access_);
    auto package = NewPackage(transaction, id.Value());
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    auto outer = transaction.DescribeOuter(package.Value());
    if (!outer) {
        return Result<void>::Failure(outer.Error());
    }

    ObjectGraphInput input;
    input.bytes = saved.Value().Bytes();
    input.hasBase = true;
    input.base = outer.Value();
    input.importTypes = importTypes.View();
    ObjectGraphLoadOptions load;
    load.limits = options.limits;
    ObjectGraphStage stage(allocator_, assets_, assets_.Types(), access_, load);
    if (auto valid = stage.Validate(input); !valid) {
        return valid;
    }

    if (auto created = stage.CreateObjects(transaction, package.Value()); !created) {
        return created;
    }

    if (auto applied = stage.ApplyFields(transaction, imports.View()); !applied) {
        return applied;
    }

    if (auto bound = ApplyBindings(transaction, stage, parameters, issues); !bound) {
        return bound;
    }

    if (auto checked = stage.CheckRequired(transaction); !checked) {
        return checked;
    }

    auto committed = transaction.Commit();
    if (!committed) {
        return Result<void>::Failure(committed.Error());
    }

    package_ = Move(committed.Value());
    definition_ = stage.Nodes()[0];
    return Result<void>::Success();
}

Result<void> SmartObjectDefinitionCopy::ApplyBindings(
    ConstructionContext& transaction, const ObjectGraphStage& stage, const PropertyBag& parameters,
    Array<SmartObjectDefinitionIssue>& issues) noexcept {
    // 사본의 binding은 이미 사본의 객체를 가리킨다. 정의의 binding과 매개변수는 대상이 아니므로
    // 값을 쓰는 동안 그대로다.
    auto definition = transaction.Get<SmartObjectDefinition>(stage.Nodes()[0]);
    if (!definition) {
        return Result<void>::Failure(definition.Error());
    }

    HashMap<ObjectHandle, usize> nodes(allocator_);
    for (usize index = 0; index < stage.Nodes().Size(); ++index) {
        if (auto added = nodes.Insert(stage.Nodes()[index], index); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    using IssueKind = SmartObjectDefinitionIssue::Kind;
    const auto& bindings = definition.Value()->parameterBindings;
    SmartObjectParameterWriter writer(assets_, access_, transaction, parameters, allocator_);
    for (usize index = 0; index < bindings.Size(); ++index) {
        const SmartObjectParameterBinding& binding = bindings[index];
        const auto report = [&](IssueKind kind) noexcept {
            return issues.TryPushBack(SmartObjectDefinitionIssue{
                kind, SmartObjectDefinitionIssue::NoSlot, static_cast<uint32>(index)});
        };

        const usize* const node = nodes.Find(binding.target.Handle());
        if (node == nullptr) {
            if (auto reported = report(IssueKind::InvalidBindingTarget); !reported) {
                return reported;
            }

            continue;
        }

        bool repeated = false;
        for (usize before = 0; before < index && !repeated; ++before) {
            repeated = HasSameTarget(bindings[before], binding);
        }

        if (repeated) {
            if (auto reported = report(IssueKind::RepeatedBinding); !reported) {
                return reported;
            }

            continue;
        }

        auto summary = stage.NodeSummary(*node);
        if (!summary) {
            return Result<void>::Failure(summary.Error());
        }

        auto type = assets_.Types().Acquire(summary.Value().type);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        const auto written = writer.Write(binding, stage.Nodes()[*node], type.Value());
        if (!written) {
            return Result<void>::Failure(written.Error());
        }

        if (!written.Value().written) {
            if (auto reported = report(written.Value().issue); !reported) {
                return reported;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
