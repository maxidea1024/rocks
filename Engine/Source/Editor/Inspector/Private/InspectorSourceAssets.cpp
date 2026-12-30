#include "InspectorSource.h"

#include "InspectorAssetLookup.h"
#include "InspectorLog.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/AssetEditing/SiblingAssetPath.h>
#include <Localization/TextSort.h>
#include <Meta/EditorMetadata.h>
#include <Object/TypeRegistry.h>

// 에셋 참조 후보·고르기다(Docs/Design/RocksStrata 29장 ST6b3d 세부 5 — UE SPropertyEditorAsset·
// SPropertyMenuAssetPicker, GetContentBrowserSelections·SyncBrowserToObjects). 에셋 문맥 함수는
// InspectorAssetLookup(ST6d5 — 공개 에셋 칸과 같이 쓴다)이고, 여기는 행 키를 그 조건으로 바꾼다.
namespace rocks::editor {

namespace {

// 객체 참조 값 종류인지다(ObjectReference·WeakObjectReference — 세부 6 에셋 객체 참조 후보).
bool IsObjectReferenceKind(ValueKind kind) noexcept {
    return kind == ValueKind::ObjectReference || kind == ValueKind::WeakObjectReference;
}

// 에셋 후보 순서다: 표시 이름(화면 언어 순) → 경로(byte 순).
Result<void> AppendAssetChoiceKey(const InspectorAssetChoice& choice, ShownTextKey& key) noexcept {
    auto added = key.Append(choice.displayName.View());
    return added ? key.AppendIdentifier(choice.path.View()) : Move(added);
}

const FieldEditorMeta* NodeMeta(const InspectorNode& node) noexcept {
    return node.field != nullptr ? node.field->editor : nullptr;
}

} // namespace

Result<const InspectorNode*> InspectorSource::AssetNode(uint64 key) const noexcept {
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr) {
        return Result<const InspectorNode*>::Failure(ErrorCode::NotFound);
    }

    // 행 값 형식으로 본다(필드·원소·Map 값). 객체 참조는 에셋 문서일 때만이다(세부 6).
    const bool assetValue = node->value.kind == ValueKind::AssetId ||
                            node->value.kind == ValueKind::SoftObjectReference;
    if (!assetValue && !IsObjectReferenceKind(node->value.kind)) {
        return Result<const InspectorNode*>::Failure(ErrorCode::Unsupported);
    }

    // 세션이 열리지 않았으면(프로젝트 없음) 색인이 없다.
    if (!AssetLookupOpen(assets_)) {
        return Result<const InspectorNode*>::Failure(ErrorCode::NotReady);
    }

    if (!assetValue && !InAssetRegistry()) {
        return Result<const InspectorNode*>::Failure(ErrorCode::Unsupported);
    }

    return Result<const InspectorNode*>::Success(node);
}

bool InspectorSource::InAssetRegistry() const noexcept {
    return document_ != nullptr && AssetLookupOpen(assets_) &&
           &Registry() == &assets_.assets->Packages().Registry();
}

bool InspectorSource::PicksAssets(uint64 key) const noexcept {
    const InspectorNode* node = table_.Find(key);
    return node != nullptr && IsObjectReferenceKind(node->value.kind) && InAssetRegistry();
}

Result<AssetId> InspectorSource::AssetOfObject(uint64 key, ObjectHandle object,
                                               bool& representative) const noexcept {
    representative = false;
    if (!PicksAssets(key)) {
        auto found = AssetNode(key);
        return Result<AssetId>::Failure(found ? ErrorCode::Unsupported : found.Error());
    }

    return PackageAssetOf(assets_, object, representative);
}

