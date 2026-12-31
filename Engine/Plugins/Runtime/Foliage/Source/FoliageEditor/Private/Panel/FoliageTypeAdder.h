#pragma once

#include "FoliagePaletteServices.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/AssetId.h>

namespace rocks {

struct FoliagePanelLink;

// 고르거나 끌어다 놓은 에셋을 팔레트에 더하고, 새 타입의 에셋을 만든다(Docs/Design/Foliage 11.9절).
//
// - 식생 타입은 바로 더한다.
// - 정적 메시는 그 메시를 쓰는 타입이 목록에 있으면 그것을 고르고, 없으면 저장할 곳을 물어 새로
//   만든다.
//
// 수명: 묻는 창이 이 객체보다 오래 남을 수 있어 SharedPtr로 만든다. UI 스레드 전용이다.
class FoliageTypeAdder final : public EnableSharedFromThis<FoliageTypeAdder> {
public:
    enum class NewType : uint8 {
        StaticMesh,
        Actor
    };

    // 저장할 곳을 묻는다. 이름이 비었으면 폴더만 묻는다. 고르면 그 논리 경로로 accept를 부른다.
    using AskPath = Delegate<Result<void>(const Text& title, StringView folder, StringView name,
                                          Delegate<void(StringView)>&& accept)>;

    FoliageTypeAdder(const FoliagePaletteServices& services,
                     SharedPtr<FoliagePanelLink> link) noexcept;

    FoliageTypeAdder(const FoliageTypeAdder&) = delete;
    FoliageTypeAdder& operator=(const FoliageTypeAdder&) = delete;

    // 묻는 창을 띄울 자리다. 그 요소가 사라질 때 null을 준다.
    void SetOwner(const ui::Element* owner) noexcept {
        owner_ = owner;
    }

    // 더했거나 이미 있던 타입을 알린다. 팔레트가 그 줄을 고른다.
    void SetOnAdded(Delegate<void(Span<const AssetId>)>&& callback) noexcept {
        onAdded_ = Move(callback);
    }

    // 시험이 창 대신 답한다.
    void SetAskPath(AskPath&& ask) noexcept {
        askPath_ = Move(ask);
    }

    // 레벨을 고칠 수 있고 items에 더할 것이 하나라도 있는지다.
    bool CanAdd(Span<const editor::AssetDragItem> items) const noexcept;
    bool CanEdit() const noexcept;

    // 더할 수 없는 것은 지나간다. 새로 만들 것이 있으면 묻는 창을 띄우고 돌아온다.
    void Add(Span<const AssetId> assets) noexcept;

    bool CanCreate() const noexcept;
    // 이름을 물어 빈 타입을 만들고 더한다.
    void CreateNew(NewType kind) noexcept;

private:
    Result<void> Sort(Span<const AssetId> assets, Array<AssetId>& types,
                      Array<AssetId>& listed) noexcept;
    // 목록에서 mesh를 쓰는 타입이다. 없으면 0이다.
    AssetId FindTypeOf(const AssetId& mesh) noexcept;
    AssetId MeshOf(const AssetId& type) noexcept;
    bool AddToPalette(Span<const AssetId> types) noexcept;
    void AskForMeshTypes() noexcept;
    Result<void> OpenNameDialog(const Text& title, StringView folder, StringView name,
                                Delegate<void(StringView)>&& accept) noexcept;
    void CreateMeshTypes(StringView path) noexcept;
    // mesh가 0이면 빈 타입이다.
    Result<AssetId> CreateType(StringView path, NewType kind, const AssetId& mesh,
                               bool isExact) noexcept;
    void Fail(ErrorCode error) noexcept;

    FoliagePaletteServices services_;
    SharedPtr<FoliagePanelLink> link_;
    const ui::Element* owner_ = nullptr;
    AskPath askPath_;
    Delegate<void(Span<const AssetId>)> onAdded_;
    // 저장할 곳을 묻는 동안의 메시다.
    Array<AssetId> meshes_{FoliageAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
