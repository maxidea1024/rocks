#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Localization/Loc.h>
#include <Object/ObjectHandle.h>
#include <Object/SoftObjectRef.h>
#include <PlantGraph/Parameters/PlantParameterOverride.h>
#include <PlantGraphExport/PlantPackageState.h>

namespace rocks {

class EditorPackageSet;
class PlantGraph;
class PlantGraphInstance;

} // namespace rocks

namespace rocks::editor {

class EditCommands;
class EditDocument;

} // namespace rocks::editor

namespace rocks::plant {

// 식물 그래프 인스턴스의 값을 읽고 고친다(Docs/Design/Foliage 21.9절). 그래프의 패키지를 열어 지금
// 내용을 읽는다. 저장하지 않은 편집도 보인다. 고치는 일마다 되돌리기 하나이고, 끌기도 하나다. 소유
// 스레드 전용이다.
//
// 사용 예:
//   editing.Connect({.packages = &packages, .commands = &commands, .document = &document,
//                    .instance = instance});
//   (void)editing.SetNumber(id, PlantParameterType::Number, 250.0);
//   if (editing.Poll() == PlantInstanceEditing::Seen::Rows) { ... }   // 프레임마다
class PlantInstanceEditing final {
public:
    // 바뀐 것이다. Rows는 그래프나 값의 목록처럼 보이는 줄이 달라지는 것이다.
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
        ObjectHandle instance{};
    };

    // 그래프를 정하지 않았거나 열지 못했으면 graph는 null이다.
    using Reader =
        Delegate<Result<void>(const PlantGraph* graph, const PlantGraphInstance& instance)>;

    explicit PlantInstanceEditing(Allocator& allocator) noexcept;

    void Connect(const Args& args) noexcept;
    // 끌던 값은 되돌린다. 문서가 열려 있는 동안 부른다. 두 번 불러도 된다.
    void Release() noexcept;

    bool CanEdit() const noexcept;

    // 부르는 동안만 유효하다. 안에서 에셋을 열지 않는다. 오류: 놓은 뒤 NotReady, 읽기의 오류,
    // reader의 오류.
    Result<void> Read(const Reader& reader) const noexcept;

    // 인스턴스가 가리키는 그래프다. 정하지 않았으면 null이다.
    AssetId Graph() const noexcept {
        return graph_.asset;
    }

    // 그래프를 열지 못한 까닭이다. 열었거나 정하지 않았으면 None이다.
    ErrorCode GraphError() const noexcept {
        return graphError_;
    }

    // id의 값을 적는다. 그래프의 기본값과 같아도 적는다. 끄는 동안에는 되돌리기를 늘리지 않는다.
    // 오류: 놓은 뒤 NotReady, 읽기 전용 PermissionDenied, 할당 실패. 거절은 Warning을 남긴다.
    Result<void> SetNumber(const Guid& id, PlantParameterType type, double number) noexcept;
    Result<void> SetObject(const Guid& id, PlantParameterType type, AssetId asset) noexcept;
    // id의 값을 지워 그래프의 기본값을 쓰게 한다. 없으면 아무 일도 없다. 오류는 SetNumber와 같다.
    Result<void> Remove(const Guid& id, const TextLiteral& title) noexcept;

    // 숫자 끌기다. 끄는 동안 SetNumber가 값을 바꾸고, EndDrag까지가 되돌리기 하나다. 이미 끄는
    // 중이면 앞의 것을 끝낸다. number는 지금 보이는 값이다.
    void BeginDrag(const Guid& id, PlantParameterType type, double number) noexcept;
    void EndDrag(double number) noexcept;
    // 끌기 전으로 되돌린다.
    void CancelDrag() noexcept;
    bool IsDragging() const noexcept {
        return drag_ != 0;
    }

    // 앞의 Poll 뒤로 바뀐 것이다. 필요하면 그래프의 패키지를 연다.
    Seen Poll() noexcept;
    bool NeedsPoll() const noexcept;
    // 그래프를 열지 못했으면 다음 Poll에서 다시 연다.
    void RetryGraph() noexcept;

private:
    using Edit = Delegate<Result<bool>(PlantGraphInstance& instance)>;

    Result<void> Change(const TextLiteral& title, const Edit& edit) noexcept;
    Result<void> Put(const PlantParameterOverride& value, const TextLiteral& title) noexcept;
    Result<void> StartDrag(const Guid& id, PlantParameterType type, double number) noexcept;
    // 바깥 범위를 닫는다. 거짓이면 되돌린다.
    void FinishDrag(bool isKept) noexcept;
    Result<void> OpenGraph() noexcept;

    Allocator& allocator_;
    Args args_{};
    SoftObjectRef<PlantGraph> graph_;
    ObjectHandle graphObject_{};
    // 읽은 때의 그래프 패키지다.
    PlantPackageState graphState_{};
    ErrorCode graphError_ = ErrorCode::None;
    // 끌기의 바깥 범위다. 끄는 중이 아니면 0이다.
    uint64 drag_ = 0;
    bool isInteractive_ = false;
    uint64 seenRevision_ = 0;
    bool isStale_ = false;
    ContentHash seenRows_{};
    ContentHash seenValues_{};
};

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
