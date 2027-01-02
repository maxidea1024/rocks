#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>
#include <Object/Object.h>
#include <Object/SoftObjectRef.h>
#include <Plume/PlumeCollectionStore.h>
#include <Plume/PlumeParameterCollection.h>

namespace rocks {

class World;

// World 하나의 매개변수 컬렉션 값이다(Docs/Design/Plume/12-GameplayIntegration/
// 12.12-Pu11a2CollectionRuntime.ko.md 12.12.4절 — UE UNiagaraParameterCollectionInstance의 World
// 사본). World Registry의 transient 객체이고 PlumeCollectionSubsystem이 만든다(World 값·시스템
// override 사본·만든 값). 지금 저장소(Store)에 Set·Get하면 다음 반영(PlumeCollectionSubsystem::
// PublishAll — 프레임 처음)부터 효과가 읽는다.
//
// 사용 예:
//   (C++) world.With<PlumeCollectionValues>(handle, [](PlumeCollectionValues& wind) noexcept {
//             return wind.Store()->SetFloat("Strength", 3.0f);
//         });
//   (Sparks) let wind = World.System<PlumeCollectionSystem>().Values(windCollection);
//            _ = wind?.SetFloat("Strength", 3.0);
//
// 이름은 저장소 Find 규칙이다("Strength" 또는 "NPC.Wind.Strength", 대소문자 무시). Sparks Set은
// 되면 참, Get은 값이다. 없는 이름·타입 다름은 거짓·없음이고 Warning은 이름마다 한 번이다(PUD537).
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

    // --- Sparks(12.12.9절 — UE 블루프린트 목록 + position) ---
    ROCKS_FUNCTION(ScriptCallable) bool SetBool(StringView name, bool value) noexcept;
    ROCKS_FUNCTION(ScriptCallable) bool SetFloat(StringView name, float value) noexcept;
    ROCKS_FUNCTION(ScriptCallable) bool SetInt(StringView name, int32 value) noexcept;
    ROCKS_FUNCTION(ScriptCallable) bool SetVec2(StringView name, Vec2 value) noexcept;
    ROCKS_FUNCTION(ScriptCallable) bool SetVec3(StringView name, Vec3 value) noexcept;
    ROCKS_FUNCTION(ScriptCallable) bool SetVec4(StringView name, Vec4 value) noexcept;
    ROCKS_FUNCTION(ScriptCallable) bool SetColor(StringView name, LinearColor value) noexcept;
    ROCKS_FUNCTION(ScriptCallable) bool SetQuat(StringView name, Quat value) noexcept;
    // World cm 원값이다(읽는 효과가 자기 tile 원점으로 푼다 — PUD541).
    ROCKS_FUNCTION(ScriptCallable) bool SetPosition(StringView name, Vec3d value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure) Optional<bool> GetBool(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure) Optional<float> GetFloat(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure) Optional<int32> GetInt(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure) Optional<Vec2> GetVec2(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure) Optional<Vec3> GetVec3(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure) Optional<Vec4> GetVec4(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure)
    Optional<LinearColor> GetColor(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure) Optional<Quat> GetQuat(StringView name) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure)
    Optional<Vec3d> GetPosition(StringView name) const noexcept;
    // 컬렉션 자산 참조다.
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "Collection")
    SoftObjectRef<PlumeParameterCollection> CollectionAsset() const noexcept;

private:
    friend class PlumeCollectionSubsystem;

    ROCKS_NATIVE() SharedPtr<PlumeCollectionStore> store_;
    ROCKS_NATIVE() AssetId collection_ {};
    ROCKS_NATIVE() AssetId seed_ {};
    ROCKS_NATIVE() World* world_ = nullptr;
    ROCKS_NATIVE() Allocator* allocator_ = nullptr;
};

} // namespace rocks
