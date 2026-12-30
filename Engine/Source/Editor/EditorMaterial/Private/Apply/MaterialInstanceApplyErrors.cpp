#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceApplyErrors.h"

#include "../EditorMaterialLog.h"
#include "../Instances/MaterialDerivedInstances.h"
#include "../Instances/MaterialInstanceAssets.h"
#include "../MaterialDiagnosis.h"
#include "../PlatformStats/MaterialPlatformColumn.h"
#include "MaterialApplyFlow.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EditorFramework/Shell/AppliedDependencyOpener.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialTranslationPrepared.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace {

// 번역이 같은 인스턴스가 많아도 파일을 끝없이 열지 않는다.
constexpr usize MaxOpenedInstances = 64;
// 오류 한 줄의 상한이다(byte).
constexpr usize InstanceErrorLineBytes = 512;

// 같은 키면 같은 번역이다.
Result<ContentHash> ReadTranslationKey(Allocator& allocator,
                                       const MaterialInstanceApplySources& sources,
                                       ObjectHandle object) noexcept {
    ObjectRegistry& registry = sources.packages.Registry();
    const ObjectAccessContext access = sources.packages.Access();
    uint64 opens = 0;
    AppliedDependencyOpener opener(sources.packages, opens, sources.applied, sources.asset);
    const MaterialCookGatherContext gather{.registry = &registry,
                                           .access = access,
                                           .opener = &opener,
                                           .nodes = &sources.catalog.Nodes()};
    MaterialTranslationPrepared prepared(allocator);
    if (auto ready = prepared.Prepare(gather, sources.catalog, object); !ready) {
        return Result<ContentHash>::Failure(ready.Error());
    }

    return prepared.TranslationKey(registry, access, sources.catalog, nullptr, sources.target,
                                   Guid{});
}

bool IsKnownError(const nodegraph::GraphDiagnosticList& known,
                  const nodegraph::GraphDiagnostic& error) noexcept {
    for (const nodegraph::GraphDiagnostic& item : known.items) {
        if (item.node == error.node && item.message.View() == error.message.View()) {
            return true;
        }
    }

    return false;
}

Result<void> AddInstanceErrors(const MaterialDiagnosis& diagnosis, StringView instance,
                               const nodegraph::GraphDiagnosticList& known,
                               MaterialApplyErrors& out) noexcept {
    // 오류가 앞이다.
    for (usize index = 0; index < diagnosis.ErrorCount(); ++index) {
        const nodegraph::GraphDiagnostic& error = diagnosis.Diagnostics().items[index];
        if (IsKnownError(known, error)) {
            continue;
        }

        ++out.instanceCount;
        if (out.instanceLines.Size() >= MaterialApplyErrorLines) {
            continue;
        }

        // 글은 매우 길 수 있다. 넘치면 글자 경계에서 잘린다.
        const StringView title = diagnosis.NodeTitle(index);
        char storage[InstanceErrorLineBytes];
        FixedStringBuilder text{Span<char>(storage)};
        text << instance << " \xE2\x80\x94 " << title
             << (title.IsEmpty() ? StringView() : StringView(": ")) << error.message.View();
        String line(out.instanceLines.GetAllocator());
        Result<void> written = text.Status();
        if (written) {
            written = line.TryAssign(text.View());
        }

        if (written) {
            written = out.instanceLines.TryPushBack(Move(line));
        }

        if (!written) {
            return written;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> ReadMaterialInstanceApplyErrors(Allocator& allocator,
                                             const MaterialInstanceApplySources& sources,
                                             const nodegraph::GraphDiagnosticList& known,
                                             MaterialApplyErrors& out) noexcept {
    Array<MaterialPlatformSubject> instances(allocator);
    if (auto listed = ListMaterialDerivedInstances(sources.packages, sources.index, sources.asset,
                                                   NumericLimits<usize>::Max(), instances);
        !listed) {
        return listed;
    }

    if (instances.IsEmpty()) {
        return Result<void>::Success();
    }

    // 머티리얼과 번역이 같은 인스턴스의 오류는 머티리얼의 오류다. 결과 노드가 없는 그래프처럼 키를
    // 만들지 못하면 인스턴스마다 본다.
    Array<ContentHash> seen(allocator);
    if (const auto own = ReadTranslationKey(allocator, sources, sources.material); own) {
        if (auto kept = seen.TryPushBack(own.Value()); !kept) {
            return kept;
        }
    }

    const auto skip = [](const MaterialPlatformSubject& instance, ErrorCode error) noexcept {
        Log::Warning(LogEditorMaterial,
                     "The material instance {Asset} could not be checked before applying ({Error})",
                     instance.asset, ErrorCodeName(error));
    };
    usize checked = 0;
    for (usize index = 0; index < instances.Size(); ++index) {
        if (index == MaxOpenedInstances) {
            out.uncheckedInstances += instances.Size() - index;
            break;
        }

        const MaterialPlatformSubject& instance = instances[index];
        const Result<ObjectHandle> object = OpenMaterialAsset(sources.packages, instance.asset);
        if (!object) {
            skip(instance, object.Error());
            continue;
        }

        const auto key = ReadTranslationKey(allocator, sources, object.Value());
        if (!key) {
            skip(instance, key.Error());
            continue;
        }

        if (seen.Contains(key.Value())) {
            continue;
        }

        if (checked == MaterialApplyInstanceLimit) {
            ++out.uncheckedInstances;
            continue;
        }

        if (auto kept = seen.TryPushBack(key.Value()); !kept) {
            return kept;
        }

        ++checked;
        MaterialDiagnosis diagnosis(allocator, {.packages = sources.packages,
                                                .catalog = sources.catalog,
                                                .material = object.Value(),
                                                .target = sources.target,
                                                .titles = sources.titles,
                                                .applied = sources.applied,
                                                .edited = sources.asset});
        if (auto updated = diagnosis.Update(); !updated) {
            skip(instance, updated.Error());
            continue;
        }

        if (auto added = AddInstanceErrors(diagnosis, instance.name.View(), known, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
