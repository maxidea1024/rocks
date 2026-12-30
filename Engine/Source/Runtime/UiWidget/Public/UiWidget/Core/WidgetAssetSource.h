#pragma once

#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class ObjectRegistry;
} // namespace rocks

namespace rocks::ui {

// WidgetTemplateLibrary가 위젯 에셋과 그 에셋이 함께 쓰는 에셋(RichTextStyleSheet)을 여는
// 길이다(Docs/Design/UiToolkit/53-Ut6Completion/ 53.07-Uh3Design.ko.md 53.7.3절 2항). 실행은
// AssetManagerWidgetAssetSource(AssetManager에서 동기 로드), 도구는 에디터 패키지를 여는 소스다.
// 런타임·검증이 같은 라이브러리를 쓰고 소스만 다르다.
//
// 구현 규칙: WithAsset은 asset의 대표 객체(type이거나 그 파생)를 열어 visit(그 객체의 Registry,
// 대표 객체)를 한 번 부르고 그 결과를 돌려준다. visit 동안에만 객체가 산다고 본다(lease·패키지는
// 끝나면 놓아도 된다 — 라이브러리는 template이 객체 그래프 byte를 복사해 쥔다). visit 안에서
// Registry 접근 범위는 소스가 연다. 오류: 없는 에셋 NotFound, 대표 객체가 type이 아님 TypeMismatch,
// 그 밖의 로드 오류는 그대로다(visit을 부르지 않는다).
//
// 사용 예(시험 소스):
//   class MemorySource final : public WidgetAssetSource {
//       Result<void> WithAsset(AssetId asset, TypeId type, Visit visit) noexcept override {
//           return visit(objects, Find(asset));
//       }
//   };
class ROCKS_UIWIDGET_API WidgetAssetSource {
public:
    // WithAsset에 주는 콜백이다(비소유 — 호출 동안만 산다, 할당하지 않는다).
    class Visit {
    public:
        template <class Fn>
        explicit Visit(Fn& fn) noexcept
            : object_(&fn), invoke_([](void* object, ObjectRegistry& objects,
                                       ObjectHandle asset) noexcept -> Result<void> {
                  return (*static_cast<Fn*>(object))(objects, asset);
              }) {
        }

        Result<void> operator()(ObjectRegistry& objects, ObjectHandle asset) const noexcept {
            return invoke_(object_, objects, asset);
        }

    private:
        void* object_;
        Result<void> (*invoke_)(void*, ObjectRegistry&, ObjectHandle) noexcept;
    };

    virtual ~WidgetAssetSource() = default;

    // asset의 대표 객체를 type으로 열어 visit을 부른다(위 규칙).
    virtual Result<void> WithAsset(AssetId asset, TypeId type, Visit visit) noexcept = 0;
};

} // namespace rocks::ui
