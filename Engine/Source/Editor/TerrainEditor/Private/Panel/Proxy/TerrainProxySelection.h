#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Polyte/TerrainPolyteGroupCounts.h>
#include <Terrain/TerrainAllocator.h>
#include <UiFramework/Controls/CheckState.h>

#include "TerrainProxyInformation.h"

namespace rocks {

class ObjectRegistry;
class TerrainInfo;
class TerrainProxyDetails;
class World;

// Inspector의 보기 하나가 보이는 지형 Actor들이다(Docs/Design/Terrain 9.8.5절). region의 공유 속성
// 덮어쓰기를 읽고 쓰며, "Information" 줄의 값을 준다. 줄의 delegate들이 함께 쥔다. 배치의 주인이나
// 편집 World가 사라지면 읽기는 빈 값을 주고 쓰기는 아무 일도 하지 않는다.
//
// 사용 예:
//   auto selection = SharedPtr<TerrainProxySelection>::TryMake(allocator, details, registry);
//   (void)selection.Value()->Assign(layout.Targets());
//   if (selection.Value()->OverrideState("castShadow") == ui::CheckState::Checked) { ... }
//
// UI 스레드 전용이다.
class TerrainProxySelection final {
public:
    TerrainProxySelection(WeakPtr<TerrainProxyDetails> details,
                          const ObjectRegistry& registry) noexcept;
    TerrainProxySelection(const TerrainProxySelection&) = delete;
    TerrainProxySelection& operator=(const TerrainProxySelection&) = delete;

    // 고른 Actor들을 적는다. 편집 World의 지형 Actor가 아닌 것이 있으면 거짓이고, 그때는 쓰지
    // 않는다. 오류: 할당 실패.
    Result<bool> Assign(Span<const ObjectHandle> proxies) noexcept;

    bool HasRegions() const noexcept {
        return !regions_.IsEmpty();
    }

    // 고른 Actor 가운데 월드 스트리밍을 켠 레벨의 것이 있는지다.
    bool HasStreamingLevel() const noexcept;

    // 고른 region들이 공유 속성 name을 덮어썼는지다. region마다 다르면 Indeterminate다.
    ui::CheckState OverrideState(StringView name) const noexcept;
    // 고른 region 모두의 덮어쓰기를 title의 undo 하나로 켜거나 끈다. 하나라도 바꾸지 못하면
    // Warning을 남기고 모두 되돌린다.
    void SetOverridden(StringView name, bool isOverridden, StringView title) noexcept;

    // 고른 Actor가 모두 주인이 있는 한 지형의 것일 때의 값이다. 아니면 null이다. 다음 호출까지
    // 유효하다.
    const TerrainProxyInformation* Information() noexcept;

    // 고른 Actor들의 Polyte 메시 묶음 상태를 모은 것이다. 편집 World가 닫혔으면 모두 0이다.
    TerrainPolyteGroupCounts PolyteCounts() const noexcept;

private:
    // 값을 센 때의 지형이다. 달라졌으면 다시 센다.
    struct InformationKey {
        uint64 serial = 0;
        uint64 componentsRevision = 0;
        usize regionCount = 0;
        ObjectHandle owner{};

        bool operator==(const InformationKey&) const noexcept = default;
    };

    // 편집 World다. 닫혔으면 null이다.
    World* FindWorld() const noexcept;
    // proxy가 등록된 지형이다. 없으면 null이다.
    static const TerrainInfo* FindInfo(World& world, ObjectHandle proxy) noexcept;
    Result<void> WriteOverrides(World& world, StringView name, bool isOverridden) noexcept;

    WeakPtr<TerrainProxyDetails> details_;
    // 주소만 견준다.
    const ObjectRegistry* registry_;
    Array<ObjectHandle> proxies_{TerrainAllocator()};
    Array<ObjectHandle> regions_{TerrainAllocator()};
    InformationKey key_;
    Optional<TerrainProxyInformation> information_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
