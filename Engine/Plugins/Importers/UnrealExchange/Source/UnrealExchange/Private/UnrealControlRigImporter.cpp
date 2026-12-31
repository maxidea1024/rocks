#include "ExchangeImporterCommon.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <ControlRig/ControlRig.generated.h>
#include <ControlRig/ControlRigHierarchy.h>
#include <ControlRig/ControlRigProblem.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <UnrealExchange/ExchangeControlRig.h>
#include <UnrealExchange/UnrealControlRigImporter.h>
#include <UnrealExchange/UnrealExchangeFormat.h>
#include <UnrealExchange/UnrealExchangeImportOptions.generated.h>

#include "ExchangeControlRigTags.h"
#include "ExchangeResultTag.h"
#include "ExchangeRigGraphHash.h"
#include "UnrealModuleRigs.h"
#include "UnrealRigFunctions.h"
#include "UnrealRigOpener.h"

// 교환 Control Rig A2f 임포터다(Docs/Design/UnrealExchange 28.4절, 10.6절 5–7번).

namespace rocks {

namespace unreal_control_rig_import {

inline constexpr LogCategory LogUnrealControlRigImport{"UnrealControlRigImport"};

constexpr Guid ImporterId{0xaff42914eb96479full, 0xbe7b313bf49fc0d3ull};
constexpr uint32 ImporterVersion = 1;
constexpr StringView AssetRoles[] = {UnrealExchangeAssetRole};
constexpr StringView BlobRolePrefixes[] = {UnrealExchangeBlobRolePrefix};

// 문제가 있는 요소나 커넥터의 이름이다. 둘 다 아니면 None이다.
Name FindProblemName(const ControlRig& rig, const ControlRigProblem& problem) noexcept {
    if (problem.element < rig.elements.Size()) {
        return rig.elements[problem.element].name;
    }

    if (problem.control < rig.controls.Size()) {
        return rig.controls[problem.control].name;
    }

    return problem.connector < rig.connectors.Size() ? rig.connectors[problem.connector].name
                                                     : Name{};
}

// 계층의 잘못을 알린다. 편집기에서 고칠 수 있으므로 실패로 보지 않는다.
Result<void> LogProblems(AssetImportContext& context, ObjectHandle output,
                         StringView path) noexcept {
    ObjectRegistry& registry = context.Registry();
    auto rig = registry.Resolve<ControlRig>(context.Access(), output);
    if (!rig) {
        return Result<void>::Failure(rig.Error());
    }

    const auto source = rig.Value().Get();
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    RigHierarchy hierarchy(registry.ObjectAllocator());
    Array<ControlRigProblem> problems(registry.ObjectAllocator());
    const auto built = BuildRigHierarchy(*source.Value(), hierarchy, &problems);
    if (!built && built.Error() == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(built.Error());
    }

    for (const ControlRigProblem& problem : problems) {
        auto name = registry.Names()->Acquire(FindProblemName(*source.Value(), problem));
        Log::Warning(LogUnrealControlRigImport, "Unreal Control Rig {Asset}: {Item}: {Problem}",
                     path, name ? name.Value().View() : StringView("the rig"),
                     DescribeControlRigProblem(problem.kind));
    }

    if (!built && problems.IsEmpty()) {
        Log::Warning(LogUnrealControlRigImport,
                     "Unreal Control Rig {Asset}: its hierarchy cannot be built ({Error})", path,
                     ErrorCodeName(built.Error()));
    }

    return Result<void>::Success();
}

// 임포트하는 동안 rig를 여는 길이다.
class ImportRigOpener final : public exchange_detail::UnrealRigOpener {
public:
    explicit ImportRigOpener(AssetImportContext& context) noexcept : context_(context) {
    }

    ObjectRegistry& Registry() noexcept override {
        return context_.Registry();
    }

    ObjectAccessContext Access() const noexcept override {
        return context_.Access();
    }

    Result<ObjectHandle> Open(AssetId id) noexcept override {
        return context_.OpenAsset(id);
    }

private:
    AssetImportContext& context_;
};

// 지금 output에 있는 그래프의 해시(ContentHash::HexBytes 글자)다.
Result<void> ReadGraphHash(AssetImportContext& context, ObjectHandle output,
                           char (&out)[ContentHash::HexBytes + 1]) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    ObjectRegistry& registry = context.Registry();
    auto rig = registry.Resolve<ControlRig>(context.Access(), output);
    if (!rig) {
        return Result<void>::Failure(rig.Error());
    }

    const auto source = rig.Value().Get();
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    const auto hash = exchange_detail::HashRigGraph(source.Value()->document,
                                                    source.Value()->layout, *registry.Names());
    if (!hash) {
        return Result<void>::Failure(hash.Error());
    }

