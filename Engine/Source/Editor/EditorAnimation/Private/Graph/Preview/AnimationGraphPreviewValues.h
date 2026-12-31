#pragma once

#include "AnimationGraphHeldLayer.h"
#include "AnimationGraphLayerPlace.h"
#include "AnimationGraphPlayedCall.h"

#include <AnimationGraph/AnimationCallSettings.h>
#include <AnimationGraph/AnimationGraphValue.h>
#include <AnimationGraph/AnimationValueType.h>
#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>

namespace rocks {

class NamePool;
struct AnimationGraphParameterValue;

} // namespace rocks

namespace rocks::editor {

// 미리 보기에서 사용자가 준 파라미터 값의 주인이다(Docs/Design/AnimationGraph 23.6, 23.7절). 값은
// 파라미터의 것이다. 이름을 바꾸면 따라가고, 문서에서 사라져도 창을 닫을 때까지 남는다. 그래서
// 메시나 재생할 에셋이 바뀌어도, 지운 파라미터를 되살려도 값이 돌아온다. 이름은 문서의 NamePool
// 것이다.
//
// 묶음은 부르는 노드와 그것이 부르는 그래프다. MainScope는 창의 그래프다. 노드의 이름이 바뀌어도
// 묶음은 같다. Layer 노드에 다른 그래프를 고르면 기본 그래프와 다른 묶음이다(27.4절).
//
// 캐릭터는 문서보다 앞의 판을 재생할 수 있다. 그래서 지금 문서의 이름과 도는 판의 이름을 함께
// 기억하고, 컴포넌트에는 도는 판의 이름으로 준다.
//
// 사용 예:
//   AnimationGraphPreviewValues values(allocator);
//   values.BeginScopes();                                    // 문서가 바뀔 때마다
//   (void)values.Follow(parameters);
//   auto upper = values.UseScope({.node = call, .graph = called, .name = upperName});
//   (void)values.Follow(calledParameters, upper.Value());
//   values.EndScopes();
//   values.NoteProgram(checker.Map().program);               // 문서의 검사가 통과했으면
//
//   (void)values.Set(speed, AnimationValueType::Float, {.x = 320.0f});
//   (void)values.Set(recoil, AnimationValueType::Float, {.x = 1.0f}, upper.Value());
//
//   values.NotePlayed(mesh.LoadedAnimationGraph()->programHash);
//   Array<AnimationGraphParameterValue> list(allocator);
//   (void)values.Write({.from = names, .to = meshNames}, list);   // "Speed", "Upper/Recoil"
//   (void)mesh.DebugReplaceAnimationParameters(list.View());
//
// 스레드: UI 스레드 전용이다.
class AnimationGraphPreviewValues final {
public:
    static constexpr uint32 MainScope = 0;

    // 부르는 노드다.
    struct Call {
        // 노드가 든 그래프의 묶음이다.
        uint32 outer = MainScope;
        Guid node{};
        // 부르는 그래프다. 노드가 다른 그래프를 부르면 다른 묶음이다. 파라미터가 다르다.
        AssetId graph{};
        // Layer 노드에 고른 그래프다. 고르지 않았으면 null이다.
        AssetId chosen{};
        // 노드의 이름이다("Aim").
        Name name{};
        bool isLayer = false;
    };

    // 컴포넌트에 줄 목록을 만들 때 쓰는 것이다.
    struct Target {
        // 이 값들의 이름이 든 pool이다.
        NamePool& from;
        // 컴포넌트가 쓰는 pool이다. 같은 것일 수 있다.
        NamePool& to;
        // 캐릭터의 그래프들 가운데 이 그래프가 있는 자리다. 모든 이름의 앞에 붙는다. 주 그래프면
        // 비어 있고, 메시의 후처리면 "PostProcess", 다른 그래프의 레이어면 그 경로다. to의 것이다.
        Name outer{};
    };

    explicit AnimationGraphPreviewValues(Allocator& allocator) noexcept;

    AnimationGraphPreviewValues(const AnimationGraphPreviewValues&) = delete;
    AnimationGraphPreviewValues& operator=(const AnimationGraphPreviewValues&) = delete;

    // 값을 준다. 오류: 빈 이름, 유한하지 않은 수, 없는 묶음 InvalidArgument, 할당 실패. 실패하면
    // 그대로다.
    Result<void> Set(Name name, AnimationValueType type, const AnimationGraphValue& value,
                     uint32 scope = MainScope) noexcept;

    // 준 값을 거둔다. 파라미터는 그래프의 기본값을 따른다. 준 적이 없으면 할 일이 없다.
    void Reset(Name name, AnimationValueType type, uint32 scope = MainScope) noexcept;

    // 준 값이다. 없으면 null이다. 다음 변경까지 유효하다.
    const AnimationGraphValue* Find(Name name, AnimationValueType type,
                                    uint32 scope = MainScope) const noexcept;

