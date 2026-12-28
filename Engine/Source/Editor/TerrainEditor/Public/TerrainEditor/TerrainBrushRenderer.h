#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Error.h>
#include <Core/Function.h>
#include <Core/Result.h>
#include <RenderBase/RenderNotices.h>
#include <Terrain/Brushes/TerrainBrushTarget.h>
#include <World/Textures/RenderTargetRef.h>

namespace rocks {

// 묶음이 끝나면 한 번 불린다. 실패면 첫 오류다.
using TerrainBrushDrawDone = Function<void(Result<void>)>;

// 스크립트 brush의 단을 그리는 GPU 접점이다(Docs/Design/Terrain 18.6절). 편집 World의
// RenderTargetScene을 감싼 것이 하나 있고, 시험은 메모리로 만든다. 요청은 묶음 안에서만 하고 부른
// 순서로 돈다. 묶음은 같은 프레임 안에서 닫는다.
//
// 사용 예:
//   auto group = renderer.BeginGroup();
//   (void)renderer.Upload(input, sizeX, sizeY, Move(pixels));
//   (void)renderer.Copy(output, input);
//   ... brush가 output에 그린다 ...
//   auto read = renderer.Read(output);
//   (void)renderer.EndGroup(Move(done));   // done이 성공을 받으면 TakeRead(read.Value())
//
// 스레드: 게임 스레드 전용이다.
class TerrainBrushRenderer {
public:
    virtual ~TerrainBrushRenderer() = default;

    // 지금 그릴 수 있는지다. 거짓이면 단을 시작하지 않는다.
    virtual bool IsReady() const noexcept = 0;
    // 장면 연결을 새로 이을 때마다 달라지는 번호다. 장치를 잃어 멈춘 단이 이것을 보고 다시 한다.
    virtual uint64 ConnectionSerial() const noexcept = 0;

    // kind의 결과를 담는 render target을 만든다: 높이는 32 bit float, 칠 layer와 구멍은 8 bit다.
    // 다 쓰면 Release를 부른다. 크기가 상한보다 크면 InvalidArgument다.
    virtual Result<RenderTargetRef> Create(TerrainBrushTarget kind, int32 sizeX,
                                           int32 sizeY) noexcept = 0;
    virtual void Release(const RenderTargetRef& target) noexcept = 0;

    // 묶음을 연다. 돌려주는 값은 CancelGroup에 주는 번호다.
    virtual Result<uint64> BeginGroup() noexcept = 0;
    // 열린 묶음에서 거절된 요청의 첫 오류다. 없으면 None이다.
    virtual ErrorCode GroupError() const noexcept = 0;
    // 묶음을 닫는다. 실패를 돌려주면 done을 부르지 않는다. done은 이 함수 안에서 불리지 않는다.
    virtual Result<void> EndGroup(TerrainBrushDrawDone&& done) noexcept = 0;
    // 열렸거나 닫힌 묶음을 버리고 done을 부르지 않게 한다. 모르는 번호는 무시한다.
    virtual void CancelGroup(uint64 group) noexcept = 0;

    // pixels는 행 사이에 빈 곳이 없는 전체 그림이다. 실패해도 없어진다.
    virtual Result<void> Upload(const RenderTargetRef& target, int32 sizeX, int32 sizeY,
                                render::RenderBlob&& pixels) noexcept = 0;
    virtual Result<void> Copy(const RenderTargetRef& destination,
                              const RenderTargetRef& source) noexcept = 0;
    // 다음에 부를 때까지 target에 그리는 것을 거절하고 묶음의 오류로 센다. null이면 푼다.
    virtual void Protect(const RenderTargetRef& target) noexcept = 0;
    // 앞선 요청이 끝난 내용을 읽는다. 돌려주는 값은 TakeRead에 주는 번호다.
    virtual Result<uint64> Read(const RenderTargetRef& target) noexcept = 0;
    // 묶음이 성공한 뒤 한 번 가져간다. 행 사이에 빈 곳이 없다.
    virtual Result<render::RenderBlob> TakeRead(uint64 read) noexcept = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
