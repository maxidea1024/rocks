#include <Base/Compiler.h>
#include <ControlRigTools/ControlRigModuleMirror.h>

#include "ControlRigConnectorSearch.h"
#include "ControlRigModuleEdit.h"
#include "ControlRigModuleNames.h"

#include <ControlRig/ControlRigModuleRigs.h>
#include <ControlRig/ControlRigValue.generated.h>
#include <ControlRig/RigTransformMath.h>
#include <ControlRig/RigValueTraits.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ValueCopy.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {
namespace control_rig_module_mirror {

using Change = ControlRigModuleChange;
using Draft = ControlRigModuleDraft;
using Mirrored = Result<void>;

uint32 AxisIndex(RigAxis axis) noexcept {
    return static_cast<uint32>(axis) % 3;
}

Vec3d ReadPoint(const double* numbers) noexcept {
    return Vec3d(numbers[0], numbers[1], numbers[2]);
}

// 0의 부호를 버린다. 뒤집어도 같은 값인지 견주고, 저장한 글에 -0이 남지 않게 한다.
bool Write(double value, double& out) noexcept {
    const bool isChanged = out != value;
    out = value == 0.0 ? 0.0 : value;
    return isChanged;
}

bool MirrorPoint(double* numbers, uint32 axis) noexcept {
    const Vec3d point = ReflectRigPoint(ReadPoint(numbers), axis);
    const bool isXChanged = Write(point.x, numbers[0]);
    const bool isYChanged = Write(point.y, numbers[1]);
    const bool isZChanged = Write(point.z, numbers[2]);
    return isXChanged || isYChanged || isZChanged;
}

// 변환의 수는 회전 넷, 이동 셋, 크기 셋이다(ReadRigValue).
bool MirrorTransform(double* numbers, uint32 axis, uint32 flip) noexcept {
    const Quatd rotation =
        ReflectRigRotation(Quatd(numbers[0], numbers[1], numbers[2], numbers[3]), axis, flip);
    bool isChanged = Write(rotation.x, numbers[0]);
    isChanged = Write(rotation.y, numbers[1]) || isChanged;
    isChanged = Write(rotation.z, numbers[2]) || isChanged;
    isChanged = Write(rotation.w, numbers[3]) || isChanged;
    return MirrorPoint(numbers + 4, axis) || isChanged;
}

class ModuleMirror {
public:
    ModuleMirror(Draft& draft, const ControlRigModuleMirrorOptions& options,
                 ControlRigModuleEditResult& result) noexcept
        : draft_(draft), options_(options), result_(result),
          sourceCount_(static_cast<uint32>(draft.Entries().Size())), copies_(draft.GetAllocator()),
          rigs_(draft.GetAllocator()), instance_(draft.GetAllocator()) {
    }

    Mirrored Mirror(uint32 module) noexcept;

private:
    // 베끼기 전의 rig를 끝까지 만든다. 밖의 요소가 있는지 여기서 본다.
    Mirrored Build() noexcept;
    Mirrored CopyModules(uint32 module) noexcept;
    Mirrored FixParent(uint32 source) noexcept;
    Mirrored FixConnections(uint32 source) noexcept;
    Mirrored FixBindings(uint32 source) noexcept;
    Mirrored FixValues(uint32 source) noexcept;
    Mirrored MirrorValue(uint32 source, const ControlRigVariable& variable) noexcept;

    bool IsCopied(uint32 source) const noexcept {
        return source < sourceCount_ && copies_[source] != Draft::None;
    }

    ControlRigModuleDraftEntry& Copy(uint32 source) noexcept {
        return draft_.Entries()[copies_[source]];
    }

    // 글자를 바꾼 이름을 out에 쓴다.
    Mirrored Replace(StringView text, StringBuilder<>& out) const noexcept;
    // 글자를 바꾼 이름이다. 아무도 쓴 적이 없는 이름이면 빈 이름이다.
    Result<Name> OtherSide(Name name) const noexcept;
    // 모듈이 내놓은 변수나 바탕(None)의 변수다. 받을 수 없으면 nullptr다.
    const ControlRigVariable* FindSource(uint32 module, Name variable) const noexcept;
    // 베낀 모듈이 key 대신 가리킬 요소다.
    Result<RigElementKey> TargetOf(const RigElementKey& key) noexcept;

