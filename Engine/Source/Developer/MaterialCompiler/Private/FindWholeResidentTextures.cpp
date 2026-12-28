#include "FindWholeResidentTextures.h"

#include <MaterialCompiler/MaterialIrTextureSample.h>

#include "Translation/UsesTextureMips.h"

// 전체 상주가 필요한 텍스처 찾기다(Docs/Design/TextureStreaming 5.8.1절).
namespace rocks::material {

namespace {

class WholeResidentSearch {
public:
    WholeResidentSearch(const IrModule& module, Array<WholeResidentTexture>& out) noexcept
        : module_(module), out_(out) {
    }

    Result<void> Run() noexcept {
        for (const IrValue& value : module_.Values()) {
            const bool gather =
                value.op == IrOp::TextureSample && (value.immediate[3] & IrTextureGatherMask) != 0;
            auto added = gather ? AddTexture(value.operands[0], WholeResidentCause::Gather,
                                             value.site.node, StringView())
                         : value.op == IrOp::CustomCall ? AddCustomCall(value)
                                                        : Result<void>::Success();
            if (!added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

private:
    Result<void> AddCustomCall(const IrValue& call) noexcept {
        const IrCustomTable& customs = module_.CustomFunctions();
        if (call.immediate[0] >= customs.Functions().Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const IrCustomFunction& function =
            customs.Functions()[static_cast<usize>(call.immediate[0])];
        if (function.includeCount + function.defineCount > 0) {
            if (auto added = Add(WholeResidentTexture::EverySlot, WholeResidentCause::CustomMacro,
                                 call.site.node, StringView());
                !added) {
                return added;
            }
        }

        // 인자 사슬은 끝에서 앞으로 이어진다.
        const Span<const IrCustomItem> arguments = customs.Arguments(function);
        usize remaining = arguments.Size();
        IrValueId link = call.operandCount == 0 ? NoIrValue : call.operands[0];
        while (link != NoIrValue) {
            if (link >= module_.Values().Size() ||
                module_.Values()[link].op != IrOp::CustomArguments) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            const IrValue& current = module_.Values()[link];
            const uint8 first = current.immediate[1] != 0 ? 1 : 0;
            for (uint8 operand = current.operandCount; operand > first; --operand) {
                if (remaining == 0) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                const IrCustomItem& argument = arguments[--remaining];
                const StringView name = customs.Text(argument.name);
                if (argument.type.scalar != IrScalar::Texture ||
                    !detail::UsesTextureMips(customs.Text(function.code), name)) {
                    continue;
                }

                if (auto added = AddTexture(current.operands[operand - 1],
                                            WholeResidentCause::CustomUse, call.site.node, name);
                    !added) {
                    return added;
                }
            }

            link = first != 0 ? current.operands[0] : NoIrValue;
        }

        return Result<void>::Success();
    }

    Result<void> AddTexture(IrValueId id, WholeResidentCause cause, Guid node,
                            StringView input) noexcept {
        const IrValue& texture = module_.Values()[id];
        if (!StreamsTextureMips(texture.type.texture)) {
            return Result<void>::Success();
        }

        if (texture.op != IrOp::Texture || texture.immediate[3] >= module_.Textures().Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return Add(static_cast<uint32>(texture.immediate[3]), cause, node, input);
    }

    Result<void> Add(uint32 slot, WholeResidentCause cause, Guid node, StringView input) noexcept {
        for (const WholeResidentTexture& known : out_) {
            if (known.slot == slot && known.cause == cause && known.node == node &&
                known.input == input) {
                return Result<void>::Success();
            }
        }

        return out_.TryPushBack(WholeResidentTexture{slot, cause, node, input});
    }

    const IrModule& module_;
    Array<WholeResidentTexture>& out_;
};

} // namespace

Result<void> FindWholeResidentTextures(const IrModule& module,
                                       Array<WholeResidentTexture>& out) noexcept {
    out.Clear();
    return WholeResidentSearch(module, out).Run();
}

} // namespace rocks::material
