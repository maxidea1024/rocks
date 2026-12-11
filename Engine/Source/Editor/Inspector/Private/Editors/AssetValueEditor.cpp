#include "DefaultValueEditors.h"
#include "ReferenceValueEditor.h"

// 에셋 참조 값 칸이다(Docs/Design/RocksStrata 29장 ST6b3d 세부 5 — UE SPropertyEditorAsset의 에셋
// 모양: 콤보(SPropertyMenuAssetPicker), Use Selected Asset, Browse to Asset).
namespace rocks::editor {

namespace {

// UE 문구다(PropertyCustomizationHelpers.cpp "Use Selected Asset from the Content Browser"·"Browse
// to Asset in Content Browser" — Rocks 패널 이름 Asset Browser).
constexpr TextLiteral UseSelectedAssetToolTip =
    Loc("Inspector.Reference.UseSelectedAsset", "Use Selected Asset from the Asset Browser");
constexpr TextLiteral BrowseToAssetToolTip =
    Loc("Inspector.Reference.BrowseToAsset", "Browse to Asset in the Asset Browser");

// 에셋 참조 칸의 몫이다(ReferenceValueEditor.h Traits — 값 열쇠는 AssetId, Soft는 대표 객체).
struct AssetReferenceTraits {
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

    // Soft 값의 객체 경로가 비어 있지 않으면(에셋 안 하위 객체) 고름 없음이다(29.7절 한계).
    static Key Read(const FieldValue& value, bool& pickable) noexcept {
        pickable = value.kind != ValueKind::SoftObjectReference || value.string.IsEmpty();
        return AssetId{.value = value.guid};
    }

    // Soft는 빈 객체 경로(대표 객체)로 쓴다 — 새 FieldValue의 string은 비어 있다.
    static void Write(FieldValue& value, Key key) noexcept {
        value.guid = key.value;
    }

    static Result<Key> Selected(const FieldHandle& handle) noexcept {
        return handle.SelectedAsset();
    }

    static Result<void> Browse(const FieldHandle& handle) noexcept {
        return handle.BrowseToAsset();
    }
};

} // namespace

Result<InspectorValueCell> MakeAssetValue(const InspectorValueArgs& args) noexcept {
    return MakeReferenceValue<AssetReferenceTraits>(
        args, ReferenceCellLook{.useToolTip = Text(UseSelectedAssetToolTip),
                                .browseToolTip = Text(BrowseToAssetToolTip),
                                .browseIcon = ui::icons::BrowseContent});
}

} // namespace rocks::editor
