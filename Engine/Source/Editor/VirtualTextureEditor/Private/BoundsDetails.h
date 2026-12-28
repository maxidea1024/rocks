#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Object/ObjectHandle.h>

#include "BoundsAction.h"

namespace rocks {

class Allocator;
class ObjectRegistry;

namespace ui {

class StackPanel;

} // namespace ui

} // namespace rocks

namespace rocks::editor {

class EditorNotifications;
class EditorWorldServices;
class InspectorClassLayouts;

// 범위를 옮기는 버튼들의 Inspector 배치다(Docs/Design/VirtualTexture 9.1.1절). 가상 텍스처 볼륨에
// Set Bounds를, BoundsCopyComponent에 Copy Rotation과 Copy Bounds를 더한다. Copy Bounds 옆에는 옮길
// 축을 고르는 X, Y, Z 체크 상자가 있다. 고른 것 모두에 실행 취소 한 단계로 하고, 하지 못한 까닭을
// 알림과 로그로 남긴다.
//
// 편집 World 밖의 객체(prefab 원형 등)는 옮길 것이 없으므로 버튼이 없고, 축은 보통의 행으로 보인다.
//
// 사용 예(모듈의 Startup과 Shutdown):
//   details_ = SharedPtr<BoundsDetails>::TryMake(allocator, allocator, shell->WorldServices(),
//                                                shell->Notifications()).Value();
//   (void)details_->Register(inspector->ClassLayouts());
//   ...
//   details_->Unregister();
//
// 수명: services, notifications, 등록부는 Unregister까지 산다. 행은 이 객체를 약하게 잡으므로
// 보기가 더 오래 살아도 된다. UI 스레드 전용이다.
class BoundsDetails final : public EnableSharedFromThis<BoundsDetails> {
public:
    BoundsDetails(Allocator& allocator, EditorWorldServices& services,
                  EditorNotifications& notifications) noexcept
        : allocator_(allocator), services_(services), notifications_(notifications) {
    }

    ~BoundsDetails() {
        Unregister();
    }

    BoundsDetails(const BoundsDetails&) = delete;
    BoundsDetails& operator=(const BoundsDetails&) = delete;

    // 두 클래스의 배치를 layouts에 등록한다. 오류: InspectorClassLayouts::Register의 것. 실패하면
    // 아무것도 등록하지 않은 상태다.
    Result<void> Register(InspectorClassLayouts& layouts) noexcept;
    // 등록하지 않았으면 아무 일도 없다.
    void Unregister() noexcept;

private:
    using Targets = SharedPtr<Array<ObjectHandle>>;
    // 값 칸에서 버튼 옆에 놓을 것을 더한다.
    using AddExtras = Delegate<Result<void>(Allocator&, ui::StackPanel&)>;

    Result<void> LayoutVolume(InspectorLayoutBuilder& layout) noexcept;
    Result<void> LayoutCopy(InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddButton(InspectorLayoutBuilder& layout, const Targets& targets,
                           StringView category, StringView tag, BoundsAction action,
                           AddExtras&& extras) noexcept;
    // Copy Bounds 옆의 체크 상자 셋이다.
    Result<AddExtras> MakeAxisChecks(const InspectorLayoutBuilder& layout,
                                     const Targets& targets) noexcept;

    // registry가 열린 편집 World의 것인지다.
    bool IsOpen(const ObjectRegistry& registry) const noexcept;
    bool CanPress(const ObjectRegistry& registry, BoundsAction action,
                  Span<const ObjectHandle> targets) const noexcept;
    void Press(const ObjectRegistry& registry, BoundsAction action,
               Span<const ObjectHandle> targets) noexcept;

    Allocator& allocator_;
    EditorWorldServices& services_;
    EditorNotifications& notifications_;
    InspectorClassLayouts* layouts_ = nullptr;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
