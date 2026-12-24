#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <MaterialSchema/MaterialTraitEnums.h>
#include <RenderData/ViewDesc.h>

// 장면 PM(후처리 머티리얼 — Docs/Design/Renderer 51.9.6절 PP6c)이다. 원점 카메라가 +X를 본다.
// 벽·custom stencil 상자·움직이는 상자는 같은 상수 색이고, 오른쪽에 DOF 뒤 반투명 판, 아래에 거울
// 바닥이 있다. 거의 모든 view가 tone mapper를 M_PostShow로 바꿔 장면 색의 절반을 그대로 화면에
// 내므로, 표시 색이 곧 앞 자리 머티리얼들이 만든 값이다.
namespace sandbox {

inline constexpr rocks::IntVec2 PostMaterialSceneSize(128, 64);
// 움직임과 SSR 입력 이력이 있어야 해서 셋째 프레임을 읽는다.
inline constexpr rocks::uint32 PostMaterialSceneFrames = 3;

enum class PostMaterialSceneView : rocks::uint8 {
    // 다섯 자리에 순서가 뒤섞인 목록을 준다.
    Order,
    BlendTranslucent,
    BlendAdditive,
    BlendModulate,
    BlendAlphaComposite,
    BlendAlphaHoldout,
    Stencil,
    Pixel,
    // 노출 배율이 1이 아닌 view다.
    Velocity,
    Translucency,
    UserTexture,
    // 쓴 적 없는 이름을 읽는다.
    UserTextureMissing,
    SsrInput,
    // preExposure가 1이 아닌 view다.
    PreExposed,
    // 같은 머티리얼을 자기 값과 view만의 값(51.9.7절 PP6d)으로 한 번씩 건다.
    ParameterValues,
    // 머티리얼 없는 기본 톤 매핑과, 목록은 있지만 설정이 끈 view다. 둘은 같은 그림이다.
    None,
    Disabled,
    Count
};

inline constexpr rocks::uint32 PostMaterialSceneViewCount =
    static_cast<rocks::uint32>(PostMaterialSceneView::Count);

rocks::render::ViewDesc MakePostMaterialSceneView(PostMaterialSceneView kind,
                                                  rocks::render::RenderPath path) noexcept;

// 시험 콘텐츠의 후처리 머티리얼이다(MaterialSceneSelfTest의 TestMaterial이 같은 순서다).
enum class PostMaterialSceneSource : rocks::uint8 {
    Scale,
    Show,
    Translucency,
    Offset,
    BlendTranslucent,
    BlendAdditive,
    BlendModulate,
    BlendAlphaComposite,
    BlendAlphaHoldout,
    Pixel,
    Velocity,
    UserRead,
    Green,
    Count
};

// 원본 머티리얼 하나를 자리·priority·스텐실·사용자 텍스처만 바꿔 건 것이다(머티리얼 인스턴스가
// 바꾸는 값과 같다).
struct PostMaterialSceneVariant {
    PostMaterialSceneSource source = PostMaterialSceneSource::Scale;
    rocks::material::BlendableLocation location =
        rocks::material::BlendableLocation::SceneColorBeforeBloom;
    rocks::int32 priority = 0;
    // 상자의 custom stencil 값과 같을 때만 그린다.
    bool stencil = false;
    // M_PostUserRead가 읽는 이름의 절반 크기 텍스처에 쓴다.
    bool writesUserTexture = false;
};

rocks::Span<const PostMaterialSceneVariant> PostMaterialSceneVariants() noexcept;

// view가 거는 변형 번호 목록이다(그리는 순서와 다르게 섞여 있다).
rocks::Span<const rocks::uint32> PostMaterialSceneList(PostMaterialSceneView kind) noexcept;

// 그 view에서 variant에 줄 파라미터 값이다(비면 머티리얼 자신의 값).
rocks::Span<const rocks::Vec4d> PostMaterialSceneValues(PostMaterialSceneView kind,
                                                        rocks::uint32 variant) noexcept;

// 한 프레임에 사슬 출력을 쓰는 머티리얼 수다(사용자 텍스처만 쓰는 것은 세지 않는다).
rocks::uint32 PostMaterialSceneDrawCount() noexcept;

enum class PostMaterialSceneObject : rocks::uint8 {
    Wall,
    StencilBox,
    // 프레임마다 +Y로 움직인다.
    MovingBox,
    // DOF 뒤 반투명 판(M_TranslucentAfterDof)이다.
    Glass,
    // SSR 거울 바닥(M_SsrMirror)이다.
    Mirror,
    Count
};

inline constexpr rocks::uint32 PostMaterialSceneObjectCount =
    static_cast<rocks::uint32>(PostMaterialSceneObject::Count);
inline constexpr rocks::uint8 PostMaterialSceneStencil = 200;

// 상자의 카메라를 보는 앞면 가운데와 반변(cm)이다.
struct PostMaterialSceneBox {
    rocks::Vec3d front;
    rocks::Vec3d half;
};

PostMaterialSceneBox PostMaterialSceneBoxOf(PostMaterialSceneObject object,
                                            rocks::uint32 step) noexcept;

using PostMaterialSceneCheck = void (*)(bool, const char*) noexcept;

// images는 PostMaterialSceneView 순서의 마지막 프레임 표시 색(RGBA8, PostMaterialSceneSize)이다.
// wall은 벽 색, glass는 판의 색, glassOpacity는 그 opacity다. reflections가 거짓이면 거울 바닥을
// 보지 않는다(Forward+ 반사를 쿠킹하지 않은 콘텐츠).
void CheckPostMaterialScene(rocks::Span<const rocks::Array<rocks::uint8>> images,
                            rocks::render::RenderPath path, rocks::uint32 samples,
                            const rocks::Vec3d& wall, const rocks::Vec3d& glass,
                            double glassOpacity, bool reflections,
                            PostMaterialSceneCheck check) noexcept;

} // namespace sandbox
