#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class ObjectRegistry;
struct GraphExternal;
struct ObjectAccessContext;

} // namespace rocks

namespace rocks::editor {

class ObjectRemapTable;
class StructuralStep;
class TransactionHistory;

} // namespace rocks::editor

namespace rocks::editor::detail {

// 구조 기록이 "없음" 동안 스냅샷의 강한 import를 살려 두는 고정이다(Docs/Design/RocksStrata/
// 63-AssetSubobjects.ko.md AS1-D6, UE FTransaction::AddReferencedObjects). 지운 객체만 가리키던
// 바깥 객체가 그동안 회수되지 않게 한다. 다른 구조 기록이 덮는 대상은 쥐지 않는다 — 그 객체를
// 되살리는 것은 그 기록의 몫이고, 쥐면 회수되지 않아 되살릴 수 없다. 약한 import는 쥐지 않는다.
// 소유 스레드 전용이고 Registry보다 먼저 부순다.
//
// 사용 예(항목 하나를 없앨 때와 되살린 뒤):
//   if (auto pinned = entry.pins.Pin(registry, access, saved.Value().Externals(), entry.root);
//       !pinned) { return pinned; }
//   ...
//   entry.pins.Clear();
class ImportPins {
public:
    explicit ImportPins(Allocator& allocator) noexcept;

    // externals 가운데 강한 것을 새로 고정한다(앞의 것은 놓는다). root는 로그에 적을 객체다.
    // 고정하지 못한 것이 있으면 Warning이다. 그 대상이 그동안 회수되면 되살리기가 실패로 알린다.
    // 오류: 대상 목록의 할당 실패(그때 목록은 비고 Has를 믿을 수 없다).
    Result<void> Pin(ObjectRegistry& registry, const ObjectAccessContext& access,
                     Span<const GraphExternal> externals, ObjectHandle root) noexcept;

    // covering이 덮는 대상의 고정을 놓는다(대상 목록은 남는다).
    void ReleaseCovered(const StructuralStep& covering) noexcept;

    // 대상 가운데 history가 덮지 않는 것을 다시 고정한다(덮던 기록을 버린 뒤).
    void Refresh(const TransactionHistory& history, ObjectHandle root) noexcept;

    // 대상의 handle을 바꾸고 바뀌었는지를 돌려준다. 바뀌었으면 고정을 모두 놓는다. 기록부가 remap
    // 끝에 Refresh로 다시 잡는다. 끝난 대상은 부르는 쪽이 먼저 거른다.
    bool Remap(const ObjectRemapTable& table) noexcept;

    // 강한 import의 대상이다(고정하지 못했거나 놓은 것도 든다). 다음 Pin·Remap·Clear까지 유효하다.
    Span<const ObjectHandle> Targets() const noexcept {
        return targets_.View();
    }

    // handle이 강한 import인지다(고정하지 못했거나 놓은 것도 센다).
    bool Has(ObjectHandle handle) const noexcept;

    // 대상과 고정을 모두 버린다.
    void Clear() noexcept;

private:
    // targets_ 가운데 history(null이면 거르지 않는다)가 덮지 않는 것을 고정한다(null은 건너뛴다).
    void PinTargets(ObjectRegistry& registry, const ObjectAccessContext& access,
                    const TransactionHistory* history, ObjectHandle root) noexcept;

    Array<ObjectHandle> targets_;
    Array<RootRef<Object>> pins_;
};

} // namespace rocks::editor::detail
