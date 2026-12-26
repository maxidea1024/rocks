#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Text/StringBuilder.h>
#include <GameplayDebugger/GameplayDebuggerCategory.h>
#include <GameplayDebugger/GameplayDebuggerCategoryType.h>
#include <Object/ObjectHandle.h>
#include <SmartObjects/SmartObjectEntranceRequest.h>
#include <SmartObjects/SmartObjectHandle.h>
#include <SmartObjects/SmartObjectSlotHandle.h>
#include <Tags/Tag.h>

namespace rocks {

class GameplayDebuggerReport;
class SmartObjectSubsystem;
class World;

namespace detail {

// World의 Smart Object를 모두 그린다(UE FGameplayDebuggerCategory_SmartObject —
// Docs/Design/GameplayDebugger 4.4절). 시점의 앞에 있고 smart_object.debugger_distance 안인 것만
// 그린다.
class SmartObjectDebuggerCategory final : public GameplayDebuggerCategory {
public:
    explicit SmartObjectDebuggerCategory(Allocator& allocator) noexcept;

    static Span<const GameplayDebuggerKey> Keys() noexcept;

    void Collect(const GameplayDebuggerContext& context,
                 GameplayDebuggerReport& out) noexcept override;
    void OnKey(const GameplayDebuggerContext& context, usize key) noexcept override;

private:
    void AddSummary(const SmartObjectSubsystem& objects,
                    GameplayDebuggerReport& out) const noexcept;
    void DrawObject(const GameplayDebuggerContext& context, SmartObjectSubsystem& objects,
                    SmartObjectHandle object, GameplayDebuggerReport& out) noexcept;
    // 끈 까닭과, 켰으면 태그다. 자리의 태그와 겹치지 않게 위에 띄운다.
    void AddObjectLabel(const SmartObjectSubsystem& objects, SmartObjectHandle object,
                        const Vec3d& location, GameplayDebuggerReport& out) noexcept;
    void DrawSlot(const GameplayDebuggerContext& context, SmartObjectSubsystem& objects,
                  SmartObjectSlotHandle slot, const Transform& place,
                  GameplayDebuggerReport& out) noexcept;

    // 대상을 사용자로 보는 요청을 만든다. navmesh가 없거나 대상의 크기를 모르면 그 확인을 바꾼다.
    // 그대로 물으면 입구마다 오류 로그가 난다.
    void PrepareEntrances(const GameplayDebuggerContext& context,
                          GameplayDebuggerReport& out) noexcept;
    // 대상의 filter와 trace를 쓸 수 있는지다. 쓸 수 없는 까닭은 로그에 남는다.
    bool CanCheckEntrances(World& world) const noexcept;
    void DrawEntrances(SmartObjectSubsystem& objects, SmartObjectSlotHandle slot,
                       const Transform& place, GameplayDebuggerReport& out) noexcept;

    bool showsTags_ = false;
    bool showsSlots_ = false;
    bool showsEntrances_ = false;
    // CanCheckEntrances의 답이다. 실패는 로그를 남기므로 대상이나 navmesh의 있음이 바뀌거나 키를
    // 눌렀을 때만 다시 묻는다.
    Optional<bool> canCheckEntrances_;
    ObjectHandle checkedFor_;
    bool checkedOnNavMesh_ = false;
    // 아래는 모으는 동안만 쓴다. 메모리를 다시 쓰려고 갖고 있다.
    SmartObjectEntranceRequest entranceRequest_;
    Array<SmartObjectHandle> objects_;
    Array<tags::Tag> reasons_;
    StringBuilder<> text_;
};

} // namespace detail
} // namespace rocks
