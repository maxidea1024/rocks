#pragma once

#include "GivenKit.h"

#include <Abilities/AbilityKitOptions.h>
#include <Abilities/AbilityRemoval.h>
#include <Abilities/AbilityTemplateLease.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <World/WorldTypes.h>

namespace rocks {

class AbilityTemplateSet;

namespace detail {

class AbilitySystemState;

// 컴포넌트가 받은 AbilityKit들이다(Docs/Design/Abilities 11.2.1절). 무엇을 줬는지 기억했다가 뺄 때
// 그것만 거둔다.
class AbilityKitList {
public:
    AbilityKitList(AbilitySystemState& owner, Allocator& allocator) noexcept;

    AbilityKitList(const AbilityKitList&) = delete;
    AbilityKitList& operator=(const AbilityKitList&) = delete;

    // 지금 주고 뺄 수 있는지다. 오류: 닫혔거나 효과를 쓰지 못하는 World면 NotReady, 태그 사전이
    // 없으면 Unsupported, 묶음의 hook이나 계산 안이거나 저장한 상태로 바꾸는 가운데면 Busy.
    Result<void> CheckUse() const noexcept;

    // AbilityKit을 받는다. 사본은 lease나 templates 가운데 하나로 준다. lease면 다 읽을 때까지
    // 기다린다. 이미 있는 사본이면 이 안에서 모두 준다. 컴포넌트가 깨어나기 전이면 GiveWaiting까지
    // 기다린다. 게임 코드를 부른다. 반환: 번호. 오류: CheckUse의 것, 할당 실패.
    Result<uint64> Give(AssetId asset, AbilityTemplateLease&& lease,
                        const SharedPtr<const AbilityTemplateSet>& templates,
                        const AbilityKitOptions& options) noexcept;

    // 컴포넌트가 깨어나 자기 수치 묶음을 붙였다. 기다리던 것을 받은 순서대로 준다. 게임 코드를
    // 부른다.
    void GiveWaiting() noexcept;

    // 게임 코드를 부른다. 오류: CheckUse의 것, 없는 번호면 NotFound.
    Result<void> Remove(uint64 serial, AbilityRemoval how) noexcept;

    // 빼지 않은 것이다. 없으면 null이다.
    const GivenKit* Find(uint64 serial) const noexcept;

    // 받은 순서다.
    Span<const SharedPtr<GivenKit>> Kits() const noexcept {
        return kits_.View();
    }

    // 주거나 거두는 가운데인지다. 그동안에는 준 것과 기억한 것이 어긋나 있다.
    bool IsChanging() const noexcept {
        return changing_ != 0;
    }

    // --- 복구(10.3절) ---

    // 복구할 것의 새 번호다.
    uint64 TakeSerial() noexcept {
        return ++lastSerial_;
    }

    // 목록을 kits로 바꾼다. 앞의 것만 가졌던 수치 묶음은 뗀다. 앞의 것이 준 효과와 능력은 부르는
    // 쪽이 이미 뺐다. kits에 그대로 든 것은 남고 효과와 능력을 다시 받을 때까지 기다린다. 할당하지
    // 않는다.
    void Replace(Array<SharedPtr<GivenKit>>&& kits) noexcept;

    // 복구한 kit의 일을 마친다. 그 사이 게임 코드가 뺐으면 거두고, 저장할 때 읽고 있던 것이나
    // 복구하는 동안 남은 것이면 모두 준다. 아직 읽고 있는 것은 그대로 둔다. 게임 코드를 부른다.
    // 반환: 메모리가 모자라 주지 못했으면 거짓이다.
    bool FinishRestored(const SharedPtr<GivenKit>& kit) noexcept;

    // 수치 묶음 object를 가진 것이다. 거두기로 한 것은 보지 않는다. 없으면 null이다.
    const GivenKit* FindHolder(ObjectHandle object) const noexcept;

    // kit의 수치 묶음 set을 붙이지 못했음을 알린다.
    void ReportSet(const GivenKit& kit, TypeId set, ErrorCode error) const noexcept;

    uint32 RemapHandles(ActorRegenerationRemap remap, void* user) noexcept;

    // 컴포넌트가 World를 떠난다. 준 것은 컴포넌트와 함께 사라진다.
    void Close() noexcept;

private:
    // 주거나 거두는 동안이다.
    class [[nodiscard]] Changing {
    public:
        explicit Changing(AbilityKitList& list) noexcept : list_(list) {
            ++list_.changing_;
        }

        ~Changing() {
            --list_.changing_;
        }

        Changing(const Changing&) = delete;
        Changing& operator=(const Changing&) = delete;

    private:
        AbilityKitList& list_;
    };

    void OnRead(const SharedPtr<GivenKit>& kit, ErrorCode error) noexcept;
    // 읽은 것을 모두 준다. 반환: 메모리가 모자라 하나도 주지 못했으면 거짓이고 kit은 목록에서
    // 빠진다.
    bool GiveItems(const SharedPtr<GivenKit>& kit) noexcept;
    // kit이 object를 가졌거나 지금 붙이고 있는지다.
    bool Holds(const GivenKit& kit, ObjectHandle object) const noexcept;
    // object를 준 AbilityKit이 있는지다. 거두기로 했지만 아직 떼지 않은 것도 본다. 없으면
    // 컴포넌트가 스스로 가진 묶음이다.
    bool IsFromKit(ObjectHandle object) const noexcept;
    void GiveSets(GivenKit& kit) noexcept;
    void GiveSet(GivenKit& kit, const AbilityKitTemplate::Set& set) noexcept;
    void GiveEffects(GivenKit& kit) noexcept;
    // 더 주지 말아야 하는지다. 준 것이 부른 게임 코드가 kit을 빼거나 컴포넌트를 없앨 수 있다.
    bool IsStopped(const GivenKit& kit) const noexcept;
    // 준 것을 모두 거둔다. kit은 이미 목록에 없다.
    void TakeBack(GivenKit& kit) noexcept;
    // kit이 가진 수치 묶음 가운데 다른 것이 갖지 않은 것을 뗀다.
    void ReleaseSets(const GivenKit& kit) noexcept;
    // 거두기로 한 것들에서 뺀다. 다 거두었다.
    void ForgetLeaving(const GivenKit& kit) noexcept;
    // 목록에서 뺀다.
    void Drop(const GivenKit& kit) noexcept;
    void Report(const GivenKit& kit, ErrorCode error) const noexcept;

    AbilitySystemState& owner_;
    Allocator* allocator_;
    Array<SharedPtr<GivenKit>> kits_;
    // 거두기로 했지만 아직 다 거두지 않은 것들이다. nextLeaving으로 잇는다. 할당하지 않는다.
    SharedPtr<GivenKit> leaving_{};
    uint64 lastSerial_ = 0;
    // 주거나 거두는 부르기의 깊이다.
    uint32 changing_ = 0;
    // 컴포넌트가 깨어나 자기 수치 묶음을 붙였다.
    bool awake_ = false;
    bool closed_ = false;
};

} // namespace detail
} // namespace rocks
