#pragma once

#include <AnimationGraph/AnimationReference.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks {

// 노드의 속성을 실행용 설정으로 바꿀 때 쓰는 문맥이다(Docs/Design/AnimationGraph 13.3절).
//
// 사용 예:
//   Result<void> ReadCurveSettings(AnimationSettingsReader& reader, CurveSettings& out) noexcept {
//       auto curve = reader.ReadReference("curve", AnimationReferenceKind::Curve);
//       if (!curve) { return Result<void>::Failure(curve.Error()); }
//       out.curve = curve.Value();
//       return Result<void>::Success();
//   }
class ROCKS_ANIMATIONGRAPH_API AnimationSettingsReader {
public:
    AnimationSettingsReader(nodegraph::NodePropertyReader& properties,
                            Span<const AnimationReference> references, NamePool& names,
                            FrameArena& arena) noexcept
        : properties_(properties), references_(references), names_(names), arena_(arena) {
    }

    nodegraph::NodePropertyReader& Properties() noexcept {
        return properties_;
    }

    // 속성 안의 struct를 읽는 문맥이다. properties만 다르고 참조와 이름을 함께 쓴다.
    //
    // 사용 예:
    //   auto opened = reader.Properties().OpenStruct("blend", GeneratedType<Blend>::Schema());
    //   AnimationSettingsReader nested = reader.Nested(opened.Value());
    AnimationSettingsReader Nested(nodegraph::NodePropertyReader& properties) const noexcept {
        return AnimationSettingsReader(properties, references_, names_, arena_);
    }

    // Guid 필드가 가리키는 에셋의 번호다. 종류 안에서 0부터 센 번호이고, 에셋의 참조 배열과
    // AnimationGraphData의 표에 그대로 쓴다. 오류: 필드를 읽지 못함, 참조 표에 없음(고르지 않은
    // 경우도) NotFound.
    Result<uint32> ReadReference(StringView field, AnimationReferenceKind kind) noexcept;

    // Name 필드다. 비어 있으면 빈 이름이다.
    Result<Name> ReadName(StringView field) noexcept;

    // 이름 배열처럼 필드 하나로 읽지 못하는 글자를 이름으로 바꾼다. 오류: 할당 실패.
    Result<Name> InternName(StringView text) noexcept {
        return names_.TryIntern(text);
    }

    // 설정이 가리킬 배열이다. 값 초기화되어 있고 그래프 자료와 함께 없어진다. T는 소멸자가 없어야
    // 한다.
    template <typename T>
    Result<Span<T>> NewArray(usize count) noexcept {
        static_assert(IsTriviallyDestructibleV<T>, "Animation settings have no destructor");
        return arena_.TryNewArray<T>(count);
    }

private:
    nodegraph::NodePropertyReader& properties_;
    Span<const AnimationReference> references_;
    NamePool& names_;
    FrameArena& arena_;
};

} // namespace rocks
