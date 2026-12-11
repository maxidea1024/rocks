#include "DefaultValueEditors.h"
#include "ReferenceValueEditor.h"

// 에셋 참조 값 칸이다(Docs/Design/RocksStrata 29장 ST6b3d 세부 5·6 — UE SPropertyEditorAsset의 에셋
// 모양: 콤보(SPropertyMenuAssetPicker), Use Selected Asset, Browse to Asset). AssetId·Soft 값과
// 에셋 문서의 객체 참조(고르면 그 에셋을 열어 대표 객체 handle을 쓴다)가 같은 모양이다.
namespace rocks::editor {

namespace {

// UE 문구다(PropertyCustomizationHelpers.cpp "Use Selected Asset from the Content Browser"·"Browse
// to Asset in Content Browser" — Rocks 패널 이름 Asset Browser).
constexpr TextLiteral UseSelectedAssetToolTip =
    Loc("Inspector.Reference.UseSelectedAsset", "Use Selected Asset from the Asset Browser");
constexpr TextLiteral BrowseToAssetToolTip =
    Loc("Inspector.Reference.BrowseToAsset", "Browse to Asset in the Asset Browser");

// 에셋 칸 공용 몫이다(후보·Use Selected·찾아가기 — 값 열쇠는 AssetId).
struct AssetPickTraits {
    using Choice = InspectorAssetChoice;
    using Key = AssetId;

    static constexpr StringView ListVerb = "list the assets for";
    static constexpr StringView ShowVerb = "show the assets for";
    static constexpr StringView UseVerb = "use the selected asset for";
    static constexpr StringView BrowseVerb = "browse to the asset of";

    static Result<void> List(const FieldHandle& handle, Array<Choice>& out) noexcept {
        return handle.AssetChoices(out);
    }

    static StringView NameOf(const Choice& choice) noexcept {
        return choice.displayName.View();
    }

    static Key KeyOf(const Choice& choice) noexcept {
        return choice.asset;
    }

    static Result<Key> Selected(const FieldHandle& handle) noexcept {
        return handle.SelectedAsset();
    }

    static Result<void> Browse(const FieldHandle& handle) noexcept {
        return handle.BrowseToAsset();
    }
};

// AssetId·Soft 칸이다(값 열쇠는 guid, Soft는 대표 객체).
struct AssetReferenceTraits : AssetPickTraits {
    static constexpr StringView WriteVerb = "use the asset for";

    // Soft 값의 객체 경로가 비어 있지 않으면(에셋 안 하위 객체) 고름 없음이다(29.7절 한계).
    static Key Read(const FieldHandle&, const FieldValue& value, bool& pickable) noexcept {
        pickable = value.kind != ValueKind::SoftObjectReference || value.string.IsEmpty();
        return AssetId{.value = value.guid};
    }

    // Soft는 빈 객체 경로(대표 객체)로 쓴다 — 새 FieldValue의 string은 비어 있다.
    static Result<void> Write(const FieldHandle&, FieldValue& value, Key key) noexcept {
        value.guid = key.value;
        return Result<void>::Success();
    }
};

// 에셋 문서의 객체 참조 칸이다(세부 6 — 값 열쇠는 값 handle이 든 패키지 에셋, 고르면 그 에셋을
// 열어 대표 객체 handle을 쓴다).
struct AssetObjectTraits : AssetPickTraits {
    static constexpr StringView WriteVerb = "open the asset for";

    // 대표 객체가 아니면(하위 객체) 고름 없음, 패키지를 모르면 열쇠도 없다(찾아가기 꺼짐).
    static Key Read(const FieldHandle& handle, const FieldValue& value, bool& pickable) noexcept {
        bool representative = false;
        auto asset = handle.AssetOfObject(value.reference, representative);
        if (!asset) {
            pickable = false;
            return AssetId{};
        }

        pickable = value.reference.IsNull() || representative;
        return asset.Value();
    }

    static Result<void> Write(const FieldHandle& handle, FieldValue& value, Key key) noexcept {
        if (key.IsNull()) {
            value.reference = ObjectHandle{};
            return Result<void>::Success();
        }

        auto object = handle.OpenAssetObject(key);
        if (!object) {
            return Result<void>::Failure(object.Error());
        }

        value.reference = object.Value();
        return Result<void>::Success();
    }
};

ReferenceCellLook AssetCellLook() noexcept {
    return ReferenceCellLook{.useToolTip = Text(UseSelectedAssetToolTip),
                             .browseToolTip = Text(BrowseToAssetToolTip),
                             .browseIcon = ui::icons::BrowseContent};
}

} // namespace

Result<InspectorValueCell> MakeAssetValue(const InspectorValueArgs& args) noexcept {
    return MakeReferenceValue<AssetReferenceTraits>(args, AssetCellLook());
}

Result<InspectorValueCell> MakeAssetObjectValue(const InspectorValueArgs& args) noexcept {
    return MakeReferenceValue<AssetObjectTraits>(args, AssetCellLook());
}

} // namespace rocks::editor
