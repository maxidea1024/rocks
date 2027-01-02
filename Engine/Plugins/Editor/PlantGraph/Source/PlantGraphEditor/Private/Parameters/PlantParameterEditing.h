#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Localization/Loc.h>
#include <Object/ObjectHandle.h>
#include <PlantGraph/Parameters/PlantGraphParameter.h>

namespace rocks {

class EditorPackageSet;
class PlantGraph;

} // namespace rocks

namespace rocks::editor {

class EditCommands;
class EditDocument;

} // namespace rocks::editor

namespace rocks::plant {

// 식물 그래프 에셋이 밖으로 낸 값을 읽고 고친다(Docs/Design/Foliage 21.9절). 고치는 일마다
// 되돌리기 하나다. 소유 스레드 전용이다.
//
// 사용 예:
//   editing.Connect({.packages = &packages, .commands = &commands, .document = &document,
//                    .graph = graph});
//   (void)editing.Change(RemoveTitle, Edit::CreateLambda([&](PlantGraph& graph) noexcept {...}));
//   if (editing.Poll() == PlantParameterEditing::Seen::Rows) { ... }   // 프레임마다
class PlantParameterEditing final {
public:
    // 목록에서 바뀐 것이다. Rows는 값의 수, 이름, 범위, 넣을 곳처럼 보이는 줄이 달라지는 것이다.
    enum class Seen : uint8 {
        Nothing,
        Values,
        Rows
    };

    // 가리키는 것은 Release까지 산다.
    struct Args {
        EditorPackageSet* packages = nullptr;
        editor::EditCommands* commands = nullptr;
        editor::EditDocument* document = nullptr;
        ObjectHandle graph{};
    };

    using Reader = Delegate<Result<void>(Span<const PlantGraphParameter>)>;
    // 바뀌었는지를 돌려준다. graph의 parameters만 바꾼다.
    using Edit = Delegate<Result<bool>(PlantGraph& graph)>;

    void Connect(const Args& args) noexcept;
    void Release() noexcept;

    bool CanEdit() const noexcept;

    // 값의 목록을 reader에게 보인다. 부르는 동안만 유효하다. 오류: 놓은 뒤 NotReady, 읽기의 오류,
    // reader의 오류.
    Result<void> Read(const Reader& reader) const noexcept;

    // 목록을 고친다. 오류: 놓은 뒤 NotReady, 읽기 전용 PermissionDenied, edit의 오류. 거절은
    // Warning을 남긴다.
    Result<void> Change(const TextLiteral& title, const Edit& edit) noexcept;

    // removeNodes가 지운 노드로 가는 넣을 곳을 같은 되돌리기 단위에서 함께 지운다. 넣을 곳이 하나도
    // 없으면 아무 일도 하지 않고 거짓이다.
    bool RemoveNodes(const Delegate<void()>& removeNodes) noexcept;

    // 앞의 Poll 뒤로 바뀐 것이다. 되돌리기와 다시 하기도 안다.
    Seen Poll() noexcept;
    // Poll이 읽을 것이 있는지다.
    bool NeedsPoll() const noexcept;

private:
    Args args_{};
    uint64 seenRevision_ = 0;
    ContentHash seenRows_{};
    ContentHash seenValues_{};
};

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
