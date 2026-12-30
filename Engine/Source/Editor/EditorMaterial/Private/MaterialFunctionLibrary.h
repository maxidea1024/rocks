#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetDatabase/AssetIndex.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraphTools/GraphActions.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// 라이브러리에 드러낸 머티리얼 함수의 목록이다(Docs/Design/MaterialEditor 9.2절 MEN2a–MEN2c — UE
// UMaterialGraphSchema::GetMaterialFunctionActions). 함수를 열지 않고 에셋 색인의 태그
// (MaterialFunctionLibraryTags.h)로 만든다. 함수마다 라이브러리 분류 수만큼 항목이 있다.
//
// 사용 예:
//   MaterialFunctionLibrary library(allocator, index);
//   if (auto changed = library.Refresh(); changed && changed.Value()) {
//       Array<nodegraph::GraphActionEntry> entries(allocator);
//       (void)library.AppendAll(callType, entries);
//   }
//
// 수명: index는 이 객체보다 오래 산다. 항목의 글은 이 객체가 쥐고, 목록을 바꾼 Refresh의 다음
// Refresh까지 산다(Palette가 새 항목으로 갈아타는 동안 앞 항목의 글을 읽는다). 소유 스레드
// 전용이다.
class MaterialFunctionLibrary final {
public:
    // edited는 창이 고치는 함수다(머티리얼 창이면 null). 그 함수와, 저장된 판에서 그것을 부르는
    // 함수는 목록에 넣지 않는다(15.2절 MED111). 저장하지 않은 호출은 노드를 놓을 때 거절한다.
    MaterialFunctionLibrary(Allocator& allocator, const AssetIndex& index,
                            AssetId edited = {}) noexcept
        : allocator_(allocator), index_(index), edited_(edited), items_(allocator),
          previous_(allocator), loggedFolderless_(allocator) {
    }

    MaterialFunctionLibrary(const MaterialFunctionLibrary&) = delete;
    MaterialFunctionLibrary& operator=(const MaterialFunctionLibrary&) = delete;

    // 색인에서 다시 모은다. 돌려주는 값은 목록이 달라졌는지다. 오류: 할당 실패(목록은 그대로다).
    Result<bool> Refresh() noexcept;

    // 목록의 항목 수다(함수와 분류의 쌍).
    usize ItemCount() const noexcept {
        return items_.Size();
    }

    // 모든 함수의 항목을 out 끝에 더한다. callType은 함수 호출 노드의 종류다. 오류: 할당 실패.
    Result<void> AppendAll(Name callType, Array<nodegraph::GraphActionEntry>& out) const noexcept;

    // 핀에서 끈 메뉴의 항목이다: 타입이 pinType이고 방향이 direction인 핀과 이을 수 있는 함수만
    // 더한다(UE HasCompatibleConnection). 오류: 할당 실패.
    Result<void> AppendConnectable(Name callType, nodegraph::PinTypeId pinType,
                                   nodegraph::PinDirection direction,
                                   Array<nodegraph::GraphActionEntry>& out) const noexcept;

private:
    // 함수와 분류의 쌍 하나다.
    struct Item {
        explicit Item(Allocator& allocator) noexcept
            : category(allocator), name(allocator), toolTip(allocator) {
        }

        Item(Item&&) noexcept = default;
        Item& operator=(Item&&) noexcept = default;

        friend bool operator==(const Item& left, const Item& right) noexcept {
            return left.asset == right.asset && left.inputs == right.inputs &&
                   left.hasOutput == right.hasOutput &&
                   left.category.View() == right.category.View() &&
                   left.name.View() == right.name.View() &&
                   left.toolTip.View() == right.toolTip.View();
        }

        AssetId asset{};
        String category;
        String name;
        String toolTip;
        // 입력 핀 타입의 묶음이다(타입 값 v의 bit 1 << v).
        uint64 inputs = 0;
        bool hasOutput = false;
    };

    // 고치는 함수와, 부르는 함수를 따라가면 그것에 닿는 함수를 out에 담는다. 오류: 할당 실패.
    Result<void> CollectCallers(Array<AssetId>& out) const noexcept;
    // entry가 드러낸 함수면 분류마다 항목을 out에 더한다.
    Result<void> AddFunction(const AssetIndexEntry& entry, Array<Item>& out) const noexcept;
    Result<void> AddItem(const AssetIndexEntry& entry, StringView category, StringView caption,
                         StringView description, uint64 inputs, bool hasOutput,
                         Array<Item>& out) const noexcept;
    static Result<void> AppendItem(const Item& item, Name callType,
                                   Array<nodegraph::GraphActionEntry>& out) noexcept;

    Allocator& allocator_;
    const AssetIndex& index_;
    AssetId edited_{};
    Array<Item> items_;
    // 바로 앞 목록이다(그 글을 아직 읽는 화면이 있다).
    Array<Item> previous_;
    // 폴더가 없어 건너뛴다고 이미 알린 함수다.
    mutable Array<AssetId> loggedFolderless_;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
