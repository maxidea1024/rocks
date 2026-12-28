#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <TerrainTools/Files/TerrainFileSize.h>

namespace rocks {

struct LinearColor;
struct RenderTargetRead;
struct RenderTargetWriteTarget;

// 지형이 값을 주고받는 render target의 GPU 텍스처다(Docs/Design/Terrain 17.7절). 셸에서는
// TerrainShellTargetStore가 장면의 텍스처 캐시로 구현하고, 시험은 메모리에 담는다. 규칙과 오류는
// TextureRenderCache의 같은 함수와 같다.
//
// 사용 예:
//   store.Acquire(target);
//   auto shape = store.Describe(target);          // NotReady면 다음 프레임에 다시 묻는다
//   store.Clear(target, black);
//   store.Upload(target, size, rowBytes, bytes);
//   store.Finish(target);
//   store.Release(target);
//
// 스레드: 게임 스레드 전용이다.
class TerrainTargetStore {
public:
    virtual ~TerrainTargetStore() = default;

    // 셸이 붙어 있는지다. 거짓이면(명령줄) 기다려도 준비되지 않는다.
    virtual bool IsAttached() const noexcept = 0;

    // 텍스처를 가진 쪽이 있는지다. 거짓이면 아래 함수는 NotReady다.
    virtual bool IsReady() const noexcept = 0;

    // 쓰는 동안 잡고, 다 쓰면 같은 수만큼 놓는다. 아무도 잡지 않은 텍스처는 내용과 함께 사라진다.
    virtual Result<void> Acquire(const AssetId& target) noexcept = 0;
    virtual void Release(const AssetId& target) noexcept = 0;

    // 지금의 텍스처다. 읽는 중이면 NotReady, render target이 아니면 TypeMismatch다.
    virtual Result<RenderTargetWriteTarget> Describe(const AssetId& target) noexcept = 0;

    // 쓰기는 Clear, Upload의 차례로 적용되고, 다 쓰면 Finish를 부른다. Upload는 mip 0의 왼쪽 위
    // size만큼이다. bytes는 부르는 동안만 빌린다.
    virtual Result<void> Clear(const AssetId& target, const LinearColor& color) noexcept = 0;
    virtual Result<void> Upload(const AssetId& target, const TerrainFileSize& size, usize rowBytes,
                                Span<const uint8> bytes) noexcept = 0;
    virtual Result<void> Finish(const AssetId& target) noexcept = 0;

    // mip 0을 읽어 달라고 하고 번호를 받는다. Take는 결과가 올 때까지 NotReady다. 기다리지 않게
    // 되면 Cancel을 부른다.
    virtual Result<uint64> Read(const AssetId& target) noexcept = 0;
    virtual Result<RenderTargetRead> Take(uint64 number) noexcept = 0;
    virtual void Cancel(uint64 number) noexcept = 0;
};

} // namespace rocks