    hash.Value().ToHex(out);
    return Result<void>::Success();
#else
    (void)context;
    (void)output;
    (void)out;
    return Result<void>::Failure(ErrorCode::Unsupported);
#endif
}

// 앞 임포트 뒤에 고친 그래프를 지우게 되면 알린다(28.5절).
Result<void> WarnGraphReplaced(AssetImportContext& context, ObjectHandle output,
                               StringView path) noexcept {
    // 지금 그래프를 읽기 전에 견줄 것이 있는지 본다.
    char hash[ContentHash::HexBytes + 1] = {};
    if (!context.IsExistingOutput(output) || context.PreviousTags().IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto read = ReadGraphHash(context, output, hash); !read) {
        return read;
    }

    if (exchange_detail::FindChangedTag(context.PreviousTags(), exchange_detail::RigGraphTag,
                                        StringView(hash, ContentHash::HexBytes)) == nullptr) {
        return Result<void>::Success();
    }

    Log::Warning(LogUnrealControlRigImport,
                 "Unreal Control Rig {Asset}: its graph was edited after the last import; the "
                 "import replaces it",
                 path);
    return context.Warn(AssetDiagnosticCode::RigGraphReplaced);
}

// 결과와 그래프의 해시, 노드의 수를 태그에 적고, 앞 임포트와 결과가 다르면 알린다.
Result<void> WriteTags(AssetImportContext& context, ObjectHandle output, StringView path,
                       const ExchangeControlRigNodes& nodes) noexcept {
    using namespace exchange_detail;
    const StringView result = nodes.isDisabled ? RigResultDisabled : RigResultConverted;
    if (const ImportTag* const before =
            FindChangedTag(context.PreviousTags(), RigResultTag, result);
        before != nullptr) {
        Log::Warning(LogUnrealControlRigImport,
                     "Unreal Control Rig {Asset} changed its import result from {Old} to {New}",
                     path, before->value.View(), result);
        if (auto warned =
                context.Warn(AssetDiagnosticCode::RigResultChanged,
                             ResultChangedDetail(RigResultValues, before->value.View(), result));
            !warned) {
            return warned;
        }
    }

    if (auto added = context.AddTag(RigResultTag, result); !added) {
        return added;
    }

    char hash[ContentHash::HexBytes + 1] = {};
    if (auto read = ReadGraphHash(context, output, hash); !read) {
        return read;
    }

    if (auto added = context.AddTag(RigGraphTag, StringView(hash, ContentHash::HexBytes)); !added) {
        return added;
    }

    if (nodes.count != 0) {
        StringBuilder<32> count(context.Registry().ObjectAllocator());
        auto done =
            count.TryAppendFormat("{}{}{}", nodes.convertedCount, RigNodesSeparator, nodes.count);
        done = done ? context.AddTag(RigNodesTag, count.View()) : Move(done);
        if (!done) {
            return done;
        }
    }

    for (const StringView type : nodes.missingTypes) {
        // 태그에 적을 수 없는 이름은 로그에만 남는다.
        if (!IsValidImportTag(UnrealExchangeTagPrefix, UntranslatedRigNodeTag, type)) {
            continue;
        }

        if (auto added = context.AddTag(UntranslatedRigNodeTag, type); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace unreal_control_rig_import

UnrealControlRigImporter::UnrealControlRigImporter() noexcept {
    using namespace unreal_control_rig_import;
    info_.id = ImporterId;
    info_.name = UnrealControlRigImporterName;
    info_.version = ImporterVersion;
    info_.outputType = TypeIdOf<ControlRig>();
    info_.roles = Span<const StringView>(AssetRoles);
    info_.rolePrefixes = Span<const StringView>(BlobRolePrefixes);
    info_.tagPrefix = UnrealExchangeTagPrefix;
    info_.optionsType = TypeIdOf<UnrealExchangeImportOptions>();
}

Result<void> UnrealControlRigImporter::Import(AssetImportContext& context) noexcept {
    ObjectRegistry& registry = context.Registry();
    Allocator& allocator = registry.ObjectAllocator();

    // 1–3. 문서·클래스·옵션 objectPath.
    ExchangeAsset asset(allocator);
    const UnrealExchangeImportOptions* options = nullptr;
    if (auto read =
            exchange_detail::ReadImportDocument(context, ExchangeClass::ControlRig, asset, options);
        !read) {
        return read;
    }

    // 4·5. Control Rig 문서는 blob이 없다. 쓰지 않는 blob 원본을 거부하려고 모은다.
    Array<Span<const uint8>> blobs(allocator);
    if (auto collected = exchange_detail::CollectImportBlobs(context, asset, blobs); !collected) {
        return collected;
    }

    // 부르는 함수가 든 rig는 먼저 임포트되었다.
    unreal_control_rig_import::ImportRigOpener opener(context);
    exchange_detail::UnrealRigFunctions functions(allocator);
    if (auto read = functions.Gather(opener, asset, options->references); !read) {
        return read;
    }

    exchange_detail::UnrealModuleRigs rigs(allocator);
    if (auto read = rigs.Gather(context, asset, options->references); !read) {
        return read;
    }

    // 값을 모두 읽은 뒤에 출력에 쓴다.
    ExchangeControlRigInput input;
    input.asset = &asset;
    input.references = &options->references;
    input.registry = &registry;
    input.access = context.Access();
    input.functions = &functions;
    input.moduleRigs = rigs.Infos();
    input.documentNodes = functions.Nodes();
    ExchangeControlRig rig(allocator);
    ExchangeMeshFailure failure;
    if (auto built = rig.Build(input, failure); !built) {
        return exchange_detail::FailTranslation(context, failure.code, built.Error(),
                                                failure.detail);
    }

    if (auto warned = exchange_detail::ForwardSettingWarnings(context, rig.Warnings()); !warned) {
        return warned;
    }

    auto output = context.Output({}, info_.outputType);
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    Array<ObjectHandle> moduleRigs(allocator);
    if (auto collected = rigs.Collect(rig.Modules(), moduleRigs); !collected) {
        return collected;
    }

    if (auto warned =
            unreal_control_rig_import::WarnGraphReplaced(context, output.Value(), asset.objectPath);
        !warned) {
        return warned;
    }

    if (auto written = rig.Write(registry, context.Access(), output.Value(), moduleRigs.View());
        !written) {
        return written;
    }

    if (auto logged =
            unreal_control_rig_import::LogProblems(context, output.Value(), asset.objectPath);
        !logged) {
        return logged;
    }

    if (auto tagged = unreal_control_rig_import::WriteTags(context, output.Value(),
                                                           asset.objectPath, rig.Nodes());
        !tagged) {
        return tagged;
    }

    return exchange_detail::AddExchangeTags(context, *options);
}

} // namespace rocks
