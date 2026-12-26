#include "platform_detect_macro.h"
#if TARGET_ARCH_ARM

#include "core/assembler/assembler-arm.h"

void PseudoLabel::link_confused_instructions(CodeMemBuffer *buffer) {
  using namespace zz::arm;

  for (auto &ref_label_insn : ref_insts) {
    const uintptr_t insn_off = ref_label_insn.offset();
    if (ref_label_insn.type() == kLdrLiteral) {
      arm_inst_t inst = buffer->LoadARMInst(insn_off);
      int64_t pc_val = insn_off + ARM_PC_OFFSET;
      assert(pc_val % 4 == 0);
      int32_t imm12 = pos - pc_val;
      if (imm12 > 0) {
        set_bit(inst, 23, 1);
      } else {
        set_bit(inst, 23, 0);
        imm12 = -imm12;
      }
      set_bits(inst, 0, 11, imm12);
      buffer->RewriteARMInst(insn_off, inst);
    } else if (ref_label_insn.type() == kThumb2LiteralLdr) {
      thumb1_inst_t insn1 = buffer->LoadThumb1Inst(insn_off);
      thumb1_inst_t insn2 = buffer->LoadThumb1Inst(insn_off + sizeof(thumb1_inst_t));
      int64_t pc_val = insn_off + Thumb_PC_OFFSET;
      assert(pc_val % 4 == 0);
      int32_t imm12 = pos - pc_val;
      if (imm12 > 0) {
        set_bit(insn1, 7, 1);
      } else {
        set_bit(insn1, 7, 0);
        imm12 = -imm12;
      }
      set_bits(insn2, 0, 11, imm12);
      buffer->RewriteThumb1Inst(insn_off, insn1);
      buffer->RewriteThumb1Inst(insn_off + Thumb1_INST_LEN, insn2);
    }
  }
}

namespace zz {
namespace arm {

void Assembler::EmitARMInst(arm_inst_t instr) {
  buffer_->EmitARMInst(instr);
}

void Assembler::EmitAddress(uint32_t value) {
  buffer_->Emit<int32_t>(value);
}

} // namespace arm
} // namespace zz

#endif
