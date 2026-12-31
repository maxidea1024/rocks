#include <Plume/PlumeResolveStaticBool.h>

#include "PlumeAllocator.h"

#include <Plume/PlumeBindingNames.h>
#include <Plume/PlumeCompiledStaticVariable.h>
#include <Plume/PlumeResolvedBinding.h>
#include <Plume/PlumeTypeId.h>

// static bool binding 풀이다(Docs/Design/Plume/10-Renderers/10.19-Pu6dMaterialContract.ko.md
// 10.19.4.3절).
namespace rocks {

namespace {

constexpr StringView StaticBoolSystemPrefix = "System.";

// name이 prefix(대소문자 무시)와 "."로 시작하는가. prefix가 "."로 끝나면 그 "."까지 견준다.
bool StartsWithNamespace(StringView name, StringView prefix, bool appendDot) noexcept {
    const usize length = prefix.ByteCount() + (appendDot ? 1 : 0);
    if (name.ByteCount() <= length) {
        return false;
    }

    if (CompareIgnoringAsciiCase(name.SliceBytes(0, prefix.ByteCount()), prefix) != 0) {
        return false;
    }

    return !appendDot || name.Data()[prefix.ByteCount()] == '.';
}

} // namespace

Result<PlumeStaticBoolResolution> PlumeResolveStaticBool(const PlumeCompiledSystemData& data,
                                                         const PlumeAttributeBinding& binding,
                                                         PlumeRendererSourceMode sourceMode,
                                                         StringView emitterName) noexcept {
    if (binding.rootName.IsEmpty()) {
        return Result<PlumeStaticBoolResolution>::Failure(ErrorCode::InvalidArgument);
    }

    PlumeResolvedBinding resolved(detail::PlumeAllocator());
    if (auto made = PlumeResolveBinding(binding, sourceMode, emitterName, resolved); !made) {
        return Result<PlumeStaticBoolResolution>::Failure(made.Error());
    }

    PlumeStaticBoolResolution out;
    const StringView name = resolved.parameterName.View();
    const bool system = StartsWithNamespace(name, StaticBoolSystemPrefix, false);
    const bool emitter = !emitterName.IsEmpty() && StartsWithNamespace(name, emitterName, true);
    if (resolved.particle || (!system && !emitter)) {
        out.status = PlumeStaticBoolStatus::UnsupportedNamespace;
        return Result<PlumeStaticBoolResolution>::Success(out);
    }

    const PlumeCompiledStaticVariable* found = PlumeFindCompiledStaticVariable(data, name);
    if (found == nullptr) {
        out.status = PlumeStaticBoolStatus::NotWritten;
    } else if (found->type != PlumeTypes::Bool) {
        out.status = PlumeStaticBoolStatus::NotBool;
    } else if (found->scriptsDiffer) {
        out.status = PlumeStaticBoolStatus::Conflict;
    } else {
        out.status = PlumeStaticBoolStatus::Resolved;
        out.value = found->value != 0;
    }

    return Result<PlumeStaticBoolResolution>::Success(out);
}

} // namespace rocks
