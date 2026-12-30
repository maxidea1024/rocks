#include <Base/NumericLimits.h>
#include <Core/Move.h>
#include <MaterialCompiler/MaterialIrModule.h>
#include <ContentHashing/ContentHasher.h>

#include "FindWholeResidentTextures.h"

// 머티리얼 IR 모듈 만들기다(Docs/Design/MaterialSystem 6.5·6.6·6.8절).
namespace rocks::material {

namespace {

// IR hash 바이트의 형식 마커다(형식을 바꾸면 올린다).
constexpr uint32 IrHashFormatVersion = 4;

// 아직 옮기지 않은 Custom 함수 마커다.
constexpr uint32 NoCustomFunction = NumericLimits<uint32>::Max();

// 깊이 우선 순회 칸 하나다(재귀 없이 — 그래프가 깊어도 스택을 넘지 않는다).
struct Visit {
    IrValueId value;
    uint8 nextOperand;
};

void WriteU32(ContentHasher& hasher, uint32 value) noexcept {
    uint8 bytes[4];
    for (uint32 index = 0; index < 4; ++index) {
        bytes[index] = static_cast<uint8>(value >> (index * 8));
    }

    hasher.Update(Span<const uint8>(bytes, 4));
}

void WriteU64(ContentHasher& hasher, uint64 value) noexcept {
    WriteU32(hasher, static_cast<uint32>(value));
    WriteU32(hasher, static_cast<uint32>(value >> 32));
}

void WriteText(ContentHasher& hasher, StringView text) noexcept {
    WriteU32(hasher, static_cast<uint32>(text.ByteCount()));
    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
}

} // namespace

namespace {

// 실패 결과를 돌려주기 전에 out을 비운다(반쯤 찬 모듈을 남기지 않는다).
Result<void> FailBuild(IrModule& out, Result<void> error) noexcept {
    out.Clear();
    return error;
}

} // namespace

Result<void> BuildIrModule(const IrBuilder& builder, Span<const IrResult> results,
                           IrModule& out) noexcept {
    out.Clear();
    const Span<const IrValue> source = builder.Values();
    for (usize index = 0; index < results.Size(); ++index) {
        if (results[index].value >= source.Size() ||
            static_cast<uint32>(results[index].entry) >= IrEntryCount) {
            return FailBuild(out, Result<void>::Failure(ErrorCode::InvalidArgument));
        }

        for (usize other = 0; other < index; ++other) {
            if (results[other].entry == results[index].entry &&
                results[other].slot == results[index].slot) {
                return FailBuild(out, Result<void>::Failure(ErrorCode::InvalidArgument));
            }
        }
    }

    // 결과를 진입점 순서로 안정 정렬한다(진입점마다 넣은 순서를 지킨다).
    Array<IrResult> ordered(out.results_.GetAllocator());
    for (uint32 entry = 0; entry < IrEntryCount; ++entry) {
        for (const IrResult& result : results) {
            if (static_cast<uint32>(result.entry) == entry) {
                if (auto pushed = ordered.TryPushBack(result); !pushed) {
                    return FailBuild(out, Move(pushed));
                }
            }
        }
    }

    // 깊이 우선 후위 순으로 새 번호를 매긴다(피연산자가 먼저 — 6.6·6.8절).
    Array<IrValueId> remap(out.values_.GetAllocator());
    if (auto sized = remap.TryResize(source.Size()); !sized) {
        return FailBuild(out, Move(sized));
    }

    for (IrValueId& slot : remap) {
        slot = NoIrValue;
    }

    Array<Visit> stack(out.values_.GetAllocator());
    for (IrResult& result : ordered) {
        if (remap[result.value] == NoIrValue) {
            if (auto pushed = stack.TryPushBack(Visit{result.value, 0}); !pushed) {
                return FailBuild(out, Move(pushed));
            }
        }

        while (!stack.IsEmpty()) {
            Visit& top = stack[stack.Size() - 1];
            const IrValue& value = source[top.value];
            if (top.nextOperand < value.operandCount) {
                const IrValueId operand = value.operands[top.nextOperand++];
                // IR은 순환이 없으므로 아직 번호가 없는 피연산자는 스택 위 조상이 아니다.
                if (remap[operand] == NoIrValue) {
                    if (auto pushed = stack.TryPushBack(Visit{operand, 0}); !pushed) {
                        return FailBuild(out, Move(pushed));
                    }
                }

                continue;
            }

            const IrValueId visited = top.value;
            (void)stack.TryPopBack();
            if (remap[visited] != NoIrValue) {
                continue;
            }

            IrValue copy = value;
            for (uint8 index = 0; index < copy.operandCount; ++index) {
                copy.operands[index] = remap[copy.operands[index]];
            }

            remap[visited] = static_cast<IrValueId>(out.values_.Size());
            if (auto pushed = out.values_.TryPushBack(copy); !pushed) {
                out.values_.Clear();
                return FailBuild(out, Move(pushed));
            }
        }

        result.value = remap[result.value];
    }

    out.results_ = Move(ordered);
    // 글은 빌린 곳(번역기, 노드를 등록한 모듈)보다 오래 살아야 하므로 모듈로 옮긴다.
    for (IrResult& result : out.results_) {
        auto slot = out.texts_.Store(result.slot);
        if (!slot) {
            return FailBuild(out, Result<void>::Failure(slot.Error()));
        }

        result.slot = slot.Value();
    }

    for (IrValue& value : out.values_) {
        auto pin = out.texts_.Store(value.site.pin);
        if (!pin) {
            return FailBuild(out, Result<void>::Failure(pin.Error()));
        }

        value.site.pin = pin.Value();
    }

    // 진입점마다 닿는 문맥 값의 공급 기능과 필요 기능 등급이다(6.9절). 피연산자 번호는 늘 그 값보다
    // 작으므로 큰 번호부터 내려가며 표시를 퍼뜨리면 한 번에 끝난다. 픽셀 진입점에서 보간 값을
    // 만나면 그 아래(정점 값)는 Vertex 진입점의 사용으로 센다(6.9절 MS2b4a).
    const Span<const MaterialContextValue> table = MaterialContextValues();
    Array<bool> reached(out.values_.GetAllocator());
    Array<bool> interpolated(out.values_.GetAllocator());
    if (auto sized = reached.TryResize(out.values_.Size()); !sized) {
        return FailBuild(out, Move(sized));
    }

    if (auto sized = interpolated.TryResize(out.values_.Size()); !sized) {
        return FailBuild(out, Move(sized));
    }

    for (bool& item : interpolated) {
        item = false;
    }

    const auto account = [&](uint32 entry, Span<const bool> marks) noexcept -> Result<void> {
        for (usize index = 0; index < out.values_.Size(); ++index) {
            const IrValue& value = out.values_[index];
            if (!marks[index] || value.op != IrOp::Extern) {
                continue;
            }

            if (value.immediate[0] >= table.Size()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            const MaterialContextValue& context = table[static_cast<usize>(value.immediate[0])];
            out.entryFeatures_[entry] |= ToMask(context.feature);
            if (static_cast<uint8>(context.minimumTier) > static_cast<uint8>(out.requiredTier_)) {
                out.requiredTier_ = context.minimumTier;
            }
        }

        return Result<void>::Success();
    };

    for (uint32 entry = 0; entry < IrEntryCount; ++entry) {
        for (bool& item : reached) {
            item = false;
        }

        bool any = false;
        for (const IrResult& result : out.results_) {
            if (static_cast<uint32>(result.entry) == entry) {
                reached[result.value] = true;
                any = true;
            }
        }

        if (!any) {
            continue;
        }

        for (usize index = out.values_.Size(); index > 0; --index) {
            if (!reached[index - 1]) {
                continue;
            }

            const IrValue& value = out.values_[index - 1];
            if (value.op == IrOp::Interpolate) {
                interpolated[value.operands[0]] = true;
                continue;
            }

            for (uint8 operand = 0; operand < value.operandCount; ++operand) {
                reached[value.operands[operand]] = true;
            }
        }

        if (auto counted = account(entry, reached.View()); !counted) {
            return FailBuild(out, Move(counted));
        }
    }

    // 보간 값 아래(정점 값)는 Vertex 진입점의 사용이다.
    for (usize index = out.values_.Size(); index > 0; --index) {
        if (!interpolated[index - 1]) {
            continue;
        }

        const IrValue& value = out.values_[index - 1];
        for (uint8 operand = 0; operand < value.operandCount; ++operand) {
            interpolated[value.operands[operand]] = true;
        }
    }

    if (auto counted = account(static_cast<uint32>(IrEntry::Vertex), interpolated.View());
        !counted) {
        return FailBuild(out, Move(counted));
    }

    // 보간 배정: 모듈 번호 순으로 성분을 이어 붙인다(6.4절 — UE GetVertexInterpolatorsOffsets).
    for (IrValue& value : out.values_) {
        if (value.op == IrOp::Interpolate) {
            value.immediate[0] = out.interpolantComponents_;
            out.interpolantComponents_ += value.type.components;
        }
    }

    // 파라미터 테이블: 닿는 Parameter의 테이블 항목을 ParameterId 순으로 모으고 즉시값 [3]을 다시
    // 매긴다. 컬렉션 테이블: 닿는 CollectionValue의 asset id 순(6.10절 MS2c2 — 결정적 layout).
    const Span<const IrParameter> sourceParameters = builder.Parameters();
    for (const IrValue& value : out.values_) {
        if (value.op == IrOp::Parameter) {
            const IrParameter& parameter = sourceParameters[static_cast<usize>(value.immediate[3])];
            bool known = false;
            for (const IrParameter& existing : out.parameters_) {
                known = known || existing.id == parameter.id;
            }

            if (!known) {
                if (auto added = out.parameters_.TryPushBack(parameter); !added) {
                    return FailBuild(out, Move(added));
                }
            }
        } else if (value.op == IrOp::CollectionValue) {
            const Guid asset{value.immediate[0], value.immediate[1]};
            bool known = false;
            for (const IrCollection& existing : out.collections_) {
                known = known || existing.asset == asset;
            }

            if (!known) {
                const IrCollection collection{asset, static_cast<uint32>(value.immediate[3])};
                if (auto added = out.collections_.TryPushBack(collection); !added) {
                    return FailBuild(out, Move(added));
                }
            }
        }
    }

    const auto less = [](Guid left, Guid right) noexcept {
        return left.high < right.high || (left.high == right.high && left.low < right.low);
    };

    for (usize index = 1; index < out.parameters_.Size(); ++index) {
        for (usize at = index; at > 0 && less(out.parameters_[at].id, out.parameters_[at - 1].id);
             --at) {
            const IrParameter swap = out.parameters_[at];
            out.parameters_[at] = out.parameters_[at - 1];
            out.parameters_[at - 1] = swap;
        }
    }

    for (usize index = 1; index < out.collections_.Size(); ++index) {
        for (usize at = index;
             at > 0 && less(out.collections_[at].asset, out.collections_[at - 1].asset); --at) {
            const IrCollection swap = out.collections_[at];
            out.collections_[at] = out.collections_[at - 1];
            out.collections_[at - 1] = swap;
        }
    }

    for (IrValue& value : out.values_) {
        if (value.op != IrOp::Parameter) {
            continue;
        }

        const Guid id{value.immediate[0], value.immediate[1]};
        for (usize index = 0; index < out.parameters_.Size(); ++index) {
            if (out.parameters_[index].id == id) {
                value.immediate[3] = index;
            }
        }
    }

    // 텍스처 테이블: 닿는 Texture의 테이블 항목을 (출처, id, 샘플러 출처)마다 하나씩 (출처, id,
    // 샘플러 출처) 순으로 모으고 즉시값 [3]을 다시 매긴다(6.10절 MS2c3 텍스처 테이블 — 결정적 slot
    // 순서, slot마다 샘플러 출처 하나). 샘플하지 않는 값은 같은 (출처, id)의 샘플 slot이 있으면
    // 그것을 쓴다.
    const Span<const IrTexture> sourceTextures = builder.Textures();
    const auto samplerOf = [](const IrValue& value) noexcept {
        return static_cast<IrTextureSampler>((value.immediate[2] >> IrTextureSamplerShift) &
                                             IrTextureSamplerMask);
    };

    for (uint32 pass = 0; pass < 2; ++pass) {
        // 0: 샘플 판, 1: 샘플하지 않는 판(같은 (출처, id) slot이 없을 때만).
        for (const IrValue& value : out.values_) {
            if (value.op != IrOp::Texture ||
                (samplerOf(value) == IrTextureSampler::None) != (pass == 1)) {
                continue;
            }

            IrTexture texture = sourceTextures[static_cast<usize>(value.immediate[3])];
            texture.sampler = samplerOf(value);
            bool known = false;
            for (const IrTexture& existing : out.textures_) {
                known = known || (existing.source == texture.source && existing.id == texture.id &&
                                  (pass == 1 || existing.sampler == texture.sampler));
            }

            if (!known) {
                if (auto added = out.textures_.TryPushBack(texture); !added) {
                    return FailBuild(out, Move(added));
                }
            }
        }
    }

    const auto earlier = [](const IrTexture& left, const IrTexture& right) noexcept {
        if (left.source != right.source) {
            return static_cast<uint8>(left.source) < static_cast<uint8>(right.source);
        }

        if (!(left.id == right.id)) {
            return left.id.high < right.id.high ||
                   (left.id.high == right.id.high && left.id.low < right.id.low);
        }

        return static_cast<uint8>(left.sampler) < static_cast<uint8>(right.sampler);
    };

    for (usize index = 1; index < out.textures_.Size(); ++index) {
        for (usize at = index; at > 0 && earlier(out.textures_[at], out.textures_[at - 1]); --at) {
            const IrTexture swap = out.textures_[at];
            out.textures_[at] = out.textures_[at - 1];
            out.textures_[at - 1] = swap;
        }
    }

    for (IrValue& value : out.values_) {
        if (value.op != IrOp::Texture) {
            continue;
        }

        const Guid id{value.immediate[0], value.immediate[1]};
        const IrTextureSource source =
            static_cast<IrTextureSource>(value.immediate[2] & IrTextureSourceMask);
        const IrTextureSampler sampler = samplerOf(value);
        // 샘플하지 않는 값은 같은 (출처, id)의 첫 slot(샘플러 출처 번호가 가장 작은 것)이다.
        for (usize index = out.textures_.Size(); index > 0; --index) {
            const IrTexture& slot = out.textures_[index - 1];
            if (slot.source == source && slot.id == id &&
                (sampler == IrTextureSampler::None || slot.sampler == sampler)) {
                value.immediate[3] = index - 1;
            }
        }
    }

    // 출처 테이블: 닿는 수 파라미터와 파라미터 텍스처의 출처를 정체 순으로 복사한다(12.8절 MS3d1 —
    // lowering이 파라미터를 만들 때 출처를 함께 기록한다).
    for (const IrParameterOrigin& origin : builder.ParameterOrigins()) {
        bool reached = false;
        for (const IrParameter& parameter : out.parameters_) {
            reached = reached || parameter.id == origin.identity;
        }

        for (const IrTexture& texture : out.textures_) {
            reached = reached || (texture.source == IrTextureSource::Parameter &&
                                  texture.id == origin.identity);
        }

        if (!reached) {
            continue;
        }

        IrParameterOrigin copy(out.values_.GetAllocator());
        if (auto copied = CopyIrParameterOrigin(origin, copy); !copied) {
            return FailBuild(out, Move(copied));
        }

        if (auto added = out.origins_.TryPushBack(Move(copy)); !added) {
            return FailBuild(out, Move(added));
        }
    }

    for (usize index = 1; index < out.origins_.Size(); ++index) {
        for (usize at = index;
             at > 0 && less(out.origins_[at].identity, out.origins_[at - 1].identity); --at) {
            IrParameterOrigin swap = Move(out.origins_[at]);
            out.origins_[at] = Move(out.origins_[at - 1]);
            out.origins_[at - 1] = Move(swap);
        }
    }

    // Custom 함수 테이블: 닿는 CustomCall의 항목을 값 순서(처음 닿은 순)로 옮기고 즉시값 [0]을 다시
    // 매긴다(6.13절 MS2f5).
    const IrCustomTable& sourceCustoms = builder.CustomFunctions();
    Array<uint32> customRemap(out.values_.GetAllocator());
    if (auto sized = customRemap.TryResize(sourceCustoms.Functions().Size()); !sized) {
        return FailBuild(out, Move(sized));
    }

    for (uint32& slot : customRemap) {
        slot = NoCustomFunction;
    }

    for (IrValue& value : out.values_) {
        if (value.op != IrOp::CustomCall) {
            continue;
        }

        const usize index = static_cast<usize>(value.immediate[0]);
        if (index >= customRemap.Size()) {
            return FailBuild(out, Result<void>::Failure(ErrorCode::InvalidArgument));
        }

        if (customRemap[index] == NoCustomFunction) {
            auto copied = out.customs_.CopyFrom(sourceCustoms, static_cast<uint32>(index));
            if (!copied) {
                return FailBuild(out, Result<void>::Failure(copied.Error()));
            }

            customRemap[index] = copied.Value();
        }

        value.immediate[0] = customRemap[index];
    }

    // 상주한 mip만으로는 옳게 읽을 수 없는 slot이다(TextureStreaming 5.8.1절). 값과 Custom 원문에서
    // 정해지므로 hash에 따로 섞지 않는다.
    Array<WholeResidentTexture> wholeResident(out.values_.GetAllocator());
    if (auto found = FindWholeResidentTextures(out, wholeResident); !found) {
        return FailBuild(out, Move(found));
    }

    for (const WholeResidentTexture& found : wholeResident) {
        for (usize index = 0; index < out.textures_.Size(); ++index) {
            IrTexture& texture = out.textures_[index];
            const bool named = found.slot == WholeResidentTexture::EverySlot || found.slot == index;
            texture.wholeResident =
                texture.wholeResident || (named && StreamsTextureMips(texture.kind));
        }
    }

    ContentHasher hasher;
    WriteU32(hasher, IrHashFormatVersion);
    WriteU32(hasher, static_cast<uint32>(out.values_.Size()));
    for (const IrValue& value : out.values_) {
        const uint8 header[] = {static_cast<uint8>(value.type.scalar),
                                value.type.components,
                                value.type.rows,
                                static_cast<uint8>(value.type.texture),
                                static_cast<uint8>(value.op),
                                value.operandCount};
        hasher.Update(Span<const uint8>(header, sizeof(header)));
        for (uint8 index = 0; index < value.operandCount; ++index) {
            WriteU32(hasher, value.operands[index]);
        }

        for (uint64 immediate : value.immediate) {
            WriteU64(hasher, immediate);
        }
    }

    WriteU32(hasher, static_cast<uint32>(out.results_.Size()));
    for (const IrResult& result : out.results_) {
        WriteU32(hasher, static_cast<uint32>(result.entry));
        WriteText(hasher, result.slot);
        WriteU32(hasher, result.value);
    }

    // Custom 함수 테이블은 있을 때만 섞는다(없는 모듈의 hash는 그대로다 — 쿠킹 키).
    const IrCustomTable& customs = out.customs_;
    if (!customs.Functions().IsEmpty()) {
        WriteU32(hasher, static_cast<uint32>(customs.Functions().Size()));
        const auto items = [&](Span<const IrCustomItem> list) noexcept {
            WriteU32(hasher, static_cast<uint32>(list.Size()));
            for (const IrCustomItem& item : list) {
                WriteText(hasher, customs.Text(item.name));
                WriteText(hasher, customs.Text(item.value));
                const uint8 type[] = {static_cast<uint8>(item.type.scalar), item.type.components,
                                      item.type.rows, static_cast<uint8>(item.type.texture)};
                hasher.Update(Span<const uint8>(type, sizeof(type)));
            }
        };

        for (const IrCustomFunction& function : customs.Functions()) {
            WriteU64(hasher, function.node.high);
            WriteU64(hasher, function.node.low);
            const uint8 header[] = {static_cast<uint8>(function.context),
                                    static_cast<uint8>(function.returnType.scalar),
                                    function.returnType.components,
                                    static_cast<uint8>(function.pixelDiscard ? 1 : 0)};
            hasher.Update(Span<const uint8>(header, sizeof(header)));
            WriteText(hasher, customs.Text(function.code));
            items(customs.Arguments(function));
            items(customs.Outputs(function));
            items(customs.Defines(function));
            items(customs.Includes(function));
        }
    }

    out.hash_ = hasher.Finish();
    return Result<void>::Success();
}

void IrModule::SetLayeredSurface(const IrLayeredSurface& layered) noexcept {
    layered_ = layered;
    if (layered.closureCount == 0) {
        return;
    }

    ContentHasher hasher;
    WriteU32(hasher, IrHashFormatVersion);
    hasher.Update(Span<const uint8>(hash_.bytes, sizeof(hash_.bytes)));
    WriteU32(hasher, layered.closureCount);
    WriteU32(hasher, layered.words);
    WriteU32(hasher, layered.complex ? 1u : 0u);
    WriteU32(hasher, layered.topClosures);
    WriteU32(hasher, layered.bottomClosures);
    WriteU32(hasher, layered.glintClosures);
    WriteU32(hasher, layered.specularProfileClosures);
    WriteU32(hasher, layered.basisCount);
    WriteU32(hasher, layered.basisTangents);
    for (uint8 basis : layered.basisOf) {
        WriteU32(hasher, basis);
    }

    WriteU32(hasher, layered.shadingModels);
    WriteU32(hasher, layered.operatorCount);
    for (uint32 index = 0; index < layered.operatorCount; ++index) {
        const IrLayeredOperator& item = layered.operators[index];
        WriteU32(hasher, static_cast<uint32>(item.op));
        WriteU32(hasher, item.left);
        WriteU32(hasher, item.right);
        WriteU32(hasher, item.leftClosures);
        WriteU32(hasher, item.rightClosures);
    }

    hash_ = hasher.Finish();
}

Result<void> IrModule::AddDefines(Span<const IrDefine> defines) noexcept {
    if (defines.IsEmpty()) {
        return Result<void>::Success();
    }

    // 정의는 값·결과 hash 뒤에 섞는다(정의가 없는 모듈의 hash는 그대로다).
    ContentHasher hasher;
    WriteU32(hasher, IrHashFormatVersion);
    hasher.Update(Span<const uint8>(hash_.bytes, sizeof(hash_.bytes)));
    for (const IrDefine& define : defines) {
        if (auto added = defines_.TryPushBack(define); !added) {
            return added;
        }

        WriteText(hasher, define.name);
        WriteU32(hasher, define.value);
    }

    hash_ = hasher.Finish();
    return Result<void>::Success();
}

Result<void> IrModule::SetCustomOutputs(Span<const IrCustomOutput> outputs) noexcept {
    customOutputs_.Clear();
    bool registered = false;
    for (const IrCustomOutput& output : outputs) {
        auto name = texts_.Store(output.name);
        auto defineName = texts_.Store(output.defineName);
        if (!name || !defineName) {
            return Result<void>::Failure(!name ? name.Error() : defineName.Error());
        }

        IrCustomOutput copy = output;
        copy.name = name.Value();
        copy.defineName = defineName.Value();
        if (auto added = customOutputs_.TryPushBack(copy); !added) {
            return added;
        }

        registered = registered || output.registered;
    }

    // 엔진 노드의 출력만 있는 모듈의 hash는 그대로다(너겟에 저장된 값과 같아야 한다).
    if (!registered) {
        return Result<void>::Success();
    }

    ContentHasher hasher;
    WriteU32(hasher, IrHashFormatVersion);
    hasher.Update(Span<const uint8>(hash_.bytes, sizeof(hash_.bytes)));
    WriteU32(hasher, static_cast<uint32>(customOutputs_.Size()));
    for (const IrCustomOutput& output : customOutputs_) {
        WriteText(hasher, output.name);
        WriteText(hasher, output.defineName);
        WriteU32(hasher, static_cast<uint32>(output.frequency));
        WriteU32(hasher, output.count);
    }

    hash_ = hasher.Finish();
    return Result<void>::Success();
}

} // namespace rocks::material
