#pragma once

#include <AnimationTools/SkeletonImport.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

// 교환 커브 정보의 저장소다(Docs/Design/UnrealExchange 6.4절 1번). 스켈레톤과 스킨 메시의
// data.curves가 같은 꼴이라 두 변환이 함께 쓴다.
namespace rocks {

// 이름은 교환 덤프의 글을 가리킨다. 덤프와 이 객체가 살아 있는 동안 유효하다.
//
// 사용 예:
//   ExchangeCurveInfos curves(allocator);
//   if (auto added = curves.Add(curve, bones); !added) { return added; }   // 커브마다
//   spec.curves = curves.Link();                                            // 모두 넣은 뒤
class ExchangeCurveInfos {
public:
    explicit ExchangeCurveInfos(Allocator& allocator) noexcept
        : curves_(allocator), starts_(allocator), bones_(allocator) {
    }

    // curve를 뒤에 넣는다. 연결 본은 curve.linkedBones가 아니라 bones다. 오류: 할당.
    Result<void> Add(const SkeletonImportCurve& curve, Span<const StringView> bones) noexcept {
        const usize start = bones_.Size();
        if (auto added = bones_.TryAppend(bones); !added) {
            return added;
        }

        if (auto added = starts_.TryPushBack(start); !added) {
            return added;
        }

        return curves_.TryPushBack(curve);
    }

    // 연결 본을 이어 명세에 넣을 목록을 준다. 그 뒤에 Add를 부르면 목록은 무효다.
    Span<const SkeletonImportCurve> Link() noexcept {
        for (usize index = 0; index < curves_.Size(); ++index) {
            const usize end = index + 1 < starts_.Size() ? starts_[index + 1] : bones_.Size();
            curves_[index].linkedBones =
                Span<const StringView>(bones_.Data() + starts_[index], end - starts_[index]);
        }

        return curves_.View();
    }

private:
    Array<SkeletonImportCurve> curves_;
    // 커브마다 bones_ 안의 첫 연결 본이다.
    Array<usize> starts_;
    Array<StringView> bones_;
};

} // namespace rocks
