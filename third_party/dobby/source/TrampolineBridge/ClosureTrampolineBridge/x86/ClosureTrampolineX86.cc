#include "platform_detect_macro.h"
#if defined(TARGET_ARCH_IA32)

#include "dobby/dobby_internal.h"

#include "core/assembler/assembler-ia32.h"

#include "TrampolineBridge/ClosureTrampolineBridge/ClosureTrampoline.h"
#include "TrampolineBridge/ClosureTrampolineBridge/common_bridge_handler.h"

using namespace zz;
using namespace zz::x86;

ClosureTrampoline *GenerateClosureTrampoline(void *carry_data, void *carry_handler) {
  auto closure_tramp = new ClosureTrampoline(CLOSURE_TRAMPOLINE_X86, CodeMemBlock{}, carry_data, carry_handler);

  if (!closure_bridge_addr) {
    closure_bridge_init();
  }

  auto tramp_size = 32;
  auto tramp_block = gMemoryAllocator.allocExecBlock(tramp_size);
  if (tramp_block.addr() == 0) {
    delete closure_tramp;
    return nullptr;
  }

#define _ turbo_assembler_.
  TurboAssembler turbo_assembler_(tramp_block.addr());

  int32_t offset = (int32_t)((uintptr_t)closure_bridge_addr - ((uintptr_t)tramp_block.addr() + 18));

  _ sub(esp, Immediate(4, 32));
  _ mov(Address(esp, 4 * 0), Immediate((int32_t)(uintptr_t)closure_tramp, 32));
  _ jmp(Immediate(offset, 32));

  auto *closure_tramp_buffer = turbo_assembler_.code_buffer();
  DobbyCodePatch((void *)tramp_block.addr(), closure_tramp_buffer->data(), closure_tramp_buffer->size());

  closure_tramp->buffer = CodeMemBlock(tramp_block.addr(), closure_tramp_buffer->size());
  return closure_tramp;
}

#endif