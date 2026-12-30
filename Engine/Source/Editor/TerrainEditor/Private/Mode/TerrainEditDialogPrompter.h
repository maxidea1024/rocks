#pragma once

#include "TerrainEditPrompter.h"

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <ToolElements/Dialogs/AppMessageType.h>
#include <ToolElements/Dialogs/AppReturnType.h>

namespace rocks {

// 까닭과 물음을 메시지 창으로 보인다. 창을 열지 못하면 Warning을 남긴다. UI 스레드 전용이다.
class TerrainEditDialogPrompter final : public TerrainEditPrompter {
public:
    explicit TerrainEditDialogPrompter(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    void ShowBlocked(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                     TerrainEditBlock block) noexcept override;
    void AskImportSize(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                       const TerrainFileSize& file, const TerrainFileSize& terrain,
                       Delegate<void()>&& accept) noexcept override;
    void AskRemoveLayer(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                        Delegate<void()>&& accept) noexcept override;
    void AskEditLayer(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                      Text&& message, Delegate<void()>&& accept) noexcept override;
    void AskEditLayerKind(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                          TypeRegistry& types, Delegate<void(TypeId)>&& accept) noexcept override;
    bool AskEditLayerPlace(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                           Span<const TerrainEditLayerEntry> layers, const Guid& layer,
                           Delegate<void(const Guid&)>&& placed) noexcept override;
    bool
    AskJoinSplineNeighbors(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                           Delegate<void(TerrainSplineJoinAnswer)>&& answered) noexcept override;
    void ShowRefusal(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                     Text&& message) noexcept override;
    void AskAutoFill(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                     StringView folder,
                     Delegate<void(const TerrainAutoFillOptions&)>&& accept) noexcept override;
    void AskFillNewLayers(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                          StringView folder,
                          Delegate<void(const TerrainAutoFillOptions&)>&& accept) noexcept override;

private:
    void OpenAutoFill(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                      StringView folder, bool isNewTerrain,
                      Delegate<void(const TerrainAutoFillOptions&)>&& accept) noexcept;
    // 창을 열고, 닫히면 closed를 한 번 부른다.
    Result<void> Open(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                      ui::AppMessageType type, Text&& message, Text&& title,
                      Delegate<void(ui::AppReturnType)>&& closed) noexcept;
    // 창을 열고, answer 단추를 누르면 accept를 부른다.
    Result<void> Ask(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                     ui::AppMessageType type, Text&& message, Text&& title,
                     ui::AppReturnType answer, Delegate<void()>&& accept) noexcept;

    Allocator& allocator_;
};

} // namespace rocks
