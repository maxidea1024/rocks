#pragma once

#include "ExchangeControlRigTestSupport.h"
#include "ExchangeRigGraphText.h"
#include "ExchangeRigLibraries.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <ControlRig/ControlRigHierarchy.h>
#include <ControlRig/RigExecuteInput.h>
#include <ControlRig/RigExecuteResult.h>
#include <ControlRig/RigNodeRegistry.h>
#include <ControlRig/RigProgram.h>
#include <ControlRig/RigProgramFile.h>
#include <ControlRig/RigProgramRunner.h>
#include <ControlRigTools/ControlRigCompiler.h>
#include <ControlRigTools/ControlRigDocumentNodeRegistry.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <UnrealExchange/ExchangeRigNodeProblem.h>
#include <stdio.h>

// 교환 Control Rig의 그래프를 옮기는 시험이 함께 쓰는 환경이다(Docs/Design/UnrealExchange 28.14절).
namespace rocks::exchange_test {

// 그래프를 옮겨 에셋에 쓰고, 컴파일해 돌린다.
//
//   RigGraphScene scene;
//   scene.text.Event();
//   scene.text.LogValue("2");
//   REQUIRE(scene.Start());
//   CHECK(scene.Logs(2));
struct RigGraphScene : ControlRigImportScene {
    RigGraphScene() noexcept
        : text(allocator), libraries(allocator), rigNodes(allocator),
          documentNodes(allocator, names, rigNodes), diagnostics(allocator), bytes(allocator),
          runner(allocator), pose(allocator) {
        ready = ready && RegisterBuiltInRigNodes(rigNodes) && documentNodes.Update();
    }

    // 지금까지의 글을 변환해 에셋에 쓴다. 할당한 것은 이 객체가 갖는다. types는 그래프가 쓰는
    // 구조와 열거형이다.
    bool Import(StringView types = RigGraphTypes) noexcept {
        if (!text.nodes.View().IsEmpty()) {
            text.EndGraph();
        }

        StringBuilder<> graphs(allocator);
        StringBuilder<> variables(allocator);
        CHECK(graphs.TryAppendFormat("[{}]", text.graphs.View()));
        CHECK(variables.TryAppendFormat("[{}]", text.variables.View()));
        return Import(variables.View(), types, graphs.View());
    }

    // JSON 배열 셋으로 준 rig를 변환해 에셋에 쓴다. 준 글은 이 객체보다 오래 살아야 한다.
    bool Import(StringView variables, StringView types, StringView graphs) noexcept {
        attempt.Reset();
        auto made = UniquePtr<ControlRigAttempt>::TryMake(allocator, *this,
                                                          ControlRigText{.elements = elements,
                                                                         .variables = variables,
                                                                         .types = types,
                                                                         .rigType = rigType,
                                                                         .graphs = graphs,
                                                                         .objectPath = objectPath},
                                                          Span<const JsonEdit>(), &documentNodes,
                                                          &libraries);
        if (!made) {
            return false;
        }

        attempt = Move(made.Value());
        return ready && attempt->Built() && attempt->rig.Write(Registry(), Access(), rig).IsOk();
    }

    // 지금까지의 글을 에셋 path로 임포트해 다른 rig가 부를 수 있게 하고 글을 비운다.
    bool KeepAsLibrary(StringView path) noexcept {
        objectPath = path;
        const bool isKept = Import() && libraries.Add(path, Rig().document);
        objectPath = RigObjectPath;
        text.Reset();
        return isKept;
    }

    bool Compile() noexcept {
        diagnostics.items.Clear();
        const ControlRigCompileInput input{.document = Rig().document,
                                           .variables = Rig().variables.View(),
                                           .registry = documentNodes.Registry(),
                                           .catalog = documentNodes.Catalog(),
                                           .asset = Guid{},
                                           .functions = &libraries};
        const bool isCompiled = CompileControlRigGraph(input, allocator, diagnostics, bytes).IsOk();
        if (!isCompiled) {
            PrintDiagnostics();
        }

        return isCompiled;
    }

    // 옮기지 못한 것 없이 변환하고 돌 준비를 한다. 남은 진단은 없어야 한다.
    bool Start(StringView types = RigGraphTypes) noexcept {
        if (!Import(types) || !attempt->Clean()) {
            PrintWarnings();
            return false;
        }

        return Load() && diagnostics.items.IsEmpty();
    }

    // 쓴 에셋을 컴파일하고 돌 준비를 한다.
    bool Load() noexcept {
        if (!Compile() || !BuildRigHierarchy(Rig(), pose)) {
            return false;
        }

        PrintDiagnostics();
        auto loaded = LoadRigProgram(bytes.View(), rigNodes, names, allocator);
        if (!loaded) {
            return false;
        }

        program = Move(loaded.Value());
        return runner.Create(*program, pose).IsOk();
    }

