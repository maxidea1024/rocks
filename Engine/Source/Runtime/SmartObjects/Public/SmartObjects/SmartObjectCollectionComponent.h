#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <SmartObjects/SmartObjectCollectionEntry.h>
#include <SmartObjects/SmartObjectTemplate.h>
#include <World/Component.h>

namespace rocks {

class SmartObjectSubsystem;
struct ComponentAssetReady;

// 모음의 목록을 가지고 World의 SmartObjectSubsystem에 등록한다(Docs/Design/SmartObject 7.4절).
// SmartObjectCollection Actor가 가진다. 정의를 모두 로드한 뒤 등록하고, World에서 빠질 때 푼다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Smart Object Collection", Category = "AI")
class ROCKS_SMARTOBJECTS_API SmartObjectCollectionComponent : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit SmartObjectCollectionComponent(Allocator& allocator) noexcept;
    ~SmartObjectCollectionComponent() noexcept override;

    // (entity, 경로) 순서다.
    Span<const SmartObjectCollectionEntry> Entries() const noexcept {
        return entries_.View();
    }

    // 정의를 기다리는지다. 소유 Actor의 시작도 기다린다.
    bool IsLoadPending() const noexcept {
        return !waiting_.IsEmpty();
    }

    bool IsReadyToStart() const noexcept override {
        return !IsLoadPending();
    }

protected:
    Result<void> OnRegister() noexcept override;
    void OnUnregister() noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    // 목록을 다시 모은다. 오류: 객체 접근 오류, 할당 실패. 실패하면 목록은 그대로다.
    Result<void> OnLevelSaving() noexcept override;
#endif

private:
    friend class SmartObjectSubsystem;

    // 게임 World의 subsystem이다. 없으면 nullptr이다(편집 World).
    SmartObjectSubsystem* Subsystem() const noexcept;
    // 서로 다른 정의마다 한 번 요청한다. slot은 그 정의를 쓰는 첫 항목의 번호다.
    void RequestDefinitions() noexcept;
    // asset을 기다리지 않게 하고, 마지막이면 등록한다.
    void FinishLoad(const AssetId& asset) noexcept;
    void RegisterCollection() noexcept;
    static void OnDefinitionReady(const ComponentAssetReady& ready) noexcept;

    ROCKS_PROPERTY(Edit, ReadOnly, Name = "entries", Category = "Smart Object",
                   Help = "Smart objects this collection knows. Saving the level fills the list.")
    Array<SmartObjectCollectionEntry> entries_;

    // 항목마다의 실행 사본이다. 로드하지 못했으면 비었다. 에셋을 다시 저장하면 바로 새 판이고,
    // 등록할 때 읽는다.
    ROCKS_NATIVE() Array<SharedPtr<const SmartObjectTemplate>> definitions_;
    // 로드가 끝나기를 기다리는 정의다.
    ROCKS_NATIVE() HashSet<Guid> waiting_;
    // World에 등록하기 시작해서 풀기 시작할 때까지다.
    ROCKS_NATIVE() bool active_ = false;
};

} // namespace rocks
