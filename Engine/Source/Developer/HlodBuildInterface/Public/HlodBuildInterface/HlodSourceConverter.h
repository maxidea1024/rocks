#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <HlodBuildInterface/HlodSource.h>
#include <HlodBuildInterface/HlodSourceContext.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// Component 한 종류를 HlodSource로 바꾼다(Docs/Design/Hlod 4.1절). 그 종류를 가진 모듈이 만들어
// HlodSourceTable에 등록한다. 등록이 없는 종류는 굽지 않는다.
//
// 사용 예:
//   class RockSourceConverter final : public HlodSourceConverter {
//   public:
//       TypeId ComponentType() const noexcept override { return GeneratedType<RockComponent>::Id();
//       } Result<bool> Convert(const HlodSourceContext& context, ObjectHandle component,
//                            HlodSource& out) noexcept override;
//   };
class HlodSourceConverter {
public:
    virtual ~HlodSourceConverter() = default;

    // 바꿀 클래스다. 더 가까운 등록이 없는 파생 클래스도 이 변환을 쓴다.
    virtual TypeId ComponentType() const noexcept = 0;

    // 층의 종류와 상관없이 이 Component를 구울 빌더의 이름이다(UE GetCustomHLODBuilderClass). 비면
    // 층의 빌더다.
    virtual StringView Builder() const noexcept {
        return {};
    }

    // 레벨 하나의 소스를 모으기 시작한다. 여러 Component가 함께 쓸 자료를 여기서 만든다. 실패하면
    // End를 부르지 않는다. context는 End까지 산다.
    virtual Result<void> Begin(const HlodSourceContext& context) noexcept {
        (void)context;
        return Result<void>::Success();
    }

    // 모으기를 끝낸다. Begin에서 만든 것을 버린다.
    virtual void End() noexcept {
    }

    // component의 값을 out에 옮긴다. 성공한 Begin과 End 사이에 불린다. 거짓이면 그릴 것이 없어
    // 소스가 아니다(메시가 비었거나 인스턴스가 없음). 숨김, Movable, includeInHlod처럼 모든 종류에
    // 같은 조건은 부르기 전에 굽기가 본다. World의 소유 스레드에서 불린다. 오류: 메시나 머티리얼을
    // 열 수 없음(여는 오류 그대로, Error 로그), 할당 실패. 실패하거나 거짓이면 out은 버린다.
    virtual Result<bool> Convert(const HlodSourceContext& context, ObjectHandle component,
                                 HlodSource& out) noexcept = 0;
};

} // namespace rocks