Result<ObjectHandle> InspectorSource::OpenAssetObject(uint64 key, AssetId asset) const noexcept {
    if (!PicksAssets(key)) {
        auto found = AssetNode(key);
        return Result<ObjectHandle>::Failure(found ? ErrorCode::Unsupported : found.Error());
    }

    const InspectorNode& node = *table_.Find(key);
    const auto expected = ExpectedReference(node);

    const InspectorAssetTarget target{.context = assets_,
                                      .types = Registry().Types(),
                                      .meta = NodeMeta(node),
                                      .expected = expected,
                                      .name = node.persistId.View(),
                                      .allocator = allocator_,
                                      .accepts = RowAssetGate(key)};
    return OpenAssetRepresentative(target, asset);
}

Result<void> InspectorSource::SuggestAssetPath(uint64 key, StringView suffix, String& folder,
                                               String& name) const noexcept {
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr || TargetsOf(*node).IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!AssetLookupOpen(assets_)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 다른 Registry의 객체(레벨의 Actor)는 에셋 안에 있지 않다.
    if (!InAssetRegistry()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const ObjectHandle target = TargetsOf(*node)[0];
    bool representative = false;
    auto owner = PackageAssetOf(assets_, target, representative);
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    auto lease = Registry().AcquireType(Access(), target);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    const Span<const char> type = lease.Value().Schema().name;
    const StringView stem =
        representative ? StringView() : ShortTypeName(StringView(type.Data(), type.Size()));
    return SuggestSiblingAssetPath(*assets_.assets, owner.Value(), {.stem = stem, .suffix = suffix},
                                   folder, name);
}

Result<void> InspectorSource::AssetChoices(uint64 key,
                                           Array<InspectorAssetChoice>& out) const noexcept {
    auto found = AssetNode(key);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    out.Clear();
    const InspectorNode& node = *found.Value();
    auto expected = ExpectedReference(node);
    if (!expected) {
        return Result<void>::Failure(expected.Error());
    }

    InspectorAssetTypeGate gate(Registry().Types(), NodeMeta(node), expected.Value(), allocator_);
    const AssetIndex& index = assets_.assets->Service().Index();
    bool truncated = false;
    for (usize at = 0; at < index.Count(); ++at) {
        const AssetIndexEntry& entry = index.At(at);
        // 같은 id가 둘인 항목은 고를 수 없다(색인이 진단으로 알린다 — 7.1절 13).
        if (entry.duplicateId) {
            continue;
        }

        auto accepted = gate.Accepts(entry.type);
        if (!accepted) {
            out.Clear();
            return Result<void>::Failure(accepted.Error());
        }

        if (!accepted.Value() || !RowAcceptsAsset(key, entry.id)) {
            continue;
        }

        if (out.Size() >= InspectorMaxAssetChoices) {
            truncated = true;
            break;
        }

        InspectorAssetChoice choice(out.GetAllocator());
        choice.asset = entry.id;
        auto filled = choice.path.TryAssign(entry.path.View());
        if (filled) {
            filled = choice.displayName.TryAssign(AssetLeafName(entry.path.View()));
        }

        if (filled) {
            filled = out.TryPushBack(Move(choice));
        }

        if (!filled) {
            out.Clear();
            return filled;
        }
    }

    if (truncated) {
        Log::Warning(LogInspector,
                     "The Inspector lists only the first {Count} assets for {Field}; more assets "
                     "match",
                     InspectorMaxAssetChoices, node.persistId.View());
    }

    auto sorted = SortByShownText(out.View(), CurrentTextContext(), &AppendAssetChoiceKey);
    if (!sorted) {
        out.Clear();
    }

    return sorted;
}

Result<AssetId> InspectorSource::SelectedAsset(uint64 key) const noexcept {
    auto found = AssetNode(key);
    if (!found) {
        return Result<AssetId>::Failure(found.Error());
    }

    if (assets_.browsing == nullptr) {
        return Result<AssetId>::Failure(ErrorCode::NotReady);
    }

    const InspectorNode& node = *found.Value();
    const auto expected = ExpectedReference(node);

    const InspectorAssetTarget target{.context = assets_,
                                      .types = Registry().Types(),
                                      .meta = NodeMeta(node),
                                      .expected = expected,
                                      .name = node.persistId.View(),
                                      .allocator = allocator_,
                                      .accepts = RowAssetGate(key)};
    return SelectedAssetFor(target);
}

Result<AssetId> InspectorSource::CurrentAsset(uint64 key) const noexcept {
    auto found = AssetNode(key);
    if (!found) {
        return Result<AssetId>::Failure(found.Error());
    }

    FieldValue value(allocator_);
    auto read = ReadNode(*found.Value(), value);
    if (!read || read.Value() == InspectorValueState::Multiple) {
        return Result<AssetId>::Failure(ErrorCode::NotFound);
    }

    // 객체 참조는 값 객체가 든 패키지 에셋으로 간다(하위 객체도 — UE도 Outermost 에셋).
    AssetId asset{.value = value.guid};
    if (IsObjectReferenceKind(found.Value()->value.kind)) {
        bool representative = false;
        auto owner = AssetOfObject(key, value.reference, representative);
        if (!owner) {
            return Result<AssetId>::Failure(owner.Error());
        }

        asset = owner.Value();
    }

    if (asset.IsNull()) {
        return Result<AssetId>::Failure(ErrorCode::NotFound);
    }

    return Result<AssetId>::Success(asset);
}

Result<void> InspectorSource::BrowseToAsset(uint64 key) const noexcept {
    auto found = AssetNode(key);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    if (assets_.browsing == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto asset = CurrentAsset(key);
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    return ShowAssetInBrowser(assets_, asset.Value());
}

Result<bool> InspectorSource::AcceptsAsset(uint64 key, AssetId asset) const noexcept {
    auto found = AssetNode(key);
    if (!found) {
        return Result<bool>::Failure(found.Error());
    }

    const InspectorNode& node = *found.Value();
    const auto expected = ExpectedReference(node);

    const InspectorAssetTarget target{.context = assets_,
                                      .types = Registry().Types(),
                                      .meta = NodeMeta(node),
                                      .expected = expected,
                                      .name = node.persistId.View(),
                                      .allocator = allocator_,
                                      .accepts = RowAssetGate(key)};
    return AcceptsAssetFor(target, asset);
}

Result<void> InspectorSource::AssetDisplayName(uint64 key, AssetId asset,
                                               String& out) const noexcept {
    auto found = AssetNode(key);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    return AppendAssetDisplayName(assets_, asset, out);
}

Result<void> InspectorSource::AssetReference(uint64 key, String& out) const noexcept {
    auto asset = CurrentAsset(key);
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    return AppendAssetReferenceText(assets_, Registry().Types(), asset.Value(), out);
}

Result<AssetId> InspectorSource::ParseAsset(uint64 key, StringView text) const noexcept {
    auto found = AssetNode(key);
    if (!found) {
        return Result<AssetId>::Failure(found.Error());
    }

    const InspectorNode& node = *found.Value();
    const auto expected = ExpectedReference(node);

    const InspectorAssetTarget target{.context = assets_,
                                      .types = Registry().Types(),
                                      .meta = NodeMeta(node),
                                      .expected = expected,
                                      .name = node.persistId.View(),
                                      .allocator = allocator_,
                                      .accepts = RowAssetGate(key)};
    return ParseAssetFor(target, text);
}

bool InspectorSource::CanEditAsset(uint64 key) const noexcept {
    if (assets_.kinds == nullptr) {
        return false;
    }

    auto asset = CurrentAsset(key);
    return asset && CanOpenAssetEditor(assets_, asset.Value());
}

Result<void> InspectorSource::EditAsset(uint64 key) const noexcept {
    auto found = AssetNode(key);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    if (assets_.kinds == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto asset = CurrentAsset(key);
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    return OpenAssetEditor(assets_, asset.Value());
}

} // namespace rocks::editor
