#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <Object/AssetId.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderMaterialDesc.h>

namespace rocks {

// 실행 중 파라미터를 바꾸는 장면 머티리얼이다(Docs/Design/UiToolkit 53.11.7절 UH6e1 — UE
// UMaterialInstanceDynamic). 부모 머티리얼 에셋과 바꾼 값만 가진다. 렌더러 등록과 값 보내기는 장면
// 연결(RenderSceneConnection)이 한다: 부모가 준비되면 렌더 머티리얼 하나를 더하고, 값이 바뀌면 다음
// packet에 갱신 하나를 싣는다(한 프레임에 여러 번 바꿔도 하나).
//
// - 부모를 읽기 전에도 값을 넣을 수 있다. 그래서 setter는 파라미터가 있는지 보지 않는다. 부모에
//   없거나 종류가 다르거나 이름이 둘 이상인 파라미터는 그 값만 쓰지 않고 연결이 Warning을 남긴다.
// - 파라미터는 이름이나 ParameterKey로 가리킨다. 이름은 NameTextEquals 규칙(ASCII 대소문자
// 무시)이고
//   전역 scope 파라미터만 찾는다. 함수 호출·레이어 scope는 키로 넣는다. 같은 파라미터를 이름과 키로
//   모두 넣으면 나중에 넣은 값이 이긴다.
// - 여러 컴포넌트가 함께 쓸 수 있다. 렌더 머티리얼은 연결마다 하나다.
//
// 사용 예:
//   auto made = SceneMaterialInstance::TryCreate(glassMaterial);
//   (void)made.Value()->SetVector("Tint", LinearColor(1.0f, 0.2f, 0.2f, 1.0f));
//   (void)mesh.SetMaterialInstance(0, made.Value());
//   // 뒤에 값만 바꾸면 다음 프레임에 보인다.
//   (void)made.Value()->SetScalar("Glow", 0.5f);
//
// 수명: SharedPtr로 쥔다. 그리는 동안은 연결도 쥔다. 스레드: 게임 lane.
class ROCKS_WORLDINTEGRATION_API SceneMaterialInstance {
    // TryCreate만 만든다(SharedPtr::TryMake가 생성자를 부를 수 있게 공개 생성자에 key를 받는다).
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

public:
    // 바꾼 값 하나다(연결이 읽는다).
    struct Parameter {
        explicit Parameter(Allocator& allocator) noexcept : name(allocator), key(allocator) {
        }

        // 비어 있으면 key로 찾는다.
        String name;
        material::ParameterKey key;
        material::MaterialParameterType type = material::MaterialParameterType::Scalar;
        double values[material::MaterialParameterComponents] = {0.0, 0.0, 0.0, 0.0};
        // Texture 값이다. usesRenderTexture면 renderTexture와 그 크기이고, 아니면 texture 에셋이다.
        AssetId texture;
        bool usesRenderTexture = false;
        render::RenderTextureRef renderTexture;
        render::RenderTextureExtent renderTextureExtent;
        // 이 값을 마지막으로 바꾼 Revision이다.
        uint64 revision = 0;
    };

    // parent를 부모로 만든다. parent는 머티리얼이나 머티리얼 인스턴스 에셋이다. 오류: null이면
    // InvalidArgument, 할당 실패.
    static Result<SharedPtr<SceneMaterialInstance>> TryCreate(AssetId parent) noexcept;

    SceneMaterialInstance(ConstructionKey, AssetId parent, Allocator& allocator) noexcept;
    ~SceneMaterialInstance() noexcept = default;
    SceneMaterialInstance(const SceneMaterialInstance&) = delete;
    SceneMaterialInstance& operator=(const SceneMaterialInstance&) = delete;

    AssetId Parent() const noexcept {
        return parent_;
    }

    // 값을 넣는다. 수 값은 검사하지 않는다(UE와 같다). 오류: 이름이 비었거나 None이면
    // InvalidArgument, 할당 실패(값 유지).
    Result<void> SetScalar(StringView name, float value) noexcept;
    Result<void> SetScalar(const material::ParameterKey& key, float value) noexcept;
    Result<void> SetVector(StringView name, const LinearColor& value) noexcept;
    Result<void> SetVector(const material::ParameterKey& key, const LinearColor& value) noexcept;
    Result<void> SetDoubleVector(StringView name, const Vec4d& value) noexcept;
    Result<void> SetDoubleVector(const material::ParameterKey& key, const Vec4d& value) noexcept;
    Result<void> SetBool(StringView name, bool value) noexcept;
    Result<void> SetBool(const material::ParameterKey& key, bool value) noexcept;

    // 텍스처 에셋을 넣는다. 그 텍스처가 준비될 때까지 앞 텍스처 에셋을 그린다(앞 값이 렌더
    // 텍스처면 부모 값 — 주인이 곧 놓을 수 있다). null이면 텍스처 없음이고, 읽지 못한 텍스처도
    // 텍스처 없음으로 그린다. 차원(2D·cube·volume·배열)은 부모의 텍스처와 같아야 한다 — 검사하지
    // 않는다.
    Result<void> SetTexture(StringView name, AssetId texture) noexcept;
    Result<void> SetTexture(const material::ParameterKey& key, AssetId texture) noexcept;

    // 렌더 lane 텍스처(UI 렌더 타깃 등)를 넣는다. extent는 픽셀 크기다(머티리얼의 텍스처 크기
    // 노드가 읽는다). 소유하지 않는다: 주인은 handle을 놓거나 바꾸는 프레임이 끝나기 전에 새 값을
    // 넣는다.
    //
    // 사용 예:
    //   (void)instance->SetRenderTexture("WidgetTexture",
    //                                    render::RenderTextureRef{laneUi.HandleOf(target).slot},
    //                                    render::RenderTextureExtent{width, height, 1});
    Result<void> SetRenderTexture(StringView name, render::RenderTextureRef texture,
                                  const render::RenderTextureExtent& extent) noexcept;
    Result<void> SetRenderTexture(const material::ParameterKey& key,
                                  render::RenderTextureRef texture,
                                  const render::RenderTextureExtent& extent) noexcept;

    // 값이 바뀔 때마다 1 오른다(처음 0).
    uint64 Revision() const noexcept {
        return revision_;
    }

    // 바꾼 값이다. 처음 넣은 순서이고 지워지지 않는다(번호가 그대로다).
    Span<const Parameter> Parameters() const noexcept {
        return parameters_.View();
    }

private:
    // 파라미터를 가리키는 두 방법이다(key가 null이면 name).
    struct Target {
        StringView name;
        const material::ParameterKey* key = nullptr;
    };

    Result<void> Store(const Target& target, material::MaterialParameterType type,
                       const double (&values)[material::MaterialParameterComponents]) noexcept;
    Result<void> StoreTexture(const Target& target, AssetId texture, bool usesRenderTexture,
                              render::RenderTextureRef renderTexture,
                              const render::RenderTextureExtent& extent) noexcept;
    // target의 값을 찾거나 더한다. 오류: 잘못된 이름, 할당 실패.
    Result<Parameter*> FindOrAdd(const Target& target,
                                 material::MaterialParameterType type) noexcept;
    // 바뀌지 않은 값이면 거짓이다(다시 보내지 않는다).
    bool NeedsStore(const Parameter& parameter, bool changed) const noexcept;

    Allocator& allocator_;
    AssetId parent_;
    Array<Parameter> parameters_;
    uint64 revision_ = 0;
};

} // namespace rocks
