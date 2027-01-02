#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// 구울 그림이다. 글은 부르는 동안만 빌린다.
struct MaterialBakeRequest {
    // Material, MaterialInstance, MaterialFunction 가운데 하나다.
    AssetId asset{};
    // 머티리얼의 어느 속성인가다("BaseColor"처럼 Material Output 핀의 이름). 함수면 쓰지 않는다.
    StringView attribute{};
    // 함수의 몇 번째 출력인가다(그래프에서 위에 있는 것이 먼저). 출력 수를 넘으면 마지막이다.
    // 머티리얼이면 쓰지 않는다.
    uint32 output = 0;
    uint32 width = 0;
    uint32 height = 0;
};

// 머티리얼을 평면(UV 0–1)에 그려 선형 색을 읽는다(Docs/Design/TextureGraph.ko.md 5.8절). 번역하고
// 셰이더를 컴파일하고 GPU가 그리므로 여러 프레임이 걸린다. 끝난 그림은 쥐고 있다가 다시 물으면 바로
// 준다. 에셋이나 그것이 쓰는 에셋이 바뀌면 다시 굽는다.
//
// Normal과 Tangent는 노멀 맵처럼 -1–1을 0–1로 옮긴 색이다. 시간은 0이다. 메시와 화면이 없으므로 그
// 값을 읽는 노드는 0에 가까운 값을 낸다.
//
// 사용 예(프레임마다):
//   bakery->Update();
//   if (bakery->Revision() != seen) { ... 다시 묻는다 ... }
//   const Result<void> baked = bakery->Bake(request, colors);
//   if (!baked && baked.Error() == ErrorCode::NotReady) { ... Revision이 바뀔 때까지 기다린다 ... }
//   else if (!baked) { ... bakery->Problem()을 보인다 ... }
//
// 스레드: UI 스레드 전용이다.
class MaterialBakery {
public:
    virtual ~MaterialBakery() noexcept = default;

    // 구운 그림을 out에 쓴다(위에서 아래, width x height). 오류: 굽는 중 NotReady, 크기가 0이거나
    // 에셋이 null이면 InvalidArgument, 구울 수 없음 Unsupported(까닭은 Problem), 읽지 못함
    // NotFound, 할당 실패.
    virtual Result<void> Bake(const MaterialBakeRequest& request,
                              Array<LinearColor>& out) noexcept = 0;
    // 마지막 Bake가 Unsupported를 낸 까닭이다(영어). 다음 Bake까지 유효하다.
    virtual StringView Problem() const noexcept = 0;

    // 셸 프레임마다 부른다.
    virtual void Update() noexcept = 0;
    // 다음 Update가 할 일이 있는가다. 셰이더 컴파일을 기다리기만 하는 동안은 거짓이다.
    virtual bool NeedsFrames() const noexcept = 0;
    // 굽기가 끝나거나 구운 것이 낡으면 오른다. 1부터다.
    virtual uint64 Revision() const noexcept = 0;
    // 쥔 것을 모두 놓는다. 그 뒤의 Bake는 NotFound다. 여러 번 불러도 된다. 창이 재료를 놓기 전에
    // 부른다.
    virtual void Stop() noexcept = 0;
};

} // namespace rocks::editor
