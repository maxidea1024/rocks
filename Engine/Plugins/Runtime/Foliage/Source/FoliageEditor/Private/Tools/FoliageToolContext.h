#pragma once

#include "../Selection/FoliageSelectionState.h"
#include "../Transactions/FoliageEditorSink.h"
#include "FoliageEditNotice.h"
#include "FoliageToolTypes.h"
#include "FoliageToolValues.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Error.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Foliage/FoliageSettings.h>
#include <FoliageTools/Search/FoliageInstanceSearch.h>

namespace rocks {

class FoliageEditPrompter;
class FoliageTypeOpener;
class World;

namespace editor {

class TransactionHistory;

} // namespace editor

// 획과 고치기의 되돌리기 이름이다(UE와 같다).
inline constexpr StringView FoliageEditingTitle = "Foliage Editing";

// 식생 도구 하나하나가 함께 쓰는 것이다(FoliageToolSession). 스레드: World의 게임 스레드 전용이다.
struct FoliageToolContext {
    // world, history, sources, prompter는 이 객체보다 오래 산다.
    struct Parts {
        World* world = nullptr;
        editor::TransactionHistory* history = nullptr;
        // 비어 있지 않다.
        SharedPtr<FoliageSelectionState> selection;
        FoliageTypeOpener* sources = nullptr;
        FoliageEditPrompter* prompter = nullptr;
        // 지금 레벨을 고칠 수 있는지 답한다. 비면 고칠 수 없다.
        Delegate<bool()> canEditLevel;
        // 비면 알리지 않는다.
        Delegate<void(const FoliageEditNotice&)> notify;
        // 새 칸의 크기(cm)다(FoliageSettings::gridSize).
        int32 gridSize = FoliageSettings::DefaultGridSize;
        // 획의 난수를 정한다. 켤 때마다 다른 값을 준다.
        uint64 seed = 0;
    };

    explicit FoliageToolContext(Parts&& parts) noexcept;

    FoliageToolContext(const FoliageToolContext&) = delete;
    FoliageToolContext& operator=(const FoliageToolContext&) = delete;

    void Notify(FoliageEditNoticeKind kind, usize count = 0) const noexcept;

    // what을 하지 못했다고 로그에 남기고 알린다.
    void Fail(StringView what, ErrorCode error) const noexcept;

    // title의 되돌리기를 연다. 실패하면 알린다. 참이면 끝날 때 sink.End를 부른다.
    bool BeginEdit(StringView title) noexcept;

    // 고른 것을 되돌리기 하나로 바꾼다. 실패하면 알린다. 바꾸지 못한 것만 거짓이다.
    bool Select(FoliageSelection next) noexcept;

    // 지금 레벨을 고칠 수 있는지다.
    bool CanEditLevel() const noexcept;

    // 다음 획의 난수다.
    uint64 TakeSeed() noexcept;

    // 켜진 타입을 하나도 쓸 수 없는 까닭을 알린다.
    void NotifyUnusableTypes() const noexcept;

    World& world;
    editor::TransactionHistory& history;
    SharedPtr<FoliageSelectionState> selection;
    FoliageTypeOpener& sources;
    FoliageEditPrompter& prompter;
    Delegate<bool()> canEditLevel;
    Delegate<void(const FoliageEditNotice&)> notify;
    int32 gridSize;
    uint64 seed;
    FoliageEditorSink sink;
    FoliageInstanceSearch search;
    FoliageToolTypes types;
    FoliageToolValues values;
    // 차례로 놓을 때 다음에 놓을 타입의 차례다. 켜진 타입의 수로 나눠 쓴다.
    usize nextType = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
