#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainToolHit.h"
#include "TerrainToolKind.h"

#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Shapes.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <TerrainTools/Display/TerrainToolDisplay.h>

namespace rocks {

class TerrainToolTarget;
class TerrainToolTransaction;

namespace editor {

class SceneViewElements;

} // namespace editor

// component 붓으로 지형을 고치는 도구 하나다(Docs/Design/Terrain 7.9.4절). 포인터를 따라가며 이
// 함수들을 부르는 것은 TerrainToolStroke다.
//
// 누름 하나의 순서: Begin → Apply 여러 번 → End. 도중에 실패하거나 취소하면 End 대신 Cancel이다.
// 바꾸기 전에 transaction을 연다. Transaction을 닫고 되돌리는 것은 TerrainToolStroke가 한다.
class TerrainTool {
public:
    virtual ~TerrainTool() = default;

    virtual TerrainToolKind Kind() const noexcept = 0;
    // undo 메뉴에 보이는 이름이다(문자열 상수).
    virtual StringView TransactionTitle() const noexcept = 0;
    // 지형의 내용을 바꾸는가다. 참이면 주인이 열린 지형에만 쓸 수 있다.
    virtual bool ChangesTerrain() const noexcept = 0;
    // 지형 위에 보일 것이다.
    virtual TerrainToolDisplay Display() const noexcept = 0;
    // 붓 아래 component를 표시하는가다.
    virtual bool ShowsBrushComponents() const noexcept = 0;

    // 월드 ray가 가리키는 자리다.
    virtual Optional<TerrainToolHit> Locate(TerrainToolTarget& target,
                                            const Ray<double>& ray) noexcept = 0;

    // 누른 자리에서 시작한다. 이 함수는 아무것도 바꾸지 않는다.
    virtual Result<void> Begin(TerrainToolTarget& target, const TerrainToolHit& hit) noexcept = 0;
    // 붓이 지나간 칸들에 적용한다. keys는 겹치지 않고 지나간 순서다.
    virtual Result<void> Apply(TerrainToolTarget& target, TerrainToolTransaction& transaction,
                               Span<const IntVec2> keys) noexcept = 0;
    // 끝낸다. transaction이 열려 있으면 이 안에서 더 기록해도 된다.
    virtual Result<void> End(TerrainToolTarget& target,
                             TerrainToolTransaction& transaction) noexcept = 0;
    // Transaction 밖에서 바꾼 것(선택)을 되돌린다. Transaction은 부르는 쪽이 이어서 취소한다.
    virtual void Cancel(TerrainToolTarget& target) noexcept = 0;

    // 붓이 keys 위에 있을 때 장면에 그릴 것을 낸다. 기본은 아무것도 그리지 않는다.
    virtual Result<void> AppendElements(TerrainToolTarget& target, Span<const IntVec2> keys,
                                        editor::SceneViewElements& elements) noexcept {
        (void)target;
        (void)keys;
        (void)elements;
        return Result<void>::Success();
    }
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
