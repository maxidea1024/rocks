#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Result.h>
#include <EditorBackend/Documents/DocumentId.h>
#include <Object/ObjectHandle.h>
#include <Terrain/EditLayers/TerrainToolTargetType.h>

namespace rocks {

namespace editor {

class EditorLevelSession;
struct CommandHeader;
struct CommandResult;

} // namespace editor

// edit layer의 알파를 끄는 동안의 편집 하나다(Docs/Design/Terrain 8.11.2절). 놓으면 레벨 undo
// 하나고, 시작한 값으로 놓으면 undo가 없다. 끄는 동안 지형을 다시 병합하는지는 프로젝트 설정과 병합
// 처리기가 정한다.
//
// 사용 예:
//   if (drag.Begin(layer, TerrainToolTargetType::Heightmap)) {
//       drag.Drag(0.5f);
//       auto changed = drag.End();
//   }
//
// 수명: levels가 더 오래 산다. 부서질 때 끄는 중이면 확정한다. 게임 스레드 전용이다.
class TerrainEditLayerAlphaDrag final {
public:
    explicit TerrainEditLayerAlphaDrag(editor::EditorLevelSession& levels) noexcept
        : levels_(levels) {
    }
    ~TerrainEditLayerAlphaDrag();

    TerrainEditLayerAlphaDrag(const TerrainEditLayerAlphaDrag&) = delete;
    TerrainEditLayerAlphaDrag& operator=(const TerrainEditLayerAlphaDrag&) = delete;

    bool IsActive() const noexcept {
        return transaction_ != 0;
    }

    // layer(TerrainEditLayer)의 type 알파를 끌기 시작한다. 오류: 끄는 중이면 Busy, 알파가 없는
    // type이면 InvalidArgument, 열린 레벨이 없으면 NotReady, 편집 명령이 거부한 오류.
    Result<void> Begin(ObjectHandle layer, TerrainToolTargetType type) noexcept;
    // 지금 값이다. 대상의 알파 범위로 자르고, 유한하지 않은 값은 버린다. 끄는 중이 아니면 아무 일도
    // 없다.
    void Drag(float value) noexcept;
    // 놓는다. 결과는 값이 바뀌었는지다. 끄는 중이 아니면 거짓이다. 오류: 확정하지 못해 시작한
    // 값으로 되돌린 오류. 되돌리지도 못하면 마지막 값과 undo가 남으므로 바뀐 것이다(Warning).
    Result<bool> End() noexcept;
    // 시작한 값으로 되돌리고 끝낸다. undo가 남지 않는다.
    void Cancel() noexcept;

    // 레벨 기록부의 Transaction이 끝났다. 이 끌기를 다른 쪽이 끝냈으면(레벨 닫기, Tryout) 놓는다.
    void OnTransactionEnded(uint64 id) noexcept;

private:
    editor::CommandHeader Header() const noexcept;
    // 편집 명령이 이 끌기를 알지 못하면(다른 쪽이 끝냈다) 놓고 참을 돌려준다.
    bool ForgetIfGone(const editor::CommandResult& result) noexcept;

    editor::EditorLevelSession& levels_;
    editor::DocumentId document_{};
    // 끌기의 Transaction이다. 0이면 끄는 중이 아니다.
    uint64 transaction_ = 0;
    TerrainToolTargetType type_ = TerrainToolTargetType::Heightmap;
    float start_ = 0.0f;
    float value_ = 0.0f;
    // 스스로 끝내는 중이다.
    bool isEnding_ = false;
    // 이 끌기의 거부를 이미 적었다.
    bool hasWarned_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
