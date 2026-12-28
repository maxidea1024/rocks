#pragma once

#include "ControlRigCollapsedGraph.h"
#include "ControlRigFunctionLookup.h"

#include <ControlRigTools/ControlRigFunctionConversion.h>

namespace rocks::rig_tools_test {

// 접은 그래프와 함수를 서로 바꿔 보는 편집기다. scene은 한 번 컴파일한 것이다.
struct Conversion {
    explicit Conversion(CompileScene& source) noexcept
        : scene(source), edit(source), commands(source.env.allocator) {
    }

    // 접은 노드 owner를 함수로 바꾼다.
    bool ToFunction(Guid graph, Guid owner, StringView name = {}) noexcept {
        commands.Clear();
        return Take(BuildCollapsedToFunctionCommands(edit.mutator.View(), &edit.layout,
                                                     scene.env.Catalog(), graph, owner, name,
                                                     edit.ids, commands)) &&
               IsMade() && edit.Execute(commands);
    }

    // 바꾸지 않고 problem과 그 자리를 알리는지다.
    bool Refuses(Guid graph, Guid owner, ControlRigConversionProblem problem, Guid at,
                 StringView pin = {}) noexcept {
        commands.Clear();
        return Take(BuildCollapsedToFunctionCommands(edit.mutator.View(), &edit.layout,
                                                     scene.env.Catalog(), graph, owner, "",
                                                     edit.ids, commands)) &&
               IsRefused(problem, at, pin);
    }

    // 부르는 노드 call을 접은 그래프로 편다.
    bool ToCollapsed(Guid graph, Guid call) noexcept {
        commands.Clear();
        return Take(BuildFunctionToCollapsedCommands(
                   edit.mutator.View(), &edit.layout, scene.env.Catalog(), RigAssetId,
                   scene.functions, graph, call, edit.ids, commands)) &&
               IsMade() && edit.Execute(commands);
    }

    // 펴지 않고 asset의 at에 problem이 있다고 알리는지다. asset이 비어 있으면 이 rig다.
    bool RefusesCall(Guid graph, Guid call, ControlRigConversionProblem problem, Guid at,
                     StringView pin = {}, Guid asset = Guid{}) noexcept {
        commands.Clear();
        return Take(BuildFunctionToCollapsedCommands(
                   edit.mutator.View(), &edit.layout, scene.env.Catalog(), RigAssetId,
                   scene.functions, graph, call, edit.ids, commands)) &&
               IsRefused(problem, at, pin) && result.at.asset == asset;
    }

    // 부르는 노드 call의 다른 rig의 함수를 이 rig로 복사한다.
    bool Localize(Guid graph, Guid call) noexcept {
        commands.Clear();
        return Take(BuildLocalizeFunctionCommands(edit.mutator.View(), scene.env.Catalog(),
                                                  RigAssetId, scene.functions, graph, call,
                                                  edit.ids, commands)) &&
               IsMade() && result.node == call && edit.Execute(commands);
    }

    // 복사하지 않고 asset의 at에 problem이 있다고 알리는지다.
    bool RefusesLocalize(Guid call, ControlRigConversionProblem problem, Guid at,
                         Guid asset = Guid{}) noexcept {
        commands.Clear();
        return Take(BuildLocalizeFunctionCommands(edit.mutator.View(), scene.env.Catalog(),
                                                  RigAssetId, scene.functions, MainGraphId, call,
                                                  edit.ids, commands)) &&
               IsRefused(problem, at, {}) && result.at.asset == asset;
    }

    bool Take(const Result<ControlRigConversionResult>& made) noexcept {
        if (!made) {
            return false;
        }

        result = made.Value();
        return true;
    }

    bool IsMade() const noexcept {
        const StringView message = ControlRigConversionMessage(result.problem);
        if (result.problem != ControlRigConversionProblem::None) {
            printf("  %.*s: node %llu\n", static_cast<int>(message.ByteCount()), message.Data(),
                   static_cast<unsigned long long>(result.at.node.low));
        }

        return result.problem == ControlRigConversionProblem::None && message.IsEmpty() &&
               result.graph != Guid{} && result.node != Guid{};
    }

    bool IsRefused(ControlRigConversionProblem problem, Guid at, StringView pin) noexcept {
        const bool isSame = result.problem == problem && result.at.node == at &&
                            result.at.pin == (pin.IsEmpty() ? Name() : scene.env.N(pin));
        if (!isSame) {
            printf("  problem %u at node %llu\n", static_cast<uint32>(result.problem),
                   static_cast<unsigned long long>(result.at.node.low));
        }

        return isSame && commands.Size() == 0 && result.graph == Guid{} && result.node == Guid{} &&
               !ControlRigConversionMessage(problem).IsEmpty();
    }

    // 바꾼 함수의 노드들이다.
    ControlRigFunctionNodes Function() const noexcept {
        return FindControlRigFunction(scene.document, result.graph, scene.env.Catalog());
    }

    CompileScene& scene;
    EditScene edit;
    nodegraph::GraphCommandList commands;
    ControlRigConversionResult result;
};

} // namespace rocks::rig_tools_test
