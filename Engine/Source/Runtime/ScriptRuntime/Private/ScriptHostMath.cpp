#include <ScriptRuntime/ScriptHost.h>

#include "ScriptMath.h"
#include "ScriptTagValues.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Object/ConstructionContext.h>
#include <Object/DetachedPath.h>
#include <Object/ObjectBatchPublish.h>
#include <Object/ObjectRegistry.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <Platform/Memory.h>
#include <SparksVm/Vm.h>

// ScriptHost의 수학 미러 필드 읽기·쓰기다(Docs/Design/ScriptRuntime/README.ko.md 12절 EI2f4): 잎
// 멤버 FieldId 캐시, 잎마다 경로 읽기, 상자 하나에 모든 잎을 쓴 뒤 setter 한 번 또는 자리 교환.
namespace rocks {

namespace {

constexpr LogCategory LogScriptHostMath{"ScriptHost"};

// 미러 하나의 잎 FieldId 칸 수다(slot마다 MaxLeafDepth).
constexpr usize LeafIdsPerMirror = script_math::MaxMathSlots * script_math::MaxLeafDepth;

// fields에서 이름이 name인 필드다(없으면 null).
const FieldSchema* FieldNamed(Span<const FieldSchema> fields, const char* name) noexcept {
    const StringView wanted(name);
    for (const FieldSchema& field : fields) {
        if (StringView(field.name.Data(), field.name.Size()) == wanted) {
            return &field;
        }
    }

    return nullptr;
}

// 필드 member에서 잎 i까지의 경로를 steps에 만들고 단계 수를 돌려준다.
usize LeafPath(Guid member, const Guid* ids, usize leaf, PathStep* steps) noexcept {
    usize count = 0;
    steps[count++] = PathStep{member};
    const Guid* entry = ids + leaf * script_math::MaxLeafDepth;
    steps[count++] = PathStep{entry[0]};
    if (!(entry[1] == Guid{})) {
        steps[count++] = PathStep{entry[1]};
    }

    return count;
}

// 잎 하나의 쓰기 값이다(엔진 정밀도 — narrow면 float32).
void LeafValue(const script_math::MathMirror& mirror, double component, FieldValue& out) noexcept {
    if (mirror.narrow) {
        out.kind = ValueKind::Float32;
        out.float32 = static_cast<float>(component);
    } else {
        out.kind = ValueKind::Float64;
        out.float64 = component;
    }
}

// 엔진 정밀도에서 비트가 같은지다(CN-D15 비트 같음 — −0과 +0은 다르다, NaN은 늘 다르다).
bool SameComponent(const script_math::MathMirror& mirror, double current, double next) noexcept {
    if (current != current) {
        return false;
    }

    if (mirror.narrow) {
        return platform::BitCast<uint32>(static_cast<float>(current)) ==
               platform::BitCast<uint32>(static_cast<float>(next));
    }

    return platform::BitCast<uint64>(current) == platform::BitCast<uint64>(next);
}

} // namespace

Result<const Guid*> ScriptHost::MathLeafIds(const script_math::MathMirror& mirror) noexcept {
    using Out = Result<const Guid*>;
    static_assert(MaxValueSlots >= script_math::MaxMathSlots,
                  "a math value must fit the host value slots");
    if (mathLeaves_.IsEmpty()) {
        if (auto made = mathLeaves_.TryResize(script_math::MathMirrorCount * LeafIdsPerMirror);
            !made) {
            return Out::Failure(made.Error());
        }
    }

    const usize index = script_math::MathMirrorIndex(mirror);
    Guid* ids = mathLeaves_.Data() + index * LeafIdsPerMirror;
    if ((mathResolved_ & (1u << index)) != 0) {
        return Out::Success(ids);
    }

    // 잎 이름은 미러 struct 스키마의 멤버 이름이다(CoreValueTypes.h — Transform은 두 단계).
    TypeRegistry& types = registry_->Types();
    auto lease = types.AcquireValueType(mirror.type, TypeKind::Struct);
    if (!lease) {
        return Out::Failure(lease.Error());
    }

    for (usize leaf = 0; leaf < mirror.slots; ++leaf) {
        const script_math::MathLeaf& entry = mirror.leaves[leaf];
        Guid* slot = ids + leaf * script_math::MaxLeafDepth;
        if (entry.outer == nullptr) {
            const FieldSchema* member = FieldNamed(lease.Value().Schema().fields, entry.member);
            if (member == nullptr) {
                return Out::Failure(ErrorCode::NotFound);
            }

            slot[0] = member->id;
            slot[1] = Guid{};
            continue;
        }

        const FieldSchema* outer = FieldNamed(lease.Value().Schema().fields, entry.outer);
        if (outer == nullptr) {
            return Out::Failure(ErrorCode::NotFound);
        }

        auto inner = types.AcquireValueType(outer->value.type, TypeKind::Struct);
        if (!inner) {
            return Out::Failure(inner.Error());
        }

        const FieldSchema* member = FieldNamed(inner.Value().Schema().fields, entry.member);
        if (member == nullptr) {
            return Out::Failure(ErrorCode::NotFound);
        }

        slot[0] = outer->id;
        slot[1] = member->id;
    }

    mathResolved_ |= 1u << index;
    return Out::Success(ids);
}

Result<void> ScriptHost::ReadMathField(ObjectHandle object, const Binding& binding,
                                       double* out) noexcept {
    const script_math::MathMirror& mirror = *binding.mirror;
    auto ids = MathLeafIds(mirror);
    if (!ids) {
        return Result<void>::Failure(ids.Error());
    }

    // 소유 스레드 안이라 잎 사이에 값이 바뀌지 않는다. getter 필드는 잎마다 getter 값이다(한계 —
    // getter가 잎 수만큼 불린다, 12절 EI2f4).
    for (usize leaf = 0; leaf < mirror.slots; ++leaf) {
        PathStep steps[1 + script_math::MaxLeafDepth];
        const usize count = LeafPath(binding.member, ids.Value(), leaf, steps);
        FieldValue value(*allocator_);
        auto read = PathRead(*registry_, access_, object,
                             PropertyPath{Span<const PathStep>(steps, count)}, value);
        if (!read) {
            return read;
        }

        if (value.kind == ValueKind::Float32) {
            out[leaf] = value.float32;
        } else if (value.kind == ValueKind::Float64) {
            out[leaf] = value.float64;
        } else {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }
    }

    return Result<void>::Success();
}

Result<uint8> ScriptHost::FieldWriteKind(const PathTarget& target, Guid field) noexcept {
    // 필드 연산표로 쓰기 방식을 고른다(실제 타입 — 파생 객체의 상속 필드도 같은 FieldId). staged
    // 객체(EI2f9 재생)는 그 트랜잭션이, Registry 밖 객체(Raw — 기록 모드)는 그 lease가 타입을 안다.
    auto lease =
        target.GetKind() == PathTarget::Kind::Staged
            ? target.Transaction()->AcquireType(target.Object())
        : target.GetKind() == PathTarget::Kind::Raw
            ? (target.Lease() != nullptr ? target.Lease()->Clone()
                                         : Result<TypeLease>::Failure(ErrorCode::InvalidArgument))
            : registry_->AcquireType(access_, target.Object());
    if (!lease) {
        return Result<uint8>::Failure(lease.Error());
    }

    const usize index = lease.Value().FieldIndex(field);
    if (index == TypeLease::NoField) {
        return Result<uint8>::Failure(ErrorCode::NotFound);
    }

    const RuntimeFieldOps* ops = lease.Value().FieldOps(index);
    if (ops != nullptr && ops->external != nullptr) {
        // 객체 밖 필드는 멤버마다 host 왕복·부분 확정이 생긴다(스크립트 필드의 aggregate는 f8).
        return Result<uint8>::Failure(ErrorCode::Unsupported);
    }

    uint8 kind = 0;
    if (ops != nullptr && ops->setter != nullptr) {
        kind |= SetterField;
    }

    if (ops != nullptr && ops->getter != nullptr) {
        kind |= GetterField;
    }

    return Result<uint8>::Success(kind);
}

sparks::VmFaultKind ScriptHost::WriteMathField(sparks::VmHostCall& call, const Binding& binding,
                                               const PathTarget& target) noexcept {
    const script_math::MathMirror& mirror = *binding.mirror;
    double values[script_math::MaxMathSlots] = {};
    if (call.Scalars().Size() < mirror.slots) {
        return Fault(call, binding, "read the script value window", ErrorCode::InvalidArgument);
    }

    if (!script_math::ValuesFromSlots(mirror, call.Scalars().Data(), values)) {
        return Fault(call, binding, "convert a script value", ErrorCode::InvalidArgument);
    }

    auto kind = FieldWriteKind(target, binding.member);
    if (!kind) {
        return Fault(call, binding, "write the field", kind.Error());
    }

    // 일반 필드는 같은 값이면 쓰지 않는다(통지 없음). setter 필드는 setter의 같은 값 규칙, getter
    // 필드는 getter 값이 같아도 메모리가 다를 수 있어 늘 쓴다(CN-D25). staged 객체는 늘 쓴다.
    if (kind.Value() == 0 && target.GetKind() == PathTarget::Kind::Object) {
        double current[script_math::MaxMathSlots] = {};
        bool same = static_cast<bool>(ReadMathField(target.Object(), binding, current));
        for (usize leaf = 0; same && leaf < mirror.slots; ++leaf) {
            same = SameComponent(mirror, current[leaf], values[leaf]);
        }

        if (same) {
            return sparks::VmFaultKind::None;
        }
    }

    AggregateSource source;
    source.math = values;
    return CommitAggregate(call, binding, target, (kind.Value() & SetterField) != 0, source);
}

Result<void> ScriptHost::WriteAggregate(const PathTarget& target, const Binding& binding,
                                        const AggregateSource& source) noexcept {
    const PathStep top{binding.member};
    const PropertyPath topPath{Span<const PathStep>(&top, 1)};
    // Optional 필드(12절 EI2f5e): 없음이면 Reset하고 멤버를 쓰지 않는다. 있음이면 unset일 때만
    // Emplace한다(이미 set이면 Emplace가 기본값으로 덮는다 — 숨은 멤버는 옛 값으로 남긴다).
    Result<void> written = Result<void>::Success();
    if (source.optional && !source.present) {
        return PathResetOptional(*registry_, access_, target, topPath);
    }

    if (source.optional) {
        auto set = PathIsOptionalSet(*registry_, access_, target, topPath);
        written = !set          ? Result<void>::Failure(set.Error())
                  : set.Value() ? Result<void>::Success()
                                : PathEmplaceOptional(*registry_, access_, target, topPath);
    }

    if (written && source.tagWrite != 0) {
        // 태그 저장 값(18장 22.5절 a2-D3): Tag는 id 하나, TagSet은 비운 뒤 원소마다.
        PathStep steps[MaxPropertyPathSteps];
        steps[0] = top;
        written = source.tagWrite == static_cast<uint8>(script_tags::TagValueKind::Tag)
                      ? WriteTagAt(target, steps, 1, source.tags[0])
                      : WriteTagSetAt(target, steps, 1, source.tags);
    } else if (written && source.math != nullptr) {
        const script_math::MathMirror& mirror = *binding.mirror;
        auto ids = MathLeafIds(mirror);
        written = ids ? Result<void>::Success() : Result<void>::Failure(ids.Error());
        for (usize leaf = 0; written && leaf < mirror.slots; ++leaf) {
            PathStep steps[1 + script_math::MaxLeafDepth];
            const usize count = LeafPath(binding.member, ids.Value(), leaf, steps);
            FieldValue value(*allocator_);
            LeafValue(mirror, source.math[leaf], value);
            written = PathWrite(*registry_, access_, target,
                                PropertyPath{Span<const PathStep>(steps, count)}, value);
        }
    } else if (written && source.containerWrite) {
        // 컨테이너는 Clear 뒤 원소마다 넣는다(12절 EI2f6a).
        written = FillContainer(target, binding, source.container);
    } else if (written) {
        PathStep steps[MaxPropertyPathSteps];
        steps[0] = top;
        written = WriteStructMembers(target, steps, 1, source.layout, *source.structure);
    }

    return written;
}

sparks::VmFaultKind ScriptHost::CommitAggregate(sparks::VmHostCall& call, const Binding& binding,
                                                const PathTarget& target, bool setter,
                                                const AggregateSource& source) noexcept {
    // 생성 쓰기 대상(staged·Raw — 공개 전·Registry 밖, 통지·setter 없음)도 상자 하나에 쓴 뒤
    // 붙인다: 붙이기가 값 트리의 struct 검증 hook을 부른다(멤버마다 제자리에 쓰면 struct 단위
    // 불변식을 건너뛴다). 값 거부도 실패다(기본값은 계약 — f9-D5).
    if (IsConstructionTarget(target)) {
        const PathStep top{binding.member};
        const PropertyPath topPath{Span<const PathStep>(&top, 1)};
        DetachedValue box(registry_->ObjectAllocator());
        Result<void> staged = PathDetach(*registry_, access_, target, topPath, box);
        if (staged) {
            staged = WriteAggregate(PathTarget::Value(box), binding, source);
        }

        PreparedAttach prepared;
        if (staged) {
            staged = PathPrepareAttach(*registry_, access_, target, topPath, box, prepared);
        }

        if (staged) {
            staged = prepared.Publish();
        }

        if (staged) {
            return sparks::VmFaultKind::None;
        }

        return Fault(call, binding, "write the field", staged.Error());
    }

    // 상자 하나에 모든 멤버를 쓴다(멤버마다 객체에 쓰면 getter 필드는 쓸 때마다 getter 값으로 다시
    // 분리돼 메모리가 어긋나고, setter 필드는 setter가 중간 값을 본다). 분리 전 변경 표지를 넣기
    // 직전에 대조한다(12절 EI2f4·EI2f5c).
    const ObjectHandle object = target.Object();
    auto stamp = registry_->MutationStamp(access_, object);
    if (!stamp) {
        return Fault(call, binding, "write the field", stamp.Error());
    }

    const PathStep top{binding.member};
    const PropertyPath topPath{Span<const PathStep>(&top, 1)};
    DetachedValue box(registry_->ObjectAllocator());
    Result<void> written = PathDetach(*registry_, access_, object, topPath, box);
    if (setter) {
        box.AcceptReadOnlyWrites(); // setter가 검증한다(CN-D14)
    }

    if (written) {
        written = WriteAggregate(PathTarget::Value(box), binding, source);
    }

    if (written && setter) {
        // setter를 한 번 부른다(통지는 setter가 낸다 — 클래스 기본값 되돌리기와 같다).
        written = PathCommitThroughSetter(*registry_, access_, object, box, stamp.Value());
    } else if (written) {
        // 상자를 자리와 맞바꾼다(대입 묶음과 같은 순서 — 자리 찾기·ReadOnly 판정, owner Borrow 아래
        // 묶음 게시 구간에서 무할당 교환). 묶음 게시 안의 게시는 통지하지 않으므로 끝난 뒤 알린다.
        PreparedAttach prepared;
        written = PathPrepareAttach(*registry_, access_, object, topPath, box, prepared);
        if (written) {
            auto owner = registry_->Resolve(access_, object);
            if (!owner) {
                written = Result<void>::Failure(owner.Error());
            } else {
                auto batch = registry_->BeginBatchPublish(access_, object, stamp.Value(), {}, {});
                if (!batch) {
                    written = Result<void>::Failure(batch.Error());
                } else {
                    prepared.Publish(batch.Value());
                    batch.Value().End();
                }
            }
        }

        if (written) {
            // 게시는 끝났으므로 통지의 실패는 결과를 바꾸지 않는다.
            (void)registry_->NotifyIfTarget(access_, object, binding.member);
        }
    }

    if (written) {
        return sparks::VmFaultKind::None;
    }

    // 값 거부(setter·값 검증의 InvalidArgument)는 원인 경고 뒤 값을 두고 이어 간다(SparksBinding
    // B33 — 단일 값 쓰기와 같다).
    if (written.Error() == ErrorCode::InvalidArgument) {
        Log::Warning(LogScriptHostMath,
                     "Script assignment to engine field '{Member}' was rejected ({Error}); the "
                     "field keeps its value",
                     binding.name, ErrorCodeName(written.Error()));
        return sparks::VmFaultKind::None;
    }

    return Fault(call, binding, "write the field", written.Error());
}

} // namespace rocks
