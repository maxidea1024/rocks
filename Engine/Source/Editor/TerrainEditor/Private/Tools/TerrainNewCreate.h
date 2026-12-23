#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Import/TerrainSampleReading.h"

#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <TerrainTools/World/TerrainCreateParams.h>

namespace rocks {

class TerrainEditorWorldService;
class TerrainToolSettings;
class TerrainToolTarget;

// 새 지형 화면의 값으로 지형을 만든다(Docs/Design/Terrain 7.9.6절 — UE
// FLandscapeEditorDetailCustomization_NewLandscape::OnCreateButtonClicked).
struct TerrainNewCreate {
    // 새 Actor의 표시 이름이다. 겹치면 뒤에 숫자가 붙는다.
    static constexpr StringView BaseLabel = "Terrain";

    // 설정의 크기, 자리, 머티리얼을 옮긴다. 나머지는 Run이 채운다.
    static TerrainCreateParams MakeParams(const TerrainToolSettings& settings) noexcept;

    // params대로 만들고 병합까지 끝낸다. 레벨의 undo 하나다. 겹치지 않는 label과, 머티리얼이 쓰는
    // 칠 layer(layer info는 빈다)를 넣는다. 머티리얼을 읽지 못하면 Warning을 남기고 칠 layer 없이
    // 만든다. reading이 있으면 그 높이를 params의 크기에 맞춰 쓴다. 다 읽은 오류 없는 결과다(계약).
    //
    // 오류: 다른 편집이 열려 있으면 Busy(Warning), CreateTerrain과 label 짓기의 오류, 할당 실패.
    // 모두 되돌리고 아무것도 남기지 않는다.
    //
    // 사용 예:
    //   auto params = TerrainNewCreate::MakeParams(settings);
    //   params.level = levels->Level();
    //   auto terrain = TerrainNewCreate::Run(target, service, params, nullptr);
    static Result<ObjectHandle> Run(TerrainToolTarget& target, TerrainEditorWorldService& service,
                                    TerrainCreateParams params,
                                    const TerrainHeightReading* reading) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
