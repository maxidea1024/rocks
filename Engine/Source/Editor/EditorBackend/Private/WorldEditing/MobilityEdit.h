#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <Object/EditChange.h>
#include <Object/PropertyPath.h>
#include <World/SceneComponent.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::editor {

class EditDocument;
class WorldDocument;

namespace detail {

// SetProperty가 컴포넌트의 Mobility를 쓸 때의 일이다(Docs/Design/WorldEditing.ko.md 3.1절 6항 — UE
// USceneComponent::PostEditChangeProperty의 UpdateAttachedMobility). 부모는 자식보다 더 움직일 수
// 없으므로 대상의 조상과 자손도 함께 바꾼다:
//   Movable — 자손을 모두 Movable로.
//   Stationary — Static인 자손을 Stationary로(스태틱 메시는 Movable로), Movable인 조상을
//   Stationary로(스태틱 메시는 Static으로).
//   Static — 조상을 모두 Static으로. 물리 시뮬레이션은 끈다. Static이 될 수 없는 조상
//   (CanHaveStaticMobility)을 만나면 그 바로 아래에서 월드 자리를 지켜 뗀다.
// 값이 이미 같은 대상은 아무 일도 하지 않는다.
//
// UE와 다른 것: 스태틱 메시가 아닌 Movable 조상도 Stationary로 바꾼다(UE는 바꾸지 않고 세기만
// 한다). 스태틱 메시 때문에 달라진 값은 그 위와 아래에도 이어 맞춘다(UE는 처음 값으로만 맞춰 규칙에
// 어긋난 계층이 남는다). Static이 될 수 없는 조상은 바로 위가 아니어도 본다.
//
// 명령 안에서만 쓴다. Prepare가 바꿀 것을 모으고(쓰지 않는다) Apply가 열린 범위 안에서 쓴다.
class MobilityEdit final {
public:
    MobilityEdit(Allocator& allocator, EditDocument& document, EditOrigin origin) noexcept;

    MobilityEdit(const MobilityEdit&) = delete;
    MobilityEdit& operator=(const MobilityEdit&) = delete;

    // path가 World 문서의 mobility면 바꿀 것을 모으고 편집할 수 있는지 본다. 다른 path면 아무것도
    // 하지 않고 참이다(IsActive가 거짓). 거짓이면 result가 거부나 실패다.
    bool Prepare(Span<const ObjectHandle> targets, PropertyPath path, const FieldValue& value,
                 CommandResult& result) noexcept;

    bool IsActive() const noexcept {
        return world_ != nullptr;
    }

    // 모은 것을 쓴다. 결과와 함께 바뀐 것을 result에 채운다.
    void Apply(PropertyPath path, const FieldValue& value, CommandResult& result) noexcept;

private:
    // 뗄 컴포넌트와 지금 부모다.
    struct DetachEntry {
        ObjectHandle child{};
        ObjectHandle parent{};
    };

    // 컴포넌트 하나에서 계획에 드는 것이다.
    struct Facts {
        ObjectHandle parent{};
        ComponentMobility mobility = ComponentMobility::Static;
        bool staticMesh = false;
        bool canBeStatic = true;
    };

    Result<void> Collect(Span<const ObjectHandle> targets, ComponentMobility mobility) noexcept;
    Result<void> MatchAncestors(ObjectHandle target, ComponentMobility mobility) noexcept;
    Result<void> MatchDescendants(ObjectHandle target, ComponentMobility mobility) noexcept;
    // component의 사실이다. mobility는 계획한 값이 있으면 그것이다. 오류: World::With의 것.
    Result<Facts> Read(ObjectHandle component) const noexcept;
    Result<void> Plan(ObjectHandle component, ComponentMobility mobility) noexcept;
    Result<void> StopSimulation(ObjectHandle component) noexcept;
    // 뗀 뒤 그 Actor의 폴더를 옛 부모의 것으로 맞춘다.
    Result<void> Detach(const DetachEntry& entry) noexcept;

    Allocator& allocator_;
    EditDocument& document_;
    EditOrigin origin_;
    WorldDocument* worldDocument_ = nullptr;
    World* world_ = nullptr;
    // 바꿀 컴포넌트와 새 값이다(같은 색인). 앞의 targetCount_개가 명령의 대상이다.
    Array<ObjectHandle> components_;
    Array<ComponentMobility> values_;
    // 물리 시뮬레이션을 끌 조상이다.
    Array<ObjectHandle> simulating_;
    Array<DetachEntry> detaching_;
    usize targetCount_ = 0;
};

} // namespace detail

} // namespace rocks::editor
