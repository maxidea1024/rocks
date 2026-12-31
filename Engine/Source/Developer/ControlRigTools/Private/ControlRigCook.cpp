#include <ControlRigTools/ControlRigCook.h>

#include "ControlRigCookFunctions.h"
#include "ControlRigToolsLog.h"

#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <ControlRig/ControlRig.generated.h>
#include <ControlRig/ControlRig.h>
#include <ControlRig/ControlRigModuleRigs.h>
#include <ControlRig/RigNodePinList.h>
#include <ControlRig/RigProgramFile.h>
#include <ControlRigTools/ControlRigAssetCompiler.h>
#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <TargetProfiles/TargetProfile.h>

namespace rocks {
namespace control_rig_cook {

Result<void> CookFail(const CookContext& context, AssetDiagnosticCode code, ErrorCode error,
                      uint64 detail = 0) noexcept {
    if (context.failure != nullptr) {
        *context.failure = AssetDiagnostic{};
        context.failure->code = code;
        context.failure->error = error;
        context.failure->asset = context.entry != nullptr ? context.entry->id : AssetId{};
        context.failure->detail = detail;
    }

    return Result<void>::Failure(error);
}

// 에셋의 프로그램과 program을 맞바꾼다.
Result<void> SwapProgram(ObjectRegistry& registry, const ObjectAccessContext& access,
                         ObjectHandle rig, Array<uint8>& program) noexcept {
    auto borrowed = registry.ResolveForWrite<ControlRig>(access, rig);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    Array<uint8> held = Move(value.Value()->program);
    value.Value()->program = Move(program);
    program = Move(held);
    return Result<void>::Success();
}

// 진단을 모두 로그로 남기고 첫 오류의 코드를 준다. 오류가 없으면 0이다.
uint64 LogDiagnostics(const nodegraph::GraphDiagnosticList& diagnostics, AssetId rig,
                      NamePool& names) noexcept {
    uint64 first = 0;
    for (const nodegraph::GraphDiagnostic& diagnostic : diagnostics.items) {
        const bool isError = diagnostic.severity == nodegraph::GraphDiagnosticSeverity::Error;
        first = first == 0 && isError ? diagnostic.code : first;
        auto pin = names.Acquire(diagnostic.pin);
        Log::Write(isError ? LogLevel::Error : LogLevel::Warning, LogControlRigTools,
                   RuntimeTemplate("Control rig {Asset}: {Message} (node {Node}, pin \"{Pin}\")"),
                   rig, diagnostic.message.View(), diagnostic.node,
                   pin ? pin.Value().View() : StringView());
    }

    return first;
}

void WriteEnums(NuggetKeyWriter& writer, Span<const RigNodePin> pins) noexcept {
    for (const RigNodePin& pin : pins) {
        if (pin.enumType == nullptr) {
            continue;
        }

        const EnumSchema& schema = pin.enumType();
        writer.WriteString(StringView(schema.name.Data(), schema.name.Size()));
        writer.WriteList(schema.values.Size());
        for (const EnumeratorSchema& value : schema.values) {
            writer.WriteString(StringView(value.name.Data(), value.name.Size()));
            writer.WriteI64(value.value);
            writer.WriteU32(value.flags);
        }
    }
}

} // namespace control_rig_cook

void ControlRigCookProcessor::WriteSettingsKey(NuggetKeyWriter& writer,
                                               const AssetIndexEntry&) const noexcept {
    // 모듈을 올린 순서에 따라 키가 달라지지 않게 이름순으로 적는다.
    Array<const RigNodeType*> types(*allocator_);
    for (const RegisteredRigNode& node : nodes_->Nodes()) {
        if (auto pushed = types.TryPushBack(&node.type); !pushed) {
            writer.Fail(pushed.Error());
            return;
        }
    }

    algo::Sort(types.View(), [](const RigNodeType* left, const RigNodeType* right) noexcept {
        return StringView::CompareBytes(left->key, right->key) < 0;
    });
    writer.WriteU32(RigProgramFormatVersion);
    writer.WriteList(types.Size());
    RigNodePinList pins(*allocator_);
    for (const RigNodeType* type : types) {
        const TypeSchema* properties = type->properties != nullptr ? &type->properties() : nullptr;
        writer.WriteString(type->key);
        writer.WriteU32(type->version);
        // 배포용 쿠킹이 빼는 노드인지다. 뺄지는 프로필이 정하고 그것은 이미 키에 있다.
        writer.WriteBool(type->isDebug);
        writer.WriteGuid(properties != nullptr ? properties->id : Guid{});
        writer.WriteU32(properties != nullptr ? properties->version : 0);
        // 열거형의 값이 바뀌면 분기와 핀의 값이 다른 수가 된다. 노드의 버전은 그대로일 수 있다.
        if (auto collected = CollectRigNodePins(*type, Span<const uint8>(), *allocator_, pins);
            !collected) {
            writer.Fail(collected.Error());
            return;
        }

        control_rig_cook::WriteEnums(writer, pins.View());
    }
}

Result<const ControlRigDocumentNodeRegistry*>
ControlRigCookProcessor::DocumentNodes(NamePool& names) const noexcept {
    using Found = Result<const ControlRigDocumentNodeRegistry*>;
    if (!documentNodes_ || &documentNodes_->Names() != &names) {
        documentNodes_.Reset();
        auto made = UniquePtr<ControlRigDocumentNodeRegistry>::TryMake(*allocator_, *allocator_,
                                                                       names, *nodes_);
        if (!made) {
            return Found::Failure(made.Error());
        }

        documentNodes_ = Move(made.Value());
    }

    auto updated = documentNodes_->Update();
    return updated ? Found::Success(documentNodes_.Get()) : Found::Failure(updated.Error());
}

Result<void> ControlRigCookProcessor::Cook(CookContext& context) const noexcept {
    using namespace control_rig_cook;
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    auto asset = registry.FindChild(access, context.package, "");
    if (!asset) {
        return CookFail(context, AssetDiagnosticCode::None, asset.Error());
    }

    auto type = registry.AcquireType(access, asset.Value());
    if (!type) {
        return CookFail(context, AssetDiagnosticCode::None, type.Error());
    }

    if (type.Value().Id() != TypeIdOf<ControlRig>()) {
        return CookFail(context, AssetDiagnosticCode::TypeMismatch, ErrorCode::TypeMismatch);
    }

    if (registry.Names() == nullptr) {
        return CookFail(context, AssetDiagnosticCode::None, ErrorCode::NotReady);
    }

    auto nodes = DocumentNodes(*registry.Names());
    if (!nodes) {
        return CookFail(context, AssetDiagnosticCode::None, nodes.Error());
    }

    // 패키지를 여는 동안 에셋을 빌리고 있지 않는다.
    ControlRigCookFunctions functions(*context.allocator);
    if (auto gathered = functions.Gather(context, asset.Value(), *nodes.Value()); !gathered) {
        return CookFail(context, AssetDiagnosticCode::None, gathered.Error());
    }

    Array<uint8> program(*context.allocator);
    {
        auto borrowed = registry.Resolve<ControlRig>(access, asset.Value());
        auto value =
            borrowed ? borrowed.Value().Get() : Result<ControlRig*>::Failure(borrowed.Error());
        if (!value) {
            return CookFail(context, AssetDiagnosticCode::None, value.Error());
        }

        const ControlRig& rig = *value.Value();
        // 직접 참조라 이 패키지를 열 때 함께 열렸다.
        ControlRigModuleRigs modules(*context.allocator);
        if (auto opened = modules.Open(registry, access, rig); !opened) {
            return CookFail(context, AssetDiagnosticCode::None, opened.Error());
        }

        nodegraph::GraphDiagnosticList diagnostics(*context.allocator);
        const bool keepsDebugNodes =
            context.profile == nullptr || context.profile->controlRigDebugNodes;
        auto compiled = CompileControlRigAsset(
            rig, *nodes.Value(), *context.allocator, diagnostics, program, nullptr,
            keepsDebugNodes ? ControlRigDebugNodes::Keep : ControlRigDebugNodes::Remove, &functions,
            &modules);
        const uint64 first = LogDiagnostics(diagnostics, rig.Id(), *registry.Names());
        if (!compiled) {
            return CookFail(context,
                            compiled.Error() == ErrorCode::InvalidArgument
                                ? AssetDiagnosticCode::ControlRigCompileFailed
                                : AssetDiagnosticCode::None,
                            compiled.Error(), first);
        }
    }

    // 쿠킹 값으로 바꿔 쓰고, 성공하든 실패하든 되돌린다.
    if (auto swapped = SwapProgram(registry, access, asset.Value(), program); !swapped) {
        return CookFail(context, AssetDiagnosticCode::None, swapped.Error());
    }

    // 이 에셋에는 bulk가 없어 정렬 값(0)은 쓰이지 않는다.
    auto cooked = WriteCookedPackage(context, 0);
    // 되돌리지 못하면 편집한 에셋에 쿠킹 값이 남는다. 쓰기 오류보다 먼저 알린다.
    if (auto restored = SwapProgram(registry, access, asset.Value(), program); !restored) {
        return CookFail(context, AssetDiagnosticCode::None, restored.Error());
    }

    return cooked;
}

Result<void> RegisterControlRigCookProcessor(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<ControlRig>(),
                          *static_cast<const ControlRigCookProcessor*>(state));
}

} // namespace rocks
