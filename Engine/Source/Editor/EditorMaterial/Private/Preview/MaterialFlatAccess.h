#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <RenderData/MaterialEnums.h>

namespace rocks::render {

struct RenderMaterialDesc;

} // namespace rocks::render

namespace rocks::editor {

class ShellSceneRendering;

enum class MaterialFlatState : uint8 {
    // 읽거나 셰이더를 만드는 중이다.
    Waiting,
    Ready,
    Failed
};

// 머티리얼 에셋 하나의 지금 판이다. 포인터와 span은 다음 프레임까지 유효하다.
struct MaterialFlatReading {
    MaterialFlatState state = MaterialFlatState::Waiting;
    // 판마다 다르다(0은 모름).
    uint64 version = 0;
    // 더 새로운 판을 보이지 못해 앞 판이 남아 있다.
    bool isRefreshFailed = false;
    // 아래는 Ready일 때만 뜻이 있다.
    MaterialDomain domain = MaterialDomain::Surface;
    const render::RenderMaterialDesc* desc = nullptr;
    // desc의 텍스처 칸마다 에셋과 요청 오류다(null은 텍스처 없음).
    Span<const AssetId> textures;
    Span<const ErrorCode> textureErrors;
};

// 평면 미리보기가 머티리얼 에셋을 렌더 값으로 얻는 통로다(Docs/Design/MaterialEditor 12.5c절
// MED55). 셸에서는 레벨과 같은 머티리얼 캐시이고, 시험은 대역을 준다.
class MaterialFlatAccess {
public:
    virtual ~MaterialFlatAccess() noexcept = default;

    // 오류: 셸 장면 연결이 아직 없음 NotReady, 캐시의 오류.
    virtual Result<void> Acquire(AssetId material) noexcept = 0;
    virtual void Release(AssetId material) noexcept = 0;
    virtual MaterialFlatReading Read(AssetId material) const noexcept = 0;
};

// 렌더 값에 든 셰이더의 도메인이다. 읽지 못하면 빈 값이다.
Optional<MaterialDomain> ReadMaterialRenderDomain(const render::RenderMaterialDesc& desc) noexcept;

// 셸 장면 서비스를 쓰는 통로다. scenes는 통로보다 오래 산다.
Result<SharedPtr<MaterialFlatAccess>> MakeShellMaterialAccess(Allocator& allocator,
                                                              ShellSceneRendering& scenes) noexcept;

} // namespace rocks::editor
