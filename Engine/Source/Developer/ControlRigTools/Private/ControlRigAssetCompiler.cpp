#include <Base/Compiler.h>
#include <ControlRigTools/ControlRigAssetCompiler.h>

#include <ControlRig/ControlRig.generated.h>
#include <ControlRig/ControlRig.h>
#include <ControlRig/ControlRigHierarchy.h>
#include <ControlRig/ControlRigModuleRigs.h>
#include <ControlRig/ControlRigModules.h>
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
                    nodegraph::GraphDiagnosticList& diagnostics,
                    ControlRigDiagnosticCode code = ControlRigDiagnosticCode::InvalidHierarchy,
                    nodegraph::GraphDiagnosticSeverity severity =
                        nodegraph::GraphDiagnosticSeverity::Error) noexcept {
    return diagnostics.Add(severity, static_cast<uint32>(code), rig.Id().value,
                           rig.document.mainGraph, Guid{}, element, message);
}

Name ProblemName(const ControlRig& rig, const ControlRigProblem& problem) noexcept {
    if (problem.element != ControlRigProblem::None) {
        return rig.elements[problem.element].name;
    }

    if (problem.connector != ControlRigProblem::None) {
        return rig.connectors[problem.connector].name;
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
    const bool isConnector = problem.connector != ControlRigProblem::None;
    const uint32 index = isElement     ? problem.element
                         : isConnector ? problem.connector
                                       : problem.control;
    StringBuilder<> message(allocator);
    if (auto built = message.TryAppendFormat("{} {} '{}': {}",
                                             isElement     ? "Element"
                                             : isConnector ? "Connector"
                                                           : "Control",
                                             index, text.Value().View(),
                                             DescribeControlRigProblem(problem.kind));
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

// 이름에 '/'가 있으면 알리고 거짓이다.
Result<bool> CheckName(const ControlRig& rig, Name name, NamePool& names,
                       nodegraph::GraphDiagnosticList& diagnostics) noexcept {
    auto text = names.Acquire(name);
    if (!text) {
        return Result<bool>::Failure(text.Error());
    }

    if (!text.Value().View().Contains("/")) {
        return Result<bool>::Success(true);
    }

    auto reported = Report(rig, name, "The name of an element or a connector cannot contain '/'",
                           diagnostics, ControlRigDiagnosticCode::InvalidName);
    return reported ? Result<bool>::Success(false) : Result<bool>::Failure(reported.Error());
}

Result<bool> CheckNames(const ControlRig& rig, NamePool& names,
                        nodegraph::GraphDiagnosticList& diagnostics) noexcept {
    bool isValid = true;
    for (const ControlRigElement& element : rig.elements) {
        // 메시의 본의 이름은 고칠 수 없다.
        if (element.isFromSkeleton) {
            continue;
        }

        auto checked = CheckName(rig, element.name, names, diagnostics);
        if (!checked) {
            return checked;
        }

        isValid = isValid && checked.Value();
    }

    for (const ControlRigConnector& connector : rig.connectors) {
        auto checked = CheckName(rig, connector.name, names, diagnostics);
        if (!checked) {
            return checked;
        }

        isValid = isValid && checked.Value();
    }

    return Result<bool>::Success(isValid);
}

Result<void> ReportModuleProblem(const ControlRig& rig, const ControlRigModuleProblem& problem,
                                 NamePool& names, Allocator& allocator,
                                 nodegraph::GraphDiagnosticList& diagnostics) noexcept {
    const Name module =
        problem.module != ControlRigModuleProblem::None ? rig.modules[problem.module].name : Name();
    auto moduleText = names.Acquire(module);
    if (!moduleText) {
        return Result<void>::Failure(moduleText.Error());
    }

    auto text = names.Acquire(problem.name);
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    StringBuilder<> message(allocator);
    auto built = message.TryAppendFormat("Module '{}': {}", moduleText.Value().View(),
                                         DescribeControlRigModuleProblem(problem.kind));
    if (built && !problem.name.IsNone()) {
        built = message.TryAppendFormat(" ('{}')", text.Value().View());
    }

    if (!built) {
        return built;
    }

    return Report(rig, module, message.View(), diagnostics, ControlRigDiagnosticCode::InvalidModule,
                  problem.IsError() ? nodegraph::GraphDiagnosticSeverity::Error
                                    : nodegraph::GraphDiagnosticSeverity::Warning);
}

// 여럿을 잇는 커넥터의 Count 규칙을 본다. 실행은 규칙을 모르므로 경고다.
Result<void> CheckTargetCounts(const ControlRig& rig, const ControlRigModuleView& module,
                               NamePool& names, Allocator& allocator,
                               nodegraph::GraphDiagnosticList& diagnostics) noexcept {
    for (const ControlRigModuleConnection& connection : module.connections) {
        const auto count = static_cast<uint32>(connection.targets.Size());
        for (const ControlRigConnector& connector : module.rig->connectors) {
            if (connector.name != connection.connector || count == 0) {
                continue;
            }

            for (const ControlRigConnectorRule& rule : connector.rules) {
                if (rule.kind != ControlRigConnectorRuleKind::Count ||
                    (count >= rule.minimum && (rule.maximum == 0 || count <= rule.maximum))) {
                    continue;
                }

                auto moduleText = names.Acquire(module.name);
                auto text = names.Acquire(connector.name);
                if (!moduleText || !text) {
                    return Result<void>::Failure(!moduleText ? moduleText.Error() : text.Error());
                }

                StringBuilder<> message(allocator);
                auto built = message.TryAppendFormat(
                    "Module '{}': connector '{}' is connected to {} elements, but its rules ask "
                    "for {} {}",
                    moduleText.Value().View(), text.Value().View(), count,
                    count < rule.minimum ? "at least" : "at most",
                    count < rule.minimum ? rule.minimum : rule.maximum);
                if (built) {
                    built = Report(rig, module.name, message.View(), diagnostics,
                                   ControlRigDiagnosticCode::InvalidModule,
                                   nodegraph::GraphDiagnosticSeverity::Warning);
                }

                if (!built) {
                    return built;
                }
            }
        }
    }

    return Result<void>::Success();
}

// 모듈의 목록을 읽어 본다. 오류가 있으면 거짓이다.
Result<bool> CheckModules(const ControlRig& rig, const ControlRigModuleRigs* modules,
                          const RigHierarchy& hierarchy, NamePool& names, Allocator& allocator,
                          nodegraph::GraphDiagnosticList& diagnostics) noexcept {
    using Checked = Result<bool>;
    if (rig.modules.Size() == 0) {
        return Checked::Success(true);
    }

    Array<ControlRigModuleRig::Variable> variables(allocator);
    for (const ControlRigVariable& variable : rig.variables) {
        const ControlRigModuleRig::Variable added{variable.name, variable.type, variable.isArray,
                                                  variable.isPublic, variable.enumType};
        if (auto pushed = variables.TryPushBack(added); !pushed) {
            return Checked::Failure(pushed.Error());
        }
    }

    ControlRigModuleRigs listed(allocator);
    if (modules == nullptr) {
        if (auto opened = listed.OpenWithoutRigs(rig); !opened) {
            return Checked::Failure(opened.Error());
        }

        modules = &listed;
    }

    Array<ControlRigModuleData> read(allocator);
    Array<ControlRigModuleProblem> problems(allocator);
    const auto checked =
        ReadControlRigModules({rig, *modules, hierarchy, variables.View(), names}, read, problems);
    if (!checked && checked.Error() != ErrorCode::InvalidArgument) {
        return Checked::Failure(checked.Error());
    }

    for (const ControlRigModuleProblem& problem : problems) {
        if (auto reported = ReportModuleProblem(rig, problem, names, allocator, diagnostics);
            !reported) {
            return Checked::Failure(reported.Error());
        }
    }

    for (const ControlRigModuleView& module : modules->Views()) {
        if (module.rig == nullptr) {
            continue;
        }

        if (auto counted = CheckTargetCounts(rig, module, names, allocator, diagnostics);
            !counted) {
            return Checked::Failure(counted.Error());
        }
    }

    return Checked::Success(checked.IsOk());
}

} // namespace control_rig_asset_compiler

Result<void> CompileControlRigAsset(const ControlRig& rig,
                                    const ControlRigDocumentNodeRegistry& nodes,
                                    Allocator& allocator,
                                    nodegraph::GraphDiagnosticList& diagnostics, Array<uint8>& out,
                                    ControlRigSourceMap* sourceMap, ControlRigDebugNodes debugNodes,
                                    const ControlRigFunctionSource* functions,
                                    const ControlRigModuleRigs* modules) noexcept {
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

    auto hasValidNames = CheckNames(rig, nodes.Names(), diagnostics);
    if (!hasValidNames) {
        return Result<void>::Failure(hasValidNames.Error());
    }

    auto hasValidModules =
        CheckModules(rig, modules, hierarchy, nodes.Names(), allocator, diagnostics);
    if (!hasValidModules) {
        return Result<void>::Failure(hasValidModules.Error());
    }

    nodegraph::GraphDocument migrated(allocator);
    auto document = nodegraph::MigratedGraphDocument(rig.document, nodes.Registry(), migrated);
    if (!document) {
        return Result<void>::Failure(document.Error());
    }

    // 계층이 틀리거나 조립 rig면 요소가 있는지는 보지 않는다. 있는 요소도 없다고 나온다.
    const bool isModular = rig.modules.Size() != 0;
    const ControlRigCompileInput input{*document.Value(),
                                       rig.variables.View(),
                                       isValid.Value() && !isModular ? &hierarchy : nullptr,
                                       nodes.Registry(),
                                       nodes.Catalog(),
                                       rig.Id().value,
                                       debugNodes,
                                       functions,
                                       rig.connectors.View(),
                                       isModular};
    auto compiled = CompileControlRigGraph(input, allocator, diagnostics, out, sourceMap);
    if (!compiled || (isValid.Value() && hasValidNames.Value() && hasValidModules.Value())) {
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
    ControlRigModuleRigs modules(allocator);
    if (auto opened = modules.Open(registry, access, target); !opened) {
        target.program.Clear();
        return opened;
    }

    return CompileControlRigAsset(target, nodes, allocator, diagnostics, target.program, sourceMap,
                                  ControlRigDebugNodes::Keep, functions, &modules);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