    // 문서를 새로 읽는다. EndScopes까지 UseScope로 부르지 않은 묶음은 문서에 없는 노드의 것이다.
    void BeginScopes() noexcept;
    // 부르는 노드의 묶음이다. 고른 그래프가 있으면 그것의 묶음이다. 없으면 만든다. 오류: 바깥
    // 묶음이 없음 InvalidArgument, 할당 실패.
    Result<uint32> UseScope(const Call& call) noexcept;
    void EndScopes() noexcept;

    // 같은 노드의 묶음 가운데 처음 만든 것이다. 그래프를 바꿔 골라도 같으므로 줄의 키로 쓴다.
    uint32 FirstScope(uint32 scope) const noexcept;

    // 그래프의 지금 파라미터를 보고, 앞에 본 것과 견줘 이름을 바꾼 것이면 값을 따라가게 한다.
    // 목록에서 이름 하나가 사라지고 하나가 생겼으며 자리, 타입, 전체 수가 같을 때만 바꾼 것으로
    // 본다. 문서가 바뀔 때마다 부른다. 오류: 없는 묶음 InvalidArgument, 할당 실패(그 뒤 첫
    // 변경에서는 이름을 따라가지 못한다).
    Result<void> Follow(Span<const AnimationCallValue> parameters,
                        uint32 scope = MainScope) noexcept;

    // 지금 문서를 컴파일한 프로그램의 해시다. 이 프로그램이 돌면 지금 이름을 쓴다. scope는
    // MainScope이거나 고른 그래프의 묶음이다. 고른 그래프는 따로 로드하므로 그 안의 이름은 그것의
    // 해시로 바뀐다. 없는 묶음이면 무동작이다.
    void NoteProgram(const ContentHash& program, uint32 scope = MainScope) noexcept;
    // 캐릭터가 재생하는 프로그램의 해시다. 마지막 NoteProgram의 것이면 그때의 이름으로 바꾼다.
    // 아니면 앞의 이름을 둔다.
    void NotePlayed(const ContentHash& program, uint32 scope = MainScope) noexcept;
    // 마지막 NoteProgram의 해시다. 없으면 비어 있다.
    Optional<ContentHash> ProgramOf(uint32 scope) const noexcept;

    // --- 고른 레이어 ---

    // 도는 판의 부르는 노드를 바깥 것부터 담는다. 이름과 경로는 names의 것이다. 고른 그래프는 이미
    // 넣은 것으로 보고 그 안의 노드도 담는다. held에 있는 것은 받지 않았으므로 지금 도는 것을
    // 둔다. 오류: 할당 실패, NamePool의 오류. 실패하면 out을 쓰지 않는다.
    Result<void> CollectPlayed(NamePool& names, Span<const AnimationGraphHeldLayer> held,
                               Array<AnimationGraphPlayedCall>& out) const noexcept;
    // CollectPlayed의 것을 컴포넌트에 주었다. 그 뒤 값은 새로 넣은 그래프의 이름으로 간다. 그
    // 사이에 다른 함수를 부르지 않는다.
    void ShowPlayed(Span<const AnimationGraphPlayedCall> calls) noexcept;
    // place에서 실제로 도는 그래프다. 모르는 그래프면 무동작이다.
    void ShowLayer(const AnimationGraphLayerPlace& place, AssetId playing) noexcept;
    // 컴포넌트가 고른 레이어를 모두 버렸다.
    void ForgetLayers() noexcept;
    // 이 Layer 노드의 자리에는 여기서 모르는 그래프가 돈다(27.5절). CollectPlayed는 그 노드를 담되
    // 안쪽을 담지 않고, Write는 안쪽의 값을 뺀다. 비어 있으면 없다.
    void SetReplaced(const Optional<AnimationGraphLayerPlace>& place) noexcept;

    // CollectPlayed의 결과가 바뀔 수 있을 때마다 커진다. 처음은 0이다.
    uint64 PlaceRevision() const noexcept {
        return placeRevision_;
    }

    // Write의 결과가 바뀔 수 있을 때마다 커진다. 처음은 0이다.
    uint64 Revision() const noexcept {
        return revision_;
    }

    // 준 값을 모두 컴포넌트의 이름으로 바꿔 out에 담는다. 부르는 그래프의 것은 경로다. 도는 판의
    // 이름을 먼저 쓰고, 그 판에 없는 이름만 지금 문서의 것을 더한다. 새 판의 첫 갱신이 그것을
    // 쓴다. 이름과 타입이 함께 같은 것은 없다. 오류: 할당 실패, NamePool의 오류. 실패하면 out을
    // 쓰지 않는다.
    Result<void> Write(const Target& target,
                       Array<AnimationGraphParameterValue>& out) const noexcept;

