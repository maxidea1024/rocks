// 스크립트 brush의 EditorTick을 부르는 일(Docs/Design/Terrain 18.8절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorLog.h"
#include "TerrainEditorObjectName.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/EditorScriptScope.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Brushes/TerrainBrush.generated.h>
#include <Terrain/Brushes/TerrainBrush.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainEditorBrushes.h>
#include <World/World.h>

namespace rocks {

void TerrainEditorBrushes::TickBrushes(double seconds) noexcept {
    const auto* const subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr || subsystem->Brushes().IsEmpty()) {
        tickSeconds_ = 0.0;
        return;
    }

    tickSeconds_ += seconds;
    if (history_.IsOpen() || history_.OpenEditCount() > 0 ||
        !world_.Objects().CheckEditEntry(world_.Access())) {
        return;
    }

    const double passed = tickSeconds_;
    tickSeconds_ = 0.0;
    {
        EditorScriptScope scripts(world_.Objects());
        // brush가 다른 brush를 만들거나 지울 수 있으므로 목록을 매번 다시 본다.
        for (usize index = 0; index < subsystem->Brushes().Size(); ++index) {
            TickBrush(subsystem->Brushes()[index], passed);
        }
    }

    // brush가 옮긴 것을 이 프레임의 Check가 본다.
    world_.FlushDeferredEditEffects();
}

void TerrainEditorBrushes::TickBrush(ObjectHandle object, double seconds) noexcept {
    const Brush* const known = FindBrush(object);
    if (known != nullptr && known->isTickFailed) {
        return;
    }

    ErrorCode error = ErrorCode::None;
    auto called = world_.With<TerrainBrush>(object, [&](TerrainBrush& brush) noexcept {
        auto ticked = brush.CallEditorTick(seconds);
        error = ticked ? ErrorCode::None : ticked.Error();
    });
    // 이번 프레임에 사라진 brush는 다음 견주기가 뺀다.
    if (!called || error == ErrorCode::None) {
        return;
    }

    // 적지 못하면 다음 프레임에 다시 부르고 다시 알린다.
    if (auto record = FindOrAddBrush(object)) {
        record.Value()->isTickFailed = true;
    }

    Log::Warning(LogTerrainEditor,
                 "The editor tick of the terrain brush '{Brush}' failed: {Error}. It is not called "
                 "again until the scripts are reloaded or terrain.update_brushes is run",
                 TerrainEditorObjectName(world_, object).View(), ErrorCodeName(error));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
