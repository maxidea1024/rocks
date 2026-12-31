#include "PlumeRendererMaterialCopy.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Object/StructRefArray.h>
#include <Plume/PlumeBindingNames.h>
#include <Plume/PlumeRendererMaterialParameters.h>
#include <Plume/PlumeRendererParameterPolicy.h>
#include <Plume/PlumeTypeId.h>
#include <Plume/PlumeTypeRegistry.h>
#include <Plume/PlumeUserNamespace.h>
#include <Plume/PlumeUserObjectBinding.h>

#include "EnginePlumeLog.h"

namespace rocks {

namespace {

// binding 타입의 값 종류다(UE NR:509–578의 타입 사슬). 사슬 밖 타입(Half 계열 포함 — UE 사슬에
// 없다)이면 거짓이다.
bool RendererMaterialKindOf(PlumeTypeId type, PlumeSpriteMaterialValueKind& kind) noexcept {
    if (type == PlumeTypes::Float) {
        kind = PlumeSpriteMaterialValueKind::Scalar;
    } else if (type == PlumeTypes::Vec2 || type == PlumeTypes::Vec3 || type == PlumeTypes::Vec4 ||
               type == PlumeTypes::Color) {
        kind = PlumeSpriteMaterialValueKind::Vector;
    } else if (type == PlumeTypes::Position) {
        kind = PlumeSpriteMaterialValueKind::Position;
    } else if (type == PlumeTypes::Texture || type == PlumeTypes::RenderTarget ||
               type == PlumeTypes::Object) {
        kind = PlumeSpriteMaterialValueKind::Texture;
    } else {
        return false;
    }

    return true;
}

// 빼는 binding 항목을 알린다(PUD437 — UE는 말없이 무시한다).
void WarnRendererMaterialBinding(PlumeRendererKind kind, NamePool& names, StringView label,
                                 Name parameter, StringView variable, const char* reason) noexcept {
    auto lease = names.Acquire(parameter);
    if (!lease) {
        Log::Warning(LogEnginePlume,
                     "Plume {Kind} renderer {Renderer} material binding {Variable} is ignored: "
                     "{Reason}",
                     PlumeRendererKindName(kind), label, variable, reason);
        return;
    }

    Log::Warning(LogEnginePlume,
                 "Plume {Kind} renderer {Renderer} material parameter {Parameter} binding "
                 "{Variable} is ignored: {Reason}",
                 PlumeRendererKindName(kind), label, lease.Value().View(), variable, reason);
}

// 항목과 그 매개변수 이름 문자열을 더한다. 오류: OutOfMemory, names.Acquire 오류.
Result<void> PushRendererMaterialEntry(const PlumeSpriteMaterialEntry& entry, NamePool& names,
                                       PlumeRendererMaterialSettings& out) noexcept {
    String text(out.entryNames.GetAllocator());
    if (!entry.parameter.IsNone()) {
        auto lease = names.Acquire(entry.parameter);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        if (auto assigned = text.TryAssign(lease.Value().View()); !assigned) {
            return assigned;
        }
    }

    if (auto pushed = out.entryNames.TryPushBack(Move(text)); !pushed) {
        return pushed;
    }

    return out.entries.TryPushBack(entry);
}

// attributeBindings 원소 하나를 항목으로 더한다(빼는 원소는 경고 뒤 성공).
// 오류: OutOfMemory.
Result<void> AddRendererMaterialBinding(PlumeRendererKind rendererKind,
                                        const PlumeMaterialAttributeBinding& binding,
                                        StringView emitterName, StringView label, NamePool& names,
                                        PlumeRendererMaterialSettings& out) noexcept {
    // 이름이 빈 binding은 설정하지 않은 원소다(UE도 타입이 없어 아무것도 하지 않는다).
    if (binding.variableName.IsEmpty()) {
        return Result<void>::Success();
    }

    const StringView variable = binding.variableName.View();
    if (!binding.childVariableName.IsEmpty()) {
        WarnRendererMaterialBinding(rendererKind, names, label, binding.materialParameterName,
                                    variable, "child variables of data ports are read with PU10");
        return Result<void>::Success();
    }

    auto type = PlumeTypeRegistry::Find(binding.variableType.View());
    PlumeSpriteMaterialValueKind kind = PlumeSpriteMaterialValueKind::Scalar;
    if (!type || !RendererMaterialKindOf(type.Value(), kind)) {
        WarnRendererMaterialBinding(rendererKind, names, label, binding.materialParameterName,
                                    variable, "the variable type has no material parameter kind");
        return Result<void>::Success();
    }

    PlumeRendererParameterBinding resolved(out.valueBindings.GetAllocator());
    if (auto made = PlumeResolveEmitterAlias(variable, emitterName, resolved.name); !made) {
        return made;
    }

    resolved.type = type.Value();
    PlumeSpriteMaterialEntry entry;
    entry.parameter = binding.materialParameterName;
    entry.kind = kind;
    entry.bound = true;
    if (kind == PlumeSpriteMaterialValueKind::Texture) {
        // 객체 값은 User 매개변수에만 있다(Asset 공간 — 10.17절 리더).
        if (!resolved.name.View().StartsWith(PlumeUserPrefix, StringComparison::IgnoreAsciiCase)) {
            WarnRendererMaterialBinding(rendererKind, names, label, binding.materialParameterName,
                                        variable, "object bindings must name a User parameter");
            return Result<void>::Success();
        }

        entry.read = static_cast<uint32>(out.objectBindings.Size());
        if (auto pushed = out.objectBindings.TryPushBack(Move(resolved)); !pushed) {
            return pushed;
        }
    } else {
        resolved.slot = static_cast<uint32>(out.entries.Size());
        entry.read = static_cast<uint32>(out.valueBindings.Size());
        if (auto pushed = out.valueBindings.TryPushBack(Move(resolved)); !pushed) {
            return pushed;
        }
    }

    return PushRendererMaterialEntry(entry, names, out);
}

} // namespace

Result<void> PlumeCopyRendererMaterial(PlumeRendererKind kind, ObjectHandle material,
                                       Name userBinding,
                                       const PlumeRendererMaterialParameters& parameters,
                                       StringView emitterName, StringView label, NamePool& names,
                                       PlumeRendererMaterialSettings& out) noexcept {
    out.material = material;
    out.userBinding.Clear();
    out.entries.Clear();
    out.entryNames.Clear();
    out.valueBindings.Clear();
    out.objectBindings.Clear();
    if (!userBinding.IsNone()) {
        auto lease = names.Acquire(userBinding);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        if (auto assigned = out.userBinding.TryAssign(lease.Value().View()); !assigned) {
            return assigned;
        }
    }

    for (const PlumeMaterialAttributeBinding& binding : parameters.attributeBindings) {
        if (auto added = AddRendererMaterialBinding(kind, binding, emitterName, label, names, out);
            !added) {
            return added;
        }
    }

    for (const PlumeMaterialScalarParameter& scalar : parameters.scalarParameters) {
        PlumeSpriteMaterialEntry entry;
        entry.parameter = scalar.materialParameterName;
        entry.kind = PlumeSpriteMaterialValueKind::Scalar;
        entry.value = Vec4(scalar.value, 0.0f, 0.0f, 0.0f);
        if (auto pushed = PushRendererMaterialEntry(entry, names, out); !pushed) {
            return pushed;
        }
    }

    for (const PlumeMaterialVectorParameter& vector : parameters.vectorParameters) {
        PlumeSpriteMaterialEntry entry;
        entry.parameter = vector.materialParameterName;
        entry.kind = PlumeSpriteMaterialValueKind::Vector;
        entry.value = Vec4(vector.value.r, vector.value.g, vector.value.b, vector.value.a);
        if (auto pushed = PushRendererMaterialEntry(entry, names, out); !pushed) {
            return pushed;
        }
    }

    for (usize index = 0; index < parameters.textureParameters.Size(); ++index) {
        const PlumeMaterialTextureParameter& texture = parameters.textureParameters[index];
        PlumeSpriteMaterialEntry entry;
        entry.parameter = texture.materialParameterName;
        entry.kind = PlumeSpriteMaterialValueKind::Texture;
        entry.texture = texture.texture.Handle();
        if (auto pushed = PushRendererMaterialEntry(entry, names, out); !pushed) {
            return pushed;
        }
    }

    // static bool은 셰이더가 달라 묶음 덮어쓰기로 바꾸지 못한다(PU6d 쿠킹 인스턴스 — PUD438).
    if (!parameters.staticBoolParameters.IsEmpty()) {
        Log::Warning(LogEnginePlume,
                     "Plume {Kind} renderer {Renderer} has {Count} static bool material "
                     "parameters; they need a cooked material instance and are not applied yet",
                     PlumeRendererKindName(kind), label, parameters.staticBoolParameters.Size());
    }

    return Result<void>::Success();
}

Result<void> PlumeBuildRendererMaterialReaders(const PlumeDataSetLayout& instanceLayout,
                                               Span<const PlumeSimUserParameter> users,
                                               StringView label,
                                               PlumeRendererMaterialSettings& settings) noexcept {
    // User 머티리얼 리더는 이름이 비어도 원소 하나다(읽으면 빈 handle — 렌더러 material을 쓴다).
    const PlumeUserObjectBinding userBinding{settings.userBinding.View(), PlumeTypes::Material};
    if (auto built =
            settings.user.Build(Span<const PlumeUserObjectBinding>(&userBinding, 1), users, label);
        !built) {
        return built;
    }

    if (auto built =
            settings.values.Build(settings.valueBindings.View(),
                                  PlumeRendererParameterPolicy::Attribute, instanceLayout, users);
        !built) {
        return built;
    }

    Array<PlumeUserObjectBinding> objects(settings.objectBindings.GetAllocator());
    if (auto reserved = objects.TryReserve(settings.objectBindings.Size()); !reserved) {
        return reserved;
    }

    for (const PlumeRendererParameterBinding& binding : settings.objectBindings) {
        (void)objects.TryPushBack(PlumeUserObjectBinding{binding.name.View(), binding.type});
    }

    return settings.objects.Build(objects.View(), users, label);
}

} // namespace rocks
