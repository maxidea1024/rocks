#include "DefaultValueEditors.h"
#include "ReferenceValueEditor.h"

// 객체를 가리키는 값 칸이다(객체 참조와 엔티티 참조 — Docs/Design/RocksStrata 29장 ST6b3d 세부 4,
// ST6d16. UE SPropertyMenuActorPicker·
// SPropertyEditorAsset의 Actor 모양: 콤보, Use Selected, Select Actor in the viewport).
namespace rocks::editor {

namespace {

// UE 문구를 객체로 넓힌 것이다(PropertyCustomizationHelpers.cpp 184–187행 "Use Selected Actor from
// the Level Editor", SPropertyEditorAsset.cpp 1764행 "Select Actor in the viewport" — Rocks는
// Component 참조도 고른다).
constexpr TextLiteral UseSelectedObjectToolTip =
    Loc("Inspector.Reference.UseSelected", "Use Selected Object from the Level Editor");
constexpr TextLiteral SelectObjectToolTip =
    Loc("Inspector.Reference.SelectInViewport", "Select Object in the viewport");

// 객체 참조 칸의 몫이다(ReferenceValueEditor.h Traits — 값 열쇠는 대상 handle).
struct ObjectReferenceTraits {
    using Choice = InspectorObjectChoice;
    using Key = ObjectHandle;

    static constexpr StringView ListVerb = "list the objects for";
    static constexpr StringView ShowVerb = "show the objects for";
    static constexpr StringView UseVerb = "use the selection for";
    static constexpr StringView WriteVerb = "use the object for";
    static constexpr StringView BrowseVerb = "select the object of";

    static Result<void> List(const FieldHandle& handle, Array<Choice>& out) noexcept {
        return handle.ObjectChoices(out);
    }

    static StringView NameOf(const Choice& choice) noexcept {
        return choice.displayName.View();
    }

    static Key KeyOf(const Choice& choice) noexcept {
        return choice.object;
    }

    static ReferenceCurrent<Key> Read(const FieldHandle& handle) noexcept {
        const auto value = handle.ReadReference();
        if (!value || value.Value().state == InspectorValueState::Multiple) {
            return {};
        }

        return {.same = true,
                .pickable = true,
                .isMissing = value.Value().isMissing,
                .key = value.Value().object};
    }

    static Result<void> Write(const FieldHandle& handle, Key key) noexcept {
        auto written = handle.SetReference(key);
        return written ? Result<void>::Success() : Result<void>::Failure(written.Error());
    }

    static Result<Key> Selected(const FieldHandle& handle) noexcept {
        return handle.SelectedObject();
    }

    static Result<void> Browse(const FieldHandle& handle) noexcept {
        auto selected = handle.SelectReferenced();
        return selected ? Result<void>::Success() : Result<void>::Failure(selected.Error());
    }
};

} // namespace

Result<InspectorValueCell> MakeObjectValue(const InspectorValueArgs& args) noexcept {
    // 에셋 문서의 객체 참조는 에셋을 고른다(29장 ST6b3d 세부 6).
    if (args.handle.PicksAssets()) {
        return MakeAssetObjectValue(args);
    }

    return MakeReferenceValue<ObjectReferenceTraits>(
        args, ReferenceCellLook{.useToolTip = Text(UseSelectedObjectToolTip),
                                .browseToolTip = Text(SelectObjectToolTip),
                                .browseIcon = ui::icons::SelectInViewport});
}

} // namespace rocks::editor
