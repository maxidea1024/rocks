#include "InspectorSource.h"

#include "InspectorLog.h"
#include "InspectorTypeFilters.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/AssetReferenceText.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <Meta/EditorMetadata.h>
#include <Object/TypeRegistry.h>

// 에셋 참조 후보·고르기다(Docs/Design/RocksStrata 29장 ST6b3d 세부 5 — UE SPropertyEditorAsset·
// SPropertyMenuAssetPicker, GetContentBrowserSelections·SyncBrowserToObjects).
namespace rocks::editor {

namespace {

// 논리 경로의 구분자다("/Game/Dir/Name").
constexpr char AssetPathSeparator = '/';

// 객체 참조 값 종류인지다(ObjectReference·WeakObjectReference — 세부 6 에셋 객체 참조 후보).
bool IsObjectReferenceKind(ValueKind kind) noexcept {
    return kind == ValueKind::ObjectReference || kind == ValueKind::WeakObjectReference;
}

// 에셋 후보 순서다(표시 이름 byte 순, 같으면 경로 byte 순 — 결정적).
bool AssetChoiceBefore(const InspectorAssetChoice& left,
                       const InspectorAssetChoice& right) noexcept {
    const int order = StringView::CompareBytes(left.displayName.View(), right.displayName.View());
    if (order != 0) {
        return order < 0;
    }

    return StringView::CompareBytes(left.path.View(), right.path.View()) < 0;
}

// 논리 경로의 마지막 구성 요소다(UE 에셋 고르기 목록의 에셋 이름).
StringView AssetLeafName(StringView path) noexcept {
    usize start = 0;
    for (usize at = 0; at < path.ByteCount(); ++at) {
        if (path.Data()[at] == AssetPathSeparator) {
            start = at + 1;
        }
    }

    return path.SliceBytes(start, path.ByteCount() - start);
}

// 에셋 대표 타입이 참조 행에 맞는지 판정한다(타입마다 한 번 조회해 기억한다 — 색인은 같은 타입
// 에셋이 많다).
class AssetTypeGate {
public:
    AssetTypeGate(TypeRegistry& types, const FieldEditorMeta* meta, const TypeLease& expected,
                  Allocator& allocator) noexcept
        : types_(types), meta_(meta), expected_(expected), verdicts_(allocator) {
    }

    // type 에셋을 고를 수 있으면 참이다. 형 등록부에 없는 형(이 편집기가 모르는 에셋)은 거짓이다.
    // 오류: 형 조회 오류(없음 말고), 할당 실패.
    Result<bool> Accepts(TypeId type) noexcept {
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
        } else if (lease.Error() != ErrorCode::NotFound &&
                   lease.Error() != ErrorCode::TypeMismatch) {
            return Result<bool>::Failure(lease.Error());
        }

        if (auto pushed = verdicts_.TryPushBack(Verdict{.type = type, .accepted = accepted});
            !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }

        return Result<bool>::Success(accepted);
    }

private:
    struct Verdict {
        TypeId type{};
        bool accepted = false;
    };

    TypeRegistry& types_;
    const FieldEditorMeta* meta_ = nullptr;
    const TypeLease& expected_;
    Array<Verdict> verdicts_;
};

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
    if (assets_.assets == nullptr || !assets_.assets->IsOpen()) {
        return Result<const InspectorNode*>::Failure(ErrorCode::NotReady);
    }

    if (!assetValue && !InAssetRegistry()) {
        return Result<const InspectorNode*>::Failure(ErrorCode::Unsupported);
    }

    return Result<const InspectorNode*>::Success(node);
}

