#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <MaterialRuntime/DynamicMaterialInstance.h>
#include <RenderData/MaterialEnums.h>
#include <UiCore/Brush.h>
#include <UiCore/Rendering/UiRenderer.h>

namespace rocks::ui {

// 실행 중 파라미터를 바꾸는 UI 머티리얼이다(Docs/Design/UiToolkit 41.12절 b4 6항 — UE
// UMaterialInstanceDynamic을 brush에 넣은 것). 렌더러 등록(UiMaterialId), 값 표
// (DynamicMaterialInstance), 텍스처 칸 표를 함께 쥔다. 값을 바꾸면 렌더러에 보내고, 렌더러가
// 프레임에 한 번으로 묶는다.
//
// 런타임 텍스처 칸: SetTexture(slot, 텍스처)는 그 파라미터 자기 칸을 처음 설정 때 붙인다(번호
// desc.textures.Size() + k). 기본값이 없는 파라미터도, 같은 기본 텍스처를 나누는 파라미터도 서로
// 따로 바뀐다(UE MID). NoUiTexture를 주면 부모 값으로 되돌린다(칸은 비워 남긴다).
//
// 사용 예:
//   auto brush = ui::MaterialBrush::TryCreate(renderer, desc, allocator);
//   auto glow = brush.Value()->FindSlot(glowName);         // 한 번 얻어 둔다
//   (void)brush.Value()->SetScalar(glow.Value(), 0.8f);    // 다음 프레임에 보인다
//   (void)image->SetMaterialBrush(brush.Value());
//
// 수명: SharedPtr로 쥔다(Image와 소유자가 함께). 소멸할 때 렌더러가 살아 있으면 등록을 해제한다
// (렌더러 생존 표지 — 렌더러가 먼저 소멸해도 안전하다). allocator는 이 객체보다 오래 산다.
// brush는 처음 렌더러에 묶인다: 렌더러를 바꾸는 소유자는 새 렌더러로 다시 만들어 넣는다(Image는
// 렌더러가 죽은 brush의 material을 그리지 않고 Warning을 남긴다 — 41.12절 6항).
// 스레드: 게임 lane(UiRenderer와 같다).
class ROCKS_UIFRAMEWORK_API MaterialBrush {
    // TryCreate만 만든다(SharedPtr::TryMake가 생성자를 부를 수 있게 공개 생성자에 key를 받는다).
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

public:
    // renderer에 desc를 등록하고 그 값 표로 인스턴스를 만든다. desc의 칸은 부르는 동안만
    // 빌린다(복사한다). 오류: 등록 오류(CreateMaterial), 생존 표지를 주지 않는 렌더러 Unsupported,
    // 파라미터 표가 정렬·유일이 아니거나 텍스처 값이 칸 밖이면 CorruptData, 할당 실패 — 실패하면
    // 등록을 되돌린다.
    static Result<SharedPtr<MaterialBrush>>
    TryCreate(UiRenderer& renderer, const UiMaterialDesc& desc, Allocator& allocator) noexcept;

    MaterialBrush(ConstructionKey, UiRenderer& renderer, WeakPtr<UiRendererLifetime> lifetime,
                  UiMaterialId id, material::DynamicMaterialInstance&& instance,
                  Array<UiTextureId>&& textures, Allocator& allocator) noexcept;
    ~MaterialBrush() noexcept;
    MaterialBrush(const MaterialBrush&) = delete;
    MaterialBrush& operator=(const MaterialBrush&) = delete;

    UiMaterialId Id() const noexcept {
        return id_;
    }

    // 등록한 렌더러가 아직 살아 있는지다(죽었으면 Id()는 어느 렌더러에서도 뜻이 없다).
    bool IsRendererAlive() const noexcept {
        return static_cast<bool>(lifetime_.Lock());
    }

    // slot 찾기다(DynamicMaterialInstance::FindSlot과 같다).
    Result<uint32> FindSlot(const material::ParameterKey& key) const noexcept;
    Result<uint32> FindSlot(Name name) const noexcept;

    // 값을 바꾸고 바뀌었으면 렌더러에 보낸다. 오류: 인스턴스 오류(범위 InvalidArgument·종류
    // Unsupported·TypeMismatch), 렌더러가 이미 소멸했으면 Destroyed(값은 인스턴스에 남는다),
    // UpdateMaterial 오류. 보내기에 실패하면 다음 설정(같은 값이어도)이나 Resend가 다시 보낸다.
    Result<void> SetScalar(uint32 slot, float value) noexcept;
    Result<void> SetVector(uint32 slot, const LinearColor& value) noexcept;
    Result<void>
    SetDoubleVector(uint32 slot,
                    const double (&value)[material::MaterialParameterComponents]) noexcept;
    Result<void> SetBool(uint32 slot, bool value) noexcept;
    // Texture 파라미터에 텍스처를 넣는다(그 파라미터의 런타임 칸). NoUiTexture는 부모 값으로
    // 되돌린다. 오류는 위와 같고, 칸을 붙일 할당 실패가 더해진다.
    Result<void> SetTexture(uint32 slot, UiTextureId texture) noexcept;
    // Texture 파라미터 런타임 칸의 지금 값이다(런타임 칸이 없으면 NoUiTexture). 오류: 범위
    // InvalidArgument, Texture가 아니면 TypeMismatch.
    Result<UiTextureId> GetTexture(uint32 slot) const noexcept;
    // 머티리얼 블렌드다(만들 때 artifact traits에서 읽었다 — Docs/Design/UiToolkit 41.14절 1항).
    // 오류: artifact가 없으면 NotFound, traits 손상이거나 artifact끼리 블렌드가 다르면 CorruptData
    // (렌더 표가 그 머티리얼을 기본 머티리얼로 바꾼다).
    Result<BlendMode> GetBlendMode() const noexcept;
    // 보내지 못한 값을 다시 보낸다(보낼 것이 없으면 성공).
    Result<void> Resend() noexcept;

    // 값 표다(읽기만 — 쓰기는 이 객체를 거쳐 보내기를 빠뜨리지 않는다).
    const material::DynamicMaterialInstance& Instance() const noexcept {
        return instance_;
    }

    // 텍스처 칸 표다(desc.textures 뒤에 런타임 칸).
    Span<const UiTextureId> Textures() const noexcept {
        return textures_.View();
    }

    // material이 이 id인 brush다(크기·tint 등은 호출자가 채운다).
    Brush MakeBrush() const noexcept;

private:
    // 파라미터 slot의 런타임 칸 번호다.
    struct RuntimeSlot {
        uint32 parameter = 0;
        uint32 reference = 0;
    };

    // 값이나 텍스처 칸이 보낸 뒤 바뀌었으면 보낸다.
    Result<void> SendIfChanged() noexcept;
    // parameter의 런타임 칸 번호다(없으면 NoMaterialReference).
    uint32 FindRuntimeSlot(uint32 parameter) const noexcept;

    UiRenderer* renderer_ = nullptr;
    WeakPtr<UiRendererLifetime> lifetime_;
    UiMaterialId id_ = NoUiMaterial;
    material::DynamicMaterialInstance instance_;
    Array<UiTextureId> textures_;
    Array<RuntimeSlot> runtimeSlots_;
    // 렌더러에 보낸 값 version이다.
    uint64 sentVersion_ = 0;
    // 보낸 뒤 텍스처 칸 id가 바뀌었는지다.
    bool texturesChanged_ = false;
    BlendMode blendMode_ = BlendMode::Opaque;
    ErrorCode blendError_ = ErrorCode::NotFound;
};

} // namespace rocks::ui
