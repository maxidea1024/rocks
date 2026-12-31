#include "ControlRigFunctionLocalize.h"
#include "ControlRigCallTarget.h"
#include "ControlRigCallUpdate.h"
#include "ControlRigConversion.h"
#include "ControlRigFunctionNames.h"

#include <ControlRig/RigNodeRegistry.h>
#include <ControlRigTools/ControlRigCatalog.h>
#include <ControlRigTools/ControlRigFunctionInputProperties.generated.h>
#include <ControlRigTools/ControlRigFunctionSource.h>
#include <ControlRigTools/ControlRigNodeKeys.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>

namespace rocks {

using Problem = ControlRigConversionProblem;

ControlRigFunctionLocalize::Checked
ControlRigFunctionLocalize::Unreadable(ErrorCode error) noexcept {
    result_ =
        ControlRigConversionFailure(Problem::FunctionMissing, source_.graph.id, source_.call.id);
    return error == ErrorCode::OutOfMemory ? Checked::Failure(error) : Checked::Success(false);
}

bool ControlRigFunctionLocalize::IsAdded(Guid function) const noexcept {
    for (const Function& each : functions_) {
        if (each.nodes.graph->id == function) {
            return true;
        }
    }

    return false;
}

Result<void> ControlRigFunctionLocalize::Add(const ControlRigFunctionNodes& nodes) noexcept {
    Function function(allocator_);
    function.nodes = nodes;
    return functions_.TryPushBack(Move(function));
}

ControlRigFunctionLocalize::Checked
ControlRigFunctionLocalize::CollectCalls(const nodegraph::Graph& function) noexcept {
    Array<const nodegraph::Graph*> graphs(allocator_);
    if (auto collected = CollectControlRigGraphs(source_.functionView, function, graphs);
        !collected) {
        return Checked::Failure(collected.Error());
    }

    const Name callType = catalog_.FindName(ControlRigCallFunctionNodeKey);
    for (const nodegraph::Graph* const graph : graphs) {
        for (const nodegraph::GraphNode& node : graph->nodes) {
            if (node.type != callType) {
                continue;
            }

            auto target = ControlRigCallTarget::Read(node.properties.bytes.View(), allocator_);
            if (!target) {
                return Checked::Failure(target.Error());
            }

            const Guid called = target.Value().function;
            const Guid rig = target.Value().rig;
            // 가리키는 함수가 없는 노드는 그대로 옮긴다. 컴파일이 진단한다.
            if (called == Guid{} || (rig != Guid{} && rig != asset_) || IsAdded(called)) {
                continue;
            }

            const ControlRigFunctionNodes found =
                FindControlRigFunction(source_.functionView.Document(), called, catalog_);
            if (!found.isValid) {
                result_ = ControlRigConversionFailure(Problem::FunctionMissing, graph->id, node.id);
                result_.at.asset = asset_;
                return Checked::Success(false);
            }

            if (auto added = Add(found); !added) {
                return Checked::Failure(added.Error());
            }
        }
    }

    return Checked::Success(true);
}

ControlRigFunctionLocalize::Checked ControlRigFunctionLocalize::Collect() noexcept {
    if (auto added = Add(source_.function); !added) {
        return Checked::Failure(added.Error());
    }

    // 도는 동안 뒤에 더해진다.
    for (usize index = 0; index < functions_.Size(); ++index) {
        auto collected = CollectCalls(*functions_[index].nodes.graph);
        if (!collected || !collected.Value()) {
            return collected;
        }
    }

    return Checked::Success(true);
}

ControlRigFunctionLocalize::Checked ControlRigFunctionLocalize::ChooseNames() noexcept {
    ControlRigUniqueNames used(allocator_);
    if (auto added = used.AddFunctions(source_.view.Document(), catalog_, Guid{}); !added) {
        return Checked::Failure(added.Error());
    }

    const TypeSchema& schema = GeneratedType<ControlRigFunctionInputProperties>::Schema();
    for (Function& function : functions_) {
        auto properties = OpenRigNodeProperties(
            schema, function.nodes.input->properties.bytes.View(), allocator_);
        auto name = properties ? properties.Value().ReadText("name")
                               : Result<StringView>::Failure(properties.Error());
        if (!name) {
            return Unreadable(name.Error());
        }

        StringBuilder<> chosen(allocator_);
        if (auto made = used.Choose(name.Value(), ControlRigDefaultFunctionName, chosen); !made) {
            return Checked::Failure(made.Error());
        }

        if (auto copied = function.name.TryAssign(chosen.View()); !copied) {
            return Checked::Failure(copied.Error());
        }

        auto id = ids_.Next();
        if (!id) {
            return Checked::Failure(id.Error());
        }

        function.to = id.Value();
        if (auto added =
                rebase_.AddMoved(function.nodes.graph->id, function.to, function.name.View());
            !added) {
            return Checked::Failure(added.Error());
        }
    }

    return Checked::Success(true);
}

Result<Array<uint8>>
ControlRigFunctionLocalize::RenamedInput(const Function& function) const noexcept {
    using Renamed = Result<Array<uint8>>;
    const TypeSchema& schema = GeneratedType<ControlRigFunctionInputProperties>::Schema();
    auto properties =
        OpenRigNodeProperties(schema, function.nodes.input->properties.bytes.View(), allocator_);
    if (!properties) {
        return Renamed::Failure(properties.Error());
    }

    nodegraph::NodePropertyWriter writer(allocator_, schema);
    constexpr StringView Taken[] = {"name"};
    if (auto copied = writer.CopyFieldsExcept(properties.Value(), Taken); !copied) {
        return Renamed::Failure(copied.Error());
    }

    if (auto written = writer.WriteText("name", function.name.View()); !written) {
        return Renamed::Failure(written.Error());
    }

    return writer.Finish();
}

ControlRigFunctionLocalize::Checked ControlRigFunctionLocalize::Prepare() noexcept {
    for (const Function& function : functions_) {
        auto prepared = copy_.Prepare(*function.nodes.graph, function.to, {}, rebase_);
        if (!prepared) {
            return Checked::Failure(prepared.Error());
        }

        if (prepared.Value().problem != Problem::None) {
            result_ = prepared.Value();
            return Checked::Success(false);
        }

        auto input = RenamedInput(function);
        if (!input) {
            return Unreadable(input.Error());
        }

        if (auto set = copy_.SetProperties(function.nodes.input->id, Move(input.Value())); !set) {
            return Checked::Failure(set.Error());
        }
    }

    return Checked::Success(true);
}

Result<void> ControlRigFunctionLocalize::Redirect(const nodegraph::Graph& graph,
                                                  const nodegraph::GraphNode& node) noexcept {
    const Span<const uint8> bytes = node.properties.bytes.View();
    auto target = ControlRigCallTarget::Read(bytes, allocator_);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    const Function* function = nullptr;
    for (const Function& each : functions_) {
        if (target.Value().rig == asset_ && each.nodes.graph->id == target.Value().function) {
            function = &each;
        }
    }

    if (function == nullptr) {
        return Result<void>::Success();
    }

    // 고치던 노드가 아니면 읽을 수 없는 것은 그대로 둔다. 컴파일이 진단한다.
    const auto orSkip = [&](ErrorCode error) noexcept {
        return error == ErrorCode::OutOfMemory || &node == &source_.call
                   ? Result<void>::Failure(error)
                   : Result<void>::Success();
    };
    ControlRigFunctionRebase links(catalog_, self_, asset_, allocator_);
    if (auto read = links.ReadLinks(bytes); !read) {
        return orSkip(read.Error());
    }

    if (!rebase_.HasSameLinks(links)) {
        return Result<void>::Success();
    }

    auto refreshed = RefreshControlRigFunctionCall(bytes, function->nodes, allocator_);
    if (!refreshed) {
        return orSkip(refreshed.Error());
    }

    Array<uint8> properties(allocator_);
    if (auto written =
            rebase_.Retarget(refreshed.Value().View(), function->nodes.graph->id, properties);
        !written) {
        return orSkip(written.Error());
    }

    auto added =
        AddControlRigPinOwnerUpdate(catalog_, graph.id, node, "inputs", properties.View(), out_);
    return added ? Move(added) : orSkip(added.Error());
}

Result<void> ControlRigFunctionLocalize::Write() noexcept {
    for (const Function& function : functions_) {
        if (auto added = out_.AddGraph(function.to, nodegraph::GraphRole::DomainDefined,
                                       ControlRigFunctionGraphRole, function.name.View());
            !added) {
            return added;
        }
    }

    if (auto copied = copy_.Write(out_); !copied) {
        return copied;
    }

    const Name callType = catalog_.FindName(ControlRigCallFunctionNodeKey);
    for (const nodegraph::Graph& graph : source_.view.Document().graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.type != callType) {
                continue;
            }

            if (auto redirected = Redirect(graph, node); !redirected) {
                return redirected;
            }
        }
    }

    return Result<void>::Success();
}