    // 문서의 path에 있는 name을 컴포넌트에서 부르는 이름이다("PostProcess/Upper/Recoil"). 오류:
    // 할당 실패, NamePool의 오류.
    static Result<Name> NameIn(const Target& target, Name path, Name name,
                               Allocator& allocator) noexcept;
    // from pool의 이름을 to pool의 같은 이름으로 바꾼다. 오류: NamePool의 오류.
    static Result<Name> MoveName(NamePool& from, NamePool& to, Name name) noexcept;

private:
    struct Parameter {
        // 지금 문서의 이름이다. 지운 파라미터면 마지막 이름이고, 다른 것이 그 이름을 이어받았으면
        // 비어 있다.
        Name name;
        // 마지막 NoteProgram의 문서와 도는 판에서의 이름이다. 거기에 없으면 비어 있다.
        Name nextName;
        Name playedName;
        AnimationValueType type = AnimationValueType::Float;
        AnimationGraphValue value;
        // 사용자가 값을 주었는지다.
        bool isGiven = false;
    };

    // 한 판에서 부르는 노드의 이름과 그것이 부르는 그래프다.
    struct CallState {
        Name name;
        // 부르는 그래프의 묶음이다. Layer면 기본 그래프의 것이다. 0이면 그 판에 노드가 없다.
        uint32 scope = MainScope;

        bool operator==(const CallState&) const noexcept = default;
    };

    // 부르는 노드 하나다. 바깥 묶음의 노드가 늘 앞에 있다.
    struct Slot {
        AnimationGraphLayerPlace place;
        bool isLayer = false;
        // 지금 문서, 마지막 NoteProgram의 문서, 도는 판에서의 상태다.
        CallState now;
        CallState next;
        CallState played;
        // 문서를 다시 읽기 전의 것이다.
        CallState before;
        // 고른 그래프의 묶음이다. 0이면 기본 그래프다.
        uint32 chosen = MainScope;
        uint32 chosenBefore = MainScope;
        // 도는 고른 그래프의 묶음이다. 0이면 기본 그래프다.
        uint32 shown = MainScope;
    };

    struct Scope {
        explicit Scope(Allocator& allocator) noexcept : parameters(allocator), declared(allocator) {
        }

        // 부르는 노드의 번호다. MainScope의 것은 뜻이 없다.
        uint32 slot = 0;
        AssetId graph;
        // 고른 그래프다. 바깥 그래프와 따로 로드한다.
        bool isSeparate = false;
        Array<Parameter> parameters;
        // 마지막으로 본 파라미터다.
        Array<AnimationCallValue> declared;
        bool hasDeclared = false;
        // 마지막 NoteProgram의 것이다. MainScope와 고른 그래프만 쓴다.
        Optional<ContentHash> program;
        // program의 이름을 아직 쓰지 않았다.
        bool hasNext = false;
    };

    // 한 판에서 묶음이 있는 곳이다.
    struct Reach {
        Name path;
        bool isLive = false;
    };

    static bool IsDeclared(const Scope& scope, const Parameter& parameter) noexcept;
    // MainScope를 만든다.
    Result<void> Prepare() noexcept;
    Parameter* FindParameter(uint32 scope, Name name, AnimationValueType type) noexcept;
    const Parameter* FindParameter(uint32 scope, Name name, AnimationValueType type) const noexcept;
    Result<Parameter*> Require(Scope& scope, Name name, AnimationValueType type) noexcept;
    void Rename(Scope& scope, Name from, Name to, AnimationValueType type) noexcept;
    // 노드의 번호다. 없으면 slots_.Size()다.
    uint32 FindSlot(const AnimationGraphLayerPlace& place) const noexcept;
    // 노드가 부르는 그래프의 묶음이다. 없으면 만든다. 오류: 할당 실패.
    Result<uint32> RequireScope(uint32 slot, AssetId graph, bool isSeparate) noexcept;
    bool IsReplaced(const Slot& slot) const noexcept {
        return replaced_ && *replaced_ == slot.place;
    }

    // scope를 함께 로드하는 그래프의 묶음이다. MainScope나 고른 그래프다.
    uint32 ProgramScope(uint32 scope) const noexcept;
    // 도는 판이나 지금 문서에서 묶음마다의 자리다. 오류: 할당 실패, NamePool의 오류.
    Result<void> FindPaths(NamePool& names, bool isPlayed, Array<Reach>& out) const noexcept;
    // 도는 판의 path에 이 파라미터가 있는지다.
    bool IsPlayed(Span<const Reach> played, Name path, Name name,
                  AnimationValueType type) const noexcept;

    Allocator& allocator_;
    // 번호가 묶음의 번호다. 비었으면 아직 아무것도 없다.
    Array<Scope> scopes_;
    Array<Slot> slots_;
    Optional<AnimationGraphLayerPlace> replaced_;
    uint64 revision_ = 0;
    uint64 placeRevision_ = 0;
};

} // namespace rocks::editor
