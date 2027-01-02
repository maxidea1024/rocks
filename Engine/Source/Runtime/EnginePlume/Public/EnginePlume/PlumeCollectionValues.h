#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>
#include <Object/Object.h>
#include <Plume/PlumeCollectionStore.h>

namespace rocks {

class World;

// World 하나의 매개변수 컬렉션 값이다(Docs/Design/Plume/12-GameplayIntegration/
// 12.12-Pu11a2CollectionRuntime.ko.md 12.12.4절 — UE UNiagaraParameterCollectionInstance의 World
// 사본). World Registry의 transient 객체이고 PlumeCollectionSubsystem이 만든다(World 값·시스템
// override 사본·만든 값). 지금 저장소(Store)에 Set·Get하면 다음 반영(PlumeCollectionSubsystem::
// PublishAll — 프레임 처음)부터 효과가 읽는다.
//
// 사용 예:
//   auto values = collections->WorldValues(windId);
//   if (values) { (void)values.Value()->Store()->SetFloat("Strength", 3.0f); }
//
// 수명: World 값·사본은 subsystem이 Deinitialize까지 쥔다. 만든 값은 쥐는 쪽(컴포넌트 override
// 목록·RootRef)이 정한다. 묶인 인스턴스는 저장소를 SharedPtr로 따로 쥐므로 값 객체가 먼저 지워져도
// 읽는 byte는 살아 있다. 스레드: World 게임 스레드 전용이다. 저장·복제되지 않는다.
ROCKS_CLASS(ScriptType)
class ROCKS_ENGINEPLUME_API PlumeCollectionValues final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeCollectionValues(Allocator& allocator) noexcept;
    ~PlumeCollectionValues() noexcept;

    // 컬렉션 자산 id다.
    AssetId Collection() const noexcept {
        return collection_;
    }

    // 값을 채운 인스턴스 자산 id다(World 값·seed 없는 만든 값이면 빈 id — 기본 인스턴스를 입혔다).
    AssetId Seed() const noexcept {
        return seed_;
    }

    // 만든 World다(다른 World의 값을 override로 받지 않는다).
    const World* OwnerWorld() const noexcept {
        return world_;
    }

    // 지금 저장소다(자산 변경으로 바뀔 수 있다 — 12.12.8절). 만든 뒤에는 늘 있다.
    const SharedPtr<PlumeCollectionStore>& Store() const noexcept {
        return store_;
    }

private:
    friend class PlumeCollectionSubsystem;

    ROCKS_NATIVE() SharedPtr<PlumeCollectionStore> store_;
    ROCKS_NATIVE() AssetId collection_{};
    ROCKS_NATIVE() AssetId seed_{};
    ROCKS_NATIVE() World* world_ = nullptr;
};

} // namespace rocks