Result<ControlRigConversionResult> ControlRigFunctionLocalize::Build() noexcept {
    using Built = Result<ControlRigConversionResult>;
    // 부르는 노드를 고칠 수 있는지 먼저 본다. Write에서는 물러날 수 없다.
    const Span<const uint8> bytes = source_.call.properties.bytes.View();
    auto refreshed = RefreshControlRigFunctionCall(bytes, source_.function, allocator_);
    auto read = refreshed ? rebase_.ReadLinks(bytes) : Result<void>::Failure(refreshed.Error());
    auto checked = read ? Collect() : Unreadable(read.Error());
    using Step = Checked (ControlRigFunctionLocalize::*)() noexcept;
    constexpr Step Steps[] = {&ControlRigFunctionLocalize::ChooseNames,
                              &ControlRigFunctionLocalize::Prepare};
    for (const Step step : Steps) {
        if (checked && checked.Value()) {
            checked = (this->*step)();
        }
    }

    if (!checked) {
        return Built::Failure(checked.Error());
    }

    if (!checked.Value()) {
        return Built::Success(result_);
    }

    if (auto written = Write(); !written) {
        return Built::Failure(written.Error());
    }

    result_.graph = functions_[0].to;
    result_.node = source_.call.id;
    return Built::Success(result_);
}

Result<ControlRigConversionResult> BuildLocalizeFunctionCommands(
    const nodegraph::GraphReadView& view, const ControlRigCatalog& catalog, Guid self,
    const ControlRigFunctionSource* functions, Guid graph, Guid call, nodegraph::GraphIdSource& ids,
    nodegraph::GraphCommandList& out) noexcept {
    using Built = Result<ControlRigConversionResult>;
    auto called = ControlRigCalledFunction::Find(view, catalog, self, functions, graph, call,
                                                 out.GetAllocator());
    if (!called) {
        return Built::Failure(called.Error());
    }

    const ControlRigCalledFunction& found = called.Value();
    if (found.rig == Guid{}) {
        return Built::Failure(ErrorCode::NotFound);
    }

    if (!found.nodes.isValid) {
        return Built::Success(ControlRigConversionFailure(Problem::FunctionMissing, graph, call));
    }

    const nodegraph::GraphReadView functionView(*found.document, view.Registry());
    ControlRigFunctionLocalize localize(catalog,
                                        {view, *found.graph, *found.call, functionView,
                                         functions->FindLayout(found.rig), found.nodes},
                                        self, found.rig, ids, out);
    return localize.Build();
}

} // namespace rocks
