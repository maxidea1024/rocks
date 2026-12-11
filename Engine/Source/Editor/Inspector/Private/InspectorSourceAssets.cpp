#include "InspectorSource.h"

#include "InspectorLog.h"
#include "InspectorTypeFilters.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <Meta/EditorMetadata.h>
#include <Object/TypeRegistry.h>

// 에셋 참조 후보·고르기다(Docs/Design/RocksStrata 29장 ST6b3d 세부 5 — UE SPropertyEditorAsset·
// SPropertyMenuAssetPicker, GetContentBrowserSelections·SyncBrowserToObjects).
namespace rocks::editor {

namespace {

// 논리 경로의 구분자다("/Game/Dir/Name").
constexpr char AssetPathSeparator = '/';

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

    // 행 값 형식으로 본다(필드·원소·Map 값).
    if (node->value.kind != ValueKind::AssetId &&
        node->value.kind != ValueKind::SoftObjectReference) {
        return Result<const InspectorNode*>::Failure(ErrorCode::Unsupported);
    }

    if (assets_.assets == nullptr) {
        return Result<const InspectorNode*>::Failure(ErrorCode::NotReady);
    }

    return Result<const InspectorNode*>::Success(node);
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

Result<void> InspectorSource::BrowseToAsset(uint64 key) const noexcept {
    auto found = AssetNode(key);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    if (assets_.browsing == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    FieldValue value(allocator_);
    auto read = ReadNode(*found.Value(), value);
    if (!read || read.Value() == InspectorValueState::Multiple || value.guid == Guid{}) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return assets_.browsing->ShowAsset(AssetId{.value = value.guid});
}

} // namespace rocks::editor
