#pragma once

#include "../Tools/Spline/TerrainSplineJoinAnswer.h"
#include "TerrainEditBlock.h"

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>
#include <TerrainTools/Files/TerrainFileSize.h>

namespace rocks {

namespace ui {

class Element;
class TextShaper;

} // namespace ui

class TypeRegistry;
struct TerrainAutoFillOptions;
struct TerrainEditLayerEntry;

// 도구를 쓰지 못한 까닭을 창으로 알리고, 하기 전에 묻는다(Docs/Design/Terrain 7.9.4절). 편집기는
// TerrainEditDialogPrompter를, 시험은 부른 수를 세는 것을 쓴다.
class TerrainEditPrompter {
public:
    virtual ~TerrainEditPrompter() = default;

    // from이 붙은 창 위에 보인다. shaper는 셸의 글자 재료다.
    virtual void ShowBlocked(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                             TerrainEditBlock block) noexcept = 0;

    // 크기가 지형과 다른 높이 파일을 맞춰 넣어도 되는지 묻는다(8.9.8절). 계속한다고 답할 때만
    // accept를 부른다. 묻지 못하면 부르지 않는다.
    virtual void AskImportSize(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                               const TerrainFileSize& file, const TerrainFileSize& terrain,
                               Delegate<void()>&& accept) noexcept = 0;

    // 칠 layer를 지워도 되는지 묻는다(8.10.5절). 예라고 답할 때만 accept를 부른다. 묻지 못하면
    // 부르지 않는다.
    virtual void AskRemoveLayer(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                                Delegate<void()>&& accept) noexcept = 0;

    // edit layer를 지우거나 합치거나 비워도 되는지 message로 묻는다(8.11.3절). 예라고 답할 때만
    // accept를 부른다. 묻지 못하면 부르지 않는다.
    virtual void AskEditLayer(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                              Text&& message, Delegate<void()>&& accept) noexcept = 0;

    // 새 edit layer의 종류를 고르게 한다(8.11.3절). 고르면 그 종류로 accept를 부른다. 취소하거나
    // 창을 열지 못하면 부르지 않는다. types는 여는 동안만 쓴다.
    virtual void AskEditLayerKind(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                                  TypeRegistry& types,
                                  Delegate<void(TypeId)>&& accept) noexcept = 0;

    // 도구가 만든 edit layer를 layers(위 layer부터)의 어디에 둘지 고르게 한다(8.11.4절). 창이
    // 닫히면 placed를 한 번 부른다: layer를 그 layer의 자리로 옮긴다(그대로면 null). 창을 열지
    // 못하면 거짓이고 placed를 부르지 않는다. layers는 여는 동안만 읽는다.
    virtual bool AskEditLayerPlace(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                                   Span<const TerrainEditLayerEntry> layers, const Guid& layer,
                                   Delegate<void(const Guid&)>&& placed) noexcept = 0;

    // spline 점을 지우며 두 이웃을 이을지 묻는다(8.12.5절). 창이 닫히면 answered를 한 번 부른다:
    // 예면 잇고, 아니오면 지우기만 하고, 취소하면 점을 남긴다. 창을 열지 못하면 거짓이고 answered를
    // 부르지 않는다.
    virtual bool
    AskJoinSplineNeighbors(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                           Delegate<void(TerrainSplineJoinAnswer)>&& answered) noexcept = 0;

    // 명령을 하지 못한 까닭 message를 보인다(8.11.3절).
    virtual void ShowRefusal(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                             Text&& message) noexcept = 0;

    // folder의 layer info를 어느 layer에 넣을지 묻는다(8.10.5절). 고른 방식으로 accept를 부른다.
    // 취소하거나 묻지 못하면 부르지 않는다.
    virtual void AskAutoFill(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                             StringView folder,
                             Delegate<void(const TerrainAutoFillOptions&)>&& accept) noexcept = 0;

    // 새 지형의 빈 칠 layer에 folder의 layer info를 넣을지 묻는다(8.10.6절). 넣는다고 답하면 고른
    // 방식(createsMissing만 뜻이 있다)으로 accept를 부른다. 취소하거나 묻지 못하면 부르지 않는다.
    virtual void
    AskFillNewLayers(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                     StringView folder,
                     Delegate<void(const TerrainAutoFillOptions&)>&& accept) noexcept = 0;
};

} // namespace rocks
