#pragma once

#include "TerrainSplineJoinAnswer.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <TerrainTools/Spline/TerrainSplineEdit.h>
#include <TerrainTools/Spline/TerrainSplineIndices.h>

namespace rocks {

class TerrainSplineEditing;

// 고른 spline을 지우는 일 하나다(Docs/Design/Terrain 8.12.5절). 두 이웃을 이을 수 있는 점마다 답을
// 받아야 해서, 답을 기다리는 동안 고치던 사본을 든다. 레벨은 Finish가 한 번에 바꾼다.
//
// 사용 예:
//   TerrainSplineDeletion deletion(Move(edit), Move(chosen), "Delete Terrain Splines");
//   while (deletion.Advance().Value()) { deletion.Answer(...); }   // 답은 창에서 온다
//   deletion.Finish(editing);
class TerrainSplineDeletion final {
public:
    // title은 undo의 이름이고 이 객체보다 오래 산다.
    TerrainSplineDeletion(TerrainSplineEdit&& edit, TerrainSplineIndices&& chosen,
                          StringView title) noexcept;

    // 묻지 않아도 되는 점을 지운다. 물을 점에 닿으면 참이고, Answer를 부른 뒤 다시 부른다. 거짓이면
    // 점은 다 했다. 오류: TerrainSplineEdit::DeletePoint의 것.
    Result<bool> Advance() noexcept;

    // Advance가 멈춘 점의 답이다. 오류: TerrainSplineEdit::DeletePoint의 것.
    Result<void> Answer(TerrainSplineJoinAnswer answer) noexcept;

    // 고른 segment를 지우고 editing으로 쓴다(undo 하나). 고른 것은 모두 놓는다. 답이 모두 Keep이라
    // 지울 것이 없으면 고른 것도 그대로고 기록도 없다. 레벨을 바꿨으면 참이다. 까닭은 로그에
    // 남는다.
    bool Finish(TerrainSplineEditing& editing) noexcept;

private:
    TerrainSplineEdit edit_;
    TerrainSplineIndices chosen_;
    StringView title_;
    // 다음에 볼 점의 자리다.
    usize next_ = 0;
    // 지운 것이 있다.
    bool hasDeleted_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
