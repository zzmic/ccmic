#include "pseudoToStackPass.h"
#include "../utils/constants.h"
#include "assembly.h"
#include "backendSymbolTable.h"
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
/**
 * Throw if an operand is still a pseudo register after the pseudo-to-stack
 * pass.
 *
 * @param operand The operand to check.
 */
void ensureNotPseudoRegister(const Assembly::Operand *operand) {
    if (const auto *pseudoReg =
            dynamic_cast<const Assembly::PseudoRegisterOperand *>(operand)) {
        throw std::logic_error(
            "Unreplaced pseudo register in "
            "checkPseudoRegistersInFunctionDefinitionReplaced in "
            "PseudoToStackPass: " +
            pseudoReg->getPseudoRegister());
    }
}
} // namespace

namespace Assembly {
void PseudoToStackPass::replacePseudoWithStackAndAssociateStackSize(
    std::vector<std::unique_ptr<TopLevel>> &topLevels,
    const BackendSymbolTable &backendSymbolTable) {
    // Replace pseudo registers with stack operands in each instruction and
    // associate the stack size with each function.
    for (auto &topLevel : topLevels) {
        if (auto *functionDefinition =
                dynamic_cast<Assembly::FunctionDefinition *>(topLevel.get())) {
            // Reset offset and clear map for each function.
            this->offset = 0;
            this->pseudoToStackMap.clear();

            // Replace pseudo registers with stack operands in each instruction.
            for (auto &instruction : functionDefinition->getFunctionBody()) {
                replacePseudoWithStack(instruction, backendSymbolTable);
            }

            // Set the stack size for the function.
            functionDefinition->setStackSize(
                static_cast<size_t>(-this->offset));
        }
    }

    // Check that all pseudo registers have been replaced.
    for (const auto &topLevel : topLevels) {
        if (auto *functionDefinition =
                dynamic_cast<Assembly::FunctionDefinition *>(topLevel.get())) {
            checkPseudoRegistersInFunctionDefinitionReplaced(
                *functionDefinition);
        }
    }
}

std::unique_ptr<Assembly::Operand> PseudoToStackPass::replaceOperand(
    const Assembly::Operand *operand,
    const BackendSymbolTable &backendSymbolTable) {
    if (operand == nullptr) {
        throw std::logic_error(
            "Setting null operand in replaceOperand in PseudoToStackPass");
    }

    if (const auto *pseudoReg =
            dynamic_cast<const Assembly::PseudoRegisterOperand *>(operand)) {
        const std::string &pseudoRegister = pseudoReg->getPseudoRegister();
        if (!this->pseudoToStackMap.contains(pseudoRegister)) {
            // If a pseudoregister is not in `pseudoToStackMap`, look it up in
            // the backend symbol table.
            auto backendSymbolTableItForAlloc =
                backendSymbolTable.find(pseudoRegister);
            if (backendSymbolTableItForAlloc != backendSymbolTable.end()) {
                const auto &backendEntry = backendSymbolTableItForAlloc->second;
                // If it has a static storage duration, map it to a data operand
                // by the same name.
                if (auto *objEntry =
                        dynamic_cast<ObjEntry *>(backendEntry.get())) {
                    if (objEntry->isStaticStorage()) {
                        return std::make_unique<Assembly::DataOperand>(
                            pseudoRegister);
                    }
                }
            }
            // Otherwise, assign it a new slot on the stack based on its type.
            // Look up the type in the backend symbol table to determine the
            // allocation size.
            int allocationSize =
                QUADWORD_SIZE; // Default to 8 bytes for temporary variables
            auto backendSymbolTableIt = backendSymbolTable.find(pseudoRegister);
            if (backendSymbolTableIt != backendSymbolTable.end()) {
                const auto &backendEntry = backendSymbolTableIt->second;
                if (auto *objEntry =
                        dynamic_cast<ObjEntry *>(backendEntry.get())) {
                    const auto *assemblyType = objEntry->getAssemblyType();
                    if (dynamic_cast<const Quadword *>(assemblyType) !=
                        nullptr) {
                        allocationSize =
                            QUADWORD_SIZE; // 8 bytes for `Quadword`.
                    }
                    else {
                        allocationSize =
                            LONGWORD_SIZE; // 4 bytes for `Longword`.
                    }
                }
            }

            // Align the offset to an 8-byte boundary if allocating 8 bytes (for
            // type `Quadword`).
            if (allocationSize == QUADWORD_SIZE) {
                // Compute the (negative) remainder when offset is divided by 8.
                const int rem = this->offset % QUADWORD_SIZE;
                // If it's not aligned, round down the (negative) offset to the
                // next 8-byte boundary.
                if (rem != 0) {
                    // Essentially, Subtracting `8 + rem` is the same as
                    // subtracting `8 - |rem|` where `rem` is negative, which
                    // moves the negative offset down to the next lower multiple
                    // of 8.
                    this->offset -= (QUADWORD_SIZE + rem);
                }
            }

            // Update the offset to the next available stack slot.
            this->offset -= allocationSize;
            // Update the `pseudoToStackMap` with the new offset.
            this->pseudoToStackMap[pseudoRegister] = this->offset;
        }

        // Replace the pseudo register with a stack operand.
        return std::make_unique<Assembly::StackOperand>(
            this->pseudoToStackMap[pseudoRegister],
            std::make_unique<Assembly::BP>());
    }

    if (const auto *imm =
            dynamic_cast<const Assembly::ImmediateOperand *>(operand)) {
        return std::make_unique<Assembly::ImmediateOperand>(
            imm->getImmediate());
    }

    if (const auto *regOp =
            dynamic_cast<const Assembly::RegisterOperand *>(operand)) {
        auto *reg = regOp->getRegister();
        if (dynamic_cast<const Assembly::AX *>(reg) != nullptr) {
            return std::make_unique<Assembly::RegisterOperand>(
                std::make_unique<Assembly::AX>());
        }
        if (dynamic_cast<const Assembly::CX *>(reg) != nullptr) {
            return std::make_unique<Assembly::RegisterOperand>(
                std::make_unique<Assembly::CX>());
        }
        if (dynamic_cast<const Assembly::DX *>(reg) != nullptr) {
            return std::make_unique<Assembly::RegisterOperand>(
                std::make_unique<Assembly::DX>());
        }
        if (dynamic_cast<const Assembly::DI *>(reg) != nullptr) {
            return std::make_unique<Assembly::RegisterOperand>(
                std::make_unique<Assembly::DI>());
        }
        if (dynamic_cast<const Assembly::SI *>(reg) != nullptr) {
            return std::make_unique<Assembly::RegisterOperand>(
                std::make_unique<Assembly::SI>());
        }
        if (dynamic_cast<const Assembly::R8 *>(reg) != nullptr) {
            return std::make_unique<Assembly::RegisterOperand>(
                std::make_unique<Assembly::R8>());
        }
        if (dynamic_cast<const Assembly::R9 *>(reg) != nullptr) {
            return std::make_unique<Assembly::RegisterOperand>(
                std::make_unique<Assembly::R9>());
        }
        if (dynamic_cast<const Assembly::R10 *>(reg) != nullptr) {
            return std::make_unique<Assembly::RegisterOperand>(
                std::make_unique<Assembly::R10>());
        }
        if (dynamic_cast<const Assembly::R11 *>(reg) != nullptr) {
            return std::make_unique<Assembly::RegisterOperand>(
                std::make_unique<Assembly::R11>());
        }
        if (dynamic_cast<const Assembly::SP *>(reg) != nullptr) {
            return std::make_unique<Assembly::RegisterOperand>(
                std::make_unique<Assembly::SP>());
        }
        if (dynamic_cast<const Assembly::BP *>(reg) != nullptr) {
            return std::make_unique<Assembly::RegisterOperand>(
                std::make_unique<Assembly::BP>());
        }
        const auto &r = *reg;
        throw std::logic_error("Unsupported register while replacing operand "
                               "in replaceOperand in PseudoToStackPass: " +
                               std::string(typeid(r).name()));
    }

    if (const auto *stackOp =
            dynamic_cast<const Assembly::StackOperand *>(operand)) {
        auto *reservedReg = stackOp->getReservedRegister();
        if (dynamic_cast<const Assembly::SP *>(reservedReg) != nullptr) {
            return std::make_unique<Assembly::StackOperand>(
                stackOp->getOffset(), std::make_unique<Assembly::SP>());
        }
        if (dynamic_cast<const Assembly::BP *>(reservedReg) != nullptr) {
            return std::make_unique<Assembly::StackOperand>(
                stackOp->getOffset(), std::make_unique<Assembly::BP>());
        }
        const auto &r = *reservedReg;
        throw std::logic_error(
            "Unsupported reserved register while replacing operand in "
            "replaceOperand in PseudoToStackPass: " +
            std::string(typeid(r).name()));
    }

    if (const auto *dataOp =
            dynamic_cast<const Assembly::DataOperand *>(operand)) {
        return std::make_unique<Assembly::DataOperand>(dataOp->getIdentifier());
    }

    const auto &r = *operand;
    throw std::logic_error(
        "Unsupported operand type in replaceOperand in PseudoToStackPass: " +
        std::string(typeid(r).name()));
}

void PseudoToStackPass::replacePseudoWithStack(
    std::unique_ptr<Assembly::Instruction> &instruction,
    const BackendSymbolTable &backendSymbolTable) {
    if (auto *movInstruction =
            dynamic_cast<Assembly::MovInstruction *>(instruction.get())) {
        auto newSrc =
            replaceOperand(movInstruction->getSrc(), backendSymbolTable);
        auto newDst =
            replaceOperand(movInstruction->getDst(), backendSymbolTable);
        movInstruction->setSrc(std::move(newSrc));
        movInstruction->setDst(std::move(newDst));
    }
    else if (auto *movsxInstruction =
                 dynamic_cast<Assembly::MovsxInstruction *>(
                     instruction.get())) {
        auto newSrc =
            replaceOperand(movsxInstruction->getSrc(), backendSymbolTable);
        auto newDst =
            replaceOperand(movsxInstruction->getDst(), backendSymbolTable);
        movsxInstruction->setSrc(std::move(newSrc));
        movsxInstruction->setDst(std::move(newDst));
    }
    else if (auto *movZeroExtendInstruction =
                 dynamic_cast<Assembly::MovZeroExtendInstruction *>(
                     instruction.get())) {
        auto newSrc = replaceOperand(movZeroExtendInstruction->getSrc(),
                                     backendSymbolTable);
        auto newDst = replaceOperand(movZeroExtendInstruction->getDst(),
                                     backendSymbolTable);
        movZeroExtendInstruction->setSrc(std::move(newSrc));
        movZeroExtendInstruction->setDst(std::move(newDst));
    }
    else if (auto *unaryInstruction =
                 dynamic_cast<Assembly::UnaryInstruction *>(
                     instruction.get())) {
        auto newOperand =
            replaceOperand(unaryInstruction->getOperand(), backendSymbolTable);
        unaryInstruction->setOperand(std::move(newOperand));
    }
    else if (auto *binaryInstruction =
                 dynamic_cast<Assembly::BinaryInstruction *>(
                     instruction.get())) {
        auto newOperand1 = replaceOperand(binaryInstruction->getOperand1(),
                                          backendSymbolTable);
        auto newOperand2 = replaceOperand(binaryInstruction->getOperand2(),
                                          backendSymbolTable);
        binaryInstruction->setOperand1(std::move(newOperand1));
        binaryInstruction->setOperand2(std::move(newOperand2));
    }
    else if (auto *cmpInstruction =
                 dynamic_cast<Assembly::CmpInstruction *>(instruction.get())) {
        auto newOperand1 =
            replaceOperand(cmpInstruction->getOperand1(), backendSymbolTable);
        auto newOperand2 =
            replaceOperand(cmpInstruction->getOperand2(), backendSymbolTable);
        cmpInstruction->setOperand1(std::move(newOperand1));
        cmpInstruction->setOperand2(std::move(newOperand2));
    }
    else if (auto *idivInstruction =
                 dynamic_cast<Assembly::IdivInstruction *>(instruction.get())) {
        auto newOperand =
            replaceOperand(idivInstruction->getOperand(), backendSymbolTable);
        idivInstruction->setOperand(std::move(newOperand));
    }
    else if (auto *divInstruction =
                 dynamic_cast<Assembly::DivInstruction *>(instruction.get())) {
        auto newOperand =
            replaceOperand(divInstruction->getOperand(), backendSymbolTable);
        divInstruction->setOperand(std::move(newOperand));
    }
    else if (auto *setCCInstruction =
                 dynamic_cast<Assembly::SetCCInstruction *>(
                     instruction.get())) {
        auto newOperand =
            replaceOperand(setCCInstruction->getOperand(), backendSymbolTable);
        setCCInstruction->setOperand(std::move(newOperand));
    }
    else if (auto *pushInstruction =
                 dynamic_cast<Assembly::PushInstruction *>(instruction.get())) {
        auto newOperand =
            replaceOperand(pushInstruction->getOperand(), backendSymbolTable);
        pushInstruction->setOperand(std::move(newOperand));
    }
    else if (auto *retInstruction =
                 dynamic_cast<Assembly::RetInstruction *>(instruction.get())) {
        (void)retInstruction;
    }
    else if (auto *callInstruction =
                 dynamic_cast<Assembly::CallInstruction *>(instruction.get())) {
        (void)callInstruction;
    }
    else if (auto *cdqInstruction =
                 dynamic_cast<Assembly::CdqInstruction *>(instruction.get())) {
        (void)cdqInstruction;
    }
    else if (auto *jmpInstruction =
                 dynamic_cast<Assembly::JmpInstruction *>(instruction.get())) {
        (void)jmpInstruction;
    }
    else if (auto *jmpCCInstruction =
                 dynamic_cast<Assembly::JmpCCInstruction *>(
                     instruction.get())) {
        (void)jmpCCInstruction;
    }
    else if (auto *labelInstruction =
                 dynamic_cast<Assembly::LabelInstruction *>(
                     instruction.get())) {
        (void)labelInstruction;
    }
    else {
        const auto &r = *instruction;
        throw std::logic_error("Unsupported instruction type while replacing "
                               "pseudo registers with stack operands in "
                               "replacePseudoWithStack in PseudoToStackPass: " +
                               std::string(typeid(r).name()));
    }
}

void PseudoToStackPass::checkPseudoRegistersInFunctionDefinitionReplaced(
    const Assembly::FunctionDefinition &functionDefinition) {
    for (const auto &instruction : functionDefinition.getFunctionBody()) {
        if (const auto *movInstruction =
                dynamic_cast<const Assembly::MovInstruction *>(
                    instruction.get())) {
            ensureNotPseudoRegister(movInstruction->getSrc());
            ensureNotPseudoRegister(movInstruction->getDst());
        }
        else if (const auto *movsxInstruction =
                     dynamic_cast<const Assembly::MovsxInstruction *>(
                         instruction.get())) {
            ensureNotPseudoRegister(movsxInstruction->getSrc());
            ensureNotPseudoRegister(movsxInstruction->getDst());
        }
        else if (const auto *movZeroExtendInstruction =
                     dynamic_cast<const Assembly::MovZeroExtendInstruction *>(
                         instruction.get())) {
            ensureNotPseudoRegister(movZeroExtendInstruction->getSrc());
            ensureNotPseudoRegister(movZeroExtendInstruction->getDst());
        }
        else if (const auto *unaryInstruction =
                     dynamic_cast<const Assembly::UnaryInstruction *>(
                         instruction.get())) {
            ensureNotPseudoRegister(unaryInstruction->getOperand());
        }
        else if (const auto *binaryInstruction =
                     dynamic_cast<const Assembly::BinaryInstruction *>(
                         instruction.get())) {
            ensureNotPseudoRegister(binaryInstruction->getOperand1());
            ensureNotPseudoRegister(binaryInstruction->getOperand2());
        }
        else if (const auto *cmpInstruction =
                     dynamic_cast<const Assembly::CmpInstruction *>(
                         instruction.get())) {
            ensureNotPseudoRegister(cmpInstruction->getOperand1());
            ensureNotPseudoRegister(cmpInstruction->getOperand2());
        }
        else if (const auto *idivInstruction =
                     dynamic_cast<const Assembly::IdivInstruction *>(
                         instruction.get())) {
            ensureNotPseudoRegister(idivInstruction->getOperand());
        }
        else if (const auto *divInstruction =
                     dynamic_cast<const Assembly::DivInstruction *>(
                         instruction.get())) {
            ensureNotPseudoRegister(divInstruction->getOperand());
        }
        else if (const auto *setCCInstruction =
                     dynamic_cast<const Assembly::SetCCInstruction *>(
                         instruction.get())) {
            ensureNotPseudoRegister(setCCInstruction->getOperand());
        }
        else if (const auto *pushInstruction =
                     dynamic_cast<const Assembly::PushInstruction *>(
                         instruction.get())) {
            ensureNotPseudoRegister(pushInstruction->getOperand());
        }
        else if ((dynamic_cast<const Assembly::RetInstruction *>(
                      instruction.get()) != nullptr) ||
                 (dynamic_cast<const Assembly::CallInstruction *>(
                      instruction.get()) != nullptr) ||
                 (dynamic_cast<const Assembly::CdqInstruction *>(
                      instruction.get()) != nullptr) ||
                 (dynamic_cast<const Assembly::JmpInstruction *>(
                      instruction.get()) != nullptr) ||
                 (dynamic_cast<const Assembly::JmpCCInstruction *>(
                      instruction.get()) != nullptr) ||
                 (dynamic_cast<const Assembly::LabelInstruction *>(
                      instruction.get()) != nullptr)) {
            // These instructions have no operands that can be pseudo registers.
        }
        else {
            const auto &r = *instruction;
            throw std::logic_error(
                "Unsupported instruction type while checking whether pseudo "
                "registers have been replaced in "
                "checkPseudoRegistersInFunctionDefinitionReplaced in "
                "PseudoToStackPass: " +
                std::string(typeid(r).name()));
        }
    }
}
} // namespace Assembly