bool InspectorSource::InAssetRegistry() const noexcept {
    return document_ != nullptr && assets_.assets != nullptr && assets_.assets->IsOpen() &&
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

    if (object.IsNull()) {
        return Result<AssetId>::Success(AssetId{});
    }

    EditorPackageSet& set = assets_.assets->Packages();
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

Result<ObjectHandle> InspectorSource::OpenAssetObject(uint64 key, AssetId asset) const noexcept {
    if (!PicksAssets(key)) {
        auto found = AssetNode(key);
        return Result<ObjectHandle>::Failure(found ? ErrorCode::Unsupported : found.Error());
    }

    const InspectorNode& node = *table_.Find(key);
    auto entry = assets_.assets->Service().Index().FindById(asset);
    if (!entry) {
        return Result<ObjectHandle>::Failure(entry.Error());
    }

    // 열기 전에 대표 형을 본다(행에 맞지 않는 에셋은 열지 않는다).
    auto expected = ExpectedReference(node);
    if (!expected) {
        return Result<ObjectHandle>::Failure(expected.Error());
    }

    auto lease = Registry().Types().Acquire(entry.Value()->type);
    if (!lease) {
        return Result<ObjectHandle>::Failure(lease.Error());
    }

    const FieldEditorMeta* meta = node.field != nullptr ? node.field->editor : nullptr;
    if (!AcceptsReferenceType(meta, expected.Value(), lease.Value())) {
        return Result<ObjectHandle>::Failure(ErrorCode::TypeMismatch);
    }

    EditorPackageSet& set = assets_.assets->Packages();
    Array<EditorWarning> warnings(allocator_);
    auto package = set.Open(asset, &warnings);
    for (const EditorWarning& warning : warnings) {
        Log::Warning(LogInspector, "Opening asset {Asset} for {Field} reported {Code}", asset.value,
                     node.persistId.View(), AssetDiagnosticName(warning.diagnostic.code));
    }

    if (!package) {
        return Result<ObjectHandle>::Failure(package.Error());
    }

    return set.Registry().FindChild(set.Access(), package.Value(), StringView());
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

    const FieldEditorMeta* meta = node.field != nullptr ? node.field->editor : nullptr;
    AssetTypeGate gate(Registry().Types(), meta, expected.Value(), allocator_);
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

        if (!accepted.Value()) {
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

    out.Sort(&AssetChoiceBefore);
    return Result<void>::Success();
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
    auto expected = ExpectedReference(node);
    if (!expected) {
        return Result<AssetId>::Failure(expected.Error());
    }

    Array<AssetId> selected(allocator_);
    if (auto read = assets_.browsing->SelectedAssets(selected); !read) {
        return Result<AssetId>::Failure(read.Error());
    }

    const FieldEditorMeta* meta = node.field != nullptr ? node.field->editor : nullptr;
    AssetTypeGate gate(Registry().Types(), meta, expected.Value(), allocator_);
    const AssetIndex& index = assets_.assets->Service().Index();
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

        if (accepted.Value()) {
            return Result<AssetId>::Success(asset);
        }
    }

    return Result<AssetId>::Failure(ErrorCode::NotFound);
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

    return assets_.browsing->ShowAsset(asset.Value());
}

Result<bool> InspectorSource::AcceptsAsset(uint64 key, AssetId asset) const noexcept {
    auto found = AssetNode(key);
    if (!found) {
        return Result<bool>::Failure(found.Error());
    }

    const InspectorNode& node = *found.Value();
    auto expected = ExpectedReference(node);
    if (!expected) {
        return Result<bool>::Failure(expected.Error());
    }

    auto entry = assets_.assets->Service().Index().FindById(asset);
    if (!entry) {
        return entry.Error() == ErrorCode::NotFound ? Result<bool>::Success(false)
                                                    : Result<bool>::Failure(entry.Error());
    }

    // 같은 id가 둘인 항목은 고를 수 없다(AssetChoices와 같다).
    if (entry.Value()->duplicateId) {
        return Result<bool>::Success(false);
    }

    const FieldEditorMeta* meta = node.field != nullptr ? node.field->editor : nullptr;
    AssetTypeGate gate(Registry().Types(), meta, expected.Value(), allocator_);
    return gate.Accepts(entry.Value()->type);
}

Result<void> InspectorSource::AssetDisplayName(uint64 key, AssetId asset,
                                               String& out) const noexcept {
    auto found = AssetNode(key);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    auto entry = assets_.assets->Service().Index().FindById(asset);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    return out.TryAppend(AssetLeafName(entry.Value()->path.View()));
}

Result<void> InspectorSource::AssetReference(uint64 key, String& out) const noexcept {
    auto asset = CurrentAsset(key);
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    auto entry = assets_.assets->Service().Index().FindById(asset.Value());
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    // 도구 이름은 형 schema의 toolName, 없으면 name이다(Asset Browser Copy Reference와 같다).
    auto lease = Registry().Types().Acquire(entry.Value()->type);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    const auto& schema = lease.Value().Schema();
    const Span<const char> name = schema.toolName.Size() != 0 ? schema.toolName : schema.name;
    return FormatAssetReference(StringView(name.Data(), name.Size()), entry.Value()->path.View(),
                                out);
}

Result<AssetId> InspectorSource::ParseAsset(uint64 key, StringView text) const noexcept {
    auto found = AssetNode(key);
    if (!found) {
        return Result<AssetId>::Failure(found.Error());
    }

    auto parts = ParseAssetReference(text);
    if (!parts) {
        return Result<AssetId>::Failure(parts.Error());
    }

    // 도구 이름은 보지 않는다 — 맞음은 색인의 대표 타입으로 본다(UE Paste도 에셋 클래스로 본다).
    auto path = ParseLogicalPath(allocator_, parts.Value().path, nullptr);
    if (!path) {
        return Result<AssetId>::Failure(ErrorCode::InvalidArgument);
    }

    auto entry = assets_.assets->Service().Index().FindByPath(path.Value());
    if (!entry) {
        return Result<AssetId>::Failure(entry.Error());
    }

    const AssetId asset = entry.Value()->id;
    auto accepted = AcceptsAsset(key, asset);
    if (!accepted) {
        return Result<AssetId>::Failure(accepted.Error());
    }

    if (!accepted.Value()) {
        return Result<AssetId>::Failure(ErrorCode::TypeMismatch);
    }

    return Result<AssetId>::Success(asset);
}

bool InspectorSource::CanEditAsset(uint64 key) const noexcept {
    if (assets_.kinds == nullptr) {
        return false;
    }

    auto asset = CurrentAsset(key);
    if (!asset) {
        return false;
    }

    auto entry = assets_.assets->Service().Index().FindById(asset.Value());
    return entry && assets_.kinds->CanOpen(entry.Value()->type);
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

    auto entry = assets_.assets->Service().Index().FindById(asset.Value());
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    return assets_.kinds->Open(entry.Value()->type, asset.Value());
}

} // namespace rocks::editor
