#pragma once

#include <Base/TypeTraits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <PoseRetarget/PoseRetargetIssue.h>
#include <PoseRetarget/RetargetFieldPath.h>
#include <PoseRetarget/RetargetRigNames.h>
#include <PoseRetarget/RetargetSide.h>

namespace rocks {

class ObjectRegistry;

// step이 자기 칸을 검사할 때 쓰는 것이다(RetargetStepDefinition::Validate). 아래 함수는 칸이
// 잘못이면 그 자리를 적고 이어 간다.
//
//   context.Check("settings", settings);
//   for (usize index = 0; index < settings.pins.Size(); ++index) {
//       context.NeedBone({"settings.pins", index, "to"}, settings.pins[index].to);
//   }
class ROCKS_POSERETARGET_API RetargetValidateContext {
public:
    // 견줄 이름과, 잘못을 적을 자리다. 모두 context보다 오래 살아야 한다.
    struct Input {
        ObjectRegistry& assets;
        const ObjectAccessContext& access;
        RetargetRigNames source;
        RetargetRigNames target;
        // 대상의 리타깃 pose다.
        Span<const Name> poses;
        uint32 step = PoseRetargetIssue::None;
        uint32 goalStep = PoseRetargetIssue::None;
        uint32 profile = PoseRetargetIssue::None;
        Array<PoseRetargetIssue>& out;
    };

    explicit RetargetValidateContext(const Input& input) noexcept : input_(input) {
    }

    RetargetValidateContext(const RetargetValidateContext&) = delete;
    RetargetValidateContext& operator=(const RetargetValidateContext&) = delete;

    // 에셋 참조를 스스로 볼 때 쓴다.
    ObjectRegistry& Assets() const noexcept {
        return input_.assets;
    }

    const ObjectAccessContext& Access() const noexcept {
        return input_.access;
    }

    // 리플렉션한 value의 칸을, 안에 든 구조체와 목록까지 본다. 유한하지 않은 수와 Vec3, 길이가 0인
    // 회전을 알린다. 목록의 항목에 chain이라는 칸이 있으면 대상 rig의 사슬이어야 하고, 이름이
    // chains인 목록에서는 한 번만 적어야 한다. 이름, 글자, 에셋 참조와 그 밖의 형식은 보지 않으므로
    // 아래 함수로 따로 본다. 부르는 곳은 T의 생성 헤더를 include한다.
    template <class T>
    void Check(StringView field, const T& value) noexcept {
        CheckValue(Link{nullptr, field}, value);
    }

    // 본 이름이 있어야 한다. 메시에 있는지는 연결할 때 본다.
    void NeedBone(const RetargetFieldPath& field, Name bone) noexcept;
    // 비우면 rig의 골반(루트)을 쓰는 칸이다. 둘 다 비었으면 알린다.
    void NeedBoneOrPelvis(const RetargetFieldPath& field, Name bone, RetargetSide side) noexcept;
    void NeedBoneOrRoot(const RetargetFieldPath& field, Name bone, RetargetSide side) noexcept;
    // 그쪽 rig의 사슬이어야 한다.
    void NeedChain(const RetargetFieldPath& field, Name chain,
                   RetargetSide side = RetargetSide::Target) noexcept;
    // 대상의 리타깃 pose여야 한다.
    void NeedPose(const RetargetFieldPath& field, Name pose) noexcept;
    // 읽을 수 있는 IkRig여야 한다. 비워도 되는 칸은 비었을 때 부르지 않는다.
    void NeedRig(const RetargetFieldPath& field, ObjectHandle rig) noexcept;
    // 그 밖의 잘못을 적는다. message는 영어로 적고, 부르는 동안만 있으면 된다. 예:
    //   context.AddProblem("settings.copiesScale", "the source has no scale to copy");
    void AddProblem(const RetargetFieldPath& field, StringView message) noexcept;
    void Add(PoseRetargetIssue::Kind kind, const RetargetFieldPath& field) noexcept;

    // 그쪽 rig에 있는 사슬인지다. rig를 읽지 못했으면 거짓이다.
    bool HasChain(Name chain, RetargetSide side = RetargetSide::Target) const noexcept;

    // 잘못을 모두 적었는지다. 오류: OutOfMemory.
    Result<void> Finish() const noexcept;

private:
    // 도는 칸까지의 길이다. 잘못이 있을 때만 글자로 만든다.
    struct Link {
        const Link* parent = nullptr;
        // 비어 있으면 parent의 item번째 항목이다.
        StringView field;
        usize item = 0;
    };

    // 생성 코드가 칸마다 Field를 부른다.
    struct FieldVisitor {
        template <class T>
        void Field(const char* name, const T& value) noexcept {
            context.CheckValue(Link{&owner, StringView(name)}, value);
        }

        RetargetValidateContext& context;
        const Link& owner;
    };

    template <class T>
    void CheckValue(const Link& at, const T& value) noexcept {
        if constexpr (IsFloatingPointV<T>) {
            AddWrong(at, math::IsFinite(value));
        } else if constexpr (IsSameV<T, Vec3> || IsSameV<T, Vec3d>) {
            AddWrong(at, value.IsFinite());
        } else if constexpr (IsSameV<T, Quat> || IsSameV<T, Quatd>) {
            AddWrong(at, value.TryNormalize().IsOk());
        } else if constexpr (ReflectedDeclarationV<T>) {
            FieldVisitor visitor{*this, at};
            GeneratedType<T>::VisitFields(value, visitor);
        }
    }

    template <class T>
    void CheckValue(const Link& at, const Array<T>& items) noexcept {
        for (usize index = 0; index < items.Size(); ++index) {
            const Link item{&at, {}, index};
            if constexpr (requires { items[index].chain; }) {
                bool isRepeated = false;
                for (usize before = 0; before < index && at.field == "chains"; ++before) {
                    isRepeated = isRepeated || items[before].chain == items[index].chain;
                }

                CheckChain(Link{&item, "chain"}, items[index].chain, isRepeated);
            }

            CheckValue(item, items[index]);
        }
    }

    void AddWrong(const Link& at, bool isRight) noexcept;
    void CheckChain(const Link& at, Name chain, bool isRepeated) noexcept;
    void AddIssue(PoseRetargetIssue::Kind kind, const RetargetFieldPath& field,
                  StringView message) noexcept;
    void AddIssue(PoseRetargetIssue::Kind kind, const StringBuilderBase& path,
                  StringView message = {}) noexcept;
    void AddIssue(PoseRetargetIssue::Kind kind, const Link& at) noexcept;
    static void AppendLink(const Link& link, StringBuilderBase& out) noexcept;
    bool FindChainIssue(Name chain, RetargetSide side,
                        PoseRetargetIssue::Kind& kind) const noexcept;

    const RetargetRigNames& Rig(RetargetSide side) const noexcept {
        return side == RetargetSide::Source ? input_.source : input_.target;
    }

    Input input_;
    ErrorCode error_ = ErrorCode::None;
};

} // namespace rocks
