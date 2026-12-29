#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../EditorFramework/Tests/ShellNotificationTestSupport.h"
#include "../Private/BoundsActions.h"
#include "../Private/BoundsDetails.h"
#include "../Private/TerrainVolumeDetails.h"
#include "../Private/VirtualTextureStatus.h"
#include "../Private/VirtualTextureStatusDetails.h"
#include "../Private/VirtualTextureStatusQueries.h"
#include "BoundsTestScene.h"

#include <Base/InitializerList.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <Input/InputEvent.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <Localization/TextContext.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>
#include <UiCore/Element.h>

// 범위를 옮기는 버튼들을 속성 창에서 누르는 장면이다(Docs/Design/VirtualTexture 9.1.1절, 9.1.4절).
namespace rocks::editor::bounds_test {

inline constexpr uint32 DetailsUser = 0;
// 셰이더의 특성을 아는 하나뿐인 머티리얼이다. 나머지는 아직 컴파일하는 중으로 본다.
inline constexpr AssetId PaintMaterial{Guid{0x626f756e64737674ull, 0x10}};

// root 아래에서 index번째 T다. 깊이 우선이다.
template <typename T>
T* PartOf(ui::Element* root, usize& skip) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    if (T* found = ui::ElementCast<T>(root); found != nullptr) {
        if (skip == 0) {
            return found;
        }

        --skip;
    }

    for (usize index = 0; index < root->ChildCount(); ++index) {
        if (T* found = PartOf<T>(root->ChildAt(index), skip); found != nullptr) {
            return found;
        }
    }

    return nullptr;
}

template <typename T>
T* PartAt(const SharedPtr<ui::Element>& root, usize index) noexcept {
    return PartOf<T>(root.Get(), index);
}

inline void PressKey(ui::Element& element) noexcept {
    input::InputEvent event;
    event.key = input::Key::Space;
    for (const auto type : {input::InputEventType::KeyDown, input::InputEventType::KeyUp}) {
        event.type = type;
        (void)element.OnKeyEvent(
            {.user = DetailsUser, .input = event, .action = ui::NavigationAction::Accept});
    }
}

struct DetailsScene : BoundsScene {
    explicit DetailsScene(AssetEnv& env) noexcept
        : BoundsScene(env), allocator(env.allocator), editors(env.allocator),
          layouts(env.allocator) {
    }

    ~DetailsScene() {
        inspector.Reset();
        details.Reset();
        terrainDetails.Reset();
        statusDetails.Reset();
    }

    bool OpenInspector() noexcept {
        auto shaper = SharedPtr<shell_notification_test::NotificationTestShaper>::TryMake(
            allocator, allocator);
        auto made =
            SharedPtr<BoundsDetails>::TryMake(allocator, allocator, setup.services, notifications);
        auto terrain = SharedPtr<TerrainVolumeDetails>::TryMake(allocator, allocator,
                                                                setup.services, notifications);
        auto status = SharedPtr<VirtualTextureStatusDetails>::TryMake(allocator, setup.services,
                                                                      MakeQueries());
        if (!shaper || !made || !terrain || !status || !status.Value()->Register(layouts) ||
            !RegisterDefaultValueEditors(editors) || !made.Value()->Register(layouts) ||
            !terrain.Value()->Register(layouts,
                                       TerrainVolumeDetails::IsTryoutInProgress::CreateLambda(
                                           [this]() noexcept { return isTryoutInProgress; }))) {
            return false;
        }

        details = made.Value();
        terrainDetails = terrain.Value();
        statusDetails = status.Value();
        auto view =
            SharedPtr<InspectorView>::TryMake(allocator, allocator, shaper.Value(), ui::Platform{});
        if (!view || !view.Value()->Initialize({.editors = &editors, .layouts = &layouts})) {
            return false;
        }

        inspector = view.Value();
        return true;
    }

    // PaintMaterial은 paintOutputs를 낸다.
    VirtualTextureStatusQueries MakeQueries() noexcept {
        VirtualTextureStatusQueries queries;
        queries.findTraits = VirtualTextureStatusQueries::FindTraits::CreateLambda(
            [this](const SceneMaterialRef& material,
                   material::MaterialShaderTraitsFixed& traits) noexcept {
                traits = material::MaterialShaderTraitsFixed();
                traits.virtualTextureOutputs = paintOutputs;
                return material == SceneMaterialRef(PaintMaterial);
            });
        queries.levelRevision =
            Delegate<uint64()>::CreateLambda([this]() noexcept { return levelRevision; });
        queries.drawsVirtualTextures =
            Delegate<bool()>::CreateLambda([this]() noexcept { return drawsVirtualTextures; });
        return queries;
    }

    bool Inspect(Span<const ObjectHandle> objects) noexcept {
        EditorLevelSession& levels = *setup.level.levels;
        const bool isSet = inspector
                               ->SetTargets({.document = levels.Document(),
                                             .commands = &levels.Commands(),
                                             .objects = objects})
                               .IsOk();
        inspector->FlushPending();
        return isSet;
    }

    ui::PropertyGridSource& Rows() noexcept {
        return inspector->Grid()->Source();
    }

    uint64 FindUnder(uint64 parent, StringView name) noexcept {
        for (uint32 index = 0; index < Rows().ChildCount(parent); ++index) {
            const uint64 key = Rows().ChildKey(parent, index);
            ui::PropertyGridItem item;
            if (Rows().Describe(key, item) &&
                (item.internalName == name || item.persistId.EndsWith(name))) {
                return key;
            }

            if (const uint64 found = FindUnder(key, name)) {
                return found;
            }
        }

        return 0;
    }

    // 필드 이름이나 버튼 행의 tag가 name인 행의 key다. 없으면 0이다.
    uint64 FindRow(StringView name) noexcept {
        for (uint32 index = 0; index < Rows().RootCount(); ++index) {
            if (const uint64 found = FindUnder(Rows().RootKey(index), name)) {
                return found;
            }
        }

        return 0;
    }

    SharedPtr<ui::Element> ValueCell(StringView name) noexcept {
        ui::PropertyGridItem item;
        const uint64 key = FindRow(name);
        if (key == 0 || !Rows().Describe(key, item)) {
            return {};
        }

        auto made = Rows().MakeValueElement(item, allocator);
        return made ? made.Value() : SharedPtr<ui::Element>{};
    }

    template <usize Count>
    BoundsActionOutcome Run(BoundsAction action, const ObjectHandle (&targets)[Count]) noexcept {
        return RunBoundsAction(GetWorld(), History(), setup.Packages(), action, targets);
    }

    Allocator& allocator;
    InspectorValueEditors editors;
    InspectorClassLayouts layouts;
    EditorNotifications notifications;
    SharedPtr<BoundsDetails> details;
    SharedPtr<TerrainVolumeDetails> terrainDetails;
    SharedPtr<VirtualTextureStatusDetails> statusDetails;
    SharedPtr<InspectorView> inspector;
    uint8 paintOutputs = 0;
    uint64 levelRevision = 1;
    bool drawsVirtualTextures = true;
    bool isTryoutInProgress = false;
};

// message를 원문으로 푼 글에 expected가 있는지다.
inline bool Says(const Text& message, StringView expected) noexcept {
    if (!message.IsValid()) {
        return false;
    }

    auto shown = ResolveText(message, TextContextSnapshot::Source());
    return shown && shown.Value().value.View().Contains(expected);
}

} // namespace rocks::editor::bounds_test

#endif // ROCKS_WITH_EDITOR_DATA
