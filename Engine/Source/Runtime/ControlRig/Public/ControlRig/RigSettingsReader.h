#pragma once

#include <Base/TypeTraits.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks {

// 노드의 속성을 실행용 설정으로 바꿀 때 쓰는 문맥이다.
//
// 사용 예:
//   Result<void> ReadEaseSettings(RigSettingsReader& reader, EaseSettings& out) noexcept {
//       auto power = reader.Properties().ReadDouble("power", 2.0);
//       if (!power) { return Result<void>::Failure(power.Error()); }
//       out.power = power.Value();
//       return Result<void>::Success();
//   }
class RigSettingsReader {
public:
    RigSettingsReader(nodegraph::NodePropertyReader& properties, NamePool& names,
                      FrameArena& arena) noexcept
        : properties_(properties), names_(names), arena_(arena) {
    }

    RigSettingsReader(const RigSettingsReader&) = delete;
    RigSettingsReader& operator=(const RigSettingsReader&) = delete;

    // 속성 안의 struct를 읽는 문맥이다. properties만 다르다.
    //
    // 사용 예:
    //   auto item = items.Value().Element(index);
    //   RigSettingsReader nested = reader.Nested(item.Value());
    RigSettingsReader Nested(nodegraph::NodePropertyReader& properties) const noexcept {
        return RigSettingsReader(properties, names_, arena_);
    }

    // 여기서 읽은 글자와 바이트는 연결이 끝나면 없어진다. 설정에 두려면 NewArray에 옮긴다. 이름은
    // ReadName으로 읽는다.
    nodegraph::NodePropertyReader& Properties() noexcept {
        return properties_;
    }

    // Name 필드다. 비어 있으면 빈 이름이다.
    Result<Name> ReadName(StringView field) noexcept {
        auto text = properties_.ReadText(field);
        return text ? names_.TryIntern(text.Value()) : Result<Name>::Failure(text.Error());
    }

    // Name의 배열 필드다. 오류: maxCount보다 많으면 CapacityExceeded, 할당 실패.
    ROCKS_CONTROLRIG_API Result<Span<const Name>> ReadNameArray(StringView field,
                                                                usize maxCount) noexcept;

    // 설정이 가리킬 배열이다. 값 초기화되어 있고 프로그램과 함께 없어진다. T는 소멸자가 없어야
    // 한다. count가 속성에서 온 수면 부르기 전에 노드의 한도를 넘는지 본다. 쿠킹한 파일의 수를
    // 그대로 넘기면 손상된 파일이 메모리를 모두 차지한다.
    template <typename T>
    Result<Span<T>> NewArray(usize count) noexcept {
        static_assert(IsTriviallyDestructibleV<T>, "Rig settings have no destructor");
        return arena_.TryNewArray<T>(count);
    }

private:
    nodegraph::NodePropertyReader& properties_;
    NamePool& names_;
    FrameArena& arena_;
};

} // namespace rocks
