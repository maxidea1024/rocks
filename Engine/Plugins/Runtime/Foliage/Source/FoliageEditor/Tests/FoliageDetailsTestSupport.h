#pragma once

// 고른 타입의 세부 정보를 보인 식생 패널이다(Docs/Design/Foliage 11.11절 "세부 정보", 11.14절
// FL3a6c).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "FoliagePalettePanelTestSupport.h"

#include <Foliage/FoliageType.generated.h>
#include <Foliage/FoliageType.h>
#include <Inspector/FieldHandle.h>
#include <Object/PropertyPath.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>

namespace rocks::test::foliage_details_support {

using namespace rocks::test::foliage_palette_panel_support;

struct DetailsScene : PaletteScene {
    explicit DetailsScene(AssetEnv& env) noexcept : PaletteScene(env) {
    }

    // 에셋의 기록부를 켜고 패널을 연다. 고른 타입은 없다.
    bool Start() noexcept {
        if (!StartAssetEditing() || !PaletteScene::Start()) {
            return false;
        }

        Views().Active().ClearSelection();
        return Update();
    }

    // types만 고른다.
    bool ChooseOnly(Span<const AssetId> types) noexcept {
        Views().Active().ClearSelection();
        bool isChosen = true;
        for (const AssetId& type : types) {
            isChosen = isChosen && Choose(type);
        }

        return isChosen && Update();
    }

    FoliageDetailsPane& Details() noexcept {
        return *Panel().Types()->Details();
    }

    FoliageTypeEditing& Editing() noexcept {
        return Details().Editing();
    }

    ui::PropertyGridSource& Rows() noexcept {
        return Details().Inspector()->Grid()->Source();
    }

    // 필드 field의 행이다. 없으면 0이다.
    uint64 Row(StringView field) noexcept {
        for (uint32 index = 0; index < Rows().RootCount(); ++index) {
            if (const uint64 found = RowUnder(Rows().RootKey(index), field); found != 0) {
                return found;
            }
        }

        return 0;
    }

    ui::PropertyGridItem Item(StringView field) noexcept {
        ui::PropertyGridItem item;
        const uint64 row = Row(field);
        CHECK(row != 0 && Rows().Describe(row, item));
        return item;
    }

    StringView Category(uint32 index) noexcept {
        ui::PropertyGridItem item;
        return index < Rows().RootCount() && Rows().Describe(Rows().RootKey(index), item)
                   ? item.displayName.text.SourcePattern()
                   : StringView();
    }

    // 행의 값을 사용자처럼 고친다.
    bool SetNumber(StringView field, float number) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Float32;
        value.float32 = number;
        const auto set = Details().Inspector()->FindField(Item(field).persistId).Set(value);
        return set && set.Value().IsSuccess() && Update();
    }

    // 다시 적용하는 상자를 누른다.
    bool SetCheck(StringView field, bool isOn) noexcept {
        const uint64 row = Row(field);
        Rows().OnEditConditionChanged(row, isOn);
        return row != 0 && Update();
    }

    // Bush의 세 축을 저마다 정하게 한다.
    bool ScaleAxesFreely() noexcept {
        return EditBush([](FoliageType& type) noexcept { type.scaling = FoliageScaling::Free; }) &&
               Update();
    }

    // type의 값을 읽는다. 세부 정보에 보이지 않아도 된다.
    template <class Read>
    auto Of(const AssetId& type, Read&& read) noexcept {
        EditorPackageSet& packages = level.base.session.Packages();
        const auto package = packages.Open(type);
        const auto object =
            package ? packages.Registry().FindChild(packages.Access(), package.Value(), "")
                    : Result<ObjectHandle>::Failure(package.Error());
        if (!object) {
            platform::Fatal("The foliage type is not open");
        }

        auto lent = packages.Registry().Resolve<FoliageType>(packages.Access(), object.Value());
        if (!lent || !lent.Value().Get()) {
            platform::Fatal("The foliage type cannot be read");
        }

        return read(static_cast<const FoliageType&>(*lent.Value().Get().Value()));
    }

    float Density(const AssetId& type) noexcept {
        return Of(type, [](const FoliageType& value) noexcept { return value.density; });
    }

    // 초점이 세부 정보에 있을 때의 키다.
    bool PressChord(const ui::KeyChord& chord) noexcept {
        input::InputEvent event;
        event.type = input::InputEventType::KeyDown;
        event.key = chord.key;
        return Details()
            .OnKeyEvent({.user = PanelUser, .input = event, .chord = chord})
            .IsHandled();
    }

    usize AssetUndos() noexcept {
        return assetEditing->History().UndoCount();
    }

    usize LevelUndos() noexcept {
        return Document().History().UndoCount();
    }

private:
    uint64 RowUnder(uint64 parent, StringView field) noexcept {
        for (uint32 index = 0; index < Rows().ChildCount(parent); ++index) {
            const uint64 key = Rows().ChildKey(parent, index);
            ui::PropertyGridItem item;
            if (Rows().Describe(key, item) && item.internalName == field) {
                return key;
            }

            if (const uint64 found = RowUnder(key, field); found != 0) {
                return found;
            }
        }

        return 0;
    }
};

} // namespace rocks::test::foliage_details_support
#endif
