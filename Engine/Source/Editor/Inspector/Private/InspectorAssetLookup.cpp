#include "InspectorAssetLookup.h"

#include "InspectorLog.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/InlineObjects/FieldTypeFilters.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/AssetReferenceText.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <Object/TypeRegistry.h>

// 에셋 참조 칸의 에셋 문맥 함수(Docs/Design/RocksStrata 29장 ST6b3d 세부 5·6, ST6d5 — UE
// SPropertyEditorAsset·SPropertyMenuAssetPicker, GetContentBrowserSelections·SyncBrowserToObjects).
namespace rocks::editor {

namespace {

// 논리 경로의 구분자다("/Game/Dir/Name").
constexpr char AssetPathSeparator = '/';

const AssetIndex& IndexOf(const InspectorAssetContext& context) noexcept {
    return context.assets->Service().Index();
}

} // namespace

InspectorAssetTypeGate::InspectorAssetTypeGate(TypeRegistry& types, const FieldEditorMeta* meta,
                                               const TypeLease& expected,
                                               Allocator& allocator) noexcept
    : types_(types), meta_(meta), expected_(expected), verdicts_(allocator) {
}

Result<bool> InspectorAssetTypeGate::Accepts(TypeId type) noexcept {
    if (type == TypeId{}) {
        return Result<bool>::Success(false);
    }

    for (const Verdict& verdict : verdicts_) {
        if (verdict.type == type) {
            return Result<bool>::Success(verdict.accepted);
        }
    }

    bool accepted = false;
    auto lease = types_.Acquire(type);
    if (lease) {
        accepted = AcceptsReferenceType(meta_, expected_, lease.Value());
    } else if (lease.Error() != ErrorCode::NotFound && lease.Error() != ErrorCode::TypeMismatch) {
        return Result<bool>::Failure(lease.Error());
    }

    if (auto pushed = verdicts_.TryPushBack(Verdict{.type = type, .accepted = accepted}); !pushed) {
        return Result<bool>::Failure(pushed.Error());
    }

    return Result<bool>::Success(accepted);
}

bool AssetLookupOpen(const InspectorAssetContext& context) noexcept {
    return context.assets != nullptr && context.assets->IsOpen();
}

StringView AssetLeafName(StringView path) noexcept {
    usize start = 0;
    for (usize at = 0; at < path.ByteCount(); ++at) {
        if (path.Data()[at] == AssetPathSeparator) {
            start = at + 1;
        }
    }

    return path.SliceBytes(start, path.ByteCount() - start);
}

namespace {

// 배치가 행에 준 조건이다(InspectorCustomRow::acceptsAsset).
bool AcceptedByRow(const InspectorAssetTarget& target, AssetId asset) noexcept {
    return !target.accepts.IsBound() || target.accepts.Execute(asset);
}

} // namespace

Result<bool> AcceptsAssetFor(const InspectorAssetTarget& target, AssetId asset) noexcept {
    if (!target.expected) {
        return Result<bool>::Failure(target.expected.Error());
    }

    auto entry = IndexOf(target.context).FindById(asset);
    if (!entry) {
        return entry.Error() == ErrorCode::NotFound ? Result<bool>::Success(false)
                                                    : Result<bool>::Failure(entry.Error());
    }

    // 같은 id가 둘인 항목은 고를 수 없다(후보 목록과 같다 — 색인이 진단으로 알린다).
    if (entry.Value()->duplicateId) {
        return Result<bool>::Success(false);
    }

    InspectorAssetTypeGate gate(target.types, target.meta, target.expected.Value(),
                                target.allocator);
    auto accepted = gate.Accepts(entry.Value()->type);
    if (accepted && accepted.Value() && !AcceptedByRow(target, asset)) {
        return Result<bool>::Success(false);
    }

    return accepted;
}

Result<AssetId> PackageAssetOf(const InspectorAssetContext& context, ObjectHandle object,
                               bool& representative) noexcept {
    representative = false;
    if (object.IsNull()) {
        return Result<AssetId>::Success(AssetId{});
    }

    EditorPackageSet& set = context.assets->Packages();
    auto package = set.Registry().GetOutermost(set.Access(), object);
    if (!package) {
        return Result<AssetId>::Failure(package.Error());
    }

    const EditorPackageInfo* info = set.FindByPackage(package.Value());
    if (info == nullptr) {
        return Result<AssetId>::Failure(ErrorCode::NotFound);
    }

    auto top = set.Registry().FindChild(set.Access(), package.Value(), StringView());
    representative = top && top.Value() == object;
    return Result<AssetId>::Success(info->id);
}

Result<ObjectHandle> OpenAssetRepresentative(const InspectorAssetTarget& target,
                                             AssetId asset) noexcept {
    auto entry = IndexOf(target.context).FindById(asset);
    if (!entry) {
        return Result<ObjectHandle>::Failure(entry.Error());
    }

    // 열기 전에 대표 형을 본다(칸에 맞지 않는 에셋은 열지 않는다).
    if (!target.expected) {
        return Result<ObjectHandle>::Failure(target.expected.Error());
    }

    auto lease = target.types.Acquire(entry.Value()->type);
    if (!lease) {
        return Result<ObjectHandle>::Failure(lease.Error());
    }

    if (!AcceptsReferenceType(target.meta, target.expected.Value(), lease.Value()) ||
        !AcceptedByRow(target, asset)) {
        return Result<ObjectHandle>::Failure(ErrorCode::TypeMismatch);
    }

    EditorPackageSet& set = target.context.assets->Packages();
    Array<EditorWarning> warnings(target.allocator);
    auto package = set.Open(asset, &warnings);
    for (const EditorWarning& warning : warnings) {
        Log::Warning(LogInspector, "Opening asset {Asset} for {Field} reported {Code}", asset.value,
                     target.name, AssetDiagnosticName(warning.diagnostic.code));
    }

    if (!package) {
        return Result<ObjectHandle>::Failure(package.Error());
    }

    return set.Registry().FindChild(set.Access(), package.Value(), StringView());
}

Result<AssetId> SelectedAssetFor(const InspectorAssetTarget& target) noexcept {
    if (target.context.browsing == nullptr) {
        return Result<AssetId>::Failure(ErrorCode::NotReady);
    }

    if (!target.expected) {
        return Result<AssetId>::Failure(target.expected.Error());
    }

    Array<AssetId> selected(target.allocator);
    if (auto read = target.context.browsing->SelectedAssets(selected); !read) {
        return Result<AssetId>::Failure(read.Error());
    }

    InspectorAssetTypeGate gate(target.types, target.meta, target.expected.Value(),
                                target.allocator);
    const AssetIndex& index = IndexOf(target.context);
    for (const AssetId asset : selected) {
        // 브라우저가 고른 뒤 사라졌거나 id가 겹친 에셋은 건너뛴다.
        auto entry = index.FindById(asset);
        if (!entry) {
            continue;
        }

        auto accepted = gate.Accepts(entry.Value()->type);
        if (!accepted) {
            return Result<AssetId>::Failure(accepted.Error());
        }

        if (accepted.Value() && AcceptedByRow(target, asset)) {
            return Result<AssetId>::Success(asset);
        }
    }

    return Result<AssetId>::Failure(ErrorCode::NotFound);
}

Result<void> AppendAssetDisplayName(const InspectorAssetContext& context, AssetId asset,
                                    String& out) noexcept {
    auto entry = IndexOf(context).FindById(asset);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    return out.TryAppend(AssetLeafName(entry.Value()->path.View()));
}

Result<void> AppendAssetPath(const InspectorAssetContext& context, AssetId asset,
                             String& out) noexcept {
    auto entry = IndexOf(context).FindById(asset);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    return out.TryAppend(entry.Value()->path.View());
}

Result<void> AppendAssetReferenceText(const InspectorAssetContext& context, TypeRegistry& types,
                                      AssetId asset, String& out) noexcept {
    auto entry = IndexOf(context).FindById(asset);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    // 도구 이름은 형 schema의 toolName, 없으면 name이다(Asset Browser Copy Reference와 같다).
    auto lease = types.Acquire(entry.Value()->type);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    const auto& schema = lease.Value().Schema();
    const Span<const char> name = schema.toolName.Size() != 0 ? schema.toolName : schema.name;
    return FormatAssetReference(StringView(name.Data(), name.Size()), entry.Value()->path.View(),
                                out);
}

Result<AssetId> ParseAssetFor(const InspectorAssetTarget& target, StringView text) noexcept {
    auto parts = ParseAssetReference(text);
    if (!parts) {
        return Result<AssetId>::Failure(parts.Error());
    }

    // 도구 이름은 보지 않는다 — 맞음은 색인의 대표 타입으로 본다(UE Paste도 에셋 클래스로 본다).
    auto path = ParseLogicalPath(target.allocator, parts.Value().path, nullptr);
    if (!path) {
        return Result<AssetId>::Failure(ErrorCode::InvalidArgument);
    }

    auto entry = IndexOf(target.context).FindByPath(path.Value());
    if (!entry) {
        return Result<AssetId>::Failure(entry.Error());
    }

    const AssetId asset = entry.Value()->id;
    auto accepted = AcceptsAssetFor(target, asset);
    if (!accepted) {
        return Result<AssetId>::Failure(accepted.Error());
    }

    if (!accepted.Value()) {
        return Result<AssetId>::Failure(ErrorCode::TypeMismatch);
    }

    return Result<AssetId>::Success(asset);
}

bool CanOpenAssetEditor(const InspectorAssetContext& context, AssetId asset) noexcept {
    if (context.kinds == nullptr) {
        return false;
    }

    auto entry = IndexOf(context).FindById(asset);
    return entry && context.kinds->CanOpen(entry.Value()->type);
}

Result<void> OpenAssetEditor(const InspectorAssetContext& context, AssetId asset) noexcept {
    if (context.kinds == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto entry = IndexOf(context).FindById(asset);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    return context.kinds->Open(entry.Value()->type, asset);
}

Result<void> ShowAssetInBrowser(const InspectorAssetContext& context, AssetId asset) noexcept {
    if (context.browsing == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return context.browsing->ShowAsset(asset);
}

} // namespace rocks::editor
