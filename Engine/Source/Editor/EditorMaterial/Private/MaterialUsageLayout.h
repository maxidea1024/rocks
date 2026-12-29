#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/CheckState.h>

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

class EditCommands;
class EditDocument;
class InspectorLayoutBuilder;
struct MaterialUsage;

// 머티리얼 Details의 Usage 분류다(Docs/Design/MaterialEditor 7.6절 MED121): 정점 입력 이름의 배열을
// 사용 대상마다 체크 상자 한 줄로 바꾼다. 창이 쥐고 세부 보기의 instanceLayouts에 건다. document와
// commands는 Release까지 산다.
//
// 사용 예:
//   auto usages = SharedPtr<MaterialUsageLayout>::TryMake(allocator, *document, *commands,
//   material); layouts_[0] = {.type = ObjectTypeIdOf<Material>(),
//                  .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateRaw(
//                      usages.Value().Get(), &MaterialUsageLayout::Build)};
//   ...
//   usages->Release();   // 문서를 놓기 전에
class MaterialUsageLayout final : public EnableSharedFromThis<MaterialUsageLayout> {
public:
    MaterialUsageLayout(EditDocument& document, EditCommands& commands,
                        ObjectHandle material) noexcept;

    MaterialUsageLayout(const MaterialUsageLayout&) = delete;
    MaterialUsageLayout& operator=(const MaterialUsageLayout&) = delete;

    // usage 필드의 행을 숨기고 체크 줄을 넣는다. 오류: 머티리얼을 읽지 못한 오류, 배치 기록의 오류.
    Result<void> Build(InspectorLayoutBuilder& layout) noexcept;

    // 문서에서 손을 뗀다. 남은 줄은 값을 읽지도 쓰지도 않는다.
    void Release() noexcept;

    // 사용 대상이 켜졌는지다. 읽지 못하면 Indeterminate다.
    ui::CheckState StateOf(Name vertexInput) const noexcept;

    // UI 머티리얼인지다. 그러면 Static Mesh 줄만 보인다.
    bool IsUserInterface() const noexcept;

    // 사용 대상을 켜거나 끈다(undo 하나). 이미 그 상태면 아무 일도 없다. title은 undo의 이름이다.
    // 거절되면 Warning을 남기고 오류를 돌려준다.
    Result<void> SetUsed(Name vertexInput, bool isUsed, StringView title) noexcept;

private:
    // 줄 하나를 더한다. usage가 null이면 이름을 그대로 보인다.
    Result<void> AddRow(InspectorLayoutBuilder& layout, Name vertexInput,
                        const MaterialUsage* usage) noexcept;
    Result<SharedPtr<ui::Element>> MakeCell(Allocator& allocator, Name vertexInput) noexcept;
    // 머티리얼 창에서 켜고 끌 때의 undo 이름은 줄 이름에서 온다.
    Result<void> SetUsed(Name vertexInput, bool isUsed) noexcept;
    // 새 머티리얼의 값과 다른지다.
    bool Differs(Name vertexInput) const noexcept;
    void Copy(Name vertexInput) const noexcept;
    void Paste(Name vertexInput) noexcept;

    EditDocument* document_;
    EditCommands* commands_;
    ObjectHandle material_;
    // 새 머티리얼에서 켜져 있는 하나다(Static Mesh).
    Name defaultInput_{};
    ui::Platform platform_{};
};

} // namespace rocks::editor
