#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>
#include <World/SceneComponent.h>

namespace rocks {

class LineBatcher;

namespace detail {
class SmartObjectDrawSource;
} // namespace detail

// 같은 Actor의 SmartObjectComponent마다 정의의 자리를 그린다(Docs/Design/SmartObject 8.3절, UE
// USmartObjectRenderingComponent). 자리의 모양은 SmartObjectSlotDefinition의 debug 필드다. Smart
// Object가 되는 Actor에 붙여 두면 레벨 에디터에서 자리가 어디에 놓였는지 보인다. 편집기 전용이라
// 쿠킹한 레벨에는 없다.
//
// 사용 예(벤치 prefab을 만드는 도구):
//   auto draw = world.AddComponent<SmartObjectDrawComponent>(bench);
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(EditorOnly, DisplayName = "Smart Object Draw", Category = "AI")
class ROCKS_SMARTOBJECTS_API SmartObjectDrawComponent : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit SmartObjectDrawComponent(Allocator& allocator) noexcept;
    ~SmartObjectDrawComponent() noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Smart Object",
                   Help = "Draw in the level editor only while the owning actor is selected.")
    bool drawOnlyWhenSelected = true;

protected:
    Result<void> OnRegister() noexcept override;
    void OnUnregister() noexcept override;

private:
    static void Draw(World& world, ObjectHandle component, LineBatcher& out) noexcept;

    ROCKS_NATIVE() Allocator* allocator_ = nullptr;
    ROCKS_NATIVE() UniquePtr<detail::SmartObjectDrawSource> source_;
};

} // namespace rocks
