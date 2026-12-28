#include <ControlRigTools/ControlRigAssetCompiler.h>

#include <ControlRig/ControlRig.generated.h>
#include <ControlRig/ControlRig.h>
#include <ControlRig/ControlRigHierarchy.h>
#include <ControlRig/ControlRigProblem.h>
#include <ControlRig/RigHierarchy.h>
#include <ControlRigTools/ControlRigCompiler.h>
#include <ControlRigTools/ControlRigDiagnosticCode.h>
#include <ControlRigTools/ControlRigDocumentNodeRegistry.h>
#include <ControlRigTools/ControlRigSourceMap.h>
#include <Core/Text/StringBuilder.h>
#include <NodeGraph/GraphMigration.h>
#include <Object/ObjectRegistry.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {
namespace control_rig_asset_compiler {

Result<void> Report(const ControlRig& rig, Name element, StringView message,
                    nodegraph::GraphDiagnosticList& diagnostics) noexcept {
    return diagnostics.Add(nodegraph::GraphDiagnosticSeverity::Error,
                           static_cast<uint32>(ControlRigDiagnosticCode::InvalidHierarchy),
                           rig.Id().value, rig.document.mainGraph, Guid{}, element, message);
}

Name ProblemName(const ControlRig& rig, const ControlRigProblem& problem) noexcept {
    if (problem.element != ControlRigProblem::None) {
        return rig.elements[problem.element].name;
    }

    return problem.control != ControlRigProblem::None ? rig.controls[problem.control].name : Name();
}

Result<void> ReportProblem(const ControlRig& rig, const ControlRigProblem& problem, NamePool& names,
                           Allocator& allocator,
                           nodegraph::GraphDiagnosticList& diagnostics) noexcept {
    const Name name = ProblemName(rig, problem);
    auto text = names.Acquire(name);
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    // 이름이 비었거나 겹친 요소도 찾을 수 있게 번호를 함께 적는다.
    const bool isElement = problem.element != ControlRigProblem::None;
    StringBuilder<> message(allocator);
    if (auto built =
            message.TryAppendFormat("{} {} '{}': {}", isElement ? "Element" : "Control",
                                    isElement ? problem.element : problem.control,
                                    text.Value().View(), DescribeControlRigProblem(problem.kind));
        !built) {
        return built;
    }

    return Report(rig, name, message.View(), diagnostics);
}

// 계층을 만들어 본다. 틀리면 거짓이고 까닭을 진단에 적었다.
Result<bool> BuildHierarchy(const ControlRig& rig, NamePool& names, Allocator& allocator,
                            nodegraph::GraphDiagnosticList& diagnostics,
                            RigHierarchy& out) noexcept {
    using Built = Result<bool>;
    Array<ControlRigProblem> problems(allocator);
    auto built = BuildRigHierarchy(rig, out, &problems);
    if (built) {
        return Built::Success(true);
    }

    if (built.Error() == ErrorCode::CapacityExceeded) {
        auto reported = Report(rig, Name(), "The rig has too many elements", diagnostics);
        return reported ? Built::Success(false) : Built::Failure(reported.Error());
    }

    if (problems.IsEmpty()) {
        return Built::Failure(built.Error());
    }

    for (const ControlRigProblem& problem : problems) {
        if (auto reported = ReportProblem(rig, problem, names, allocator, diagnostics); !reported) {
            return Built::Failure(reported.Error());
        }
    }

    return Built::Success(false);
}

} // namespace control_rig_asset_compiler

Result<void> CompileControlRigAsset(const ControlRig& rig,
                                    const ControlRigDocumentNodeRegistry& nodes,
                                    Allocator& allocator,
                                    nodegraph::GraphDiagnosticList& diagnostics, Array<uint8>& out,
                                    ControlRigSourceMap* sourceMap, ControlRigDebugNodes debugNodes,
                                    const ControlRigFunctionSource* functions) noexcept {
    using namespace control_rig_asset_compiler;
    const auto clear = [&]() noexcept {
        out.Clear();
        if (sourceMap != nullptr) {
            sourceMap->Clear();
        }
    };

    clear();
    RigHierarchy hierarchy(allocator);
    auto isValid = BuildHierarchy(rig, nodes.Names(), allocator, diagnostics, hierarchy);
    if (!isValid) {
        return Result<void>::Failure(isValid.Error());
    }

    nodegraph::GraphDocument migrated(allocator);
    auto document = nodegraph::MigratedGraphDocument(rig.document, nodes.Registry(), migrated);
    if (!document) {
        return Result<void>::Failure(document.Error());
    }

    // 계층이 틀리면 요소가 있는지는 보지 않는다. 있는 요소도 없다고 나온다.
    const ControlRigCompileInput input{*document.Value(),
                                       rig.variables.View(),
                                       isValid.Value() ? &hierarchy : nullptr,
                                       nodes.Registry(),
                                       nodes.Catalog(),
                                       rig.Id().value,
                                       debugNodes,
                                       functions};
    auto compiled = CompileControlRigGraph(input, allocator, diagnostics, out, sourceMap);
    if (!compiled || isValid.Value()) {
        return compiled;
    }

    clear();
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> UpdateControlRigProgram(ObjectRegistry& registry, const ObjectAccessContext& access,
                                     ObjectHandle rig, const ControlRigDocumentNodeRegistry& nodes,
                                     Allocator& allocator,
                                     nodegraph::GraphDiagnosticList& diagnostics,
                                     ControlRigSourceMap* sourceMap,
                                     const ControlRigFunctionSource* functions) noexcept {
    auto borrowed = registry.ResolveForWrite<ControlRig>(access, rig);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    ControlRig& target = *value.Value();
    return CompileControlRigAsset(target, nodes, allocator, diagnostics, target.program, sourceMap,
                                  ControlRigDebugNodes::Keep, functions);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
