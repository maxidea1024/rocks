#include <Core/Math/Float16.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumeEngineConstants.h>
#include <Plume/PlumeEngineFrame.h>
#include <Plume/PlumeEngineValueContext.h>
#include <Plume/PlumeParameterStore.h>
#include <Plume/PlumeRendererParameterReader.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>
#include <Plume/PlumeUserNamespace.h>

// 렌더러 매개변수 리더다(Docs/Design/Plume/10-Renderers/10.16-Pu7cLightGather.ko.md 10.16.2절).
namespace rocks {

namespace {

// 근원 타입이 binding 타입과 맞는가(position binding은 vec3 System·이미터 속성도 — UE
// NiagaraSystem.cpp:2995–3010).
bool ReaderAttributeTypeMatches(PlumeTypeId source, PlumeTypeId binding,
                                bool allowVec3ForPosition) noexcept {
    if (binding == PlumeTypeId()) {
        return false;
    }

    if (source == binding) {
        return true;
    }

    return allowVec3ForPosition && binding == PlumeTypes::Position && source == PlumeTypes::Vec3;
}

// 근원 타입을 받는가(속성 정책은 binding 타입, enabled 정책은 bool).
bool ReaderAccepts(PlumeRendererParameterPolicy policy, PlumeTypeId source, PlumeTypeId binding,
                   bool allowVec3ForPosition) noexcept {
    if (policy == PlumeRendererParameterPolicy::Enabled) {
        return source == PlumeTypes::Bool;
    }

    return ReaderAttributeTypeMatches(source, binding, allowVec3ForPosition);
}

// 근원이 없을 때의 종류다.
PlumeRendererParameterSourceKind ReaderMissing(PlumeRendererParameterPolicy policy) noexcept {
    return policy == PlumeRendererParameterPolicy::Enabled
               ? PlumeRendererParameterSourceKind::Zero
               : PlumeRendererParameterSourceKind::Default;
}

const PlumeSimUserParameter* ReaderFindUser(Span<const PlumeSimUserParameter> users,
                                            StringView name) noexcept {
    for (const PlumeSimUserParameter& user : users) {
        if (EqualsIgnoringAsciiCase(user.name, name)) {
            return &user;
        }
    }

    return nullptr;
}

// 엔진 상수가 bool인가(enabled 정책). 오류: 엔진 타입 등록 오류(PlumeEngineConstantType).
Result<bool> ReaderEngineIsBool(StringView name) noexcept {
    const PlumeEngineConstant* constant = FindPlumeEngineConstant(name);
    if (constant == nullptr) {
        return Result<bool>::Success(false);
    }

    auto type = PlumeEngineConstantType(*constant);
    if (!type) {
        return Result<bool>::Failure(type.Error());
    }

    return Result<bool>::Success(type.Value() == PlumeTypes::Bool);
}

float ReaderHalf(uint16 bits) noexcept {
    return Float16::FromBits(bits).ToFloat();
}

// 인스턴스 데이터셋 행의 값이다.
void ReaderInstanceValue(const PlumeDataSetVariable& variable, const ParticleBuffer& buffer,
                         usize row, PlumeRendererParameterValue& out) noexcept {
    usize next = 0;
    for (uint32 index = 0; index < variable.floatCount && next < PlumeRendererParameterMaxFloats;
         ++index) {
        out.floats[next++] = buffer.FloatComponent(variable.floatStart + index)[row];
    }

    for (uint32 index = 0; index < variable.halfCount && next < PlumeRendererParameterMaxFloats;
         ++index) {
        out.floats[next++] = ReaderHalf(buffer.HalfComponent(variable.halfStart + index)[row]);
    }

    if (variable.int32Count != 0) {
        out.integer = buffer.Int32Component(variable.int32Start)[row];
    }

    out.state = PlumeRendererParameterState::Value;
}

// 저장소 값 byte의 4 byte다(범위 밖이면 0).
uint32 ReaderWord(Span<const uint8> bytes, usize offset) noexcept {
    uint32 bits = 0;
    if (offset + sizeof(bits) <= bytes.Size()) {
        platform::MemoryCopy(&bits, bytes.Data() + offset, sizeof(bits));
    }

    return bits;
}

// User 저장소 값이다(타입 layout 성분 차례 — float, half, 첫 int32).
void ReaderUserValue(const PlumeTypeLayout& layout, Span<const uint8> bytes,
                     PlumeRendererParameterValue& out) noexcept {
    usize next = 0;
    for (usize index = 0;
         index < layout.floatOffsets.Size() && next < PlumeRendererParameterMaxFloats; ++index) {
        float value = 0.0f;
        const uint32 bits = ReaderWord(bytes, layout.floatOffsets[index]);
        platform::MemoryCopy(&value, &bits, sizeof(value));
        out.floats[next++] = value;
    }

    for (usize index = 0;
         index < layout.halfOffsets.Size() && next < PlumeRendererParameterMaxFloats; ++index) {
        uint16 bits = 0;
        const usize offset = layout.halfOffsets[index];
        if (offset + sizeof(bits) <= bytes.Size()) {
            platform::MemoryCopy(&bits, bytes.Data() + offset, sizeof(bits));
        }

        out.floats[next++] = ReaderHalf(bits);
    }

    if (!layout.int32Offsets.IsEmpty()) {
        out.integer = static_cast<int32>(ReaderWord(bytes, layout.int32Offsets[0]));
    }

    out.state = PlumeRendererParameterState::Value;
}

} // namespace

PlumeRendererParameterReader::PlumeRendererParameterReader(Allocator& allocator) noexcept
    : reads_(allocator) {
}

Result<void> PlumeRendererParameterReader::Build(Span<const PlumeRendererParameterBinding> bindings,
                                                 PlumeRendererParameterPolicy policy,
                                                 const PlumeDataSetLayout& instanceLayout,
                                                 Span<const PlumeSimUserParameter> users) noexcept {
    reads_.Clear();
    if (!reads_.TryReserve(bindings.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const PlumeRendererParameterBinding& binding : bindings) {
        PlumeRendererParameterRead read(reads_.GetAllocator());
        read.slot = binding.slot;
        read.kind = ReaderMissing(policy);
        const StringView name = binding.name.View();

        if (auto found = instanceLayout.FindVariable(name)) {
            // 인스턴스 속성(System·이미터 값)이 먼저다(User와 이름공간이 겹치지 않는다).
            PlumeDataSetVariable variable = instanceLayout.Variable(found.Value());
            if (ReaderAccepts(policy, variable.type, binding.type, true)) {
                variable.name = StringView();
                read.kind = PlumeRendererParameterSourceKind::InstanceAttribute;
                read.type = variable.type;
                read.variable = variable;
            }
        } else if (name.StartsWith(PlumeUserPrefix, StringComparison::IgnoreAsciiCase)) {
            const PlumeSimUserParameter* user = ReaderFindUser(users, name);
            if (user != nullptr && ReaderAccepts(policy, user->type, binding.type, false)) {
                if (auto assigned = read.userName.TryAssign(user->name); !assigned) {
                    reads_.Clear();
                    return assigned;
                }

                read.kind = PlumeRendererParameterSourceKind::User;
                read.type = user->type;
            }
        } else if (policy == PlumeRendererParameterPolicy::Enabled) {
            // 엔진 값은 enabled binding만 근원이다(속성 binding은 UE에서도 기본값).
            auto isBool = ReaderEngineIsBool(name);
            if (!isBool) {
                reads_.Clear();
                return Result<void>::Failure(isBool.Error());
            }

            auto engine = PlumeFindEngineValue(name);
            if (isBool.Value() && engine) {
                read.kind = PlumeRendererParameterSourceKind::Engine;
                read.type = PlumeTypes::Bool;
                read.engine = engine.Value();
            }
        }

        if (auto pushed = reads_.TryPushBack(Move(read)); !pushed) {
            reads_.Clear();
            return pushed;
        }
    }

    return Result<void>::Success();
}

void PlumeRendererParameterReader::ResolveUsers(const PlumeParameterStore& users,
                                                Span<int32> indices) const noexcept {
    if (indices.Size() != reads_.Size()) {
        platform::Fatal("Plume renderer parameter user index span differs from the read count");
    }

    for (usize index = 0; index < reads_.Size(); ++index) {
        const PlumeRendererParameterRead& read = reads_[index];
        indices[index] = -1;
        if (read.kind != PlumeRendererParameterSourceKind::User) {
            continue;
        }

        auto found = users.FindIndex(read.userName.View());
        if (found && users.TypeAt(found.Value()) == read.type) {
            indices[index] = found.Value();
        }
    }
}

void PlumeRendererParameterReader::Read(const ParticleBuffer* instances, int32 row,
                                        const PlumeEngineFrame* frame,
                                        const PlumeParameterStore* users,
                                        Span<const int32> userIndices,
                                        Span<PlumeRendererParameterValue> out) const noexcept {
    if (out.Size() != reads_.Size() || userIndices.Size() != reads_.Size()) {
        platform::Fatal("Plume renderer parameter value span differs from the read count");
    }

    const bool rowValid = instances != nullptr && row >= 0 && row < instances->InstanceCount();
    for (usize index = 0; index < reads_.Size(); ++index) {
        const PlumeRendererParameterRead& read = reads_[index];
        PlumeRendererParameterValue& value = out[index];
        value = PlumeRendererParameterValue();
        value.state = PlumeRendererParameterState::Zero;

        switch (read.kind) {
        case PlumeRendererParameterSourceKind::InstanceAttribute: {
            if (!rowValid) {
                break;
            }

            const PlumeDataSetVariable& variable = read.variable;
            if (variable.floatStart + variable.floatCount > instances->FloatColumns().Size() ||
                variable.int32Start + variable.int32Count > instances->Int32Columns().Size() ||
                variable.halfStart + variable.halfCount > instances->HalfColumns().Size()) {
                platform::Fatal(
                    "Plume renderer parameter instance buffer does not match the instance layout");
            }

            ReaderInstanceValue(variable, *instances, static_cast<usize>(row), value);
            break;
        }
        case PlumeRendererParameterSourceKind::User: {
            const int32 storeIndex = userIndices[index];
            if (users == nullptr || storeIndex < 0 || storeIndex >= users->Count() ||
                users->TypeAt(storeIndex) != read.type) {
                break;
            }

            const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(read.type);
            if (layout != nullptr) {
                ReaderUserValue(*layout, users->ValueAt(storeIndex), value);
            }

            break;
        }
        case PlumeRendererParameterSourceKind::Engine: {
            if (frame == nullptr) {
                break;
            }

            const PlumeEngineValueContext context{frame, -1, true};
            value.integer = static_cast<int32>(PlumeEngineValueBits(read.engine, context, 0));
            value.state = PlumeRendererParameterState::Value;
            break;
        }
        case PlumeRendererParameterSourceKind::Default:
            value.state = PlumeRendererParameterState::Default;
            break;
        default:
            break;
        }
    }
}

} // namespace rocks