    void Run(RigEvent event = RigEvent::Forward, StringView name = {}) noexcept {
        RigExecuteInput input;
        input.deltaSeconds = 0.25;
        const uint32 index = program->FindEvent(event, name.IsEmpty() ? Name() : Text(name));
        CHECK(index != RigProgram::NoIndex);
        if (index != RigProgram::NoIndex) {
            CHECK(runner.Execute(index, input).isComplete);
        }
    }

    // log에 적힌 것이 values와 같으면 참이다. 적힌 것은 지운다.
    template <typename... Numbers>
    bool TakeLog(Numbers... values) noexcept {
        const RigValueSlot written = runner.Variable(program->FindVariable(Text("log")));
        const Span<const double> found = written.Values<double>();
        const bool isSame = HasNumbers(found, values...);
        if (!isSame) {
            for (const double number : found) {
                printf("  logged %g\n", number);
            }
        }

        written.Clear();
        return isSame;
    }

    // Forward를 한 번 돌고 적힌 것을 견준다.
    template <typename... Numbers>
    bool Logs(Numbers... values) noexcept {
        Run();
        return TakeLog(values...);
    }

    // UE 노드 node를 까닭 problem으로 옮기지 못했다고 알렸는지다.
    bool Lost(StringView node, ExchangeRigNodeProblem problem) const noexcept {
        for (const ExchangeSettingWarning& warning : attempt->rig.Warnings()) {
            if (warning.code == AssetDiagnosticCode::UntranslatedRigNode && warning.key == node &&
                warning.detail == static_cast<uint64>(problem)) {
                return true;
            }
        }

        return false;
    }

    // 멈춘 rig면 닿는 노드 가운데 옮기지 못한 것의 수다. 아니면 0이다.
    uint64 DisabledCount() const noexcept {
        for (const ExchangeSettingWarning& warning : attempt->rig.Warnings()) {
            if (warning.code == AssetDiagnosticCode::RigDisabled) {
                return warning.detail;
            }
        }

        return 0;
    }

    // 주 그래프에 있는 종류가 key인 노드의 수다.
    usize Count(StringView key) noexcept {
        const Name type = Text(key);
        usize count = 0;
        for (const nodegraph::GraphNode& node : MainGraph().nodes) {
            count += node.type == type ? 1 : 0;
        }

        return count;
    }

    // 문서의 그래프는 id의 차례다.
    const nodegraph::Graph& MainGraph() noexcept {
        const nodegraph::GraphDocument& document = Rig().document;
        for (const nodegraph::Graph& graph : document.graphs) {
            if (graph.id == document.mainGraph) {
                return graph;
            }
        }

        return document.graphs[0];
    }

    // 제목이 title인 그래프다. 함수의 이름이나 접은 노드의 이름이다. 없으면 null이다.
    const nodegraph::Graph* GraphOf(StringView title) noexcept {
        for (const nodegraph::GraphLayout& layout : Rig().layout.graphs) {
            for (const nodegraph::Graph& graph : Rig().document.graphs) {
                if (layout.title.View() == title && graph.id == layout.graph) {
                    return &graph;
                }
            }
        }

        return nullptr;
    }

    void PrintDiagnostics() const noexcept {
        for (const nodegraph::GraphDiagnostic& each : diagnostics.items) {
            const StringView message = each.message.View();
            printf("  %u: %.*s\n", each.code, static_cast<int>(message.ByteCount()),
                   message.Data());
        }
    }

    void PrintWarnings() const noexcept {
        if (!attempt || !attempt->Built()) {
            printf("  the rig was not built\n");
            return;
        }

        for (const ExchangeSettingWarning& warning : attempt->rig.Warnings()) {
            printf("  %s: %.*s (%llu)\n", AssetDiagnosticName(warning.code),
                   static_cast<int>(warning.key.ByteCount()), warning.key.Data(),
                   static_cast<unsigned long long>(warning.detail));
        }
    }

    // 만들 rig의 요소다. Import 앞에서 바꾼다.
    StringView elements = R"([{"type": "Bone", "name": "root"}])";
    StringView rigType = "IndependentRig";
    StringView objectPath = RigObjectPath;
    RigGraphText text;
    RigLibraries libraries;
    RigNodeRegistry rigNodes;
    ControlRigDocumentNodeRegistry documentNodes;
    UniquePtr<ControlRigAttempt> attempt;
    nodegraph::GraphDiagnosticList diagnostics;
    Array<uint8> bytes;
    SharedPtr<const RigProgram> program;
    RigProgramRunner runner;
    RigHierarchy pose;
};

} // namespace rocks::exchange_test