    Draft& draft_;
    const ControlRigModuleMirrorOptions& options_;
    ControlRigModuleEditResult& result_;
    // 베끼기 전의 모듈의 수다.
    uint32 sourceCount_ = 0;
    // 원래 모듈마다 베낀 것의 번호다. 베끼지 않았으면 None이다.
    Array<uint32> copies_;
    ControlRigModuleRigs rigs_;
    ControlRigInstance instance_;
};

Mirrored ModuleMirror::Mirror(uint32 module) noexcept {
    if (auto built = Build(); !built) {
        return built;
    }

    if (auto copied = CopyModules(module); !copied) {
        return copied;
    }

    // 배열을 고치면 앞에서 연 목록의 보기를 쓸 수 없으므로 rig만 읽는다.
    if (auto opened = draft_.OpenRigs(rigs_); !opened) {
        return opened;
    }

    using Step = Mirrored (ModuleMirror::*)(uint32) noexcept;
    constexpr Step Steps[] = {&ModuleMirror::FixConnections, &ModuleMirror::FixParent,
                              &ModuleMirror::FixBindings, &ModuleMirror::FixValues};
    for (uint32 source = 0; source < sourceCount_; ++source) {
        for (const Step step : Steps) {
            if (!IsCopied(source)) {
                break;
            }

            if (auto done = (this->*step)(source); !done) {
                return done;
            }
        }
    }

    result_.module = Copy(module).name;
    return draft_.DropBroken(result_.changes);
}

Mirrored ModuleMirror::Build() noexcept {
    uint32 unused = 0;
    if (auto bound = BindDraft(draft_, Draft::None, instance_, unused); !bound) {
        return bound;
    }

    const RigExecuteResult built = instance_.Execute(RigEvent::Construction, RigExecuteInput{});
    if (built.isOutOfMemory) {
        return Mirrored::Failure(ErrorCode::OutOfMemory);
    }

    return built.isComplete ? Mirrored::Success() : Mirrored::Failure(ErrorCode::CapacityExceeded);
}

Mirrored ModuleMirror::CopyModules(uint32 module) noexcept {
    const ControlRigModuleEditContext& context = draft_.Context();
    for (uint32 source = 0; source < sourceCount_; ++source) {
        const bool isCopied = draft_.IsUnder(source, module);
        const auto copy = static_cast<uint32>(draft_.Entries().Size());
        if (auto pushed = copies_.TryPushBack(isCopied ? copy : Draft::None); !pushed) {
            return pushed;
        }

        if (!isCopied) {
            continue;
        }

        const ControlRigModuleDraftEntry& original = draft_.Entries()[source];
        ControlRigModuleDraftEntry entry(draft_.GetAllocator());
        if (auto copied = entry.CopyFrom(original.View(), original.rig, draft_.GetAllocator());
            !copied) {
            return copied;
        }

        auto lease = context.names.Acquire(original.name);
        if (!lease) {
            return Mirrored::Failure(lease.Error());
        }

        StringBuilder<> wanted(draft_.GetAllocator());
        if (auto replaced = Replace(lease.Value().View(), wanted); !replaced) {
            return replaced;
        }

        auto name = ChooseModuleName(draft_, wanted.View());
        if (!name) {
            return Mirrored::Failure(name.Error());
        }

        entry.name = name.Value();
        if (auto pushed = draft_.Entries().TryPushBack(Move(entry)); !pushed) {
            return pushed;
        }
    }

    return Mirrored::Success();
}

Mirrored ModuleMirror::Replace(StringView text, StringBuilder<>& out) const noexcept {
    const usize width = options_.search.ByteCount();
    usize next = 0;
    while (width != 0 && next < text.ByteCount()) {
        const usize found = text.Find(options_.search, StringComparison::CaseSensitive,
                                      StringSearchDirection::FromStart, next);
        if (found == StringView::NotFound) {
            break;
        }

        if (auto appended = out.TryAppendFormat(
                "{}{}", StringView(text.Data() + next, found - next), options_.replacement);
            !appended) {
            return appended;
        }

        next = found + width;
    }

    return out.TryAppend(StringView(text.Data() + next, text.ByteCount() - next));
}

Result<Name> ModuleMirror::OtherSide(Name name) const noexcept {
    NamePool& names = draft_.Context().names;
    auto lease = names.Acquire(name);
    if (!lease) {
        return Result<Name>::Failure(lease.Error());
    }

    StringBuilder<> text(draft_.GetAllocator());
    if (auto replaced = Replace(lease.Value().View(), text); !replaced) {
        return Result<Name>::Failure(replaced.Error());
    }

    if (text.View().IsEmpty()) {
        return Result<Name>::Success(Name());
    }

    auto found = names.TryFind(text.View());
    return !found && found.Error() == ErrorCode::NotFound ? Result<Name>::Success(Name())
                                                          : Move(found);
}

Result<RigElementKey> ModuleMirror::TargetOf(const RigElementKey& key) noexcept {
    using Found = Result<RigElementKey>;
    auto owner = draft_.OwnerOf(key);
    if (!owner) {
        return Found::Failure(owner.Error());
    }

    if (owner.Value() != Draft::None && IsCopied(owner.Value())) {
        return WithModuleName(key, Copy(owner.Value()).name, draft_.Context().names,
                              draft_.GetAllocator());
    }

    auto name = OtherSide(key.name);
    if (!name) {
        return Found::Failure(name.Error());
    }

    const RigElementKey other{key.kind, name.Value()};
    return Found::Success(instance_.Hierarchy().Find(other) != RigHierarchy::NoElement ? other
                                                                                       : key);
}

Mirrored ModuleMirror::FixConnections(uint32 source) noexcept {
    for (ControlRigModuleConnection& connection : Copy(source).connections) {
        const auto mentions = [&](const RigElementKey& key) noexcept {
            for (const ControlRigTarget& target : connection.targets) {
                if (target.Key() == key) {
                    return true;
                }
            }

            return false;
        };
        for (ControlRigTarget& target : connection.targets) {
            auto found = TargetOf(target.Key());
            if (!found) {
                return Mirrored::Failure(found.Error());
            }

            // 두 쪽을 함께 이은 커넥터면 바꿀 때 같은 요소를 두 번 잇게 된다.
            if (!mentions(found.Value())) {
                target.name = found.Value().name;
            }
        }
    }

    return Mirrored::Success();
}

const ControlRigVariable* ModuleMirror::FindSource(uint32 module, Name variable) const noexcept {
    const bool isOwn = module == Draft::None;
    const ControlRig* const rig = isOwn ? &draft_.Rig() : rigs_.Views()[module].rig;
    if (rig == nullptr) {
        return nullptr;
    }

    for (const ControlRigVariable& each : rig->variables) {
        if (each.name == variable) {
            return isOwn || each.isPublic ? &each : nullptr;
        }
    }

    return nullptr;
}

// 기본 커넥터가 이은 요소의 모듈이 부모다. 잇지 않았거나 바탕의 요소면 원래 부모의 다른 쪽이다.
Mirrored ModuleMirror::FixParent(uint32 source) noexcept {
    ControlRigModuleDraftEntry& copy = Copy(source);
    const uint32 parent = draft_.Find(copy.parent);
    if (parent != Draft::None && IsCopied(parent)) {
        copy.parent = Copy(parent).name;
        return Mirrored::Success();
    }

    auto primary = FindRigConnector(draft_, copies_[source], Name());
    if (!primary) {
        return Mirrored::Failure(primary.Error());
    }

    const usize connection = copy.FindConnection(primary.Value().name);
    if (connection < copy.connections.Size() && !copy.connections[connection].targets.IsEmpty()) {
        auto owner = draft_.OwnerOf(copy.connections[connection].targets[0].Key());
        if (!owner) {
            return Mirrored::Failure(owner.Error());
        }

        if (owner.Value() != Draft::None) {
            copy.parent = draft_.Entries()[owner.Value()].name;
            return Mirrored::Success();
        }
    }

    if (parent == Draft::None) {
        return Mirrored::Success();
    }

    auto name = OtherSide(copy.parent);
    if (!name) {
        return Mirrored::Failure(name.Error());
    }

    if (draft_.Find(name.Value()) != Draft::None) {
        copy.parent = name.Value();
    }

    return Mirrored::Success();
}

Mirrored ModuleMirror::FixBindings(uint32 source) noexcept {
    for (ControlRigModuleBinding& binding : Copy(source).bindings) {
        const uint32 module = draft_.Find(binding.sourceModule);
        if (module != Draft::None && IsCopied(module)) {
            binding.sourceModule = Copy(module).name;
            continue;
        }

        const bool isOwn = binding.sourceModule.IsNone();
        const ControlRigVariable* const original =
            isOwn || module != Draft::None ? FindSource(module, binding.sourceVariable) : nullptr;
        if (original == nullptr) {
            continue;
        }

        auto otherModule = OtherSide(binding.sourceModule);
        auto otherVariable = OtherSide(binding.sourceVariable);
        if (!otherModule || !otherVariable) {
            return Mirrored::Failure(!otherModule ? otherModule.Error() : otherVariable.Error());
        }

        // 모듈과 변수의 이름을 함께 바꾼 것, 모듈만 바꾼 것, 변수만 바꾼 것의 차례로 본다. 바탕의
        // 변수면 모듈은 없다.
        struct Source {
            uint32 module;
            Name variable;
        };
        const uint32 other = isOwn ? Draft::None : draft_.Find(otherModule.Value());
        const Source sources[] = {{other, otherVariable.Value()},
                                  {other, binding.sourceVariable},
                                  {module, otherVariable.Value()}};
        for (const Source& each : sources) {
            if (!isOwn && each.module == Draft::None) {
                continue;
            }

            const ControlRigVariable* const found = FindSource(each.module, each.variable);
            if (found == nullptr || found->type != original->type ||
                found->isArray != original->isArray || found->enumType != original->enumType) {
                continue;
            }

            binding.sourceVariable = found->name;
            binding.sourceModule = isOwn ? Name() : draft_.Entries()[each.module].name;
            break;
        }
    }

    return Mirrored::Success();
}

Mirrored ModuleMirror::FixValues(uint32 source) noexcept {
    for (ControlRigModuleValue& value : Copy(source).values) {
        auto fixed = VisitRigElements(
            value.type, value.value, [&](usize index, const RigElementKey& key) noexcept {
                auto found = TargetOf(key);
                if (found) {
                    value.value.names[index] = found.Value().name;
                }

                return found ? Mirrored::Success() : Mirrored::Failure(found.Error());
            });
        if (!fixed) {
            return fixed;
        }
    }

    const ControlRig* const rig = rigs_.Views()[source].rig;
    if (rig == nullptr) {
        return Mirrored::Success();
    }

    for (const ControlRigVariable& variable : rig->variables) {
        if (!variable.isPublic ||
            (variable.type != RigValueType::Vec3 && variable.type != RigValueType::Transform)) {
            continue;
        }

        if (auto mirrored = MirrorValue(source, variable); !mirrored) {
            return mirrored;
        }
    }

    return Mirrored::Success();
}

Mirrored ModuleMirror::MirrorValue(uint32 source, const ControlRigVariable& variable) noexcept {
    ControlRigModuleDraftEntry& copy = Copy(source);
    for (const ControlRigModuleBinding& binding : copy.bindings) {
        if (binding.variable == variable.name) {
            return Mirrored::Success();
        }
    }

    ControlRigModuleValue* given = nullptr;
    for (ControlRigModuleValue& value : copy.values) {
        if (value.variable == variable.name && value.type == variable.type &&
            value.isArray == variable.isArray) {
            given = &value;
            break;
        }
    }

    Allocator& allocator = draft_.GetAllocator();
    ControlRigModuleValue mirrored(allocator);
    mirrored.variable = variable.name;
    mirrored.type = variable.type;
    mirrored.isArray = variable.isArray;
    if (auto copied = detail::TryCopyValue(
            mirrored.value, given != nullptr ? given->value : variable.defaultValue, allocator);
        !copied) {
        return copied;
    }

    Array<double>& numbers = mirrored.value.numbers;
    if (numbers.IsEmpty() && !variable.isArray && variable.type == RigValueType::Transform) {
        // 비워 둔 변환은 항등이고, 그것의 회전은 뒤집으면 달라진다.
        constexpr double Identity[] = {0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0, 1.0, 1.0};
        if (auto appended = numbers.TryAppend(Identity); !appended) {
            return appended;
        }
    }

    const usize width = RigValueLayoutOf(variable.type).numberCount;
    const uint32 axis = AxisIndex(options_.mirrorAxis);
    const uint32 flip = AxisIndex(options_.flipAxis);
    bool isChanged = false;
    for (usize first = 0; first + width <= numbers.Size(); first += width) {
        double* const element = numbers.Data() + first;
        const bool isElementChanged = variable.type == RigValueType::Vec3
                                          ? MirrorPoint(element, axis)
                                          : MirrorTransform(element, axis, flip);
        isChanged = isChanged || isElementChanged;
    }

    if (!isChanged) {
        return Mirrored::Success();
    }

    if (given != nullptr) {
        *given = Move(mirrored);
    } else if (auto pushed = copy.values.TryPushBack(Move(mirrored)); !pushed) {
        return pushed;
    }

    return result_.changes.TryPushBack(
        {Change::Kind::ValueMirrored, copy.name, variable.name, RigElementKey{}});
}

} // namespace control_rig_module_mirror

Result<void> MirrorControlRigModule(const ControlRigModuleEditContext& context, ObjectHandle rig,
                                    Name module, const ControlRigModuleMirrorOptions& options,
                                    ControlRigModuleEditResult& result) noexcept {
    return EditControlRigModule(
        context, rig, module, result, [&](ControlRigModuleDraft& draft, uint32 entry) noexcept {
            return control_rig_module_mirror::ModuleMirror(draft, options, result).Mirror(entry);
        });
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
