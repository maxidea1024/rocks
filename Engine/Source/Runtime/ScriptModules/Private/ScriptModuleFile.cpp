#include <ScriptModules/ScriptModuleFile.h>

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <ScriptModules/ScriptModuleSignature.h>
#include "ScriptModulesAllocator.h"

namespace rocks {

namespace {

constexpr usize MagicBytes = 4;
constexpr uint8 ModulePackageMagic[MagicBytes] = {'S', 'P', 'M', 'D'};
constexpr uint8 ModuleEnvelopeMagic[MagicBytes] = {'R', 'S', 'M', 'D'};

bool StartsWith(Span<const uint8> bytes, const uint8 (&magic)[MagicBytes]) noexcept {
    bool same = bytes.Size() >= MagicBytes;
    for (usize at = 0; same && at < MagicBytes; ++at) {
        same = bytes[at] == magic[at];
    }

    return same;
}

// 봉투를 검증하고 안의 꾸러미 byte를 돌려준다. out의 서명 칸을 채운다.
Result<Span<const uint8>> VerifySigned(StringView name, Span<const uint8> bytes,
                                       const ScriptModuleTrust* trust, OpenedScriptModule& out,
                                       StringBuilderBase& reason) noexcept {
    using Out = Result<Span<const uint8>>;
    if (trust == nullptr) {
        reason.Append("the module is signed, but this game registered no trusted module keys");
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    auto scope = MakeScriptModuleScope(trust->productId, trust->channel, name);
    if (!scope) {
        reason.Append("the trusted product id or channel of this game is not valid");
        return Out::Failure(scope.Error());
    }

    Allocator& allocator = detail::ScriptModulesAllocator();
    Array<TrustedContentKey> keys(allocator);
    for (const TrustedScriptModuleKey& key : trust->keys) {
        if (auto added = keys.TryPushBack(TrustedContentKey{key.id, key.key}); !added) {
            return Out::Failure(added.Error());
        }
    }

    ContentTrust content;
    content.keys = keys.View();
    content.scope = scope.Value();
    for (const ScriptModuleMinimum& minimum : trust->minimums) {
        if (minimum.name == name && minimum.contentVersion > content.minimumContentVersion) {
            content.minimumContentVersion = minimum.contentVersion;
        }
    }

    ContentEnvelopeInfo info;
    AssetDiagnostic diagnostic;
    auto verified = VerifyScriptModuleEnvelope(allocator, bytes, content, &info, &diagnostic);
    if (!verified) {
        reason.AppendFormat(
            "the signature of the module was not accepted ({})",
            ContentEnvelopeFieldName(static_cast<ContentEnvelopeField>(diagnostic.section)));
        return verified;
    }

    // 검증이 성공했으므로 그 키는 목록에 있다.
    for (const TrustedScriptModuleKey& key : trust->keys) {
        if (key.id == info.keyId) {
            out.permissions = key.permissions;
        }
    }

    out.contentVersion = info.contentVersion;
    out.isSigned = true;
    return verified;
}

} // namespace

Result<OpenedScriptModule> OpenScriptModuleFile(StringView name, Span<const uint8> bytes,
                                                build::ExternalScriptAccess access,
                                                const ScriptModuleTrust* trust,
                                                StringBuilderBase& reason) noexcept {
    using Out = Result<OpenedScriptModule>;
    if (access == build::ExternalScriptAccess::None) {
        reason.Append("this executable was built without external script modules");
        return Out::Failure(ErrorCode::PermissionDenied);
    }

    if (!IsScriptModuleName(name)) {
        reason.AppendFormat("'{}' is not a script module name", name);
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    OpenedScriptModule opened;
    Span<const uint8> packageBytes = bytes;
    if (StartsWith(bytes, ModuleEnvelopeMagic)) {
        auto verified = VerifySigned(name, bytes, trust, opened, reason);
        if (!verified) {
            return Out::Failure(verified.Error());
        }

        packageBytes = verified.Value();
    } else if (!StartsWith(bytes, ModulePackageMagic)) {
        reason.Append("the file is not a script module (.sparkmod or .rsmd)");
        return Out::Failure(ErrorCode::CorruptData);
    } else if (access != build::ExternalScriptAccess::Unsigned) {
        reason.Append("the module is not signed, and this executable accepts only signed modules");
        return Out::Failure(ErrorCode::PermissionDenied);
    }

    auto package = ScriptModulePackage::Read(packageBytes, reason);
    if (!package) {
        return Out::Failure(package.Error());
    }

    if (package.Value()->Name() != name) {
        reason.AppendFormat("the file contains the module '{}', not '{}'", package.Value()->Name(),
                            name);
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    opened.package = Move(package.Value());
    return Out::Success(Move(opened));
}

} // namespace rocks
