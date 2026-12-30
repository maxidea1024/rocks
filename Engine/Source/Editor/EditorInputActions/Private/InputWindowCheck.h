#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <InputActions/InputKey.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <UiCore/Element.h>

namespace rocks::input {

struct InputBinding;

} // namespace rocks::input

namespace rocks::editor {

class EditCommands;
class EditDocument;
class EditorAssetSession;
class InputContextLayout;
class InputKeyBox;
class InputMappingRow;
struct PanelSelfCheckContext;

// 검사할 창의 것이다. 포인터는 검사하는 동안 산다.
struct InputWindowCheckArgs {
    Allocator* allocator = nullptr;
    EditorAssetSession* assets = nullptr;
    EditDocument* document = nullptr;
    EditCommands* commands = nullptr;
    ObjectHandle object{};
    // 입력 컨텍스트 창의 매핑 배치다. 다른 창이면 null이다.
    InputContextLayout* layout = nullptr;
};

// 열린 입력 에셋 창의 self-test다(Docs/Design/InputActions 9.10절 IA6c7). 액션과 진동은 규칙과 커브
// 칸을 채워 화면을 남긴다. 컨텍스트는 매핑을 채우고, 실제 포인터와 키로 끌어 옮기기, 키 메뉴,
// 듣기, 지우기를 보고 액션을 고르는 칸을 펼쳐 본다. 에셋을 고치므로 self-test가 만든 프로젝트에서만
// 돈다. 진동은 재생하지 않는다. UI 스레드 전용이다.
//
// 사용 예(AssetEditorDesc::selfCheck):
//   return InputWindowCheck(content, args, context).Run();
class InputWindowCheck final {
public:
    InputWindowCheck(ui::Element& content, const InputWindowCheckArgs& args,
                     const PanelSelfCheckContext& context) noexcept;

    // 실패마다 Error를 남기고 거짓이다. 사용자의 프로젝트이거나 그릴 수 없으면 보지 않고 참이다.
    bool Run() noexcept;

private:
    bool Expect(bool condition, StringView what) noexcept;
    bool Draw() noexcept;
    void Capture(StringView fileName) noexcept;
    void ExpandAll() noexcept;
    // 펼친 줄 가운데 필드 이름이 field인 첫 줄로 스크롤해 그 칸에 Box가 있는지 본다. 화면 밖의 줄은
    // 만들어지지 않으므로 창 높이에 기대지 않으려면 줄마다 부른다.
    template <class Box>
    bool ShowsBox(StringView field) noexcept;

    void CheckAction() noexcept;
    void CheckHaptic() noexcept;
    void CheckContext() noexcept;
    // 매핑 셋과 프로필 하나를 채운다.
    bool FillContext(AssetId first, AssetId second) noexcept;
    void CheckKeyDrag() noexcept;
    void CheckGroupDrag() noexcept;
    void CheckKeyMenu() noexcept;
    void CheckListening() noexcept;
    void CheckRemove() noexcept;
    // 매핑의 줄을 모두 펼친다. 끌 줄이 화면 밖으로 밀리므로 마지막에 본다.
    void CheckChord() noexcept;

    // 검사에 쓸 액션이다. 없으면 만든다. 실패하면 null이다.
    AssetId FindOrMakeAction(StringView path) noexcept;
    Span<const input::InputBinding> Bindings() const noexcept;
    bool KeyIs(uint32 index, input::InputKey key) const noexcept;
    // 기본 목록의 줄이다. 화면에 없으면 null이다.
    InputMappingRow* FindRow(bool isGroup, uint32 position, const Guid& action) const noexcept;
    InputKeyBox* FindKeyBox(uint32 position, const Guid& action) const noexcept;
    bool Route(ui::PointerEventType type, Vec2 at) noexcept;
    bool Click(const ui::Element& element) noexcept;
    // moved의 손잡이를 onto의 아래나 위 절반에 끌어다 놓는다. fileName이 있으면 놓기 전에 찍는다.
    bool Drag(const InputMappingRow& moved, const InputMappingRow& onto, bool isBelow,
              StringView fileName) noexcept;

    ui::Element& content_;
    const InputWindowCheckArgs& args_;
    const PanelSelfCheckContext& context_;
    Guid first_;
    Guid second_;
    bool passed_ = true;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
